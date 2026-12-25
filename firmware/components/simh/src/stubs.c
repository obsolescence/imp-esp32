/* stubs.c — SIMH core stubs for the ESP32 H316 build.
 *
 * Everything the H316 sources reference that belongs to desktop-only
 * machinery: breakpoints, debug output, idle, RTC calibration,
 * file-I/O helpers (DP/FHD are compiled but disabled), SET/SHOW helpers.
 */

#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>

#include "sim_defs.h"
#include "scp.h"
#include "sim_timer.h"
#include "platform.h"

/* ---- debug output ---- */

FILE *sim_deb = NULL;

void _sim_debug_device (uint32 dbits, DEVICE *dptr, const char *fmt, ...)
{
va_list ap;

if (sim_deb == NULL)
    return;
if ((dptr != NULL) && ((dptr->dctrl & dbits) == 0))
    return;
va_start (ap, fmt);
vfprintf (sim_deb, fmt, ap);
va_end (ap);
}

/* ---- breakpoints ---- */

uint32 sim_brk_types = 0;
uint32 sim_brk_dflt = 0;
uint32 sim_brk_summ = 0;

uint32 sim_brk_test (t_addr addr, uint32 typ)
{
(void) addr; (void) typ;
return 0;
}

/* ---- idling ---- */

t_bool sim_idle_enab = FALSE;

t_stat sim_set_idle (UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
(void) uptr; (void) val; (void) cptr; (void) desc;
sim_idle_enab = TRUE;
return SCPE_OK;
}

t_stat sim_clr_idle (UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
(void) uptr; (void) val; (void) cptr; (void) desc;
sim_idle_enab = FALSE;
return SCPE_OK;
}

t_stat sim_show_idle (FILE *st, UNIT *uptr, int32 val, CONST void *desc)
{
(void) st; (void) uptr; (void) val; (void) desc;
return SCPE_OK;
}

/* ---- RTC calibration (desktop sim_timer.c) ---- */

int32 sim_rtcn_calb (uint32 ticksper, int32 tmr)
{
(void) ticksper; (void) tmr;
return 10000;
}

int32 sim_rtcn_init_unit (UNIT *uptr, int32 time, int32 tmr)
{
(void) tmr;
if (time <= 0)
    time = 1;
return time;
}

int32 sim_rtc_init (int32 time)
{
if (time <= 0)
    time = 1;
return time;
}

int32 sim_rtc_calb (uint32 ticksper)
{
(void) ticksper;
return 10000;
}

t_stat sim_register_clock_unit (UNIT *uptr)
{
(void) uptr;
return SCPE_OK;
}

t_stat sim_register_clock_unit_tmr (UNIT *uptr, int32 tmr)
{
(void) uptr; (void) tmr;
return SCPE_OK;
}

/* The wall clock the H316 idle loop measures its lag against. */

void sim_rtcn_get_time (struct timespec *now, int tmr)
{
int64_t us;

(void) tmr;
us = platform_time_us ();
now->tv_sec = (time_t) (us / 1000000);
now->tv_nsec = (long) ((us % 1000000) * 1000);
}

/* ---- NCC exhibit hooks (h316_ncc.c is not built) ---- */

int32 tty1_int_pending (void)
{
return 0;
}

/* ---- file I/O helpers (sim_fio.c subset) ---- */

size_t sim_fread (void *bptr, size_t size, size_t count, FILE *fptr)
{
return fread (bptr, size, count, fptr);
}

size_t sim_fwrite (const void *bptr, size_t size, size_t count, FILE *fptr)
{
return fwrite (bptr, size, count, fptr);
}

uint32 sim_fsize_name (const char *fname)
{
(void) fname;
return 0;
}

/* ---- misc SET/SHOW helpers ---- */

t_stat set_writelock (UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
(void) uptr; (void) val; (void) cptr; (void) desc;
return SCPE_OK;
}

t_stat show_writelock (FILE *st, UNIT *uptr, int32 val, CONST void *desc)
{
(void) st; (void) uptr; (void) val; (void) desc;
return SCPE_OK;
}

t_stat attach_unit (UNIT *uptr, CONST char *cptr)
{
(void) uptr; (void) cptr;
return SCPE_OK;
}

t_stat detach_unit (UNIT *uptr)
{
(void) uptr;
return SCPE_OK;
}

const char **sim_clock_precalibrate_commands = NULL;

int32 sim_vm_initial_ips = 0;
