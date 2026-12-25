/* h316_imp.c- BBN ARPAnet IMP/TIP Specific Hardware
   Based on the SIMH simulator package written by Robert M Supnik.

   Copyright (c) 2013 Robert Armstrong, bob@jfcl.com.

   Permission is hereby granted, free of charge, to any person obtaining a
   copy of this software and associated documentation files (the "Software"),
   to deal in the Software without restriction, including without limitation
   the rights to use, copy, modify, merge, publish, distribute, sublicense,
   and/or sell copies of the Software, and to permit persons to whom the
   Software is furnished to do so, subject to the following conditions:

   The above copyright notice and this permission notice shall be included in
   all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
   ROBERT ARMSTRONG BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
   IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
   CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

   Except as contained in this notice, the name of Robert Armstrong shall not be
   used in advertising or otherwise to promote the sale, use or other dealings
   in this Software without prior written authorization from Robert Armstrong.

   tks          task switch device
   mlc          multiline controller (aka TIP)

   21-May-13    RLA     New file

   OVERVIEW

   This module implements the IMP pseudo device - this hack takes care of two
   custom devices in the IMP hardware - device 041, which implements task 
   switching and the RDIMPN instruction, and device 42, which implements the
   AMIMLC ("am I a multiline controller") instruction. This module also contains
   a few miscellaneous routines which are used by the IMP support in general.  

   IMP state is maintained in a set of state variables:

        MLC             always zero (TIP flag)
        IEN             task interrupt enabled
        IRQ             task interrupt pending

   TODO
*/
#ifdef VM_IMPTIP
#include "h316_defs.h"                  // H316 emulator definitions
#include "h316_imp.h"                   // ARPAnet IMP/TIP definitions

/* esp32-imp: prototype for the link layer (h316_udp.c). */
t_bool udp_wait (const int32 *links, int32 nlinks, uint32 usec);

// Locals ...
uint16 imp_station  = IMP_STATION;      // IMP number (or address)
uint16 imp_ismlc    = 0;                // 1 for MLC (not yet implemented!)

// Externals from other parts of simh ...
extern uint16 dev_ext_int, dev_ext_enb; // current IRQ and IEN bit vectors
extern int32 PC;                        // current PC (for debug messages)
extern int32 stop_inst;                 // needed by IOBADFNC()

// Forward declarations ...
int32  imp_io      (int32 inst, int32 fnc, int32 dat, int32 dev);
t_stat imp_service (UNIT *uptr);
t_stat imp_reset   (DEVICE *dptr);
t_stat imp_show_station (FILE *st, UNIT *uptr, int32 val, CONST void *dp);
t_stat io_show_int (FILE *st, UNIT *uptr, int32 val, CONST void *dp);
t_stat imp_set_station (UNIT *uptr, int32 val, CONST char *cptr, void *dp);
t_stat io_set_int (UNIT *uptr, int32 val, CONST char *cptr, void *dp);



////////////////////////////////////////////////////////////////////////////////
//////////////////////   D A T A    S T R U C T U R E S   //////////////////////
////////////////////////////////////////////////////////////////////////////////

// IMP device information block ...
DIB imp_dib = { IMP, 2, IOBUS, IOBUS, INT_V_TASK, INT_V_NONE, &imp_io, 0 };

// IMP unit data (we have only one!) ...
UNIT imp_unit = { UDATA (&imp_service, 0, 0) };

// IMP device registers (for "EXAMINE IMP STATE") ...
REG imp_reg[] = {
  { FLDATA (MLC, imp_ismlc, 0), REG_RO },
  { FLDATA (IEN, dev_ext_enb, INT_V_TASK-INT_V_EXTD) },
  { FLDATA (IRQ, dev_ext_int, INT_V_TASK-INT_V_EXTD) },
  { NULL }
};

// IMP device modifiers (for "SET/SHOW IMP xxx") ...
MTAB imp_mod[] = {
  { MTAB_XTD|MTAB_VDV, 0, "NUM", "NUM", &imp_set_station, &imp_show_station, NULL },
  { 0 }
};

// IMP debugging flags (for "SET IMP DEBUG=xxx") ...
DEBTAB imp_debug[] = {
  {"WARN",  IMP_DBG_WARN},
  {"IO",    IMP_DBG_IOT},
  {0}
};

// And finally tie it all together ...
DEVICE imp_dev = {
  "IMP", &imp_unit, imp_reg, imp_mod,
  1, 0, 0, 0, 0, 0,
  NULL, NULL, &imp_reset, NULL, NULL, NULL,
  &imp_dib, DEV_DIS|DEV_DISABLE|DEV_DEBUG, 0, imp_debug, NULL, NULL
};



////////////////////////////////////////////////////////////////////////////////
//////////   I M P   I / O   A N D   S E R V I C E   R O U T I N E S  //////////
////////////////////////////////////////////////////////////////////////////////

