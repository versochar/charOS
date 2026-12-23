/* charOS is kontrolu / PTY termios testi (wjobtest64): etkilesimli wsh64
 * uzerinden jobs/fg/bg/kill/Ctrl-Z/Ctrl-C, arka plan SIGTTIN/SIGTTOU,
 * WCONTINUED, Ctrl-D EOF ve IXON dogrulamasi. */
#include "user64/charos64.h"

static long g_cfd = -1;

static void clog(const char *s) {
    if (g_cfd >= 0) (void)u_write_fd((int)g_cfd, s, u_strlen(s));
}
static void jfail(const char *name, const char *buf) {
    clog("[JOB] FAIL "); clog(name); clog(" got=");
    for (int i = 0; buf && buf[i] && i < 360; i++) {
        char c = buf[i];
        if (c == '\n') clog("\\n");
        else { char b[2]; b[0] = c; b[1] = 0; clog(b); }
    }
    clog("\n");
}
static int contains(const char *hay, const char *needle) {
    if (!needle[0]) return 1;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] == needle[j]) j++;
        if (!needle[j]) return 1;
    }
    return 0;
}
static void termios_defaults(struct termios_min *t) {
    for (int i = 0; i < (int)sizeof(*t); i++) ((char *)t)[i] = 0;
    t->c_cc[VINTR] = 3; t->c_cc[VQUIT] = 28; t->c_cc[VERASE] = 127;
    t->c_cc[VKILL] = 21; t->c_cc[VEOF] = 4; t->c_cc[VTIME] = 0;
    t->c_cc[VMIN] = 1; t->c_cc[VSWTC] = 0; t->c_cc[VSTART] = 17;
    t->c_cc[VSTOP] = 19; t->c_cc[VSUSP] = 26; t->c_cc[VEOL] = 0;
    t->c_cc[VREPRINT] = 18; t->c_cc[VDISCARD] = 0; t->c_cc[VWERASE] = 23;
    t->c_cc[VLNEXT] = 22; t->c_cc[VEOL2] = 0;
    t->iflag = ICRNL | IXON;
    t->oflag = OPOST | ONLCR;
    t->cflag = CREAD | CS8;
    t->lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | IEXTEN;
}
static int open_fresh_pty(long *master, int *slave) {
    long m = u_posix_openpt(O_RDWR | O_NONBLOCK);
    if (m < 0) return -1;
    if (u_grantpt((int)m) != 0 || u_unlockpt((int)m) != 0) { (void)u_close((int)m); return -1; }
    int s = (int)u_ioctl((int)m, TIOCGPTPEER, (void *)(long)(O_RDWR | O_NONBLOCK));
    if (s < 0) { (void)u_close((int)m); return -1; }
    *master = m; *slave = s;
    return 0;
}
static int read_exact(int fd, u8 *out, int want, int timeout_ms) {
    int got = 0, waited = 0;
    while (got < want) {
        long n = u_read_fd(fd, out + got, (unsigned long)(want - got));
        if (n > 0) { got += (int)n; continue; }
        if (waited >= timeout_ms) break;
        u_sleep_ms(5); waited += 5;
    }
    return got;
}
static int pty_empty(int fd) {
    u8 b[8];
    for (int i = 0; i < 10; i++) {
        long n = u_read_fd(fd, b, sizeof(b));
        if (n > 0) return 0;
        if (n == 0) return 1;
        if (n != -11) return 0;
        u_sleep_ms(5);
    }
    return 1;
}
static int make_pty(long *master, int *slave, u32 lflag, u32 iflag) {
    long m = u_posix_openpt(O_RDWR | O_NONBLOCK);
    if (m < 0) return -1;
    if (u_grantpt((int)m) != 0 || u_unlockpt((int)m) != 0) { (void)u_close((int)m); return -1; }
    struct termios_min t;
    termios_defaults(&t);
    t.iflag = iflag; t.lflag = lflag; t.oflag = 0; t.cflag = CREAD | CS8;
    (void)u_tcsetattr((int)m, TCSANOW, &t);
    struct winsize ws;
    ws.ws_row = 24; ws.ws_col = 80; ws.ws_xpixel = 0; ws.ws_ypixel = 0;
    (void)u_ioctl((int)m, TIOCSWINSZ, &ws);
    int s = (int)u_ioctl((int)m, TIOCGPTPEER, (void *)(long)(O_RDWR | O_NONBLOCK));
    if (s < 0) { (void)u_close((int)m); return -1; }
    *master = m; *slave = s;
    return 0;
}
static int read_until(int fd, char *buf, int cap, int *len, const char *needle, int timeout_ms) {
    int elapsed = 0;
    for (;;) {
        if (contains(buf, needle)) return 1;
        if (*len < cap - 1) {
            long n = u_read_fd(fd, buf + *len, (unsigned long)(cap - 1 - *len));
            if (n > 0) { *len += (int)n; buf[*len] = 0; continue; }
            if (n == 0) return 0;
        }
        if (elapsed >= timeout_ms) return 0;
        u_sleep_ms(5); elapsed += 5;
    }
}
static void send_s(int fd, const char *s) {
    int n = 0; while (s[n]) n++;
    (void)u_write_fd(fd, s, (unsigned long)n);
}
static void send_cmd(int fd, const char *cmd) {
    send_s(fd, cmd); send_s(fd, "\n");
}
static void send_byte(int fd, char c) { (void)u_write_fd(fd, &c, 1); }
static void reset_buf(char *buf, int *len) { *len = 0; buf[0] = 0; }

