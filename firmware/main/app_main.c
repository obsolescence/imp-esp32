/* app_main.c — esp32-imp: the BBN/Honeywell 316 IMP simulator on ESP32-S3.
 *
 * Boot order:
 *   platform_console_init  USB console, prompt queue, teletype ring
 *   scpt_init              SIMH core basics (sim_eval, default device)
 *   flashfs_init           "simhfs" flash partition (defaults on first boot)
 *   platform_wifi_init     station WiFi from NVS (WIFI command sets it)
 *   stream_init            TCP :1968 prompt, TCP :23 teletype
 *   scpt_boot              run flash file boot.simh (its GO starts the IMP)
 *   scpt_prompt_loop       the imp> prompt (after the sim stops)
 */

#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "platform.h"
#include "scpt.h"

/* The simulator runs on core 1 (M0: keep WiFi/lwIP/console on core 0 from
   preempting the CPU loop; core 1 is otherwise idle). */
static void sim_task (void *arg)
{
(void) arg;
scpt_boot ();
scpt_prompt_loop ();
}

void app_main (void)
{
platform_console_init ();
console_printf ("\nesp32-imp: BBN/Honeywell 316 IMP simulator (SIMH H316) on ESP32-S3\n");
console_printf ("prompt: USB or TCP :1968   IMP teletype: USB (after GO) or TCP :23   ^E = back to prompt\n\n");
scpt_init ();
flashfs_init ();
platform_wifi_init ();
stream_init (STREAM_PROMPT, 1968, "\r\nesp32-imp prompt - type HELP\r\n");
stream_init (STREAM_TTY, 23, "\r\nesp32-imp IMP teletype\r\n");
xTaskCreatePinnedToCore (sim_task, "sim", 16384, NULL, 10, NULL, 1);
}
