/* scpt.c — the esp32-imp mini-SCP: a boot-script interpreter and a small
 * interactive prompt for the H316 IMP simulator.
 *
 * It keeps the *script vocabulary* of the Linux simulator — the same
 * commands as the impN.simh / impconfig.simh files, so those files can
 * be flashed and run essentially unchanged:
 *
 *   RESET [ALL|<dev>]
 *   SET <dev> <mod>[=<val>] ...        (the device's own modifier tables;
 *                                       ENABLED/DISABLED; DEBUG ignored)
 *   DEPOSIT/D <addr|all|dev> ...       (octal words, device registers,
 *                                       -m symbolic values)
 *   EXAMINE/EX <addr|dev reg> ...
 *   ATTACH/AT [-u] <dev> <endpoint>
 *   DETACH <dev>
 *   DO <file>
 *   GO / RUN / CONT
 *   STOP
 *   SHOW TIME | SHOW STATUS
 *
 * Plus the ESP32-side commands:
 *
 *   GET <file>      print a flash file
 *   PUT <file>      paste a file (terminated by a line with just ".")
 *   DIR             list the flash files
 *   SAVE            write the current configuration to boot.simh
 *   WIFI <ssid> <pass>
 *   STATUS
 *   REBOOT
 */

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"

#include "sim_defs.h"
#include "scp.h"
#include "h316_defs.h"
#include "h316_imp.h"                   /* MIDB, HIDB, MI_NUM, HI_NUM */
#include "platform.h"
#include "scpt.h"

extern DEVICE *sim_devices[];
extern uint16 M[];
extern int32 PC_Global;
extern int32 ss[4];
extern uint16 imp_station;
extern uint16 wdt_lights;
extern int32 dev_int, dev_enb;
extern UNIT cpu_unit;
extern t_stat sim_instr (void);
extern uint32 cpu_idle_ips;
extern t_stat parse_sym (CONST char *cptr, t_addr addr, UNIT *uptr, t_value *val, int32 sw);
extern t_stat cpu_dep (t_value val, t_addr addr, UNIT *uptr, int32 sw);
extern t_stat cpu_ex (t_value *vptr, t_addr addr, UNIT *uptr, int32 sw);
extern t_stat reset_all (uint32 start_device);
extern void fprint_stopped (FILE *st, t_stat v);
extern t_value *sim_eval;
extern int32 sim_emax;
extern int32 sim_switches;
extern DEVICE *sim_dflt_dev;
extern char sim_name[];

/* attachment endpoints remembered for SAVE: the link devices only */
static const char *const ep_names[7] = { "MI1", "MI2", "MI3", "MI4", "MI5", "HI1", "HI2" };
static char attach_ep[7][48];
static int boot_script_text (char *buf, int size);

/* ---------------- small helpers ---------------- */

static char *skip_ws (char *p)
{
while (*p && isspace ((unsigned char) *p))
    p++;
return p;
}

/* Split `line` into tokens in place (spaces, tabs, commas); ";" ends the
 * line (comment).  Returns the token count. */

#define MAXTOK 16
static int tokenize (char *line, char *tokv[])
{
int n = 0;
char *p = line;

for (;;) {
    while (*p && (isspace ((unsigned char) *p) || (*p == ',')))
        p++;
    if (*p == 0 || *p == ';')
        break;
    if (n >= MAXTOK)
        break;
    tokv[n++] = p;
    while (*p && !isspace ((unsigned char) *p) && (*p != ',') && (*p != ';'))
        p++;
    if (*p == ';') {
        *p = 0;
        break;
        }
    if (*p)
        *p++ = 0;
    }
return n;
}

static int ci_eq (const char *a, const char *b)
{
while (*a && *b) {
    if (tolower ((unsigned char) *a) != tolower ((unsigned char) *b))
        return 0;
    a++;
    b++;
    }
return (*a == 0) && (*b == 0);
}

static int ep_slot (const char *devname)
{
int i;
for (i = 0; i < 7; i++)
    if (ci_eq (devname, ep_names[i]))
        return i;
return -1;
}


/* SIMH-style command abbreviation: an exact match, or the first command
 * in the dispatch order whose name starts with the token. */