static int test_pty_termios(void) {
    long m; int s;
    if (make_pty(&m, &s, 1u | 2u | 8u, 0x400u) != 0) return 0;
    int ok = 1;
    char buf[512]; int len = 0; buf[0] = 0;
    send_s(s, "before\n");
    if (!read_until((int)m, buf, sizeof(buf), &len, "before", 500)) ok = 0;
    /* IXON: Ctrl-S ciktiyi durdurur; Ctrl-Q sonrasi yeni yazim akar. */
    reset_buf(buf, &len);
    send_byte((int)m, 19);
    u_sleep_ms(20);
    long w = u_write_fd(s, "hidden\n", 7);
    u_sleep_ms(20);
    if (w > 0) {
        long n = u_read_fd((int)m, buf, sizeof(buf) - 1);
        if (n > 0) { buf[n] = 0; if (contains(buf, "hidden")) ok = 0; }
    }
    send_byte((int)m, 17);
    u_sleep_ms(20);
    reset_buf(buf, &len);
    send_s(s, "visible\n");
    if (!read_until((int)m, buf, sizeof(buf), &len, "visible", 500)) ok = 0;
    /* Ctrl-D: bos satirda slave okumasi EOF (0) donmeli. */
    reset_buf(buf, &len);
    send_byte((int)m, 4);
    u_sleep_ms(20);
    long eof = u_read_fd(s, buf, 1);
    if (eof != 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    return ok;
}

static int check_input_map(u32 iflag, const u8 *src, int slen, const u8 *want, int wlen) {
    long m; int s;
    if (open_fresh_pty(&m, &s) != 0) return 0;
    struct termios_min t;
    termios_defaults(&t);
    t.iflag = iflag; t.oflag = 0; t.lflag = 0; t.cflag = CREAD | CS8;
    int ok = (u_tcsetattr((int)m, TCSANOW, &t) == 0);
    if (ok) {
        (void)u_write_fd((int)m, src, (unsigned long)slen);
        u_sleep_ms(10);
        u8 got[16];
        int n = read_exact(s, got, wlen, 300);
        if (n != wlen) ok = 0;
        for (int i = 0; ok && i < wlen; i++) if (got[i] != want[i]) ok = 0;
        if (ok) {
            u8 extra[4];
            long e = u_read_fd(s, extra, sizeof(extra));
            if (e > 0) ok = 0;
        }
    }
    (void)u_close(s); (void)u_close((int)m);
    return ok;
}

static int termios_flags_ok(void) {
    int ok = 1;
    long m; int s;
    if (open_fresh_pty(&m, &s) != 0) return 0;
    struct termios_min t;
    for (int i = 0; i < (int)sizeof(t); i++) ((u8 *)&t)[i] = 0x5A;
    if (u_tcgetattr(s, &t) != 0) ok = 0;
    if ((t.iflag & (ICRNL | IXON)) != (ICRNL | IXON)) ok = 0;
    if ((t.oflag & (OPOST | ONLCR)) != (OPOST | ONLCR)) ok = 0;
    if ((t.cflag & (CREAD | CS8)) != (CREAD | CS8)) ok = 0;
    if ((t.lflag & (ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | IEXTEN)) !=
        (ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | IEXTEN)) ok = 0;
    if (t.c_line != 0) ok = 0;
    if (t.c_cc[VINTR] != 3 || t.c_cc[VQUIT] != 28 || t.c_cc[VERASE] != 127 ||
        t.c_cc[VKILL] != 21 || t.c_cc[VEOF] != 4 || t.c_cc[VTIME] != 0 ||
        t.c_cc[VMIN] != 1 || t.c_cc[VSWTC] != 0 || t.c_cc[VSTART] != 17 ||
        t.c_cc[VSTOP] != 19 || t.c_cc[VSUSP] != 26 || t.c_cc[VEOL] != 0 ||
        t.c_cc[VREPRINT] != 18 || t.c_cc[VDISCARD] != 0 ||
        t.c_cc[VWERASE] != 23 || t.c_cc[VLNEXT] != 22 ||
        t.c_cc[VEOL2] != 0) ok = 0;
    for (int i = 36; i < 64; i++) if (((u8 *)&t)[i] != 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);

    /* ICRNL: \r -> \n */
    static const u8 ic_in[2] = { 'a', '\r' };
    static const u8 ic_want[2] = { 'a', '\n' };
    if (!check_input_map(ICRNL, ic_in, 2, ic_want, 2)) ok = 0;
    /* INLCR: \n -> \r */
    static const u8 il_in[1] = { '\n' };
    static const u8 il_want[1] = { '\r' };
    if (!check_input_map(INLCR, il_in, 1, il_want, 1)) ok = 0;
    /* IGNCR: \r yok sayilir */
    static const u8 ig_in[3] = { 'x', '\r', 'y' };
    static const u8 ig_want[2] = { 'x', 'y' };
    if (!check_input_map(IGNCR, ig_in, 3, ig_want, 2)) ok = 0;
    /* ISTRIP: 0xC1 -> 0x41 */
    static const u8 is_in[1] = { 0xC1 };
    static const u8 is_want[1] = { 0x41 };
    if (!check_input_map(ISTRIP, is_in, 1, is_want, 1)) ok = 0;

    /* TCSETSW/TCSETSF/TCFLSH */
    if (open_fresh_pty(&m, &s) != 0) return 0;
    struct termios_min raw;
    termios_defaults(&raw);
    raw.iflag = 0; raw.oflag = 0; raw.lflag = 0; raw.cflag = CREAD | CS8;
    if (u_tcsetattr((int)m, TCSANOW, &raw) != 0) ok = 0;
    if (u_tcsetattr((int)m, TCSADRAIN, &raw) != 0) ok = 0;
    if (u_tcsetattr((int)m, TCSAFLUSH, &raw) != 0) ok = 0;
    if (u_tcsetattr((int)m, 7, &raw) != -22) ok = 0;
    (void)u_write_fd((int)m, "abc", 3);
    u_sleep_ms(20);
    if (u_tcsetattr((int)m, TCSAFLUSH, &raw) != 0) ok = 0;
    if (!pty_empty(s)) ok = 0;
    (void)u_write_fd((int)m, "de", 2);
    u_sleep_ms(20);
    if (u_tcflush(s, TCIFLUSH) != 0) ok = 0;
    if (!pty_empty(s)) ok = 0;
    (void)u_write_fd(s, "xy", 2);
    u_sleep_ms(20);
    if (u_tcflush(s, TCOFLUSH) != 0) ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    (void)u_write_fd((int)m, "in", 2);
    (void)u_write_fd(s, "out", 3);
    u_sleep_ms(20);
    if (u_tcflush(s, TCIOFLUSH) != 0) ok = 0;
    if (!pty_empty(s)) ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    if (u_tcflush(s, 9) != -1) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    return ok;
}

static int termios_output_ok(void) {
    int ok = 1;
    long m; int s;
    u8 got[8];
    int n;
    if (open_fresh_pty(&m, &s) != 0) return 0;
    /* Varsayilan OPOST|ONLCR: slave \n -> master \r\n */
    (void)u_write_fd(s, "a\n", 2);
    n = read_exact((int)m, got, 3, 300);
    if (n != 3 || got[0] != 'a' || got[1] != '\r' || got[2] != '\n') ok = 0;
    (void)u_close(s); (void)u_close((int)m);

    if (open_fresh_pty(&m, &s) != 0) return 0;
    struct termios_min t;
    termios_defaults(&t);
    t.iflag = 0; t.lflag = 0; t.oflag = OPOST | OCRNL;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok = 0;
    /* OCRNL: slave \r -> master \n */
    (void)u_write_fd(s, "\r", 1);
    n = read_exact((int)m, got, 1, 300);
    if (n != 1 || got[0] != '\n') ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    /* OPOST kapali: ham cikti */
    t.oflag = 0;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok = 0;
    (void)u_write_fd(s, "\n", 1);
    n = read_exact((int)m, got, 1, 300);
    if (n != 1 || got[0] != '\n') ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    /* ONOCR: sutun 0'da CR atlanir */
    t.oflag = OPOST | ONOCR;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok = 0;
    (void)u_write_fd(s, "\rX", 2);
    n = read_exact((int)m, got, 1, 300);
    if (n != 1 || got[0] != 'X') ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    /* OLCUC: kucuk harf buyuge */
    t.oflag = OPOST | OLCUC;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok = 0;
    (void)u_write_fd(s, "ab", 2);
    n = read_exact((int)m, got, 2, 300);
    if (n != 2 || got[0] != 'A' || got[1] != 'B') ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    /* ONLRET yok: ciplak \n sutunu sifirlamaz; sonraki CR ONOCR tarafindan atilmaz */
    t.oflag = OPOST | ONOCR;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok = 0;
    u8 got6[8];
    (void)u_write_fd(s, "abc\n\rX", 6);
    n = read_exact((int)m, got6, 6, 300);
    if (n != 6 || got6[0] != 'a' || got6[1] != 'b' || got6[2] != 'c' ||
        got6[3] != '\n' || got6[4] != '\r' || got6[5] != 'X') ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    /* ONLRET: \n sutunu sifirlar; CR sutun 0'da ONOCR ile atlanir */
    t.oflag = OPOST | ONOCR | ONLRET;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok = 0;
    (void)u_write_fd(s, "abc\n\rX", 6);
    n = read_exact((int)m, got6, 5, 300);
    if (n != 5 || got6[0] != 'a' || got6[1] != 'b' || got6[2] != 'c' ||
        got6[3] != '\n' || got6[4] != 'X') ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    /* OCRNL + ONLRET: CR->NL, ONLRET sutunu sifirlar; ikinci CR ONOCR ile atlanir */
    t.oflag = OPOST | OCRNL | ONOCR | ONLRET;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok = 0;
    (void)u_write_fd(s, "a\r\rX", 4);
    n = read_exact((int)m, got6, 3, 300);
    if (n != 3 || got6[0] != 'a' || got6[1] != '\n' || got6[2] != 'X') ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    return ok;
}

static int termios_boundary_ok(void) {
    long m; int s;
    if (open_fresh_pty(&m, &s) != 0) return 0;
    struct termios_min t;
    termios_defaults(&t);
    t.iflag = 0; t.lflag = 0; t.oflag = 0; t.cflag = CREAD | CS8;
    int ok = (u_tcsetattr((int)m, TCSANOW, &t) == 0);
    u8 buf[2048];
    for (int i = 0; i < 2047; i++) buf[i] = 'x';
    long w = u_write_fd(s, buf, 2047);
    if (w != 2047) ok = 0;
    /* Cikis halkasi 2047 dolu; ONLCR ile \n 2 bayt ister, sigmamali. */
    t.oflag = OPOST | ONLCR;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok = 0;
    w = u_write_fd(s, "\n", 1);
    if (w != -11) ok = 0; /* O_NONBLOCK: EAGAIN, yarim \r yazilmamali */
    int n = read_exact((int)m, buf, 2047, 1000);
    if (n != 2047) ok = 0;
    for (int i = 0; ok && i < 2047; i++) if (buf[i] != 'x') ok = 0;
    if (!pty_empty((int)m)) ok = 0;
    /* Yer bosaldi: \n -> \r\n tam olarak yazilmali. */
    w = u_write_fd(s, "\n", 1);
    if (w != 1) ok = 0;
    u8 got[2];
    n = read_exact((int)m, got, 2, 300);
    if (n != 2 || got[0] != '\r' || got[1] != '\n') ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    return ok;
}

static int open_pty_mode(long *master, int *slave, u32 lflag, u32 iflag,
                         int master_nonblock, int slave_nonblock) {
    long m = u_posix_openpt(O_RDWR | (master_nonblock ? O_NONBLOCK : 0));
    if (m < 0) return -1;
    if (u_grantpt((int)m) != 0 || u_unlockpt((int)m) != 0) { (void)u_close((int)m); return -1; }
    struct termios_min t;
    termios_defaults(&t);
    t.iflag = iflag; t.lflag = lflag; t.oflag = 0; t.cflag = CREAD | CS8;
    (void)u_tcsetattr((int)m, TCSANOW, &t);
    struct winsize ws;
    ws.ws_row = 24; ws.ws_col = 80; ws.ws_xpixel = 0; ws.ws_ypixel = 0;
    (void)u_ioctl((int)m, TIOCSWINSZ, &ws);
    int s = (int)u_ioctl((int)m, TIOCGPTPEER,
                         (void *)(long)(O_RDWR | (slave_nonblock ? O_NONBLOCK : 0)));
    if (s < 0) { (void)u_close((int)m); return -1; }
    *master = m; *slave = s;
    return 0;
}

static int termios_ofill_ok(void) {
    long m; int s;
    if (open_pty_mode(&m, &s, 0, 0, 1, 1) != 0) return 0;
    int ok = 1;
    u8 got[8];
    struct termios_min ft;
    termios_defaults(&ft);
    ft.iflag = 0; ft.lflag = 0; ft.oflag = OPOST | ONLCR | OFILL;
    if (u_tcsetattr((int)m, TCSANOW, &ft) != 0) ok = 0;
    (void)u_write_fd(s, "\n", 1);
    int n = read_exact((int)m, got, 3, 300);
    if (n != 3 || got[0] != '\r' || got[1] != '\n' || got[2] != 0) ok = 0;
    ft.oflag = OPOST | ONLCR | OFILL | OFDEL;
    if (u_tcsetattr((int)m, TCSANOW, &ft) != 0) ok = 0;
    (void)u_write_fd(s, "\r", 1);
    n = read_exact((int)m, got, 2, 300);
    if (n != 2 || got[0] != '\r' || got[1] != 0x7F) ok = 0;
    /* B1200 (cbaud=9): OFILL cok baytli dolgu uretir; OFDEL 0x7F. */
    ft.cflag = CREAD | CS8 | 9u;
    ft.oflag = OPOST | ONLCR | OFILL | OFDEL;
    if (u_tcsetattr((int)m, TCSANOW, &ft) != 0) ok = 0;
    (void)u_write_fd(s, "\n", 1);
    n = read_exact((int)m, got, 6, 300);
    if (n != 6 || got[0] != '\r' || got[1] != '\n' ||
        got[2] != 0x7F || got[3] != 0x7F || got[4] != 0x7F || got[5] != 0x7F) ok = 0;
    ft.cflag = CREAD | CS8;
    if (u_tcsetattr((int)m, TCSANOW, &ft) != 0) ok = 0;
    (void)u_write_fd(s, "\t", 1);
    n = read_exact((int)m, got, 2, 300);
    if (n != 2 || got[0] != '\t' || got[1] != 0x7F) ok = 0;
    ft.oflag = OPOST | OCRNL | OFILL | OFDEL;
    if (u_tcsetattr((int)m, TCSANOW, &ft) != 0) ok = 0;
    (void)u_write_fd(s, "\r", 1);
    n = read_exact((int)m, got, 2, 300);
    if (n != 2 || got[0] != '\n' || got[1] != 0x7F) ok = 0;
    ft.oflag = OPOST | ONLCR | OFILL | OFDEL;
    if (u_tcsetattr((int)m, TCSANOW, &ft) != 0) ok = 0;
    (void)u_write_fd(s, "\b", 1);
    n = read_exact((int)m, got, 2, 300);
    if (n != 2 || got[0] != '\b' || got[1] != 0x7F) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail ofill_ofdel\n");
    return ok;
}

static int termios_line_ok(void) {
    int ok = 1;
    long m; int s;
    u8 b[64]; int n;

    /* VERASE: "abc" + DEL + NL -> okuma "ab\n"; echo "abc\b \b\n" */
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOE | ECHOCTL, 0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 127); send_s((int)m, "\n");
    n = read_exact(s, b, 3, 300);
    if (n != 3 || b[0] != 'a' || b[1] != 'b' || b[2] != '\n') ok = 0;
    if (u_read_fd(s, b, 4) > 0) ok = 0;
    n = read_exact((int)m, b, 7, 300);
    if (n != 7 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c' ||
        b[3] != '\b' || b[4] != ' ' || b[5] != '\b' || b[6] != '\n') ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail canonical_erase\n");

    /* ECHO without ECHOE: silinen karakter tekrar yankilanmamali.
     * ECHOCTL varsa silme karakteri "^?" olarak gosterilir. */
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOCTL, 0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 127); send_s((int)m, "\n");
    n = read_exact(s, b, 3, 300);
    if (n != 3 || b[0] != 'a' || b[1] != 'b' || b[2] != '\n') ok = 0;
    if (u_read_fd(s, b, 4) > 0) ok = 0;
    n = read_exact((int)m, b, 6, 300);
    if (n != 6 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c' ||
        b[3] != '^' || b[4] != '?' || b[5] != '\n') ok = 0;
    if (u_read_fd((int)m, b, 8) > 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail canonical_erase_noechoe\n");

    if (open_pty_mode(&m, &s, ICANON | ECHO, 0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 127); send_s((int)m, "\n");
    n = read_exact(s, b, 3, 300);
    if (n != 3 || b[0] != 'a' || b[1] != 'b' || b[2] != '\n') ok = 0;
    if (u_read_fd(s, b, 4) > 0) ok = 0;
    n = read_exact((int)m, b, 4, 300);
    if (n != 4 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c' || b[3] != '\n') ok = 0;
    if (u_read_fd((int)m, b, 8) > 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail canonical_erase_noechoe_bare\n");

    /* VKILL: "abc" + ^U + NL -> okuma "\n"; echo "^U" + ECHOK satir sonu + NL echo */
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOE | ECHOK | ECHOCTL, 0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 21); send_s((int)m, "\n");
    n = read_exact(s, b, 1, 300);
    if (n != 1 || b[0] != '\n') ok = 0;
    if (u_read_fd(s, b, 4) > 0) ok = 0;
    n = read_exact((int)m, b, 7, 300);
    if (n != 7 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c' ||
        b[3] != '^' || b[4] != 'U' || b[5] != '\n' || b[6] != '\n') ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail canonical_kill\n");

    /* FLUSHO: VKILL/VREPRINT ve normal yankilama bastirilir; girdi yine islenir */
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | IEXTEN | FLUSHO,
                      0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 21); send_byte((int)m, 18);
    send_s((int)m, "\n");
    n = read_exact(s, b, 1, 300);
    if (n != 1 || b[0] != '\n') ok = 0;
    if (u_read_fd(s, b, 4) > 0) ok = 0;
    if (u_read_fd((int)m, b, 16) > 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail flusho\n");

    /* VWERASE: "ab cd" + ^W + NL -> okuma "ab \n" */
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOE | ECHOCTL | IEXTEN, 0, 1, 1) != 0) return 0;
    send_s((int)m, "ab cd"); send_byte((int)m, 23); send_s((int)m, "\n");
    n = read_exact(s, b, 4, 300);
    if (n != 4 || b[0] != 'a' || b[1] != 'b' || b[2] != ' ' || b[3] != '\n') ok = 0;
    if (u_read_fd(s, b, 4) > 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail canonical_werase\n");

    /* ECHOCTL: ECHO|ECHOCTL, 0x01 -> echo "^A" */
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOCTL, 0, 1, 1) != 0) return 0;
    send_byte((int)m, 1); send_s((int)m, "x\n");
    n = read_exact(s, b, 3, 300);
    if (n != 3 || b[0] != 1 || b[1] != 'x' || b[2] != '\n') ok = 0;
    n = read_exact((int)m, b, 4, 300);
    if (n != 4 || b[0] != '^' || b[1] != 'A' || b[2] != 'x' || b[3] != '\n') ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail echoctl\n");

    /* VEOF: dolu satir teslim, sonraki okuma blok (-11); bos satir -> 0 */
    if (open_pty_mode(&m, &s, ICANON, 0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 4);
    long r = u_read_fd(s, b, 8);
    if (r != 3 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c') ok = 0;
    r = u_read_fd(s, b, 8);
    if (r != -11) ok = 0;
    send_byte((int)m, 4);
    r = u_read_fd(s, b, 8);
    if (r != 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail veof\n");

    /* ISIG kapali: 0x03 veri olarak okunur */
    if (open_pty_mode(&m, &s, ICANON, 0, 1, 1) != 0) return 0;
    send_s((int)m, "a"); send_byte((int)m, 3); send_s((int)m, "b\n");
    n = read_exact(s, b, 4, 300);
    if (n != 4 || b[0] != 'a' || b[1] != 3 || b[2] != 'b' || b[3] != '\n') ok = 0;
    if (u_read_fd(s, b, 4) > 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail isig_off\n");
    /* VLNEXT: sonraki kontrol karakteri literal veri olur (ISIG'i atlar) */
    int sub = 1;
    if (open_pty_mode(&m, &s, ICANON | IEXTEN | ISIG, 0, 1, 1) != 0) return 0;
    send_s((int)m, "a"); send_byte((int)m, 22); send_byte((int)m, 3);
    send_s((int)m, "b\n");
    n = read_exact(s, b, 4, 300);
    if (n != 4 || b[0] != 'a' || b[1] != 3 || b[2] != 'b' || b[3] != '\n') sub = 0;
    if (u_read_fd(s, b, 4) > 0) sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail vnext\n"); ok = 0; }

    /* VREPRINT: tamamlanmamis satir yeniden yankilanir */
    sub = 1;
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOCTL | IEXTEN, 0, 1, 1) != 0) return 0;
    send_s((int)m, "ab"); send_byte((int)m, 18); send_s((int)m, "\n");
    n = read_exact(s, b, 3, 300);
    if (n != 3 || b[0] != 'a' || b[1] != 'b' || b[2] != '\n') sub = 0;
    n = read_exact((int)m, b, 6, 300);
    /* echo: a b (giris) + a b \n (VREPRINT) + \n (satir sonu) */
    if (n != 6 || b[0] != 'a' || b[1] != 'b' || b[2] != 'a' || b[3] != 'b' ||
        b[4] != '\n' || b[5] != '\n') sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail vreprint\n"); ok = 0; }

    /* PENDIN: sonraki okumada satir yeniden yankilanir (bir kez) */
    sub = 1;
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOCTL | PENDIN, 0, 1, 1) != 0) return 0;
    send_s((int)m, "hi\n");
    u_sleep_ms(20);
    n = read_exact((int)m, b, 3, 300);
    if (n != 3 || b[0] != 'h' || b[1] != 'i' || b[2] != '\n') sub = 0;
    { u8 line[4]; int rn = read_exact(s, line, 3, 300);
      if (rn != 3 || line[0] != 'h' || line[1] != 'i' || line[2] != '\n') sub = 0; }
    n = read_exact((int)m, b, 3, 300);
    if (n != 3 || b[0] != 'h' || b[1] != 'i' || b[2] != '\n') sub = 0;
    if (u_read_fd((int)m, b, 8) > 0) sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail pendin\n"); ok = 0; }

    /* ECHOPRT: silinen karakter \c olarak gosterilir */
    sub = 1;
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOE | ECHOPRT | ECHOCTL, 0, 1, 1) != 0) return 0;
    send_s((int)m, "ab"); send_byte((int)m, 127); send_s((int)m, "\n");
    n = read_exact(s, b, 2, 300);
    if (n != 2 || b[0] != 'a' || b[1] != '\n') sub = 0;
    n = read_exact((int)m, b, 5, 300);
    if (n != 5 || b[0] != 'a' || b[1] != 'b' || b[2] != '\\' || b[3] != 'b' ||
        b[4] != '\n') sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail echoprt\n"); ok = 0; }

    /* ECHOKE: satir silme gorsel geri alma (her karakter icin \b \b) */
    sub = 1;
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOE | ECHOKE | ECHOK, 0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 21); send_s((int)m, "\n");
    n = read_exact(s, b, 1, 300);
    if (n != 1 || b[0] != '\n') sub = 0;
    n = read_exact((int)m, b, 13, 300);
    if (n != 13 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c') sub = 0;
    for (int j = 0; j < 3; j++) {
        if (b[3 + j*3] != '\b' || b[4 + j*3] != ' ' || b[5 + j*3] != '\b') sub = 0;
    }
    if (b[12] != '\n') sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail echoke\n"); ok = 0; }

    /* ECHOPRT VKILL: silinen karakterler ters sirada \c olarak yankilanir */
    sub = 1;
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOPRT | ECHOCTL, 0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 21); send_s((int)m, "\n");
    n = read_exact(s, b, 1, 300);
    if (n != 1 || b[0] != '\n') sub = 0;
    n = read_exact((int)m, b, 10, 300);
    /* a b c \c \b \a \n */
    if (n != 10 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c' ||
        b[3] != '\\' || b[4] != 'c' || b[5] != '\\' || b[6] != 'b' ||
        b[7] != '\\' || b[8] != 'a' || b[9] != '\n') sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail echoprt_kill\n"); ok = 0; }

    /* ECHOPRT WERASE: kelime + bosluklar ters sirada \c olarak yankilanir;
     * ECHOE de acik olsa bile ECHOPRT onceligi korunur. */
    sub = 1;
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOE | ECHOPRT | IEXTEN, 0, 1, 1) != 0) return 0;
    send_s((int)m, "ab "); send_byte((int)m, 23); send_s((int)m, "\n");
    n = read_exact(s, b, 1, 300);
    if (n != 1 || b[0] != '\n') sub = 0;
    n = read_exact((int)m, b, 8, 300);
    /* echo: a b spc; WERASE: \spc \b \a; newline */
    if (n != 8 || b[0] != 'a' || b[1] != 'b' || b[2] != ' ' ||
        b[3] != '\\' || b[4] != ' ' || b[5] != '\\' || b[6] != 'b' ||
        b[7] != '\\') sub = 0;
    n = read_exact((int)m, b, 1, 300);
    if (n != 1 || b[0] != 'a') sub = 0;
    n = read_exact((int)m, b, 1, 300);
    if (n != 1 || b[0] != '\n') sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail echoprt_werase\n"); ok = 0; }

    /* ECHOKE tek basina (ECHOE yok): gorsel silme yok, ECHOK satir sonu var */
    sub = 1;
    if (open_pty_mode(&m, &s, ICANON | ECHO | ECHOK | ECHOKE | ECHOCTL, 0, 1, 1) != 0) return 0;
    send_s((int)m, "abc"); send_byte((int)m, 21); send_s((int)m, "\n");
    n = read_exact(s, b, 1, 300);
    if (n != 1 || b[0] != '\n') sub = 0;
    n = read_exact((int)m, b, 7, 300);
    if (n != 7 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c' ||
        b[3] != '^' || b[4] != 'U' || b[5] != '\n' || b[6] != '\n') sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail echoke_noechoe\n"); ok = 0; }

    /* NOFLSH: sinyal karakteri girdiyi bosaltmaz */
    sub = 1;
    if (open_pty_mode(&m, &s, ICANON | ISIG | NOFLSH, 0, 1, 1) != 0) return 0;
    send_s((int)m, "ab"); send_byte((int)m, 3); send_s((int)m, "c\n");
    n = read_exact(s, b, 4, 300);
    if (n != 4 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c' || b[3] != '\n') sub = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!sub) { clog("[TERM] fail noflsh\n"); ok = 0; }
    return ok;
}

