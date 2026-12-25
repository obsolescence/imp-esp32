/* util.c — small helpers ported from scp.c for the ESP32 build (H316).
 *
 * Based on the PiDP-8 ESP32 port's util.c. The SIMH scp.h renames
 * fprintf/fputs/fputc to Fprintf, so any SIMH source that prints needs
 * these. Also the globals the core references and the stop-message
 * printer.
 */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>

#include "sim_defs.h"
#include "scp.h"
#include "h316_defs.h"
#include "platform.h"

/* ---------------- globals ---------------- */

extern int32 PC_Global;                 /* the P register (h316_defs.h: #define PC PC_Global) */

int32 sim_switches = 0;                 /* sim switches (SWMASK bits) */
t_value *sim_eval = NULL;               /* examine/deposit buffer */
DEVICE *sim_dflt_dev = NULL;            /* default device (for errors) */

/* ---------------- printf family ---------------- */

int Fprintf (FILE *of, const char *fmt, ...)
{
va_list ap;
int r;

va_start (ap, fmt);
r = vfprintf (of, fmt, ap);
va_end (ap);
return r;
}

void sim_printf (const char *fmt, ...)
{
va_list ap;

va_start (ap, fmt);
console_vprintf (fmt, ap);
va_end (ap);
}

t_stat sim_messagef (t_stat stat, const char *fmt, ...)
{
va_list ap;

va_start (ap, fmt);
console_vprintf (fmt, ap);
va_end (ap);
return stat;
}

void sim_perror (const char *msg)
{
console_printf ("%s\n", msg);
}

/* Error text for the status codes we can actually hit. */

const char *sim_error_text (t_stat stat)
{
switch (SCPE_BARE_STATUS (stat)) {
    case SCPE_OK:       return "OK";
    case SCPE_ARG:      return "Invalid argument";
    case SCPE_2FARG:    return "Too few arguments";
    case SCPE_2MARG:    return "Too many arguments";
    case SCPE_NXDEV:    return "Non-existent device";
    case SCPE_NXUN:     return "Non-existent unit";
    case SCPE_UNATT:    return "Unit not attached";
    case SCPE_ALATT:    return "Unit already attached";
    case SCPE_IERR:     return "Internal error";
    case SCPE_FMT:      return "Invalid format";
    case SCPE_STOP:     return "Simulation stopped";
    case SCPE_EXIT:     return "Simulation exit";
    case SCPE_STEP:     return "Step expired";
    case SCPE_RUNTIME:  return "Run limit exceeded";
    default:            return "Unknown error";
    }
}

const char *sim_dname (DEVICE *dptr)
{
if (dptr == NULL)
    return "?";
return dptr->name;
}

int sim_isspace (int c)
{
return (isspace) (c);                   /* parens: avoid the sim_fio.h macro */
}

/* sim_fio.h also maps toupper/islower/strcasecmp to these names. */

int sim_toupper (int c)
{
return (toupper) (c);
}

int sim_islower (int c)
{
return (islower) (c);
}

int sim_tolower (int c)
{
return (tolower) (c);
}

size_t sim_strlcpy (char *dst, const char *src, size_t n)
{
size_t l = strlen (src);

if (n > 0) {
    size_t c = (l < (n - 1)) ? l : (n - 1);
    memcpy (dst, src, c);
    dst[c] = 0;
    }
return l;
}

int sim_strcasecmp (const char *s1, const char *s2)
{
return (strcasecmp) (s1, s2);           /* parens: avoid the sim_fio.h macro */
}

/* ---------------- device/register lookup ---------------- */

DEVICE *find_dev_from_unit (UNIT *uptr)
{
int i, j;
DEVICE *dptr;

for (i = 0; (dptr = sim_devices[i]) != NULL; i++) {
    for (j = 0; j < (int) dptr->numunits; j++) {
        if (&dptr->units[j] == uptr)
            return dptr;
        }
    }
return NULL;
}

REG *find_reg (CONST char *ptr, CONST char **optr, DEVICE *dptr)
{
REG *rp;
char name[CBUFSIZE];
int len;

if (dptr == NULL)
    dptr = sim_dflt_dev;
while (*ptr && isspace ((unsigned char) *ptr))
    ptr++;
len = 0;
while (ptr[len] && !isspace ((unsigned char) ptr[len]) && (len < (CBUFSIZE - 1)))
    len++;
memcpy (name, ptr, len);
name[len] = 0;
if (optr)
    *optr = ptr + len;
for (rp = dptr->registers; rp && rp->name; rp++) {
    if (sim_strcasecmp (rp->name, name) == 0)
        return rp;
    }
return NULL;
}

t_stat reset_all (uint32 start_device)
{
DEVICE *dptr;
int i;

for (i = (int) start_device; (dptr = sim_devices[i]) != NULL; i++) {
    if (dptr->reset)
        dptr->reset (dptr);
    }
return SCPE_OK;
}

/* ---------------- token helpers (scp.c ports, simplified) ---------------- */

CONST char *get_glyph (const char *iptr, char *optr, char mchar)
{
while (*iptr && isspace ((unsigned char) *iptr))
    iptr++;
while (*iptr && !isspace ((unsigned char) *iptr) &&
       (mchar == 0 || *iptr != mchar))
    *optr++ = *iptr++;
*optr = 0;
return iptr;
}

t_value get_uint (const char *cptr, uint32 radix, t_value max, t_stat *status)
{
t_value val = 0;
t_stat r = SCPE_ARG;

if (cptr) {
    while (*cptr && isspace ((unsigned char) *cptr))
        cptr++;
    val = 0;
    for (; *cptr; cptr++) {
        int d = -1;
        if ((*cptr >= '0') && (*cptr <= '9'))
            d = *cptr - '0';
        else if ((*cptr >= 'a') && (*cptr <= 'f'))
            d = *cptr - 'a' + 10;
        else if ((*cptr >= 'A') && (*cptr <= 'F'))
            d = *cptr - 'A' + 10;
        if ((d < 0) || ((uint32) d >= radix))
            break;
        val = (val * radix) + d;
        if (val > max)
            break;
        }
    if (*cptr == 0)
        r = SCPE_OK;
    }
*status = r;
return val;
}

t_bool get_yn (const char *ques, t_bool deflt)
{
return deflt;                           /* no interactive prompts */
}

CONST char *match_ext (CONST char *fnam, const char *ext)
{
return NULL;                            /* no host files */
}

/* ---------------- unit/device name for messages ---------------- */

const char *sim_uname (UNIT *uptr)
{
int i, j;
DEVICE *dptr;

for (i = 0; (dptr = sim_devices[i]) != NULL; i++) {
    for (j = 0; j < (int) dptr->numunits; j++) {
        if (&dptr->units[j] == uptr)
            return dptr->name;
        }
    }
return "unit";
}

/* ---------------- stop message printing ---------------- */

void fprint_stopped (FILE *st, t_stat v)
{
char buf[192];
int n = 0;

if ((v == SCPE_OK) || (v >= SCPE_BASE))
    n = snprintf (buf, sizeof (buf), "%s", sim_error_text (v));
else if ((v >= 0) && sim_stop_messages[v])
    n = snprintf (buf, sizeof (buf), "%s", sim_stop_messages[v]);
else
    n = snprintf (buf, sizeof (buf), "Unknown %s simulator stop code %d",
                  sim_name, (int) v);
if (n < (int) sizeof (buf))
    snprintf (buf + n, sizeof (buf) - n, ", P: %06o", (unsigned int) (PC & MMASK));
(void) st;
console_printf ("\n%s\n", buf);
}
