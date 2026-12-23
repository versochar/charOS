/* M2B: charOS 64-bit ring-3 Wayland benzeri compositor (wlcomp64).
 * Masaustu arka plani + pencereler (baslik/dugmeler/istemci yuzeyi) +
 * yazilim imleci; IPC protokolu ve input64 olaylari ile pencere yonetimi. */
#include "user64/charos64.h"
#include "user64/wl64.h"
#include "wm_core.h"
#include "font8x8.h"

#define COL_BG        0x00101828u
#define COL_FOCUS     0x003366CCu
#define COL_UNFOCUS   0x00666666u
#define COL_BORDER    0x00CCCCCCu
#define COL_CLOSE     0x00CC3333u
#define COL_MAXIMIZE  0x00336699u
#define COL_TEXT      0x00FFFFFFu
#define COL_CURSOR    0x00FFFFFFu
#define COL_CURSOR_BK 0x00000000u
#define COL_PANEL     0x00202020u
#define COL_PANEL_BTN 0x00404040u
#define COL_PANEL_ACT 0x003366CCu
#define COL_PANEL_TXT 0x00E0E0E0u
#define COL_PANEL_MIN 0x00303030u
#define COL_MENU_BG   0x00282828u
#define COL_MENU_BRD  0x00AAAAAAu

#define PANEL_WS_X    100
#define PANEL_WS_W    24
#define PANEL_WS_H    20
#define PANEL_WS_GAP  4
#define PANEL_BTN_X   212
#define PANEL_BTN_W   120
#define PANEL_BTN_H   20
#define PANEL_BTN_GAP 4
#define PANEL_MENU_W  60
#define PANEL_MENU_H  20
#define PANEL_LOGO_X  4
#define PANEL_LOGO_W  84
#define PANEL_LOGO_H  20
#define MENU_W        140
#define MENU_ITEM_H   22
#define MENU_ITEMS    2
#define MENU_GAP      6
#define ANIM_STEPS    12

#define COMP_MAX_SURF 16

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
    char title[32];
    /* gorunen animasyon dikdortgeni (pencere cercevesi) */
    int ax, ay, aw, ah;
    int afrom_x, afrom_y, afrom_w, afrom_h;
    int ato_x, ato_y, ato_w, ato_h;
    int astep, asteps;
};