static int termios_ixoff_ok(void) {
    long m; int s;
    if (open_pty_mode(&m, &s, 0, IXOFF, 1, 1) != 0) return 0;
    int ok = 1;
    static u8 wbuf[2000];
    for (int i = 0; i < 2000; i++) wbuf[i] = 'A';
    if (u_write_fd((int)m, wbuf, 2000) != 2000) ok = 0;
    u8 out[4];
    int n = read_exact((int)m, out, 1, 300);
    if (n != 1 || out[0] != 19) ok = 0;
    if (u_read_fd((int)m, out, sizeof(out)) > 0) ok = 0;
    u8 rb[1024];
    if (read_exact(s, rb, 600, 500) != 600) ok = 0;
    if (u_read_fd((int)m, out, sizeof(out)) > 0) ok = 0;
    if (read_exact(s, rb, 1000, 500) != 1000) ok = 0;
    n = read_exact((int)m, out, 1, 300);
    if (n != 1 || out[0] != 17) ok = 0;
    if (u_read_fd((int)m, out, sizeof(out)) > 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail ixoff\n");
    return ok;
}

static int termios_vmin_vtime_ok(void) {
    int ok_vmin = 1, ok_vtime = 1, ok_vmin_vtime = 1;
    long m; int s;
    struct termios_min t;
    u8 b[8];

    /* VMIN=2, VTIME=0 nonblock: 1 bayt -> -11; 2 bayt -> 2 */
    if (open_pty_mode(&m, &s, 0, 0, 1, 1) != 0) return 0;
    if (u_tcgetattr((int)m, &t) != 0) ok_vmin = 0;
    t.c_cc[VMIN] = 2; t.c_cc[VTIME] = 0;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok_vmin = 0;
    send_byte((int)m, 'x');
    if (u_read_fd(s, b, 4) != -11) ok_vmin = 0;
    send_byte((int)m, 'x');
    long r = u_read_fd(s, b, 4);
    if (r != 2 || b[0] != 'x' || b[1] != 'x') ok_vmin = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok_vmin) clog("[TERM] fail vmin\n");

    /* VMIN=0, VTIME=1 blocking: veri yokken ~100ms sonra 0 */
    if (open_pty_mode(&m, &s, 0, 0, 1, 0) != 0) return 0;
    if (u_tcgetattr((int)m, &t) != 0) ok_vtime = 0;
    t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 1;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok_vtime = 0;
    long t0 = u_getticks();
    r = u_read_fd(s, b, 1);
    long dt = u_getticks() - t0;
    if (r != 0 || dt < 50 || dt > 2000) ok_vtime = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok_vtime) clog("[TERM] fail vtime\n");

    /* VMIN=2, VTIME=1 blocking: okuyucu bosken 1 bayt gelince interbyte
     * zamanlayici ~100ms sonra dolar ve eldeki 1 bayt doner (asilmaz). */
    if (open_pty_mode(&m, &s, 0, 0, 1, 0) != 0) return 0;
    if (u_tcgetattr((int)m, &t) != 0) ok_vmin_vtime = 0;
    t.c_cc[VMIN] = 2; t.c_cc[VTIME] = 1;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) ok_vmin_vtime = 0;
    long tt0 = u_getticks();
    long wpid = u_fork();
    if (wpid == 0) {
        u_sleep_ms(20);
        (void)u_write_fd((int)m, "x", 1);
        u_exit(0);
        for (;;) { }
    }
    if (wpid < 0) ok_vmin_vtime = 0;
    r = u_read_fd(s, b, 4);
    long ddt = u_getticks() - tt0;
    if (wpid > 0) {
        int st = 0; long wr;
        while ((wr = u_waitpid(wpid, &st, 0)) == 0) u_sleep_ms(1);
    }
    if (r != 1 || b[0] != 'x' || ddt < 80 || ddt > 2000) ok_vmin_vtime = 0;
    /* 2 bayt birlikte gelirse VMIN=2 hemen saglanir, zamanlayici beklenmez. */
    (void)u_write_fd((int)m, "yz", 2);
    tt0 = u_getticks();
    r = u_read_fd(s, b, 4);
    ddt = u_getticks() - tt0;
    if (r != 2 || b[0] != 'y' || b[1] != 'z' || ddt > 500) ok_vmin_vtime = 0;
    (void)u_close(s); (void)u_close((int)m);
    if (!ok_vmin_vtime) clog("[TERM] fail vmin_vtime\n");
    return ok_vmin && ok_vtime && ok_vmin_vtime;
}

