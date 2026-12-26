/* platform_esp32.c — ESP32 backend for the platform seam of esp32-imp.
 *
 * Two character streams share the USB console port (UART0 via the
 * devkit's CP2102 bridge, 115200 8N1):
 *
 *   STREAM_PROMPT   the mini-SCP prompt       (TCP port 1968)
 *   STREAM_TTY      the IMP teletype, TTY 004 (TCP port 23)
 *
 * The USB port shows one at a time: it starts on the prompt; `GO`/`RUN`
 * switches it to the teletype (as SIMH does), and Ctrl-E (^E) switches
 * it back to the prompt and stops the simulation.  The two TCP ports
 * are always separate: port 1968 is prompt-only, port 23 teletype-only.
 *
 * Output: console_printf -> USB (when in prompt mode) + all 1968 clients.
 *         tty_console_putc -> USB (when in tty mode) + all 23 clients.
 * Input:  USB chars go to the stream the USB port is on (^E handled here
 *         when on the teletype); 1968 clients feed the prompt queue;
 *         23 clients feed the teletype ring.
 */

#include <stdio.h>
#include <unistd.h>
#include <stdarg.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"

#include "lwip/sockets.h"

#include "sim_defs.h"
#include "scp.h"                        /* stop_cpu */
#include "platform.h"
#include "scpt.h"                       /* scpt_status_text */

static QueueHandle_t rxq;               /* prompt input queue */
static volatile int usb_mode = STREAM_PROMPT;

/* teletype input ring (pushes from the USB reader task and TCP client
 * tasks; the sim polls it from the SIMH CPU loop) */
#define TTYQ_SIZE 512
static volatile uint8_t ttyq[TTYQ_SIZE];
static volatile unsigned int ttyq_w, ttyq_r;
static portMUX_TYPE ttyq_mux = portMUX_INITIALIZER_UNLOCKED;

int tty_console_input_push (int c)
{
int ok = -1;

taskENTER_CRITICAL (&ttyq_mux);
if ((ttyq_w - ttyq_r) < TTYQ_SIZE) {
    ttyq[ttyq_w % TTYQ_SIZE] = (uint8_t) c;
    ttyq_w++;
    ok = 0;
    }
taskEXIT_CRITICAL (&ttyq_mux);
return ok;
}

int tty_console_getc (void)
{
int c = -1;

taskENTER_CRITICAL (&ttyq_mux);
if (ttyq_r != ttyq_w) {
    c = ttyq[ttyq_r % TTYQ_SIZE];
    ttyq_r++;
    }
taskEXIT_CRITICAL (&ttyq_mux);
return c;
}

static void rx_task (void *arg)
{
char c;

(void) arg;
for (;;) {
    if (read (0, &c, 1) == 1) {
        if (usb_mode == STREAM_PROMPT)
            platform_console_input_push ((unsigned char) c);
        else if (c == 0x05) {           /* ^E: stop, back to the prompt */
            stop_cpu = TRUE;
            usb_mode = STREAM_PROMPT;
            }
        else
            tty_console_input_push ((unsigned char) c);
        }
    else
        vTaskDelay (1);                 /* no input: yield, don't spin */
    }
}

void platform_console_init (void)
{
setvbuf (stdout, NULL, _IONBF, 0);      /* chars out immediately */
rxq = xQueueCreate (256, 1);
xTaskCreatePinnedToCore (rx_task, "cons_rx", 3072, NULL, 5, NULL, 0);
}

/* ---- prompt stream input ---- */

int platform_console_input_push (int c)
{
char b = (char) c;

if (rxq == NULL)
    return -1;
return (xQueueSend (rxq, &b, 0) == pdTRUE) ? 0 : -1;
}

int platform_console_getc (void)
{
char c;

if (xQueueReceive (rxq, &c, 0) == pdTRUE)
    return (unsigned char) c;
return -1;
}

/* ---- prompt stream output ---- */

void platform_console_putc (int c)
{
if (c == '\n') {
    if (usb_mode == STREAM_PROMPT) {
        putchar ('\r');                 /* teletype CRLF on the USB console */
        fflush (stdout);
        }
    stream_send_char (STREAM_PROMPT, '\r');
    }
if (usb_mode == STREAM_PROMPT) {
    putchar (c);
    fflush (stdout);
    }
stream_send_char (STREAM_PROMPT, c);
}

