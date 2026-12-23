/* charOS i3 compositor (i3comp64): i3 4.25 agac/duzen modeli + i3bar.
 * Orijinal i3 kaynagi third_party/i3 altindadir; pencere yonetimi
 * user/gui/i3_core.c icinde charOS wl64 yuzeylerine uyarlanmistir. */
#include "user64/charos64.h"
#include "user64/wl64.h"
#include "i3_core.h"
#include "i3_config.h"
#include "font8x8.h"
#include "x11_proto.h"
#include "user64/gpucomp64.h"

/* Varsayilan palet; config'teki client.* / bar colors ile guncellenir. */
static u32 COL_BG = 0x001D1F21u;
static u32 COL_FOCUS = 0x00285577u;
static u32 COL_FOCUS_BG = 0x00285577u;
static u32 COL_FOCUS_TEXT = 0x00FFFFFFu;
static u32 COL_UNFOCUS = 0x00333333u;
static u32 COL_UNFOCUS_BG = 0x00333333u;
static u32 COL_UNFOCUS_TEXT = 0x00FFFFFFu;
static u32 COL_URGENT = 0x00900000u;
static u32 COL_URGENT_BG = 0x00900000u;
static u32 COL_URGENT_TEXT = 0x00FFFFFFu;
static u32 COL_TEXT = 0x00FFFFFFu;
static u32 COL_TEXT_DIM = 0x00888888u;
static u32 COL_BAR_BG = 0x00222222u;
static u32 COL_BAR_ACT = 0x00333333u;
static u32 COL_BAR_FOCUS = 0x00285577u;
static u32 COL_BAR_FOCUS_BG = 0x00285577u;
static u32 COL_BAR_FOCUS_FG = 0x00FFFFFFu;
static u32 COL_BAR_ACTIVE_BG = 0x00333333u;
static u32 COL_BAR_ACTIVE_FG = 0x00FFFFFFu;
static u32 COL_BAR_INACTIVE_BG = 0x00222222u;
static u32 COL_BAR_INACTIVE_FG = 0x00888888u;
static u32 COL_BAR_URGENT_BG = 0x00900000u;
static u32 COL_BAR_URGENT_FG = 0x00FFFFFFu;
static u32 COL_BAR_BINDING_BG = 0x00900000u;
static u32 COL_BAR_BINDING_FG = 0x00FFFFFFu;
static u32 COL_BAR_STATUS = 0x00FFFFFFu;
static u32 COL_BAR_SEP = 0x00666666u;
static u32 COL_LAUNCH_BG = 0x00222222u;
static u32 COL_LAUNCH_BRD = 0x004C7899u;
static u32 COL_CURSOR = 0x00FFFFFFu;

#define PANEL_WS_X      4
#define PANEL_WS_W      28
#define PANEL_WS_H      18
#define PANEL_WS_GAP    2
#define LAUNCH_W        360
#define LAUNCH_H        86
#define LAUNCH_ITEM_H   22

#define COMP_MAX_SURF   16

#define U_IN_PTR_MOVE 3u
#define U_IN_PTR_BTN  4u
#define U_IN_KEY_DOWN 1u
#define U_IN_KEY_UP   2u

struct comp_surf {
    int used;
    int conn;
    u32 sid;
    int shm_id;
    int w, h;
    u32 *pix;
    int win_id;
    int frame_sync;
    char title[32];
};

static u32 *g_fb = 0;
static int g_w = 0, g_h = 0, g_stride = 0;
static struct i3_wm g_wm;
static struct i3_config *g_cfg = 0;
static struct i3_config *g_cfg_tmp = 0;
static char *g_cfg_text = 0;
static char *g_reply_buf = 0;
static char *g_inc_buf[4];
static int g_inc_slot = 0;
static int g_cfg_from_file = 0;
static int g_cfg_text_len = 0;
static char g_evbuf[4096];
static struct comp_surf g_surfs[COMP_MAX_SURF];
/* Faz 1: X11 protokol sunucusu (mmap uzerinde, BSS sinirini buyutmez). */
#define COMP_MAX_X11 16
struct comp_x11_map {
    int used;
    u32 xid;
    int win_id;
    int surf_slot;
};
static struct x11_srv *g_x11 = 0;
static struct comp_x11_map g_x11map[COMP_MAX_X11];
static int g_next_win_id = 1;
static int g_dirty = 1;
static int g_sync_sizes = 0;
/* Faz 2: akicilik telemetrisi (TSC tabanli frame araligi, p95, slow). */
static u64 g_tsc_per_us = 3000;
static u64 g_perf_last_start = 0;
static u64 g_perf_last_ticks = 0;
static u64 g_perf_last_frame_tick = 0;
static u64 g_perf_next_frame = 0;
static u32 g_perf_frames = 0;
static u32 g_perf_slow = 0;
static u32 g_perf_max_us = 0;
static u32 g_perf_hist[64];
static u32 g_perf_flushes = 0;
static u64 g_perf_flush_sum_us = 0;
static u64 g_perf_render_sum_us = 0;
static u32 g_perf_activity = 0;
static inline u64 perf_rdtsc(void) {
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}
static int g_cursor_x = 0, g_cursor_y = 0;
static int g_cursor_dirty = 0;
static int g_cur_saved_x = 0, g_cur_saved_y = 0, g_cur_saved = 0;
static u32 g_cur_backup[11][7];
static const unsigned char g_cursor_shape[11][7] = {
    {1,0,0,0,0,0,0},
    {1,1,0,0,0,0,0},
    {1,1,1,0,0,0,0},
    {1,1,1,1,0,0,0},
    {1,1,1,1,1,0,0},
    {1,1,1,1,1,1,0},
    {1,1,1,1,1,1,1},
    {1,1,1,1,0,0,0},
    {1,1,0,1,1,0,0},
    {1,0,0,0,1,1,0},
    {0,0,0,0,1,1,0},
};
static int g_clip_x0 = 0, g_clip_y0 = 0, g_clip_x1 = 0, g_clip_y1 = 0;
static int g_dmg_x0 = 0, g_dmg_y0 = 0, g_dmg_x1 = 0, g_dmg_y1 = 0;
static int g_dmg_valid = 0;
static int g_launcher_open = 0;
static int g_launcher_sel = 0;
static int g_drag_win = -1;
static int g_drag_off_x = 0, g_drag_off_y = 0;
static int g_resize_win = -1;
static int g_resize_edge = 0;
static int g_resize_last_x = 0, g_resize_last_y = 0;
static int g_press_win = -1;
static int g_prev_btn = 0;
static int g_tile_drag_win = -1;
static int g_drag_target_win = -1;
static int g_tile_resize_win = -1;
static int g_prev_rbtn = 0;
static int g_clock_h = -1, g_clock_m = -1;
static char g_clock_str[8] = "--:--";
static char g_status_text[128] = "--:--";
static int g_text_scale = 1;

#define COMP_MAX_TRAY 6
struct comp_tray {
    int used, conn;
    u32 id, color;
    char label[16];
    int x, y, w, h;
};
static struct comp_tray g_trays[COMP_MAX_TRAY];
static int g_status_master = -1;
static long g_status_pid = -1;
static int g_status_external = 0;
static int g_status_dynamic = 0;
static u64 g_status_next = 0;

#define COMP_MAX_IPC 8
#define I3_IPC_MAX_CMD 2048
struct comp_i3_rx {
    int used;
    int conn;
    u32 seq;
    int total;
    int got;
    char buf[I3_IPC_MAX_CMD];
};
static struct comp_i3_rx g_i3rx[COMP_MAX_IPC];
#define COMP_MAX_SUB 8
struct comp_sub {
    int used;
    int conn;
    u32 mask;
};
static struct comp_sub g_subs[COMP_MAX_SUB];
static u32 g_event_seq = 0;

/* ileri bildirimler */
static int reply_append(char *b, int *o, int max, const char *s);
static int reply_append_int(char *b, int *o, int max, int v);
static int reply_append_json_str(char *b, int *o, int max, const char *s);
static int comp_run_cmd(const struct i3_cmd *cmd);
static int send_ev(int conn, struct wl64_msg *m);
static void comp_emit_event(u32 bit, const char *json);
static int comp_subscribe(int conn, u32 mask);
static void comp_apply_window_rules(int win_id);
static void comp_emit_window_event(const char *change, int win_id);
static void comp_emit_workspace_event(const char *change, int old_ws, int new_ws);
static void comp_emit_mode_event(void);
static void comp_emit_binding_event(const struct i3_cmd *cmd, u32 code, int mods);

static void comp_zero(void *p, unsigned long n) {
    unsigned char *b = (unsigned char *)p;
    for (unsigned long i = 0; i < n; i++) b[i] = 0;
}

static void fb_put(int x, int y, u32 c) {
    if (x < g_clip_x0 || y < g_clip_y0 || x >= g_clip_x1 || y >= g_clip_y1) return;
    if (x < 0 || y < 0 || x >= g_w || y >= g_h) return;
    g_fb[(unsigned long)y * (unsigned long)g_stride + (unsigned long)x] = c;
}
static void fb_fill_rect(int x, int y, int w, int h, u32 c) {
    /* GPU 2D dolgu yolu: klip + 64-bit opak hizli yol + alfa harman. */
    gpu64_fill_rect((i32)x, (i32)y, (i32)w, (i32)h, c);
}
static void fb_rect(int x, int y, int w, int h, u32 c) {
    fb_fill_rect(x, y, w, 1, c);
    fb_fill_rect(x, y + h - 1, w, 1, c);
    fb_fill_rect(x, y, 1, h, c);
    fb_fill_rect(x + w - 1, y, 1, h, c);
}
static const unsigned char *font_glyph(char c) {
    unsigned n = sizeof(wl_font8x8) / sizeof(wl_font8x8[0]);
    for (unsigned i = 0; i < n; i++) if (wl_font8x8[i].c == c) return wl_font8x8[i].r;
    return 0;
}
static void fb_text(int x, int y, const char *s, u32 c) {
    if (!s) return;
    while (*s) {
        const unsigned char *rows = font_glyph(*s);
        if (!rows) rows = font_glyph('?');
        if (rows) {
            for (int r = 0; r < 8; r++)
                for (int b = 0; b < 8; b++)
                    if (rows[r] & (0x80u >> b)) fb_put(x + b, y + r, c);
        }
        x += 8;
        s++;
    }
}
static void fb_text_max_scaled(int x, int y, const char *s, u32 c,
                               int max_chars, int scale) {
    int i = 0;
    if (!s || max_chars <= 0) return;
    if (scale < 1) scale = 1;
    while (s[i] && i < max_chars) {
        const unsigned char *rows = font_glyph(s[i]);
        if (!rows) rows = font_glyph('?');
        if (rows) {
            for (int r = 0; r < 8; r++)
                for (int b = 0; b < 8; b++)
                    if (rows[r] & (0x80u >> b)) {
                        for (int sy = 0; sy < scale; sy++)
                            for (int sx = 0; sx < scale; sx++)
                                fb_put(x + b * scale + sx, y + r * scale + sy, c);
                    }
        }
        x += 8 * scale;
        i++;
    }
}
static void fb_text_scaled(int x, int y, const char *s, u32 c, int scale) {
    int n = 0;
    while (s && s[n]) n++;
    fb_text_max_scaled(x, y, s, c, n, scale);
}
static int comp_hex_color(const char *s, u32 *out) {
    if (!s || *s != '#') return 0;
    u32 v = 0;
    for (int i = 0; i < 6; i++) {
        char c = s[1 + i]; int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return 0;
        v = (v << 4) | (u32)d;
    }
    *out = v;
    return 1;
}
static int fb_markup_visible_len(const char *s) {
    int n = 0;
    while (s && *s) {
        if (*s == '<') {
            while (*s && *s != '>') s++;
            if (*s == '>') s++;
            continue;
        }
        n++; s++;
    }
    return n;
}
static int fb_text_markup(int x, int y, const char *s, u32 def, int max_w, int scale) {
    if (scale < 1) scale = 1;
    int cx = x;
    u32 col = def;
    while (s && *s && cx + 8 * scale <= x + max_w) {
        if (*s == '<') {
            const char *gt = s;
            while (*gt && *gt != '>') gt++;
            if (*gt == '>') {
                if (s[1] == 's' || s[1] == 'S') {
                    const char *p = s;
                    while (p + 10 < gt) {
                        if (p[0] == 'f' && p[1] == 'o' && p[2] == 'r' && p[3] == 'e' &&
                            p[4] == 'g' && p[5] == 'r' && p[6] == 'o' && p[7] == 'u' &&
                            p[8] == 'n' && p[9] == 'd') {
                            const char *h = p;
                            while (h < gt && *h != '#') h++;
                            u32 c = 0;
                            if (h < gt && comp_hex_color(h, &c)) { col = c; break; }
                        }
                        p++;
                    }
                } else if (s[1] == '/' && (s[2] == 's' || s[2] == 'S')) {
                    col = def;
                }
                s = gt + 1;
                continue;
            }
        }
        const unsigned char *rows = font_glyph(*s);
        if (!rows) rows = font_glyph('?');
        if (rows) {
            for (int r = 0; r < 8; r++)
                for (int b = 0; b < 8; b++)
                    if (rows[r] & (0x80u >> b))
                        for (int sy = 0; sy < scale; sy++)
                            for (int sx = 0; sx < scale; sx++)
                                fb_put(cx + b * scale + sx, y + r * scale + sy, col);
        }
        cx += 8 * scale;
        s++;
    }
    return cx - x;
}
static void fb_blit(u32 *src, int sw, int sh, int dx, int dy, int dw, int dh) {
    if (!src || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    struct gpu64_surf s;
    s.pix = src; s.w = sw; s.h = sh; s.stride = sw;
    struct gpu64_quad q;
    q.v[0].x = dx;         q.v[0].y = dy;         q.v[0].u = 0;            q.v[0].v = 0;            q.v[0].w = 65536; q.v[0].color = 0;
    q.v[1].x = dx + dw;    q.v[1].y = dy;         q.v[1].u = (i32)((u32)sw << 16); q.v[1].v = 0;      q.v[1].w = 65536; q.v[1].color = 0;
    q.v[2].x = dx + dw;    q.v[2].y = dy + dh;    q.v[2].u = (i32)((u32)sw << 16); q.v[2].v = (i32)((u32)sh << 16); q.v[2].w = 65536; q.v[2].color = 0;
    q.v[3].x = dx;         q.v[3].y = dy + dh;    q.v[3].u = 0;            q.v[3].v = (i32)((u32)sh << 16); q.v[3].w = 65536; q.v[3].color = 0;
    /* Metin keskinligi ve hiz icin buyuk buyutmelerde nearest; kucuk
     * olceklerde ve kucultmede bilinear ornekleme. 1:1 zaten 64-bit kopya. */
    int filter = (dw <= sw * 2 && dh <= sh * 2) ? GPU64_FILTER_LINEAR
                                                 : GPU64_FILTER_NEAREST;
    gpu64_draw_quad(&s, &q, 0, 255u, filter);
}
/* --- imlec: 7x11 yedekli hizli yol --- */
static void cursor_restore(void) {
    if (!g_cur_saved) return;
    for (int y = 0; y < 11; y++) {
        int py = g_cur_saved_y + y;
        if (py < 0 || py >= g_h) continue;
        for (int x = 0; x < 7; x++) {
            int px = g_cur_saved_x + x;
            if (px < 0 || px >= g_w) continue;
            g_fb[(unsigned long)py * (unsigned long)g_stride + (unsigned long)px] =
                g_cur_backup[y][x];
        }
    }
    g_cur_saved = 0;
}
static void cursor_draw(void) {
    int cx = g_cursor_x, cy = g_cursor_y;
    for (int y = 0; y < 11; y++) {
        int py = cy + y;
        for (int x = 0; x < 7; x++) {
            int px = cx + x;
            if (px < 0 || py < 0 || px >= g_w || py >= g_h) continue;
            unsigned long idx = (unsigned long)py * (unsigned long)g_stride +
                                (unsigned long)px;
            g_cur_backup[y][x] = g_fb[idx];
            if (g_cursor_shape[y][x]) g_fb[idx] = COL_CURSOR;
        }
    }
    g_cur_saved_x = cx; g_cur_saved_y = cy; g_cur_saved = 1;
}
static void cursor_flush_rect(int x, int y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= g_w || y >= g_h) return;
    u32 w = 7, h = 11;
    if ((u32)x + w > (u32)g_w) w = (u32)g_w - (u32)x;
    if ((u32)y + h > (u32)g_h) h = (u32)g_h - (u32)y;
    (void)u_display_flush((u32)x, (u32)y, w, h);
}
static void cursor_update(void) {
    int ox = g_cur_saved_x, oy = g_cur_saved_y;
    int had = g_cur_saved;
    cursor_restore();
    cursor_draw();
    if (had) cursor_flush_rect(ox, oy);
    cursor_flush_rect(g_cursor_x, g_cursor_y);
}