static u32 *g_fb = 0;
static int g_w = 0, g_h = 0, g_stride = 0;
/* hasar (damage) dikdortgeni: yalnizca degisen bolge yeniden cizilir/flush edilir */
static int g_clip_x0 = 0, g_clip_y0 = 0, g_clip_x1 = 0, g_clip_y1 = 0;
static int g_dmg_x0 = 0, g_dmg_y0 = 0, g_dmg_x1 = 0, g_dmg_y1 = 0;
static int g_dmg_valid = 0;
static struct wm_core g_wm;
static struct comp_surf g_surfs[COMP_MAX_SURF];
static int g_dirty = 1;
static int g_sync_sizes = 0;
static int g_menu_open = 0;
static int g_menu_left = 0;
static int g_last_ws = 0;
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
static int g_prev_btn = 0;
static int g_press_win = -1;
static int g_resize_win = -1;
static int g_resize_edge = 0;
static int g_resize_sx = 0, g_resize_sy = 0;
static int g_resize_x0 = 0, g_resize_y0 = 0, g_resize_w0 = 0, g_resize_h0 = 0;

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
    if (w <= 0 || h <= 0) return;
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < g_clip_x0) x0 = g_clip_x0;
    if (y0 < g_clip_y0) y0 = g_clip_y0;
    if (x1 > g_clip_x1) x1 = g_clip_x1;
    if (y1 > g_clip_y1) y1 = g_clip_y1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_w) x1 = g_w;
    if (y1 > g_h) y1 = g_h;
    for (int yy = y0; yy < y1; yy++) {
        u32 *row = g_fb + (unsigned long)yy * (unsigned long)g_stride;
        for (int xx = x0; xx < x1; xx++) row[xx] = c;
    }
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
            for (int r = 0; r < 8; r++) {
                for (int b = 0; b < 8; b++) {
                    if (rows[r] & (0x80u >> b)) fb_put(x + b, y + r, c);
                }
            }
        }
        x += 8;
        s++;
    }
}
static void fb_blit(u32 *src, int sw, int sh, int dx, int dy, int dw, int dh) {
    if (!src || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    int sx0 = dx, sy0 = dy, ex0 = dx + dw, ey0 = dy + dh;
    if (sx0 < g_clip_x0) sx0 = g_clip_x0;
    if (sy0 < g_clip_y0) sy0 = g_clip_y0;
    if (ex0 > g_clip_x1) ex0 = g_clip_x1;
    if (ey0 > g_clip_y1) ey0 = g_clip_y1;
    if (sx0 >= ex0 || sy0 >= ey0) return;
    if (sw == dw && sh == dh) {
        for (int y = sy0; y < ey0; y++) {
            const u32 *srow = src + (unsigned long)(y - dy) * (unsigned long)sw +
                              (unsigned long)(sx0 - dx);
            u32 *drow = g_fb + (unsigned long)y * (unsigned long)g_stride +
                        (unsigned long)sx0;
            int n = ex0 - sx0;
            for (int x = 0; x < n; x++) drow[x] = srow[x];
        }
        return;
    }
    /* tam ekran/snap/maximize veya gecici configure farki: en yakin komsu
     * olcekle (bolmesiz fixed-point: piksel basina bolme yok) */
    int fx0 = ((sx0 - dx) * sw) << 8;
    int fstep = (sw << 8) / dw;
    if (fstep < 1) fstep = 1;
    for (int y = sy0; y < ey0; y++) {
        int ry = y - dy;
        int sy = (ry * sh) / dh;
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        const u32 *srow = src + (unsigned long)sy * (unsigned long)sw;
        u32 *drow = g_fb + (unsigned long)y * (unsigned long)g_stride;
        int fx = fx0;
        for (int x = sx0; x < ex0; x++) {
            int sx = fx >> 8;
            if (sx < 0) sx = 0;
            if (sx >= sw) sx = sw - 1;
            drow[x] = srow[sx];
            fx += fstep;
        }
    }
}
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
/* Yalnizca imlecin eski/yeni 7x11 alanini geri yukle/ciz ve flush et.
 * Tam kare yeniden cizim/flush olmadan fiziksel makinede akici fare. */
static void cursor_update(void) {
    int ox = g_cur_saved_x, oy = g_cur_saved_y;
    int had = g_cur_saved;
    cursor_restore();
    cursor_draw();
    if (had) cursor_flush_rect(ox, oy);
    cursor_flush_rect(g_cursor_x, g_cursor_y);
    (void)COL_CURSOR_BK;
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

/* --- hasar (damage) takibi: yalnizca degisen bolge yeniden cizilir --- */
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
static void damage_reset(void) { g_dmg_valid = 0; }
static void damage_win(int win_id) {
    struct comp_surf *s = surf_by_win(win_id);
    struct wm_window *w = wm_core_find(&g_wm, win_id);
    if (s && s->win_id == win_id && s->aw > 0 && s->ah > 0)
        damage_rect(s->ax, s->ay, s->aw, s->ah);
    if (w && w->used) damage_rect(w->x, w->y, w->w, w->h);
}
static void damage_title(int win_id) {
    struct wm_window *w = wm_core_find(&g_wm, win_id);
    if (w && w->used) damage_rect(w->x, w->y, w->w, WM_TITLE_H + 2);
}
static void damage_all_windows(void) {
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = &g_wm.wins[i];
        if (!w->used) continue;
        damage_win(w->id);
    }
}
/* Odak degisince eski ve yeni pencerelerin tamami hasar kapsamina girer
 * (baslik rengi + z-sirasi degisimi). */
static void focus_damage(int old_id) {
    int new_id = wm_core_focused(&g_wm);
    if (old_id != new_id) {
        damage_win(old_id);
        damage_win(new_id);
    }
}

static void anim_snap_window(int win_id) {
    struct comp_surf *s = surf_by_win(win_id);
    struct wm_window *w = wm_core_find(&g_wm, win_id);
    if (!s || !w) return;
    s->ax = w->x; s->ay = w->y; s->aw = w->w; s->ah = w->h;
    s->afrom_x = s->ax; s->afrom_y = s->ay;
    s->afrom_w = s->aw; s->afrom_h = s->ah;
    s->ato_x = s->ax; s->ato_y = s->ay;
    s->ato_w = s->aw; s->ato_h = s->ah;
    s->astep = 0; s->asteps = 0;
}
static void anim_begin(struct comp_surf *s, int tx, int ty, int tw, int th) {
    s->afrom_x = s->ax; s->afrom_y = s->ay;
    s->afrom_w = s->aw; s->afrom_h = s->ah;
    s->ato_x = tx; s->ato_y = ty;
    s->ato_w = tw; s->ato_h = th;
    s->astep = 0;
    s->asteps = ANIM_STEPS;
}
static int anim_ease(int step, int steps) {
    if (steps <= 0 || step >= steps) return 100;
    int t = step * 100 / steps;
    return 100 - ((100 - t) * (100 - t)) / 100;
}
static int anim_active(void) {
    for (int i = 0; i < COMP_MAX_SURF; i++) {
        if (g_surfs[i].used && g_surfs[i].win_id > 0 &&
            g_surfs[i].astep < g_surfs[i].asteps) return 1;
    }
    return 0;
}
static void anim_step_all(void) {
    int cur_ws = wm_core_workspace(&g_wm);
    if (g_last_ws != cur_ws) {
        int dir = cur_ws > g_last_ws ? 1 : -1;
        for (int i = 0; i < COMP_MAX_SURF; i++) {
            struct comp_surf *s = &g_surfs[i];
            if (!s->used || s->win_id <= 0) continue;
            struct wm_window *w = wm_core_find(&g_wm, s->win_id);
            if (!w || !w->used || w->ws != cur_ws || w->minimized) continue;
            s->ax = w->x + dir * 48; s->ay = w->y;
            s->aw = w->w; s->ah = w->h;
            anim_begin(s, w->x, w->y, w->w, w->h);
        }
        g_last_ws = cur_ws;
    }
    for (int i = 0; i < COMP_MAX_SURF; i++) {
        struct comp_surf *s = &g_surfs[i];
        if (!s->used || s->win_id <= 0) continue;
        struct wm_window *w = wm_core_find(&g_wm, s->win_id);
        if (!w || !w->used) continue;
        if (g_wm.drag_id == w->id || g_resize_win == w->id) {
            anim_snap_window(w->id);
            continue;
        }
        int target_changed = (s->ato_x != w->x || s->ato_y != w->y ||
                              s->ato_w != w->w || s->ato_h != w->h);
        if (s->astep >= s->asteps) {
            if (s->ax != w->x || s->ay != w->y ||
                s->aw != w->w || s->ah != w->h) {
                anim_begin(s, w->x, w->y, w->w, w->h);
            }
        } else if (target_changed) {
            anim_begin(s, w->x, w->y, w->w, w->h);
        }
        if (s->astep < s->asteps) {
            int ox = s->ax, oy = s->ay, ow = s->aw, oh = s->ah;
            s->astep++;
            int p = anim_ease(s->astep, s->asteps);
            s->ax = s->afrom_x + (s->ato_x - s->afrom_x) * p / 100;
            s->ay = s->afrom_y + (s->ato_y - s->afrom_y) * p / 100;
            s->aw = s->afrom_w + (s->ato_w - s->afrom_w) * p / 100;
            s->ah = s->afrom_h + (s->ato_h - s->afrom_h) * p / 100;
            if (s->aw < 16) s->aw = 16;
            if (s->ah < 16) s->ah = 16;
            if (s->astep >= s->asteps) {
                s->ax = s->ato_x; s->ay = s->ato_y;
                s->aw = s->ato_w; s->ah = s->ato_h;
            }
            damage_rect(ox, oy, ow, oh);
            damage_rect(s->ax, s->ay, s->aw, s->ah);
        }
    }
}

static void draw_window(struct wm_window *w, struct comp_surf *s) {
    if (!w) return;
    int wx = w->x, wy = w->y, ww = w->w, wh = w->h;
    if (s && s->win_id == w->id && s->aw > 0 && s->ah > 0) {
        wx = s->ax; wy = s->ay; ww = s->aw; wh = s->ah;
    }
    if (w->fullscreen) {
        if (s && s->pix) fb_blit(s->pix, s->w, s->h, wx, wy, ww, wh);
        else fb_fill_rect(wx, wy, ww, wh, 0x00000000u);
        return;
    }
    fb_fill_rect(wx, wy, ww, wh, COL_BORDER);
    fb_fill_rect(wx + 1, wy + 1, ww - 2, WM_TITLE_H - 1,
                 w->focused ? COL_FOCUS : COL_UNFOCUS);
    int by = WM_BTN_PAD;
    int cx = ww - (WM_BTN + WM_BTN_PAD);
    int mx = ww - (2 * WM_BTN + 2 * WM_BTN_PAD);
    fb_fill_rect(wx + cx, wy + by, WM_BTN, WM_BTN, COL_CLOSE);
    fb_fill_rect(wx + mx, wy + by, WM_BTN, WM_BTN, COL_MAXIMIZE);
    /* basit X ve maximize simgeleri */
    for (int i = 2; i < WM_BTN - 2; i++) {
        fb_put(wx + cx + i, wy + by + i, COL_TEXT);
        fb_put(wx + cx + WM_BTN - 1 - i, wy + by + i, COL_TEXT);
    }
    fb_rect(wx + mx + 3, wy + by + 3, WM_BTN - 6, WM_BTN - 6, COL_TEXT);
    /* baslik metni (dugmelere tasmamasi icin kisitli) */
    int max_chars = (ww - 2 * WM_BTN - 2 * WM_BTN_PAD - 6) / 8;
    if (max_chars > 0) {
        char tb[WM_TITLE_MAX];
        int i = 0;
        while (i < max_chars && i < WM_TITLE_MAX - 1 && w->title[i]) {
            tb[i] = w->title[i]; i++;
        }
        tb[i] = 0;
        fb_text(wx + 4, wy + 5, tb, COL_TEXT);
    }
    int clx = wx + WM_BORDER;
    int cly = wy + WM_TITLE_H;
    int clw = ww - 2 * WM_BORDER;
    int clh = wh - WM_TITLE_H - WM_BORDER;
    if (s && s->pix) fb_blit(s->pix, s->w, s->h, clx, cly, clw, clh);
    else fb_fill_rect(clx, cly, clw, clh, 0x00000000u);
}

static int menu_x0(void) {
    return g_menu_left ? 8 : (g_w - MENU_W - 8);
}
static int menu_y0(void) {
    return g_h - WM_PANEL_H - MENU_ITEMS * MENU_ITEM_H - MENU_GAP;
}

static void draw_panel(void) {
    int py = g_h - WM_PANEL_H;
    fb_fill_rect(0, py, g_w, WM_PANEL_H, COL_PANEL);
    /* sol: charOS 64 baslatici dugmesi */
    fb_fill_rect(PANEL_LOGO_X, py + 4, PANEL_LOGO_W, PANEL_LOGO_H,
                 (g_menu_open && g_menu_left) ? COL_PANEL_ACT : COL_PANEL_BTN);
    fb_text(PANEL_LOGO_X + 6, py + 10, "charOS 64", COL_PANEL_TXT);
    int cur_ws = wm_core_workspace(&g_wm);
    for (int i = 0; i < WM_WORKSPACES; i++) {
        int x = PANEL_WS_X + i * (PANEL_WS_W + PANEL_WS_GAP);
        fb_fill_rect(x, py + 4, PANEL_WS_W, PANEL_WS_H,
                     i == cur_ws ? COL_PANEL_ACT : COL_PANEL_BTN);
        char d[2];
        d[0] = (char)('1' + i);
        d[1] = 0;
        fb_text(x + 8, py + 10, d, COL_PANEL_TXT);
    }
    int idx = 0;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = &g_wm.wins[i];
        if (!w->used || w->ws != cur_ws) continue;
        int x = PANEL_BTN_X + idx * (PANEL_BTN_W + PANEL_BTN_GAP);
        if (x + PANEL_BTN_W > g_w - 4) break;
        u32 bg = w->minimized ? COL_PANEL_MIN
                              : (w->focused ? COL_PANEL_ACT : COL_PANEL_BTN);
        fb_fill_rect(x, py + 4, PANEL_BTN_W, PANEL_BTN_H, bg);
        char tb[16];
        int k = 0;
        while (k < 14 && k < WM_TITLE_MAX - 1 && w->title[k]) {
            tb[k] = w->title[k]; k++;
        }
        tb[k] = 0;
        fb_text(x + 4, py + 10, tb, COL_PANEL_TXT);
        idx++;
    }
    /* sagda baslatici dugmesi */
    int mbx = g_w - PANEL_MENU_W - 8;
    fb_fill_rect(mbx, py + 4, PANEL_MENU_W, PANEL_MENU_H,
                 (g_menu_open && !g_menu_left) ? COL_PANEL_ACT : COL_PANEL_BTN);
    fb_text(mbx + 6, py + 10, "BASLAT", COL_PANEL_TXT);
}

