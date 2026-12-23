/* Faz 4.3: sandbox icinden i3-X11 penceresi acan dinamik test uygulamasi.
 * Gercek X11 wire protokolunu dogrudan IPC uzerinden compositor'e yollar. */
#include "user64/charos64.h"

struct wlmsg {
    u32 object; u16 opcode; u16 len;
    u32 a, b, c, d;
    char text[32];
    u32 source, pad;
};
#define WL_OP_X11_DATA 11u
#define WL_EV_X11_DATA 11u

static long conn = -1;
static u8 rx[2048];
static int rxn = 0;

static void wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wr32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static int xsend(const u8 *data, int len) {
    for (int off = 0; off < len; off += 32) {
        int n = len - off; if (n > 32) n = 32;
        struct wlmsg m;
        for (u32 i = 0; i < sizeof(m); i++) ((u8 *)&m)[i] = 0;
        m.object = 1; m.opcode = WL_OP_X11_DATA;
        m.a = (u32)off; m.b = (u32)len; m.c = (u32)n; m.len = (u16)n;
        for (int i = 0; i < n; i++) m.text[i] = (char)data[off + i];
        if (u_ipc_send(1, &m) != 0) return -1;
        if (((off / 32) & 15) == 15) u_sleep_ms(1);
    }
    return 0;
}
static int xrecv_at(int want, int timeout_ms) {
    u64 t0 = u_getticks();
    while (rxn < want && (u_getticks() - t0) < (u64)timeout_ms) {
        struct wlmsg m;
        long r = u_ipc_recv((int)conn, &m);
        if (r == 1) {
            if (m.opcode == WL_EV_X11_DATA) {
                int n = (int)m.c; if (n > 32) n = 32;
                for (int i = 0; i < n && rxn < (int)sizeof(rx); i++) rx[rxn++] = (u8)m.text[i];
            }
        } else if (r < 0) break;
        else if (rxn < want) u_sleep_ms(1);
    }
    return rxn >= want;
}
static void consume(int n) {
    if (n <= 0) return;
    if (n > rxn) n = rxn;
    for (int i = n; i < rxn; i++) rx[i - n] = rx[i];
    rxn -= n;
}
void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    struct u_sandbox_stat sb;
    for (u32 i = 0; i < sizeof(sb); i++) ((u8 *)&sb)[i] = 0;
    if (u_sandbox(2, &sb) == 0 && sb.on)
        printf("[FLATPAKX11] sandbox=on root=%s\n", sb.root);
    else
        printf("[FLATPAKX11] sandbox=off\n");
    for (int t = 0; t < 400 && conn < 0; t++) {
        conn = u_ipc_connect(1);
        if (conn < 0) u_sleep_ms(5);
    }
    if (conn < 0) { printf("[FLATPAKX11] FAIL ipc\n"); u_exit(2); }
    u8 setup[12];
    for (int i = 0; i < 12; i++) setup[i] = 0;
    setup[0] = 'l'; wr16(setup + 2, 11);
    if (xsend(setup, 12) != 0 || !xrecv_at(152, 3000)) {
        printf("[FLATPAKX11] FAIL setup\n"); u_exit(3);
    }
    u32 base = rd32(rx + 12), root = rd32(rx + 80);
    consume(152);
    printf("[FLATPAKX11] setup root=%u base=%u\n", root, base);
    u32 wid = base + 0x20u;
    u8 cw[36];
    for (int i = 0; i < 36; i++) cw[i] = 0;
    cw[0] = 1; cw[1] = 24; wr16(cw + 2, 9);
    wr32(cw + 4, wid); wr32(cw + 8, root);
    wr16(cw + 12, 80); wr16(cw + 14, 80);
    wr16(cw + 16, 320); wr16(cw + 18, 200);
    wr16(cw + 22, 1);
    wr32(cw + 28, (1u << 11));
    wr32(cw + 32, (1u << 17) | (1u << 15) | (1u << 22) | 1u);
    if (xsend(cw, 36) != 0) { printf("[FLATPAKX11] FAIL create\n"); u_exit(4); }
    u8 map[8];
    for (int i = 0; i < 8; i++) map[i] = 0;
    map[0] = 8; wr16(map + 2, 2); wr32(map + 4, wid);
    if (xsend(map, 8) != 0 || !xrecv_at(32, 3000) || rx[0] != 19) {
        printf("[FLATPAKX11] FAIL map\n"); u_exit(5);
    }
    consume(32);
    /* 64x24 PutImage: 0x00CC44AA (X11 BGRX bayt sirasi AA 44 CC 00) */
    static u8 pi[24 + 64 * 24 * 4];
    for (u32 i = 0; i < sizeof(pi); i++) pi[i] = 0;
    int w = 64, h = 24, total = 24 + w * h * 4;
    pi[0] = 72; pi[1] = 2; wr16(pi + 2, (u16)(total / 4));
    wr32(pi + 4, wid); wr32(pi + 8, 1);
    wr16(pi + 12, (u16)w); wr16(pi + 14, (u16)h);
    wr16(pi + 16, 8); wr16(pi + 18, 8);
    pi[21] = 24;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int o = 24 + (y * w + x) * 4;
            pi[o] = 0xAA; pi[o + 1] = 0x44; pi[o + 2] = 0xCC; pi[o + 3] = 0;
        }
    if (xsend(pi, total) != 0) { printf("[FLATPAKX11] FAIL putimage\n"); u_exit(6); }
    u8 cp[32];
    for (int i = 0; i < 32; i++) cp[i] = 0;
    cp[0] = 18; cp[1] = 0; wr16(cp + 2, 8);
    wr32(cp + 4, wid); wr32(cp + 8, 39); wr32(cp + 12, 31);
    cp[16] = 8; wr32(cp + 20, 6);
    const char *nm = "X11App";
    for (int i = 0; i < 6; i++) cp[24 + i] = (u8)nm[i];
    if (xsend(cp, 32) != 0) { printf("[FLATPAKX11] FAIL property\n"); u_exit(7); }
    /* PropertyNotify bekle (opsiyonel; gelmezse devam) */
    if (xrecv_at(32, 1000)) consume(32);
    printf("[FLATPAKX11] mapped wid=%u\n", wid);
    u_sleep_ms(5000);
    u8 dw[8];
    for (int i = 0; i < 8; i++) dw[i] = 0;
    dw[0] = 4; wr16(dw + 2, 2); wr32(dw + 4, wid);
    (void)xsend(dw, 8);
    if (xrecv_at(32, 1500)) consume(32);
    u_sleep_ms(50);
    printf("[FLATPAKX11] done wid=%u\n", wid);
    u_ipc_close((int)conn);
    u_exit(0);
}