/* --- hasar (damage) --- */
static void damage_rect(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > g_w) x1 = g_w;
    if (y1 > g_h) y1 = g_h;
    if (x1 <= x || y1 <= y) return;
    if (!g_dmg_valid) {
        g_dmg_x0 = x; g_dmg_y0 = y; g_dmg_x1 = x1; g_dmg_y1 = y1;
        g_dmg_valid = 1;
        return;
    }
    if (x < g_dmg_x0) g_dmg_x0 = x;
    if (y < g_dmg_y0) g_dmg_y0 = y;
    if (x1 > g_dmg_x1) g_dmg_x1 = x1;
    if (y1 > g_dmg_y1) g_dmg_y1 = y1;
}
static void damage_full(void) { damage_rect(0, 0, g_w, g_h); }
static void damage_bar(void) {
    if (!i3_fullscreen_active(&g_wm))
        damage_rect(0, g_wm.bar_top ? 0 : g_h - I3_BAR_H, g_w, I3_BAR_H);
}
static void damage_launcher(void) {
    damage_rect((g_w - LAUNCH_W) / 2, 40, LAUNCH_W, LAUNCH_H);
}
static void damage_win(int win_id) {
    struct i3_rect r;
    if (win_id <= 0) return;
    if (i3_window_frame(&g_wm, win_id, &r, 0, 0, 0) == 0)
        damage_rect(r.x, r.y, r.w, r.h);
}
static void damage_all_windows(void) {
    for (int i = 0; i < I3_MAX_CONS; i++) {
        struct i3_con *c = &g_wm.cons[i];
        if (!c->used || c->win_id <= 0) continue;
        if (c->visible) damage_rect(c->rect.x, c->rect.y, c->rect.w, c->rect.h);
    }
}

static struct comp_surf *surf_by_conn_sid(int conn, u32 sid) {
    for (int i = 0; i < COMP_MAX_SURF; i++)
        if (g_surfs[i].used && g_surfs[i].conn == conn && g_surfs[i].sid == sid)
            return &g_surfs[i];
    return 0;
}
static struct comp_surf *surf_by_win(int win_id) {
    if (win_id <= 0) return 0;
    for (int i = 0; i < COMP_MAX_SURF; i++)
        if (g_surfs[i].used && g_surfs[i].win_id == win_id) return &g_surfs[i];
    return 0;
}

/* --- cizim --- */
static void draw_leaf(struct i3_con *c, int focused) {
    struct comp_surf *s = surf_by_win(c->win_id);
    int x = c->rect.x, y = c->rect.y, w = c->rect.w, h = c->rect.h;
    if (w <= 0 || h <= 0) return;
    if (c->fullscreen) {
        if (s && s->pix) fb_blit(s->pix, s->w, s->h, x, y, w, h);
        else fb_fill_rect(x, y, w, h, 0x00000000u);
        return;
    }
    int sc = g_text_scale < 1 ? 1 : g_text_scale;
    u32 border = focused ? COL_FOCUS : COL_UNFOCUS;
    u32 tbg = focused ? COL_FOCUS_BG : COL_UNFOCUS_BG;
    u32 tfg = focused ? COL_FOCUS_TEXT : COL_UNFOCUS_TEXT;
    fb_fill_rect(x, y, w, h, border);
    if (c->floating) {
        int ty = y + I3_BORDER;
        int th = I3_TITLE_H;
        fb_fill_rect(x + I3_BORDER, ty, w - 2 * I3_BORDER, th, tbg);
        int maxc = (w - 2 * I3_BORDER - 22) / (8 * sc);
        int tx = ty + (sc > 1 ? 1 : 5);
        if (maxc > 0) fb_text_max_scaled(x + I3_BORDER + 5, tx, c->title, tfg, maxc, sc);
        /* kapatma dugmesi */
        int cbx = x + w - I3_BORDER - 16;
        fb_fill_rect(cbx, ty, 16, th, focused ? COL_URGENT_BG : COL_UNFOCUS_BG);
        for (int i = 4; i < 12; i++) {
            fb_put(cbx + i, ty + i, COL_URGENT_TEXT);
            fb_put(cbx + 15 - i, ty + i, COL_URGENT_TEXT);
        }
    }
    struct i3_rect cr;
    if (i3_client_rect(&g_wm, c->win_id, &cr) == 0) {
        if (s && s->pix) fb_blit(s->pix, s->w, s->h, cr.x, cr.y, cr.w, cr.h);
        else fb_fill_rect(cr.x, cr.y, cr.w, cr.h, 0x00000000u);
    }
}
static void draw_tree(int idx, int focused_con) {
    struct i3_con *c = &g_wm.cons[idx];
    if (!c->used || !c->visible) return;
    if (c->win_id > 0) {
        if (c->floating) return;
        draw_leaf(c, idx == focused_con);
        return;
    }
    if (c->layout == I3_L_STACKED || c->layout == I3_L_TABBED) {
        int n = 0;
        for (int ch = c->first_child; ch >= 0; ch = g_wm.cons[ch].next_sib)
            if (!g_wm.cons[ch].floating) n++;
        if (n > 0) {
            int active = c->focused_child;
            if (active < 0) {
                for (int ch = c->first_child; ch >= 0; ch = g_wm.cons[ch].next_sib)
                    if (!g_wm.cons[ch].floating) { active = ch; break; }
            }
            int i = 0;
            for (int ch = c->first_child; ch >= 0; ch = g_wm.cons[ch].next_sib) {
                if (g_wm.cons[ch].floating) continue;
                struct i3_rect tr;
                if (c->layout == I3_L_TABBED) {
                    tr.x = c->rect.x + c->rect.w * i / n;
                    tr.w = c->rect.w / n;
                    tr.y = c->rect.y; tr.h = I3_TAB_H;
                } else {
                    tr.x = c->rect.x; tr.w = c->rect.w;
                    tr.y = c->rect.y + i * I3_TAB_H; tr.h = I3_TAB_H;
                }
                int is_active = (ch == active);
                int sc = g_text_scale < 1 ? 1 : g_text_scale;
                fb_fill_rect(tr.x, tr.y, tr.w, tr.h,
                             is_active ? COL_FOCUS_BG : COL_UNFOCUS_BG);
                int leaf = ch;
                while (leaf >= 0 && g_wm.cons[leaf].win_id <= 0) {
                    leaf = g_wm.cons[leaf].first_child;
                }
                const char *title = (leaf >= 0) ? g_wm.cons[leaf].title : "";
                int maxc = (tr.w - 10) / (8 * sc);
                if (maxc > 0)
                    fb_text_max_scaled(tr.x + 5, tr.y + (sc > 1 ? 1 : 5), title,
                                       is_active ? COL_FOCUS_TEXT : COL_UNFOCUS_TEXT,
                                       maxc, sc);
                i++;
            }
        }
    }
    for (int ch = c->first_child; ch >= 0; ch = g_wm.cons[ch].next_sib) {
        if (g_wm.cons[ch].floating) continue;
        draw_tree(ch, focused_con);
    }
}

static int ws_button_x(int ws) { return PANEL_WS_X + ws * (PANEL_WS_W + PANEL_WS_GAP); }

static void draw_i3bar(void) {
    if (i3_fullscreen_active(&g_wm)) return;
    int sc = g_text_scale < 1 ? 1 : g_text_scale;
    int py = g_wm.bar_top ? 0 : g_h - I3_BAR_H;
    int ty = py + (sc > 1 ? 4 : 8);
    fb_fill_rect(0, py, g_w, I3_BAR_H, COL_BAR_BG);
    int cur = i3_workspace_current(&g_wm);
    for (int i = 0; i < I3_MAX_WORKSPACES; i++) {
        int x = ws_button_x(i);
        int used = i3_workspace_used(&g_wm, i);
        u32 bg = (i == cur) ? COL_BAR_FOCUS_BG :
                 (used ? COL_BAR_ACTIVE_BG : COL_BAR_INACTIVE_BG);
        u32 fg = (i == cur) ? COL_BAR_FOCUS_FG :
                 (used ? COL_BAR_ACTIVE_FG : COL_BAR_INACTIVE_FG);
        fb_fill_rect(x, py + 3, PANEL_WS_W, PANEL_WS_H, bg);
        char lbl[4];
        int len;
        if (i == 9) { lbl[0] = '1'; lbl[1] = '0'; lbl[2] = 0; len = 2; }
        else { lbl[0] = (char)('1' + i); lbl[1] = 0; len = 1; }
        int lx = x + (PANEL_WS_W - len * 8 * sc) / 2;
        if (lx < x + 1) lx = x + 1;
        fb_text_scaled(lx, ty, lbl, fg, sc);
    }
    int tx = ws_button_x(I3_MAX_WORKSPACES) + 8;
    int fw = i3_focused_window(&g_wm);
    int fc = i3_find_window(&g_wm, fw);
    const char *title = (fc >= 0) ? g_wm.cons[fc].title : "i3";
    int maxc = (g_w - tx - 100) / (8 * sc);
    if (maxc > 0) fb_text_max_scaled(tx, ty, title, COL_TEXT, maxc, sc);
    const char *status = (g_wm.mode == 1) ? "RESIZE" : g_status_text;
    int slen = (g_wm.mode == 1) ? 6 : fb_markup_visible_len(status);
    int sw = slen * 8 * sc;
    int sx = g_w - 8 - sw;
    if (g_wm.mode == 1) {
        fb_fill_rect(sx - 4, py + 2, sw + 8, I3_BAR_H - 4, COL_BAR_BINDING_BG);
        fb_text_scaled(sx, ty, status, COL_BAR_BINDING_FG, sc);
    } else {
        fb_text_markup(sx, ty, status, COL_BAR_STATUS, sw + 8, sc);
    }
    /* tray ikonlari: durum metninin solunda, gercek istemci kayitlari */
    {
        int ti = 0;
        int tray_right = sx - 12;
        for (int i = 0; i < COMP_MAX_TRAY; i++) {
            struct comp_tray *tr = &g_trays[i];
            if (!tr->used) { tr->x = tr->y = tr->w = tr->h = 0; continue; }
            int tw = 16, th = I3_BAR_H - 8;
            int xx = tray_right - (ti + 1) * (tw + 3);
            int yy = py + 4;
            if (xx < tx + 20) { tr->x = tr->y = tr->w = tr->h = 0; continue; }
            tr->x = xx; tr->y = yy; tr->w = tw; tr->h = th;
            fb_fill_rect(xx, yy, tw, th, tr->color);
            fb_rect(xx, yy, tw, th, COL_BAR_SEP);
            char lb[2];
            lb[0] = tr->label[0] ? tr->label[0] : 'T'; lb[1] = 0;
            fb_text(xx + 4, yy + 4, lb, 0x00FFFFFFu);
            ti++;
        }
    }
    /* saat/status ile baslik arasinda ince ayirici */
    if (!g_wm.mode && sx > tx) fb_fill_rect(sx - 8, py + 5, 1, I3_BAR_H - 10, COL_BAR_SEP);
}

/* Launcher icindeki kucuk 3D kup: gpu64_draw_triangle rasterizer yolunu
 * normal masaustu ciziminde de kullanir (2D yuzeyler + 3D ucgen kompozit). */
static void cube_tri(int cx, int cy, int ax, int ay, int bx, int by, int dx, int dy, u32 c) {
    struct gpu64_vertex a, b, d;
    a.x = cx + ax; a.y = cy + ay; a.u = 0; a.v = 0; a.w = 65536; a.color = c;
    b.x = cx + bx; b.y = cy + by; b.u = 0; b.v = 0; b.w = 65536; b.color = c;
    d.x = cx + dx; d.y = cy + dy; d.u = 0; d.v = 0; d.w = 65536; d.color = c;
    gpu64_draw_triangle(0, &a, &b, &d, c, 255u, GPU64_FILTER_NEAREST);
}
static void draw_launcher_cube(int x, int y) {
    int cx = x + LAUNCH_W - 38, cy = y + 58;
    int s = 14;
    u32 ctop = 0x004C7899u, cleft = 0x00285577u, cright = 0x001C3A54u;
    int p0x = 0, p0y = -s, p1x = s, p1y = 0;
    int p2x = 0, p2y = s, p3x = -s, p3y = 0;
    /* ust yuz */
    cube_tri(cx, cy, p0x, p0y, p1x, p1y, p2x, p2y, ctop);
    cube_tri(cx, cy, p0x, p0y, p2x, p2y, p3x, p3y, ctop);
    /* sol yuz */
    cube_tri(cx, cy, p3x, p3y, p2x, p2y, p2x, p2y + s, cleft);
    cube_tri(cx, cy, p3x, p3y, p2x, p2y + s, p3x, p3y + s, cleft);
    /* sag yuz */
    cube_tri(cx, cy, p2x, p2y, p1x, p1y, p1x, p1y + s, cright);
    cube_tri(cx, cy, p2x, p2y, p1x, p1y + s, p2x, p2y + s, cright);
}

static void draw_launcher(void) {
    if (!g_launcher_open) return;
    int x = (g_w - LAUNCH_W) / 2, y = 40;
    fb_fill_rect(x, y, LAUNCH_W, LAUNCH_H, COL_LAUNCH_BG);
    fb_rect(x, y, LAUNCH_W, LAUNCH_H, COL_LAUNCH_BRD);
    fb_text(x + 10, y + 9, "i3 launcher: run (Enter)", COL_TEXT);
    draw_launcher_cube(x, y);
    const char *items[2] = { "TERMINAL  [wlterm64]", "DEMO      [wldemo64]" };
    for (int i = 0; i < 2; i++) {
        int iy = y + 28 + i * LAUNCH_ITEM_H;
        fb_fill_rect(x + 4, iy, LAUNCH_W - 8, LAUNCH_ITEM_H - 2,
                     i == g_launcher_sel ? COL_FOCUS : COL_BAR_ACT);
        fb_text(x + 12, iy + 6, items[i],
                i == g_launcher_sel ? COL_TEXT : COL_TEXT_DIM);
    }
}

