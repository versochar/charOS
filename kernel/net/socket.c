/* 5.2: Soket katmanı (TCP + loopback). */
#include <net/socket.h>
#include <net/tcp.h>
#include <net/net.h>
#include <string.h>

struct socket {
    int used;
    int state;
    uint32_t lip, rip;
    uint16_t lport, rport;
    int peer;       /* loopback eş soketi veya -1 */
    int tcp_id;     /* tcp pcb veya -1 */
    int tcp_listener; /* pasif dinleme kimliği veya -1 */
    int backlog;
    int accept_q[SOCK_BACKLOG_MAX]; /* bekleyen sunucu uçları */
    int qn;
    uint8_t rbuf[SOCK_RBUF];
    int rlen, rpos;
    int refs;        /* 5.2d: fd referans sayisi (fork paylasimi) */
    int nonblock;    /* 5.2e: O_NONBLOCK bayragi */
    int is_udp;      /* 5.2e: SOCK_DGRAM */
    int udp_id;      /* 5.2e: net.c udp_sock kimligi veya -1 */
    uint32_t udp_src_ip;   /* 5.2f: son datagram kaynak IP */
    uint16_t udp_src_port; /* 5.2f: son datagram kaynak port */
};

/* 5.2e: net.c UDP kancalari (host testlerinde net.c link edilmezse 0) */
extern int udp_sock_open(uint16_t lport) __attribute__((weak));
extern int udp_sock_send(int s, uint32_t dst_ip, uint16_t dport, const uint8_t* data, int len) __attribute__((weak));
extern int udp_sock_recv(int s, uint8_t* out, int max) __attribute__((weak));
extern int udp_sock_recvfrom(int s, uint8_t* out, int max, uint32_t* sip, uint16_t* sport) __attribute__((weak));
extern int udp_sock_pending(int s) __attribute__((weak));
extern void udp_sock_close(int s) __attribute__((weak));
extern int udp_sock_set_port(int s, uint16_t lport) __attribute__((weak));

static struct socket socks[SOCK_MAX];
static uint16_t next_port = 40000;

void socket_init(void) {
    memset(socks, 0, sizeof(socks));
    for (int i = 0; i < SOCK_MAX; i++) {
        socks[i].peer = -1;
        socks[i].tcp_id = -1;
        socks[i].tcp_listener = -1;
    }
    next_port = 40000;
}

static int sid_ok(int sid) { return sid >= 0 && sid < SOCK_MAX && socks[sid].used; }

static uint16_t alloc_port(void) {
    uint16_t p = next_port++;
    if (next_port < 40000) next_port = 40000;
    return p;
}

static int sock_alloc(void) {
    for (int i = 0; i < SOCK_MAX; i++) {
        if (!socks[i].used) {
            memset(&socks[i], 0, sizeof(socks[i]));
            socks[i].used = 1;
            socks[i].peer = -1;
            socks[i].tcp_id = -1;
            socks[i].tcp_listener = -1;
            socks[i].refs = 1;
            socks[i].udp_id = -1;
            return i;
        }
    }
    return -1;
}

int sock_socket(int domain, int type, int proto) {
    (void)proto;
    if (domain != AF_INET) return -1;
    if (type != SOCK_STREAM && type != SOCK_DGRAM) return -1;
    int sid = sock_alloc();
    if (sid >= 0 && type == SOCK_DGRAM) socks[sid].is_udp = 1;
    return sid;
}

/* 5.2e: UDP icin tembel net.c kimligi */
static int udp_ensure(int sid) {
    struct socket* s = &socks[sid];
    if (!s->is_udp) return -1;
    if (s->lport == 0) s->lport = alloc_port();
    if (s->udp_id < 0) {
        if (!udp_sock_open) return -1;
        int id = udp_sock_open(s->lport);
        if (id < 0) return -1;
        s->udp_id = id;
    }
    return s->udp_id;
}

int sock_set_nonblock(int sid, int on) {
    if (!sid_ok(sid)) return -1;
    socks[sid].nonblock = on ? 1 : 0;
    return 0;
}

