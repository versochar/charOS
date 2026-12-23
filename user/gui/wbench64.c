/* charOS Faz 2 akicilik benchmark istemcisi (wbench64).
 * 320x200 shm yuzeyinde renk animasyonu uretip her karede WL_OP_DAMAGE
 * gonderir; compositor vsync'li redraw yapar ve [PERF] seri telemetrisi
 * basar. QMP testi tarafindan olculur. */
#include "user64/charos64.h"
#include "user64/wl64.h"

static long g_con = -1;
static long g_con_fd = -1;
static void say(const char *s) {
    u_puts(s);
    if (g_con_fd >= 0) (void)u_write_fd((int)g_con_fd, s, u_strlen(s));
}
void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    g_con_fd = u_open("/dev/console", O_WRONLY);
    long con = -1;
    for (int t = 0; t < 400 && con < 0; t++) { con = wl64_connect(); if (con < 0) u_sleep_ms(5); }
    if (con < 0) { say("[WBENCH] connect fail\n"); u_exit(2); }
    g_con = con;
    const u32 W = 320, H = 200;
    u32 shm = 0, va = 0;
    if (wl64_shm_create_map(W, H, &shm, &va) != 0) { say("[WBENCH] shm fail\n"); u_exit(3); }
    u32 *pix = (u32 *)(unsigned long)va;
    for (u32 i = 0; i < W * H; i++) pix[i] = 0x00225588u;
    if (wl64_surface_create((int)con, 1, shm, W, H) != 0) { say("[WBENCH] surface fail\n"); u_exit(4); }
    if (wl64_surface_commit((int)con, 1) != 0) { say("[WBENCH] commit fail\n"); u_exit(5); }
    {
        struct wl64_msg fs;
        wl64_msg_clear(&fs);
        fs.object = 1; fs.opcode = WL_OP_FRAME_SYNC;
        (void)wl64_send_msg(WL64_SERVER_ID, &fs);
    }
    say("[WBENCH] start\n");
    /* Her karede compositor'un WL_EV_FRAME yanitini bekle (vsync kare callback). */
    for (u32 fr = 0; fr < 500; fr++) {
        u32 c = 0x00220000u | ((fr * 17u) & 0xFFu) << 8 | ((fr * 7u) & 0xFFu);
        u32 *q = pix;
        for (u32 i = 0; i < W * H; i++) q[i] = c;
        (void)wl64_surface_damage((int)con, 1, 0, 0, W, H);
        for (int wait = 0; wait < 2000; wait++) {
            struct wl64_msg m;
            int r = wl64_recv_msg((int)con, &m);
            if (r == 1) {
                if (m.opcode == WL_EV_FRAME && m.object == 1) break;
                continue;
            }
            if (r < 0) break;
            (void)u_yield();
        }
    }
    say("[WBENCH] stop\n");
    (void)wl64_surface_destroy((int)con, 1);
    (void)wl64_close((int)con);
    u_sleep_ms(200);
    say("[WBENCH] done\n");
    u_exit(0);
}
