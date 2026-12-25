/* config.c — the "simhfs" flash filesystem of esp32-imp.
 *
 * The SIMH script files live in the simhfs partition (256 KB), in two
 * areas (see partitions.csv):
 *
 *   0x0000..0x1000  config area 4 KB: a small directory of editable
 *                   text files — impconfig.simh and boot.simh.
 *   header "SIMHCFG1", u32 count, then per entry: name[16], u32 len,
 *   data padded to 4 bytes.
 *
 *   0x1000..0x40000 impcode area 252 KB: u32 len + the impcode.simh
 *                   text (the 1973 IMP 3050 firmware as deposit lines).
 *                   Written once at first boot, read-only afterwards.
 *
 * First boot (config area magic missing/invalid): the defaults embedded
 * in the firmware (impdefaults.c, generated from firmware/simhfiles/)
 * are written.
 */

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "esp_partition.h"

#include "platform.h"

#define CFG_OFF     0
#define CFG_SIZE    0x1000
#define IMP_OFF     0x1000
#define IMP_SIZE    0x3F000

#define CFG_MAGIC   "SIMHCFG1"
#define MAX_ENTRIES 8

extern const unsigned char impdefault_impconfig[];
extern const unsigned int impdefault_impconfig_len;
extern const unsigned char impdefault_impcode[];
extern const unsigned int impdefault_impcode_len;
extern const unsigned char impdefault_boot[];
extern const unsigned int impdefault_boot_len;

static const esp_partition_t *part;
static unsigned char cfg[CFG_SIZE];              /* the config area, in RAM */

/* ---------------- config-area directory ---------------- */

static int cfg_count (void)
{
return (int) (*(uint32_t *) (cfg + 8));
}

static unsigned char *cfg_entry (int i, char **name, uint32_t *len)
{
uint32_t count = *(uint32_t *) (cfg + 8);
unsigned char *p = cfg + 12;
int k;

if (count > MAX_ENTRIES)
    return NULL;
for (k = 0; k < (int) count; k++) {
    uint32_t l = *(uint32_t *) (p + 16);
    if (k == i) {
        *name = (char *) p;
        *len = l;
        return p + 20;
        }
    p += 20 + ((l + 3) & ~3u);
    if (p > cfg + CFG_SIZE)
        return NULL;
    }
return NULL;
}

static unsigned char *cfg_find (const char *name, uint32_t *len)
{
int i, n = cfg_count ();

if (part == NULL)
    return NULL;
for (i = 0; i < n; i++) {
    char *en;
    uint32_t el;
    unsigned char *data = cfg_entry (i, &en, &el);
    if ((data != NULL) && (strncmp (en, name, 16) == 0)) {
        if (len != NULL)
            *len = el;
        return data;
        }
    }
return NULL;
}

static int cmp_name16 (const char *a, const char *b)
{
return strncmp (a, b, 16);
}

/* Rebuild the config area in cfg[] with entry `name` set to data/len.
 * Then write it to flash. */

static void cfg_write_flash (void)
{
esp_err_t e;

e = esp_partition_erase_range (part, CFG_OFF, CFG_SIZE);
if (e == ESP_OK)
    e = esp_partition_write (part, CFG_OFF, cfg, CFG_SIZE);
if (e != ESP_OK)
    console_printf ("flashfs: config write failed (%d)\n", (int) e);
}

static int cfg_set (const char *name, const unsigned char *data, uint32_t len)
{
static unsigned char nbuf[CFG_SIZE];
uint32_t count = cfg_count (), ncount = 0;
unsigned char *p = nbuf + 12;
int i, done = 0;

if (strlen (name) >= 16)
    return -1;
if (len > CFG_SIZE - 64)
    return -1;
memset (nbuf, 0, sizeof (nbuf));
memcpy (nbuf, CFG_MAGIC, 8);

/* copy every existing entry except `name`, then append the new one */
for (i = 0; i < (int) count; i++) {
    char *en;
    uint32_t el;
    unsigned char *ed = cfg_entry (i, &en, &el);
    if (ed == NULL)
        continue;
    if (strncmp (en, name, 16) == 0) {
        memcpy (p, name, 16);
        *(uint32_t *) (p + 16) = len;
        memcpy (p + 20, data, len);
        p += 20 + ((len + 3) & ~3u);
        ncount++;
        done = 1;
        continue;
        }
    memcpy (p, en, 16);
    *(uint32_t *) (p + 16) = el;
    memcpy (p + 20, ed, el);
    p += 20 + ((el + 3) & ~3u);
    ncount++;
    }
if (!done) {
    if (ncount >= MAX_ENTRIES)
        return -1;
    memcpy (p, name, 16);
    *(uint32_t *) (p + 16) = len;
    memcpy (p + 20, data, len);
    p += 20 + ((len + 3) & ~3u);
    ncount++;
    }
if ((size_t) (p - nbuf) > CFG_SIZE)
    return -1;
*(uint32_t *) (nbuf + 8) = ncount;
memcpy (cfg, nbuf, CFG_SIZE);
cfg_write_flash ();
return 0;
}

/* ---------------- impcode area ---------------- */

static int impcode_ok (void)
{
uint32_t len;

if (esp_partition_read (part, IMP_OFF, &len, 4) != ESP_OK)
    return 0;
return (len > 1000) && (len <= IMP_SIZE - 4);
}