static int cmd_match (const char *tok, const char *name)
{
size_t n = strlen (tok);
size_t i;

if ((n == 0) || (n > strlen (name)))
    return 0;
for (i = 0; i < n; i++)
    if (tolower ((unsigned char) tok[i]) != tolower ((unsigned char) name[i]))
        return 0;
return 1;
}

static DEVICE *find_device (const char *name)
{
int i;

for (i = 0; sim_devices[i] != NULL; i++)
    if (ci_eq (sim_devices[i]->name, name))
        return sim_devices[i];
return NULL;
}

static REG *find_dev_reg (DEVICE *dptr, const char *name)
{
REG *rp;

for (rp = dptr->registers; rp != NULL; rp++) {
    if (rp->name == NULL)
        break;
    if (ci_eq (rp->name, name))
        return rp;
    }
return NULL;
}

static uint32 width_mask (uint32 width)
{
if (width >= 32)
    return 0xffffffffu;
return (1u << width) - 1;
}

static t_value reg_get (REG *rp)
{
uint32 raw;
int sz = (int) rp->obj_size;

if (rp->depth != 1)
    return 0;
if (sz == 1)
    raw = *(uint8_t *) rp->loc;
else if (sz == 2)
    raw = *(uint16_t *) rp->loc;
else
    raw = *(uint32_t *) rp->loc;
return (t_value) ((raw >> rp->offset) & width_mask (rp->width));
}

static int reg_put (REG *rp, t_value v)
{
uint32 raw, mask;
int sz = (int) rp->obj_size;

if (rp->depth != 1)
    return -1;
if (rp->flags & REG_RO)
    return -1;
mask = width_mask (rp->width) << rp->offset;
if (sz == 1)
    raw = *(uint8_t *) rp->loc;
else if (sz == 2)
    raw = *(uint16_t *) rp->loc;
else
    raw = *(uint32_t *) rp->loc;
raw = (raw & ~mask) | (((uint32) v << rp->offset) & mask);
if (sz == 1)
    *(uint8_t *) rp->loc = (uint8_t) raw;
else if (sz == 2)
    *(uint16_t *) rp->loc = (uint16_t) raw;
else
    *(uint32_t *) rp->loc = raw;
return 0;
}

/* parse a number in the given radix; returns 1 on success */

static int parse_num (const char *s, uint32 radix, uint32 *out)
{
t_stat st;
t_value v = get_uint (s, radix, 0xffffffffu, &st);

if (st != SCPE_OK)
    return 0;
*out = (uint32) v;
return 1;
}

static void print_reg (DEVICE *dptr, REG *rp)
{
t_value v = reg_get (rp);

if (rp->radix == 10)
    console_printf ("%s=%u ", rp->name, (unsigned) v);
else if (rp->radix == 16)
    console_printf ("%s=%04x ", rp->name, (unsigned) v);
else
    console_printf ("%s=%0*o ", rp->name, (int) ((rp->width + 2) / 3), (unsigned) v);
}

/* ---------------- RESET ---------------- */

static void cmd_reset (int argc, char *argv[])
{
DEVICE *dptr;

if ((argc < 2) || ci_eq (argv[1], "ALL")) {
    reset_all (0);
    console_printf ("RESET ALL\n");
    return;
    }
dptr = find_device (argv[1]);
if (dptr == NULL) {
    console_printf ("Non-existent device: %s\n", argv[1]);
    return;
    }
if (dptr->reset != NULL)
    dptr->reset (dptr);
}

/* ---------------- SET ---------------- */

static t_stat set_enbdis (DEVICE *dptr, int enable)
{
if (!(dptr->flags & DEV_DISABLE))
    return SCPE_NOFNC;
if (enable) {
    if (dptr->flags & DEV_DIS) {
        dptr->flags &= ~DEV_DIS;
        if (dptr->reset != NULL)
            return dptr->reset (dptr);
        }
    }
else {
    if (!(dptr->flags & DEV_DIS)) {
        dptr->flags |= DEV_DIS;
        if (dptr->reset != NULL)
            return dptr->reset (dptr);
        }
    }
return SCPE_OK;
}