static void comp_redraw(void) {
    u64 fts = perf_rdtsc();
    u64 render_t0 = fts;
    gpu64_begin_frame();
    if (g_perf_last_start && fts > g_perf_last_start) {
        u64 dtc = fts - g_perf_last_start;
        u64 dtu = dtc / (g_tsc_per_us ? g_tsc_per_us : 3000);
        if (dtu <= 100000ULL) {
            u32 us = (u32)dtu;
            if (us > g_perf_max_us) g_perf_max_us = us;
            if (us > 20000u) g_perf_slow++;
            u32 bucket = us / 1000u;
            if (bucket > 63u) bucket = 63u;
            g_perf_hist[bucket]++;
            g_perf_frames++;
        }
    }
    g_perf_last_start = fts;
    g_perf_last_frame_tick = (u64)u_getticks();
    int x0, y0, x1, y1;
    if (!g_dmg_valid) { x0 = 0; y0 = 0; x1 = g_w; y1 = g_h; }
    else { x0 = g_dmg_x0; y0 = g_dmg_y0; x1 = g_dmg_x1; y1 = g_dmg_y1; }
    if (x1 <= x0 || y1 <= y0) { x0 = 0; y0 = 0; x1 = g_w; y1 = g_h; }
    int cx0 = g_cursor_x, cy0 = g_cursor_y;
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx0 < x1 && cx0 + 7 > x0 && cy0 < y1 && cy0 + 11 > y0) {
        if (cx0 < x0) x0 = cx0;
        if (cy0 < y0) y0 = cy0;
        if (cx0 + 7 > x1) x1 = cx0 + 7;
        if (cy0 + 11 > y1) y1 = cy0 + 11;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > g_w) x1 = g_w;
        if (y1 > g_h) y1 = g_h;
    }
    g_clip_x0 = x0; g_clip_y0 = y0; g_clip_x1 = x1; g_clip_y1 = y1;
    gpu64_set_clip(x0, y0, x1, y1);
    fb_fill_rect(0, 0, g_w, g_h, COL_BG);
    /* tam ekran varsa yalniz onu ciz */
    int fs = -1;
    for (int i = 0; i < I3_MAX_CONS; i++) {
        struct i3_con *c = &g_wm.cons[i];
        if (c->used && c->win_id > 0 && c->fullscreen && c->visible) { fs = i; break; }
    }
    if (fs >= 0) {
        draw_leaf(&g_wm.cons[fs], 1);
    } else {
        int nout = i3_output_count(&g_wm);
        if (nout < 1) nout = 1;
        for (int oi = 0; oi < nout; oi++) {
            int ws = (nout == 1) ? g_wm.current_ws : i3_output_workspace(&g_wm, oi);
            if (ws < 0 || ws >= I3_MAX_WORKSPACES) continue;
            int wc = g_wm.workspaces[ws];
            int focused_con = (ws == i3_workspace_current(&g_wm)) ? i3_focused_con(&g_wm) : -1;
            draw_tree(wc, focused_con);
            /* floating pencereler z sirasiyla ustte */
            int fl[I3_MAX_CONS], fn = 0;
            for (int c = g_wm.cons[wc].first_child; c >= 0; c = g_wm.cons[c].next_sib) {
                if (!g_wm.cons[c].floating || g_wm.cons[c].win_id <= 0) continue;
                if (g_wm.cons[c].visible && fn < I3_MAX_CONS) fl[fn++] = c;
            }
            for (int i = 0; i < fn; i++)
                for (int j = i + 1; j < fn; j++)
                    if (g_wm.cons[fl[j]].z < g_wm.cons[fl[i]].z) {
                        int t = fl[i]; fl[i] = fl[j]; fl[j] = t;
                    }
            for (int i = 0; i < fn; i++)
                draw_leaf(&g_wm.cons[fl[i]], fl[i] == focused_con);
        }
        /* coklu cikista bolge ayiricilari */
        for (int oi = 1; oi < nout; oi++) {
            struct i3_rect orct;
            if (i3_output_rect(&g_wm, oi, &orct) == 0)
                fb_fill_rect(orct.x - 1, orct.y, 2, orct.h, COL_BAR_SEP);
        }
        draw_i3bar();
    }
    if (g_tile_drag_win > 0 && g_drag_target_win > 0) {
        struct i3_rect tr;
        if (i3_window_frame(&g_wm, g_drag_target_win, &tr, 0, 0, 0) == 0) {
            fb_rect(tr.x, tr.y, tr.w, tr.h, 0x00FFCC00u);
            fb_rect(tr.x + 1, tr.y + 1, tr.w - 2, tr.h - 2, 0x00FFCC00u);
        }
    }
    draw_launcher();
    if (g_cursor_x >= g_clip_x0 && g_cursor_x < g_clip_x1 &&
        g_cursor_y >= g_clip_y0 && g_cursor_y < g_clip_y1)
        cursor_draw();
    u64 ft0 = perf_rdtsc();
    (void)u_display_flush((u32)x0, (u32)y0, (u32)(x1 - x0), (u32)(y1 - y0));
    u64 ft1 = perf_rdtsc();
    u64 fdiv = g_tsc_per_us ? g_tsc_per_us : 3000;
    g_perf_flush_sum_us += (ft1 - ft0) / fdiv;
    g_perf_render_sum_us += (ft0 - render_t0) / fdiv;
    g_perf_flushes++;
    g_perf_activity = 1;
    {
        u64 nowc = perf_rdtsc();
        u64 interval = 16667ULL * (g_tsc_per_us ? g_tsc_per_us : 3000ULL);
        if (!g_perf_next_frame || nowc > g_perf_next_frame + interval)
            g_perf_next_frame = nowc + interval;
        else
            g_perf_next_frame += interval;
    }
    for (int i = 0; i < COMP_MAX_SURF; i++) {
        struct comp_surf *fs = &g_surfs[i];
        if (!fs->used || fs->conn <= 0 || !fs->frame_sync || fs->win_id <= 0) continue;
        struct wl64_msg fev;
        wl64_msg_clear(&fev);
        fev.object = fs->sid;
        fev.opcode = WL_EV_FRAME;
        fev.a = g_perf_flushes;
        (void)send_ev(fs->conn, &fev);
    }
    g_dmg_valid = 0;
    g_dirty = 0;
    g_cursor_dirty = 0;
}

static int send_ev(int conn, struct wl64_msg *m) {
    return wl64_send_msg(conn, m);
}

static void comp_emit_event(u32 bit, const char *json) {
    if (!json) return;
    int len = 0;
    while (json && json[len]) len++;
    if (len <= 0) return;
    u32 seq = ++g_event_seq;
    for (int i = 0; i < COMP_MAX_SUB; i++) {
        struct comp_sub *s = &g_subs[i];
        if (!s->used || !(s->mask & bit)) continue;
        int off = 0;
        int failed = 0;
        while (off < len) {
            int chunk = len - off;
            if (chunk > 32) chunk = 32;
            struct wl64_msg ev;
            wl64_msg_ev_i3_event(&ev, bit, seq, (u32)off, (u32)len,
                                 json + off, (u32)chunk);
            if (send_ev(s->conn, &ev) != 0) { failed = 1; break; }
            off += chunk;
        }
        if (failed) { s->used = 0; s->conn = 0; s->mask = 0; }
    }
}

static int comp_subscribe(int conn, u32 mask) {
    int free_i = -1;
    for (int i = 0; i < COMP_MAX_SUB; i++) {
        if (g_subs[i].used && g_subs[i].conn == conn) {
            if (mask == 0) { g_subs[i].used = 0; g_subs[i].conn = 0; g_subs[i].mask = 0; }
            else g_subs[i].mask = mask;
            return 1;
        }
        if (!g_subs[i].used && free_i < 0) free_i = i;
    }
    if (mask == 0) return 1;
    if (free_i < 0) return 0;
    g_subs[free_i].used = 1;
    g_subs[free_i].conn = conn;
    g_subs[free_i].mask = mask;
    return 1;
}

static void sync_client_sizes(void) {
    for (int i = 0; i < COMP_MAX_SURF; i++) {
        struct comp_surf *s = &g_surfs[i];
        if (!s->used || s->win_id <= 0) continue;
        struct i3_rect cr;
        if (i3_client_rect(&g_wm, s->win_id, &cr) != 0) continue;
        int cw = cr.w, ch = cr.h;
        if (cw < 32 || ch < 24 || cw > 1920 || ch > 1080) continue;
        if (s->conn <= 0) continue;
        if (s->w == cw && s->h == ch) continue;
        struct wl64_msg ev;
        wl64_msg_ev_configure(&ev, s->sid, (u32)cw, (u32)ch);
        send_ev(s->conn, &ev);
    }
}

static void spawn_app(int kind) {
    long r = u_gui_spawn(kind);
    if (r < 0) u_puts("[I3] spawn fail\n");
    else u_puts("[I3] spawn ok\n");
}

static void close_window_by_id(int win_id) {
    struct comp_surf *s = surf_by_win(win_id);
    damage_full();
    if (win_id > 0) comp_emit_window_event("close", win_id);
    if (s) {
        if (s->conn > 0) {
            struct wl64_msg ev;
            wl64_msg_ev_close(&ev, s->sid);
            send_ev(s->conn, &ev);
        }
        (void)u_shm_unmap(s->shm_id);
        if (s->conn < 0) (void)u_shm_destroy(s->shm_id);
        comp_zero(s, sizeof(*s));
    }
    (void)i3_close_window(&g_wm, win_id);
    g_sync_sizes = 1;
    g_dirty = 1;
    u_puts("[I3] window closed\n");
}

static int comp_output_index_by_con(int con) {
    for (int o = 0; o < i3_output_count(&g_wm); o++)
        if (i3_output_con(&g_wm, o) == con) return o;
    return -1;
}
static int comp_output_find(const char *name) {
    if (!name || !name[0]) return -1;
    int n = i3_output_count(&g_wm);
    for (int o = 0; o < n; o++) {
        const char *on = i3_output_name(&g_wm, o);
        int i = 0; while (name[i] && on[i] && name[i] == on[i]) i++;
        if (!name[i] && !on[i]) return o;
    }
    if (name[0] >= '0' && name[0] <= '9' && !name[1]) {
        int v = name[0] - '0';
        if (v >= 0 && v < n) return v;
    }
    return -1;
}
static void comp_apply_window_rules(int win_id) {
    if (!g_cfg || win_id <= 0) return;
    for (int i = 0; i < g_cfg->nrules; i++) {
        struct i3_rule *r = &g_cfg->rules[i];
        if (!r->used) continue;
        if (i3_criteria_match(&r->crit, &g_wm, win_id)) {
            u_puts("[I3] for_window match win=");
            u_print_dec((u64)win_id);
            u_puts("\n");
            (void)comp_run_cmd(&r->cmd);
        }
    }
    for (int i = 0; i < g_cfg->nassigns; i++) {
        struct i3_assignment *a = &g_cfg->assigns[i];
        if (!a->used) continue;
        if (i3_criteria_match(&a->crit, &g_wm, win_id)) {
            u_puts("[I3] assign win=");
            u_print_dec((u64)win_id);
            u_puts(" ws=");
            u_print_dec((u64)(a->workspace + 1));
            u_puts("\n");
            if (i3_window_workspace(&g_wm, win_id) != a->workspace) {
                (void)i3_focus_window(&g_wm, win_id);
                (void)i3_move_to_workspace(&g_wm, a->workspace);
            }
        }
    }
}

