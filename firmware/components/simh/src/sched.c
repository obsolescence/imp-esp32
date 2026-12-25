/* sched.c — the SIMH delta-queue scheduler, ported from scp.c for ESP32.
 *
 * Replacement for the desktop trio sim_timer.c + the queue portion of
 * scp.c + the tmxr scheduler aliases. Device code calls
 * sim_activate/sim_cancel/... exactly as on the desktop; only the
 * implementation is ours. Taken from the PiDP-8 ESP32 port, with the
 * additions the H316 needs: sim_gtime() and sim_activate_time().
 *
 * Time base: instruction counts (as in SIMH). The wall clock enters only
 * through sim_os_msec() (platform_time_ms(), esp_timer on ESP32) and
 * sim_rtcn_get_time() (stubs.c).
 */

#include "sim_defs.h"
#include "scp.h"
#include "platform.h"

/* tmxr scheduler prototypes (sim_tmxr.h not included: its sim_* -> tmxr_*
 * macro aliases would rename the definitions below). */
t_stat tmxr_activate (UNIT *uptr, int32 interval);
t_stat tmxr_activate_abs (UNIT *uptr, int32 event_time);
t_stat tmxr_activate_after (UNIT *uptr, uint32 usecs_walltime);
t_stat tmxr_activate_after_abs (UNIT *uptr, uint32 usecs_walltime);
t_stat tmxr_clock_coschedule (UNIT *uptr, int32 interval);
t_stat tmxr_clock_coschedule_abs (UNIT *uptr, int32 interval);
t_stat tmxr_clock_coschedule_tmr (UNIT *uptr, int32 tmr, int32 ticks);
t_stat tmxr_clock_coschedule_tmr_abs (UNIT *uptr, int32 tmr, int32 ticks);

/* ---------------- globals (desktop scp.c equivalents) ---------------- */

UNIT *sim_clock_queue = QUEUE_LIST_END;     /* delta queue, head */
int32 sim_interval = 0;                     /* time to next event */
int32 noqueue_time = 0;                     /* time when queue empty */
t_bool sim_processing_event = FALSE;
volatile t_bool sim_is_running = FALSE;
volatile t_bool stop_cpu = FALSE;
static double sim_time;                     /* sim time (instructions) */
static double sim_rtime;                    /* raw sim time */

uint32 sim_os_msec (void)
{
    return platform_time_ms ();
}

/* UPDATE_SIM_TIME — desktop scp.c macro minus AIO locks */
#define UPDATE_SIM_TIME                                         \
    if (1) {                                                    \
        int32 _x;                                               \
        if (sim_clock_queue == QUEUE_LIST_END)                  \
            _x = noqueue_time;                                  \
        else                                                    \
            _x = sim_clock_queue->time;                         \
        sim_time = sim_time + (_x - sim_interval);              \
        sim_rtime = sim_rtime + ((uint32) (_x - sim_interval)); \
        if (sim_clock_queue == QUEUE_LIST_END)                  \
            noqueue_time = sim_interval;                        \
        else                                                    \
            sim_clock_queue->time = sim_interval;               \
        }                                                       \
    else                                                        \
        (void)0

double sim_gtime (void)
{
    UPDATE_SIM_TIME;
    return sim_time;
}

/* ---------------- the queue core (ported verbatim) ---------------- */

t_stat _sim_activate (UNIT *uptr, int32 event_time)
{
UNIT *cptr, *prvptr;
int32 accum;

if (sim_is_active (uptr))                               /* already active? */
    return SCPE_OK;
UPDATE_SIM_TIME;                                        /* update sim time */

prvptr = NULL;
accum = 0;
for (cptr = sim_clock_queue; cptr != QUEUE_LIST_END; cptr = cptr->next) {
    if (event_time < (accum + cptr->time))
        break;
    accum = accum + cptr->time;
    prvptr = cptr;
    }
if (prvptr == NULL) {                                   /* insert at head */
    cptr = uptr->next = sim_clock_queue;
    sim_clock_queue = uptr;
    }
else {
    cptr = uptr->next = prvptr->next;                   /* insert at prvptr */
    prvptr->next = uptr;
    }
uptr->time = event_time - accum;
if (cptr != QUEUE_LIST_END)
    cptr->time = cptr->time - uptr->time;
sim_interval = sim_clock_queue->time;
return SCPE_OK;
}