static MTAB *find_mod (DEVICE *dptr, const char *name)
{
MTAB *m;

for (m = dptr->modifiers; m != NULL; m++) {
    if ((m->mstring == NULL) && (m->pstring == NULL) && (m->valid == NULL) &&
        (m->disp == NULL) && (m->mask == 0) && (m->match == 0))
        break;                           /* { 0 } terminator */
    if ((m->mstring != NULL) && ci_eq (m->mstring, name))
        return m;
    }
return NULL;
}

static void cmd_set (int argc, char *argv[])
{
DEVICE *dptr;
UNIT *uptr;
int i;

if (argc < 3) {
    console_printf ("SET: missing arguments\n");
    return;
    }
if (ci_eq (argv[1], "CONSOLE") || ci_eq (argv[1], "THROTTLE")) {
    /* Linux-only settings: CONSOLE DEBUG=.., THROTTLE 15% */
    return;
    }
dptr = find_device (argv[1]);
if (dptr == NULL) {
    /* devices the Linux simulator has and this build does not: scripts
       (impconfig.simh) say SET MT DISABLED, SET HI2..HI4 DISABLED */
    static const char *absent[] = { "MT", "HI2", "HI3", "HI4", "NCC", "TTY1" };
    int a;
    for (a = 0; a < 6; a++)
        if (ci_eq (argv[1], absent[a]))
            return;                      /* silently: not in this build */
    console_printf ("Non-existent device: %s\n", argv[1]);
    return;
    }
uptr = dptr->units;
for (i = 2; i < argc; i++) {
    char *tok = argv[i];
    char *val = strchr (tok, '=');
    MTAB *m;
    t_stat r;

    if (val != NULL)
        *val++ = 0;
    if (ci_eq (tok, "ENABLED")) {
        r = set_enbdis (dptr, 1);
        if (r != SCPE_OK)
            console_printf ("%s: cannot be enabled\n", dptr->name);
        continue;
        }
    if (ci_eq (tok, "DISABLED")) {
        r = set_enbdis (dptr, 0);
        if (r != SCPE_OK)
            console_printf ("%s: cannot be disabled\n", dptr->name);
        continue;
        }
    if (ci_eq (tok, "DEBUG")) {             /* SET dev DEBUG[=NAME] */
        if (dptr->debflags != NULL) {
            DEBTAB *t;
            if (val == NULL)
                dptr->dctrl = 0;
            else
                for (t = dptr->debflags; t->name != NULL; t++)
                    if (ci_eq (val, t->name)) {
                        dptr->dctrl |= t->mask;
                        break;
                        }
            }
        continue;
        }
    if (ci_eq (tok, "HISTORY")) {           /* needs ~1.5 MB: not on ESP32 */
        console_printf ("%s: HISTORY ignored (no room on the ESP32)\n", dptr->name);
        continue;
        }
    m = find_mod (dptr, tok);
    if (m == NULL) {
        console_printf ("%s: non-existent parameter %s\n", dptr->name, tok);
        continue;
        }
    if (m->mask & MTAB_XTD) {
        if (m->valid != NULL)
            r = m->valid (uptr, (int32) m->match, val, m->desc);
        else if (m->desc != NULL)
            *(int32 *) m->desc = (int32) m->match;
        else
            r = SCPE_OK;
        if ((r != SCPE_OK) && (m->valid != NULL))
            console_printf ("%s: %s failed\n", dptr->name, tok);
        }
    else
        uptr->flags = (uptr->flags & ~m->mask) | (m->match & m->mask);
    }
}

/* ---------------- DEPOSIT / EXAMINE ---------------- */

