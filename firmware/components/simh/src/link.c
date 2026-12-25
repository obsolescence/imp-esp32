/* link.c — the link layer: a UDP datagram implementation of the SIMH TMXR
 * packet-line API that h316_udp.c calls.
 *
 * h316_udp.c wraps each IMP message in the UDP_PACKET header (magic 'H316',
 * sequence, count, words) and hands it to the TMXR "packet line" calls:
 *
 *   tmxr_open_master()     parse the linkinfo string, open + bind a UDP socket
 *   tmxr_poll_conn()       no-op (UDP has no connection)
 *   tmxr_put_packet_ln()   sendto()
 *   tmxr_poll_rx()         recvfrom() into the line's packet buffer
 *   tmxr_get_packet_ln()   hand the received packet out
 *   tmxr_detach_ln()       close the socket
 *   tmxr_rqln()            is a packet waiting?
 *   tmxr_set_line_loopback()
 *
 * plus sim_write_sock() (h316_udp's send-outside-run path) and
 * sim_parse_addr() (udp_parse_remote's host:port parser).
 *
 * The linkinfo string built by h316_udp.c is:
 *   "Buffer=%d,Line=%d,%s,UDP,Connect=%s"   (local port, "host:port")
 */

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>

#include "sim_defs.h"
#include "scp.h"
#include "sim_tmxr.h"
#include "platform.h"

#include "lwip/sockets.h"
#include "lwip/inet.h"

#define LINK_MAX    16

typedef struct {
    TMLN              *lp;
    struct sockaddr_in remote;
    t_bool             used;
    } LINK;

static LINK links[LINK_MAX];

static LINK *link_of (TMLN *lp)
{
int i;

for (i = 0; i < LINK_MAX; i++)
    if (links[i].used && (links[i].lp == lp))
        return &links[i];
return NULL;
}

/* host:port → sockaddr_in.  Numeric IPv4 or a hostname (getaddrinfo). */

