/* host_platform.c — the platform seam on the build machine (for the
 * hosttest harness: runs the SAME simh core + mini-SCP without a board).
 */
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>

#include "platform.h"

int platform_console_getc (void) { return -1; }
void platform_console_putc (int c) { putchar (c); fflush (stdout); }
void platform_console_init (void) { }
int platform_console_input_push (int c) { (void) c; return 0; }

void tty_console_putc (int c) { fputc (c, stderr); }
int tty_console_getc (void) { return -1; }
int tty_console_input_push (int c) { (void) c; return 0; }

void console_vprintf (const char *fmt, va_list ap) { vprintf (fmt, ap); fflush (stdout); }
void console_printf (const char *fmt, ...)
{ va_list ap; va_start (ap, fmt); vprintf (fmt, ap); va_end (ap); fflush (stdout); }
void console_puts (const char *s) { fputs (s, stdout); fflush (stdout); }

/* the UDP status push is a board feature; the hosttest has no socket */
void platform_status_dest (const char *ip, int port) { (void) ip; (void) port; }
void platform_status_dest_get (char *ip, int *port) { if (ip) ip[0] = 0; if (port) *port = 0; }

uint64_t platform_time_us (void)
{
struct timespec ts;
clock_gettime (CLOCK_MONOTONIC, &ts);
return (uint64_t) ts.tv_sec * 1000000ULL + (uint64_t) (ts.tv_nsec / 1000);
}
uint32_t platform_time_ms (void) { return (uint32_t) (platform_time_us () / 1000); }

void platform_usb_set_mode (int stream) { (void) stream; }
int platform_usb_mode (void) { return 0; }

void stream_init (int stream, int port, const char *greeting)
{ (void) stream; (void) port; (void) greeting; }
int stream_client_count (int stream) { (void) stream; return 0; }
void stream_send_char (int stream, int c) { (void) stream; (void) c; }

void platform_wifi_init (void) { }
int platform_wifi_set_creds (const char *s, const char *p) { (void) s; (void) p; return -1; }
int platform_wifi_connected (void) { return 0; }
const char *platform_wifi_ssid (void) { return ""; }
const char *platform_wifi_ip (void) { return ""; }
int platform_wifi_rssi (void) { return 0; }