static void draw_menu(void) {
    if (!g_menu_open) return;
    int mx = menu_x0();
    int my = menu_y0();
    int mh = MENU_ITEMS * MENU_ITEM_H;
    fb_fill_rect(mx, my, MENU_W, mh, COL_MENU_BG);
    fb_rect(mx, my, MENU_W, mh, COL_MENU_BRD);
    fb_text(mx + 8, my + 7, "TERMINAL", COL_PANEL_TXT);
    fb_text(mx + 8, my + MENU_ITEM_H + 7, "DEMO", COL_PANEL_TXT);
}

static void spawn_app(int kind) {
    long r = u_gui_spawn(kind);
    if (r < 0) u_puts("[WL64] comp spawn fail\n");
    else u_puts("[WL64] comp spawn ok\n");
}

static void comp_redraw(void) {
    anim_step_all();
    int x0, y0, x1, y1;
    if (!g_dmg_valid) { x0 = 0; y0 = 0; x1 = g_w; y1 = g_h; }
    else { x0 = g_dmg_x0; y0 = g_dmg_y0; x1 = g_dmg_x1; y1 = g_dmg_y1; }
    if (x1 <= x0 || y1 <= y0) { x0 = 0; y0 = 0; x1 = g_w; y1 = g_h; }
    /* Imlecin oldugu alan kapsama alinir (arka plan yedegi dogru kalsin);
     * yalnizca kucuk bir genisleme yapilir. */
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
    fb_fill_rect(0, 0, g_w, g_h, COL_BG);
    int zl[WM_CORE_MAX];
    int n = wm_core_zlist(&g_wm, zl, WM_CORE_MAX);
    for (int i = 0; i < n; i++) {
        struct wm_window *w = wm_core_find(&g_wm, zl[i]);
        if (!w) continue;
        draw_window(w, surf_by_win(w->id));
    }
    if (!wm_core_fullscreen_active(&g_wm)) {
        draw_panel();
        draw_menu();
    }
    /* Imlecin alani yeniden cizildiysa imleci taze sahne uzerine ciz */
    if (g_cursor_x >= g_clip_x0 && g_cursor_x < g_clip_x1 &&
        g_cursor_y >= g_clip_y0 && g_cursor_y < g_clip_y1)
        cursor_draw();
    (void)u_display_flush((u32)x0, (u32)y0, (u32)(x1 - x0), (u32)(y1 - y0));
    damage_reset();
    g_dirty = anim_active() ? 1 : 0;
    g_cursor_dirty = 0;
}

