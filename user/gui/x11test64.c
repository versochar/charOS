/* charOS Faz 1 X11 istemci testi (x11test64).
 * Gercek X11 wire protokoluyle compositor icindeki x11 sunucusuna baglanir:
 * setup -> CreateWindow -> MapWindow -> ChangeProperty -> DestroyWindow.
 * Sonucu /dev/console'a yazar; QMP testi bunu ve ekrandaki X11 penceresini izler. */
#include "user64/charos64.h"
#include "user64/wl64.h"

static long g_conn = -1;
static long g_con = -1;
static u8 g_rx[2048];
static int g_rxn = 0;

static void say(const char *s) {
    u_puts(s);
    if (g_con >= 0) (void)u_write_fd((int)g_con, s, u_strlen(s));
}
static void wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wr32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void wr_u32_str(char *out, int *o, u32 v) {
    char tmp[8]; int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v && n < 8) { tmp[n++] = (char)('0' + (v & 15)); v >>= 4; }
    while (n > 0) out[(*o)++] = tmp[--n];
}
static void say_hex_u32(const char *prefix, u32 a, const char *mid, u32 b) {
    char buf[96]; int o = 0;
    while (*prefix && o < 90) buf[o++] = *prefix++;
    wr_u32_str(buf, &o, a);
    while (*mid && o < 90) buf[o++] = *mid++;
    wr_u32_str(buf, &o, b);
    buf[o++] = '\n'; buf[o] = 0;
    say(buf);
}

