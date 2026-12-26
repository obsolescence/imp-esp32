/* streams.c — the two TCP console servers of esp32-imp.
 *
 *   STREAM_PROMPT  port 1968  the mini-SCP prompt (line input, echo is
 *                             the prompt's own output)
 *   STREAM_TTY     port 23    the IMP teletype (TTY device 004): raw
 *                             character stream, keystrokes in, printer out
 *
 * Up to 4 clients per stream, all sharing that stream. Per-client TX
 * ring, drop-on-full so a slow reader can never stall the machine.
 * No security by design (plain TCP, no auth), same as the PiDP-8 port.
 *
 * Input: prompt-stream bytes go to the prompt input queue
 * (platform_console_input_push), tty-stream bytes to the teletype ring
 * (tty_console_input_push). Output: stream_send_char() is called from
 * platform_console_putc() / tty_console_putc().
 *
 * All tasks pinned to core 0 (the sim runs there; core 1 is reserved
 * for the front-panel multiplexer later).
 */

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lwip/sockets.h"

#include "sim_defs.h"
#include "scp.h"                        /* stop_cpu, sim_is_running */
#include "platform.h"

#define MAXCLIENTS   4
#define RING_SIZE    2048                /* power of two; a GET/STATUS burst must fit (512 dropped chars) */

typedef struct {
    int fd;
    uint16_t wr, rd;
    char last;                           /* CRLF dedupe state */
    uint8_t active;
    uint8_t ring[RING_SIZE];
    } sc_client;

typedef struct {
    int port;
    const char *greeting;
    int tty;                             /* 1: teletype stream */
    volatile int up;
    sc_client c[MAXCLIENTS];
    portMUX_TYPE mux;
    } sc_stream;

static sc_stream streams[2] = {
    { 0, "esp32-imp prompt (port 1968)\r\n", 0, 0, {{0}}, portMUX_INITIALIZER_UNLOCKED },
    { 0, "esp32-imp IMP teletype\r\n",           1, 0, {{0}}, portMUX_INITIALIZER_UNLOCKED },
    };

/* ---------------- output fan-out ---------------- */

void stream_send_char (int stream, int ch)
{
sc_stream *s = &streams[stream];
int i;

if (!s->up)
    return;
portENTER_CRITICAL (&s->mux);
for (i = 0; i < MAXCLIENTS; i++) {
    sc_client *cl = &s->c[i];
    if (!cl->active)
        continue;
    if ((uint16_t) (cl->wr - cl->rd) >= RING_SIZE)
        continue;                        /* ring full: drop, never stall */
    cl->ring[cl->wr & (RING_SIZE - 1)] = (uint8_t) ch;
    cl->wr++;
    }
portEXIT_CRITICAL (&s->mux);
}

int stream_client_count (int stream)
{
sc_stream *s = &streams[stream];
int i, n = 0;

portENTER_CRITICAL (&s->mux);
for (i = 0; i < MAXCLIENTS; i++)
    if (s->c[i].active)
        n++;
portEXIT_CRITICAL (&s->mux);
return n;
}

/* ---------------- per-client task ---------------- */