/* --- i3 config yukleme + komut calistirma (i3-msg IPC ve bindsym ortak) --- */
static int comp_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle) return 0;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j]) {
            char a = hay[i + j], b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (!a || a != b) break;
            j++;
        }
        if (!needle[j]) return 1;
    }
    return 0;
}
static int read_config_text(char *buf, int max) {
    if (!buf || max < 2) return 0;
    long fd = u_open("/etc/i3/config", O_RDONLY);
    if (fd < 0) return 0;
    int total = 0;
    while (total < max - 1) {
        long n = u_pread((int)fd, buf + total, (unsigned long)(max - 1 - total));
        if (n <= 0) break;
        total += (int)n;
    }
    (void)u_close((int)fd);
    buf[total] = 0;
    return total;
}
static const char *comp_read_include(void *ctx, const char *path, int *out_len) {
    (void)ctx;
    if (!path || !out_len || !g_inc_buf[0]) return 0;
    const char *base = path;
    for (int i = 0; path[i]; i++) if (path[i] == '/') base = path + i + 1;
    char full[80];
    int n = 0;
    if (path[0] == '/' && path[1] == 'e' && path[2] == 't' && path[3] == 'c') {
        while (path[n] && n < 79) { full[n] = path[n]; n++; }
    } else {
        const char *pre = "/etc/i3/conf.d/";
        int pi = 0;
        while (pre[pi] && n < 79) full[n++] = pre[pi++];
        int bi = 0;
        while (base[bi] && n < 79) full[n++] = base[bi++];
    }
    full[n] = 0;
    long fd = u_open(full, O_RDONLY);
    if (fd < 0) {
        const char *pre = "/etc/i3/conf.d/";
        n = 0;
        int pi = 0;
        while (pre[pi] && n < 79) full[n++] = pre[pi++];
        int bi = 0;
        while (base[bi] && n < 79) full[n++] = base[bi++];
        full[n] = 0;
        fd = u_open(full, O_RDONLY);
    }
    if (fd < 0) return 0;
    char *buf = g_inc_buf[g_inc_slot++ & 3];
    int total = 0;
    while (total < 16383) {
        long r = u_pread((int)fd, buf + total, (unsigned long)(16383 - total));
        if (r <= 0) break;
        total += (int)r;
    }
    (void)u_close((int)fd);
    buf[total] = 0;
    *out_len = total;
    return buf;
}
static int load_config(void) {
    int n = read_config_text(g_cfg_text, 65535);
    g_cfg_text_len = n;
    int nb = 0;
    int from_file = 0;
    g_inc_slot = 0;
    if (n > 0) {
        nb = i3_config_parse_ex(g_cfg_tmp, g_cfg_text, n, comp_read_include, 0);
        if (nb > 0) from_file = 1;
    }
    if (nb <= 0) {
        nb = i3_config_parse(g_cfg_tmp, i3_config_default_text(), -1);
    }
    if (nb <= 0) return -1;
    *g_cfg = *g_cfg_tmp;
    g_cfg_from_file = from_file;
    u_puts("[I3] config ");
    u_puts(from_file ? "file /etc/i3/config" : "default");
    u_puts(" bindings=");
    u_print_dec((u64)g_cfg->nbindings);
    u_puts(" rules=");
    u_print_dec((u64)g_cfg->nrules);
    u_puts(" assigns=");
    u_print_dec((u64)g_cfg->nassigns);
    u_puts(" includes=");
    u_print_dec((u64)g_cfg->include_files);
    u_puts(" lines=");
    u_print_dec((u64)g_cfg->lines);
    u_puts(" errors=");
    u_print_dec((u64)g_cfg->errors);
    u_puts("\n");
    return nb;
}
static void comp_reset_colors(void) {
    COL_BG = 0x001D1F21u;
    COL_FOCUS = 0x00285577u; COL_FOCUS_BG = 0x00285577u; COL_FOCUS_TEXT = 0x00FFFFFFu;
    COL_UNFOCUS = 0x00333333u; COL_UNFOCUS_BG = 0x00333333u; COL_UNFOCUS_TEXT = 0x00FFFFFFu;
    COL_URGENT = 0x00900000u; COL_URGENT_BG = 0x00900000u; COL_URGENT_TEXT = 0x00FFFFFFu;
    COL_TEXT = 0x00FFFFFFu; COL_TEXT_DIM = 0x00888888u;
    COL_BAR_BG = 0x00222222u; COL_BAR_ACT = 0x00333333u; COL_BAR_FOCUS = 0x00285577u;
    COL_BAR_FOCUS_BG = 0x00285577u; COL_BAR_FOCUS_FG = 0x00FFFFFFu;
    COL_BAR_ACTIVE_BG = 0x00333333u; COL_BAR_ACTIVE_FG = 0x00FFFFFFu;
    COL_BAR_INACTIVE_BG = 0x00222222u; COL_BAR_INACTIVE_FG = 0x00888888u;
    COL_BAR_URGENT_BG = 0x00900000u; COL_BAR_URGENT_FG = 0x00FFFFFFu;
    COL_BAR_BINDING_BG = 0x00900000u; COL_BAR_BINDING_FG = 0x00FFFFFFu;
    COL_BAR_STATUS = 0x00FFFFFFu; COL_BAR_SEP = 0x00666666u;
    COL_LAUNCH_BG = 0x00222222u; COL_LAUNCH_BRD = 0x004C7899u; COL_CURSOR = 0x00FFFFFFu;
}
static u32 comp_col_or(unsigned int v, u32 d) { return v == I3_COL_UNSET ? d : v; }
static void comp_apply_colors(void) {
    comp_reset_colors();
    if (!g_cfg) return;
    COL_FOCUS = comp_col_or(g_cfg->col_focus_border, COL_FOCUS);
    COL_FOCUS_BG = comp_col_or(g_cfg->col_focus_bg, COL_FOCUS_BG);
    COL_FOCUS_TEXT = comp_col_or(g_cfg->col_focus_text, COL_FOCUS_TEXT);
    COL_UNFOCUS = comp_col_or(g_cfg->col_unfocus_border, COL_UNFOCUS);
    COL_UNFOCUS_BG = comp_col_or(g_cfg->col_unfocus_bg, COL_UNFOCUS_BG);
    COL_UNFOCUS_TEXT = comp_col_or(g_cfg->col_unfocus_text, COL_UNFOCUS_TEXT);
    COL_URGENT = comp_col_or(g_cfg->col_urgent_border, COL_URGENT);
    COL_URGENT_BG = comp_col_or(g_cfg->col_urgent_bg, COL_URGENT_BG);
    COL_URGENT_TEXT = comp_col_or(g_cfg->col_urgent_text, COL_URGENT_TEXT);
    COL_BG = comp_col_or(g_cfg->col_client_bg, COL_BG);
    COL_BAR_BG = comp_col_or(g_cfg->col_bar_bg, COL_BAR_BG);
    COL_BAR_STATUS = comp_col_or(g_cfg->col_bar_status, COL_BAR_STATUS);
    COL_BAR_SEP = comp_col_or(g_cfg->col_bar_sep, COL_BAR_SEP);
    COL_BAR_FOCUS_BG = comp_col_or(g_cfg->col_bar_focus_bg, COL_BAR_FOCUS_BG);
    COL_BAR_FOCUS_FG = comp_col_or(g_cfg->col_bar_focus_fg, COL_BAR_FOCUS_FG);
    COL_BAR_ACTIVE_BG = comp_col_or(g_cfg->col_bar_active_bg, COL_BAR_ACTIVE_BG);
    COL_BAR_ACTIVE_FG = comp_col_or(g_cfg->col_bar_active_fg, COL_BAR_ACTIVE_FG);
    COL_BAR_INACTIVE_BG = comp_col_or(g_cfg->col_bar_inactive_bg, COL_BAR_INACTIVE_BG);
    COL_BAR_INACTIVE_FG = comp_col_or(g_cfg->col_bar_inactive_fg, COL_BAR_INACTIVE_FG);
    COL_BAR_URGENT_BG = comp_col_or(g_cfg->col_bar_urgent_bg, COL_BAR_URGENT_BG);
    COL_BAR_URGENT_FG = comp_col_or(g_cfg->col_bar_urgent_fg, COL_BAR_URGENT_FG);
    COL_BAR_BINDING_BG = comp_col_or(g_cfg->col_bar_binding_bg, COL_BAR_BINDING_BG);
    COL_BAR_BINDING_FG = comp_col_or(g_cfg->col_bar_binding_fg, COL_BAR_BINDING_FG);
    g_text_scale = (g_cfg->font_size >= 14) ? 2 : 1;
}
static void comp_update_status(void) {
    if (g_status_external) return;
    const char *sc = g_cfg ? g_cfg->status_command : "";
    char out[128];
    int oi = 0;
    if (!sc[0]) {
        for (int i = 0; g_clock_str[i] && oi < 127; i++) out[oi++] = g_clock_str[i];
    } else if (comp_contains_ci(sc, "echo") || comp_contains_ci(sc, "printf")) {
        const char *p = sc;
        while (*p && *p != ' ') p++;
        p = p + (*p ? 1 : 0);
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '"') {
            p++;
            while (*p && *p != '"' && oi < 127) out[oi++] = *p++;
        } else {
            while (*p && oi < 127) out[oi++] = *p++;
        }
    } else {
        for (int i = 0; g_clock_str[i] && oi < 127; i++) out[oi++] = g_clock_str[i];
    }
    out[oi] = 0;
    for (int i = 0; i <= oi && i < (int)sizeof(g_status_text); i++) g_status_text[i] = out[i];
}
static int comp_streq(const char *a, const char *b) {
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == 0 && *b == 0;
}
static void comp_status_stop(void) {
    if (g_status_pid > 0) (void)u_kill(g_status_pid, SIGKILL);
    if (g_status_master >= 0) (void)u_close(g_status_master);
    g_status_master = -1; g_status_pid = -1;
    g_status_external = 0; g_status_dynamic = 0; g_status_next = 0;
}
static void comp_status_start(void) {
    comp_status_stop();
    const char *sc = g_cfg ? g_cfg->status_command : "";
    if (!sc[0] || comp_streq(sc, "clock") || comp_streq(sc, "date")) {
        /* saat yerlesik RTC'den calisir; harici surec yalnizca gercek komut icin */
        if (comp_streq(sc, "clock")) { comp_update_status(); return; }
    }
    if (!sc[0]) { comp_update_status(); return; }
    int master = (int)u_open("/dev/ptmx", O_RDWR | O_NONBLOCK);
    if (master < 0) { comp_update_status(); return; }
    u32 ptn = 0;
    if (u_ioctl(master, TIOCGPTN, &ptn) != 0 || ptn >= 4) { (void)u_close(master); comp_update_status(); return; }
    struct termios_min t;
    comp_zero(&t, sizeof(t));
    t.lflag = 2u; /* ICANON, echo kapali */
    (void)u_ioctl(master, TCSETS, &t);
    char spath[24];
    spath[0]='/'; spath[1]='d'; spath[2]='e'; spath[3]='v'; spath[4]='/';
    spath[5]='p'; spath[6]='t'; spath[7]='s'; spath[8]='/';
    spath[9] = (char)('0' + (int)ptn); spath[10] = 0;
    int slave = (int)u_open(spath, O_RDWR | O_NONBLOCK);
    if (slave < 0) { (void)u_close(master); comp_update_status(); return; }
    char args[180];
    int ai = 0; args[ai++]='-'; args[ai++]='c'; args[ai++]=' ';
    for (int i = 0; sc[i] && ai < 179; i++) args[ai++] = sc[i];
    args[ai] = 0;
    long pid = u_spawn_pty("wsh64", args, slave);
    (void)u_close(slave);
    if (pid < 0) { (void)u_close(master); comp_update_status(); return; }
    g_status_master = master; g_status_pid = pid; g_status_external = 1;
    g_status_dynamic = comp_contains_ci(sc, "date") || comp_contains_ci(sc, "clock") ||
                       comp_contains_ci(sc, "i3status");
    g_status_next = 0;
    u_puts("[I3] status proc pid="); u_print_dec((u64)pid);
    u_puts(" cmd="); u_puts(sc); u_puts("\n");
}
static void comp_status_poll(void) {
    if (g_status_master >= 0) {
        char buf[128];
        long n = u_read_fd(g_status_master, buf, sizeof(buf) - 1);
        if (n > 0) {
            int len = 0;
            while (len < 127 && g_status_text[len]) len++;
            for (long i = 0; i < n && len < 127; i++) {
                char c = buf[i];
                if (c == '\r' || c == '\n') continue;
                g_status_text[len++] = c;
            }
            g_status_text[len] = 0;
            damage_bar(); g_dirty = 1;
        }
    }
    if (g_status_pid > 0) {
        int st = 0;
        long r = u_waitpid(g_status_pid, &st, WNOHANG);
        if (r == g_status_pid) {
            if (g_status_master >= 0) { (void)u_close(g_status_master); g_status_master = -1; }
            g_status_pid = -1;
            if (g_status_dynamic) g_status_next = u_getticks() + 2000;
            else if (!g_status_text[0]) { g_status_external = 0; comp_update_status(); }
        }
    } else if (g_status_external && g_status_dynamic && g_status_next &&
               (u64)u_getticks() >= g_status_next) {
        comp_status_start();
    }
}
static void apply_config(int initial) {
    (void)initial;
    while (i3_output_count(&g_wm) < g_cfg->virtual_outputs)
        (void)i3_add_output(&g_wm, 0);
    i3_set_bar(&g_wm, I3_BAR_H, g_cfg->bar_position);
    i3_set_gaps(&g_wm, g_cfg->gaps_inner, g_cfg->gaps_outer);
    i3_apply_workspace_layout(&g_wm, g_cfg->workspace_layout);
    comp_apply_colors();
    (void)u_set_keymap(g_cfg->keyboard_layout);
    comp_status_start();
    g_sync_sizes = 1;
    damage_full();
    g_dirty = 1;
}
static void comp_mark_full(void) {
    damage_full();
    g_sync_sizes = 1;
    g_dirty = 1;
}
static int comp_run_cmd(const struct i3_cmd *cmd) {
    if (!cmd) return 0;
    int ok = 1;
    int old_ws = i3_workspace_current(&g_wm);
    if (cmd->has_crit) {
        int found = -1;
        for (int i = 0; i < I3_MAX_CONS; i++) {
            if (!g_wm.cons[i].used || g_wm.cons[i].win_id <= 0) continue;
            if (i3_criteria_match(&cmd->crit, &g_wm, g_wm.cons[i].win_id)) {
                found = g_wm.cons[i].win_id;
                break;
            }
        }
        if (found <= 0) return 0;
        (void)i3_focus_window(&g_wm, found);
        if (cmd->type == I3_CMD_FOCUS_MATCH) {
            comp_mark_full();
            comp_emit_window_event("focus", found);
            return 1;
        }
    }
    switch (cmd->type) {
    case I3_CMD_EXEC:
        if (comp_contains_ci(cmd->text, "launcher")) {
            damage_launcher();
            g_launcher_open = !g_launcher_open;
            g_launcher_sel = 0;
            g_dirty = 1;
        } else {
            long r = u_gui_exec(cmd->text);
            if (r < 0) {
                u_puts("[I3] exec fail: ");
                u_puts(cmd->text);
                u_puts("\n");
                ok = 0;
            } else {
                u_puts("[I3] exec: ");
                u_puts(cmd->text);
                u_puts("\n");
            }
        }
        break;
    case I3_CMD_KILL: {
        int fw = i3_focused_window(&g_wm);
        if (fw > 0) close_window_by_id(fw);
        else ok = 0;
        break;
    }
    case I3_CMD_FULLSCREEN: {
        int fc = i3_focused_con(&g_wm);
        if (fc >= 0 && g_wm.cons[fc].win_id > 0) {
            int before = g_wm.cons[fc].fullscreen;
            int want = (cmd->arg == 0) ? !before : (cmd->arg == 1);
            if (before != want) (void)i3_toggle_fullscreen(&g_wm);
            comp_mark_full();
            if (before != want) comp_emit_window_event("fullscreen", g_wm.cons[fc].win_id);
        } else ok = 0;
        break;
    }
    case I3_CMD_FLOATING: {
        int fc = i3_focused_con(&g_wm);
        if (fc >= 0 && g_wm.cons[fc].win_id > 0) {
            int wid = g_wm.cons[fc].win_id;
            int before = g_wm.cons[fc].floating;
            int want = (cmd->arg == 0) ? !before : (cmd->arg == 1);
            if (before != want) (void)i3_toggle_floating(&g_wm);
            comp_mark_full();
            if (before != want) comp_emit_window_event("floating", wid);
        } else ok = 0;
        break;
    }
    case I3_CMD_FOCUS_DIR:
        ok = i3_focus_direction(&g_wm, cmd->arg) == 0;
        if (ok) { comp_mark_full(); comp_emit_window_event("focus", i3_focused_window(&g_wm)); }
        break;
    case I3_CMD_FOCUS_PARENT:
        ok = i3_focus_parent(&g_wm) == 0;
        if (ok) { comp_mark_full(); comp_emit_window_event("focus", i3_focused_window(&g_wm)); }
        break;
    case I3_CMD_FOCUS_MODE:
        ok = i3_focus_mode_toggle(&g_wm) == 0;
        if (ok) { comp_mark_full(); comp_emit_window_event("focus", i3_focused_window(&g_wm)); }
        break;
    case I3_CMD_FOCUS_MARK: {
        int wid = i3_find_mark(&g_wm, cmd->text);
        if (wid > 0 && i3_focus_window(&g_wm, wid) == 0) {
            comp_mark_full();
            comp_emit_window_event("focus", wid);
        } else ok = 0;
        break;
    }
    case I3_CMD_FOCUS_MATCH:
        ok = cmd->has_crit ? 1 : 0;
        break;
    case I3_CMD_MOVE_DIR:
        ok = i3_move_direction(&g_wm, cmd->arg) == 0;
        if (ok) { comp_mark_full(); comp_emit_window_event("move", i3_focused_window(&g_wm)); }
        break;
    case I3_CMD_SPLIT:
        ok = i3_split(&g_wm, cmd->arg) == 0;
        break;
    case I3_CMD_LAYOUT:
        if (cmd->arg == -1) ok = i3_layout_toggle(&g_wm) == 0;
        else ok = i3_set_layout(&g_wm, cmd->arg) == 0;
        if (ok) comp_mark_full();
        break;
    case I3_CMD_RESIZE:
        ok = i3_resize(&g_wm, cmd->arg, cmd->arg2) == 0;
        if (ok) comp_mark_full();
        break;
    case I3_CMD_WORKSPACE:
        ok = i3_workspace_switch(&g_wm, cmd->arg) == 0;
        if (ok) {
            comp_mark_full();
            if (old_ws != cmd->arg) comp_emit_workspace_event("focus", old_ws, cmd->arg);
            comp_emit_window_event("focus", i3_focused_window(&g_wm));
        }
        break;
    case I3_CMD_MOVE_WORKSPACE: {
        int fw = i3_focused_window(&g_wm);
        ok = i3_move_to_workspace(&g_wm, cmd->arg) == 0;
        if (ok) {
            comp_mark_full();
            if (fw > 0) comp_emit_window_event("move", fw);
            comp_emit_workspace_event("focus", old_ws, old_ws);
        }
        break;
    }
    case I3_CMD_RELOAD:
    case I3_CMD_RESTART: {
        int nb = load_config();
        if (nb > 0) {
            apply_config(0);
            u_puts(cmd->type == I3_CMD_RESTART ? "[I3] config restarted\n"
                                               : "[I3] config reloaded\n");
            {
                int eo = 0;
                g_evbuf[0] = 0;
                reply_append(g_evbuf, &eo, (int)sizeof(g_evbuf),
                             cmd->type == I3_CMD_RESTART
                                 ? "{\"change\":\"restart\"}\n"
                                 : "{\"change\":\"unspecified\"}\n");
                comp_emit_event(cmd->type == I3_CMD_RESTART ? I3_EVT_SHUTDOWN
                                                            : I3_EVT_OUTPUT,
                                g_evbuf);
            }
        } else ok = 0;
        break;
    }
    case I3_CMD_MODE:
        g_wm.mode = cmd->arg ? 1 : 0;
        damage_bar();
        g_dirty = 1;
        comp_emit_mode_event();
        break;
    case I3_CMD_GAPS:
        if (cmd->arg == 0) g_cfg->gaps_inner = cmd->arg2;
        else g_cfg->gaps_outer = cmd->arg2;
        i3_set_gaps(&g_wm, g_cfg->gaps_inner, g_cfg->gaps_outer);
        comp_mark_full();
        break;
    case I3_CMD_MARK: {
        int fw = i3_focused_window(&g_wm);
        if (fw > 0 && i3_set_mark(&g_wm, fw, cmd->text) == 0) comp_emit_window_event("mark", fw);
        else ok = 0;
        break;
    }
    case I3_CMD_UNMARK: {
        int fw = i3_focused_window(&g_wm);
        ok = i3_unmark(&g_wm, cmd->text) == 0;
        if (ok && fw > 0) comp_emit_window_event("mark", fw);
        break;
    }
    case I3_CMD_SCRATCHPAD:
        ok = i3_scratchpad_show(&g_wm) == 0;
        if (ok) { comp_mark_full(); comp_emit_window_event("focus", i3_focused_window(&g_wm)); }
        break;
    case I3_CMD_MOVE_SCRATCHPAD: {
        int fw = i3_focused_window(&g_wm);
        ok = i3_move_to_scratchpad(&g_wm) == 0;
        if (ok) { comp_mark_full(); if (fw > 0) comp_emit_window_event("move", fw); }
        break;
    }
    case I3_CMD_CREATE_OUTPUT: {
        int idx = i3_add_output(&g_wm, cmd->text);
        if (idx >= 0) {
            u_puts("[I3] create_output "); u_puts(i3_output_name(&g_wm, idx));
            u_puts(" idx="); u_print_dec((u64)idx); u_puts("\n");
            comp_mark_full();
        } else ok = 0;
        break;
    }
    case I3_CMD_FOCUS_OUTPUT: {
        int idx = comp_output_find(cmd->text);
        int old_ws = i3_workspace_current(&g_wm);
        if (idx >= 0 && i3_focus_output(&g_wm, idx) == 0) {
            u_puts("[I3] focus output "); u_puts(i3_output_name(&g_wm, idx));
            u_puts("\n");
            comp_mark_full();
            comp_emit_workspace_event("focus", old_ws, i3_workspace_current(&g_wm));
        } else ok = 0;
        break;
    }
    case I3_CMD_MOVE_WORKSPACE_TO_OUTPUT: {
        int idx = comp_output_find(cmd->text);
        int old_ws = i3_workspace_current(&g_wm);
        if (idx >= 0 && i3_move_workspace_to_output(&g_wm, idx) == 0) {
            u_puts("[I3] move workspace to output "); u_puts(i3_output_name(&g_wm, idx));
            u_puts("\n");
            comp_mark_full();
            comp_emit_workspace_event("move", old_ws, i3_workspace_current(&g_wm));
        } else ok = 0;
        break;
    }
    case I3_CMD_SUBSCRIBE:
        break;
    case I3_CMD_KEYBOARD_LAYOUT:
        (void)u_set_keymap(cmd->arg);
        u_puts("[I3] keyboard layout ");
        u_puts(cmd->arg ? "tr" : "us");
        u_puts("\n");
        break;
    case I3_CMD_GET_VERSION:
    case I3_CMD_GET_WORKSPACES:
    case I3_CMD_GET_TREE:
    case I3_CMD_GET_FOCUSED:
    case I3_CMD_GET_MARKS:
    case I3_CMD_GET_OUTPUTS:
    case I3_CMD_GET_CONFIG:
    case I3_CMD_GET_BINDING_STATE:
    case I3_CMD_GET_BAR_CONFIG:
        break;
    default:
        ok = 0;
        break;
    }
    return ok;
}