t_stat _sim_activate_after (UNIT *uptr, double usec_delay)
{
if (sim_is_active (uptr))                               /* already active? */
    return SCPE_OK;
return _sim_activate (uptr, (int32) usec_delay);
}

/* Direct entry points for TUs that do NOT include sim_tmxr.h (the
 * macro aliases only exist there). */

t_stat sim_activate (UNIT *uptr, int32 event_time)
{
return _sim_activate (uptr, event_time);
}

t_stat sim_activate_abs (UNIT *uptr, int32 event_time)
{
sim_cancel (uptr);
return _sim_activate (uptr, event_time);
}

t_stat sim_activate_after (UNIT *uptr, uint32 usec_delay)
{
return _sim_activate_after (uptr, (double) usec_delay);
}

t_stat sim_activate_after_d (UNIT *uptr, double usec_delay)
{
return _sim_activate_after (uptr, usec_delay);
}

t_stat sim_activate_after_abs (UNIT *uptr, uint32 usec_delay)
{
sim_cancel (uptr);
return _sim_activate_after (uptr, (double) usec_delay);
}

t_stat sim_activate_after_abs_d (UNIT *uptr, double usec_delay)
{
sim_cancel (uptr);
return _sim_activate_after (uptr, usec_delay);
}

t_stat sim_cancel (UNIT *uptr)
{
UNIT *cptr, *nptr;

if ((uptr->cancel) && uptr->cancel (uptr))
    return SCPE_OK;
if (sim_clock_queue == QUEUE_LIST_END)
    return SCPE_OK;
if (!sim_is_active (uptr))
    return SCPE_OK;
UPDATE_SIM_TIME;                                        /* update sim time */
nptr = QUEUE_LIST_END;

if (sim_clock_queue == uptr) {
    nptr = sim_clock_queue = uptr->next;
    uptr->next = NULL;                                  /* hygiene */
    }
else {
    for (cptr = sim_clock_queue; cptr != QUEUE_LIST_END; cptr = cptr->next) {
        if (cptr->next == uptr) {
            nptr = cptr->next = uptr->next;
            uptr->next = NULL;                          /* hygiene */
            break;                                      /* end queue scan */
            }
        }
    }
if (nptr != QUEUE_LIST_END)
    nptr->time += (uptr->next) ? 0 : uptr->time;
if (!uptr->next)
    uptr->time = 0;
uptr->usecs_remaining = 0;
if (sim_clock_queue != QUEUE_LIST_END)
    sim_interval = sim_clock_queue->time;
else
    sim_interval = noqueue_time = NOQUEUE_WAIT;
if (uptr->next) {
    sim_printf ("Cancel failed for %s\n", sim_dname (sim_dflt_dev));
    return SCPE_IERR;
    }
return SCPE_OK;
}

t_bool sim_is_active (UNIT *uptr)
{
return (uptr->next != NULL);
}

/* Time until the unit is activated: absolute offset + 1, 0 if inactive
 * (SIMH scp.c's _sim_activate_time, minus the wall-clock term). */

int32 sim_activate_time (UNIT *uptr)
{
UNIT *cptr;
int32 accum;

accum = 0;
for (cptr = sim_clock_queue; cptr != QUEUE_LIST_END; cptr = cptr->next) {
    if (cptr == sim_clock_queue) {
        if (sim_interval > 0)
            accum = accum + sim_interval;
        }
    else
        accum = accum + cptr->time;
    if (cptr == uptr)
        return accum + 1;
    }
return 0;
}