static int resolve_addr (const char *hostport, struct sockaddr_in *sa)
{
char host[96], port[16];
const char *colon = strrchr (hostport, ':');
size_t hlen;

if (colon == NULL)
    return -1;
hlen = (size_t) (colon - hostport);
if (hlen >= sizeof (host))
    return -1;
memcpy (host, hostport, hlen);
host[hlen] = 0;
strncpy (port, colon + 1, sizeof (port) - 1);
port[sizeof (port) - 1] = 0;
memset (sa, 0, sizeof (*sa));
sa->sin_family = AF_INET;
sa->sin_port = htons ((uint16_t) atoi (port));
if (inet_aton (host, &sa->sin_addr) == 0) {
    struct addrinfo hints, *res = NULL;
    memset (&hints, 0, sizeof (hints));
    hints.ai_family = AF_INET;
    if (getaddrinfo (host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;
    sa->sin_addr = ((struct sockaddr_in *) res->ai_addr)->sin_addr;
    freeaddrinfo (res);
    }
return 0;
}

/* sim_parse_addr — the subset udp_parse_remote needs:
 *   "host:port" | "host" | ":port"  (default host applies when empty).
 * Returns 0 on success. */

int sim_parse_addr (const char *cptr, char *host, size_t hostlen,
                    const char *default_host, char *port, size_t port_len,
                    const char *default_port, const char *validate_addr)
{
const char *colon;
size_t hlen;
(void) validate_addr;

if (cptr == NULL)
    return -1;
colon = strrchr (cptr, ':');
if (colon != NULL) {
    hlen = (size_t) (colon - cptr);
    if (hlen >= hostlen)
        return -1;
    memcpy (host, cptr, hlen);
    host[hlen] = 0;
    strncpy (port, colon + 1, port_len - 1);
    port[port_len - 1] = 0;
    }
else {
    if (strlen (cptr) >= hostlen)
        return -1;
    strcpy (host, cptr);
    if (default_port != NULL)
        strncpy (port, default_port, port_len - 1);
    else
        port[0] = 0;
    }
if (host[0] == 0) {
    if (default_host == NULL)
        return -1;
    strncpy (host, default_host, hostlen - 1);
    host[hostlen - 1] = 0;
    }
return 0;
}

/* sim_write_sock — used by udp_send when the sim is not running. */

int sim_write_sock (SOCKET sock, const char *msg, int nbytes)
{
return (int) send (sock, msg, (size_t) nbytes, 0);
}

/* ---- the TMXR packet-line calls ---- */

t_stat tmxr_open_master (TMXR *mp, CONST char *cptr)
{
char buf[256], *tok;
int line = 0, bufsize = 0, fd, i, lport = 0;
char dest[128] = "";
TMLN *lp;
LINK *st;
struct sockaddr_in sa;

strncpy (buf, cptr, sizeof (buf) - 1);
buf[sizeof (buf) - 1] = 0;

/* "Buffer=%d,Line=%d,<lport>,UDP,Connect=<host:port>" */
for (tok = strtok (buf, ","); tok != NULL; tok = strtok (NULL, ",")) {
    if (strncmp (tok, "Buffer=", 7) == 0)
        bufsize = atoi (tok + 7);
    else if (strncmp (tok, "Line=", 5) == 0)
        line = atoi (tok + 5);
    else if (strncmp (tok, "Connect=", 8) == 0)
        strncpy (dest, tok + 8, sizeof (dest) - 1);
    else if ((tok[0] >= '0') && (tok[0] <= '9'))
        lport = atoi (tok);
    }

if ((line < 0) || (line >= (int) mp->lines)) {
    sim_printf ("link: bad line %d\n", line);
    return SCPE_ARG;
    }
if (dest[0] == 0) {
    sim_printf ("link: no remote address\n");
    return SCPE_ARG;
    }
if (resolve_addr (dest, &sa) != 0) {
    sim_printf ("link: cannot resolve %s\n", dest);
    return SCPE_ARG;
    }

lp = mp->ldsc + line;
if (lp->conn)                             /* already open: close first */
    tmxr_detach_ln (lp);

fd = socket (AF_INET, SOCK_DGRAM, 0);
if (fd < 0) {
    sim_printf ("link: socket() failed (%d)\n", errno);
    return SCPE_OPENERR;
    }
i = 1;
setsockopt (fd, SOL_SOCKET, SO_REUSEADDR, &i, sizeof (i));
{
struct sockaddr_in loc;
memset (&loc, 0, sizeof (loc));
loc.sin_family = AF_INET;
loc.sin_addr.s_addr = htonl (INADDR_ANY);
loc.sin_port = htons ((uint16_t) lport);
if (bind (fd, (struct sockaddr *) &loc, sizeof (loc)) < 0) {
    sim_printf ("link: bind port %d failed (%d)\n", lport, errno);
    close (fd);
    return SCPE_OPENERR;
    }
}

st = NULL;
for (i = 0; i < LINK_MAX; i++) {
    if (!links[i].used) {
        st = &links[i];
        break;
        }
    }
if (st == NULL) {
    sim_printf ("link: no free link slot\n");
    close (fd);
    return SCPE_MEM;
    }
st->used = TRUE;
st->lp = lp;
st->remote = sa;

lp->sock = fd;
lp->conn = 1;
lp->datagram = TRUE;
lp->packet = TRUE;
lp->rcve = FALSE;
lp->mp = mp;
if ((bufsize > 0) && (lp->rxpb == NULL)) {
    lp->rxpb = (uint8 *) malloc ((size_t) bufsize);
    lp->rxpbsize = (lp->rxpb != NULL) ? (uint32) bufsize : 0;
    }
lp->rxpboffset = 0;
return SCPE_OK;
}

int32 tmxr_poll_conn (TMXR *mp)
{
(void) mp;
return 0;
}

t_stat tmxr_put_packet_ln (TMLN *lp, const uint8 *buf, size_t size)
{
LINK *st = link_of (lp);

if (st == NULL)
    return SCPE_UNATT;
if (lp->loopback) {                       /* line loopback: local echo */
    if ((lp->rxpb != NULL) && (size <= lp->rxpbsize)) {
        memcpy (lp->rxpb, buf, size);
        lp->rxpboffset = (uint32) size;
        }
    return SCPE_OK;
    }
if (sendto (lp->sock, buf, size, 0, (struct sockaddr *) &st->remote,
            sizeof (st->remote)) < 0) {
    /* A UDP link has no carrier: errors (port unreachable) are lost
     * packets, not a broken link (see h316_udp.c's udp_send). */
    return SCPE_OK;
    }
lp->txpcnt++;
return SCPE_OK;
}

void tmxr_poll_rx (TMXR *mp)
{
int i;

for (i = 0; i < (int) mp->lines; i++) {
    TMLN *lp = mp->ldsc + i;
    int n;

    if (!lp->conn || (lp->sock == INVALID_SOCKET) || !lp->rcve)
        continue;
    if (lp->rxpboffset != 0)              /* one pending packet is enough */
        continue;
    if (lp->rxpb == NULL)
        continue;
    n = (int) recvfrom (lp->sock, lp->rxpb, lp->rxpbsize, MSG_DONTWAIT,
                        NULL, NULL);
    if (n > 0) {
        lp->rxpboffset = (uint32) n;
        lp->rxpcnt++;
        }
    /* n < 0: EWOULDBLOCK or a datagram error — ignore and carry on */
    }
}

t_stat tmxr_get_packet_ln (TMLN *lp, const uint8 **pbuf, size_t *psize)
{
if (lp->rxpboffset > 0) {
    *pbuf = lp->rxpb;
    *psize = (size_t) lp->rxpboffset;
    lp->rxpboffset = 0;
    return SCPE_OK;
    }
*pbuf = NULL;
*psize = 0;
return SCPE_OK;
}

int32 tmxr_rqln (const TMLN *lp)
{
return (lp->rxpboffset > 0) ? (int32) lp->rxpboffset : 0;
}

t_stat tmxr_detach_ln (TMLN *lp)
{
LINK *st = link_of (lp);

if (st != NULL)
    st->used = FALSE;
if (lp->sock != INVALID_SOCKET) {
    close (lp->sock);
    lp->sock = INVALID_SOCKET;
    }
lp->conn = 0;
lp->rxpboffset = 0;
return SCPE_OK;
}

t_stat tmxr_set_line_loopback (TMLN *lp, t_bool enable_loopback)
{
lp->loopback = enable_loopback;
return SCPE_OK;
}