static void on_sigint_test(int sig) { (void)sig; }
static int termios_blocking_write_ok(void) {
    long m; int s;
    if (open_pty_mode(&m, &s, 0, 0, 0, 1) != 0) return 0;
    static u8 wbuf[2500];
    for (int i = 0; i < 2500; i++) wbuf[i] = 'B';
    int ok = 1;
    long pid = u_fork();
    if (pid == 0) {
        long r = u_write_fd((int)m, wbuf, 2500);
        (void)u_close((int)m);
        (void)u_close(s);
        u_exit(r == 2500 ? 0 : 1);
        for (;;) { }
    }
    if (pid < 0) { (void)u_close(s); (void)u_close((int)m); return 0; }
    u_sleep_ms(10);
    int got = 0, elapsed = 0;
    u8 rb[512];
    while (got < 2500 && elapsed < 2000) {
        long n = u_read_fd(s, rb, sizeof(rb));
        if (n > 0) {
            for (long i = 0; i < n; i++) if (rb[i] != 'B') ok = 0;
            got += (int)n;
            continue;
        }
        if (n == -11 || n == -4 || n == 0) { u_sleep_ms(5); elapsed += 5; continue; }
        ok = 0; break;
    }
    if (got != 2500) ok = 0;
    int st = 0, done = 0;
    for (int i = 0; i < 400; i++) {
        long r = u_waitpid(pid, &st, WNOHANG);
        if (r == pid) { done = 1; break; }
        u_sleep_ms(5);
    }
    if (!done) {
        (void)u_kill(pid, SIGKILL);
        while (u_waitpid(pid, &st, 0) <= 0) u_sleep_ms(1);
        ok = 0;
    } else if (st != 0) ok = 0;
    (void)u_close(s); (void)u_close((int)m);

    /* Signal blocked yazimi -4 (EINTR) ile keser. Cocuk SIGINT yakalayici
     * kurar; yazim dolu halkada bloklaninca ebeveyn sinyal gonderir. */
    if (ok) {
        if (open_pty_mode(&m, &s, 0, 0, 0, 1) != 0) ok = 0;
        else {
            long ep = u_fork();
            if (ep == 0) {
                (void)u_sigaction(SIGINT, (unsigned long)on_sigint_test);
                long r = u_write_fd((int)m, wbuf, 2500);
                /* sinyal isleyicisi calistiysa yazim -4 donmeli */
                u_exit(r == -4 ? 0 : 1);
                for (;;) { }
            }
            if (ep < 0) ok = 0;
            else {
                u_sleep_ms(50);
                (void)u_kill(ep, SIGINT);
                int est = 0, edone = 0;
                for (int i = 0; i < 400; i++) {
                    long r = u_waitpid(ep, &est, WNOHANG);
                    if (r == ep) { edone = 1; break; }
                    u_sleep_ms(5);
                }
                if (!edone) {
                    (void)u_kill(ep, SIGKILL);
                    while (u_waitpid(ep, &est, 0) <= 0) u_sleep_ms(1);
                    ok = 0;
                } else if (est != 0) ok = 0;
            }
            (void)u_close(s); (void)u_close((int)m);
        }
    }
    if (!ok) clog("[TERM] fail blocking_write\n");
    return ok;
}