int sock_is_nonblock(int sid) {
    if (!sid_ok(sid)) return 0;
    return socks[sid].nonblock;
}

int sock_udp_pending(int sid) {
    if (!sid_ok(sid)) return 0;
    struct socket* s = &socks[sid];
    if (!s->is_udp) return 0;
    if (s->rlen - s->rpos > 0) return s->rlen - s->rpos;
    if (s->udp_id >= 0 && udp_sock_pending) return udp_sock_pending(s->udp_id);
    return 0;
}

int sock_bind(int sid, uint32_t ip, uint16_t port) {
    if (!sid_ok(sid)) return -1;
    struct socket* s = &socks[sid];
    if (s->state != SOCK_STATE_CLOSED) return -1;
    if (s->is_udp) {
        s->lip = ip;
        s->lport = port ? port : alloc_port();
        int u = udp_ensure(sid);
        if (u >= 0 && udp_sock_set_port) udp_sock_set_port(u, s->lport);
        s->state = SOCK_STATE_ESTABLISHED; /* UDP baglantisiz hazir */
        return 0;
    }
    s->lip = ip;
    s->lport = port ? port : alloc_port();
    return 0;
}

int sock_listen(int sid, int backlog) {
    if (!sid_ok(sid)) return -1;
    struct socket* s = &socks[sid];
    if (s->is_udp) return -1;
    if (s->state != SOCK_STATE_CLOSED || s->lport == 0) return -1;
    if (backlog <= 0) backlog = 1;
    if (backlog > SOCK_BACKLOG_MAX) backlog = SOCK_BACKLOG_MAX;
    s->backlog = backlog;
    s->qn = 0;
    /* 5.2b: gerçek ağ için tcp.c dinleyicisi de kur (aynı port) */
    if (s->tcp_listener < 0) {
        int tl = tcp_listen(s->lport, backlog);
        if (tl < 0) return -1;
        s->tcp_listener = tl;
    }
    s->state = SOCK_STATE_LISTEN;
    return 0;
}

int sock_accept(int sid) {
    if (!sid_ok(sid)) return -1;
    struct socket* s = &socks[sid];
    if (s->is_udp) return -1;
    if (s->state != SOCK_STATE_LISTEN) return -1;
    if (s->qn > 0) {
        int c = s->accept_q[0];
        for (int i = 1; i < s->qn; i++) s->accept_q[i - 1] = s->accept_q[i];
        s->qn--;
        return c;
    }
    /* 5.2b: gerçek ağdan tamamlanmış bağlantı? */
    if (s->tcp_listener >= 0) {
        int pcb = tcp_listener_accept(s->tcp_listener);
        if (pcb < 0) return -1;
        int nsid = sock_alloc();
        if (nsid < 0) { tcp_close_pcb(pcb); return -1; }
        struct socket* ns = &socks[nsid];
        ns->tcp_id = pcb;
        ns->lport = s->lport;
        ns->state = SOCK_STATE_ESTABLISHED;
        ns->peer = -1;
        return nsid;
    }
    return -1;
}

static void refresh_state(int sid) {
    struct socket* s = &socks[sid];
    if (s->tcp_id >= 0) {
        int ts = tcp_state(s->tcp_id);
        if (ts == TCP_STATE_ESTABLISHED) s->state = SOCK_STATE_ESTABLISHED;
        else if (ts == TCP_STATE_CLOSE_WAIT) s->state = SOCK_STATE_CLOSE_WAIT;
        else if (ts == TCP_STATE_CLOSED || ts < 0) {
            s->state = SOCK_STATE_CLOSED;
            s->tcp_id = -1;
        }
    }
}