static int reply_append(char *b, int *o, int max, const char *s) {
    if (!s) return 0;
    while (*s && *o < max - 1) b[(*o)++] = *s++;
    b[*o] = 0;
    return *o;
}
static int reply_append_int(char *b, int *o, int max, int v) {
    char t[16];
    int n = 0, neg = 0;
    unsigned int u;
    if (v < 0) { neg = 1; u = (unsigned int)(-v); } else u = (unsigned int)v;
    if (u == 0) t[n++] = '0';
    while (u && n < 15) { t[n++] = (char)('0' + (u % 10u)); u /= 10u; }
    if (neg && *o < max - 1) b[(*o)++] = '-';
    while (n > 0 && *o < max - 1) b[(*o)++] = t[--n];
    b[*o] = 0;
    return *o;
}
static int reply_append_json_str(char *b, int *o, int max, const char *s) {
    if (*o < max - 1) b[(*o)++] = '"';
    if (s) {
        while (*s && *o < max - 2) {
            if (*s == '"' || *s == '\\') {
                if (*o < max - 3) { b[(*o)++] = '\\'; b[(*o)++] = *s; }
            } else if ((unsigned char)*s >= 32) {
                b[(*o)++] = *s;
            }
            s++;
        }
    }
    if (*o < max - 1) b[(*o)++] = '"';
    b[*o] = 0;
    return *o;
}
static int reply_append_ratio(char *b, int *o, int max, int percent) {
    if (percent < 0) percent = 0;
    if (percent >= 100) { reply_append(b, o, max, "1.0"); return *o; }
    reply_append(b, o, max, "0.");
    char d[3]; d[0] = (char)('0' + (percent / 10)); d[1] = (char)('0' + (percent % 10)); d[2] = 0;
    reply_append(b, o, max, d);
    return *o;
}
static void reply_append_rect(char *b, int *o, int max, int x, int y, int w, int h) {
    reply_append(b, o, max, "{\"x\":");
    reply_append_int(b, o, max, x);
    reply_append(b, o, max, ",\"y\":");
    reply_append_int(b, o, max, y);
    reply_append(b, o, max, ",\"width\":");
    reply_append_int(b, o, max, w);
    reply_append(b, o, max, ",\"height\":");
    reply_append_int(b, o, max, h);
    reply_append(b, o, max, "}");
}
static void comp_ws_name(int ws, char *nm) {
    if (ws == 9) { nm[0] = '1'; nm[1] = '0'; nm[2] = 0; }
    else { nm[0] = (char)('1' + ws); nm[1] = 0; }
}
static void append_ws_json(char *b, int *o, int max, int ws) {
    char nm[4]; comp_ws_name(ws, nm);
    int cur = i3_workspace_current(&g_wm);
    struct i3_rect r = g_wm.cons[g_wm.workspaces[ws]].rect;
    reply_append(b, o, max, "{\"num\":");
    reply_append_int(b, o, max, ws + 1);
    reply_append(b, o, max, ",\"name\":");
    reply_append_json_str(b, o, max, nm);
    int vis = 0;
    for (int o = 0; o < i3_output_count(&g_wm); o++)
        if (i3_output_workspace(&g_wm, o) == ws) vis = 1;
    int wout = i3_workspace_output(&g_wm, ws);
    const char *oname = (wout >= 0) ? i3_output_name(&g_wm, wout) : "charOS-0";
    reply_append(b, o, max, ",\"visible\":");
    reply_append(b, o, max, vis ? "true" : "false");
    reply_append(b, o, max, ",\"focused\":");
    reply_append(b, o, max, (ws == cur) ? "true" : "false");
    reply_append(b, o, max, ",\"urgent\":false,\"rect\":");
    reply_append_rect(b, o, max, r.x, r.y, r.w, r.h);
    reply_append(b, o, max, ",\"output\":");
    reply_append_json_str(b, o, max, oname);
    reply_append(b, o, max, "}");
}
static const char *comp_layout_name(int layout) {
    switch (layout) {
    case I3_L_SPLITV: return "splitv";
    case I3_L_SPLITH: return "splith";
    case I3_L_STACKED: return "stacked";
    case I3_L_TABBED: return "tabbed";
    case I3_L_OUTPUT: return "output";
    case I3_L_DOCKAREA: return "dockarea";
    default: return "splith";
    }
}
static const char *comp_orientation_name(int layout) {
    if (layout == I3_L_SPLITV) return "vertical";
    if (layout == I3_L_SPLITH || layout == I3_L_TABBED || layout == I3_L_STACKED)
        return "horizontal";
    return "none";
}
static void append_con_json(char *b, int *o, int max, int idx) {
    if (!b || !o || idx < 0 || idx >= I3_MAX_CONS || !g_wm.cons[idx].used) return;
    if (*o >= max - 256) return;
    struct i3_con *c = &g_wm.cons[idx];
    const char *type = "con";
    int out_idx = comp_output_index_by_con(idx);
    if (idx == g_wm.root) type = "root";
    else if (c->type == I3_CT_OUTPUT || out_idx >= 0) type = "output";
    else if (c->type == I3_CT_WORKSPACE) type = "workspace";
    else if (c->win_id <= 0) type = "con";
    reply_append(b, o, max, "{\"id\":");
    reply_append_int(b, o, max, idx + 1);
    reply_append(b, o, max, ",\"type\":");
    reply_append_json_str(b, o, max, type);
    reply_append(b, o, max, ",\"orientation\":");
    reply_append_json_str(b, o, max, comp_orientation_name(c->layout));
    reply_append(b, o, max, ",\"layout\":");
    reply_append_json_str(b, o, max, comp_layout_name(c->layout));
    reply_append(b, o, max, ",\"name\":");
    if (c->win_id > 0) {
        reply_append_json_str(b, o, max, c->title);
    } else if (c->type == I3_CT_WORKSPACE) {
        int ws = idx - g_wm.workspaces[0];
        if (ws < 0 || ws >= I3_MAX_WORKSPACES) {
            for (int i = 0; i < I3_MAX_WORKSPACES; i++)
                if (g_wm.workspaces[i] == idx) { ws = i; break; }
        }
        char nm[4]; comp_ws_name(ws, nm);
        reply_append_json_str(b, o, max, nm);
    } else if (out_idx >= 0) {
        reply_append_json_str(b, o, max, i3_output_name(&g_wm, out_idx));
    } else if (idx == g_wm.root) {
        reply_append_json_str(b, o, max, "__i3");
    } else {
        reply_append_json_str(b, o, max, "");
    }
    reply_append(b, o, max, ",\"percent\":");
    reply_append_ratio(b, o, max, c->percent);
    reply_append(b, o, max, ",\"rect\":");
    reply_append_rect(b, o, max, c->rect.x, c->rect.y, c->rect.w, c->rect.h);
    reply_append(b, o, max, ",\"window\":");
    if (c->win_id > 0) reply_append_int(b, o, max, c->win_id);
    else reply_append(b, o, max, "null");
    reply_append(b, o, max, ",\"focused\":");
    reply_append(b, o, max, (idx == g_wm.focused) ? "true" : "false");
    reply_append(b, o, max, ",\"urgent\":false,\"floating\":");
    if (c->win_id > 0) reply_append(b, o, max, c->floating ? "\"user_on\"" : "\"user_off\"");
    else reply_append(b, o, max, "\"auto_off\"");
    reply_append(b, o, max, ",\"scratchpad\":");
    reply_append(b, o, max, c->scratchpad ? "true" : "false");
    reply_append(b, o, max, ",\"marks\":[");
    if (c->mark[0]) reply_append_json_str(b, o, max, c->mark);
    reply_append(b, o, max, "],\"nodes\":[");
    int first = 1;
    for (int ch = c->first_child; ch >= 0; ch = g_wm.cons[ch].next_sib) {
        if (g_wm.cons[ch].floating) continue;
        if (!first) reply_append(b, o, max, ",");
        first = 0;
        append_con_json(b, o, max, ch);
        if (*o >= max - 256) break;
    }
    reply_append(b, o, max, "],\"floating_nodes\":[");
    first = 1;
    for (int ch = c->first_child; ch >= 0; ch = g_wm.cons[ch].next_sib) {
        if (!g_wm.cons[ch].floating) continue;
        if (!first) reply_append(b, o, max, ",");
        first = 0;
        append_con_json(b, o, max, ch);
        if (*o >= max - 256) break;
    }
    reply_append(b, o, max, "],\"focus\":[");
    if (c->focused_child >= 0) reply_append_int(b, o, max, c->focused_child + 1);
    reply_append(b, o, max, "]}");
}

static int format_query_reply(const struct i3_cmd *cmd, char *b, int max) {
    int o = 0;
    b[0] = 0;
    if (cmd->type == I3_CMD_GET_VERSION) {
        reply_append(b, &o, max, "{\"major\":4,\"minor\":25,\"patch\":0,"
                    "\"human_readable\":\"4.25-charOS (wl64)\","
                    "\"loaded_config_file_name\":\"/etc/i3/config\"}\n");
        return o;
    }
    if (cmd->type == I3_CMD_GET_WORKSPACES) {
        reply_append(b, &o, max, "[");
        int first = 1;
        int cur = i3_workspace_current(&g_wm);
        for (int i = 0; i < I3_MAX_WORKSPACES; i++) {
            if (!i3_workspace_used(&g_wm, i) && i != cur) continue;
            if (!first) reply_append(b, &o, max, ",");
            first = 0;
            append_ws_json(b, &o, max, i);
        }
        reply_append(b, &o, max, "]\n");
        return o;
    }
    if (cmd->type == I3_CMD_GET_TREE) {
        append_con_json(b, &o, max, g_wm.root);
        reply_append(b, &o, max, "\n");
        return o;
    }
    if (cmd->type == I3_CMD_GET_FOCUSED) {
        int fw = i3_focused_window(&g_wm);
        int fc = i3_find_window(&g_wm, fw);
        if (fw <= 0 || fc < 0) {
            reply_append(b, &o, max, "{\"focused\":null}\n");
        } else {
            reply_append(b, &o, max, "{\"focused\":");
            append_con_json(b, &o, max, fc);
            reply_append(b, &o, max, "}\n");
        }
        return o;
    }
    if (cmd->type == I3_CMD_GET_MARKS) {
        reply_append(b, &o, max, "[");
        int first = 1;
        for (int i = 0; i < I3_MAX_CONS; i++) {
            if (!g_wm.cons[i].used || g_wm.cons[i].win_id <= 0 ||
                !g_wm.cons[i].mark[0]) continue;
            if (!first) reply_append(b, &o, max, ",");
            first = 0;
            reply_append_json_str(b, &o, max, g_wm.cons[i].mark);
        }
        reply_append(b, &o, max, "]\n");
        return o;
    }
    if (cmd->type == I3_CMD_GET_OUTPUTS) {
        reply_append(b, &o, max, "[");
        int nout = i3_output_count(&g_wm);
        for (int oi = 0; oi < nout; oi++) {
            if (oi) reply_append(b, &o, max, ",");
            struct i3_rect orct;
            if (i3_output_rect(&g_wm, oi, &orct) != 0) orct = (struct i3_rect){0, 0, g_w, g_h};
            reply_append(b, &o, max, "{\"name\":");
            reply_append_json_str(b, &o, max, i3_output_name(&g_wm, oi));
            reply_append(b, &o, max, ",\"active\":true,\"primary\":");
            reply_append(b, &o, max, oi == 0 ? "true" : "false");
            reply_append(b, &o, max, ",\"rect\":");
            reply_append_rect(b, &o, max, orct.x, orct.y, orct.w, orct.h);
            reply_append(b, &o, max, ",\"current_workspace\":");
            char nm[4]; comp_ws_name(i3_output_workspace(&g_wm, oi), nm);
            reply_append_json_str(b, &o, max, nm);
            reply_append(b, &o, max, "}");
        }
        reply_append(b, &o, max, "]\n");
        return o;
    }
    if (cmd->type == I3_CMD_GET_CONFIG) {
        const char *txt = (g_cfg_text_len > 0) ? g_cfg_text : i3_config_default_text();
        reply_append(b, &o, max, "{\"config\":");
        reply_append_json_str(b, &o, max, txt);
        reply_append(b, &o, max, "}\n");
        return o;
    }
    if (cmd->type == I3_CMD_GET_BINDING_STATE) {
        reply_append(b, &o, max, "{\"name\":");
        reply_append_json_str(b, &o, max, g_wm.mode == 1 ? "resize" : "default");
        reply_append(b, &o, max, "}\n");
        return o;
    }
    if (cmd->type == I3_CMD_GET_BAR_CONFIG) {
        reply_append(b, &o, max, "{\"id\":\"bar-0\",\"mode\":\"dock\",\"position\":");
        reply_append_json_str(b, &o, max, g_cfg->bar_position ? "top" : "bottom");
        reply_append(b, &o, max, ",\"status_command\":");
        reply_append_json_str(b, &o, max, g_cfg->status_command[0] ? g_cfg->status_command : "clock");
        reply_append(b, &o, max, ",\"font\":");
        reply_append_json_str(b, &o, max, g_cfg->bar_font[0] ? g_cfg->bar_font : "8x8");
        reply_append(b, &o, max, "}\n");
        return o;
    }
    return 0;
}