static void cmd_exdep (int isdep, int argc, char *argv[])
{
int sym = 0, argi = 1;
DEVICE *dptr;
REG *rp;
UNIT *uptr;

/* switches: -m = symbol/mnemonic */
while ((argi < argc) && (argv[argi][0] == '-')) {
    char *s;
    for (s = argv[argi] + 1; *s; s++)
        if (*s == 'm')
            sym = 1;
    argi++;
    }
if (argi >= argc) {
    console_printf ("Usage: %s <addr|dev reg|all> [value]\n",
                    isdep ? "DEPOSIT" : "EXAMINE");
    return;
    }

/* DEPOSIT ALL value */
if (isdep && ci_eq (argv[argi], "ALL")) {
    uint32 v;
    if ((argi + 1 >= argc) || !parse_num (argv[argi + 1], 8, &v)) {
        console_printf ("DEPOSIT ALL: missing/wrong value\n");
        return;
        }
    for (argi = 0; argi < (int) MEMSIZE; argi++)
        M[argi] = (uint16) v;
    return;
    }

dptr = find_device (argv[argi]);
if (dptr != NULL)
    argi++;
else
    dptr = sim_dflt_dev;
if (argi >= argc) {
    console_printf ("Missing address\n");
    return;
    }
uptr = dptr->units;
rp = find_dev_reg (dptr, argv[argi]);

if (rp != NULL) {                           /* register */
    if (isdep) {
        uint32 v;
        char *vs = (argi + 1 < argc) ? argv[argi + 1] : NULL;
        if (vs == NULL) {
            console_printf ("Missing value\n");
            return;
            }
        if (sym) {
            t_value sv;
            if (parse_sym (vs, 0, uptr, &sv, sim_switches) != SCPE_OK) {
                console_printf ("Invalid symbolic value: %s\n", vs);
                return;
                }
            v = (uint32) sv;
            }
        else if (!parse_num (vs, rp->radix, &v)) {
            console_printf ("Invalid value: %s\n", vs);
            return;
            }
        if (reg_put (rp, v) != 0)
            console_printf ("%s: register is read-only/unsupported\n", rp->name);
        }
    else
        print_reg (dptr, rp);
    return;
    }

/* memory word */
{
uint32 addr, v;
t_stat r;

if (!parse_num (argv[argi], 8, &addr) || (addr >= (uint32) MEMSIZE)) {
    console_printf ("Invalid address: %s\n", argv[argi]);
    return;
    }
if (isdep) {
    if (argi + 1 >= argc) {
        console_printf ("Missing value\n");
        return;
        }
    if (sym) {
        t_value sv;
        if (parse_sym (argv[argi + 1], (t_addr) addr, uptr, &sv,
                       sim_switches) != SCPE_OK) {
            console_printf ("Invalid symbolic value: %s\n", argv[argi + 1]);
            return;
            }
        v = (uint32) sv;
        }
    else if (!parse_num (argv[argi + 1], 8, &v)) {
        console_printf ("Invalid value: %s\n", argv[argi + 1]);
        return;
        }
    r = cpu_dep ((t_value) v, (t_addr) addr, uptr, 0);
    if (r != SCPE_OK)
        console_printf ("DEPOSIT failed (%d)\n", (int) r);
    }
else {
    t_value ev = 0;
    r = cpu_ex (&ev, (t_addr) addr, uptr, 0);
    if (r != SCPE_OK)
        console_printf ("EXAMINE failed (%d)\n", (int) r);
    else
        console_printf ("%06o: %06o\n", (unsigned) addr, (unsigned) ev);
    }
}
}

/* ---------------- ATTACH / DETACH ---------------- */

static void cmd_attach (int argc, char *argv[])
{
int argi = 1;
DEVICE *dptr;
t_stat r;
int di;

while ((argi < argc) && (argv[argi][0] == '-'))
    argi++;
if (argi + 1 >= argc) {
    console_printf ("Usage: ATTACH <dev> <endpoint>\n");
    return;
    }
dptr = find_device (argv[argi]);
if (dptr == NULL) {
    console_printf ("Non-existent device: %s\n", argv[argi]);
    return;
    }
if (dptr->attach == NULL) {
    console_printf ("%s: not attachable\n", dptr->name);
    return;
    }
r = dptr->attach (dptr->units, argv[argi + 1]);
if (r != SCPE_OK) {
    console_printf ("%s: attach failed (%d)\n", dptr->name, (int) r);
    return;
    }
di = ep_slot (dptr->name);
if (di >= 0) {
    strncpy (attach_ep[di], argv[argi + 1], sizeof (attach_ep[di]) - 1);
    attach_ep[di][sizeof (attach_ep[di]) - 1] = 0;
    }
}

