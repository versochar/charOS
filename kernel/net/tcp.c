#include <net/tcp.h>
#include <net/net.h>
#include <net/e1000.h>
#include <drivers/timer.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <string.h>

/* 10A: eski minimal API (davranış korunur) */
static int tcp_connected = 0;
static int tcp_client_connected = 0;

void tcp_server_start(void) {
    vga_puts("[10A] TCP server start (port 80)\n");
    serial_puts("[10A] TCP server start\n");
    tcp_connected = 1;
    tcp_client_connected = 0;
}

void tcp_client_connect(const char* ip_str, int port) {
    (void)ip_str; (void)port;
    vga_puts("[11A] TCP client connect to port 80\n");
    serial_puts("[11A] TCP client connect\n");
    tcp_client_connected = 1;
}

void tcp_send(const char* data, int len) {
    (void)data; (void)len;
    // Minimal: gerçek TCP segment oluşturma ileride genişletilecek
}

int tcp_recv(char* buf, int len) {
    if (!tcp_connected) return -1;
    const char* resp = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\ncharOS TCP OK v1.0\n";
    int to_copy = strlen(resp);
    if (to_copy > len) to_copy = len;
    memcpy(buf, resp, to_copy);
    return to_copy;
}

/* ===== 14I: TCP v2 çekirdeği (durum + yeniden iletim + pencere) ===== */

#define TCP_MAXPCB 12
#define TCP_MAXLISTEN 4
#define TCP_ACCEPT_Q 4
#define TCP_RBUF 1024
#define TCP_TXLOG 16
#define TCP_HDRLEN 20
#define TCP_IPLEN 20
#define TCP_ETHLEN 14
#define TCP_MAXRETX 5
#define TCP_MAX_TXSEG 8
#define TCP_MAX_OOO 8
#define TCP_MAX_SACK_BLOCKS 4

struct tcp_txseg {
    uint8_t used;
    uint8_t flags;
    uint8_t sacked;
    uint8_t rex_count;
    uint16_t len;
    uint32_t seq;
    uint32_t deadline;
    uint8_t data[TCP_MSS];
};
struct tcp_ooo_seg {
    uint8_t used;
    uint16_t len;
    uint32_t seq;
    uint8_t data[TCP_MSS];
};

struct tcp_pcb {
    int used;
    int state;
    int listener;        /* pasif açılışta bağlı listener veya -1 */
    uint8_t pmac[6];     /* karşı taraf MAC (gelen çerçeveden öğrenilir) */
    int pmac_valid;
    uint8_t lip[4];
    uint8_t rip[4];
    uint16_t lport, rport;
    uint32_t snd_nxt, snd_una;
    uint32_t rcv_nxt;
    uint16_t rcv_wnd;
    uint16_t peer_wnd;
    /* yeniden iletim yuvası (tek olağan segment) */
    uint8_t rex_buf[TCP_MSS];
    uint16_t rex_len;
    uint32_t rex_seq;
    uint8_t rex_flags;
    uint32_t rex_deadline;
    uint8_t rex_count;
    int rex_active;
    int dupacks;
    uint8_t rbuf[TCP_RBUF];
    int rlen;
    int fin_sent;        /* 5.2c: FIN gonderildi */
    /* 5.2e: basit TCP Reno sikisma kontrolu */
    uint32_t cwnd;       /* congestion window (bayt) */
    uint32_t ssthresh;   /* slow start threshold */
    /* 5.2i: CUBIC + ECN + SACK */
    uint32_t cubic_wmax;
    uint32_t cubic_k;
    uint32_t cubic_epoch;
    int cubic_active;
    int ecn_sent;
    int ecn_ok;
    int ecn_ce_count;
    int ece_pending;
    int cwr_pending;
    int ecn_reacted;
    int sack_ok;
    int sack_peer_blocks;
    int sack_peer_count;
    uint32_t sack_peer_left[TCP_MAX_SACK_BLOCKS];
    uint32_t sack_peer_right[TCP_MAX_SACK_BLOCKS];
    int sack_sent_blocks;
    int ooo_active;
    uint32_t ooo_left, ooo_right;
    struct tcp_txseg txsegs[TCP_MAX_TXSEG];
    struct tcp_ooo_seg ooo[TCP_MAX_OOO];
    int in_recovery;
    uint32_t recover_seq;
    uint16_t peer_mss;
};

struct txe {
    uint32_t seq, ack;
    uint8_t flags;
    uint16_t len;
    uint8_t data[64];
    uint8_t opts[40];
    uint8_t opts_len;
    uint8_t ip_ecn;
};

struct tcp_listener {
    int used;
    uint16_t lport;
    int backlog;
    int qn;
    int q[TCP_ACCEPT_Q];
};
static struct tcp_pcb pcbs[TCP_MAXPCB];
static struct tcp_listener listeners[TCP_MAXLISTEN];
/* 5.2b: ARP kancaları (host testlerde stub'lanır) */
extern int net_arp_lookup(uint32_t ip, uint8_t mac_out[6]);
extern void net_arp_request(uint32_t ip);
static struct txe txlog[TCP_TXLOG];
static int tx_n = 0;
static int tcp_on = 0;
static uint16_t next_port = 40000;
static uint32_t tcp_rto = 30;      /* 100Hz tick */
static uint16_t tcp_def_wnd = 1024;

static const uint8_t local_ip[4] = {10, 0, 2, 15};
static const uint8_t local_mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
static const uint8_t remote_mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x57};

static void put16(uint8_t* p, uint16_t v) { p[0] = v >> 8; p[1] = v & 0xFF; }
static void put32(uint8_t* p, uint32_t v) {
    p[0] = (v >> 24) & 0xFF; p[1] = (v >> 16) & 0xFF;
    p[2] = (v >> 8) & 0xFF; p[3] = v & 0xFF;
}
static uint16_t get16(const uint8_t* p) { return ((uint16_t)p[0] << 8) | p[1]; }
static uint32_t get32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