int sock_connect(int sid, uint32_t ip, uint16_t port) {
    if (!sid_ok(sid) || port == 0) return -1;
    struct socket* s = &socks[sid];
    if (s->is_udp) {
        if (udp_ensure(sid) < 0 && !udp_sock_open) {
            /* host test: net.c yok, yalnizca loopback UDP */
        }
        s->rip = ip;
        s->rport = port;
        s->state = SOCK_STATE_ESTABLISHED;
        return 0;
    }
    if (s->state != SOCK_STATE_CLOSED) return -1;
    if (s->lport == 0) s->lport = alloc_port();
    if (ip == IP_LOOPBACK) {
        int l = -1;
        for (int i = 0; i < SOCK_MAX; i++) {
            if (!socks[i].used || socks[i].state != SOCK_STATE_LISTEN) continue;
            if (socks[i].lport != port) continue;
            if (socks[i].lip != IP_ANY && socks[i].lip != IP_LOOPBACK) continue;
            l = i; break;
        }
        if (l < 0) return -1;
        struct socket* ls = &socks[l];
        if (ls->qn >= ls->backlog) return -1;
        int ssid = sock_alloc();
        if (ssid < 0) return -1;
        struct socket* ss = &socks[ssid];
        ss->lip = IP_LOOPBACK;
        ss->rip = IP_LOOPBACK;
        ss->lport = port;
        ss->rport = s->lport;
        ss->peer = sid;
        ss->state = SOCK_STATE_ESTABLISHED;
        s->lip = IP_LOOPBACK;
        s->rip = IP_LOOPBACK;
        s->rport = port;
        s->peer = ssid;
        s->state = SOCK_STATE_ESTABLISHED;
        ls->accept_q[ls->qn++] = ssid;
        return 0;
    }
    int id = tcp_connect(ip, port);
    if (id < 0) return -1;
    s->tcp_id = id;
    s->rip = ip;
    s->rport = port;
    s->state = SOCK_STATE_CONNECTING;
    refresh_state(sid);
    return 0;
}

int sock_send(int sid, const void* buf, int len) {
    if (!sid_ok(sid) || !buf || len <= 0) return -1;
    struct socket* s = &socks[sid];
    refresh_state(sid);
    if (s->is_udp) {
        if (s->rport == 0) return -1;
        if (s->lport == 0) s->lport = alloc_port();
        if (s->rip == IP_LOOPBACK) {
            /* 5.2e: loopback UDP — hedef porttaki UDP soketine datagram */
            for (int i = 0; i < SOCK_MAX; i++) {
                if (i == sid || !socks[i].used || !socks[i].is_udp) continue;
                if (socks[i].lport != s->rport) continue;
                if (len > SOCK_RBUF) return -1;
                struct socket* d = &socks[i];
                memcpy(d->rbuf, buf, (size_t)len);
                d->rlen = len; d->rpos = 0;
                d->rip = IP_LOOPBACK;
                d->rport = s->lport;
                d->udp_src_ip = IP_LOOPBACK;
                d->udp_src_port = s->lport;
                return len;
            }
            return -1;
        }
        int u = udp_ensure(sid);
        if (u < 0 || !udp_sock_send) return -1;
        int r = udp_sock_send(u, s->rip, s->rport, (const uint8_t*)buf, len);
        return r >= 0 ? len : -1;
    }
    if (s->state != SOCK_STATE_ESTABLISHED &&
        s->state != SOCK_STATE_CLOSE_WAIT) return -1;
    if (s->peer >= 0) {
        if (!sid_ok(s->peer)) return -1;
        struct socket* p = &socks[s->peer];
        int room = SOCK_RBUF - p->rlen;
        if (len > room) return -1;
        memcpy(p->rbuf + p->rlen, buf, (size_t)len);
        p->rlen += len;
        return len;
    }
    if (s->tcp_id >= 0) {
        int total = 0;
        const char* p = (const char*)buf;
        while (total < len) {
            int chunk = len - total;
            if (chunk > TCP_MSS) chunk = TCP_MSS;
            int w = tcp_send_data(s->tcp_id, p + total, chunk);
            if (w <= 0) break;
            total += w;
        }
        return total > 0 ? total : -1;
    }
    return -1;
}

