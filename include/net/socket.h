#ifndef CHAROS_NET_SOCKET_H
#define CHAROS_NET_SOCKET_H

/* 5.2: BSD/POSIX tarzı soket katmanı — TCP çekirdeği üstünde.
 * AF_INET + SOCK_STREAM. 127.0.0.1 (0x7F000001) için tamamen çekirdek
 * içi loopback (listen/connect/accept/send/recv); diğer adresler için
 * tcp.c pcb'leri (tcp_connect/tcp_send_data/tcp_recv_data) kullanılır. */

#include <stdint.h>

#define AF_INET      2
#define SOCK_STREAM  1
#define SOCK_DGRAM   2   /* 5.2e: UDP */
#define SOCK_O_NONBLOCK 0x800
#define SOCK_EINPROGRESS (-2)
#define SOCK_EAGAIN      (-3)
#define IP_LOOPBACK  0x7F000001u
#define IP_ANY       0u

#define SOCK_STATE_CLOSED      0
#define SOCK_STATE_LISTEN      1
#define SOCK_STATE_CONNECTING  2
#define SOCK_STATE_ESTABLISHED 3
#define SOCK_STATE_CLOSE_WAIT  4

#define SOCK_MAX     12
#define SOCK_BACKLOG_MAX 4
#define SOCK_RBUF    4096

/* 5.2c: poll/select hazir maskesi (POSIX degerleriyle ayni) */
#define SOCK_POLLIN   0x01
#define SOCK_POLLOUT  0x04
#define SOCK_POLLHUP  0x08
#define SOCK_POLLERR  0x10

void socket_init(void);

/* Tümü 0 tabanlı soket kimliği döner / alır; hata -1. */
int  sock_socket(int domain, int type, int proto);
int  sock_bind(int sid, uint32_t ip, uint16_t port);
int  sock_listen(int sid, int backlog);
int  sock_accept(int sid);
int  sock_connect(int sid, uint32_t ip, uint16_t port);
int  sock_send(int sid, const void* buf, int len);
int  sock_recv(int sid, void* buf, int len);
int  sock_close(int sid);
int  sock_state(int sid);
uint16_t sock_local_port(int sid);
int  sock_tcp_id(int sid); /* test/kanca: bağlı tcp pcb kimliği veya -1 */

/* 5.2c: olay hazirligi (0=hazir degil, bit maskesi) / gecersiz -1. */
int sock_poll(int sid, int events);
int sock_pending_accept(int sid);
/* 5.2d: fork/paylasim icin referans (ref=0 olunca gercek close) */
int sock_ref(int sid);
/* 5.2e: nonblocking bayragi + UDP olay/hazirlik */
int sock_set_nonblock(int sid, int on);
int sock_is_nonblock(int sid);
int sock_udp_pending(int sid);
int sock_sendto(int sid, const void* buf, int len, uint32_t ip, uint16_t port);
int sock_recvfrom(int sid, void* buf, int len, uint32_t* sip, uint16_t* sport);

#endif