/* 16-bit ones-complement toplam */
static uint16_t tcp_cksum(const uint8_t* src, const uint8_t* dst,
                          const uint8_t* seg, int seglen) {
    uint32_t sum = 0;
    sum += ((uint16_t)src[0] << 8) | src[1];
    sum += ((uint16_t)src[2] << 8) | src[3];
    sum += ((uint16_t)dst[0] << 8) | dst[1];
    sum += ((uint16_t)dst[2] << 8) | dst[3];
    sum += 6; /* TCP */
    sum += (uint16_t)seglen;
    for (int i = 0; i + 1 < seglen; i += 2)
        sum += ((uint16_t)seg[i] << 8) | seg[i + 1];
    if (seglen & 1) sum += (uint16_t)seg[seglen - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

static uint16_t ip_cksum(const uint8_t* h) {
    uint32_t sum = 0;
    for (int i = 0; i < 20; i += 2)
        sum += ((uint16_t)h[i] << 8) | h[i + 1];
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

static struct tcp_pcb* pcb_get(int id) {
    if (id < 0 || id >= TCP_MAXPCB || !pcbs[id].used) return 0;
    return &pcbs[id];
}

int tcp_init(void) {
    memset(pcbs, 0, sizeof(pcbs));
    memset(listeners, 0, sizeof(listeners));
    for (int i = 0; i < TCP_MAXPCB; i++) pcbs[i].listener = -1;
    memset(txlog, 0, sizeof(txlog));
    tx_n = 0;
    tcp_on = 1;
    return 0;
}

static void tx_log_ex(uint32_t seq, uint32_t ack, uint8_t flags,
                      const uint8_t* data, int len,
                      const uint8_t* opts, int optlen) {
    if (tx_n >= TCP_TXLOG) return;
    txlog[tx_n].seq = seq;
    txlog[tx_n].ack = ack;
    txlog[tx_n].flags = flags;
    txlog[tx_n].len = (uint16_t)(len > 64 ? 64 : len);
    for (int i = 0; i < txlog[tx_n].len; i++) txlog[tx_n].data[i] = data[i];
    int ol = optlen > 40 ? 40 : optlen;
    txlog[tx_n].opts_len = (uint8_t)(ol < 0 ? 0 : ol);
    txlog[tx_n].ip_ecn = 0;
    for (int i = 0; i < ol; i++) txlog[tx_n].opts[i] = opts[i];
    tx_n++;
}
static void tx_log(uint32_t seq, uint32_t ack, uint8_t flags,
                   const uint8_t* data, int len) {
    tx_log_ex(seq, ack, flags, data, len, 0, 0);
}
int tcp_tx_opts(int i, uint8_t* out, int max) {
    if (i < 0 || i >= tx_n || !out || max <= 0) return -1;
    int n = txlog[i].opts_len;
    if (n > max) n = max;
    for (int k = 0; k < n; k++) out[k] = txlog[i].opts[k];
    return n;
}

int tcp_tx_ecn(int i) {
    if (i < 0 || i >= tx_n) return -1;
    return (int)txlog[i].ip_ecn;
}

int tcp_tx_count(void) { return tx_n; }

int tcp_tx_get(int i, uint32_t* seq, uint32_t* ack, uint8_t* flags, int* len) {
    if (i < 0 || i >= tx_n) return -1;
    if (seq) *seq = txlog[i].seq;
    if (ack) *ack = txlog[i].ack;
    if (flags) *flags = txlog[i].flags;
    if (len) *len = txlog[i].len;
    return 0;
}

int tcp_tx_data(int i, char* out, int max) {
    if (i < 0 || i >= tx_n || !out || max <= 0) return -1;
    int n = txlog[i].len;
    if (n > max) n = max;
    for (int k = 0; k < n; k++) out[k] = (char)txlog[i].data[k];
    return n;
}

/* Çerçeve kur: eth + ipv4 + tcp + veri. Dönüş: toplam bayt / -1 sığmadı. */
static int frame_build_ex(uint8_t* out, int max, const uint8_t* dst_mac,
                          const uint8_t* src_ip, const uint8_t* dst_ip,
                          uint16_t sport, uint16_t dport,
                          uint32_t seq, uint32_t ack, uint8_t flags,
                          uint16_t wnd, const uint8_t* data, int dlen,
                          const uint8_t* opts, int optlen, uint8_t ip_ecn) {
    if (optlen < 0 || (optlen & 3) || optlen > 40) return -1;
    int total = TCP_ETHLEN + TCP_IPLEN + TCP_HDRLEN + optlen + dlen;
    if (total > max) return -1;
    const uint8_t* dm = dst_mac ? dst_mac : remote_mac;
    for (int i = 0; i < 6; i++) { out[i] = dm[i]; out[6 + i] = local_mac[i]; }
    /* Eş yönü: her iki yönde de aynı MAC'ler (loopback sadeliği) */
    put16(out + 12, 0x0800);
    uint8_t* ip = out + TCP_ETHLEN;
    ip[0] = 0x45; ip[1] = (uint8_t)(ip_ecn & 3u);
    put16(ip + 2, (uint16_t)(TCP_IPLEN + TCP_HDRLEN + optlen + dlen));
    put16(ip + 4, 0x1234);
    put16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 6;
    put16(ip + 10, 0);
    for (int i = 0; i < 4; i++) { ip[12 + i] = src_ip[i]; ip[16 + i] = dst_ip[i]; }
    put16(ip + 10, ip_cksum(ip));
    uint8_t* th = ip + TCP_IPLEN;
    put16(th, sport); put16(th + 2, dport);
    put32(th + 4, seq); put32(th + 8, ack);
    th[12] = (uint8_t)((5 + optlen / 4) << 4); th[13] = flags;
    put16(th + 14, wnd);
    put16(th + 16, 0);
    put16(th + 18, 0);
    for (int i = 0; i < optlen; i++) th[TCP_HDRLEN + i] = opts[i];
    for (int i = 0; i < dlen; i++) th[TCP_HDRLEN + optlen + i] = data[i];
    put16(th + 16, tcp_cksum(src_ip, dst_ip, th, TCP_HDRLEN + optlen + dlen));
    return total;
}
static int frame_build(uint8_t* out, int max, const uint8_t* dst_mac,
                       const uint8_t* src_ip, const uint8_t* dst_ip,
                       uint16_t sport, uint16_t dport,
                       uint32_t seq, uint32_t ack, uint8_t flags,
                       uint16_t wnd, const uint8_t* data, int dlen) {
    return frame_build_ex(out, max, dst_mac, src_ip, dst_ip, sport, dport,
                          seq, ack, flags, wnd, data, dlen, 0, 0, 0);
}

/* Gelen çerçeve çözümle + doğrula. 0 ok (çıktılar doldurulur). */
static int frame_parse(const uint8_t* f, int len,
                       uint8_t* src_ip, uint8_t* dst_ip,
                       uint16_t* sport, uint16_t* dport,
                       uint32_t* seq, uint32_t* ack, uint8_t* flags,
                       uint16_t* wnd, const uint8_t** data, int* dlen) {
    if (!f || len < TCP_ETHLEN + TCP_IPLEN + TCP_HDRLEN) return -1;
    if (f[12] != 0x08 || f[13] != 0x00) return -1;
    const uint8_t* ip = f + TCP_ETHLEN;
    if ((ip[0] >> 4) != 4 || (ip[0] & 0x0F) != 5) return -1;
    if (ip[9] != 6) return -1;
    if (ip_cksum(ip) != 0) return -1;
    int iplen = ((ip[2] << 8) | ip[3]);
    if (iplen < TCP_IPLEN + TCP_HDRLEN || TCP_ETHLEN + iplen > len) return -1;
    const uint8_t* th = ip + TCP_IPLEN;
    int doff = (int)(th[12] >> 4) * 4;
    if (doff < TCP_HDRLEN) return -1;
    int tlen = iplen - TCP_IPLEN;
    if (doff > tlen) return -1;
    if (tcp_cksum(ip + 12, ip + 16, th, tlen) != 0) return -1;
    for (int i = 0; i < 4; i++) { src_ip[i] = ip[12 + i]; dst_ip[i] = ip[16 + i]; }
    *sport = get16(th); *dport = get16(th + 2);
    *seq = get32(th + 4); *ack = get32(th + 8);
    *flags = th[13]; *wnd = get16(th + 14);
    /* 5.2b: TCP seçenekleri (SYN'de MSS/SACK/TS) header'ı 20 bayttan uzun
     * yapabilir; data offset'e göre veri başlangıcını hesapla. */
    *data = th + doff;
    *dlen = tlen - doff;
    return 0;
}

static struct tcp_pcb* pcb_lookup(uint16_t dport, uint16_t sport,
                                  const uint8_t* src_ip) {
    (void)src_ip;
    for (int i = 0; i < TCP_MAXPCB; i++) {
        if (!pcbs[i].used) continue;
        if (pcbs[i].lport == dport && pcbs[i].rport == sport) return &pcbs[i];
    }
    return 0;
}

/* seq acik parametre: yeniden iletimler kendi seq'i ile cikar */
static const uint8_t tcp_syn_opts[8] = {
    2, 4, 0x05, 0xB4,   /* MSS=1460 */
    4, 2,               /* SACK Permitted */
    1, 1                /* NOP,NOP padding */
};

/* 5.2j: SACK/ECN/RTO yardimcilari — coklu txseg, coklu OOO/SACK bloklari */
static int tcp_txseg_count_used(struct tcp_pcb* p) {
    int n = 0;
    for (int i = 0; i < TCP_MAX_TXSEG; i++) if (p->txsegs[i].used) n++;
    return n;
}
static struct tcp_txseg* tcp_txseg_alloc(struct tcp_pcb* p) {
    for (int i = 0; i < TCP_MAX_TXSEG; i++)
        if (!p->txsegs[i].used) return &p->txsegs[i];
    return 0;
}
static int tcp_txseg_add(struct tcp_pcb* p, uint32_t seq, uint8_t flags,
                         const uint8_t* data, int len) {
    if (len <= 0 || len > TCP_MSS) return -1;
    struct tcp_txseg* t = tcp_txseg_alloc(p);
    if (!t) return -1;
    t->used = 1;
    t->flags = flags;
    t->sacked = 0;
    t->rex_count = 0;
    t->len = (uint16_t)len;
    t->seq = seq;
    t->deadline = timer_get_ticks() + tcp_rto;
    for (int i = 0; i < len; i++) t->data[i] = data[i];
    return 0;
}
static void tcp_txseg_mark_sacked(struct tcp_pcb* p) {
    for (int i = 0; i < TCP_MAX_TXSEG; i++) {
        struct tcp_txseg* t = &p->txsegs[i];
        if (!t->used) continue;
        t->sacked = 0;
        for (int b = 0; b < p->sack_peer_count && b < TCP_MAX_SACK_BLOCKS; b++) {
            uint32_t l = p->sack_peer_left[b], r = p->sack_peer_right[b];
            if (t->seq >= l && (uint64_t)t->seq + t->len <= (uint64_t)r) {
                t->sacked = 1;
                break;
            }
        }
    }
}
static void tcp_txseg_ack(struct tcp_pcb* p, uint32_t ack) {
    for (int i = 0; i < TCP_MAX_TXSEG; i++) {
        struct tcp_txseg* t = &p->txsegs[i];
        if (!t->used) continue;
        uint32_t end = t->seq + (uint32_t)t->len;
        if (ack >= end) {
            t->used = 0;
        } else if (ack > t->seq) {
            uint32_t cut = ack - t->seq;
            uint32_t rem = (uint32_t)t->len - cut;
            for (uint32_t k = 0; k < rem; k++) t->data[k] = t->data[k + cut];
            t->seq = ack;
            t->len = (uint16_t)rem;
            t->sacked = 0;
            t->deadline = timer_get_ticks() + tcp_rto;
        }
    }
}
static struct tcp_txseg* tcp_txseg_first_unsacked(struct tcp_pcb* p, int only_fresh) {
    struct tcp_txseg* best = 0;
    for (int i = 0; i < TCP_MAX_TXSEG; i++) {
        struct tcp_txseg* t = &p->txsegs[i];
        if (!t->used || t->sacked) continue;
        if (only_fresh && t->rex_count != 0) continue;
        if (!best || (int32_t)(t->seq - best->seq) < 0) best = t;
    }
    return best;
}
static int tcp_ooo_count(struct tcp_pcb* p) {
    int n = 0;
    for (int i = 0; i < TCP_MAX_OOO; i++) if (p->ooo[i].used) n++;
    return n;
}
static void tcp_ooo_add(struct tcp_pcb* p, uint32_t seq, const uint8_t* data, int len) {
    if (!p || !data || len <= 0 || len > TCP_MSS) return;
    if (seq < p->rcv_nxt) {
        uint32_t skip = p->rcv_nxt - seq;
        if (skip >= (uint32_t)len) return;
        seq = p->rcv_nxt; data += skip; len -= (int)skip;
    }
    for (int i = 0; i < TCP_MAX_OOO; i++) {
        struct tcp_ooo_seg* e = &p->ooo[i];
        if (!e->used) continue;
        uint32_t el = e->seq + (uint32_t)e->len;
        uint32_t nl = seq + (uint32_t)len;
        if (seq >= e->seq && nl <= el) return;
        if (e->seq >= seq && el <= nl) e->used = 0;
    }
    for (int i = 0; i < TCP_MAX_OOO; i++) {
        struct tcp_ooo_seg* e = &p->ooo[i];
        if (!e->used) {
            e->used = 1; e->seq = seq; e->len = (uint16_t)len;
            for (int k = 0; k < len; k++) e->data[k] = data[k];
            return;
        }
    }
}
static void tcp_ooo_drain(struct tcp_pcb* p) {
    for (;;) {
        int idx = -1;
        for (int i = 0; i < TCP_MAX_OOO; i++) {
            struct tcp_ooo_seg* e = &p->ooo[i];
            if (!e->used) continue;
            uint32_t el = e->seq + (uint32_t)e->len;
            if (p->rcv_nxt >= el) { e->used = 0; continue; }
            if (p->rcv_nxt > e->seq) {
                uint32_t cut = p->rcv_nxt - e->seq;
                uint32_t rem = (uint32_t)e->len - cut;
                for (uint32_t k = 0; k < rem; k++) e->data[k] = e->data[k + cut];
                e->seq = p->rcv_nxt; e->len = (uint16_t)rem;
            }
            if (e->seq == p->rcv_nxt) { idx = i; break; }
        }
        if (idx < 0) break;
        struct tcp_ooo_seg* e = &p->ooo[idx];
        int room = TCP_RBUF - p->rlen;
        if (room <= 0) break;
        int cpy = e->len < room ? e->len : room;
        for (int k = 0; k < cpy; k++) p->rbuf[p->rlen++] = e->data[k];
        p->rcv_nxt += (uint32_t)cpy;
        if (cpy < (int)e->len) {
            int rem = e->len - cpy;
            for (int k = 0; k < rem; k++) e->data[k] = e->data[k + cpy];
            e->seq += (uint32_t)cpy;
            e->len = (uint16_t)rem;
            break;
        }
        e->used = 0;
    }
}
static int tcp_build_sack(struct tcp_pcb* p, uint32_t* out_l, uint32_t* out_r,
                          int maxb) {
    uint32_t ls[TCP_MAX_OOO], rs[TCP_MAX_OOO];
    int n = 0;
    for (int i = 0; i < TCP_MAX_OOO; i++) {
        if (!p->ooo[i].used) continue;
        ls[n] = p->ooo[i].seq;
        rs[n] = p->ooo[i].seq + (uint32_t)p->ooo[i].len;
        n++;
    }
    for (int i = 1; i < n; i++) {
        uint32_t l = ls[i], r = rs[i]; int j = i - 1;
        while (j >= 0 && ls[j] > l) { ls[j + 1] = ls[j]; rs[j + 1] = rs[j]; j--; }
        ls[j + 1] = l; rs[j + 1] = r;
    }
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (m > 0 && ls[i] <= rs[m - 1]) {
            if (rs[i] > rs[m - 1]) rs[m - 1] = rs[i];
        } else {
            ls[m] = ls[i]; rs[m] = rs[i]; m++;
        }
    }
    if (m > maxb) m = maxb;
    for (int i = 0; i < m; i++) { out_l[i] = ls[i]; out_r[i] = rs[i]; }
    return m;
}

static void tcp_send_seg_at(struct tcp_pcb* p, uint32_t seq, uint8_t flags,
                            const uint8_t* data, int dlen, int arm) {
    uint8_t frame[TCP_ETHLEN + TCP_IPLEN + TCP_HDRLEN + 40 + TCP_MSS];
    uint8_t opts[40];
    const uint8_t* optp = 0;
    int optlen = 0;
    /* 5.2i/5.2j: ECN bayraklari (CWR gonderilince ECE reaksiyonu sifirlanir) */
    if ((flags & TCP_ACK) && p->ece_pending) flags |= TCP_ECE;
    if ((flags & TCP_PSH) && p->cwr_pending) {
        flags |= TCP_CWR;
        p->cwr_pending = 0;
        p->ecn_reacted = 0;
    }
    if (flags & TCP_SYN) {
        optp = tcp_syn_opts; optlen = 8;
    } else if ((flags & TCP_ACK) && p->sack_ok && tcp_ooo_count(p) > 0) {
        uint32_t sl[TCP_MAX_SACK_BLOCKS], sr[TCP_MAX_SACK_BLOCKS];
        int nb = tcp_build_sack(p, sl, sr, TCP_MAX_SACK_BLOCKS);
        if (nb > 0) {
            opts[0] = 8;
            opts[1] = (uint8_t)(2 + 8 * nb);
            for (int i = 0; i < nb; i++) {
                put32(opts + 2 + i * 8, sl[i]);
                put32(opts + 6 + i * 8, sr[i]);
            }
            optlen = 2 + 8 * nb;
            while (optlen & 3) opts[optlen++] = 1; /* NOP padding */
            optp = opts;
        }
        p->sack_sent_blocks = nb;
    } else if (flags & TCP_ACK) {
        p->sack_sent_blocks = 0;
    }
    uint8_t ip_ecn = 0;
    if (arm && (p->ecn_sent || p->ecn_ok) && !(flags & TCP_RST)) ip_ecn = 2u; /* ECT(0) */
    int n = frame_build_ex(frame, sizeof(frame),
                           p->pmac_valid ? p->pmac : remote_mac,
                           p->lip, p->rip, p->lport, p->rport, seq,
                           (flags & TCP_ACK) ? p->rcv_nxt : 0,
                           flags, p->rcv_wnd, data ? data : (const uint8_t*)"",
                           data ? dlen : 0, optp, optlen, ip_ecn);
    if (n < 0) return;
    tx_log_ex(seq, (flags & TCP_ACK) ? p->rcv_nxt : 0, flags,
              data, data ? dlen : 0, optp, optlen);
    if (tx_n > 0) txlog[tx_n - 1].ip_ecn = ip_ecn;
    net_send_packet(frame, n);
    if (arm) {
        if (dlen > 0) {
            if (tcp_txseg_add(p, seq, flags, data, dlen) == 0) {
                if (!p->in_recovery) p->dupacks = 0;
            }
        } else if (flags & (TCP_SYN | TCP_FIN)) {
            /* Kontrol segmenti (SYN/FIN) icin eski tek-slot RTO yuvasi */
            int cpy = dlen > TCP_MSS ? TCP_MSS : dlen;
            for (int i = 0; i < cpy; i++) p->rex_buf[i] = data ? data[i] : 0;
            p->rex_len = (uint16_t)cpy;
            p->rex_seq = seq;
            p->rex_flags = flags;
            p->rex_deadline = timer_get_ticks() + tcp_rto;
            p->rex_count = 0;
            p->rex_active = 1;
            p->dupacks = 0;
        }
    }
}

static void tcp_send_seg(struct tcp_pcb* p, uint8_t flags,
                         const uint8_t* data, int dlen) {
    tcp_send_seg_at(p, p->snd_nxt, flags, data, dlen, 1);
}

/* Yeniden iletim: tel+log rex_seq ile, snd_nxt'e dokunmadan */
static void tcp_resend(struct tcp_pcb* p) {
    tcp_send_seg_at(p, p->rex_seq, p->rex_flags, p->rex_buf, p->rex_len, 0);
    p->rex_deadline = timer_get_ticks() + tcp_rto;
    p->rex_count++;
    p->dupacks = 0;
}
static int tcp_txseg_retransmit(struct tcp_pcb* p, struct tcp_txseg* t) {
    if (!p || !t || !t->used) return -1;
    tcp_send_seg_at(p, t->seq, t->flags, t->data, t->len, 0);
    t->rex_count++;
    uint32_t shift = t->rex_count > 4 ? 4 : t->rex_count;
    t->deadline = timer_get_ticks() + (tcp_rto << shift);
    return 0;
}

/* 5.2i: CUBIC congestion control + ECN/SACK yardimcilari */
#define TCP_CUBIC_C 205u /* 0.4 * TCP_MSS ~= 205 bayt/s^3 */
static uint32_t tcp_cbrt(uint32_t x) {
    uint32_t lo = 0, hi = 2048, ans = 0;
    while (lo <= hi) {
        uint32_t mid = (lo + hi) / 2;
        uint64_t c = (uint64_t)mid * mid * mid;
        if (c <= (uint64_t)x) { ans = mid; lo = mid + 1; }
        else { if (mid == 0) break; hi = mid - 1; }
    }
    return ans;
}
static void tcp_cong_event(struct tcp_pcb* p) {
    p->cubic_wmax = p->cwnd;
    uint32_t target = p->cwnd * 7u / 10u; /* beta=0.7 */
    if (target < 2u * TCP_MSS) target = 2u * TCP_MSS;
    p->ssthresh = target;
    p->cwnd = target;
    p->cubic_epoch = timer_get_ticks();
    uint32_t dbytes = p->cubic_wmax > target ? p->cubic_wmax - target : 0;
    p->cubic_k = tcp_cbrt(dbytes / TCP_CUBIC_C);
    p->cubic_active = 1;
}
static void tcp_cubic_grow(struct tcp_pcb* p, uint32_t acked) {
    if (!p->cubic_active) {
        p->cubic_wmax = p->cwnd;
        p->cubic_epoch = timer_get_ticks();
        uint32_t dbytes = (p->cubic_wmax * 3u) / 10u;
        p->cubic_k = tcp_cbrt(dbytes / TCP_CUBIC_C);
        p->cubic_active = 1;
    }
    uint32_t elapsed = timer_get_ticks() - p->cubic_epoch;
    uint32_t t = elapsed / 100u; /* saniye (10ms tick) */
    int32_t diff = (int32_t)t - (int32_t)p->cubic_k;
    uint32_t cube = (uint32_t)(diff < 0 ? -(diff * diff * diff)
                                         : (diff * diff * diff));
    uint32_t target;
    if (diff >= 0) target = p->cubic_wmax + TCP_CUBIC_C * cube;
    else target = (p->cubic_wmax > TCP_CUBIC_C * cube)
                      ? p->cubic_wmax - TCP_CUBIC_C * cube : 2u * TCP_MSS;
    if (target < 2u * TCP_MSS) target = 2u * TCP_MSS;
    if (target > 32u * TCP_MSS) target = 32u * TCP_MSS;
    if (target > p->cwnd) p->cwnd = target;
    else if (acked > 0) p->cwnd += 1;
    if (p->cwnd > 32u * TCP_MSS) p->cwnd = 32u * TCP_MSS;
}
static void tcp_parse_opts(struct tcp_pcb* p, const uint8_t* opts, int olen) {
    int i = 0;
    while (i < olen) {
        uint8_t kind = opts[i];
        if (kind == 0) break;
        if (kind == 1) { i++; continue; }
        if (i + 1 >= olen) break;
        uint8_t olen2 = opts[i + 1];
        if (olen2 < 2 || i + olen2 > olen) break;
        if (kind == 2 && olen2 == 4) {
            p->peer_mss = (uint16_t)((opts[i + 2] << 8) | opts[i + 3]);
        } else if (kind == 4 && olen2 == 2) {
            p->sack_ok = 1;
        } else if (kind == 8 && olen2 >= 10) {
            const uint8_t* o = opts + i;
            int nb = (olen2 - 2) / 8;
            if (nb > TCP_MAX_SACK_BLOCKS) nb = TCP_MAX_SACK_BLOCKS;
            p->sack_peer_blocks = nb;
            p->sack_peer_count = nb;
            for (int b = 0; b < nb; b++) {
                p->sack_peer_left[b] = get32(o + 2 + b * 8);
                p->sack_peer_right[b] = get32(o + 6 + b * 8);
            }
            tcp_txseg_mark_sacked(p);
        }
        i += olen2;
    }
}

int tcp_connect(uint32_t remote_ip, uint16_t remote_port) {
    if (!tcp_on) tcp_init();
    int id = -1;
    for (int i = 0; i < TCP_MAXPCB; i++)
        if (!pcbs[i].used) { id = i; break; }
    if (id < 0) return -1;
    struct tcp_pcb* p = &pcbs[id];
    memset(p, 0, sizeof(*p));
    p->used = 1;
    p->state = TCP_STATE_SYN_SENT;
    for (int i = 0; i < 4; i++) {
        p->lip[i] = local_ip[i];
        p->rip[i] = (uint8_t)((remote_ip >> (24 - 8 * i)) & 0xFF);
    }
    p->lport = next_port++;
    if (next_port < 40000) next_port = 40000;
    p->rport = remote_port;
    p->snd_nxt = timer_get_ticks() + (uint32_t)id * 0x10000 + 1000;
    p->snd_una = p->snd_nxt;
    p->rcv_nxt = 0;
    p->rcv_wnd = tcp_def_wnd;
    p->peer_wnd = 65535;
    p->cwnd = 4 * TCP_MSS;
    p->ssthresh = 16 * TCP_MSS;
    p->peer_mss = 1460;
    p->ecn_sent = 1;
    p->listener = -1;
    if (net_arp_lookup(remote_ip, p->pmac) == 0) {
        p->pmac_valid = 1;
    } else {
        net_arp_request(remote_ip);
    }
    uint32_t iss = p->snd_nxt;
    tcp_send_seg(p, TCP_SYN | TCP_ECE | TCP_CWR, 0, 0); /* 5.2i: ECN + options */
    p->snd_nxt = iss + 1; /* SYN 1 sıra tüketir */
    return id;
}

int tcp_send_data(int id, const char* data, int len) {
    struct tcp_pcb* p = pcb_get(id);
    if (!p || (p->state != TCP_STATE_ESTABLISHED &&
               p->state != TCP_STATE_CLOSE_WAIT)) return -1;
    if (!data || len <= 0) return -1;
    if (len > TCP_MSS) len = TCP_MSS;
    if ((uint32_t)len > p->peer_wnd) len = p->peer_wnd;
    /* 5.2e: cwnd siniri — inflight + yeni <= cwnd */
    if (p->cwnd == 0) p->cwnd = 4 * TCP_MSS;
    if (tcp_txseg_count_used(p) >= TCP_MAX_TXSEG) return 0;
    uint32_t inflight = p->snd_nxt - p->snd_una;
    if (inflight >= p->cwnd) return 0;
    uint32_t room = p->cwnd - inflight;
    if ((uint32_t)len > room) len = (int)room;
    if (len <= 0) return 0;
    tcp_send_seg(p, TCP_ACK | TCP_PSH, (const uint8_t*)data, len);
    p->snd_nxt += (uint32_t)len;
    return len;
}

int tcp_input(const uint8_t* frame, int len) {
    uint8_t src[4], dst[4];
    uint16_t sport, dport, wnd;
    uint32_t seq, ack;
    uint8_t flags;
    const uint8_t* data;
    int dlen;
    if (frame_parse(frame, len, src, dst, &sport, &dport, &seq, &ack,
                    &flags, &wnd, &data, &dlen) != 0)
        return -1;
    /* Bize mi? (yerel IP + bilinen port) */
    int local = 1;
    for (int i = 0; i < 4; i++)
        if (dst[i] != local_ip[i]) local = 0;
    if (!local) return -1;
    struct tcp_pcb* p = pcb_lookup(dport, sport, src);
    if (!p) {
        /* 5.2b: pasif açılış — dinleyen port için SYN geldi */
        if ((flags & TCP_SYN) && !(flags & TCP_ACK)) {
            int lid = -1;
            for (int i = 0; i < TCP_MAXLISTEN; i++) {
                if (listeners[i].used && listeners[i].lport == dport) { lid = i; break; }
            }
            if (lid < 0) return -1;
            if (listeners[lid].qn >= listeners[lid].backlog) return -1;
            int nid = -1;
            for (int i = 0; i < TCP_MAXPCB; i++)
                if (!pcbs[i].used) { nid = i; break; }
            if (nid < 0) return -1;
            p = &pcbs[nid];
            memset(p, 0, sizeof(*p));
            p->used = 1;
            p->state = TCP_STATE_SYN_RECEIVED;
            p->listener = lid;
            for (int i = 0; i < 4; i++) { p->lip[i] = local_ip[i]; p->rip[i] = src[i]; }
            p->lport = dport;
            p->rport = sport;
            for (int i = 0; i < 6; i++) p->pmac[i] = frame[6 + i];
            p->pmac_valid = 1;
            p->snd_nxt = timer_get_ticks() + (uint32_t)nid * 0x10000 + 5000;
            p->snd_una = p->snd_nxt;
            p->rcv_nxt = seq + 1;
            p->rcv_wnd = tcp_def_wnd;
            p->peer_wnd = wnd;
            p->cwnd = 4 * TCP_MSS;
            p->ssthresh = 16 * TCP_MSS;
            p->peer_mss = 1460;
            /* 5.2i: SYN secenekleri + ECN/SACK balanti */
            const uint8_t* sth = frame + TCP_ETHLEN + TCP_IPLEN;
            int sdoff = (int)(sth[12] >> 4) * 4;
            if (sdoff >= TCP_HDRLEN && sdoff <= len - TCP_ETHLEN - TCP_IPLEN)
                tcp_parse_opts(p, sth + TCP_HDRLEN, sdoff - TCP_HDRLEN);
            p->ecn_ok = ((flags & (TCP_ECE | TCP_CWR)) == (TCP_ECE | TCP_CWR));
            uint32_t sis = p->snd_nxt;
            p->snd_nxt = sis + 1; /* SYN 1 sıra tüketir */
            tcp_send_seg_at(p, sis, TCP_SYN | TCP_ACK | (p->ecn_ok ? TCP_ECE : 0), 0, 0, 1);
            return 0;
        }
        return -1;
    }
    /* gelen çerçeveden karşı taraf MAC'ini öğren (yanıtlar doğru adrese) */
    for (int i = 0; i < 6; i++) p->pmac[i] = frame[6 + i];
    p->pmac_valid = 1;
    p->peer_wnd = wnd;
    uint8_t ip_ecn = frame[TCP_ETHLEN + 1] & 3u;
    /* 5.2i: TCP seceneklerini ayristir (MSS/SACK-permitted/SACK bloklari) */
    {
        const uint8_t* oth = frame + TCP_ETHLEN + TCP_IPLEN;
        int odoff = (int)(oth[12] >> 4) * 4;
        if (odoff >= TCP_HDRLEN && odoff <= len - TCP_ETHLEN - TCP_IPLEN)
            tcp_parse_opts(p, oth + TCP_HDRLEN, odoff - TCP_HDRLEN);
    }
    if (flags & TCP_RST) {
        p->state = TCP_STATE_CLOSED;
        p->rex_active = 0;
        return 0;
    }
    if (p->state == TCP_STATE_SYN_RECEIVED) {
        if (flags & TCP_SYN) { /* yinelenen SYN: SYN-ACK'i yinele */
            tcp_send_seg_at(p, p->snd_una, TCP_SYN | TCP_ACK, 0, 0, 1);
            return 0;
        }
        if ((flags & TCP_ACK) && ack == p->snd_nxt) {
            p->snd_una = ack;
            p->rex_active = 0;
            p->dupacks = 0;
            p->state = TCP_STATE_ESTABLISHED;
            if (p->listener >= 0 && p->listener < TCP_MAXLISTEN &&
                listeners[p->listener].used) {
                struct tcp_listener* l = &listeners[p->listener];
                if (l->qn < TCP_ACCEPT_Q) l->q[l->qn++] = (int)(p - pcbs);
            }
            /* aynı segmentte veri/ACK işlemesi aşağıda sürer */
        } else {
            return 0;
        }
    }
    if (p->state == TCP_STATE_SYN_SENT) {
        if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK) &&
            ack == p->snd_nxt) {
            p->rcv_nxt = seq + 1;
            p->snd_una = ack;
            p->ecn_ok = (flags & TCP_ECE) ? 1 : 0;
            p->state = TCP_STATE_ESTABLISHED;
            p->rex_active = 0;
            p->dupacks = 0;
            tcp_send_seg(p, TCP_ACK, 0, 0);
            return 0;
        }
        return -1;
    }
    if (p->state != TCP_STATE_ESTABLISHED &&
        p->state != TCP_STATE_CLOSE_WAIT &&
        p->state != TCP_STATE_FIN_WAIT_1)
        return -1;
    /* 5.2i/5.2j: ECN isaretleme (CE -> ECE yankila, ECE -> cwnd azalt + CWR) */
    if (p->ecn_ok && ip_ecn == 3u && dlen > 0) {
        p->ecn_ce_count++;
        p->ece_pending = 1;
    }
    if ((flags & TCP_CWR) && dlen > 0) p->ece_pending = 0;
    if ((flags & TCP_ECE) && p->ecn_ok && !p->ecn_reacted) {
        p->ecn_reacted = 1;
        p->cwr_pending = 1;
        tcp_cong_event(p);
    }
    /* 5.2j: Veri: in-order kabul + OOO segmentleri sakla / SACK bloklari uret */
    if (dlen > 0) {
        uint32_t rcv_end = p->rcv_nxt + (uint32_t)p->rcv_wnd;
        uint32_t nend = seq + (uint32_t)dlen;
        if (seq == p->rcv_nxt && dlen <= (int)p->rcv_wnd) {
            int room = TCP_RBUF - p->rlen;
            int cpy = dlen < room ? dlen : room;
            for (int i = 0; i < cpy; i++) p->rbuf[p->rlen++] = data[i];
            p->rcv_nxt += (uint32_t)cpy;
            tcp_ooo_drain(p);
        } else if ((int32_t)(seq - p->rcv_nxt) > 0 && seq < rcv_end &&
                   (uint64_t)nend <= (uint64_t)rcv_end && dlen <= TCP_MSS &&
                   p->sack_ok) {
            tcp_ooo_add(p, seq, data, dlen);
        } else if (seq < p->rcv_nxt && nend > p->rcv_nxt &&
                   (uint64_t)nend <= (uint64_t)rcv_end) {
            uint32_t skip = p->rcv_nxt - seq;
            int avail = dlen - (int)skip;
            if (avail > 0 && skip < (uint32_t)dlen) {
                const uint8_t* d2 = data + skip;
                int room = TCP_RBUF - p->rlen;
                int cpy = avail < room ? avail : room;
                for (int i = 0; i < cpy; i++) p->rbuf[p->rlen++] = d2[i];
                p->rcv_nxt += (uint32_t)cpy;
                tcp_ooo_drain(p);
            }
        }
        tcp_send_seg(p, TCP_ACK, 0, 0);
    }
    /* FIN: kapatma beklemesi */
    if ((flags & TCP_FIN) && seq == p->rcv_nxt) {
        p->rcv_nxt++;
        p->state = TCP_STATE_CLOSE_WAIT;
        tcp_send_seg(p, TCP_ACK, 0, 0);
    }
    /* ACK işleme (5.2j: SACK skor tahtasi + RFC-benzeri kayip kurtarma) */
    if (flags & TCP_ACK) {
        if (ack > p->snd_una && ack <= p->snd_nxt) {
            uint32_t acked = ack - p->snd_una;
            p->snd_una = ack;
            p->dupacks = 0;
            tcp_txseg_ack(p, ack);
            /* 5.2i: slow start + CUBIC congestion avoidance */
            if (p->cwnd < p->ssthresh) {
                uint32_t inc = acked < TCP_MSS ? acked : TCP_MSS;
                p->cwnd += inc;
            } else {
                tcp_cubic_grow(p, acked);
            }
            if (p->cwnd > 32 * TCP_MSS) p->cwnd = 32 * TCP_MSS;
            if (p->cwnd < 2 * TCP_MSS) p->cwnd = 2 * TCP_MSS;
            if (p->in_recovery) {
                if ((int32_t)(ack - p->recover_seq) >= 0) {
                    p->in_recovery = 0;
                } else {
                    struct tcp_txseg* l = tcp_txseg_first_unsacked(p, 1);
                    if (l) (void)tcp_txseg_retransmit(p, l);
                }
            }
            if (p->snd_una == p->snd_nxt) {
                p->rex_active = 0;
                p->in_recovery = 0;
            }
        } else if (ack == p->snd_una && dlen == 0 &&
                   (p->rex_active || tcp_txseg_count_used(p) > 0)) {
            p->dupacks++;
            if (p->dupacks == 3) {
                /* 5.2i/5.2j: hizli yeniden iletim + CUBIC beta=0.7 azaltma */
                tcp_cong_event(p);
                p->in_recovery = 1;
                p->recover_seq = p->snd_nxt;
                struct tcp_txseg* l = tcp_txseg_first_unsacked(p, 1);
                if (l) (void)tcp_txseg_retransmit(p, l);
                else if (p->rex_active) tcp_resend(p);
            } else if (p->dupacks > 3 && p->in_recovery) {
                struct tcp_txseg* l = tcp_txseg_first_unsacked(p, 1);
                if (l) (void)tcp_txseg_retransmit(p, l);
            }
        }
    }
    /* 5.2c: FIN'imiz ACK'lendi -> pcb serbest */
    if (p->state == TCP_STATE_FIN_WAIT_1 && p->snd_una == p->snd_nxt) {
        p->state = TCP_STATE_CLOSED;
        p->rex_active = 0;
        p->used = 0;
    }
    return 0;
}