/* --- i3 event JSON + yayin --- */
static void comp_emit_workspace_event(const char *change, int old_ws, int new_ws) {
    int o = 0;
    g_evbuf[0] = 0;
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "{\"change\":");
    reply_append_json_str(g_evbuf, &o, (int)sizeof(g_evbuf), change);
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ",\"current\":");
    if (new_ws >= 0 && new_ws < I3_MAX_WORKSPACES) append_ws_json(g_evbuf, &o, (int)sizeof(g_evbuf), new_ws);
    else reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "null");
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ",\"old\":");
    if (old_ws >= 0 && old_ws < I3_MAX_WORKSPACES) append_ws_json(g_evbuf, &o, (int)sizeof(g_evbuf), old_ws);
    else reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "null");
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "}\n");
    comp_emit_event(I3_EVT_WORKSPACE, g_evbuf);
}
static void comp_emit_window_event(const char *change, int win_id) {
    int o = 0;
    g_evbuf[0] = 0;
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "{\"change\":");
    reply_append_json_str(g_evbuf, &o, (int)sizeof(g_evbuf), change);
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ",\"container\":");
    int leaf = i3_find_window(&g_wm, win_id);
    if (leaf >= 0) append_con_json(g_evbuf, &o, (int)sizeof(g_evbuf), leaf);
    else reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "null");
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "}\n");
    comp_emit_event(I3_EVT_WINDOW, g_evbuf);
}
static void comp_emit_mode_event(void) {
    int o = 0;
    g_evbuf[0] = 0;
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "{\"change\":");
    reply_append_json_str(g_evbuf, &o, (int)sizeof(g_evbuf), g_wm.mode == 1 ? "resize" : "default");
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ",\"pango_markup\":false}\n");
    comp_emit_event(I3_EVT_MODE, g_evbuf);
}
static void comp_emit_binding_event(const struct i3_cmd *cmd, u32 code, int mods) {
    if (!cmd) return;
    int o = 0;
    g_evbuf[0] = 0;
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "{\"change\":\"run\",\"binding\":{\"command\":");
    reply_append_json_str(g_evbuf, &o, (int)sizeof(g_evbuf), i3_cmd_name(cmd->type));
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ",\"event_state_mask\":[");
    int first = 1;
    if (mods & I3_MOD_SUPER) { reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "\"Mod4\""); first = 0; }
    if (mods & I3_MOD_SHIFT) { if (!first) reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ","); reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "\"Shift\""); first = 0; }
    if (mods & I3_MOD_CTRL) { if (!first) reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ","); reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "\"Control\""); first = 0; }
    if (mods & I3_MOD_ALT) { if (!first) reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ","); reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "\"Mod1\""); first = 0; }
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), "],\"input_code\":");
    reply_append_int(g_evbuf, &o, (int)sizeof(g_evbuf), (int)code);
    reply_append(g_evbuf, &o, (int)sizeof(g_evbuf), ",\"symbol\":null,\"input_type\":\"keyboard\"}}\n");
    comp_emit_event(I3_EVT_BINDING, g_evbuf);
}

static void send_i3_reply(int conn, u32 seq, const char *reply, int len) {
    if (len < 0) len = 0;
    if (len == 0) {
        struct wl64_msg ev;
        wl64_msg_ev_i3_reply(&ev, seq, 0, 0, 0, 0);
        send_ev(conn, &ev);
        return;
    }
    int off = 0;
    while (off < len) {
        int chunk = len - off;
        if (chunk > 32) chunk = 32;
        struct wl64_msg ev;
        wl64_msg_ev_i3_reply(&ev, seq, (u32)off, (u32)len,
                             reply + off, (u32)chunk);
        send_ev(conn, &ev);
        off += chunk;
    }
}
static void comp_exec_i3_line(int conn, u32 seq, const char *cmd) {
    u_puts("[I3] ipc: ");
    u_puts(cmd);
    u_puts("\n");
    char *reply = g_reply_buf ? g_reply_buf : g_evbuf;
    int rmax = g_reply_buf ? 32768 : (int)sizeof(g_evbuf);
    int rlen = 0;
    reply[0] = 0;
    const char *p = cmd;
    int any = 0;
    int guard = 0;
    while (*p && guard++ < 32) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char seg[512];
        int si = 0;
        while (*p && *p != ';' && si < 511) seg[si++] = *p++;
        seg[si] = 0;
        if (*p == ';') p++;
        while (si > 0 && (seg[si - 1] == ' ' || seg[si - 1] == '\t')) seg[--si] = 0;
        if (si == 0) continue;
        struct i3_cmd c;
        if (!i3_cmd_parse(seg, &c)) {
            reply_append(reply, &rlen, rmax,
                         "[{\"success\":false,\"error\":\"bilinmeyen veya desteklenmeyen komut\"}]\n");
            any = 1;
            break;
        }
        any = 1;
        if (c.type == I3_CMD_SUBSCRIBE) {
            int ok = comp_subscribe(conn, (u32)c.arg);
            reply_append(reply, &rlen, rmax, ok ? "[{\"success\":true}]\n" : "[{\"success\":false}]\n");
            if (ok) {
                u_puts("[I3] subscribe mask=");
                u_print_dec((u64)c.arg);
                u_puts("\n");
            }
        } else if (c.type == I3_CMD_GET_VERSION || c.type == I3_CMD_GET_WORKSPACES ||
                   c.type == I3_CMD_GET_TREE || c.type == I3_CMD_GET_FOCUSED ||
                   c.type == I3_CMD_GET_MARKS || c.type == I3_CMD_GET_OUTPUTS ||
                   c.type == I3_CMD_GET_CONFIG || c.type == I3_CMD_GET_BINDING_STATE ||
                   c.type == I3_CMD_GET_BAR_CONFIG) {
            format_query_reply(&c, reply, rmax);
            rlen = 0;
            while (reply[rlen]) rlen++;
        } else {
            int ok = comp_run_cmd(&c);
            reply_append(reply, &rlen, rmax, ok ? "[{\"success\":true}]\n" : "[{\"success\":false}]\n");
        }
        if (rlen >= rmax - 64) break;
    }
    if (!any) reply_append(reply, &rlen, rmax, "[{\"success\":false}]\n");
    send_i3_reply(conn, seq, reply, rlen);
}
static struct comp_i3_rx *comp_ipc_rx(int conn) {
    int free_i = -1;
    for (int i = 0; i < COMP_MAX_IPC; i++) {
        if (g_i3rx[i].used && g_i3rx[i].conn == conn) return &g_i3rx[i];
        if (!g_i3rx[i].used && free_i < 0) free_i = i;
    }
    if (free_i < 0) return 0;
    comp_zero(&g_i3rx[free_i], sizeof(g_i3rx[free_i]));
    g_i3rx[free_i].used = 1;
    g_i3rx[free_i].conn = conn;
    return &g_i3rx[free_i];
}
static void handle_i3_ipc(int conn, const struct wl64_msg *m) {
    if (!m) return;
    if (m->b == 0) {
        char cmd[33];
        int ci = 0;
        while (ci < 32 && m->text[ci]) { cmd[ci] = m->text[ci]; ci++; }
        cmd[ci] = 0;
        comp_exec_i3_line(conn, m->d, cmd);
        return;
    }
    int total = (int)m->b;
    int off = (int)m->a;
    int chunk = (int)m->c;
    if (total <= 0 || total >= I3_IPC_MAX_CMD || chunk < 0 || chunk > 32 || off < 0) {
        const char *er = "[{\"success\":false,\"error\":\"gecersiz komut boyutu\"}]\n";
        int en = 0; while (er[en]) en++;
        send_i3_reply(conn, m->d, er, en);
        return;
    }
    struct comp_i3_rx *rx = comp_ipc_rx(conn);
    if (!rx) return;
    if (off == 0) {
        rx->total = total; rx->got = 0; rx->seq = m->d; rx->buf[0] = 0;
    }
    if (rx->total != total || off != rx->got || off + chunk > I3_IPC_MAX_CMD - 1) {
        rx->got = 0; rx->total = 0; rx->buf[0] = 0;
        const char *er = "[{\"success\":false,\"error\":\"parca sirasi\"}]\n";
        int en = 0; while (er[en]) en++;
        send_i3_reply(conn, m->d, er, en);
        return;
    }
    for (int i = 0; i < chunk; i++) rx->buf[off + i] = m->text[i];
    rx->got = off + chunk;
    if (rx->got >= rx->total) {
        rx->buf[rx->total] = 0;
        u32 seq = rx->seq;
        rx->used = 0;
        comp_exec_i3_line(conn, seq, rx->buf);
    }
}
static void handle_i3_subscribe(int conn, const struct wl64_msg *m) {
    u32 mask = m->a;
    int ok = comp_subscribe(conn, mask);
    const char *r = ok ? "[{\"success\":true}]\n" : "[{\"success\":false}]\n";
    int n = 0; while (r[n]) n++;
    send_i3_reply(conn, m->d, r, n);
    if (ok) {
        u_puts("[I3] subscribe conn=");
        u_print_dec((u64)conn);
        u_puts(" mask=");
        u_print_dec((u64)mask);
        u_puts("\n");
    }
}

static void comp_x11_flush(void) {
    if (!g_x11) return;
    for (int i = 0; i < X11_MAX_CONNS; i++) {
        struct x11_conn *c = &g_x11->conns[i];
        if (!c->used || c->outlen <= 0) continue;
        int total = c->outlen;
        int off = 0;
        while (c->outlen > 0) {
            u8 buf[32];
            int want = c->outlen > 32 ? 32 : c->outlen;
            int n = x11_srv_drain(g_x11, c->id, buf, want);
            if (n <= 0) break;
            struct wl64_msg ev;
            wl64_msg_clear(&ev);
            ev.object = 1;
            ev.opcode = WL_EV_X11_DATA;
            ev.a = (u32)off; ev.b = (u32)total; ev.c = (u32)n; ev.d = 0;
            ev.len = (u16)n;
            for (int k = 0; k < n; k++) ev.text[k] = (char)buf[k];
            (void)send_ev(c->id, &ev);
            off += n;
        }
    }
}