static void send_ev(int conn, struct wl64_msg *m) {
    (void)wl64_send_msg(conn, m);
}

/* Tiling/duzen/klavye resize sonrasi istemci yuzey boyutu pencere ic
 * alanindan farkliysa WL_EV_CONFIGURE gonder. shm64 siniri 1024x768. */
static void sync_client_sizes(void) {
    for (int i = 0; i < COMP_MAX_SURF; i++) {
        struct comp_surf *s = &g_surfs[i];
        if (!s->used || s->win_id <= 0) continue;
        struct wm_window *w = wm_core_find(&g_wm, s->win_id);
        if (!w || !w->used) continue;
        int cw = w->w - 2 * WM_BORDER;
        int ch = w->h - WM_TITLE_H - WM_BORDER;
        if (cw < 32 || ch < 24 || cw > 1024 || ch > 768) continue;
        if (s->w == cw && s->h == ch) continue;
        struct wl64_msg ev;
        wl64_msg_ev_configure(&ev, s->sid, (u32)cw, (u32)ch);
        send_ev(s->conn, &ev);
    }
}

static void close_window_by_id(int win_id) {
    struct comp_surf *s = surf_by_win(win_id);
    int oldf = wm_core_focused(&g_wm);
    damage_win(win_id);
    if (s) {
        struct wl64_msg ev;
        wl64_msg_ev_close(&ev, s->sid);
        send_ev(s->conn, &ev);
        (void)u_shm_unmap(s->shm_id);
        comp_zero(s, sizeof(*s));
    }
    (void)wm_core_close(&g_wm, win_id);
    focus_damage(oldf);
    g_sync_sizes = 1;
    g_dirty = 1;
}