static void cmd_detach (int argc, char *argv[])
{
DEVICE *dptr;
int di;

if (argc < 2) {
    console_printf ("Usage: DETACH <dev>\n");
    return;
    }
dptr = find_device (argv[1]);
if (dptr == NULL) {
    console_printf ("Non-existent device: %s\n", argv[1]);
    return;
    }
if (dptr->detach != NULL)
    dptr->detach (dptr->units);
di = ep_slot (dptr->name);
if (di >= 0)
    attach_ep[di][0] = 0;
}

/* ---------------- DO / GO / STOP ---------------- */

static void cmd_do (int argc, char *argv[])
{
char line[512];
flash_file_t *f;

if (argc < 2) {
    console_printf ("Usage: DO <file>\n");
    return;
    }
f = flashfs_open (argv[1]);
if (f == NULL) {
    console_printf ("DO: cannot open %s\n", argv[1]);
    return;
    }
while (flashfs_getline (f, line, sizeof (line)) >= 0)
    scpt_exec_line (line);
flashfs_close (f);
}

static void cmd_run (void)
{
t_stat r;

platform_usb_set_mode (STREAM_TTY);
sim_is_running = TRUE;
r = sim_instr ();
sim_is_running = FALSE;
platform_usb_set_mode (STREAM_PROMPT);
if (SCPE_BARE_STATUS (r) != SCPE_OK)
    fprint_stopped (NULL, r);
}

/* ---------------- STATUS / SHOW ---------------- */

/* The zoo's H316_STATUS text (arpanet-zoo patches/h316-status.patch, what
 * the Linux IMP's status file holds), so the zoo reads the board like any
 * other IMP (cages/esp32imp).  One line per enabled interface:
 *   time SECONDS
 *   sim run 0|1             (this board only: is the simulator running)
 *   hiN attached 0|1 ready 0|1 rx MESSAGES tx MESSAGES
 *   miN attached 0|1 rx WORDS tx WORDS
 *   mem 165 WORD...         (the routing table RUT, 64 octal words)
 */

extern MIDB *const mi_midbs[];
extern HIDB *const hi_hidbs[];

#define RUT_ADDR  0165

int scpt_status_text (char *buf, int size)
{
int n = 0, i;
char nm[8];

n += snprintf (buf + n, size - n, "time %ld\n", (long) time (NULL));
n += snprintf (buf + n, size - n, "sim run %d\n", sim_is_running ? 1 : 0);
for (i = 1; i <= HI_NUM; i++) {
    DEVICE *d;
    snprintf (nm, sizeof nm, "hi%d", i);
    d = find_device (nm);
    if ((d == NULL) || (d->flags & DEV_DIS))
        continue;
    n += snprintf (buf + n, size - n, "%s attached %d ready %d rx %lu tx %lu\n", nm,
                   hi_hidbs[i - 1]->link != NOLINK, hi_hidbs[i - 1]->ready ? 1 : 0,
                   (unsigned long) hi_hidbs[i - 1]->rxtotal,
                   (unsigned long) hi_hidbs[i - 1]->txtotal);
    }
for (i = 1; i <= MI_NUM; i++) {
    DEVICE *d;
    snprintf (nm, sizeof nm, "mi%d", i);
    d = find_device (nm);
    if ((d == NULL) || (d->flags & DEV_DIS))
        continue;
    n += snprintf (buf + n, size - n, "%s attached %d rx %lu tx %lu\n", nm,
                   mi_midbs[i - 1]->link != NOLINK,
                   (unsigned long) mi_midbs[i - 1]->rxtotal,
                   (unsigned long) mi_midbs[i - 1]->txtotal);
    }
n += snprintf (buf + n, size - n, "mem %o", RUT_ADDR);
for (i = 0; i < 64; i++)
    n += snprintf (buf + n, size - n, " %o", (unsigned) M[RUT_ADDR + i]);
n += snprintf (buf + n, size - n, "\n");
if (n > size - 1)
    n = size - 1;
buf[n] = 0;
return n;
}

void scpt_status (void)
{
char buf[1536];

scpt_status_text (buf, sizeof (buf));
console_puts (buf);
}