void console_vprintf (const char *fmt, va_list ap)
{
char buf[256];
int n = vsnprintf (buf, sizeof (buf), fmt, ap);
int i;

if (n < 0)
    return;
if (n >= (int) sizeof (buf))
    n = (int) sizeof (buf) - 1;         /* truncate overlong lines */
for (i = 0; i < n; i++)
    platform_console_putc ((unsigned char) buf[i]);
}

void console_printf (const char *fmt, ...)
{
va_list ap;

va_start (ap, fmt);
console_vprintf (fmt, ap);
va_end (ap);
}

/* ---- teletype stream output ---- */

void tty_console_putc (int c)
{
if (usb_mode == STREAM_TTY) {
    putchar (c);
    fflush (stdout);
    }
stream_send_char (STREAM_TTY, c);
}

/* ---- USB mode ---- */

void platform_usb_set_mode (int stream)
{
usb_mode = stream;
}

int platform_usb_mode (void)
{
return usb_mode;
}

/* ---- time ---- */

uint64_t platform_time_us (void)
{
return (uint64_t) esp_timer_get_time ();
}

uint32_t platform_time_ms (void)
{
return (uint32_t) (esp_timer_get_time () / 1000);
}

/* ---- console_puts: a whole string to the prompt stream ---- */

void console_puts (const char *s)
{
while (*s)
    platform_console_putc ((unsigned char) *s++);
}

/* ---- the status push: scpt_status_text() to the zoo by UDP, once a second ----
 *
 * boot.simh says `status dest <ip> <port>` (the zoo's config emitter writes
 * it); 0.0.0.0 / port 0 turns it off.  The text is the zoo's H316_STATUS
 * format (see scpt.c); cages/esp32imp reads it. */

static volatile uint32 sp_addr;          /* network order; port 0 = off */
static uint16 sp_port;
static int sp_started;

static void status_push_task (void *arg)
{
static char buf[1536];
struct sockaddr_in sa;
int sock = socket (AF_INET, SOCK_DGRAM, 0);

(void) arg;
memset (&sa, 0, sizeof (sa));
sa.sin_family = AF_INET;
for (;;) {
    vTaskDelay (pdMS_TO_TICKS (1000));
    if ((sp_port == 0) || (sock < 0))
        continue;
    sa.sin_addr.s_addr = sp_addr;
    sa.sin_port = htons (sp_port);
    {
    int n = scpt_status_text (buf, sizeof (buf));
    if (n > 0)
        sendto (sock, buf, n, 0, (struct sockaddr *) &sa, sizeof (sa));
    }
    }
}

void platform_status_dest (const char *ip, int port)
{
unsigned a, b, c, d;
uint8_t oct[4];

if ((ip == NULL) || (port <= 0) || (port > 65535) ||
    (sscanf (ip, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) ||
    (a > 255) || (b > 255) || (c > 255) || (d > 255)) {
    sp_port = 0;                         /* off */
    console_printf ("status push off\n");
    return;
    }
oct[0] = (uint8_t) a; oct[1] = (uint8_t) b; oct[2] = (uint8_t) c; oct[3] = (uint8_t) d;
{
uint32 v;
memcpy (&v, oct, 4);
sp_addr = v;
}
sp_port = (uint16) port;
if (!sp_started) {
    sp_started = 1;
    xTaskCreatePinnedToCore (status_push_task, "statpush", 3072, NULL, 4, NULL, 0);
    }
console_printf ("status push to %s %d\n", ip, port);
}

/* where the status push goes now: "a.b.c.d" in ip (at least 16 bytes) and the
 * port; port 0 when the push is off (SAVE writes the line back) */
void platform_status_dest_get (char *ip, int *port)
{
uint32 a = sp_addr;
uint8_t oct[4];

memcpy (oct, &a, 4);
sprintf (ip, "%u.%u.%u.%u", (unsigned) oct[0], (unsigned) oct[1], (unsigned) oct[2], (unsigned) oct[3]);
*port = (int) sp_port;
}