static int tcp_in_selftest = 0;
void tcp_timer_poll(void) {
    if (!tcp_in_selftest) tcp_tick();
}

void tcp_tick(void) {
    if (!tcp_on) return;
    uint32_t now = timer_get_ticks();
    for (int i = 0; i < TCP_MAXPCB; i++) {
        struct tcp_pcb* p = &pcbs[i];
        if (!p->used) continue;
        int abort = 0;
        if (p->rex_active && (int32_t)(now - p->rex_deadline) >= 0) {
            if (p->rex_count >= TCP_MAXRETX) abort = 1;
            else {
                tcp_resend(p);
                p->rex_deadline = now + tcp_rto;
            }
        }
        struct tcp_txseg* oldest = 0;
        for (int k = 0; k < TCP_MAX_TXSEG; k++) {
            struct tcp_txseg* t = &p->txsegs[k];
            if (!t->used || t->sacked) continue;
            if (!oldest || (int32_t)(t->seq - oldest->seq) < 0) oldest = t;
        }
        if (oldest && (int32_t)(now - oldest->deadline) >= 0) {
            if (oldest->rex_count >= TCP_MAXRETX) abort = 1;
            else (void)tcp_txseg_retransmit(p, oldest);
        }
        if (abort) {
            p->state = TCP_STATE_CLOSED;
            p->rex_active = 0;
            p->used = 0; /* 5.2c: basarisiz yeniden iletimde pcb serbest */
        }
    }
}