/* the human summary: the lamp register, where the program is, sim time */
static void scpt_info (void)
{
console_printf ("INFO: station=%u pc=%06o lights=%06o dev_int=%06o dev_enb=%06o\n",
                (unsigned) imp_station, (unsigned) (PC_Global & MMASK),
                (unsigned) wdt_lights, (unsigned) dev_int, (unsigned) dev_enb);
console_printf ("  time=%llu wifi=%s ip=%s\n",
                (unsigned long long) sim_gtime (),
                platform_wifi_connected () ? platform_wifi_ssid () : "-",
                platform_wifi_connected () ? platform_wifi_ip () : "-");
}

static void cmd_show (int argc, char *argv[])
{
int i;

if (argc < 2) {
    scpt_info ();
    return;
    }
if (ci_eq (argv[1], "TIME"))
    console_printf ("Time: %llu\n", (unsigned long long) sim_gtime ());
else if (ci_eq (argv[1], "STATUS"))
    scpt_info ();
else if (ci_eq (argv[1], "IMP"))
    console_printf ("IMP station=%u\n", (unsigned) imp_station);
else if (ci_eq (argv[1], "CONFIG")) {
    char buf[4096];

    boot_script_text (buf, sizeof (buf));
    console_puts (buf);
    }
else if (ci_eq (argv[1], "LINKS")) {
    for (i = 0; i < 7; i++) {
        DEVICE *d = find_device (ep_names[i]);
        int at;

        if (d == NULL)
            continue;
        if (d->flags & DEV_DIS) {
            console_printf ("%-4s disabled\n", d->name);
            continue;
            }
        at = (i < 5) ? (mi_midbs[i]->link != NOLINK) : (hi_hidbs[i - 5]->link != NOLINK);
        console_printf ("%-4s enabled %-28s %s\n", d->name,
                        (attach_ep[i][0] != 0) ? attach_ep[i] : "-",
                        at ? "attached" : "not attached");
        }
    }
else if (ci_eq (argv[1], "WIFI")) {
    if (platform_wifi_connected ())
        console_printf ("wifi: connected ssid=%s ip=%s\n",
                        platform_wifi_ssid (), platform_wifi_ip ());
    else
        console_printf ("wifi: not connected\n");
    }
else
    console_printf ("SHOW %s: not supported\n", argv[1]);
}

/* ---------------- flash files: GET / PUT / DIR ---------------- */

static void dir_emit (const char *name, unsigned long size)
{
console_printf ("  %-16s %lu\n", name, size);
}

static void cmd_dir (void)
{
console_printf ("flash files:\n");
flashfs_list (dir_emit);
}

static void cmd_get (int argc, char *argv[])
{
char line[512];
flash_file_t *f;

if (argc < 2) {
    console_printf ("Usage: GET <file>\n");
    return;
    }
f = flashfs_open (argv[1]);
if (f == NULL) {
    console_printf ("GET: cannot open %s\n", argv[1]);
    return;
    }
while (flashfs_getline (f, line, sizeof (line)) >= 0) {
    console_printf ("%s\n", line);
    vTaskDelay (1);                       /* let the stream client drain its TX ring */
    }
flashfs_close (f);
}

/* read one prompt line (no prompt printed), echo typed chars */

static int prompt_read_line (char *buf, int max)
{
int n = 0;

for (;;) {
    int c = platform_console_getc ();

    if (c < 0) {
        vTaskDelay (1);
        continue;
        }
    if ((c == '\r') || (c == '\n')) {
        console_printf ("\n");
        break;
        }
    if ((c == 0x7f) || (c == '\b')) {
        if (n > 0) {
            n--;
            console_printf ("\b \b");
            }
        continue;
        }
    if (c == 0x03) {                     /* ^C: cancel the line */
        n = 0;
        console_printf ("^C\n");
        break;
        }
    if (n < (max - 1)) {
        char s[2];
        buf[n++] = (char) c;
        s[0] = (char) c;
        s[1] = 0;
        console_printf ("%s", s);
        }
    }
buf[n] = 0;
return n;
}

/* PUT <file>: paste lines, end with a line containing only "." */