static void comp_x11_put_image(void *ctx, u32 xid, int dx, int dy, int w, int h,
                               int depth, const u8 *data, int data_len) {
    (void)ctx; (void)depth;
    if (!g_x11 || !data || w <= 0 || h <= 0) return;
    int ss = -1;
    for (int i = 0; i < COMP_MAX_X11; i++)
        if (g_x11map[i].used && g_x11map[i].xid == xid) { ss = g_x11map[i].surf_slot; break; }
    if (ss < 0 || ss >= COMP_MAX_SURF) return;
    struct comp_surf *s = &g_surfs[ss];
    if (!s->used || !s->pix) return;
    int need = w * h * 4;
    if (data_len < need) return;
    for (int yy = 0; yy < h; yy++) {
        int ty = dy + yy;
        if (ty < 0 || ty >= s->h) continue;
        for (int xx = 0; xx < w; xx++) {
            int tx = dx + xx;
            if (tx < 0 || tx >= s->w) continue;
            const u8 *p = data + (yy * w + xx) * 4;
            u32 c = (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
            s->pix[ty * s->w + tx] = c & 0x00FFFFFFu;
        }
    }
    if (s->win_id > 0) {
        damage_win(s->win_id);
        g_dirty = 1;
    }
}

static void comp_x11_sync_windows(void) {
    if (!g_x11) return;
    /* Kapanmis/unmapped X11 pencerelerini compositor'dan kaldir */
    for (int i = 0; i < COMP_MAX_X11; i++) {
        struct comp_x11_map *mp = &g_x11map[i];
        if (!mp->used) continue;
        struct x11_window *xw = 0;
        for (int j = 0; j < X11_MAX_WINDOWS; j++) {
            if (g_x11->windows[j].used && g_x11->windows[j].id == mp->xid) {
                xw = &g_x11->windows[j]; break;
            }
        }
        if (xw && xw->mapped) continue;
        damage_full();
        if (mp->win_id > 0) comp_emit_window_event("close", mp->win_id);
        if (mp->surf_slot >= 0 && mp->surf_slot < COMP_MAX_SURF) {
            struct comp_surf *s = &g_surfs[mp->surf_slot];
            if (s->used) {
                if (s->shm_id >= 0) {
                    (void)u_shm_unmap(s->shm_id);
                    (void)u_shm_destroy(s->shm_id);
                }
                comp_zero(s, sizeof(*s));
            }
        }
        if (mp->win_id > 0) (void)i3_close_window(&g_wm, mp->win_id);
        u_puts("[I3] x11 window closed\n");
        mp->used = 0;
        g_sync_sizes = 1;
        g_dirty = 1;
    }
    /* Yeni mapped X11 pencerelerini i3 penceresi + shm yuzeyi olarak ekle */
    for (int j = 0; j < X11_MAX_WINDOWS; j++) {
        struct x11_window *xw = &g_x11->windows[j];
        if (!xw->used || xw->is_root || !xw->mapped) continue;
        int already = 0;
        for (int i = 0; i < COMP_MAX_X11; i++)
            if (g_x11map[i].used && g_x11map[i].xid == xw->id) { already = 1; break; }
        if (already) continue;
        int ms = -1, ss = -1;
        for (int i = 0; i < COMP_MAX_X11; i++) if (!g_x11map[i].used) { ms = i; break; }
        for (int i = 0; i < COMP_MAX_SURF; i++) if (!g_surfs[i].used) { ss = i; break; }
        if (ms < 0 || ss < 0) break;
        int w = xw->width, h = xw->height;
        if (w < 1) w = 1; if (h < 1) h = 1;
        if (w > 1920) w = 1920; if (h > 1080) h = 1080;
        long shm = u_shm_create((u32)w, (u32)h, 0);
        if (shm < 0) continue;
        long va = u_shm_map((int)shm);
        if (va < 0) { (void)u_shm_destroy((int)shm); continue; }
        u32 *pix = (u32 *)(unsigned long)va;
        u32 base = 0x00229966u ^ ((xw->id & 0xFFu) << 16);
        if (base < 0x00222222u) base = 0x00229966u;
        for (int k = 0; k < w * h; k++) pix[k] = base;
        struct comp_surf *s = &g_surfs[ss];
        comp_zero(s, sizeof(*s));
        s->used = 1; s->conn = -1; s->sid = xw->id; s->shm_id = (int)shm;
        s->w = w; s->h = h; s->pix = pix; s->win_id = 0;
        wl64_copy_text(s->title, "X11");
        int win_id = g_next_win_id++;
        if (i3_open_window(&g_wm, win_id, "X11", w, h) < 0) {
            (void)u_shm_unmap((int)shm); (void)u_shm_destroy((int)shm);
            comp_zero(s, sizeof(*s));
            continue;
        }
        s->win_id = win_id;
        g_x11map[ms].used = 1;
        g_x11map[ms].xid = xw->id;
        g_x11map[ms].win_id = win_id;
        g_x11map[ms].surf_slot = ss;
        comp_apply_window_rules(win_id);
        g_sync_sizes = 1;
        damage_full();
        g_dirty = 1;
        u_puts("[I3] x11 window mapped win=");
        u_print_dec((u64)win_id);
        u_puts(" xid=");
        u_print_hex((u64)xw->id);
        u_puts("\n");
    }
}

static void comp_x11_ipc(int conn, struct wl64_msg *m) {
    if (!g_x11 || !m) return;
    int found = 0;
    for (int i = 0; i < X11_MAX_CONNS; i++)
        if (g_x11->conns[i].used && g_x11->conns[i].id == (u32)conn) { found = 1; break; }
    if (!found) {
        if (x11_srv_add_conn(g_x11, (u32)conn) < 0) return;
    }
    int n = (int)m->c;
    if (n < 0) n = 0;
    if (n > 32) n = 32;
    if (n > 0) {
        u8 buf[32];
        for (int i = 0; i < n; i++) buf[i] = (u8)m->text[i];
        (void)x11_srv_feed(g_x11, (u32)conn, buf, n);
    }
    comp_x11_flush();
    comp_x11_sync_windows();
}

static void comp_perf_poll(void) {
    u64 now = (u64)u_getticks();
    if (!g_perf_last_ticks) { g_perf_last_ticks = now; return; }
    u64 elapsed = now - g_perf_last_ticks;
    if (elapsed < 2000ULL) return;
    if (g_perf_frames == 0 && !g_perf_activity) {
        g_perf_last_ticks = now;
        return;
    }
    u32 total = 0;
    for (int i = 0; i < 64; i++) total += g_perf_hist[i];
    u32 target = total * 95u / 100u;
    u32 acc = 0, p95 = 0;
    for (int i = 0; i < 64; i++) {
        acc += g_perf_hist[i];
        if (acc >= target) { p95 = (u32)(i + 1); break; }
    }
    u64 fps = ((u64)g_perf_frames * 1000ULL) / (elapsed ? elapsed : 1ULL);
    u_puts("[PERF] frames="); u_print_dec((u64)g_perf_frames);
    u_puts(" fps="); u_print_dec(fps);
    u_puts(" p95_ms="); u_print_dec((u64)p95);
    u_puts(" max_ms="); u_print_dec((u64)((g_perf_max_us + 999u) / 1000u));
    u_puts(" slow="); u_print_dec((u64)g_perf_slow);
    u_puts(" flushes="); u_print_dec((u64)g_perf_flushes);
    if (g_perf_flushes) {
        u_puts(" render_us="); u_print_dec(g_perf_render_sum_us / g_perf_flushes);
        u_puts(" flush_us="); u_print_dec(g_perf_flush_sum_us / g_perf_flushes);
    }
    {
        const struct gpu64_stats *gs = gpu64_stats();
        u_puts(" gpu_fill="); u_print_dec((u64)gs->fills);
        u_puts(" gpu_blit="); u_print_dec((u64)gs->blits);
        u_puts(" gpu_quad="); u_print_dec((u64)gs->quads);
        u_puts(" gpu_tri="); u_print_dec((u64)gs->tris);
        u_puts(" gpu_fast="); u_print_dec((u64)gs->fast_blits);
        u_puts(" gpu_lin="); u_print_dec((u64)gs->linear_blits);
        u_puts(" gpu_blend="); u_print_dec((u64)gs->blend_pixels);
        u_puts(" gpu_px="); u_print_dec(gs->pixels);
        gpu64_clear_perf();
    }
    u_puts("\n");
    for (int i = 0; i < 64; i++) g_perf_hist[i] = 0;
    g_perf_frames = 0; g_perf_slow = 0; g_perf_max_us = 0;
    g_perf_flushes = 0; g_perf_flush_sum_us = 0; g_perf_render_sum_us = 0;
    g_perf_activity = 0;
    g_perf_last_ticks = now;
}

static void handle_ipc(struct wl64_msg *m) {
    if (!m) return;
    int conn = (int)m->source;
    if (conn <= 0) return;
    switch (m->opcode) {
    case WL_OP_CREATE_SURFACE: {
        u32 sid = m->a, shm = m->b;
        int sw = (int)m->c, sh = (int)m->d;
        if (sid == 0 || sw <= 0 || sh <= 0 || sw > 1920 || sh > 1080) return;
        struct comp_surf *old = surf_by_conn_sid(conn, sid);
        if (old) {
            long va = u_shm_map((int)shm);
            if (va < 0) return;
            damage_win(old->win_id);
            if (old->shm_id > 0) (void)u_shm_unmap(old->shm_id);
            old->shm_id = (int)shm;
            old->w = sw; old->h = sh;
            old->pix = (u32 *)va;
            damage_win(old->win_id);
            g_dirty = 1;
            return;
        }
        int slot = -1;
        for (int i = 0; i < COMP_MAX_SURF; i++) if (!g_surfs[i].used) { slot = i; break; }
        if (slot < 0) return;
        long va = u_shm_map((int)shm);
        if (va < 0) return;
        struct comp_surf *s = &g_surfs[slot];
        comp_zero(s, sizeof(*s));
        s->used = 1; s->conn = conn; s->sid = sid; s->shm_id = (int)shm;
        s->w = sw; s->h = sh; s->pix = (u32 *)va; s->win_id = 0;
        break;
    }
    case WL_OP_SET_TITLE: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (!s) return;
        wl64_copy_text(s->title, m->text);
        if (s->win_id > 0) {
            (void)i3_set_title(&g_wm, s->win_id, s->title);
            damage_win(s->win_id);
            damage_bar();
            comp_emit_window_event("title", s->win_id);
        }
        g_dirty = 1;
        break;
    }
    case WL_OP_COMMIT: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (!s) return;
        if (s->win_id <= 0) {
            int win_id = g_next_win_id++;
            const char *title = s->title[0] ? s->title : "window";
            int cur_ws = i3_workspace_current(&g_wm);
            int ws_was_used = i3_workspace_used(&g_wm, cur_ws);
            if (i3_open_window(&g_wm, win_id, title, s->w, s->h) < 0) return;
            s->win_id = win_id;
            comp_apply_window_rules(win_id);
            struct i3_rect cr;
            if (i3_client_rect(&g_wm, win_id, &cr) == 0 &&
                cr.w >= 32 && cr.h >= 24 && (cr.w != s->w || cr.h != s->h)) {
                struct wl64_msg ev;
                wl64_msg_ev_configure(&ev, s->sid, (u32)cr.w, (u32)cr.h);
                send_ev(conn, &ev);
            }
            g_sync_sizes = 1;
            damage_full();
            g_dirty = 1;
            u_puts("[I3] window mapped\n");
            if (!ws_was_used) comp_emit_workspace_event("init", -1, cur_ws);
            comp_emit_window_event("new", win_id);
        } else {
            (void)i3_set_title(&g_wm, s->win_id, s->title);
            comp_emit_window_event("title", s->win_id);
            damage_bar();
            g_dirty = 1;
        }
        break;
    }
    case WL_OP_DAMAGE: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (!s || s->win_id <= 0) return;
        struct i3_rect cr;
        if (i3_client_rect(&g_wm, s->win_id, &cr) != 0) return;
        if (s->w != cr.w || s->h != cr.h) {
            damage_win(s->win_id);
            g_dirty = 1;
            return;
        }
        int dx = (int)m->a, dy = (int)m->b, dw = (int)m->c, dh = (int)m->d;
        if (dx < 0) { dw += dx; dx = 0; }
        if (dy < 0) { dh += dy; dy = 0; }
        if (dx + dw > s->w) dw = s->w - dx;
        if (dy + dh > s->h) dh = s->h - dy;
        if (dw > 0 && dh > 0) {
            damage_rect(cr.x + dx, cr.y + dy, dw, dh);
            g_dirty = 1;
        }
        break;
    }
    case WL_OP_DESTROY_SURFACE: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (!s) return;
        int win_id = s->win_id;
        damage_win(win_id);
        if (win_id > 0) comp_emit_window_event("close", win_id);
        if (win_id > 0) (void)i3_close_window(&g_wm, win_id);
        (void)u_shm_unmap(s->shm_id);
        comp_zero(s, sizeof(*s));
        damage_full();
        g_dirty = 1;
        break;
    }
    case WL_OP_MOVE: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (!s || s->win_id <= 0) return;
        damage_win(s->win_id);
        (void)i3_move_floating(&g_wm, s->win_id, (int)m->a, (int)m->b);
        damage_win(s->win_id);
        g_dirty = 1;
        break;
    }
    case WL_OP_I3_MSG:
        handle_i3_ipc(conn, m);
        break;
    case WL_OP_I3_SUBSCRIBE:
        handle_i3_subscribe(conn, m);
        break;
    case WL_OP_TRAY_ADD: {
        u32 id = m->object;
        int slot = -1, free_i = -1;
        for (int i = 0; i < COMP_MAX_TRAY; i++) {
            if (g_trays[i].used && g_trays[i].conn == conn && g_trays[i].id == id) { slot = i; break; }
            if (!g_trays[i].used && free_i < 0) free_i = i;
        }
        if (slot < 0) slot = free_i;
        if (slot >= 0) {
            struct comp_tray *tr = &g_trays[slot];
            comp_zero(tr, sizeof(*tr));
            tr->used = 1; tr->conn = conn; tr->id = id;
            tr->color = m->a & 0xFFFFFFu;
            int li = 0;
            while (li < 15 && m->text[li]) { tr->label[li] = m->text[li]; li++; }
            tr->label[li] = 0;
            u_puts("[I3] tray add label="); u_puts(tr->label);
            u_puts(" color="); u_print_hex((u64)tr->color); u_puts("\n");
            damage_bar(); g_dirty = 1;
        }
        break;
    }
    case WL_OP_TRAY_REMOVE: {
        for (int i = 0; i < COMP_MAX_TRAY; i++) {
            if (g_trays[i].used && g_trays[i].conn == conn && g_trays[i].id == m->object) {
                g_trays[i].used = 0; damage_bar(); g_dirty = 1;
            }
        }
        break;
    }
    case WL_OP_X11_DATA:
        comp_x11_ipc(conn, m);
        break;
    case WL_OP_FRAME_SYNC: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (s) s->frame_sync = 1;
        break;
    }
    default: break;
    }
}

/* --- launcher / i3bar fare yardimcilari --- */
static int launcher_hit(int x, int y) {
    if (!g_launcher_open) return -1;
    int lx = (g_w - LAUNCH_W) / 2, ly = 40;
    if (x < lx || x >= lx + LAUNCH_W) return -1;
    for (int i = 0; i < 2; i++) {
        int iy = ly + 28 + i * LAUNCH_ITEM_H;
        if (y >= iy && y < iy + LAUNCH_ITEM_H - 2) return i;
    }
    return -1;
}
static int bar_ws_hit(int x, int y) {
    if (i3_fullscreen_active(&g_wm)) return -1;
    int py = g_wm.bar_top ? 0 : g_h - I3_BAR_H;
    if (y < py + 3 || y >= py + 3 + PANEL_WS_H) return -1;
    for (int i = 0; i < I3_MAX_WORKSPACES; i++) {
        int bx = ws_button_x(i);
        if (x >= bx && x < bx + PANEL_WS_W) return i;
    }
    return -1;
}

static void focus_win_with_damage(int win_id) {
    int old = i3_focused_window(&g_wm);
    if (win_id == old) return;
    damage_win(old);
    if (i3_focus_window(&g_wm, win_id) == 0) {
        damage_win(win_id);
        damage_all_windows();
        damage_bar();
        g_sync_sizes = 1;
        g_dirty = 1;
    }
}

static void handle_pointer_move(int dx, int dy) {
    g_cursor_x += dx;
    g_cursor_y += dy;
    if (g_cursor_x < 0) g_cursor_x = 0;
    if (g_cursor_y < 0) g_cursor_y = 0;
    if (g_cursor_x >= g_w) g_cursor_x = g_w - 1;
    if (g_cursor_y >= g_h) g_cursor_y = g_h - 1;
    if (g_tile_resize_win > 0) {
        int dx = g_cursor_x - g_resize_last_x;
        int dy = g_cursor_y - g_resize_last_y;
        g_resize_last_x = g_cursor_x;
        g_resize_last_y = g_cursor_y;
        int changed = 0;
        if (dx > 0) changed |= i3_resize(&g_wm, I3_RIGHT, dx / 4) == 0;
        else if (dx < 0) changed |= i3_resize(&g_wm, I3_LEFT, (-dx) / 4) == 0;
        if (dy < 0) changed |= i3_resize(&g_wm, I3_UP, (-dy) / 4) == 0;
        else if (dy > 0) changed |= i3_resize(&g_wm, I3_DOWN, dy / 4) == 0;
        if (changed) {
            damage_full();
            g_sync_sizes = 1;
            g_dirty = 1;
        }
        return;
    }
    if (g_tile_drag_win > 0) {
        int reg = 0, edge = 0, con = -1;
        int tgt = -1;
        if (i3_hit_test(&g_wm, g_cursor_x, g_cursor_y, &reg, &edge, &con) && con >= 0)
            tgt = g_wm.cons[con].win_id;
        if (tgt == g_tile_drag_win) tgt = -1;
        if (tgt != g_drag_target_win) {
            g_drag_target_win = tgt;
            damage_full();
            g_dirty = 1;
        }
        return;
    }
    if (g_drag_win > 0) {
        struct i3_rect r;
        if (i3_window_frame(&g_wm, g_drag_win, &r, 0, 0, 0) == 0) {
            damage_rect(r.x, r.y, r.w, r.h);
            (void)i3_move_floating(&g_wm, g_drag_win,
                                   g_cursor_x - g_drag_off_x,
                                   g_cursor_y - g_drag_off_y);
            if (i3_window_frame(&g_wm, g_drag_win, &r, 0, 0, 0) == 0)
                damage_rect(r.x, r.y, r.w, r.h);
            g_dirty = 1;
        }
    } else if (g_resize_win > 0) {
        int ddx = g_cursor_x - g_resize_last_x;
        int ddy = g_cursor_y - g_resize_last_y;
        g_resize_last_x = g_cursor_x;
        g_resize_last_y = g_cursor_y;
        struct i3_rect r;
        if (i3_window_frame(&g_wm, g_resize_win, &r, 0, 0, 0) == 0) {
            damage_rect(r.x, r.y, r.w, r.h);
            (void)i3_resize_floating_edge(&g_wm, g_resize_win, g_resize_edge, ddx, ddy);
            if (i3_window_frame(&g_wm, g_resize_win, &r, 0, 0, 0) == 0)
                damage_rect(r.x, r.y, r.w, r.h);
            g_dirty = 1;
        }
    } else {
        g_cursor_dirty = 1;
    }
}

