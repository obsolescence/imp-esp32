/* host shim: lwIP sockets == POSIX sockets */
#ifndef HOST_LWIP_SOCKETS_H
#define HOST_LWIP_SOCKETS_H
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <errno.h>
#endif
