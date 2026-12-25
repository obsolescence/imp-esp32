/* host_main.c — hosttest: run the esp32-imp SIMH core + mini-SCP on the
 * build machine.
 *
 * Uses the same sources as the firmware (components/simh + main/scpt.c)
 * except for the platform seam: stdout instead of UART/USB, plain files
 * instead of the simhfs flash partition.  The boot script runs for
 * SIM_RUN_SECS seconds (default 3), then ^E is simulated (stop_cpu), the
 * prompt comes back, and argv[2..] are executed as mini-SCP commands.
 *
 *   hosttest <simhfiles-dir> [command...]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

#include "platform.h"
#include "scpt.h"
#include "sim_defs.h"
#include "scp.h"
#include "h316_defs.h"

extern int32 PC_Global;

void host_flashfs_setdir (const char *dir);
extern volatile t_bool stop_cpu;
extern uint16 M[];
extern uint16 wdt_lights;
extern uint16 imp_station;
extern int32 dev_int;

static void on_alarm (int sig)
{
(void) sig;
stop_cpu = TRUE;                        /* like ^E: stop, back to prompt */
}

static void show_state (void)
{
console_printf ("--- state: pc=%06o lights=%06o station=%u dev_int=%06o time=%.0f\n",
                (unsigned) (PC & MMASK), (unsigned) wdt_lights,
                (unsigned) imp_station, (unsigned) dev_int, sim_gtime ());
console_printf ("--- M[0]=%06o M[02000]=%06o M[01005]=%06o M[03623]=%06o M[06512]=%06o\n",
                (unsigned) M[0], (unsigned) M[02000], (unsigned) M[01005],
                (unsigned) M[03623], (unsigned) M[06512]);
}

int main (int argc, char **argv)
{
int secs = 3;
const char *s = getenv ("SIM_RUN_SECS");
int i;

if (argc < 2) {
    fprintf (stderr, "usage: %s <simhfiles-dir> [command...]\n", argv[0]);
    return 2;
    }
if (s != NULL)
    secs = atoi (s);
host_flashfs_setdir (argv[1]);

scpt_init ();
flashfs_init ();
signal (SIGALRM, on_alarm);
alarm ((unsigned) secs);
scpt_boot ();                           /* boot.simh, GO ... (runs until alarm) */
console_printf ("\n=== hosttest: boot script returned (stopped) ===\n");
show_state ();
for (i = 2; i < argc; i++) {
    char buf[512];
    strncpy (buf, argv[i], sizeof (buf) - 1);
    buf[sizeof (buf) - 1] = 0;
    console_printf ("\nimp> %s\n", buf);
    scpt_exec_line (buf);
    }
show_state ();
return 0;
}