// Set and clear the TASK IRQ and IEN ...
#define SET_TASK_IRQ()  SET_EXT_INT((1u << (imp_dib.inum - INT_V_EXTD)))
#define CLR_TASK_IRQ()  CLR_EXT_INT((1u << (imp_dib.inum - INT_V_EXTD)))
#define CLR_TASK_IEN()  CLR_EXT_ENB((1u << (imp_dib.inum - INT_V_EXTD)))

// IMP I/O routine ...
int32 imp_io (int32 inst, int32 fnc, int32 dat, int32 dev)
{
  if (dev == IMP) {
    if ((inst == ioOCP) && (fnc == 000)) {
      // TASK - just set the task interrupt request bit ...
      sim_debug(IMP_DBG_IOT, &imp_dev, "request task interrupt (PC=%06o)\n", PC-1);
      SET_TASK_IRQ();  return dat;
    } else if ((inst == ioINA) && ((fnc == 010) || (fnc == 000))) {
      // RDIMPN - return the IMP address and always skip ...
      sim_debug(IMP_DBG_IOT, &imp_dev, "read address (PC=%06o)\n", PC-1);
      return IOSKIP(imp_station);
    }
  } else if (dev == IMP+1) {
    if ((inst == ioSKS) && (fnc == 000)) {
      // AMIMLC - skip if this machine is an MLC ...
      sim_debug(IMP_DBG_IOT, &imp_dev, "skip on MLC (PC=%06o %s)\n", PC-1, imp_ismlc ? "SKIP" : "NOSKIP");
      if (imp_ismlc != 0) return IOSKIP(dat);  else return dat;
    }
  }

  // Anything else is an error...
  sim_debug(IMP_DBG_WARN, &imp_dev, "UNIMPLEMENTED I/O (PC=%06o, instruction=%o, function=%02o)\n", PC-1, inst, fnc);
  return IOBADFNC(dat);
}

// Unit service ...
t_stat imp_service (UNIT *uptr)
{
  return SCPE_OK;
}



////////////////////////////////////////////////////////////////////////////////
////////////////////////////   I D L E   W A I T   /////////////////////////////
////////////////////////////////////////////////////////////////////////////////

//   The IMP program has no WAIT instruction: when it has nothing to do it goes
// round its background loop, and the simulator burns a whole host CPU unless
// it is throttled.  SET CPU IDLE=addr names an instruction of that loop (03360,
// IRS BACKX, in IMP 3050 of Sep 1973).  When the CPU is about to execute it,
// has been once round the loop since the last interrupt, interrupts are on and
// none is pending, it calls imp_idle() instead.  We sleep until the first RTC
// update the program can notice (the clock interrupt, or a modem or host
// transmitter finishing) or until a message arrives on a modem line or on a
// host interface that is ready to receive, and count the time slept as
// instructions executed, running the events that fall in it.
//
//   With idling on, instructions and wall clock time are tied together at a
// fixed rate, the CPU register IDLEIPS (instructions a second), and the RTC
// counts at that rate rather than by simh's calibration.  A real 316 did about
// half a million; with the RTC at 20us (SET RTC INTERVAL=20) the program needs
// about a million not to miss clock interrupts, and the default is 5000000.  The instructions the program executes between
// two waits take next to no time here, and the next wait is that much longer;
// should it get ahead of the wall clock by more than a few milliseconds
// without idling (busy, or the idle address is wrong), the RTC service waits
// for the wall clock (imp_pace()).  (Counting the time slept at the rate a
// calibration currently believes in leaves the calibration nothing to steer
// by, and it drifts.)
//
//   The receiver polls and the console keyboard poll are counted in
// instructions; they stand still while we sleep (a message ends the sleep
// anyway) and go on afterwards.

extern t_stat mi_rx_service (UNIT *uptr);
extern t_stat hi_rx_service (UNIT *uptr);
extern t_stat tti_svc (UNIT *uptr);
extern UNIT rtc_unit;
extern uint32 rtc_count, rtc_quantum, rtc_interval;
extern uint32 cpu_idle_ips;

#define IDLE_MAXPOLL    16              // most units we stop while idle
#define IDLE_MAXWAIT    100000.0        // longest sleep (microseconds)
#define IDLE_MAXLAG     100000.0        // more ahead or behind: start afresh (microseconds)
#define IDLE_AHEAD      5000.0          // how far ahead imp_pace() lets it run (microseconds)

static double idle_wall0 = 0.0;         // a wall clock time (microseconds) ...
static double idle_inst0 = 0.0;         // ... and the instruction time that goes with it

// The wall clock in microseconds ...
static double imp_idle_now (void)
{
  struct timespec t;
  sim_rtcn_get_time(&t, 0);
  return t.tv_sec * 1000000.0 + t.tv_nsec / 1000.0;
}

// How far (microseconds) the simulation is behind the wall clock ...
static double imp_idle_lag (void)
{
  //   Negative if it is ahead.  If the two have drifted far apart (the program
  // was busy for a long time, the simulator was stopped, the host was busy)
  // they are tied together afresh.
  double now = imp_idle_now(), lag;
  lag = now - idle_wall0 - (sim_gtime() - idle_inst0) * 1000000.0 / cpu_idle_ips;
  if ((idle_wall0 == 0.0) || (lag > IDLE_MAXLAG) || (lag < -IDLE_MAXLAG)) {
    idle_wall0 = now;  idle_inst0 = sim_gtime();  lag = 0.0;
  }
  return lag;
}