/* Test kancaları */
void tcp_set_rto(uint32_t ticks) { tcp_rto = ticks ? ticks : 1; }
void tcp_set_rwnd(int id, uint16_t wnd) {
    struct tcp_pcb* p = pcb_get(id);
    if (p) p->rcv_wnd = wnd;
}

int tcp_state(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? p->state : -1;
}
uint32_t tcp_snd_nxt(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? p->snd_nxt : 0;
}
uint32_t tcp_snd_una(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? p->snd_una : 0;
}
uint32_t tcp_rcv_nxt(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? p->rcv_nxt : 0;
}
int tcp_rlen(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? p->rlen : -1;
}
int tcp_cwnd(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? (int)p->cwnd : -1;
}
int tcp_cubic_wmax(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? (int)p->cubic_wmax : -1;
}
int tcp_ecn_ce_count(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? p->ecn_ce_count : -1;
}
int tcp_sack_peer_blocks(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? p->sack_peer_blocks : -1;
}
int tcp_sack_peer_block(int id, int idx, uint32_t* left, uint32_t* right) {
    struct tcp_pcb* p = pcb_get(id);
    if (!p || idx < 0 || idx >= p->sack_peer_count || idx >= TCP_MAX_SACK_BLOCKS)
        return -1;
    if (left) *left = p->sack_peer_left[idx];
    if (right) *right = p->sack_peer_right[idx];
    return 0;
}
int tcp_ooo_blocks(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? tcp_ooo_count(p) : -1;
}
int tcp_sack_sent_blocks(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? p->sack_sent_blocks : -1;
}
int tcp_txseg_count(int id) {
    struct tcp_pcb* p = pcb_get(id);
    return p ? tcp_txseg_count_used(p) : -1;
}
int tcp_txseg_get(int id, int idx, uint32_t* seq, int* len, int* sacked, int* rex_count) {
    struct tcp_pcb* p = pcb_get(id);
    if (!p || idx < 0) return -1;
    int n = 0;
    for (int i = 0; i < TCP_MAX_TXSEG; i++) {
        if (!p->txsegs[i].used) continue;
        if (n == idx) {
            if (seq) *seq = p->txsegs[i].seq;
            if (len) *len = (int)p->txsegs[i].len;
            if (sacked) *sacked = (int)p->txsegs[i].sacked;
            if (rex_count) *rex_count = (int)p->txsegs[i].rex_count;
            return 0;
        }
        n++;
    }
    return -1;
}
int tcp_rbuf_get(int id, char* out, int max) {
    struct tcp_pcb* p = pcb_get(id);
    if (!p || !out || max <= 0) return -1;
    int n = p->rlen < max ? p->rlen : max;
    for (int i = 0; i < n; i++) out[i] = (char)p->rbuf[i];
    return n;
}