static void handle_ipc(struct wl64_msg *m) {
    if (!m) return;
    int conn = (int)m->source;
    if (conn <= 0) return;
    switch (m->opcode) {
    case WL_OP_CREATE_SURFACE: {
        u32 sid = m->a, shm = m->b;
        int sw = (int)m->c, sh = (int)m->d;
        if (sid == 0 || sw <= 0 || sh <= 0 || sw > 1024 || sh > 768) return;
        struct comp_surf *old = surf_by_conn_sid(conn, sid);
        if (old) {
            long va = u_shm_map((int)shm);
            if (va < 0) return;
            damage_win(old->win_id);
            if (old->shm_id > 0) (void)u_shm_unmap(old->shm_id);
            old->shm_id = (int)shm;
            old->w = sw; old->h = sh;
            old->pix = (u32 *)va;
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
            (void)wm_core_set_title(&g_wm, s->win_id, s->title);
            damage_title(s->win_id);
        }
        g_dirty = 1;
        break;
    }
    case WL_OP_COMMIT: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (!s) return;
        if (s->win_id <= 0) {
            int idx = wm_core_count(&g_wm);
            int x = 120 + idx * 360;
            int y = 100 + idx * 80;
            int fw = s->w + 2 * WM_BORDER;
            int fh = s->h + WM_TITLE_H + WM_BORDER;
            const char *title = s->title[0] ? s->title : "WL64";
            int oldf = wm_core_focused(&g_wm);
            int id = wm_core_open(&g_wm, conn, s->shm_id, x, y, fw, fh, title);
            if (id < 0) return;
            s->win_id = id;
            struct wm_window *nw = wm_core_find(&g_wm, id);
            if (nw) {
                s->ax = nw->x + 40; s->ay = nw->y + 24;
                s->aw = nw->w; s->ah = nw->h;
                s->afrom_x = s->ax; s->afrom_y = s->ay;
                s->afrom_w = s->aw; s->afrom_h = s->ah;
                s->ato_x = nw->x; s->ato_y = nw->y;
                s->ato_w = nw->w; s->ato_h = nw->h;
                s->astep = 0; s->asteps = ANIM_STEPS;
            }
            struct wl64_msg ev;
            wl64_msg_ev_configure(&ev, s->sid, (u32)s->w, (u32)s->h);
            send_ev(conn, &ev);
            if (wm_core_tiling(&g_wm)) g_sync_sizes = 1;
            damage_win(id);
            focus_damage(oldf);
            u_puts("[WL64] comp window mapped\n");
        } else {
            (void)wm_core_set_title(&g_wm, s->win_id, s->title);
            damage_win(s->win_id);
        }
        g_dirty = 1;
        break;
    }
    case WL_OP_DESTROY_SURFACE: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (!s) return;
        damage_win(s->win_id);
        if (s->win_id > 0) (void)wm_core_close(&g_wm, s->win_id);
        (void)u_shm_unmap(s->shm_id);
        comp_zero(s, sizeof(*s));
        g_dirty = 1;
        break;
    }
    case WL_OP_MOVE: {
        struct comp_surf *s = surf_by_conn_sid(conn, m->object);
        if (!s || s->win_id <= 0) return;
        damage_win(s->win_id);
        (void)wm_core_move(&g_wm, s->win_id, (int)m->a, (int)m->b);
        damage_win(s->win_id);
        g_dirty = 1;
        break;
    }
    default: break;
    }
}

static void handle_pointer_move(int dx, int dy) {
    g_cursor_x += dx;
    g_cursor_y += dy;
    if (g_cursor_x < 0) g_cursor_x = 0;
    if (g_cursor_y < 0) g_cursor_y = 0;
    if (g_cursor_x >= g_w) g_cursor_x = g_w - 1;
    if (g_cursor_y >= g_h) g_cursor_y = g_h - 1;
    if (g_resize_win >= 0) {
        struct wm_window *w = wm_core_find(&g_wm, g_resize_win);
        if (w) {
            int ddx = g_cursor_x - g_resize_sx;
            int ddy = g_cursor_y - g_resize_sy;
            int nx = g_resize_x0, ny = g_resize_y0;
            int nw = g_resize_w0, nh = g_resize_h0;
            if (g_resize_edge & 1) { nx = g_resize_x0 + ddx; nw = g_resize_w0 - ddx; }
            if (g_resize_edge & 2) nw = g_resize_w0 + ddx;
            if (g_resize_edge & 4) nh = g_resize_h0 + ddy;
            int minw = w->minw > 0 ? w->minw : 32;
            int minh = w->minh > 0 ? w->minh : WM_TITLE_H + 8;
            if (nw < minw) {
                if (g_resize_edge & 1) nx = g_resize_x0 + g_resize_w0 - minw;
                nw = minw;
            }
            if (nh < minh) nh = minh;
            (void)wm_core_resize(&g_wm, g_resize_win, nw, nh);
            (void)wm_core_move(&g_wm, g_resize_win, nx, ny);
            anim_snap_window(g_resize_win);
        }
    } else if (g_wm.drag_id >= 0) {
        (void)wm_core_drag_to(&g_wm, g_cursor_x, g_cursor_y);
        anim_snap_window(g_wm.drag_id);
    } else {
        int hit = wm_core_hit_test(&g_wm, g_cursor_x, g_cursor_y);
        if (hit >= 0) {
            struct wm_window *w = wm_core_find(&g_wm, hit);
            struct comp_surf *s = surf_by_win(hit);
            if (w && s) {
                int lx = g_cursor_x - (w->x + WM_BORDER);
                int ly = g_cursor_y - (w->y + WM_TITLE_H);
                struct wl64_msg ev;
                wl64_msg_ev_pointer_motion(&ev, s->sid, lx, ly);
                send_ev(s->conn, &ev);
            }
        }
    }
    if (g_resize_win >= 0 || g_wm.drag_id >= 0) {
        if (g_resize_win >= 0) damage_win(g_resize_win);
        if (g_wm.drag_id >= 0) damage_win(g_wm.drag_id);
        g_dirty = 1;
    }
    g_cursor_dirty = 1;
}

