/* M2C/M3: charOS 64-bit demo istemcisi (wldemo64).
 * 240x140 paylasimli yuzey olusturur, commit eder; tus basiminda rengi
 * degistirir; WL_EV_CONFIGURE ile yeni boyutta shm olusturup yuzeyi
 * yeniler; kapatma olayinda temizlenip cikar. */
#include "user64/charos64.h"
#include "user64/wl64.h"

#define DEMO_SID 10u

static void fill_surface(u32 *p, int w, int h, u32 color) {
    int n = w * h;
    for (int i = 0; i < n; i++) p[i] = color;
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long pid = u_getpid();
    long conn = -1;
    for (int tries = 0; tries < 200 && conn < 0; tries++) {
        conn = wl64_connect();
        if (conn < 0) u_sleep_ms(5);
    }
    if (conn < 0) {
        u_puts("[WL64] demo connect fail\n");
        u_exit(2);
    }
    int cur_w = 240, cur_h = 140;
    u32 shm_id = 0, va = 0;
    if (wl64_shm_create_map((u32)cur_w, (u32)cur_h, &shm_id, &va) < 0) {
        u_puts("[WL64] demo shm fail\n");
        u_exit(3);
    }
    u32 color = (pid & 1) ? 0x00884411u : 0x00114488u;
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
                    p += 7; /* "--title" */
                    while (*p == '=' || *p == ' ' || *p == '\t') p++;
                    int ti = 0;
                    if (*p == '"') {
                        p++;
                        while (*p && *p != '"' && ti < 31) title[ti++] = *p++;
                        if (*p == '"') p++;
                    } else {
                        while (*p && *p != ' ' && *p != '\t' && ti < 31) title[ti++] = *p++;
                    }
                    title[ti] = 0;
                } else if (p[0] == '-' && p[1] == '-' && p[2] == 'c' && p[3] == 'o') {
                    p += 7; /* "--color" */
                    while (*p == '=' || *p == ' ' || *p == '\t') p++;
                    if (*p == '#') p++;
                    u32 c = 0; int n = 0;
                    while (*p && n < 6) {
                        char ch = *p; int d = -1;
                        if (ch >= '0' && ch <= '9') d = ch - '0';
                        else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
                        else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
                        else break;
                        c = (c << 4) | (u32)d; p++; n++;
                    }
                    if (n == 6) color = c;
                } else {
                    while (*p && *p != ' ' && *p != '\t') p++;
                }
            }
        }
    }
    if (!title[0]) {
        const char *dt = (pid & 1) ? "DEMO B" : "DEMO A";
        int i = 0;
        while (dt[i] && i < 31) { title[i] = dt[i]; i++; }
        title[i] = 0;
    }
    u32 *pix = (u32 *)(unsigned long)va;
    fill_surface(pix, cur_w, cur_h, color);
    if (wl64_surface_create((int)conn, DEMO_SID, shm_id, (u32)cur_w, (u32)cur_h) < 0) {
        u_puts("[WL64] demo surface fail\n");
        u_exit(4);
    }
    wl64_surface_set_title((int)conn, DEMO_SID, title);
    wl64_surface_commit((int)conn, DEMO_SID);
    u_puts("[WL64] demo client up\n");

    for (;;) {
        int got = 0;
        /* Tum bekleyen mesajlari tek turda isle: klavye gecikmesi olusmasin */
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
                color = 0x0000AA44u;
                fill_surface(pix, cur_w, cur_h, color);
                wl64_surface_commit((int)conn, DEMO_SID);
                wl64_surface_damage((int)conn, DEMO_SID, 0, 0, (u32)cur_w, (u32)cur_h);
            } else if (m.opcode == WL_EV_CONFIGURE) {
                int nw = (int)m.a, nh = (int)m.b;
                if (nw >= 32 && nh >= 24 && (nw != cur_w || nh != cur_h)) {
                    u32 nshm = 0, nva = 0;
                    if (wl64_shm_create_map((u32)nw, (u32)nh, &nshm, &nva) == 0) {
                        u32 *np = (u32 *)(unsigned long)nva;
                        fill_surface(np, nw, nh, color);
                        if (wl64_surface_create((int)conn, DEMO_SID, nshm,
                                                (u32)nw, (u32)nh) == 0) {
                            wl64_surface_commit((int)conn, DEMO_SID);
                            u32 old_shm = shm_id;
                            shm_id = nshm; va = nva; pix = np;
                            cur_w = nw; cur_h = nh;
                            (void)u_shm_unmap((int)old_shm);
                            (void)u_shm_destroy((int)old_shm);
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