/* 5.2: soket recv — tampondan kopyala ve tüket */
int tcp_recv_data(int id, char* out, int max) {
    struct tcp_pcb* p = pcb_get(id);
    if (!p || !out || max <= 0) return -1;
    int n = p->rlen < max ? p->rlen : max;
    if (n <= 0) return 0;
    for (int i = 0; i < n; i++) out[i] = (char)p->rbuf[i];
    for (int i = 0; i < p->rlen - n; i++) p->rbuf[i] = p->rbuf[i + n];
    p->rlen -= n;
    return n;
}

/* 5.2c: zarif kapanis — ESTABLISHED/CLOSE_WAIT'te FIN gonder, ACK'te serbest
 * birak. Diger durumlarda (veya FIN zaten gonderildiyse) hemen serbest birak. */
void tcp_close_pcb(int id) {
    struct tcp_pcb* p = pcb_get(id);
    if (!p) return;
    if ((p->state == TCP_STATE_ESTABLISHED || p->state == TCP_STATE_CLOSE_WAIT) &&
        !p->fin_sent) {
        uint32_t fseq = p->snd_nxt;
        p->snd_nxt = fseq + 1; /* FIN 1 sira tuketir */
        p->fin_sent = 1;
        p->state = TCP_STATE_FIN_WAIT_1;
        tcp_send_seg_at(p, fseq, TCP_FIN | TCP_ACK, 0, 0, 1);
        return;
    }
    p->used = 0;
    p->state = TCP_STATE_CLOSED;
    p->rex_active = 0;
    p->rlen = 0;
    p->listener = -1;
}

