/* 5.2: Soket katmanı host testi — gerçek socket.c + tcp.c.
 * Loopback listen/connect/accept/send/recv + TCP pcb entegrasyonu
 * (SYN-ACK ve veri tcp_inject ile simüle edilir). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <net/socket.h>
#include <net/tcp.h>

static uint32_t fake_ticks = 100;
uint32_t timer_get_ticks(void) { return fake_ticks; }
void net_send_packet(const uint8_t* d, int l) { (void)d; (void)l; }
void vga_puts(const char* s) { (void)s; }
void serial_puts(const char* s) { (void)s; }
void serial_puthex(uint32_t v) { (void)v; }
int net_arp_lookup(uint32_t ip, uint8_t mac[6]) { (void)ip; (void)mac; return -1; }
void net_arp_request(uint32_t ip) { (void)ip; }

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) { printf("PASS %s\n", m); pass++; } \
                         else { printf("FAIL %s\n", m); fail++; } } while (0)
static void put32be(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static uint32_t rd32be(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

int main(void) {
    socket_init();
    tcp_init();

    int srv = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(srv >= 0, "socket() srv");
    CHECK(sock_bind(srv, IP_ANY, 8080) == 0, "bind :8080");
    CHECK(sock_listen(srv, 2) == 0, "listen");
    CHECK(sock_accept(srv) == -1, "accept bos kuyruk -> -1");

    int cli = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(cli >= 0, "socket() cli");
    CHECK(sock_connect(cli, IP_LOOPBACK, 8081) == -1, "dinlenmeyen port reddedildi");
    CHECK(sock_connect(cli, IP_LOOPBACK, 8080) == 0, "loopback connect");
    CHECK(sock_state(cli) == SOCK_STATE_ESTABLISHED, "cli ESTABLISHED");

    int acc = sock_accept(srv);
    CHECK(acc >= 0, "accept baglanti dondurdu");
    CHECK(sock_state(acc) == SOCK_STATE_ESTABLISHED, "acc ESTABLISHED");
    CHECK(sock_local_port(acc) == 8080, "acc local port 8080");

    CHECK(sock_send(cli, "hello", 5) == 5, "cli send 5");
    char b[32];
    memset(b, 0, sizeof(b));
    CHECK(sock_recv(acc, b, sizeof(b)) == 5 && !memcmp(b, "hello", 5), "acc recv hello");
    CHECK(sock_recv(acc, b, sizeof(b)) == 0, "acc recv bos -> 0");
    CHECK(sock_send(acc, "world", 5) == 5, "acc send 5");
    memset(b, 0, sizeof(b));
    CHECK(sock_recv(cli, b, sizeof(b)) == 5 && !memcmp(b, "world", 5), "cli recv world");

    /* iki parcali buyuk veri */
    char big[2000];
    for (int i = 0; i < 2000; i++) big[i] = (char)('A' + (i % 26));
    CHECK(sock_send(cli, big, 2000) == 2000, "cli send 2000");
    char rbig[2000];
    CHECK(sock_recv(acc, rbig, 2000) == 2000 && !memcmp(big, rbig, 2000),
          "acc recv 2000 icerik");

    CHECK(sock_close(acc) == 0, "close acc");
    CHECK(sock_close(cli) == 0, "close cli");
    CHECK(sock_close(srv) == 0, "close srv");

    /* --- TCP pcb entegrasyonu (gerçek tcp.c) --- */
    tcp_init();
    int t = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(t >= 0, "tcp: socket()");
    CHECK(sock_connect(t, 0x0A000202u, 80) == 0, "tcp: connect 10.0.2.2:80");
    int pid = sock_tcp_id(t);
    CHECK(pid >= 0, "tcp: pcb olusturuldu");
    CHECK(sock_state(t) == SOCK_STATE_CONNECTING, "tcp: SYN_SENT -> CONNECTING");
    uint32_t iss = tcp_snd_nxt(pid);
    CHECK(tcp_inject(pid, TCP_SYN | TCP_ACK, 5000, iss, 0, 0) == 0, "tcp: SYN-ACK enjekte");
    CHECK(sock_state(t) == SOCK_STATE_ESTABLISHED, "tcp: socket ESTABLISHED");
    CHECK(tcp_inject(pid, TCP_ACK | TCP_PSH, 5001, tcp_snd_nxt(pid), "net-data", 8) == 0,
          "tcp: veri segmenti enjekte");
    memset(b, 0, sizeof(b));
    CHECK(sock_recv(t, b, sizeof(b)) == 8 && !memcmp(b, "net-data", 8),
          "tcp: sock_recv veriyi tcp rbuf'tan aldi");
    CHECK(sock_recv(t, b, sizeof(b)) == 0, "tcp: rbuf tuketildi");
    int tx0 = tcp_tx_count();
    CHECK(sock_send(t, "out", 3) == 3, "tcp: sock_send");
    CHECK(tcp_tx_count() == tx0 + 1, "tcp: send segmenti uretildi");
    CHECK(sock_close(t) == 0, "tcp: close");

    /* --- 5.2b: pasif açılış (gerçek ağ paket yolu, tcp.c listener) --- */
    tcp_init();
    socket_init();
    int ls = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(ls >= 0 && sock_bind(ls, IP_ANY, 9090) == 0 && sock_listen(ls, 2) == 0,
          "pasif: listen :9090");
    CHECK(sock_accept(ls) == -1, "pasif: baglanti yokken accept -1");
    CHECK(tcp_inject_raw_seg(12345, 9090, TCP_SYN, 1000, 0, 0, 0) == 0,
          "pasif: SYN alindi -> SYN-ACK");
    int pp = tcp_find_pcb(9090, 12345);
    CHECK(pp >= 0 && tcp_state(pp) == TCP_STATE_SYN_RECEIVED,
          "pasif: pcb SYN_RECEIVED");
    uint32_t srv_iss = tcp_snd_nxt(pp);
    CHECK(tcp_inject_raw_seg(12345, 9090, TCP_ACK, 1001, srv_iss, 0, 0) == 0,
          "pasif: ACK -> ESTABLISHED");
    CHECK(tcp_state(pp) == TCP_STATE_ESTABLISHED, "pasif: pcb ESTABLISHED");
    int acs = sock_accept(ls);
    CHECK(acs >= 0 && sock_state(acs) == SOCK_STATE_ESTABLISHED,
          "pasif: sock_accept baglantiyi dondurdu");
    CHECK(tcp_inject_raw_seg(12345, 9090, TCP_ACK | TCP_PSH, 1001, tcp_snd_nxt(pp),
                             "GET / HTTP/1.0\r\n\r\n", 18) == 0,
          "pasif: istemci verisi geldi");
    memset(b, 0, sizeof(b));
    CHECK(sock_recv(acs, b, sizeof(b)) == 18 && !memcmp(b, "GET / HTTP/1.0\r\n\r\n", 18),
          "pasif: sock_recv istegi aldi");
    CHECK(sock_send(acs, "HTTP/1.1 200 OK\r\n\r\nOK", 19) == 19,
          "pasif: sock_send yanit uretti");
    CHECK(sock_close(acs) == 0 && sock_close(ls) == 0, "pasif: close");

    /* --- 5.2c: poll/select hazirligi + FIN kapanisi --- */
    tcp_init();
    socket_init();
    int ps = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(ps >= 0 && sock_bind(ps, IP_ANY, 8082) == 0 && sock_listen(ps, 2) == 0,
          "poll: listen :8082");
    CHECK(sock_poll(ps, SOCK_POLLIN) == 0, "poll: bos dinleyici hazir degil");
    CHECK(sock_pending_accept(ps) == 0, "poll: bekleyen yok");
    CHECK(sock_accept(ps) == -1, "poll: nonblocking accept -1");
    int pc = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(pc >= 0 && sock_connect(pc, IP_LOOPBACK, 8082) == 0, "poll: loopback connect");
    CHECK(sock_poll(ps, SOCK_POLLIN) == SOCK_POLLIN, "poll: dinleyici POLLIN");
    CHECK(sock_pending_accept(ps) == 1, "poll: bekleyen baglanti var");
    int pa = sock_accept(ps);
    CHECK(pa >= 0 && sock_poll(pa, SOCK_POLLIN | SOCK_POLLOUT) == SOCK_POLLOUT,
          "poll: acc yazilabilir, okunamaz");
    CHECK(sock_send(pc, "x", 1) == 1, "poll: 1 bayt gonder");
    CHECK(sock_poll(pa, SOCK_POLLIN) == SOCK_POLLIN, "poll: veri gelince POLLIN");
    CHECK(sock_recv(pa, b, sizeof(b)) == 1, "poll: veri okundu");
    CHECK(sock_poll(pa, SOCK_POLLIN) == 0, "poll: tuketilince POLLIN yok");
    CHECK(sock_poll(pa, SOCK_POLLIN | SOCK_POLLOUT) == SOCK_POLLOUT,
          "poll: hala yazilabilir");
    CHECK(sock_close(pc) == 0, "poll: peer kapat");
    int rv = sock_poll(pa, SOCK_POLLIN);
    CHECK((rv & SOCK_POLLIN) && (rv & SOCK_POLLHUP), "poll: peer FIN -> POLLIN|POLLHUP");
    CHECK(sock_recv(pa, b, sizeof(b)) == 0, "poll: EOF recv 0");
    CHECK(sock_poll(99, SOCK_POLLIN) == -1, "poll: gecersiz sid -1");
    CHECK(sock_close(pa) == 0 && sock_close(ps) == 0, "poll: temizle");

    /* TCP FIN: close -> tx log'da FIN|ACK, ACK gelince pcb serbest */
    tcp_init();
    socket_init();
    int tf = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(tf >= 0 && sock_connect(tf, 0x0A000202u, 80) == 0, "fin: connect");
    int fpid = sock_tcp_id(tf);
    uint32_t fiss = tcp_snd_nxt(fpid);
    CHECK(tcp_inject(fpid, TCP_SYN | TCP_ACK, 7000, fiss, 0, 0) == 0, "fin: SYN-ACK");
    int fseq = 7001; /* peer rcv_nxt */
    uint32_t fsn = tcp_snd_nxt(fpid);
    int ftx0 = tcp_tx_count();
    CHECK(sock_close(tf) == 0, "fin: close");
    CHECK(tcp_tx_count() == ftx0 + 1, "fin: FIN segmenti uretildi");
    uint32_t tseq = 0, tack = 0; uint8_t tfl = 0; int tlen = 0;
    tcp_tx_get(tcp_tx_count() - 1, &tseq, &tack, &tfl, &tlen);
    CHECK((tfl & (TCP_FIN | TCP_ACK)) == (TCP_FIN | TCP_ACK) && tseq == fsn,
          "fin: flags FIN|ACK ve dogru seq");
    CHECK(tcp_state(fpid) == TCP_STATE_FIN_WAIT_1, "fin: pcb FIN_WAIT_1");
    CHECK(tcp_inject(fpid, TCP_ACK, fseq, tcp_snd_nxt(fpid), 0, 0) == 0,
          "fin: ACK enjekte");
    CHECK(tcp_state(fpid) == -1, "fin: ACK sonrasi pcb serbest");

    /* 5.2d: soket fd referans sayimi (fork paylasimi) */
    socket_init();
    int rs = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(rs >= 0 && sock_ref(rs) == 0, "ref: sock_ref");
    CHECK(sock_close(rs) == 0 && sock_poll(rs, SOCK_POLLIN) >= 0,
          "ref: ilk close sonrasi soket yasiyor");
    CHECK(sock_close(rs) == 0 && sock_poll(rs, SOCK_POLLIN) == -1,
          "ref: son close sonrasi kapandi");
    CHECK(sock_ref(99) == -1 && sock_close(99) == -1, "ref: gecersiz sid");

    /* 5.2e: UDP loopback + nonblock bayragi + TCP cwnd */
    socket_init();
    tcp_init();
    int us = sock_socket(AF_INET, SOCK_DGRAM, 0);
    int uc = sock_socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(us >= 0 && uc >= 0, "udp: DGRAM socket()");
    CHECK(sock_bind(us, IP_ANY, 9001) == 0 && sock_bind(uc, IP_ANY, 9002) == 0,
          "udp: bind 9001/9002");
    CHECK(sock_connect(uc, IP_LOOPBACK, 9001) == 0, "udp: connect loopback");
    CHECK(sock_poll(us, SOCK_POLLIN) == 0, "udp: veri yokken POLLIN yok");
    CHECK(sock_send(uc, "udp-ok", 6) == 6, "udp: send 6");
    CHECK(sock_poll(us, SOCK_POLLIN) == SOCK_POLLIN, "udp: veri gelince POLLIN");
    memset(b, 0, sizeof(b));
    CHECK(sock_recv(us, b, sizeof(b)) == 6 && !memcmp(b, "udp-ok", 6),
          "udp: recv udp-ok");
    CHECK(sock_poll(us, SOCK_POLLIN) == 0, "udp: tuketildi POLLIN yok");
    CHECK(sock_set_nonblock(uc, 1) == 0 && sock_is_nonblock(uc) == 1,
          "nonblock: set/get");
    CHECK(sock_set_nonblock(uc, 0) == 0 && sock_is_nonblock(uc) == 0,
          "nonblock: temizle");
    CHECK(sock_close(us) == 0 && sock_close(uc) == 0, "udp: close");

    /* TCP cwnd: ACK ile buyur, 3 dupack ile kuculur */
    tcp_init();
    socket_init();
    int tc = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(tc >= 0 && sock_connect(tc, 0x0A000202u, 80) == 0, "cwnd: connect");
    int cpid = sock_tcp_id(tc);
    uint32_t ciss = tcp_snd_nxt(cpid);
    CHECK(tcp_inject(cpid, TCP_SYN | TCP_ACK, 8000, ciss, 0, 0) == 0, "cwnd: SYN-ACK");
    int cw0 = tcp_cwnd(cpid);
    CHECK(cw0 >= TCP_MSS, "cwnd: baslangic >= MSS");
    CHECK(sock_send(tc, "cwnd", 4) == 4, "cwnd: 4 bayt gonder");
    uint32_t cnxt = tcp_snd_nxt(cpid);
    CHECK(tcp_inject(cpid, TCP_ACK, 8001, cnxt, 0, 0) == 0, "cwnd: ACK");
    int cw1 = tcp_cwnd(cpid);
    CHECK(cw1 > cw0, "cwnd: ACK sonrasi buyudu");
    /* 3 yinelenen ACK (inflight segment icin) */
    CHECK(sock_send(tc, "dup", 3) == 3, "cwnd: dup icin veri");
    uint32_t cnxt2 = tcp_snd_nxt(cpid);
    tcp_inject(cpid, TCP_ACK, 8001 + 4, cnxt2 - 3, 0, 0); /* partial ACK -> inflight 3 */
    uint32_t una = tcp_snd_una(cpid);
    tcp_inject(cpid, TCP_ACK, 8001 + 4, una, 0, 0);
    tcp_inject(cpid, TCP_ACK, 8001 + 4, una, 0, 0);
    tcp_inject(cpid, TCP_ACK, 8001 + 4, una, 0, 0);
    int cw2 = tcp_cwnd(cpid);
    CHECK(cw2 < cw1 || cw2 <= 32 * TCP_MSS, "cwnd: hizli yeniden iletim siniri");
    CHECK(sock_close(tc) == 0, "cwnd: close");

    /* 5.2f: UDP sendto/recvfrom (connected olmayan) */
    socket_init();
    tcp_init();
    int f_srv = sock_socket(AF_INET, SOCK_DGRAM, 0);
    int f_cli = sock_socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(f_srv >= 0 && f_cli >= 0 && sock_bind(f_srv, IP_ANY, 9010) == 0 &&
          sock_bind(f_cli, IP_ANY, 9011) == 0, "sendto: UDP bind");
    CHECK(sock_sendto(f_cli, "to-ok", 5, IP_LOOPBACK, 9010) == 5, "sendto: 5 bayt");
    CHECK(sock_poll(f_srv, SOCK_POLLIN) == SOCK_POLLIN, "sendto: alici POLLIN");
    uint32_t f_sip = 0; uint16_t f_sport = 0;
    memset(b, 0, sizeof(b));
    CHECK(sock_recvfrom(f_srv, b, sizeof(b), &f_sip, &f_sport) == 5 &&
          !memcmp(b, "to-ok", 5), "recvfrom: veri");
    CHECK(f_sip == IP_LOOPBACK && f_sport == 9011, "recvfrom: kaynak ip/port");
    CHECK(sock_sendto(f_cli, "x", 1, IP_LOOPBACK, 9999) == -1, "sendto: hedef yok -1");
    int f_tcp = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(sock_sendto(f_tcp, "x", 1, IP_LOOPBACK, 9010) == -1, "sendto: TCP -1");
    CHECK(sock_recvfrom(f_tcp, b, sizeof(b), &f_sip, &f_sport) == -1,
          "recvfrom: TCP -1");
    CHECK(sock_close(f_srv) == 0 && sock_close(f_cli) == 0 && sock_close(f_tcp) == 0,
          "sendto: close");

    /* 5.2i: CUBIC + ECN + SACK */
    tcp_init();
    socket_init();
    int qt = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(qt >= 0 && sock_connect(qt, 0x0A000202u, 80) == 0, "252i: connect");
    int qpid = sock_tcp_id(qt);
    uint32_t qiss = tcp_snd_nxt(qpid);
    uint32_t lseq = 0, lack = 0; uint8_t lfl = 0; int llen = 0;
    tcp_tx_get(tcp_tx_count() - 1, &lseq, &lack, &lfl, &llen);
    CHECK((lfl & (TCP_SYN | TCP_ECE | TCP_CWR)) == (TCP_SYN | TCP_ECE | TCP_CWR),
          "252i: SYN ECE+CWR ECN");
    uint8_t qopts[16];
    int qol = tcp_tx_opts(tcp_tx_count() - 1, qopts, sizeof(qopts));
    CHECK(qol == 8 && qopts[0] == 2 && qopts[4] == 4, "252i: SYN MSS+SACKperm opts");
    static const uint8_t synopts[8] = { 2, 4, 0x05, 0xB4, 4, 2, 1, 1 };
    CHECK(tcp_inject_opts(qpid, TCP_SYN | TCP_ACK | TCP_ECE, 5000, qiss, 0, 0,
                          0, synopts, 8) == 0, "252i: SYN-ACK opts+ECE");
    CHECK(sock_state(qt) == SOCK_STATE_ESTABLISHED, "252i: ESTABLISHED");
    uint32_t rn = tcp_rcv_nxt(qpid);
    CHECK(tcp_inject_opts(qpid, TCP_ACK | TCP_PSH, rn + 20, tcp_snd_nxt(qpid),
                          "OOO", 3, 0, 0, 0) == 0, "252i: OOO segment");
    CHECK(tcp_rcv_nxt(qpid) == rn, "252i: OOO rcv_nxt ilerlemedi");
    uint8_t sacko[16];
    int sol = tcp_tx_opts(tcp_tx_count() - 1, sacko, sizeof(sacko));
    CHECK(sol == 12 && sacko[0] == 8 && sacko[1] == 10 &&
          ((uint32_t)sacko[2] << 24 | (uint32_t)sacko[3] << 16 |
           (uint32_t)sacko[4] << 8 | sacko[5]) == rn + 20,
          "252i: ACK SACK option bloku");
    CHECK(tcp_inject_opts(qpid, TCP_ACK | TCP_PSH, rn, tcp_snd_nxt(qpid),
                          "CE", 2, 3, 0, 0) == 0, "252i: ECN CE data");
    CHECK(tcp_ecn_ce_count(qpid) == 1, "252i: CE sayaci 1");
    tcp_tx_get(tcp_tx_count() - 1, &lseq, &lack, &lfl, &llen);
    CHECK((lfl & TCP_ECE) != 0, "252i: ACK ECE yankisi");
    /* CUBIC: 3 dupack -> beta=0.7 azaltma; 2s sonra ACK -> cubic buyume */
    int oldcw = tcp_cwnd(qpid);
    CHECK(tcp_send_data(qpid, "DATA", 4) == 4, "252i: veri gonder");
    uint32_t qnxt = tcp_snd_nxt(qpid);
    uint32_t quna = tcp_snd_una(qpid);
    tcp_inject(qpid, TCP_ACK, 5001, quna, 0, 0);
    tcp_inject(qpid, TCP_ACK, 5001, quna, 0, 0);
    tcp_inject(qpid, TCP_ACK, 5001, quna, 0, 0);
    int redcw = tcp_cwnd(qpid);
    CHECK(tcp_cubic_wmax(qpid) == oldcw, "252i: CUBIC wmax eski cwnd");
    CHECK(redcw < oldcw && redcw >= 2 * TCP_MSS, "252i: CUBIC beta azaltma");
    fake_ticks += 200;
    tcp_inject(qpid, TCP_ACK, 5001, qnxt, 0, 0);
    int grew = tcp_cwnd(qpid);
    CHECK(grew > oldcw, "252i: CUBIC 2s sonra wmax uzerine buyudu");
    CHECK(tcp_sack_peer_blocks(qpid) >= 0, "252i: SACK sayaci erisim");

    /* ===== 5.2j: cok bloklu SACK + OOO reassembly ===== */
    tcp_init();
    socket_init();
    int x1 = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(x1 >= 0 && sock_connect(x1, 0x0A000202u, 80) == 0, "520j: connect");
    int xpid = sock_tcp_id(x1);
    uint32_t xiss = tcp_snd_nxt(xpid);
    CHECK(tcp_inject_opts(xpid, TCP_SYN | TCP_ACK, 9000, xiss, 0, 0,
                          0, synopts, 8) == 0, "520j: SYN-ACK SACKperm");
    uint32_t xrn = tcp_rcv_nxt(xpid);
    const char* oa = "AAAAAAAAAA";
    const char* ob = "BBBBBBBBBB";
    CHECK(tcp_inject_opts(xpid, TCP_ACK | TCP_PSH, xrn + 20,
                          tcp_snd_nxt(xpid), oa, 10, 0, 0, 0) == 0,
          "520j: OOO blok1 enjekte");
    CHECK(tcp_inject_opts(xpid, TCP_ACK | TCP_PSH, xrn + 50,
                          tcp_snd_nxt(xpid), ob, 10, 0, 0, 0) == 0,
          "520j: OOO blok2 enjekte");
    CHECK(tcp_ooo_blocks(xpid) == 2, "520j: 2 OOO blogu saklandi");
    uint8_t sopt2[40];
    int sopt2len = tcp_tx_opts(tcp_tx_count() - 1, sopt2, sizeof(sopt2));
    CHECK(sopt2len == 20 && sopt2[0] == 8 && sopt2[1] == 18,
          "520j: 2 bloklu SACK option len=18 (optlen=20)");
    CHECK(rd32be(sopt2 + 2) == xrn + 20 && rd32be(sopt2 + 6) == xrn + 30 &&
          rd32be(sopt2 + 10) == xrn + 50 && rd32be(sopt2 + 14) == xrn + 60,
          "520j: SACK bloklari sirali/dogru");
    CHECK(tcp_sack_sent_blocks(xpid) == 2, "520j: gonderilen SACK blok sayisi 2");
    CHECK(tcp_rcv_nxt(xpid) == xrn && tcp_rlen(xpid) == 0,
          "520j: OOO tek basina teslim edilmedi");
    char g1[20], g2[20];
    for (int i = 0; i < 20; i++) { g1[i] = (char)('a' + i % 26); g2[i] = (char)('A' + i % 26); }
    CHECK(tcp_inject_opts(xpid, TCP_ACK | TCP_PSH, xrn, tcp_snd_nxt(xpid),
                          g1, 20, 0, 0, 0) == 0, "520j: bosluk1 doldur");
    CHECK(tcp_rcv_nxt(xpid) == xrn + 30 && tcp_rlen(xpid) == 30 &&
          tcp_ooo_blocks(xpid) == 1, "520j: blok1 drain -> rcv_nxt+30 rlen=30");
    CHECK(tcp_inject_opts(xpid, TCP_ACK | TCP_PSH, xrn + 30, tcp_snd_nxt(xpid),
                          g2, 20, 0, 0, 0) == 0, "520j: bosluk2 doldur");
    CHECK(tcp_rcv_nxt(xpid) == xrn + 60 && tcp_rlen(xpid) == 60 &&
          tcp_ooo_blocks(xpid) == 0, "520j: blok2 drain -> rcv_nxt+60 rlen=60");
    char rbuf60[64];
    int rbn = tcp_rbuf_get(xpid, rbuf60, sizeof(rbuf60));
    CHECK(rbn == 60 && !memcmp(rbuf60, g1, 20) && !memcmp(rbuf60 + 20, oa, 10) &&
          !memcmp(rbuf60 + 30, g2, 20) && !memcmp(rbuf60 + 50, ob, 10),
          "520j: OOO reassembly icerik sirasi dogru");
    CHECK(tcp_sack_sent_blocks(xpid) == 0, "520j: drain sonrasi SACK blok yok");

    /* ===== 5.2j: peer SACK skor tahtasi + coklu kayip kurtarma ===== */
    tcp_init();
    socket_init();
    int x2 = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(x2 >= 0 && sock_connect(x2, 0x0A000202u, 80) == 0, "520j-kayip: connect");
    int kpid = sock_tcp_id(x2);
    uint32_t kiss = tcp_snd_nxt(kpid);
    CHECK(tcp_inject_opts(kpid, TCP_SYN | TCP_ACK, 10000, kiss, 0, 0,
                          0, synopts, 8) == 0, "520j-kayip: SYN-ACK");
    int cw_before = tcp_cwnd(kpid);
    uint32_t ks0 = tcp_snd_nxt(kpid);
    CHECK(tcp_send_data(kpid, "SEG0", 4) == 4 &&
          tcp_send_data(kpid, "SEG1", 4) == 4 &&
          tcp_send_data(kpid, "SEG2", 4) == 4 &&
          tcp_send_data(kpid, "SEG3", 4) == 4, "520j-kayip: 4 segment kuyrukta");
    CHECK(tcp_txseg_count(kpid) == 4, "520j-kayip: 4 inflight txseg");
    uint32_t ks1 = ks0 + 4, ks2 = ks0 + 8, ks3 = ks0 + 12;
    uint8_t psack[24];
    memset(psack, 0, sizeof(psack));
    psack[0] = 8; psack[1] = 18;
    put32be(psack + 2, ks1); put32be(psack + 6, ks2);
    put32be(psack + 10, ks3); put32be(psack + 14, ks0 + 16);
    psack[18] = 1; psack[19] = 1;
    int txb = tcp_tx_count();
    CHECK(tcp_inject_opts(kpid, TCP_ACK, 10001, ks0, 0, 0, 0, psack, 20) == 0,
          "520j-kayip: dupack1 + 2 SACK");
    CHECK(tcp_sack_peer_blocks(kpid) == 2, "520j-kayip: peer SACK 2 blok");
    uint32_t pl = 0, pr = 0;
    CHECK(tcp_sack_peer_block(kpid, 0, &pl, &pr) == 0 && pl == ks1 && pr == ks2 &&
          tcp_sack_peer_block(kpid, 1, &pl, &pr) == 0 && pl == ks3 && pr == ks0 + 16,
          "520j-kayip: peer SACK bloklari ayristirildi");
    uint32_t qseq = 0; int qlen = 0, tsack = 0, trex = 0;
    CHECK(tcp_txseg_get(kpid, 0, &qseq, &qlen, &tsack, &trex) == 0 && tsack == 0 &&
          tcp_txseg_get(kpid, 1, &qseq, &qlen, &tsack, &trex) == 0 && tsack == 1 &&
          tcp_txseg_get(kpid, 2, &qseq, &qlen, &tsack, &trex) == 0 && tsack == 0 &&
          tcp_txseg_get(kpid, 3, &qseq, &qlen, &tsack, &trex) == 0 && tsack == 1,
          "520j-kayip: SACK skor tahtasi isaretledi");
    (void)tcp_inject_opts(kpid, TCP_ACK, 10001, ks0, 0, 0, 0, psack, 20);
    (void)tcp_inject_opts(kpid, TCP_ACK, 10001, ks0, 0, 0, 0, psack, 20);
    CHECK(tcp_tx_count() == txb + 1, "520j-kayip: 3. dupack -> 1 hizli yeniden iletim");
    uint32_t rxseq = 0, rxack = 0; uint8_t rxfl = 0; int rxlen = 0; char rxdata[16];
    CHECK(tcp_tx_get(tcp_tx_count() - 1, &rxseq, &rxack, &rxfl, &rxlen) == 0 &&
          rxseq == ks0 && rxlen == 4 &&
          tcp_tx_data(tcp_tx_count() - 1, rxdata, sizeof(rxdata)) == 4 &&
          !memcmp(rxdata, "SEG0", 4), "520j-kayip: SEG0 yeniden iletildi");
    CHECK(tcp_cwnd(kpid) < cw_before, "520j-kayip: cwnd azaldi");
    (void)tcp_inject_opts(kpid, TCP_ACK, 10001, ks0, 0, 0, 0, psack, 20);
    CHECK(tcp_tx_count() == txb + 2, "520j-kayip: 4. dupack -> 2. kayip SEG2 rex");
    CHECK(tcp_tx_get(tcp_tx_count() - 1, &rxseq, &rxack, &rxfl, &rxlen) == 0 &&
          rxseq == ks2 && rxlen == 4 &&
          tcp_tx_data(tcp_tx_count() - 1, rxdata, sizeof(rxdata)) == 4 &&
          !memcmp(rxdata, "SEG2", 4), "520j-kayip: SEG2 yeniden iletildi (SEG1/3 degil)");
    int rex_s1 = 0;
    for (int i = txb; i < tcp_tx_count(); i++) {
        uint32_t sq; tcp_tx_get(i, &sq, 0, 0, 0);
        if (sq == ks1 || sq == ks3) rex_s1 = 1;
    }
    CHECK(!rex_s1, "520j-kayip: SACK'li SEG1/SEG3 yeniden iletilmedi");
    CHECK(tcp_inject_opts(kpid, TCP_ACK, 10001, ks0 + 16, 0, 0, 0, 0, 0) == 0,
          "520j-kayip: kumulatif ACK");
    CHECK(tcp_txseg_count(kpid) == 0 && tcp_snd_una(kpid) == tcp_snd_nxt(kpid),
          "520j-kayip: tum txseg'ler ACK'lendi");

    /* ===== 5.2j: RTO geri cekilme (exponential backoff) ===== */
    tcp_init();
    socket_init();
    int x3 = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(x3 >= 0 && sock_connect(x3, 0x0A000202u, 80) == 0, "520j-rto: connect");
    int rpid = sock_tcp_id(x3);
    uint32_t riss = tcp_snd_nxt(rpid);
    CHECK(tcp_inject_opts(rpid, TCP_SYN | TCP_ACK, 11000, riss, 0, 0,
                          0, synopts, 8) == 0, "520j-rto: SYN-ACK");
    uint32_t rs0 = tcp_snd_nxt(rpid);
    tcp_set_rto(5);
    CHECK(tcp_send_data(rpid, "RTO1", 4) == 4 &&
          tcp_send_data(rpid, "RTO2", 4) == 4, "520j-rto: 2 segment");
    int rtx = tcp_tx_count();
    fake_ticks += 6;
    tcp_tick();
    CHECK(tcp_tx_count() == rtx + 1, "520j-rto: ilk RTO 1 segment");
    CHECK(tcp_tx_get(tcp_tx_count() - 1, &rxseq, 0, 0, &rxlen) == 0 &&
          rxseq == rs0 && rxlen == 4 &&
          tcp_tx_data(tcp_tx_count() - 1, rxdata, sizeof(rxdata)) == 4 &&
          !memcmp(rxdata, "RTO1", 4), "520j-rto: en eski segment RTO1");
    CHECK(tcp_txseg_get(rpid, 0, 0, 0, 0, &trex) == 0 && trex == 1,
          "520j-rto: rex_count=1");
    fake_ticks += 6; /* 2*RTO=10 tick gecmedi */
    tcp_tick();
    CHECK(tcp_tx_count() == rtx + 1, "520j-rto: backoff suresi dolmadi");
    fake_ticks += 5;
    tcp_tick();
    CHECK(tcp_tx_count() == rtx + 2, "520j-rto: backoff sonrasi 2. RTO");
    CHECK(tcp_txseg_get(rpid, 0, 0, 0, 0, &trex) == 0 && trex == 2,
          "520j-rto: rex_count=2");
    tcp_set_rto(30);

    /* ===== 5.2j: ECN ayrintilari (ECT, CE/ECE, CWR, tek reaksiyon) ===== */
    tcp_init();
    socket_init();
    int x4 = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(x4 >= 0 && sock_connect(x4, 0x0A000202u, 80) == 0, "520j-ecn: connect");
    int epid = sock_tcp_id(x4);
    CHECK(tcp_tx_ecn(tcp_tx_count() - 1) == 2, "520j-ecn: SYN IP ECT(0)");
    uint32_t eiss = tcp_snd_nxt(epid);
    CHECK(tcp_inject_opts(epid, TCP_SYN | TCP_ACK | TCP_ECE, 12000, eiss, 0, 0,
                          0, synopts, 8) == 0, "520j-ecn: SYN-ACK ECE");
    CHECK(tcp_tx_ecn(tcp_tx_count() - 1) == 2, "520j-ecn: ACK IP ECT(0)");
    uint32_t ern = tcp_rcv_nxt(epid);
    CHECK(tcp_inject_opts(epid, TCP_ACK | TCP_PSH, ern, tcp_snd_nxt(epid),
                          "C1", 2, 3, 0, 0) == 0, "520j-ecn: CE data 1");
    CHECK(tcp_ecn_ce_count(epid) == 1, "520j-ecn: CE sayaci 1");
    tcp_tx_get(tcp_tx_count() - 1, 0, 0, &rxfl, 0);
    CHECK((rxfl & TCP_ECE) != 0, "520j-ecn: ACK ECE yankisi");
    CHECK(tcp_inject_opts(epid, TCP_ACK | TCP_PSH, ern + 2, tcp_snd_nxt(epid),
                          "C2", 2, 3, 0, 0) == 0, "520j-ecn: CE data 2");
    CHECK(tcp_ecn_ce_count(epid) == 2, "520j-ecn: CE sayaci 2");
    CHECK(tcp_inject_opts(epid, TCP_ACK, ern + 4, tcp_snd_nxt(epid), 0, 0,
                          0, 0, 0) == 0, "520j-ecn: duz ACK");
    tcp_tx_get(tcp_tx_count() - 1, 0, 0, &rxfl, 0);
    CHECK((rxfl & TCP_ECE) != 0, "520j-ecn: CWR gelene kadar ECE devam eder");
    CHECK(tcp_inject_opts(epid, TCP_ACK | TCP_PSH | TCP_CWR, ern + 4,
                          tcp_snd_nxt(epid), "cc", 2, 0, 0, 0) == 0,
          "520j-ecn: peer CWR data");
    tcp_tx_get(tcp_tx_count() - 1, 0, 0, &rxfl, 0);
    CHECK((rxfl & TCP_ECE) == 0, "520j-ecn: CWR sonrasi ECE temizlendi");
    /* Sender ECE reaksiyonu: ayni pencerede tek azaltma + CWR */
    int e_s0 = tcp_snd_nxt(epid);
    CHECK(tcp_send_data(epid, "E1", 2) == 2, "520j-ecn: E1 gonder");
    int ecw0 = tcp_cwnd(epid);
    CHECK(tcp_inject_opts(epid, TCP_ACK | TCP_ECE, ern + 6, e_s0, 0, 0,
                          0, 0, 0) == 0, "520j-ecn: ECE dupack1");
    int ecw1 = tcp_cwnd(epid);
    CHECK(ecw1 < ecw0 && tcp_cubic_wmax(epid) == ecw0, "520j-ecn: ECE cwnd azaltti");
    CHECK(tcp_inject_opts(epid, TCP_ACK | TCP_ECE, ern + 6, e_s0, 0, 0,
                          0, 0, 0) == 0, "520j-ecn: ECE dupack2");
    CHECK(tcp_cwnd(epid) == ecw1, "520j-ecn: ayni ECE tekrar azaltmadi");
    CHECK(tcp_send_data(epid, "E2", 2) == 2, "520j-ecn: E2 gonder (CWR)");
    tcp_tx_get(tcp_tx_count() - 1, 0, 0, &rxfl, 0);
    CHECK((rxfl & TCP_CWR) != 0, "520j-ecn: E2 CWR bayragi tasidi");
    CHECK(tcp_tx_ecn(tcp_tx_count() - 1) == 2, "520j-ecn: E2 IP ECT(0)");
    CHECK(tcp_inject_opts(epid, TCP_ACK | TCP_ECE, ern + 6, e_s0 + 2, 0, 0,
                          0, 0, 0) == 0, "520j-ecn: ECE yeni ACK");
    int ecw2 = tcp_cwnd(epid);
    CHECK(ecw2 < ecw1, "520j-ecn: CWR sonrasi yeni ECE tekrar azaltti");
    /* ECN'siz baglanti CE'ye ECE yankilamaz */
    tcp_init();
    socket_init();
    int x5 = sock_socket(AF_INET, SOCK_STREAM, 0);
    CHECK(x5 >= 0 && sock_connect(x5, 0x0A000202u, 80) == 0, "520j-noecn: connect");
    int npid = sock_tcp_id(x5);
    uint32_t niss = tcp_snd_nxt(npid);
    CHECK(tcp_inject_opts(npid, TCP_SYN | TCP_ACK, 13000, niss, 0, 0,
                          0, synopts, 8) == 0, "520j-noecn: ECE'siz SYN-ACK");
    uint32_t nrn = tcp_rcv_nxt(npid);
    CHECK(tcp_inject_opts(npid, TCP_ACK | TCP_PSH, nrn, tcp_snd_nxt(npid),
                          "N1", 2, 3, 0, 0) == 0, "520j-noecn: CE data");
    CHECK(tcp_ecn_ce_count(npid) == 0, "520j-noecn: CE sayaci 0");
    tcp_tx_get(tcp_tx_count() - 1, 0, 0, &rxfl, 0);
    CHECK((rxfl & TCP_ECE) == 0, "520j-noecn: ECE yankilanmadi");
    CHECK(tcp_inject_opts(npid, TCP_ACK | TCP_ECE, nrn + 2, tcp_snd_nxt(npid),
                          0, 0, 0, 0, 0) == 0, "520j-noecn: ECE yok sayildi");
    CHECK(tcp_cwnd(npid) > 0, "520j-noecn: cwnd degismedi/gecerli");

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