static void cmd_put (int argc, char *argv[])
{
static char fbuf[4096];
static char line[512];
int len = 0;
char *fn;

if (argc < 2) {
    console_printf ("Usage: PUT <file>\n");
    return;
    }
fn = argv[1];
console_printf ("PUT %s: end with a line containing only '.'\n", fn);
for (;;) {
    int n = prompt_read_line (line, sizeof (line));
    if (ci_eq (line, "."))
        break;
    if (len + n + 2 >= (int) sizeof (fbuf)) {
        console_printf ("PUT: file too big (max %d bytes)\n", (int) sizeof (fbuf));
        return;
        }
    memcpy (fbuf + len, line, n);
    len += n;
    fbuf[len++] = '\n';
    }
if (flashfs_write (fn, fbuf, len) != 0)
    console_printf ("PUT: cannot write %s\n", fn);
else
    console_printf ("%s: %d bytes written\n", fn, len);
}

/* SAVE: write the current configuration to boot.simh */

static const struct { const char *v; int m, h; } host34tab[] = {
    { "177774", 3, 4 }, { "000004", 4, 3 }, { "000000", 5, 2 }
    };

/* the boot script as SAVE writes it: what the board would start with now */
static int boot_script_text (char *buf, int size)
{
int n = 0, i, mk = 0, mh = 0;
const char *h34 = NULL;

n += snprintf (buf + n, size - n,
               "; esp32-imp boot script (saved from the prompt)\n"
               "do impconfig.simh\nset imp num=%u\ndo impcode.simh\n",
               (unsigned) imp_station);
for (i = 0; sim_devices[i] != NULL; i++) {
    DEVICE *d = sim_devices[i];
    const char *nm = d->name;

    if (!(d->flags & DEV_DISABLE))
        continue;
    if ((nm[0] == 'M') && (nm[1] == 'I') && (nm[2] >= '1') && (nm[2] <= '5') && (nm[3] == 0)) {
        if (!(d->flags & DEV_DIS)) {
            if (nm[2] - '0' > mk)
                mk = nm[2] - '0';
            }
        }
    else if ((nm[0] == 'H') && (nm[1] == 'I') && (nm[2] >= '1') && (nm[3] == 0)) {
        if (!(d->flags & DEV_DIS))
            mh++;
        }
    }
for (i = 0; i < 3; i++)
    if ((mk <= host34tab[i].m) && (mh <= host34tab[i].h)) {
        h34 = host34tab[i].v;
        break;
        }
n += snprintf (buf + n, size - n,
               "dep 1005 %s\ndep 3623 000000\ndep 6512 101000\n",
               h34 ? h34 : "000000");
for (i = 0; i < 7; i++) {
    DEVICE *d = find_device (ep_names[i]);

    if (d == NULL)
        continue;
    if (d->flags & DEV_DIS) {
        n += snprintf (buf + n, size - n, "set %s disabled\n", d->name);
        }
    else {
        n += snprintf (buf + n, size - n, "set %s enabled\n", d->name);
        if (attach_ep[i][0] != 0)
            n += snprintf (buf + n, size - n, "attach -u %s %s\n",
                           d->name, attach_ep[i]);
        }
    }
n += snprintf (buf + n, size - n, "set cpu idle=03360\n");
/* the pace the board runs at (else the SIMH default 5,000,000 applies), and
   the status push destination (else the zoo hears nothing) */
n += snprintf (buf + n, size - n, "dep cpu idleips %u\n", (unsigned) cpu_idle_ips);
{
char dip[24];
int dport;

platform_status_dest_get (dip, &dport);
if (dport > 0)
    n += snprintf (buf + n, size - n, "status dest %s %d\n", dip, dport);
}
n += snprintf (buf + n, size - n, "go\n");

return n;
}

static void cmd_save (void)
{
char buf[4096];
int n = boot_script_text (buf, sizeof (buf));

if (flashfs_write ("boot.simh", buf, n) != 0)
    console_printf ("SAVE: cannot write boot.simh\n");
else
    console_printf ("boot.simh saved (%d bytes)\n", n);
}

/* ---------------- WIFI / REBOOT ---------------- */

static void cmd_wifi (int argc, char *argv[])
{
if (argc < 3) {
    console_printf ("Usage: WIFI <ssid> <pass>\n");
    return;
    }
if (platform_wifi_set_creds (argv[1], argv[2]) != 0)
    console_printf ("WIFI: bad credentials\n");
else
    console_printf ("WIFI: joining %s...\n", argv[1]);
}