int tcp_listener_pending(int lid) {
    if (lid < 0 || lid >= TCP_MAXLISTEN || !listeners[lid].used) return 0;
    return listeners[lid].qn > 0 ? 1 : 0;
}

int tcp_craft(uint8_t* out, int max, uint8_t flags, uint32_t seq,
              uint32_t ack, const char* data, int len) {
    struct tcp_pcb* p = 0;
    for (int i = 0; i < TCP_MAXPCB; i++)
        if (pcbs[i].used) { p = &pcbs[i]; break; }
    if (!p) return -1;
    if (len < 0) len = 0;
    return frame_build(out, max, p->pmac_valid ? p->pmac : remote_mac,
                       p->rip, p->lip, p->rport, p->lport,
                       seq, ack, flags, 1024,
                       (const uint8_t*)data, data ? len : 0);
}

int tcp_inject_raw(const uint8_t* frame, int len) {
    return tcp_input(frame, len);
}

int tcp_inject_opts(int id, uint8_t flags, uint32_t seq, uint32_t ack,
                    const char* data, int len, uint8_t ip_ecn,
                    const uint8_t* opts, int optlen) {
    struct tcp_pcb* p = pcb_get(id);
    if (!p) return -1;
    uint8_t frame[TCP_ETHLEN + TCP_IPLEN + TCP_HDRLEN + 40 + TCP_MSS];
    int n = frame_build_ex(frame, sizeof(frame),
                           p->pmac_valid ? p->pmac : remote_mac,
                           p->rip, p->lip, p->rport, p->lport,
                           seq, ack, flags, 1024,
                           (const uint8_t*)data, data ? len : 0,
                           opts, optlen, ip_ecn);
    if (n < 0) return -1;
    return tcp_input(frame, n);
}

