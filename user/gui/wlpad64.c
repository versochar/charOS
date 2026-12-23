/* charOS 64-bit pad uygulamasi (wlpad64): /boot/apps/wlpad64 ELF'inden
 * diskten yuklenerek calisir. Basit renkli yuzey + baslik; tus basiminda
 * renk degistirir; configure'da yuzeyi yeniler. */
#include "user64/charos64.h"
#include "user64/wl64.h"

#define PAD_SID 10u

static void pad_fill(u32 *p, int w, int h, int x, int y, int rw, int rh, u32 c) {
    if (x < 0) { rw += x; x = 0; }
    if (y < 0) { rh += y; y = 0; }
    if (x + rw > w) rw = w - x;
    if (y + rh > h) rh = h - y;
    for (int yy = y; yy < y + rh; yy++)
        for (int xx = x; xx < x + rw; xx++) p[yy * w + xx] = c;
}
static void pad_draw(u32 *p, int w, int h, u32 bg) {
    pad_fill(p, w, h, 0, 0, w, h, bg);
    int bar = h / 6; if (bar < 18) bar = 18;
    pad_fill(p, w, h, 0, 0, w, bar, 0x003366CCu);
    pad_fill(p, w, h, w / 8, h / 3, w - w / 4, h / 3, 0x00445566u);
    pad_fill(p, w, h, 2, 2, w - 4, 2, 0x0088AAFFu);
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long conn = -1;
    for (int tries = 0; tries < 200 && conn < 0; tries++) {
        conn = wl64_connect();
        if (conn < 0) u_sleep_ms(5);
    }
    if (conn < 0) { u_puts("[WLPAD] connect fail\n"); u_exit(2); }
    char title[32];
    title[0] = 0;
    {
        const char *args = (const char *)(unsigned long)U_GUI_ARG_VA;
        const char *p = args;
        if (p && p[0]) {
            while (*p == ' ' || *p == '\t') p++;
            if (*p && *p != '-') {
                while (*p && *p != ' ' && *p != '\t') p++;
                while (*p == ' ' || *p == '\t') p++;
            }
            while (*p) {
                while (*p == ' ' || *p == '\t') p++;
                if (p[0] == '-' && p[1] == '-' && p[2] == 't' && p[3] == 'i') {
                    p += 7;
                    while (*p == '=' || *p == ' ' || *p == '\t') p++;
                    int ti = 0;
                    while (*p && *p != ' ' && *p != '\t' && ti < 31) title[ti++] = *p++;
                    title[ti] = 0;
                } else {
                    while (*p && *p != ' ' && *p != '\t') p++;
                }
            }
        }
    }
    if (!title[0]) {
        const char *dt = "PAD";
        int i = 0; while (dt[i] && i < 31) { title[i] = dt[i]; i++; }
        title[i] = 0;
    }
    int cur_w = 360, cur_h = 220;
    u32 shm_id = 0, va = 0;
    if (wl64_shm_create_map((u32)cur_w, (u32)cur_h, &shm_id, &va) < 0) {
        u_puts("[WLPAD] shm fail\n"); u_exit(3);
    }
    u32 *pix = (u32 *)(unsigned long)va;
    u32 bg = 0x001A2B3Cu;
    pad_draw(pix, cur_w, cur_h, bg);
    if (wl64_surface_create((int)conn, PAD_SID, shm_id, (u32)cur_w, (u32)cur_h) < 0) {
        u_puts("[WLPAD] surface fail\n"); u_exit(4);
    }
    wl64_surface_set_title((int)conn, PAD_SID, title);
    wl64_surface_commit((int)conn, PAD_SID);
    u_puts("[WLPAD] disk ELF app up\n");

    for (;;) {
        int got = 0;
        for (int i = 0; i < 64; i++) {
            struct wl64_msg m;
            int r = wl64_recv_msg((int)conn, &m);
            if (r != 1) break;
            got = 1;
            if (m.opcode == WL_EV_CLOSE) {
                (void)u_shm_unmap((int)shm_id);
                (void)u_shm_destroy((int)shm_id);
                (void)wl64_close((int)conn);
                u_exit(0);
            } else if (m.opcode == WL_EV_KEY && m.b) {
                bg = (bg == 0x001A2B3Cu) ? 0x00224466u : 0x001A2B3Cu;
                pad_draw(pix, cur_w, cur_h, bg);
                wl64_surface_commit((int)conn, PAD_SID);
                wl64_surface_damage((int)conn, PAD_SID, 0, 0, (u32)cur_w, (u32)cur_h);
            } else if (m.opcode == WL_EV_CONFIGURE) {
                int nw = (int)m.a, nh = (int)m.b;
                if (nw >= 32 && nh >= 24 && nw <= 1920 && nh <= 1080 &&
                    (nw != cur_w || nh != cur_h)) {
                    u32 nshm = 0, nva = 0;
                    if (wl64_shm_create_map((u32)nw, (u32)nh, &nshm, &nva) == 0) {
                        u32 *np = (u32 *)(unsigned long)nva;
                        pad_draw(np, nw, nh, bg);
                        if (wl64_surface_create((int)conn, PAD_SID, nshm,
                                                (u32)nw, (u32)nh) == 0) {
                            wl64_surface_commit((int)conn, PAD_SID);
                            u32 old = shm_id; shm_id = nshm; pix = np;
                            cur_w = nw; cur_h = nh;
                            (void)u_shm_unmap((int)old);
                            (void)u_shm_destroy((int)old);
                        } else {
                            (void)u_shm_unmap((int)nshm);
                            (void)u_shm_destroy((int)nshm);
                        }
                    }
                }
            }
        }
        if (!got) u_sleep_ms(5);
    }
}
