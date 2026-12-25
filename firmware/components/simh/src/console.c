/* console.c — terminal glue for the ESP32 H316 build.
 *
 * Implements the terminal entry points the H316 TTY device (device 004,
 * in h316_stddev.c) calls, backed by the teletype character stream
 * (tty_console_getc / tty_console_putc; USB CDC and TCP port 23).
 * The character translation pair carries the full mode set
 * (KSR / 7B / 8B / 7P), ported from the desktop sim_console.c via the
 * PiDP-8 ESP32 port.
 */

#include "sim_defs.h"
#include "scp.h"
#include "sim_console.h"
#include "sim_tmxr.h"
#include "platform.h"

int32 sim_int_char = 0x05;              /* interrupt character (^E) */

t_stat tmxr_set_console_units (UNIT *rxuptr, UNIT *txuptr)
{
return SCPE_OK;                         /* no mux lines on ESP32 */
}

/* Poll the keyboard: return SCPE_KFLAG|char for a character,
 * SCPE_OK when nothing is waiting, and treat ^E as a stop request. */

t_stat sim_poll_kbd (void)
{
int c;

c = tty_console_getc ();
if (c == sim_int_char) {                /* ^E: escape to the prompt */
    stop_cpu = TRUE;
    return SCPE_OK;
    }
if (c < 0)
    return SCPE_OK;
return c | SCPE_KFLAG;
}

/* Output one character to the teletype stream. */

t_stat sim_putchar_s (int32 c)
{
tty_console_putc (c);
return SCPE_OK;
}

/* Character translation, ported from the desktop sim_console.c. */

int32 sim_tt_pchar = 0x00002780;        /* printable controls: BEL BS HT LF CR
                                           (extern decl in sim_console.h) */

int32 sim_tt_inpcvt (int32 c, uint32 mode)
{
uint32 md = mode & TTUF_M_MODE;
uint32 par = (mode >> TTUF_W_MODE) & TTUF_M_PAR;

if (md != TTUF_MODE_8B) {
    c = c & 0177;
    if (md == TTUF_MODE_UC) {
        if (islower (c))
            c = sim_toupper (c);
        if (mode & TTUF_KSR)
            c = c | 0200;                       /* KSR sends MARK parity */
        }
    switch (par) {                              /* add parity per setting */
        case TTUF_PAR_EVEN:
            if (__builtin_popcount (c & 0177) & 1)
                c |= 0200;
            break;
        case TTUF_PAR_ODD:
            if ((__builtin_popcount (c & 0177) & 1) == 0)
                c |= 0200;
            break;
        case TTUF_PAR_MARK:
            c |= 0200;
            break;
        }
    }
else
    c = c & 0377;
return c;
}

int32 sim_tt_outcvt (int32 c, uint32 mode)
{
uint32 md = mode & TTUF_M_MODE;

if (md != TTUF_MODE_8B) {
    c = c & 0177;                               /* strip parity bit */
    if (md == TTUF_MODE_UC) {
        if (islower (c))
            c = sim_toupper (c);
        if ((mode & TTUF_KSR) && (c >= 0140))
            return -1;                          /* no DEL on a KSR */
        }
    if (((md == TTUF_MODE_UC) || (md == TTUF_MODE_7P)) &&
        ((c == 0177) ||
         ((c < 040) && !((sim_tt_pchar >> c) & 1))))
        return -1;                              /* unprintable for UC/7P */
    }
else
    c = c & 0377;
return c;
}

/* SET TTI/TTO mode — desktop-faithful. */

t_stat sim_tt_set_mode (UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
uint32 par_mode = (TT_GET_MODE (uptr->flags) >> TTUF_W_MODE) & TTUF_M_PAR;

uptr->flags = uptr->flags & ~((TTUF_M_MODE << TTUF_V_MODE) |
                              (TTUF_M_PAR << TTUF_V_PAR) | TTUF_KSR);
uptr->flags |= val;
if (val != TT_MODE_8B)
    uptr->flags |= (par_mode << TTUF_V_PAR);
return SCPE_OK;
}

t_stat sim_tt_set_parity (UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
return SCPE_OK;
}

t_stat sim_tt_show_modepar (FILE *st, UNIT *uptr, int32 val, CONST void *desc)
{
return SCPE_OK;
}