/* ---------------- the command dispatcher ---------------- */

static void cmd_help (void)
{
console_printf (
    "commands: RESET SET DEPOSIT EXAMINE ATTACH DETACH DO GO RUN CONT STOP\n"
    "          SHOW STATUS INFO GET PUT DIR SAVE WIFI REBOOT HELP\n"
    "          SHOW CONFIG|LINKS|WIFI|STATUS|TIME|IMP\n"
    "          STATUS            H316_STATUS text (what the zoo reads)\n"
    "          STATUS DEST ip port   push it there by UDP, once a second\n");
}

void scpt_exec_line (char *line)
{
char *tokv[MAXTOK];
int argc;

line = skip_ws (line);
if (*line == 0 || *line == ';' || *line == '#')
    return;
argc = tokenize (line, tokv);
if (argc == 0)
    return;
if (cmd_match (tokv[0], "RESET"))
    cmd_reset (argc, tokv);
else if (cmd_match (tokv[0], "SET"))
    cmd_set (argc, tokv);
else if (cmd_match (tokv[0], "DEPOSIT"))
    cmd_exdep (1, argc, tokv);
else if (cmd_match (tokv[0], "EXAMINE"))
    cmd_exdep (0, argc, tokv);
else if (cmd_match (tokv[0], "ATTACH"))
    cmd_attach (argc, tokv);
else if (cmd_match (tokv[0], "DETACH"))
    cmd_detach (argc, tokv);
else if (cmd_match (tokv[0], "DO"))
    cmd_do (argc, tokv);
else if (cmd_match (tokv[0], "GO") || cmd_match (tokv[0], "CONTINUE") ||
         cmd_match (tokv[0], "RUN"))
    cmd_run ();
else if (cmd_match (tokv[0], "STOP")) {
    if (sim_is_running)
        stop_cpu = TRUE;
    else
        console_printf ("Simulation not running\n");
    }
else if (cmd_match (tokv[0], "SHOW"))
    cmd_show (argc, tokv);
else if (cmd_match (tokv[0], "STATUS")) {
    if ((argc >= 3) && ci_eq (tokv[1], "DEST"))
        platform_status_dest (tokv[2], (argc >= 4) ? atoi (tokv[3]) : 0);
    else
        scpt_status ();
    }
else if (cmd_match (tokv[0], "INFO"))
    scpt_info ();
else if (cmd_match (tokv[0], "GET"))
    cmd_get (argc, tokv);
else if (cmd_match (tokv[0], "PUT"))
    cmd_put (argc, tokv);
else if (cmd_match (tokv[0], "DIR"))
    cmd_dir ();
else if (cmd_match (tokv[0], "SAVE"))
    cmd_save ();
else if (cmd_match (tokv[0], "WIFI") || ci_eq (tokv[0], "SETWIFI"))
    cmd_wifi (argc, tokv);
else if (cmd_match (tokv[0], "HELP") || ci_eq (tokv[0], "?"))
    cmd_help ();
else if (cmd_match (tokv[0], "REBOOT")) {
    console_printf ("REBOOT...\n");
    fflush (stdout);
    esp_restart ();
    }
else
    console_printf ("Unknown command: %s\n", tokv[0]);
}

/* ---------------- core init / boot / prompt ---------------- */

void scpt_init (void)
{
extern FILE *sim_deb;

sim_eval = (t_value *) calloc ((size_t) sim_emax, sizeof (t_value));
sim_dflt_dev = sim_devices[0];
sim_deb = stdout;                        /* SET dev DEBUG=xxx goes to the UART */
}

void scpt_boot (void)
{
char line[512];
flash_file_t *f;

f = flashfs_open ("boot.simh");
if (f == NULL) {
    console_printf ("boot.simh missing\n");
    return;
    }
while (flashfs_getline (f, line, sizeof (line)) >= 0)
    scpt_exec_line (line);
flashfs_close (f);
}

void scpt_prompt_loop (void)
{
char line[512];

for (;;) {
    console_printf ("imp> ");
    prompt_read_line (line, sizeof (line));
    scpt_exec_line (line);
    }
}