int sock_recv(int sid, void* buf, int len) {
    if (!sid_ok(sid) || !buf || len <= 0) return -1;
    struct socket* s = &socks[sid];
    if (s->is_udp) {
        int avail = s->rlen - s->rpos;
        if (avail > 0) {
            int n = len < avail ? len : avail;
            memcpy(buf, s->rbuf + s->rpos, (size_t)n);
            s->rpos += n;
            if (s->rpos == s->rlen) { s->rpos = 0; s->rlen = 0; }
            return n;
        }
        if (s->udp_id >= 0 && udp_sock_recv)
            return udp_sock_recv(s->udp_id, (uint8_t*)buf, len);
        return 0;
    }
    refresh_state(sid);
    if (s->state != SOCK_STATE_ESTABLISHED && s->state != SOCK_STATE_CLOSE_WAIT)
        return -1;
    if (s->peer >= 0 || s->tcp_id < 0) {
        int avail = s->rlen - s->rpos;
        if (avail <= 0) return 0;
        int n = len < avail ? len : avail;
        memcpy(buf, s->rbuf + s->rpos, (size_t)n);
        s->rpos += n;
        if (s->rpos == s->rlen) { s->rpos = 0; s->rlen = 0; }
        return n;
    }
    return tcp_recv_data(s->tcp_id, (char*)buf, len);
}

int sock_ref(int sid) {
    if (!sid_ok(sid)) return -1;
    if (socks[sid].refs < 1) socks[sid].refs = 1;
    socks[sid].refs++;
    return 0;
}

/* 5.2f: UDP sendto/recvfrom (connected olmayan datagram) */
int sock_sendto(int sid, const void* buf, int len, uint32_t ip, uint16_t port) {
    if (!sid_ok(sid) || !buf || len <= 0 || port == 0) return -1;
    struct socket* s = &socks[sid];
    if (!s->is_udp) return -1;
    if (s->lport == 0) s->lport = alloc_port();
    if (ip == IP_LOOPBACK) {
        for (int i = 0; i < SOCK_MAX; i++) {
            if (!socks[i].used || !socks[i].is_udp) continue;
            if (socks[i].lport != port) continue;
            if (len > SOCK_RBUF) return -1;
            struct socket* d = &socks[i];
            memcpy(d->rbuf, buf, (size_t)len);
            d->rlen = len; d->rpos = 0;
            d->udp_src_ip = IP_LOOPBACK;
            d->udp_src_port = s->lport;
            return len;
        }
        return -1;
    }
    int u = udp_ensure(sid);
    if (u < 0 || !udp_sock_send) return -1;
    int r = udp_sock_send(u, ip, port, (const uint8_t*)buf, len);
    return r >= 0 ? len : -1;
}

int sock_recvfrom(int sid, void* buf, int len, uint32_t* sip, uint16_t* sport) {
    if (!sid_ok(sid) || !buf || len <= 0) return -1;
    struct socket* s = &socks[sid];
    if (!s->is_udp) return -1;
    int avail = s->rlen - s->rpos;
    if (avail > 0) {
        int n = len < avail ? len : avail;
        memcpy(buf, s->rbuf + s->rpos, (size_t)n);
        s->rpos += n;
        if (s->rpos == s->rlen) { s->rpos = 0; s->rlen = 0; }
        if (sip) *sip = s->udp_src_ip;
        if (sport) *sport = s->udp_src_port;
        return n;
    }
    if (s->udp_id >= 0 && udp_sock_recvfrom) {
        uint32_t uip = 0; uint16_t uport = 0;
        int n = udp_sock_recvfrom(s->udp_id, (uint8_t*)buf, len, &uip, &uport);
        if (n > 0) { if (sip) *sip = uip; if (sport) *sport = uport; }
        return n;
    }
    return 0;
}