static int termios_tcdrain_ok(void) {
    long m; int s;
    if (open_pty_mode(&m, &s, 0, 0, 1, 0) != 0) return 0;
    struct termios_min t, t2, seen, after;
    if (u_tcgetattr((int)m, &t) != 0) { (void)u_close(s); (void)u_close((int)m); return 0; }
    t.oflag = 0;
    if (u_tcsetattr((int)m, TCSANOW, &t) != 0) { (void)u_close(s); (void)u_close((int)m); return 0; }
    t2 = t;
    t2.oflag = OPOST | ONLCR;
    /* Cikti kuyrugunda 3 bayt bekliyor; TCSETSW master okuyana kadar bloklamali. */
    if (u_write_fd(s, "abc", 3) != 3) { clog("[TD] writefail\n"); (void)u_close(s); (void)u_close((int)m); return 0; }
    long pid = u_fork();
    if (pid == 0) {
        long r = u_tcsetattr((int)m, TCSADRAIN, &t2);
        u_exit(r == 0 ? 0 : 1);
        for (;;) { }
    }
    int ok = 1;
    if (pid < 0) ok = 0;
    if (ok) {
        u_sleep_ms(60);
        int st = 0;
        long wr = u_waitpid(pid, &st, WNOHANG);
        if (wr == pid) ok = 0;
        if (ok && u_tcgetattr((int)m, &seen) == 0) {
            if ((seen.oflag & OPOST) != 0) ok = 0;
        }
        u8 b[4];
        int n = read_exact((int)m, b, 3, 400);
        if (n != 3 || b[0] != 'a' || b[1] != 'b' || b[2] != 'c') ok = 0;
        int done = 0;
        for (int i = 0; i < 200; i++) {
            wr = u_waitpid(pid, &st, WNOHANG);
            if (wr == pid) { done = 1; break; }
            u_sleep_ms(5);
        }
        if (!done) {
            (void)u_kill(pid, SIGKILL);
            while (u_waitpid(pid, &st, 0) <= 0) u_sleep_ms(1);
            ok = 0;
        } else if (st != 0) ok = 0;
        if (ok && u_tcgetattr((int)m, &after) == 0) {
            if ((after.oflag & (OPOST | ONLCR)) != (OPOST | ONLCR)) ok = 0;
        } else if (ok) ok = 0;
    }
    /* Bos kuyrukta TCSETSW hemen tamamlanir. */
    if (ok) {
        t2.oflag = 0;
        if (u_tcsetattr((int)m, TCSADRAIN, &t2) != 0) ok = 0;
        if (ok && u_tcgetattr((int)m, &after) == 0 && after.oflag != 0) ok = 0;
    }
    (void)u_close(s); (void)u_close((int)m);
    if (!ok) clog("[TERM] fail tcdrain\n");
    return ok;
}