static void impcode_write_default (void)
{
esp_err_t e;

console_printf ("flashfs: writing impcode.simh (%u bytes) to flash...\n",
                impdefault_impcode_len);
e = esp_partition_erase_range (part, IMP_OFF, IMP_SIZE);
if (e == ESP_OK)
    e = esp_partition_write (part, IMP_OFF, &impdefault_impcode_len, 4);
if (e == ESP_OK)
    e = esp_partition_write (part, IMP_OFF + 4, impdefault_impcode,
                             (impdefault_impcode_len + 3) & ~3u);
if (e != ESP_OK)
    console_printf ("flashfs: impcode write failed (%d)\n", (int) e);
}

/* ---------------- public API ---------------- */

void flashfs_init (void)
{
esp_err_t e;

part = esp_partition_find_first (ESP_PARTITION_TYPE_DATA,
                                 ESP_PARTITION_SUBTYPE_ANY, "simhfs");
if (part == NULL) {
    console_printf ("flashfs: partition simhfs not found\n");
    return;
    }
e = esp_partition_read (part, CFG_OFF, cfg, CFG_SIZE);
if ((e != ESP_OK) || (memcmp (cfg, CFG_MAGIC, 8) != 0) ||
    (cfg_count () > MAX_ENTRIES)) {
    console_printf ("flashfs: first boot, writing default files\n");
    memset (cfg, 0, sizeof (cfg));
    memcpy (cfg, CFG_MAGIC, 8);
    cfg_set ("impconfig.simh", impdefault_impconfig, impdefault_impconfig_len);
    cfg_set ("boot.simh", impdefault_boot, impdefault_boot_len);
    }
if (!impcode_ok ())
    impcode_write_default ();
}

int flashfs_list (void (*emit) (const char *name, unsigned long size))
{
uint32_t len;
int i, n = cfg_count ();

if (part == NULL)
    return -1;
for (i = 0; i < n; i++) {
    char *en;
    uint32_t el;
    if (cfg_entry (i, &en, &el) != NULL)
        emit (en, (unsigned long) el);
    }
if (esp_partition_read (part, IMP_OFF, &len, 4) == ESP_OK)
    emit ("impcode.simh", (unsigned long) len);
return 0;
}

int flashfs_exists (const char *name)
{
uint32_t len;

if (part == NULL)
    return 0;
if (strcmp (name, "impcode.simh") == 0)
    return impcode_ok ();
return cfg_find (name, &len) != NULL;
}

int flashfs_read_all (const char *name, char *buf, int bufsize, int *len)
{
uint32_t l;
unsigned char *d;

if (part == NULL)
    return -1;
if (strcmp (name, "impcode.simh") == 0)
    return -1;                           /* use flashfs_open(): too big */
d = cfg_find (name, &l);
if (d == NULL)
    return -1;
if ((int) l >= bufsize)
    return -1;
memcpy (buf, d, l);
buf[l] = 0;
if (len != NULL)
    *len = (int) l;
return 0;
}

int flashfs_write (const char *name, const char *data, int len)
{
if (part == NULL)
    return -1;
if (strcmp (name, "impcode.simh") == 0)
    return -1;                           /* read-only */
if (len < 0)
    return -1;
return cfg_set (name, (const unsigned char *) data, (uint32_t) len);
}

/* ---------------- streaming line reader ---------------- */

struct flash_file {
    uint32_t off;                        /* byte offset in the partition */
    uint32_t len;
    uint32_t pos;
    int blen, bpos;
    char buf[512];
    };

flash_file_t *flashfs_open (const char *name)
{
flash_file_t *f;
uint32_t l;

if (part == NULL)
    return NULL;
f = (flash_file_t *) malloc (sizeof (flash_file_t));
if (f == NULL)
    return NULL;
memset (f, 0, sizeof (*f));
if (strcmp (name, "impcode.simh") == 0) {
    if (esp_partition_read (part, IMP_OFF, &l, 4) != ESP_OK) {
        free (f);
        return NULL;
        }
    f->off = IMP_OFF + 4;
    f->len = l;
    }
else {
    unsigned char *d = cfg_find (name, &l);
    if (d == NULL) {
        free (f);
        return NULL;
        }
    f->off = (uint32_t) (d - cfg) + CFG_OFF;
    f->len = l;
    }
if (f->len > 0x100000) {
    free (f);
    return NULL;
    }
return f;
}

/* Read one line (no trailing CR/LF); returns length, -1 at EOF. */

int flashfs_getline (flash_file_t *f, char *line, int max)
{
int n = 0;

for (;;) {
    int c;

    if (f->bpos >= f->blen) {
        uint32_t left = f->len - f->pos;
        uint32_t want = (left < sizeof (f->buf)) ? left : sizeof (f->buf);
        if (want == 0)
            break;
        if (esp_partition_read (part, f->off + f->pos, f->buf, want) != ESP_OK)
            break;
        f->pos += want;
        f->blen = (int) want;
        f->bpos = 0;
        }
    c = (unsigned char) f->buf[f->bpos++];
    if (c == '\n') {
        line[n] = 0;
        return n;
        }
    if (c == '\r')
        continue;
    if (n < (max - 1))
        line[n++] = (char) c;
    }
if (n == 0)
    return -1;
line[n] = 0;
return n;
}

void flashfs_close (flash_file_t *f)
{
if (f != NULL)
    free (f);
}