int sock_close(int sid) {
    if (!sid_ok(sid)) return -1;
    struct socket* s = &socks[sid];
    if (s->refs > 1) { s->refs--; return 0; }
    if (s->peer >= 0 && sid_ok(s->peer)) {
        struct socket* p = &socks[s->peer];
        p->peer = -1;
        if (p->state == SOCK_STATE_ESTABLISHED) p->state = SOCK_STATE_CLOSE_WAIT;
    }
    if (s->tcp_listener >= 0) tcp_listener_close(s->tcp_listener);
    if (s->tcp_id >= 0) tcp_close_pcb(s->tcp_id);
    if (s->udp_id >= 0 && udp_sock_close) udp_sock_close(s->udp_id);
    memset(s, 0, sizeof(*s));
    s->peer = -1;
    s->tcp_id = -1;
    s->tcp_listener = -1;
    s->udp_id = -1;
    return 0;
}

int sock_state(int sid) {
    if (!sid_ok(sid)) return -1;
    refresh_state(sid);
    return socks[sid].state;
}

uint16_t sock_local_port(int sid) {
    if (!sid_ok(sid)) return 0;
    return socks[sid].lport;
}

int sock_tcp_id(int sid) {
    if (!sid_ok(sid)) return -1;
    return socks[sid].tcp_id;
}

/* 5.2c: dinleyicide bekleyen baglanti (loopback kuyrugu veya TCP listener) */
int sock_pending_accept(int sid) {
    if (!sid_ok(sid)) return 0;
    struct socket* s = &socks[sid];
    if (s->state != SOCK_STATE_LISTEN) return 0;
    if (s->qn > 0) return 1;
    if (s->tcp_listener >= 0 && tcp_listener_pending(s->tcp_listener)) return 1;
    return 0;
}

/* 5.2c: poll hazir maskesi (nonblocking kontrol; bloklama syscall katmaninda) */
int sock_poll(int sid, int events) {
    if (!sid_ok(sid)) return -1;
    struct socket* s = &socks[sid];
    if (s->is_udp) {
        int rev = 0;
        if (sock_udp_pending(sid) > 0) rev |= SOCK_POLLIN;
        if (s->state != SOCK_STATE_CLOSED) rev |= SOCK_POLLOUT;
        int out = rev & (SOCK_POLLHUP | SOCK_POLLERR);
        if (events & SOCK_POLLIN) out |= rev & SOCK_POLLIN;
        if (events & SOCK_POLLOUT) out |= rev & SOCK_POLLOUT;
        return out;
    }
    refresh_state(sid);
    int rev = 0;
    switch (s->state) {
    case SOCK_STATE_LISTEN:
        if (sock_pending_accept(sid)) rev |= SOCK_POLLIN;
        break;
    case SOCK_STATE_CONNECTING:
        break;
    case SOCK_STATE_ESTABLISHED: {
        int have = 0;
        if (s->peer >= 0) have = (s->rlen - s->rpos) > 0;
        else if (s->tcp_id >= 0) have = tcp_rlen(s->tcp_id) > 0;
        if (have) rev |= SOCK_POLLIN;
        rev |= SOCK_POLLOUT;
        break;
    }
    case SOCK_STATE_CLOSE_WAIT: {
        int have = 0;
        if (s->peer >= 0) have = (s->rlen - s->rpos) > 0;
        else if (s->tcp_id >= 0) have = tcp_rlen(s->tcp_id) > 0;
        /* FIN alindi: veri bittiyse okuma 0 (EOF) doner -> okunabilir */
        rev |= SOCK_POLLIN;
        if (!have) rev |= SOCK_POLLHUP;
        break;
    }
    case SOCK_STATE_CLOSED:
    default:
        rev |= SOCK_POLLHUP | SOCK_POLLERR;
        break;
    }
    /* istenen olaylari maskele; HUP/ERR her zaman bildirilir */
    int out = (rev & (SOCK_POLLHUP | SOCK_POLLERR));
    if (events & SOCK_POLLIN) out |= rev & SOCK_POLLIN;
    if (events & SOCK_POLLOUT) out |= rev & SOCK_POLLOUT;
    return out;
}