static void damage_menu(void) {
    damage_rect(menu_x0(), menu_y0(), MENU_W, MENU_ITEMS * MENU_ITEM_H);
    damage_rect(0, g_h - WM_PANEL_H, g_w, WM_PANEL_H);
}

static int handle_panel_click(int x, int y) {
    int py = g_h - WM_PANEL_H;
    int menu_x = menu_x0();
    int menu_y = menu_y0();
    if (g_menu_open && x >= menu_x && x < menu_x + MENU_W &&
        y >= menu_y && y < menu_y + MENU_ITEMS * MENU_ITEM_H) {
        int idx = (y - menu_y) / MENU_ITEM_H;
        if (idx >= 0 && idx < MENU_ITEMS) {
            damage_menu();
            spawn_app(idx == 0 ? 1 : 0);
            g_menu_open = 0;
            g_dirty = 1;
            return 1;
        }
    }
    if (y < py) {
        if (g_menu_open) { damage_menu(); g_menu_open = 0; g_dirty = 1; }
        return 0;
    }
    /* sol: charOS 64 baslatici dugmesi */
    if (x >= PANEL_LOGO_X && x < PANEL_LOGO_X + PANEL_LOGO_W &&
        y >= py + 4 && y < py + 4 + PANEL_LOGO_H) {
        if (g_menu_open && g_menu_left) { damage_menu(); g_menu_open = 0; }
        else { damage_menu(); g_menu_open = 1; g_menu_left = 1; }
        g_dirty = 1;
        return 1;
    }
    int mbx = g_w - PANEL_MENU_W - 8;
    if (x >= mbx && x < mbx + PANEL_MENU_W && y >= py + 4 && y < py + 4 + PANEL_MENU_H) {
        if (g_menu_open && !g_menu_left) { damage_menu(); g_menu_open = 0; }
        else { damage_menu(); g_menu_open = 1; g_menu_left = 0; }
        g_dirty = 1;
        return 1;
    }
    if (g_menu_open) { damage_menu(); g_menu_open = 0; g_dirty = 1; }
    int cur = wm_core_workspace(&g_wm);
    for (int i = 0; i < WM_WORKSPACES; i++) {
        int bx = PANEL_WS_X + i * (PANEL_WS_W + PANEL_WS_GAP);
        if (x >= bx && x < bx + PANEL_WS_W && y >= py + 4 && y < py + 4 + PANEL_WS_H) {
            (void)wm_core_set_workspace(&g_wm, i);
            damage_full();
            g_sync_sizes = 1;
            g_dirty = 1;
            return 1;
        }
    }
    int idx = 0;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = &g_wm.wins[i];
        if (!w->used || w->ws != cur) continue;
        int bx = PANEL_BTN_X + idx * (PANEL_BTN_W + PANEL_BTN_GAP);
        if (bx + PANEL_BTN_W > g_w - 4) break;
        if (x >= bx && x < bx + PANEL_BTN_W && y >= py + 4 && y < py + 4 + PANEL_BTN_H) {
            int oldf = wm_core_focused(&g_wm);
            if (w->focused && !w->minimized) {
                (void)wm_core_minimize(&g_wm, w->id, 1);
            } else if (w->minimized) {
                (void)wm_core_minimize(&g_wm, w->id, 0);
            } else {
                (void)wm_core_focus(&g_wm, w->id);
            }
            damage_win(w->id);
            focus_damage(oldf);
            damage_rect(0, py, g_w, WM_PANEL_H);
            g_sync_sizes = 1;
            g_dirty = 1;
            return 1;
        }
        idx++;
    }
    return 1; /* panel uzerindeki bos tiklamayi yut */
}