t_stat sim_process_event (void)
{
UNIT *uptr;
t_stat reason, bare_reason;
int32 sim_interval_catchup;

if (stop_cpu) {                                         /* stop CPU? */
    stop_cpu = 0;
    return SCPE_STOP;
    }
UPDATE_SIM_TIME;                                        /* update sim time */
if (sim_interval > 0) {
    return SCPE_OK;
    }
if (sim_clock_queue == QUEUE_LIST_END) {                /* queue empty? */
    sim_interval = noqueue_time = NOQUEUE_WAIT;         /* flag queue empty */
    return SCPE_OK;
    }
sim_processing_event = TRUE;
if (sim_interval < 0) {
    sim_interval_catchup = sim_interval;
    sim_interval = 0;
    UPDATE_SIM_TIME;                          /* update sim time */
    if (sim_clock_queue->next != QUEUE_LIST_END)
        sim_time -= sim_clock_queue->time;
    sim_rtime -= sim_clock_queue->time;
    }
else
    sim_interval_catchup = 0;
do {
    uptr = sim_clock_queue;                             /* get first */
    sim_clock_queue = uptr->next;                       /* remove first */
    uptr->next = NULL;                                  /* hygiene */
    uptr->time = 0;
    if (sim_clock_queue != QUEUE_LIST_END) {
        if (sim_interval_catchup < 0)
            sim_interval = -sim_interval_catchup;
        sim_interval += sim_interval_catchup + sim_clock_queue->time;
        }
    else
        sim_interval = noqueue_time = NOQUEUE_WAIT;
    if (uptr->usecs_remaining) {
        reason = _sim_activate_after (uptr, uptr->usecs_remaining);
        }
    else {
        if (uptr->action != NULL)
            reason = uptr->action (uptr);
        else
            reason = SCPE_OK;
        }
    if (sim_interval_catchup < -1) {
        sim_interval_catchup += sim_clock_queue->time;
        sim_time += sim_clock_queue->time;
        sim_rtime += sim_clock_queue->time;
        }
    else
        sim_interval_catchup = 0;
    bare_reason = SCPE_BARE_STATUS (reason);
    if ((bare_reason != SCPE_OK)      && /* Provide context for unexpected errors */
        (bare_reason >= SCPE_BASE)    &&
        (bare_reason != SCPE_EXPECT)  &&
        (bare_reason != SCPE_REMOTE)  &&
        (bare_reason != SCPE_MTRLNT)  &&
        (bare_reason != SCPE_STOP)    &&
        (bare_reason != SCPE_STEP)    &&
        (bare_reason != SCPE_RUNTIME) &&
        (bare_reason != SCPE_EXIT)) {
        if (bare_reason == SCPE_UNATT)
            sim_messagef (reason, "\nUnexpected I/O error while processing event for %s - %s\n",
                sim_uname (uptr), sim_error_text (reason));
        else
            sim_messagef (reason, "\nUnexpected internal error while processing event for %s which returned %d - %s\n",
                sim_uname (uptr), reason, sim_error_text (reason));
        }
    } while ((reason == SCPE_OK) &&
             ((sim_interval + sim_interval_catchup) <= 0) &&
             (sim_clock_queue != QUEUE_LIST_END) &&
             (!stop_cpu));

if (sim_clock_queue == QUEUE_LIST_END)                  /* queue empty? */
    sim_interval = noqueue_time = NOQUEUE_WAIT;

if ((reason == SCPE_OK) && stop_cpu) {
    stop_cpu = FALSE;
    reason = SCPE_STOP;
    }
sim_processing_event = FALSE;
return reason;
}

/* ---------------- tmxr scheduler aliases ---------------- */

t_stat tmxr_activate (UNIT *uptr, int32 interval)
{
return _sim_activate (uptr, interval);
}

t_stat tmxr_activate_abs (UNIT *uptr, int32 event_time)
{
sim_cancel (uptr);
return _sim_activate (uptr, event_time);
}

t_stat tmxr_activate_after (UNIT *uptr, uint32 usec_delay)
{
return _sim_activate_after (uptr, (double) usec_delay);
}

t_stat tmxr_activate_after_abs (UNIT *uptr, uint32 usec_delay)
{
sim_cancel (uptr);
return _sim_activate_after (uptr, (double) usec_delay);
}

t_stat tmxr_clock_coschedule (UNIT *uptr, int32 time)
{
return _sim_activate (uptr, time);
}

t_stat tmxr_clock_coschedule_abs (UNIT *uptr, int32 time)
{
sim_cancel (uptr);
return _sim_activate (uptr, time);
}

t_stat tmxr_clock_coschedule_tmr (UNIT *uptr, int32 tmr, int32 ticks)
{
return _sim_activate (uptr, ticks);
}

t_stat tmxr_clock_coschedule_tmr_abs (UNIT *uptr, int32 tmr, int32 ticks)
{
sim_cancel (uptr);
return _sim_activate (uptr, ticks);
}