int tcp_inject(int id, uint8_t flags, uint32_t seq, uint32_t ack,
               const char* data, int len) {
    struct tcp_pcb* p = pcb_get(id);
    if (!p) return -1;
    uint8_t frame[TCP_ETHLEN + TCP_IPLEN + TCP_HDRLEN + TCP_MSS];
    int n = frame_build(frame, sizeof(frame),
                        p->pmac_valid ? p->pmac : remote_mac,
                        p->rip, p->lip, p->rport, p->lport, seq, ack, flags, 1024,
                        (const uint8_t*)data, data ? len : 0);
    if (n < 0) return -1;
    return tcp_input(frame, n);
}

/* 5.2b: pasif açılış API'si */
int tcp_listen(uint16_t lport, int backlog) {
    if (!tcp_on) tcp_init();
    if (lport == 0) return -1;
    for (int i = 0; i < TCP_MAXLISTEN; i++)
        if (listeners[i].used && listeners[i].lport == lport) return i;
    for (int i = 0; i < TCP_MAXLISTEN; i++) {
        if (!listeners[i].used) {
            listeners[i].used = 1;
            listeners[i].lport = lport;
            if (backlog <= 0) backlog = 1;
            if (backlog > TCP_ACCEPT_Q) backlog = TCP_ACCEPT_Q;
            listeners[i].backlog = backlog;
            listeners[i].qn = 0;
            return i;
        }
    }
    return -1;
}