static void handle_pointer_btn(u32 buttons) {
    int left = (buttons & 1u) ? 1 : 0;
    if (left && !g_prev_btn) {
        if (handle_panel_click(g_cursor_x, g_cursor_y)) {
            g_prev_btn = left;
            return;
        }
        int hit = wm_core_hit_test(&g_wm, g_cursor_x, g_cursor_y);
        g_press_win = -1;
        if (hit >= 0) {
            struct wm_window *w = wm_core_find(&g_wm, hit);
            if (w) {
                int oldf = wm_core_focused(&g_wm);
                int reg = wm_core_hit_region(&g_wm, hit, g_cursor_x, g_cursor_y);
                if (reg == WM_REGION_CLOSE) {
                    close_window_by_id(hit);
                } else if (reg == WM_REGION_MAXIMIZE) {
                    damage_win(hit);
                    (void)wm_core_maximize(&g_wm, hit, !w->maximized);
                    damage_win(hit);
                    g_dirty = 1;
                } else if (reg == WM_REGION_TITLE) {
                    (void)wm_core_focus(&g_wm, hit);
                    (void)wm_core_drag_start(&g_wm, hit, g_cursor_x, g_cursor_y);
                    focus_damage(oldf);
                    g_dirty = 1;
                } else if (reg == WM_REGION_CLIENT) {
                    (void)wm_core_focus(&g_wm, hit);
                    focus_damage(oldf);
                    struct comp_surf *s = surf_by_win(hit);
                    if (s) {
                        struct wl64_msg ev;
                        wl64_msg_ev_pointer_button(&ev, s->sid, 1u, 1u);
                        send_ev(s->conn, &ev);
                        g_press_win = hit;
                    }
                    g_dirty = 1;
                } else if (reg == WM_REGION_BORDER) {
                    (void)wm_core_focus(&g_wm, hit);
                    focus_damage(oldf);
                    int lx = g_cursor_x - w->x;
                    int ly = g_cursor_y - w->y;
                    int edge = 0;
                    if (lx < WM_BORDER) edge |= 1;
                    if (lx >= w->w - WM_BORDER) edge |= 2;
                    if (ly >= w->h - WM_BORDER) edge |= 4;
                    if (edge && !wm_core_tiling(&g_wm)) {
                        g_resize_win = hit;
                        g_resize_edge = edge;
                        g_resize_sx = g_cursor_x;
                        g_resize_sy = g_cursor_y;
                        g_resize_x0 = w->x;
                        g_resize_y0 = w->y;
                        g_resize_w0 = w->w;
                        g_resize_h0 = w->h;
                    }
                    g_dirty = 1;
                } else {
                    (void)wm_core_focus(&g_wm, hit);
                    focus_damage(oldf);
                    g_dirty = 1;
                }
            }
        }
    } else if (!left && g_prev_btn) {
        if (g_resize_win >= 0) {
            g_resize_win = -1;
            g_sync_sizes = 1;
            g_dirty = 1;
        } else if (g_wm.drag_id >= 0) {
            int did = g_wm.drag_id;
            (void)wm_core_drag_to(&g_wm, g_cursor_x, g_cursor_y);
            if (!wm_core_tiling(&g_wm)) {
                if (g_cursor_x <= 2) {
                    if (wm_core_snap(&g_wm, did, 1) == 0) g_sync_sizes = 1;
                } else if (g_cursor_x >= g_w - 3) {
                    if (wm_core_snap(&g_wm, did, 2) == 0) g_sync_sizes = 1;
                } else if (g_cursor_y <= 2) {
                    if (wm_core_snap(&g_wm, did, 3) == 0) g_sync_sizes = 1;
                }
            }
            damage_win(did);
            wm_core_drag_end(&g_wm);
            g_dirty = 1;
        } else if (g_press_win >= 0) {
            struct comp_surf *s = surf_by_win(g_press_win);
            if (s) {
                struct wl64_msg ev;
                wl64_msg_ev_pointer_button(&ev, s->sid, 1u, 0u);
                send_ev(s->conn, &ev);
            }
            g_press_win = -1;
            g_dirty = 1;
        }
    }
    g_prev_btn = left;
}