static int x11_send(const u8 *data, int len) {
    for (int off = 0; off < len; off += 32) {
        int n = len - off;
        if (n > 32) n = 32;
        struct wl64_msg m;
        wl64_msg_clear(&m);
        m.object = 1;
        m.opcode = WL_OP_X11_DATA;
        m.a = (u32)off; m.b = (u32)len; m.c = (u32)n; m.d = 0;
        m.len = (u16)n;
        for (int i = 0; i < n; i++) m.text[i] = (char)data[off + i];
        if (wl64_send_msg(WL64_SERVER_ID, &m) != 0) return -1;
        if (((off / 32) & 15) == 15) u_sleep_ms(1);
    }
    return 0;
}
static int x11_recv_at(int want, int timeout_ms) {
    u64 start = u_getticks();
    while (g_rxn < want && (u_getticks() - start) < (u64)timeout_ms) {
        struct wl64_msg m;
        int r = wl64_recv_msg((int)g_conn, &m);
        if (r == 1) {
            if (m.opcode == WL_EV_X11_DATA) {
                int n = (int)m.c;
                if (n > 32) n = 32;
                for (int i = 0; i < n && g_rxn < (int)sizeof(g_rx); i++)
                    g_rx[g_rxn++] = (u8)m.text[i];
            }
        } else if (r < 0) break;
        else if (g_rxn < want) u_sleep_ms(1);
    }
    return g_rxn >= want;
}
static void consume(int n) {
    if (n <= 0) return;
    if (n > g_rxn) n = g_rxn;
    for (int i = n; i < g_rxn; i++) g_rx[i - n] = g_rx[i];
    g_rxn -= n;
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    g_con = u_open("/dev/console", O_WRONLY);
    for (int tries = 0; tries < 400 && g_conn < 0; tries++) {
        g_conn = wl64_connect();
        if (g_conn < 0) u_sleep_ms(5);
    }
    if (g_conn < 0) {
        say("[X11TEST] connect fail\n");
        u_exit(2);
    }
    /* X11 setup istegi */
    u8 setup[12];
    for (int i = 0; i < 12; i++) setup[i] = 0;
    setup[0] = 'l'; wr16(setup + 2, 11); wr16(setup + 4, 0);
    if (x11_send(setup, 12) != 0) { say("[X11TEST] setup send fail\n"); u_exit(3); }
    if (!x11_recv_at(152, 3000)) {
        say("[X11TEST] setup reply timeout\n");
        u_exit(4);
    }
    if (g_rx[0] != 1 || g_rx[2] != 11 || g_rx[3] != 0) {
        say("[X11TEST] setup reply invalid\n");
        u_exit(5);
    }
    u32 rid_base = rd32(g_rx + 12);
    u32 rid_mask = rd32(g_rx + 16);
    u32 root = rd32(g_rx + 80);
    (void)rid_mask;
    consume(152);
    say_hex_u32("[X11TEST] setup root=", root, " base=", rid_base);

    u32 wid = rid_base + 0x10u;
    /* CreateWindow 320x200, border 0, InputOutput, event mask */
    u8 cw[36];
    for (int i = 0; i < 36; i++) cw[i] = 0;
    cw[0] = 1; cw[1] = 24; wr16(cw + 2, 9);
    wr32(cw + 4, wid); wr32(cw + 8, root);
    wr16(cw + 12, 40); wr16(cw + 14, 40);
    wr16(cw + 16, 320); wr16(cw + 18, 200);
    wr16(cw + 20, 0); wr16(cw + 22, 1);
    wr32(cw + 24, 0);
    wr32(cw + 28, (1u << 11)); /* EventMask */
    wr32(cw + 32, (1u << 17) | (1u << 15) | (1u << 22) | 1u); /* Struct|Expose|Prop|Key */
    if (x11_send(cw, 36) != 0) { say("[X11TEST] create send fail\n"); u_exit(6); }

    /* MapWindow -> MapNotify bekle */
    u8 map[8];
    for (int i = 0; i < 8; i++) map[i] = 0;
    map[0] = 8; wr16(map + 2, 2); wr32(map + 4, wid);
    if (x11_send(map, 8) != 0) { say("[X11TEST] map send fail\n"); u_exit(7); }
    if (!x11_recv_at(32, 3000) || g_rx[0] != 19) {
        say("[X11TEST] map notify timeout/invalid\n");
        u_exit(8);
    }
    consume(32);
    say("[X11TEST] map-notify ok\n");

    /* PutImage: 64x24 ZPixmap 24-bit (32bpp) blok ciz. */
    {
        static u8 pi[24 + 64 * 24 * 4];
        for (int i = 0; i < (int)sizeof(pi); i++) pi[i] = 0;
        int w = 64, h = 24;
        int total = 24 + w * h * 4;
        pi[0] = 72; pi[1] = 2; wr16(pi + 2, (u16)(total / 4));
        wr32(pi + 4, wid); wr32(pi + 8, 1);
        wr16(pi + 12, (u16)w); wr16(pi + 14, (u16)h);
        wr16(pi + 16, 8); wr16(pi + 18, 8);
        pi[20] = 0; pi[21] = 24;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int o = 24 + (y * w + x) * 4;
                pi[o + 0] = 0xAA; pi[o + 1] = 0x44; pi[o + 2] = 0xCC; pi[o + 3] = 0;
            }
        if (x11_send(pi, total) != 0) { say("[X11TEST] putimage send fail\n"); u_exit(7); }
    }
    say("[X11TEST] putimage ok\n");

    /* ChangeProperty WM_NAME="X11Test" -> PropertyNotify bekle */
    u8 cp[32];
    for (int i = 0; i < 32; i++) cp[i] = 0;
    cp[0] = 18; cp[1] = 0; wr16(cp + 2, 8);
    wr32(cp + 4, wid); wr32(cp + 8, 39); wr32(cp + 12, 31);
    cp[16] = 8; wr32(cp + 20, 7);
    const char *nm = "X11Test";
    for (int i = 0; i < 7; i++) cp[24 + i] = (u8)nm[i];
    if (x11_send(cp, 32) != 0) { say("[X11TEST] property send fail\n"); u_exit(9); }
    if (!x11_recv_at(32, 3000) || g_rx[0] != 28) {
        say("[X11TEST] property notify timeout/invalid\n");
        u_exit(10);
    }
    consume(32);
    say("[X11TEST] property-notify ok\n");
    say("[X11TEST] window mapped\n");

    /* Pencereyi ekranda tut ve QMP'den gelen KeyPress olayini bekle. */
    int keyok = 0;
    u64 start = u_getticks();
    while ((u_getticks() - start) < 4500 && !keyok) {
        struct wl64_msg em;
        int rr = wl64_recv_msg((int)g_conn, &em);
        if (rr == 1 && em.opcode == WL_EV_X11_DATA) {
            int n = (int)em.c;
            if (n > 32) n = 32;
            for (int i = 0; i < n && g_rxn < (int)sizeof(g_rx); i++)
                g_rx[g_rxn++] = (u8)em.text[i];
            while (g_rxn >= 32) {
                if (g_rx[0] == 2) {
                    keyok = 1;
                    say("[X11TEST] key ok\n");
                    consume(32);
                    break;
                }
                consume(32);
            }
        } else if (rr < 0) break;
        else if (!keyok) u_sleep_ms(2);
    }

    /* DestroyWindow -> DestroyNotify bekle */
    u8 dw[8];
    for (int i = 0; i < 8; i++) dw[i] = 0;
    dw[0] = 4; wr16(dw + 2, 2); wr32(dw + 4, wid);
    (void)x11_send(dw, 8);
    (void)x11_recv_at(32, 1000);
    say("[X11TEST] done\n");
    if (g_con >= 0) (void)u_close((int)g_con);
    (void)wl64_close((int)g_conn);
    u_exit(0);
}