int tcp_listener_accept(int lid) {
    if (lid < 0 || lid >= TCP_MAXLISTEN || !listeners[lid].used) return -1;
    struct tcp_listener* l = &listeners[lid];
    if (l->qn <= 0) return -1;
    int id = l->q[0];
    for (int i = 1; i < l->qn; i++) l->q[i - 1] = l->q[i];
    l->qn--;
    return id;
}

void tcp_listener_close(int lid) {
    if (lid < 0 || lid >= TCP_MAXLISTEN) return;
    listeners[lid].used = 0;
    listeners[lid].qn = 0;
}

int tcp_find_pcb(uint16_t lport, uint16_t rport) {
    for (int i = 0; i < TCP_MAXPCB; i++)
        if (pcbs[i].used && pcbs[i].lport == lport && pcbs[i].rport == rport)
            return i;
    return -1;
}

int tcp_inject_raw_seg(uint16_t sport, uint16_t dport, uint8_t flags,
                       uint32_t seq, uint32_t ack, const char* data, int len) {
    uint8_t frame[TCP_ETHLEN + TCP_IPLEN + TCP_HDRLEN + TCP_MSS];
    uint8_t sip[4] = {10, 0, 2, 2};
    int n = frame_build(frame, sizeof(frame), local_mac, sip, local_ip,
                        sport, dport, seq, ack, flags, 1024,
                        (const uint8_t*)data, data ? len : 0);
    if (n < 0) return -1;
    /* gelen çerçeve: kaynak MAC = uzak taraf (test) */
    for (int i = 0; i < 6; i++) frame[6 + i] = remote_mac[i];
    return tcp_input(frame, n);
}

int tcp_selftest(void) {
    int ok = 1;
    tcp_init();
    tcp_in_selftest = 1;
    tcp_set_rto(30);
    /* 1) El sıkışma */
    int tx0 = tcp_tx_count();
    int c = tcp_connect(0x0A000202u, 80);
    if (c < 0) ok = 0;
    uint32_t iss = 0;
    if (ok) {
        uint32_t sq = 0, ak = 0;
        uint8_t fl = 0;
        int ln = -1;
        tcp_tx_get(tx_n - 1, &sq, &ak, &fl, &ln);
        if (!(fl & TCP_SYN) || ln != 0) ok = 0;
        iss = sq;
        if (tcp_state(c) != TCP_STATE_SYN_SENT) ok = 0;
        /* SYN-ACK */
        if (tcp_inject(c, TCP_SYN | TCP_ACK, 5000, iss + 1, 0, 0) != 0) ok = 0;
        if (tcp_state(c) != TCP_STATE_ESTABLISHED) ok = 0;
        if (tcp_snd_una(c) != iss + 1) ok = 0;
        if (tcp_rcv_nxt(c) != 5001) ok = 0;
        if (tcp_tx_count() != tx0 + 2) ok = 0; /* SYN + ACK */
    }
    serial_puts("[14I] dbg hs="); serial_puthex((uint32_t)ok); serial_puts("\n");
    /* 2) Veri + ACK */
    if (ok) {
        int w = tcp_send_data(c, "HELLO", 5);
        if (w != 5) ok = 0;
        uint32_t nxt = tcp_snd_nxt(c);
        if (tcp_inject(c, TCP_ACK, 5001, nxt, 0, 0) != 0) ok = 0;
        if (tcp_snd_una(c) != nxt) ok = 0;
    }
    /* 3) Hızlı yeniden iletim: 3 yinelenen ACK */
    if (ok) {
        int before = tcp_tx_count();
        uint32_t nxt = tcp_snd_nxt(c);
        if (tcp_send_data(c, "WORLD", 5) != 5) ok = 0;
        for (int k = 0; k < 3; k++)
            tcp_inject(c, TCP_ACK, 5001, nxt, 0, 0);
        serial_puts("[14I] dbg tx="); serial_puthex((uint32_t)tcp_tx_count());
        serial_puts(" want="); serial_puthex((uint32_t)(before + 2));
        serial_puts(" una="); serial_puthex(tcp_snd_una(c));
        serial_puts(" nxt="); serial_puthex(tcp_snd_nxt(c));
        serial_puts("\n");
        if (tcp_tx_count() != before + 2) ok = 0; /* veri + hızlı-tx */
        {
            uint32_t sq = 0; int ln = -1; uint8_t fl = 0;
            tcp_tx_get(tcp_tx_count() - 1, &sq, 0, &fl, &ln);
            char db[8];
            tcp_tx_data(tcp_tx_count() - 1, db, sizeof(db));
            if (sq != nxt || ln != 5) ok = 0;
            if (db[0] != 'W' || db[4] != 'D') ok = 0;
            (void)fl;
        }
        /* Temizle: her şeyi onayla */
        if (tcp_inject(c, TCP_ACK, 5001, tcp_snd_nxt(c), 0, 0) != 0) ok = 0;
    }
    serial_puts("[14I] dbg fast="); serial_puthex((uint32_t)ok); serial_puts("\n");
    /* 4) RTO zaman aşımı: küçük RTO + bekle + tick */
    if (ok) {
        tcp_set_rto(3);
        int before = tcp_tx_count();
        if (tcp_send_data(c, "ZZZ", 3) != 3) ok = 0;
        /* ACK yok: süre dolumu beklenir */
        {
            extern uint32_t timer_get_ticks(void);
            uint32_t t0 = timer_get_ticks();
            while (timer_get_ticks() - t0 < 10) { }
        }
        tcp_tick();
        tcp_set_rto(30);
        if (tcp_tx_count() != before + 2) ok = 0; /* veri + rto-tx */
        if (tcp_inject(c, TCP_ACK, 5001, tcp_snd_nxt(c), 0, 0) != 0) ok = 0;
    }
    serial_puts("[14I] dbg rto="); serial_puthex((uint32_t)ok); serial_puts("\n");
    /* 5) Pencere: daralt, taşan veri düşer */
    if (ok) {
        tcp_set_rwnd(c, 8);
        int rl = tcp_rlen(c);
        if (tcp_inject(c, TCP_ACK | TCP_PSH, 5001, tcp_snd_una(c),
                       "0123456789ABCDEF", 16) != 0) ok = 0;
        if (tcp_rlen(c) != rl) ok = 0; /* düşmeli */
        tcp_set_rwnd(c, 1024);
        if (tcp_inject(c, TCP_ACK | TCP_PSH, 5001, tcp_snd_una(c),
                       "hi", 2) != 0) ok = 0;
        if (tcp_rlen(c) != rl + 2) ok = 0;
    }
    serial_puts("[14I] dbg win="); serial_puthex((uint32_t)ok); serial_puts("\n");
    /* 6) Bozuk checksum düşer */
    if (ok) {
        uint8_t fr[128];
        int n = tcp_craft(fr, sizeof(fr), TCP_ACK, 5001, tcp_snd_una(c), 0, 0);
        if (n > 0) {
            fr[n - 1] ^= 0xFF;
            int txb = tcp_tx_count();
            int rl = tcp_rlen(c);
            tcp_inject_raw(fr, n);
            if (tcp_tx_count() != txb || tcp_rlen(c) != rl) ok = 0;
        } else ok = 0;
    }
    tcp_in_selftest = 0;
    if (ok) {
        serial_puts("[14I] tcp rto/window/cksum [PASS]\n");
        vga_puts("[14I] tcp rto/window/cksum [PASS]\n");
        return 0;
    }
    serial_puts("[14I] tcp [FAIL]\n");
    vga_puts("[14I] tcp [FAIL]\n");
    return -1;
}