static int test_wcontinued(void) {
    long pid = u_spawn_child("wsleep64", "wsleep64 5000");
    if (pid < 0) return 0;
    u_sleep_ms(20);
    (void)u_kill(pid, SIGSTOP);
    int st = 0;
    long r = u_waitpid(pid, &st, WUNTRACED);
    int ok = (r == pid && (st & 0x7f) == 0x7f);
    (void)u_kill(pid, SIGCONT);
    st = 0;
    r = u_waitpid(pid, &st, WCONTINUED);
    if (!(r == pid && st == 0xffff)) ok = 0;
    (void)u_kill(pid, SIGKILL);
    st = 0;
    while (u_waitpid(pid, &st, 0) <= 0) u_sleep_ms(1);
    return ok;
}

static int read_file_has(const char *path, const char *needle) {
    long fd = u_open(path, O_RDONLY);
    if (fd < 0) return 0;
    char b[160];
    long n = u_read_fd((int)fd, b, sizeof(b) - 1);
    (void)u_close((int)fd);
    if (n <= 0) return 0;
    b[n] = 0;
    return contains(b, needle);
}
static int run_nonint_pty(const char *args, const char *path, const char *marker) {
    long m; int s;
    if (make_pty(&m, &s, 1u | 2u | 8u, 0x400u) != 0) return 0;
    long sh = u_spawn_pty("wsh64", args, s);
    (void)u_close(s);
    if (sh < 0) { clog("[PTY3] spawn fail\n"); (void)u_close((int)m); return 0; }
    u_sleep_ms(100);
    send_s((int)m, marker); send_s((int)m, "\n");
    send_byte((int)m, 4); /* cat/wcat stdin EOF icin Ctrl-D */
    int st = 0, done = 0;
    for (int i = 0; i < 600; i++) {
        long r = u_waitpid(sh, &st, WNOHANG);
        if (r == sh) { done = 1; break; }
        u_sleep_ms(5);
    }
    if (!done) {
        clog("[PTY3] timeout\n");
        (void)u_kill(sh, SIGKILL);
        while (u_waitpid(sh, &st, 0) <= 0) u_sleep_ms(1);
    }
    (void)u_close((int)m);
    if (!done) return 0;
    int ok = read_file_has(path, marker);
    if (!ok) clog("[PTY3] file missing\n");
    return ok;
}
static int test_noninteractive_pty(void) {
    int ok = 1;
    if (!run_nonint_pty("-c cat > /tmp/nonint", "/tmp/nonint", "nonint-ok")) ok = 0;
    if (!run_nonint_pty("-c cat | cat > /tmp/nonint2", "/tmp/nonint2", "pipe-ok")) ok = 0;
    return ok;
}

