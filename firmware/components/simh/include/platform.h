/* platform.h — the platform seam of the esp32-imp build.
 *
 * The portable SIMH core calls these; the backends live in main/.
 * Two character streams: the mini-SCP prompt console (STREAM_PROMPT)
 * and the IMP teletype, TTY device 004 (STREAM_TTY).
 */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdint.h>
#include <stdarg.h>

#define STREAM_PROMPT   0
#define STREAM_TTY      1

/* ---- prompt console (mini-SCP) ---- */
int      platform_console_getc (void);          /* -1: nothing waiting */
void     platform_console_putc (int c);
void     platform_console_init (void);
int      platform_console_input_push (int c);   /* prompt input from any source */

/* ---- IMP teletype (TTY device 004) ---- */
void     tty_console_putc (int c);              /* one output char */
int      tty_console_getc (void);               /* -1: nothing waiting */
int      tty_console_input_push (int c);

/* ---- prompt output funnel ---- */
void     console_printf (const char *fmt, ...);
void     console_vprintf (const char *fmt, va_list ap);
void     console_puts (const char *s);

/* ---- time ---- */
uint64_t platform_time_us (void);
uint32_t platform_time_ms (void);

/* ---- USB console mode (which stream the USB port is attached to) ---- */
void     platform_usb_set_mode (int stream);
int      platform_usb_mode (void);

/* ---- TCP console streams (port 1968 = prompt, port 23 = teletype) ---- */
void     stream_init (int stream, int port, const char *greeting);
int      stream_client_count (int stream);
void     stream_send_char (int stream, int c);

/* ---- WiFi ---- */
void     platform_wifi_init (void);
int      platform_wifi_set_creds (const char *ssid, const char *pass);
int      platform_wifi_connected (void);
const char *platform_wifi_ssid (void);
const char *platform_wifi_ip (void);
int      platform_wifi_rssi (void);

/* ---- status push: the H316_STATUS text by UDP, once a second ---- */
void     platform_status_dest (const char *ip, int port);
void     platform_status_dest_get (char *ip, int *port);

/* ---- flash filesystem ("simhfs" partition) ---- */
void     flashfs_init (void);
int      flashfs_list (void (*emit) (const char *name, unsigned long size));
int      flashfs_read_all (const char *name, char *buf, int bufsize, int *len);
int      flashfs_write (const char *name, const char *data, int len);
int      flashfs_exists (const char *name);
/* Streaming line reader for a flash file (large files, e.g. impcode.simh). */
typedef struct flash_file flash_file_t;
flash_file_t *flashfs_open (const char *name);
int      flashfs_getline (flash_file_t *f, char *line, int max);
void     flashfs_close (flash_file_t *f);

#endif /* PLATFORM_H */