static void handle_key(u32 ascii, u32 pressed, int mods) {
    if (g_menu_open && !(mods & 4)) {
        if (pressed) {
            if (ascii == '1' || ascii == '\n') {
                damage_menu();
                spawn_app(1);
                g_menu_open = 0; g_dirty = 1;
                return;
            }
            if (ascii == '2') {
                damage_menu();
                spawn_app(0);
                g_menu_open = 0; g_dirty = 1;
                return;
            }
            if (ascii == 27) {
                damage_menu();
                g_menu_open = 0; g_dirty = 1;
                return;
            }
        }
    }
    if (mods & 4) {
        if (!pressed) return;
        int shift = (mods & 1) ? 1 : 0;
        if (ascii == ' ') {
            damage_menu();
            if (g_menu_open) g_menu_open = 0;
            else { g_menu_open = 1; g_menu_left = 0; }
            g_dirty = 1;
            return;
        }
        if (ascii == 't' || ascii == 'T') {
            (void)wm_core_set_tiling(&g_wm, !wm_core_tiling(&g_wm));
            g_menu_open = 0;
            damage_all_windows();
            g_sync_sizes = 1;
            g_dirty = 1;
            return;
        }
        if (ascii == 'o' || ascii == 'O') {
            (void)wm_core_cycle_layout(&g_wm);
            damage_all_windows();
            if (wm_core_tiling(&g_wm)) g_sync_sizes = 1;
            g_dirty = 1;
            return;
        }
        if (ascii == 'm' || ascii == 'M') {
            if (wm_core_tiling(&g_wm) && wm_core_swap_master(&g_wm) == 0) {
                damage_all_windows();
                g_sync_sizes = 1;
                g_dirty = 1;
            }
            return;
        }
        if (ascii >= '1' && ascii <= '4') {
            (void)wm_core_set_workspace(&g_wm, (int)(ascii - '1'));
            damage_full();
            g_sync_sizes = 1;
            g_dirty = 1;
            return;
        }
        if (ascii == 'q' || ascii == 'Q') {
            int f = wm_core_focused(&g_wm);
            if (f > 0) close_window_by_id(f);
            return;
        }
        if (ascii == 'f' || ascii == 'F') {
            int f = wm_core_focused(&g_wm);
            struct wm_window *w = wm_core_find(&g_wm, f);
            if (w && wm_core_fullscreen(&g_wm, f, !w->fullscreen) == 0) {
                /* tam ekran gecisi anlik (tam ekran flush pahalı) */
                anim_snap_window(f);
                damage_win(f);
                damage_rect(0, 0, g_w, g_h);
                g_sync_sizes = 1;
                g_dirty = 1;
            }
            return;
        }
        if (ascii == 's' || ascii == 'S') {
            int f = wm_core_focused(&g_wm);
            struct wm_window *w = wm_core_find(&g_wm, f);
            if (w && !wm_core_tiling(&g_wm)) {
                int next = w->snap_mode + 1;
                if (next > 3) next = 0;
                if (wm_core_snap(&g_wm, f, next) == 0) {
                    damage_win(f);
                    g_sync_sizes = 1;
                    g_dirty = 1;
                }
            }
            return;
        }
        if (ascii == '\t') {
            int oldf = wm_core_focused(&g_wm);
            (void)wm_core_cycle_focus(&g_wm);
            focus_damage(oldf);
            g_dirty = 1;
            return;
        }
        int mv = 16;
        int is_h = (ascii == 'h' || ascii == 'H');
        int is_l = (ascii == 'l' || ascii == 'L');
        int is_k = (ascii == 'k' || ascii == 'K');
        int is_j = (ascii == 'j' || ascii == 'J');
        if (!is_h && !is_l && !is_k && !is_j) return;
        int f = wm_core_focused(&g_wm);
        if (wm_core_tiling(&g_wm)) {
            if (shift && (is_h || is_l)) {
                if (wm_core_reorder_focus(&g_wm, is_h ? -1 : 1) == 0) {
                    damage_full();
                    g_sync_sizes = 1;
                    g_dirty = 1;
                }
            }
            return;
        }
        int changed = 0;
        if (shift) {
            if (is_h) changed = (wm_core_resize_focus(&g_wm, -mv, 0) == 0);
            else if (is_l) changed = (wm_core_resize_focus(&g_wm, mv, 0) == 0);
            else if (is_k) changed = (wm_core_resize_focus(&g_wm, 0, -mv) == 0);
            else if (is_j) changed = (wm_core_resize_focus(&g_wm, 0, mv) == 0);
            if (changed) { damage_win(f); g_sync_sizes = 1; g_dirty = 1; }
        } else {
            if (is_h) changed = (wm_core_move_focus(&g_wm, -mv, 0) == 0);
            else if (is_l) changed = (wm_core_move_focus(&g_wm, mv, 0) == 0);
            else if (is_k) changed = (wm_core_move_focus(&g_wm, 0, -mv) == 0);
            else if (is_j) changed = (wm_core_move_focus(&g_wm, 0, mv) == 0);
            if (changed) { damage_win(f); g_dirty = 1; }
        }
        return;
    }
    int f = wm_core_focused(&g_wm);
    if (f < 0) return;
    struct comp_surf *s = surf_by_win(f);
    if (!s) return;
    struct wl64_msg ev;
    wl64_msg_ev_key(&ev, s->sid, ascii, pressed);
    send_ev(s->conn, &ev);
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long srv = wl64_listen();
    if (srv != WL64_SERVER_ID) {
        u_puts("[WL64] comp listen fail\n");
        u_exit(2);
    }
    u32 info[4];
    if (u_display_info(info) != 1) {
        u_puts("[WL64] comp display info fail\n");
        u_exit(3);
    }
    g_w = (int)info[0];
    g_h = (int)info[1];
    g_stride = (int)(info[2] / 4u);
    long va = u_display_map();
    if (va < 0) {
        u_puts("[WL64] comp display map fail\n");
        u_exit(4);
    }
    g_fb = (u32 *)va;
    comp_zero(g_surfs, sizeof(g_surfs));
    wm_core_init(&g_wm, g_w, g_h);
    if (g_h > WM_PANEL_H) wm_core_set_work_area(&g_wm, 0, 0, g_w, g_h - WM_PANEL_H);
    g_cursor_x = g_w / 2;
    g_cursor_y = g_h / 2;
    g_last_ws = wm_core_workspace(&g_wm);
    g_cur_saved = 0;
    g_cursor_dirty = 0;
    g_dirty = 1;
    u_puts("[WL64] compositor ready\n");

    for (;;) {
        for (int k = 0; k < 8; k++) {
            struct wl64_msg m;
            int r = wl64_recv_msg(WL64_SERVER_ID, &m);
            if (r == 1) handle_ipc(&m);
            else break;
        }
        struct u_input_event ev[128];
        for (int batch = 0; batch < 2; batch++) {
            long n = u_input_read(ev, 128);
            if (n <= 0) break;
            for (long i = 0; i < n; i++) {
                if (ev[i].type == U_IN_PTR_MOVE) handle_pointer_move(ev[i].x, ev[i].y);
                else if (ev[i].type == U_IN_PTR_BTN) handle_pointer_btn(ev[i].code);
                else if (ev[i].type == U_IN_KEY_DOWN) handle_key(ev[i].code, 1, ev[i].x);
                else if (ev[i].type == U_IN_KEY_UP) handle_key(ev[i].code, 0, ev[i].x);
            }
            if (n < 128) break;
        }
        if (g_sync_sizes) {
            sync_client_sizes();
            g_sync_sizes = 0;
        }
        if (g_dirty) comp_redraw();
        else if (g_cursor_dirty) {
            cursor_update();
            g_cursor_dirty = 0;
        }
        u_sleep_ms(5);
    }
}