static int test_job_control(void) {
    long master; int slave;
    if (make_pty(&master, &slave, 1u | 2u | 8u | 0x100u, 0x400u) != 0) return 0;
    long sh = u_spawn_pty("wsh64", "", slave);
    (void)u_close(slave);
    if (sh < 0) { (void)u_close((int)master); return 0; }
    char buf[2048]; int len = 0; buf[0] = 0;
    int ok = 1;
    clog("[JOB] step start\n");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 3000)) { jfail("start_prompt", buf); ok = 0; }

    clog("[JOB] step bg_jobs\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "wsleep64 300 &");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("bg_prompt", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "jobs");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("bg_jobs_prompt", buf); ok = 0; }
    if (!contains(buf, "running") || !contains(buf, "wsleep64 300")) { jfail("bg_jobs_state", buf); ok = 0; }
    clog("[JOB] step wait\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "wait");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 3000)) { jfail("wait_prompt", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "jobs");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("after_wait_prompt", buf); ok = 0; }
    if (contains(buf, "running")) { jfail("after_wait_jobs", buf); ok = 0; }

    /* on plan is: Ctrl-Z ile durdur, jobs/bg/fg, Ctrl-C ile bitir */
    clog("[JOB] step fg_stop\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "wsleep64 5000");
    u_sleep_ms(300);
    send_byte((int)master, 26);
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 3000)) { jfail("stop_prompt", buf); ok = 0; }
    if (!contains(buf, "Stopped") && !contains(buf, "stopped")) { jfail("stop_msg", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "jobs");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("fg_jobs_prompt", buf); ok = 0; }
    if (!contains(buf, "stopped") || !contains(buf, "wsleep64 5000")) { jfail("fg_jobs_state", buf); ok = 0; }
    clog("[JOB] step bg_resume\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "bg %1");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("bg_prompt", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "jobs");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("bg_jobs_prompt", buf); ok = 0; }
    if (!contains(buf, "running")) { jfail("bg_jobs_running", buf); ok = 0; }
    clog("[JOB] step fg_resume\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "fg %1");
    u_sleep_ms(300);
    send_byte((int)master, 3);
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 3000)) { jfail("fg_ctrlc_prompt", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "echo after");
    if (!read_until((int)master, buf, sizeof(buf), &len, "after", 2000)) { jfail("after_echo", buf); ok = 0; }

    /* kill %1 */
    clog("[JOB] step kill\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "wsleep64 5000 &");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("kill_bg_prompt", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "kill %1");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("kill_prompt", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "jobs");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("kill_jobs_prompt", buf); ok = 0; }
    if (contains(buf, "running")) { jfail("kill_jobs_running", buf); ok = 0; }

    /* arka plan cat -> SIGTTIN, arka plan echo -> TOSTOP SIGTTOU */
    clog("[JOB] step cat_ttin\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "cat &");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("cat_bg_prompt", buf); ok = 0; }
    u_sleep_ms(200);
    reset_buf(buf, &len);
    send_cmd((int)master, "jobs");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("cat_jobs_prompt", buf); ok = 0; }
    if (!contains(buf, "stopped") || !contains(buf, "cat")) { jfail("cat_jobs_state", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "kill %1");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("cat_kill_prompt", buf); ok = 0; }

    clog("[JOB] step echo_ttou\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "echo bgwrite &");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("echo_bg_prompt", buf); ok = 0; }
    u_sleep_ms(200);
    reset_buf(buf, &len);
    send_cmd((int)master, "jobs");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("echo_jobs_prompt", buf); ok = 0; }
    if (!contains(buf, "stopped") || !contains(buf, "echo bgwrite")) { jfail("echo_jobs_state", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "kill %1");
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) ok = 0;

    clog("[JOB] step partial_ctrld\n");
    reset_buf(buf, &len);
    send_s((int)master, "pwd");
    send_byte((int)master, 4);
    if (!read_until((int)master, buf, sizeof(buf), &len, "/\n", 2000)) { jfail("partial_ctrld_out", buf); ok = 0; }
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("partial_ctrld_prompt", buf); ok = 0; }

    clog("[JOB] step cat_resume\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "cat > /tmp/catres");
    u_sleep_ms(200);
    send_byte((int)master, 26);
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 3000)) { jfail("cat_stop_prompt", buf); ok = 0; }
    if (!contains(buf, "Stopped") && !contains(buf, "stopped")) { jfail("cat_stop_msg", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "fg %1");
    u_sleep_ms(300);
    send_cmd((int)master, "cat-resume-ok");
    u_sleep_ms(200);
    send_byte((int)master, 3);
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 3000)) { jfail("cat_resume_prompt", buf); ok = 0; }
    reset_buf(buf, &len);
    send_cmd((int)master, "cat /tmp/catres");
    if (!read_until((int)master, buf, sizeof(buf), &len, "cat-resume-ok", 2000)) { jfail("cat_resume_file", buf); ok = 0; }
    if (!read_until((int)master, buf, sizeof(buf), &len, "sh> ", 2000)) { jfail("cat_resume_after", buf); ok = 0; }

    clog("[JOB] step done\n");
    reset_buf(buf, &len);
    send_cmd((int)master, "exit");
    u_sleep_ms(150);
    (void)u_close((int)master);
    int st = 0;
    while (u_waitpid(sh, &st, 0) <= 0) u_sleep_ms(1);
    return ok;
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    g_cfd = u_open("/dev/console", O_WRONLY);
    int pty_ok = test_pty_termios();
    clog(pty_ok ? "[PTY5] PASS\n" : "[PTY5] FAIL\n");
    int wc_ok = test_wcontinued();
    clog(wc_ok ? "[WCONT] PASS\n" : "[WCONT] FAIL\n");
    int pty3_ok = test_noninteractive_pty();
    clog(pty3_ok ? "[PTY3] PASS\n" : "[PTY3] FAIL\n");
    int term_flags = termios_flags_ok();
    int term_out = termios_output_ok();
    int term_boundary = termios_boundary_ok();
    int term_line = termios_line_ok();
    int term_ixoff = termios_ixoff_ok();
    int term_vmin = termios_vmin_vtime_ok();
    int term_block = termios_blocking_write_ok();
    int term_drain = termios_tcdrain_ok();
    int term_ofill = termios_ofill_ok();
    int term_ok = term_flags && term_out && term_boundary && term_line &&
                  term_ixoff && term_vmin && term_block && term_drain && term_ofill;
    clog(term_ok ? "[TERM] PASS\n" : "[TERM] FAIL\n");
    int job_ok = test_job_control();
    clog(job_ok ? "[JOB] PASS\n" : "[JOB] FAIL\n");
    clog("[JOB] DONE\n");
    if (g_cfd >= 0) (void)u_close((int)g_cfd);
    u_exit((pty_ok && wc_ok && pty3_ok && term_ok && job_ok) ? 0 : 1);
}