static int tray_hit(int x, int y) {
    for (int i = 0; i < COMP_MAX_TRAY; i++) {
        struct comp_tray *tr = &g_trays[i];
        if (!tr->used || tr->w <= 0) continue;
        if (x >= tr->x && x < tr->x + tr->w && y >= tr->y && y < tr->y + tr->h) return i;
    }
    return -1;
}
static void handle_pointer_btn(u32 buttons, int mods) {
    int left = (buttons & 1u) ? 1 : 0;
    int right = (buttons & 2u) ? 1 : 0;
    if (right && !g_prev_rbtn) {
        if (mods & U_MOD_SUPER) {
            int reg = 0, edge = 0, con = -1;
            if (i3_hit_test(&g_wm, g_cursor_x, g_cursor_y, &reg, &edge, &con) &&
                con >= 0 && !g_wm.cons[con].floating && !g_wm.cons[con].fullscreen) {
                int win_id = g_wm.cons[con].win_id;
                focus_win_with_damage(win_id);
                g_tile_resize_win = win_id;
                g_resize_last_x = g_cursor_x;
                g_resize_last_y = g_cursor_y;
                u_puts("[I3] tile resize start\n");
            }
        }
    } else if (!right && g_prev_rbtn) {
        if (g_tile_resize_win > 0) {
            g_tile_resize_win = -1;
            g_dirty = 1;
        }
    }
    g_prev_rbtn = right;
    if (left && !g_prev_btn) {
        int tri = tray_hit(g_cursor_x, g_cursor_y);
        if (tri >= 0) {
            struct wl64_msg ev;
            wl64_msg_ev_tray_click(&ev, g_trays[tri].id, 1u);
            send_ev(g_trays[tri].conn, &ev);
            u_puts("[I3] tray click id="); u_print_dec((u64)g_trays[tri].id); u_puts("\n");
            g_prev_btn = left;
            return;
        }
        int li = launcher_hit(g_cursor_x, g_cursor_y);
        if (li >= 0) {
            damage_launcher();
            spawn_app(li == 0 ? 1 : 0);
            g_launcher_open = 0;
            g_dirty = 1;
            g_prev_btn = left;
            return;
        }
        if (g_launcher_open) {
            damage_launcher();
            g_launcher_open = 0;
            g_dirty = 1;
        }
        int wsi = bar_ws_hit(g_cursor_x, g_cursor_y);
        if (wsi >= 0) {
            int old = i3_workspace_current(&g_wm);
            if (i3_workspace_switch(&g_wm, wsi) == 0) {
                damage_full();
                g_sync_sizes = 1;
                g_dirty = 1;
                if (old != wsi) comp_emit_workspace_event("focus", old, wsi);
            }
            g_prev_btn = left;
            return;
        }
        int reg = 0, edge = 0, con = -1;
        if (i3_hit_test(&g_wm, g_cursor_x, g_cursor_y, &reg, &edge, &con) && con >= 0) {
            int win_id = g_wm.cons[con].win_id;
            focus_win_with_damage(win_id);
            if (reg == I3_REGION_CLOSE) {
                close_window_by_id(win_id);
            } else if (reg == I3_REGION_TITLE && g_wm.cons[con].floating) {
                struct i3_rect r;
                if (i3_window_frame(&g_wm, win_id, &r, 0, 0, 0) == 0) {
                    g_drag_win = win_id;
                    g_drag_off_x = g_cursor_x - r.x;
                    g_drag_off_y = g_cursor_y - r.y;
                }
            } else if (reg == I3_REGION_BORDER && g_wm.cons[con].floating && edge) {
                g_resize_win = win_id;
                g_resize_edge = edge;
                g_resize_last_x = g_cursor_x;
                g_resize_last_y = g_cursor_y;
            } else if (reg == I3_REGION_CLIENT) {
                if ((mods & U_MOD_SUPER) && !g_wm.cons[con].floating &&
                    !g_wm.cons[con].fullscreen) {
                    g_tile_drag_win = win_id;
                    g_drag_target_win = -1;
                    u_puts("[I3] tile drag start\n");
                } else {
                    struct comp_surf *s = surf_by_win(win_id);
                    if (s && s->conn > 0) {
                        struct wl64_msg ev;
                        wl64_msg_ev_pointer_button(&ev, s->sid, 1u, 1u);
                        send_ev(s->conn, &ev);
                        g_press_win = win_id;
                    }
                }
            }
        }
    } else if (!left && g_prev_btn) {
        if (g_tile_drag_win > 0) {
            int reg = 0, edge = 0, con = -1;
            int tgt = -1;
            if (i3_hit_test(&g_wm, g_cursor_x, g_cursor_y, &reg, &edge, &con) && con >= 0)
                tgt = g_wm.cons[con].win_id;
            if (tgt > 0 && tgt != g_tile_drag_win) {
                if (i3_swap_windows(&g_wm, g_tile_drag_win, tgt) == 0) {
                    u_puts("[I3] tile swap\n");
                    comp_emit_window_event("move", g_tile_drag_win);
                    comp_emit_window_event("focus", g_tile_drag_win);
                    comp_mark_full();
                }
            }
            g_tile_drag_win = -1;
            g_drag_target_win = -1;
            damage_full();
            g_dirty = 1;
        } else if (g_drag_win > 0) {
            damage_win(g_drag_win);
            g_drag_win = -1;
            g_dirty = 1;
        } else if (g_resize_win > 0) {
            damage_win(g_resize_win);
            g_resize_win = -1;
            g_dirty = 1;
        } else if (g_press_win > 0) {
            struct comp_surf *s = surf_by_win(g_press_win);
            if (s && s->conn > 0) {
                struct wl64_msg ev;
                wl64_msg_ev_pointer_button(&ev, s->sid, 1u, 0u);
                send_ev(s->conn, &ev);
            }
            g_press_win = -1;
        }
    }
    g_prev_btn = left;
}

static void key_to_focused(u32 code, int pressed, int mods) {
    int fw = i3_focused_window(&g_wm);
    if (fw <= 0) return;
    struct comp_surf *s = surf_by_win(fw);
    if (!s) return;
    if (s->conn <= 0) {
        /* X11 istemcisine gercek X11 KeyPress/KeyRelease olayi gonder */
        if (g_x11) {
            (void)x11_srv_send_key(g_x11, s->sid, code, (u32)mods, pressed, 0);
            /* olay kuyrugu x11_ipc_flush ile istemciye tasinir */
            comp_x11_flush();
        }
        return;
    }
    struct wl64_msg ev;
    wl64_msg_ev_key(&ev, s->sid, code, (u32)(pressed ? 1 : 0));
    ev.c = (u32)mods;
    send_ev(s->conn, &ev);
}

static void handle_key(u32 code, int pressed, int mods) {
    int super = (mods & U_MOD_SUPER) ? 1 : 0;

    if (g_launcher_open && !super) {
        if (!pressed) return;
        if (code == 27) {
            damage_launcher();
            g_launcher_open = 0; g_dirty = 1; return;
        }
        if (code == '\n') {
            int sel = g_launcher_sel;
            damage_launcher();
            g_launcher_open = 0;
            spawn_app(sel == 0 ? 1 : 0);
            g_dirty = 1;
            return;
        }
        if (code == U_KEY_UP || code == U_KEY_LEFT) {
            g_launcher_sel = (g_launcher_sel + 1) % 2;
            damage_launcher(); g_dirty = 1; return;
        }
        if (code == U_KEY_DOWN || code == U_KEY_RIGHT || code == '\t') {
            g_launcher_sel = (g_launcher_sel + 1) % 2;
            damage_launcher(); g_dirty = 1; return;
        }
        if (code == '1') {
            damage_launcher(); g_launcher_open = 0; spawn_app(1); g_dirty = 1; return;
        }
        if (code == '2') {
            damage_launcher(); g_launcher_open = 0; spawn_app(0); g_dirty = 1; return;
        }
        return;
    }

    /* Config'teki bindsym'ler: normal mod ve resize modu ayni tablodan gelir. */
    int mode = (g_wm.mode == 1) ? 1 : 0;
    if (pressed) {
        const struct i3_binding *b = i3_config_find(g_cfg, mode,
                                                     (unsigned int)mods, code);
        if (b) {
            comp_emit_binding_event(&b->cmd, code, mods);
            (void)comp_run_cmd(&b->cmd);
            return;
        }
    }
    if (mode == 1) return;       /* resize modunda eslesmeyen tus yutulur */
    if (super) return;           /* Mod4 komutlari istemciye gitmez */
    key_to_focused(code, pressed, mods);
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long srv = wl64_listen();
    if (srv != WL64_SERVER_ID) {
        u_puts("[I3] listen fail\n");
        u_exit(2);
    }
    u32 info[4];
    if (u_display_info(info) != 1) {
        u_puts("[I3] display info fail\n");
        u_exit(3);
    }
    g_w = (int)info[0];
    g_h = (int)info[1];
    g_stride = (int)(info[2] / 4u);
    long va = u_display_map();
    if (va < 0) {
        u_puts("[I3] display map fail\n");
        u_exit(4);
    }
    g_fb = (u32 *)va;
    gpu64_init(g_fb, g_w, g_h, g_stride);
    u_puts("[I3] gpucomp64 2d/3d rasterizer ready ");
    u_print_dec((u64)g_w); u_puts("x"); u_print_dec((u64)g_h); u_puts("\n");
    long mcfg = u_mmap(sizeof(struct i3_config));
    long mtmp = u_mmap(sizeof(struct i3_config));
    long mtext = u_mmap(65536);
    long mreply = u_mmap(32768);
    if (mcfg < 0 || mtmp < 0 || mtext < 0 || mreply < 0) {
        u_puts("[I3] mmap fail\n");
        u_exit(5);
    }
    g_cfg = (struct i3_config *)(unsigned long)mcfg;
    g_cfg_tmp = (struct i3_config *)(unsigned long)mtmp;
    g_cfg_text = (char *)(unsigned long)mtext;
    g_reply_buf = (char *)(unsigned long)mreply;
    for (int i = 0; i < 4; i++) {
        long mi = u_mmap(16384);
        if (mi < 0) { u_puts("[I3] include mmap fail\n"); u_exit(5); }
        g_inc_buf[i] = (char *)(unsigned long)mi;
    }
    comp_zero(g_surfs, sizeof(g_surfs));
    {
        long mx11 = u_mmap(sizeof(struct x11_srv));
        if (mx11 > 0) {
            g_x11 = (struct x11_srv *)(unsigned long)mx11;
            x11_srv_init(g_x11, g_w, g_h);
            x11_srv_set_put_image(g_x11, 0, comp_x11_put_image);
            u_puts("[I3] x11 protocol server ready\n");
        } else {
            u_puts("[I3] x11 server mmap fail\n");
        }
    }
    {
        u64 tk0 = (u64)u_getticks(), c0 = perf_rdtsc();
        u_sleep_ms(50);
        u64 tk1 = (u64)u_getticks(), c1 = perf_rdtsc();
        if (tk1 > tk0 && c1 > c0) {
            g_tsc_per_us = (c1 - c0) / ((tk1 - tk0) * 1000ULL);
            if (g_tsc_per_us < 10) g_tsc_per_us = 3000;
        }
        g_perf_last_ticks = tk1;
    }
    i3_init(&g_wm, g_w, g_h, I3_BAR_H);
    if (load_config() > 0) apply_config(1);
    else u_puts("[I3] config yuklenemedi, varsayilan kullaniliyor\n");
    {
        struct timespec ts;
        if (u_clock_gettime(1, &ts) == 0 && ts.tv_sec > 0) {
            int sec = (int)(ts.tv_sec % 86400);
            g_clock_h = sec / 3600;
            g_clock_m = (sec % 3600) / 60;
            g_clock_str[0] = (char)('0' + g_clock_h / 10);
            g_clock_str[1] = (char)('0' + g_clock_h % 10);
            g_clock_str[2] = ':';
            g_clock_str[3] = (char)('0' + g_clock_m / 10);
            g_clock_str[4] = (char)('0' + g_clock_m % 10);
            g_clock_str[5] = 0;
        }
    }
    comp_update_status();
    g_cursor_x = g_w / 2;
    g_cursor_y = g_h / 2;
    g_cur_saved = 0;
    g_cursor_dirty = 0;
    damage_full();
    g_dirty = 1;
    u_puts("[I3] compositor ready\n");
    /* config'teki baslangic exec komutlari (reload'da tekrar calismaz) */
    for (int i = 0; i < g_cfg->nstartup_exec; i++) {
        struct i3_cmd c;
        comp_zero(&c, sizeof(c));
        c.type = I3_CMD_EXEC;
        {
            int si = 0;
            while (g_cfg->startup_exec[i][si] && si < I3_CFG_MAX_CMD - 1) {
                c.text[si] = g_cfg->startup_exec[i][si];
                si++;
            }
            c.text[si] = 0;
        }
        u_puts("[I3] startup exec: ");
        u_puts(c.text);
        u_puts("\n");
        (void)comp_run_cmd(&c);
    }

    for (;;) {
        struct timespec ts;
        if (u_clock_gettime(1, &ts) == 0 && ts.tv_sec > 0) {
            int sec = (int)(ts.tv_sec % 86400);
            int hh = sec / 3600, mm = (sec % 3600) / 60;
            if (hh != g_clock_h || mm != g_clock_m) {
                g_clock_h = hh; g_clock_m = mm;
                g_clock_str[0] = (char)('0' + hh / 10);
                g_clock_str[1] = (char)('0' + hh % 10);
                g_clock_str[2] = ':';
                g_clock_str[3] = (char)('0' + mm / 10);
                g_clock_str[4] = (char)('0' + mm % 10);
                g_clock_str[5] = 0;
                comp_update_status();
                damage_bar();
                g_dirty = 1;
            }
        }
        for (int batch = 0; batch < 2; batch++) {
            int got = 0;
            for (int k = 0; k < 64; k++) {
                struct wl64_msg m;
                int r = wl64_recv_msg(WL64_SERVER_ID, &m);
                if (r != 1) break;
                got = 1;
                handle_ipc(&m);
            }
            if (!got) break;
        }
        struct u_input_event ev[128];
        for (int batch = 0; batch < 2; batch++) {
            long n = u_input_read(ev, 128);
            if (n <= 0) break;
            for (long i = 0; i < n; i++) {
                if (ev[i].type == U_IN_PTR_MOVE) handle_pointer_move(ev[i].x, ev[i].y);
                else if (ev[i].type == U_IN_PTR_BTN) handle_pointer_btn(ev[i].code, ev[i].x);
                else if (ev[i].type == U_IN_KEY_DOWN) handle_key(ev[i].code, 1, ev[i].x);
                else if (ev[i].type == U_IN_KEY_UP) handle_key(ev[i].code, 0, ev[i].x);
            }
            if (n < 128) break;
        }
        if (g_sync_sizes) {
            sync_client_sizes();
            g_sync_sizes = 0;
        }
        comp_status_poll();
        int did = 0;
        int pending = g_dirty || g_cursor_dirty;
        if (g_dirty) {
            u64 nowc = perf_rdtsc();
            if (!g_perf_next_frame || nowc >= g_perf_next_frame) {
                comp_redraw();
                did = 1;
            }
        } else if (g_cursor_dirty) {
            cursor_update();
            g_cursor_dirty = 0;
            did = 1;
        }
        comp_perf_poll();
        if (!did) {
            if (pending) {
                (void)u_yield();
            } else {
                u64 now = (u64)u_getticks();
                if (g_perf_last_frame_tick && (now - g_perf_last_frame_tick) < 80ULL)
                    (void)u_yield();
                else
                    u_sleep_ms(2);
            }
        }
    }
}