// Instructions from one RTC update to the next ...
int32 imp_rtc_wait (void)
{
  return (int32) ((double) cpu_idle_ips * rtc_interval * rtc_quantum / 1000000.0 + 0.5);
}

// Count instructions as executed, running the events that fall in them ...
static t_stat imp_idle_run (double n)
{
  t_stat r = SCPE_OK;  int32 step;
  while ((n >= 1.0) && (r == SCPE_OK)) {
    step = ((double) sim_interval < n) ? sim_interval : (int32) n;
    if (step < 0) step = 0;
    sim_interval -= step;  n -= step;
    if (sim_interval <= 0) r = sim_process_event();
  }
  return r;
}

// Keep a busy CPU from running ahead of the wall clock (the RTC calls this) ...
void imp_pace (void)
{
  int32 links[MI_NUM+HI_NUM];  uint32 nlinks = 0;  double lag = imp_idle_lag();
  if (lag >= -IDLE_AHEAD) return;
  mi_idle_info(links, &nlinks, rtc_quantum);
  hi_idle_info(links, &nlinks, rtc_quantum);
  udp_wait(links, nlinks, (uint32) -lag);
}

// Sleep until there is something to do ...
t_stat imp_idle (void)
{
  UNIT *polls[IDLE_MAXPOLL];  int32 left[IDLE_MAXPOLL], links[MI_NUM+HI_NUM];
  uint32 npoll = 0, nlinks, i, j, k;  DEVICE *dptr;  UNIT *uptr;
  double ipus = cpu_idle_ips / 1000000.0, dist, wait;
  t_bool input = FALSE;  t_stat r = SCPE_OK;

  // Stop the polls ...
  for (i = 0;  (dptr = sim_devices[i]) != NULL;  ++i) {
    for (j = 0;  j < dptr->numunits;  ++j) {
      uptr = dptr->units + j;
      if (((uptr->action == &mi_rx_service) || (uptr->action == &hi_rx_service) || (uptr->action == &tti_svc))
          && sim_is_active(uptr) && (npoll < IDLE_MAXPOLL)) {
        left[npoll] = sim_activate_time(uptr) - 1;  polls[npoll++] = uptr;
        sim_cancel(uptr);
      }
    }
  }

  // Sleep, a noticeable RTC update at a time, while the CPU has nothing to do ...
  while ((r == SCPE_OK) && !input && cpu_idle_ok()) {
    nlinks = 0;
    k = mi_idle_info(links, &nlinks, rtc_quantum);
    j = hi_idle_info(links, &nlinks, rtc_quantum);
    if (j < k) k = j;
    j = (0400 - (rtc_count & 0377) + rtc_quantum - 1) / rtc_quantum;
    if (j < k) k = j;
    if (sim_is_active(&rtc_unit))
      dist = (double) (sim_activate_time(&rtc_unit) - 1)
             + (double) (k - 1) * imp_rtc_wait();
    else
      dist = sim_interval;
    wait = (dist / ipus) - imp_idle_lag();
    if (wait > IDLE_MAXWAIT) wait = IDLE_MAXWAIT;
    if (wait > 0.0) input = udp_wait(links, nlinks, (uint32) wait);
    r = imp_idle_run(imp_idle_lag() * ipus);
  }

  // And let the polls go on (at once, if a message is waiting) ...
  for (i = 0;  i < npoll;  ++i)
    sim_activate(polls[i], (input && (polls[i]->action != &tti_svc)) ? 0 : left[i]);
  return r;
}



////////////////////////////////////////////////////////////////////////////////
///////////////   D E V I C E   A C T I O N   C O M M A N D S   ////////////////
////////////////////////////////////////////////////////////////////////////////

// Reset routine ...
t_stat imp_reset (DEVICE *dptr)
{
  // The simh RESET command clears both the interrupt request and enable...
  CLR_TASK_IRQ();  CLR_TASK_IEN();
  return SCPE_OK;
}



////////////////////////////////////////////////////////////////////////////////
/////////   D E V I C E   S E T   A N D   S H O W   C O M M A N D S   //////////
////////////////////////////////////////////////////////////////////////////////

// Show the station number ...
t_stat imp_show_station (FILE *st, UNIT *uptr, int32 val, CONST void *desc)
{
  fprintf(st,"station=%d", imp_station);
  return SCPE_OK;
}

// Set the station number ...
t_stat imp_set_station (UNIT *uptr, int32 val, CONST char *cptr, void *dp)
{
  uint32 newnum;  t_stat sts;
  if (cptr == NULL) return SCPE_ARG;
  newnum = get_uint (cptr, 10, 9999, &sts);
  if (newnum == 0) return SCPE_ARG;
  imp_station = newnum;
  return SCPE_OK;
}

#endif // #ifdef VM_IMPTIP from the very top