static void client_task (void *arg)
{
int stream = ((int) (intptr_t) arg) >> 8;
int slot = ((int) (intptr_t) arg) & 0xff;
sc_stream *s = &streams[stream];
sc_client *cl = &s->c[slot];
char buf[64];
int r, n;

for (;;) {
    int progress = 0;
    uint16_t avail, len;

    portENTER_CRITICAL (&s->mux);
    avail = (uint16_t) (cl->wr - cl->rd);
    portEXIT_CRITICAL (&s->mux);

    if (avail > 0) {                     /* drain TX ring to the socket */
        uint16_t off = cl->rd & (RING_SIZE - 1);
        len = avail;
        if (off + len > RING_SIZE)
            len = RING_SIZE - off;
        n = send (cl->fd, cl->ring + off, len, MSG_DONTWAIT);
        if (n > 0) {
            cl->rd = (uint16_t) (cl->rd + n);
            progress = 1;
            }
        else if ((n < 0) && (errno != EWOULDBLOCK) && (errno != EINTR))
            break;
        }
    r = recv (cl->fd, buf, sizeof (buf), MSG_DONTWAIT);
    if (r > 0) {
        int j;
        progress = 1;
        for (j = 0; j < r; j++) {
            int c = (unsigned char) buf[j];
            if (!s->tty) {               /* prompt stream: CRLF is one submit */
                if ((c == '\n') && (cl->last == '\r'))
                    continue;
                cl->last = (char) c;
                if (c == 0x05) {         /* ^E: stop the simulation, like the USB console */
                    if (sim_is_running)
                        stop_cpu = TRUE;
                    continue;
                    }
                platform_console_input_push (c);
                }
            else
                tty_console_input_push (c);
            }
        }
    else if (r == 0)
        break;                           /* peer closed */
    else if ((errno != EWOULDBLOCK) && (errno != EINTR))
        break;
    if (!progress)
        vTaskDelay (1);
    }
close (cl->fd);
portENTER_CRITICAL (&s->mux);
cl->active = 0;
cl->wr = cl->rd = 0;
portEXIT_CRITICAL (&s->mux);
vTaskDelete (NULL);
}

/* ---------------- listener ---------------- */

static void listener_task (void *arg)
{
int stream = (int) (intptr_t) arg;
sc_stream *s = &streams[stream];
struct sockaddr_in sa;
int ls = -1, i;

ls = socket (AF_INET, SOCK_STREAM, 0);
if (ls < 0) {
    console_printf ("stream %d: socket failed\n", stream);
    vTaskDelete (NULL);
    return;
    }
i = 1;
setsockopt (ls, SOL_SOCKET, SO_REUSEADDR, &i, sizeof (i));
memset (&sa, 0, sizeof (sa));
sa.sin_family = AF_INET;
sa.sin_port = htons ((uint16_t) s->port);
sa.sin_addr.s_addr = htonl (INADDR_ANY);
if (bind (ls, (struct sockaddr *) &sa, sizeof (sa)) < 0) {
    console_printf ("stream %d: bind port %d failed\n", stream, s->port);
    close (ls);
    vTaskDelete (NULL);
    return;
    }
listen (ls, MAXCLIENTS);
console_printf ("net: stream %d listening on port %d\n", stream, s->port);

for (;;) {
    struct sockaddr_in peer;
    socklen_t plen = sizeof (peer);
    int fd = accept (ls, (struct sockaddr *) &peer, &plen);
    int slot = -1;

    if (fd < 0) {
        vTaskDelay (10);
        continue;
        }
    i = 1;
    setsockopt (fd, IPPROTO_TCP, TCP_NODELAY, &i, sizeof (i));
    setsockopt (fd, SOL_SOCKET, SO_KEEPALIVE, &i, sizeof (i));
    portENTER_CRITICAL (&s->mux);
    for (i = 0; i < MAXCLIENTS; i++) {
        if (!s->c[i].active) {
            slot = i;
            break;
            }
        }
    if (slot >= 0) {
        s->c[slot].active = 1;
        s->c[slot].fd = fd;
        s->c[slot].wr = s->c[slot].rd = 0;
        s->c[slot].last = 0;
        }
    portEXIT_CRITICAL (&s->mux);

    if (slot < 0) {
        static const char busy[] = "\r\nstream busy (max 4 clients)\r\n";
        send (fd, busy, sizeof (busy) - 1, MSG_DONTWAIT);
        close (fd);
        continue;
        }
    send (fd, s->greeting, strlen (s->greeting), MSG_DONTWAIT);
    xTaskCreatePinnedToCore (client_task, "strm_cli", 3072,
                             (void *) (intptr_t) ((stream << 8) | slot), 6, NULL, 0);
    }
}

void stream_init (int stream, int port, const char *greeting)
{
sc_stream *s = &streams[stream];

s->port = port;
if (greeting != NULL)
    s->greeting = greeting;
s->up = 1;
xTaskCreatePinnedToCore (listener_task, "strm_lstn", 3072,
                         (void *) (intptr_t) stream, 6, NULL, 0);
}
