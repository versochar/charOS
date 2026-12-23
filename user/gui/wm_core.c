/* M2A: wm_core pencere yoneticisi durum mantigi (cizimden bagimsiz). */
#include "wm_core.h"

static void wm_zero(void *p, unsigned long long n) {
    unsigned char *b = (unsigned char *)p;
    for (unsigned long long i = 0; i < n; i++) b[i] = 0;
}
static void wm_copy_title(char dst[WM_TITLE_MAX], const char *src) {
    int i = 0;
    if (src) {
        while (i < WM_TITLE_MAX - 1 && src[i]) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}

void wm_core_init(struct wm_core *wm, int screen_w, int screen_h) {
    if (!wm) return;
    wm_zero(wm, sizeof(*wm));
    wm->next_id = 1;
    wm->focus_id = -1;
    wm->drag_id = -1;
    wm->screen_w = screen_w > 0 ? screen_w : 1280;
    wm->screen_h = screen_h > 0 ? screen_h : 800;
    wm->work_x = 0;
    wm->work_y = 0;
    wm->work_w = wm->screen_w;
    wm->work_h = wm->screen_h;
    wm->ws = 0;
    wm->tiling = 0;
    wm->gap = WM_TILING_GAP;
    wm->layout = WM_LAYOUT_MASTER;
    wm->tile_count = 0;
}

static void wm_sync_order(struct wm_core *wm) {
    int old[WM_CORE_MAX];
    int oldn = wm->tile_count;
    if (oldn > WM_CORE_MAX) oldn = WM_CORE_MAX;
    for (int i = 0; i < oldn; i++) old[i] = wm->tile_order[i];
    int n = 0;
    for (int i = 0; i < oldn; i++) {
        struct wm_window *w = wm_core_find(wm, old[i]);
        if (w && w->used && w->ws == wm->ws && !w->minimized)
            wm->tile_order[n++] = old[i];
    }
    int add[WM_CORE_MAX], m = 0;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = &wm->wins[i];
        if (!w->used || w->ws != wm->ws || w->minimized) continue;
        int have = 0;
        for (int j = 0; j < n; j++) if (wm->tile_order[j] == w->id) { have = 1; break; }
        if (!have) add[m++] = w->id;
    }
    for (int i = 0; i < m; i++) {
        for (int j = i + 1; j < m; j++) {
            if (add[j] < add[i]) { int t = add[i]; add[i] = add[j]; add[j] = t; }
        }
    }
    for (int i = 0; i < m && n < WM_CORE_MAX; i++) wm->tile_order[n++] = add[i];
    wm->tile_count = n;
}

/* Hyprland benzeri tiling duzenleri: master-stack, dwindle, accordion. */
static void wm_apply_tiling(struct wm_core *wm) {
    if (!wm || !wm->tiling) return;
    wm_sync_order(wm);
    int n = wm->tile_count;
    if (n == 0) return;
    int gap = wm->gap > 0 ? wm->gap : WM_TILING_GAP;
    int wx = wm->work_x, wy = wm->work_y, ww = wm->work_w, wh = wm->work_h;
    if (wm->layout == WM_LAYOUT_DWINDLE) {
        int rx = wx + gap, ry = wy + gap;
        int rw = ww - 2 * gap, rh = wh - 2 * gap;
        if (rw < 32) rw = 32;
        if (rh < WM_TITLE_H + 8) rh = WM_TITLE_H + 8;
        for (int i = 0; i < n; i++) {
            struct wm_window *w = wm_core_find(wm, wm->tile_order[i]);
            if (!w) continue;
            if (i == n - 1) {
                w->x = rx; w->y = ry; w->w = rw; w->h = rh;
                break;
            }
            if (rw >= rh) {
                int half = (rw - gap) / 2;
                if (half < 32) half = 32;
                w->x = rx; w->y = ry; w->w = half; w->h = rh;
                rx += half + gap; rw -= half + gap;
            } else {
                int half = (rh - gap) / 2;
                if (half < WM_TITLE_H + 8) half = WM_TITLE_H + 8;
                w->x = rx; w->y = ry; w->w = rw; w->h = half;
                ry += half + gap; rh -= half + gap;
            }
        }
        return;
    }
    if (wm->layout == WM_LAYOUT_ACCORDION) {
        int total = ww - gap * (n + 1);
        int each = n > 0 ? total / n : total;
        if (each < 32) each = 32;
        for (int i = 0; i < n; i++) {
            struct wm_window *w = wm_core_find(wm, wm->tile_order[i]);
            if (!w) continue;
            w->x = wx + gap + i * (each + gap);
            w->y = wy + gap;
            w->w = each;
            w->h = wh - 2 * gap;
            if (w->h < WM_TITLE_H + 8) w->h = WM_TITLE_H + 8;
        }
        return;
    }
    /* master-stack: order[0] solda master, kalanlar sagda dikey yigin */
    struct wm_window *m = wm_core_find(wm, wm->tile_order[0]);
    if (!m) return;
    if (n == 1) {
        m->x = wx + gap; m->y = wy + gap;
        m->w = ww - 2 * gap; m->h = wh - 2 * gap;
        if (m->w < 32) m->w = 32;
        if (m->h < WM_TITLE_H + 8) m->h = WM_TITLE_H + 8;
        return;
    }
    int usable = ww - 3 * gap;
    int master_w = usable * 55 / 100;
    int stack_w = usable - master_w;
    if (master_w < 32) master_w = 32;
    if (stack_w < 32) stack_w = 32;
    m->x = wx + gap; m->y = wy + gap;
    m->w = master_w; m->h = wh - 2 * gap;
    int sx = wx + 2 * gap + master_w;
    int stack_h = wh - 2 * gap;
    int scount = n - 1;
    int each_h = (stack_h - gap * (scount - 1)) / scount;
    if (each_h < WM_TITLE_H + 8) each_h = WM_TITLE_H + 8;
    for (int i = 1; i < n; i++) {
        struct wm_window *w = wm_core_find(wm, wm->tile_order[i]);
        if (!w) continue;
        w->x = sx;
        w->y = wy + gap + (i - 1) * (each_h + gap);
        w->w = stack_w;
        w->h = each_h;
    }
}

void wm_core_set_work_area(struct wm_core *wm, int x, int y, int w, int h) {
    if (!wm) return;
    if (w <= 0) { x = 0; w = wm->screen_w; }
    if (h <= 0) { y = 0; h = wm->screen_h; }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > wm->screen_w) w = wm->screen_w - x;
    if (y + h > wm->screen_h) h = wm->screen_h - y;
    if (w <= 0) { x = 0; w = wm->screen_w; }
    if (h <= 0) { y = 0; h = wm->screen_h; }
    wm->work_x = x; wm->work_y = y; wm->work_w = w; wm->work_h = h;
}

struct wm_window *wm_core_find(struct wm_core *wm, int id) {
    if (!wm || id <= 0) return 0;
    for (int i = 0; i < WM_CORE_MAX; i++)
        if (wm->wins[i].used && wm->wins[i].id == id) return &wm->wins[i];
    return 0;
}

static struct wm_window *wm_find_const(const struct wm_core *wm, int id) {
    if (!wm || id <= 0) return 0;
    for (int i = 0; i < WM_CORE_MAX; i++)
        if (wm->wins[i].used && wm->wins[i].id == id) return (struct wm_window *)&wm->wins[i];
    return 0;
}

int wm_core_focused(const struct wm_core *wm) { return wm ? wm->focus_id : -1; }
int wm_core_count(const struct wm_core *wm) {
    if (!wm) return 0;
    int n = 0;
    for (int i = 0; i < WM_CORE_MAX; i++) if (wm->wins[i].used) n++;
    return n;
}
int wm_core_minimized(const struct wm_core *wm, int id) {
    struct wm_window *w = wm_find_const(wm, id);
    return w ? w->minimized : -1;
}
int wm_core_conn_of(const struct wm_core *wm, int id) {
    struct wm_window *w = wm_find_const(wm, id);
    return w ? w->conn : -1;
}

int wm_core_focus_top(struct wm_core *wm) {
    if (!wm) return -1;
    int best = -1, bestz = -2147483647;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = &wm->wins[i];
        if (!w->used || w->minimized || w->ws != wm->ws) continue;
        if (w->z > bestz) { bestz = w->z; best = w->id; }
    }
    for (int i = 0; i < WM_CORE_MAX; i++) wm->wins[i].focused = 0;
    wm->focus_id = best;
    if (best >= 0) {
        struct wm_window *w = wm_core_find(wm, best);
        if (w) { w->focused = 1; w->z = wm->z_top++; }
    }
    return best;
}

int wm_core_focus(struct wm_core *wm, int id) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w || w->minimized) return -1;
    if (wm->focus_id == id) return 0;
    struct wm_window *old = wm_core_find(wm, wm->focus_id);
    if (old) old->focused = 0;
    wm->focus_id = id;
    w->focused = 1;
    w->z = wm->z_top++;
    return 0;
}

int wm_core_open(struct wm_core *wm, int conn, int shm_id, int x, int y, int w, int h, const char *title) {
    if (!wm || w < 32 || h < WM_TITLE_H + 8) return -1;
    int slot = -1;
    for (int i = 0; i < WM_CORE_MAX; i++) if (!wm->wins[i].used) { slot = i; break; }
    if (slot < 0) return -1;
    struct wm_window *win = &wm->wins[slot];
    wm_zero(win, sizeof(*win));
    win->used = 1;
    win->id = wm->next_id++;
    win->conn = conn;
    win->shm_id = shm_id;
    win->x = x; win->y = y; win->w = w; win->h = h;
    win->sx = x; win->sy = y; win->sw = w; win->sh = h;
    win->fx = x; win->fy = y; win->fw = w; win->fh = h;
    win->ws = wm->ws;
    win->mapped = 1;
    win->minw = 32; win->minh = WM_TITLE_H + 8;
    win->maxw = 0; win->maxh = 0;
    win->z = wm->z_top++;
    wm_copy_title(win->title, title ? title : "");
    (void)wm_core_focus(wm, win->id);
    if (wm->tiling) wm_apply_tiling(wm);
    return win->id;
}

int wm_core_close(struct wm_core *wm, int id) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w) return -1;
    if (wm->drag_id == id) wm->drag_id = -1;
    if (wm->focus_id == id) {
        wm->focus_id = -1;
        wm_zero(w, sizeof(*w));
        (void)wm_core_focus_top(wm);
    } else {
        wm_zero(w, sizeof(*w));
    }
    if (wm->tiling) wm_apply_tiling(wm);
    return 0;
}

int wm_core_minimize(struct wm_core *wm, int id, int on) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w) return -1;
    if (on) {
        if (w->minimized) return 0;
        w->minimized = 1;
        if (wm->drag_id == id) wm->drag_id = -1;
        if (wm->focus_id == id) {
            w->focused = 0;
            wm->focus_id = -1;
            (void)wm_core_focus_top(wm);
        }
        if (wm->tiling) wm_apply_tiling(wm);
        return 0;
    }
    if (!w->minimized) return 0;
    w->minimized = 0;
    (void)wm_core_focus(wm, id);
    if (wm->tiling) wm_apply_tiling(wm);
    return 0;
}

int wm_core_maximize(struct wm_core *wm, int id, int on) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w) return -1;
    if (wm->tiling || w->fullscreen || w->snap_mode) return -1;
    if (on && !w->maximized) {
        w->sx = w->x; w->sy = w->y; w->sw = w->w; w->sh = w->h;
        w->x = wm->work_x; w->y = wm->work_y;
        w->w = wm->work_w; w->h = wm->work_h;
        w->maximized = 1;
        if (wm->drag_id == id) wm->drag_id = -1;
    } else if (!on && w->maximized) {
        w->x = w->sx; w->y = w->sy; w->w = w->sw; w->h = w->sh;
        w->maximized = 0;
    }
    return 0;
}

int wm_core_fullscreen(struct wm_core *wm, int id, int on) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w) return -1;
    if (wm->tiling || w->minimized) return -1;
    if (on) {
        if (w->fullscreen) return 0;
        w->sx = w->x; w->sy = w->y; w->sw = w->w; w->sh = w->h;
        w->maximized = 0;
        w->snap_mode = 0;
        w->fullscreen = 1;
        w->x = 0; w->y = 0;
        w->w = wm->screen_w; w->h = wm->screen_h;
        if (wm->drag_id == id) wm->drag_id = -1;
        (void)wm_core_focus(wm, id);
        w->z = wm->z_top++;
    } else if (w->fullscreen) {
        w->x = w->sx; w->y = w->sy; w->w = w->sw; w->h = w->sh;
        w->fullscreen = 0;
    }
    return 0;
}

int wm_core_snap(struct wm_core *wm, int id, int mode) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w) return -1;
    if (wm->tiling || w->fullscreen || w->minimized) return -1;
    if (mode < 0 || mode > 3) return -1;
    if (mode == 0) {
        if (!w->snap_mode) return 0;
        w->x = w->sx; w->y = w->sy; w->w = w->sw; w->h = w->sh;
        w->snap_mode = 0;
        return 0;
    }
    if (w->maximized) return -1;
    if (!w->snap_mode) {
        w->sx = w->x; w->sy = w->y; w->sw = w->w; w->sh = w->h;
    }
    if (mode == 1) {
        w->x = wm->work_x; w->y = wm->work_y;
        w->w = wm->work_w / 2; w->h = wm->work_h;
    } else if (mode == 2) {
        int half = wm->work_w / 2;
        w->x = wm->work_x + half; w->y = wm->work_y;
        w->w = wm->work_w - half; w->h = wm->work_h;
    } else {
        w->x = wm->work_x; w->y = wm->work_y;
        w->w = wm->work_w; w->h = wm->work_h;
    }
    if (w->w < w->minw) w->w = w->minw;
    if (w->h < w->minh) w->h = w->minh;
    w->snap_mode = mode;
    if (wm->drag_id == id) wm->drag_id = -1;
    (void)wm_core_focus(wm, id);
    w->z = wm->z_top++;
    return 0;
}

int wm_core_fullscreen_active(const struct wm_core *wm) {
    if (!wm) return 0;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = wm_find_const(wm, wm->wins[i].id);
        if (w && w->used && w->fullscreen && !w->minimized && w->ws == wm->ws)
            return 1;
    }
    return 0;
}

int wm_core_move(struct wm_core *wm, int id, int x, int y) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w || w->maximized || w->fullscreen || w->snap_mode || wm->tiling) return -1;
    w->x = x; w->y = y;
    w->fx = x; w->fy = y;
    return 0;
}

int wm_core_resize(struct wm_core *wm, int id, int w, int h) {
    struct wm_window *win = wm_core_find(wm, id);
    if (!wm || !win || win->maximized || win->fullscreen || win->snap_mode || wm->tiling) return -1;
    if (w <= 0 || h <= 0) return -1;
    if (w < win->minw) w = win->minw;
    if (h < win->minh) h = win->minh;
    if (win->maxw > 0 && w > win->maxw) w = win->maxw;
    if (win->maxh > 0 && h > win->maxh) h = win->maxh;
    win->w = w; win->h = h;
    win->fw = w; win->fh = h;
    return 0;
}

int wm_core_set_title(struct wm_core *wm, int id, const char *title) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w) return -1;
    wm_copy_title(w->title, title);
    return 0;
}

int wm_core_raise(struct wm_core *wm, int id) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w) return -1;
    w->z = wm->z_top++;
    return 0;
}

int wm_core_lower(struct wm_core *wm, int id) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w) return -1;
    int minz = w->z;
    for (int i = 0; i < WM_CORE_MAX; i++)
        if (wm->wins[i].used && wm->wins[i].id != id && wm->wins[i].z < minz)
            minz = wm->wins[i].z;
    w->z = minz - 1;
    return 0;
}

int wm_core_hit_test(const struct wm_core *wm, int x, int y) {
    if (!wm) return -1;
    int best = -1, bestz = -2147483647;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = wm_find_const(wm, wm->wins[i].id);
        if (!w || !w->used || w->minimized || w->ws != wm->ws) continue;
        if (x < w->x || y < w->y || x >= w->x + w->w || y >= w->y + w->h) continue;
        if (w->z > bestz) { bestz = w->z; best = w->id; }
    }
    return best;
}

int wm_core_hit_region(const struct wm_core *wm, int id, int x, int y) {
    struct wm_window *w = wm_find_const(wm, id);
    if (!w || !w->used) return WM_REGION_NONE;
    if (x < w->x || y < w->y || x >= w->x + w->w || y >= w->y + w->h)
        return WM_REGION_NONE;
    if (w->fullscreen) return WM_REGION_CLIENT;
    int lx = x - w->x, ly = y - w->y;
    int close_x0 = w->w - (WM_BTN + WM_BTN_PAD);
    int close_x1 = w->w - WM_BTN_PAD;
    int max_x0 = w->w - (2 * WM_BTN + 2 * WM_BTN_PAD);
    int max_x1 = w->w - (WM_BTN + 2 * WM_BTN_PAD);
    if (ly >= WM_BTN_PAD && ly < WM_BTN_PAD + WM_BTN) {
        if (lx >= close_x0 && lx < close_x1) return WM_REGION_CLOSE;
        if (lx >= max_x0 && lx < max_x1) return WM_REGION_MAXIMIZE;
    }
    if (ly < WM_TITLE_H) return WM_REGION_TITLE;
    if (lx < WM_BORDER || lx >= w->w - WM_BORDER ||
        ly >= w->h - WM_BORDER) return WM_REGION_BORDER;
    return WM_REGION_CLIENT;
}

int wm_core_drag_start(struct wm_core *wm, int id, int x, int y) {
    struct wm_window *w = wm_core_find(wm, id);
    if (!wm || !w || w->minimized || w->maximized || w->fullscreen || w->snap_mode || wm->tiling) return -1;
    if (wm_core_focus(wm, id) != 0) return -1;
    wm->drag_id = id;
    wm->drag_dx = x - w->x;
    wm->drag_dy = y - w->y;
    return 0;
}

int wm_core_drag_to(struct wm_core *wm, int x, int y) {
    if (!wm || wm->drag_id < 0) return -1;
    struct wm_window *w = wm_core_find(wm, wm->drag_id);
    if (!w) { wm->drag_id = -1; return -1; }
    w->x = x - wm->drag_dx;
    w->y = y - wm->drag_dy;
    w->fx = w->x; w->fy = w->y;
    return 0;
}

void wm_core_drag_end(struct wm_core *wm) {
    if (wm) wm->drag_id = -1;
}

int wm_core_zlist(const struct wm_core *wm, int *out, int max) {
    if (!wm || !out || max <= 0) return 0;
    int ids[WM_CORE_MAX], n = 0;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = wm_find_const(wm, wm->wins[i].id);
        if (!w || !w->used || w->minimized || w->ws != wm->ws) continue;
        ids[n++] = i;
    }
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (wm->wins[ids[j]].z < wm->wins[ids[i]].z) {
                int t = ids[i]; ids[i] = ids[j]; ids[j] = t;
            }
        }
    }
    int k = 0;
    for (int i = 0; i < n && k < max; i++) out[k++] = wm->wins[ids[i]].id;
    return k;
}

int wm_core_workspace(const struct wm_core *wm) { return wm ? wm->ws : 0; }

int wm_core_set_workspace(struct wm_core *wm, int ws) {
    if (!wm || ws < 0 || ws >= WM_WORKSPACES) return -1;
    if (wm->ws == ws) return 0;
    wm->ws = ws;
    wm->drag_id = -1;
    for (int i = 0; i < WM_CORE_MAX; i++) wm->wins[i].focused = 0;
    wm->focus_id = -1;
    (void)wm_core_focus_top(wm);
    if (wm->tiling) wm_apply_tiling(wm);
    return 0;
}

int wm_core_tiling(const struct wm_core *wm) { return wm ? wm->tiling : 0; }

int wm_core_set_tiling(struct wm_core *wm, int on) {
    if (!wm) return -1;
    on = on ? 1 : 0;
    if (wm->tiling == on) return 0;
    if (on) {
        for (int i = 0; i < WM_CORE_MAX; i++) {
            struct wm_window *w = &wm->wins[i];
            if (!w->used) continue;
            if (w->fullscreen || w->snap_mode) {
                w->x = w->sx; w->y = w->sy; w->w = w->sw; w->h = w->sh;
                w->fullscreen = 0; w->snap_mode = 0;
            }
            w->fx = w->x; w->fy = w->y; w->fw = w->w; w->fh = w->h;
            w->maximized = 0;
        }
        wm->tiling = 1;
        wm->drag_id = -1;
        wm->tile_count = 0;
        wm_apply_tiling(wm);
    } else {
        wm->tiling = 0;
        wm->drag_id = -1;
        wm->tile_count = 0;
        for (int i = 0; i < WM_CORE_MAX; i++) {
            struct wm_window *w = &wm->wins[i];
            if (!w->used) continue;
            w->x = w->fx; w->y = w->fy; w->w = w->fw; w->h = w->fh;
            w->maximized = 0;
            w->fullscreen = 0;
            w->snap_mode = 0;
        }
    }
    return 0;
}

int wm_core_layout(const struct wm_core *wm) { return wm ? wm->layout : WM_LAYOUT_MASTER; }

int wm_core_set_layout(struct wm_core *wm, int layout) {
    if (!wm || layout < WM_LAYOUT_MASTER || layout > WM_LAYOUT_ACCORDION) return -1;
    wm->layout = layout;
    if (wm->tiling) wm_apply_tiling(wm);
    return 0;
}

int wm_core_cycle_layout(struct wm_core *wm) {
    if (!wm) return -1;
    int next = wm->layout + 1;
    if (next > WM_LAYOUT_ACCORDION) next = WM_LAYOUT_MASTER;
    return wm_core_set_layout(wm, next);
}

int wm_core_swap_master(struct wm_core *wm) {
    if (!wm || !wm->tiling) return -1;
    wm_sync_order(wm);
    if (wm->tile_count < 2) return -1;
    int idx = -1;
    for (int i = 0; i < wm->tile_count; i++)
        if (wm->tile_order[i] == wm->focus_id) { idx = i; break; }
    if (idx <= 0) idx = 1;
    int t = wm->tile_order[0];
    wm->tile_order[0] = wm->tile_order[idx];
    wm->tile_order[idx] = t;
    wm_apply_tiling(wm);
    return 0;
}

int wm_core_reorder_focus(struct wm_core *wm, int dir) {
    if (!wm || !wm->tiling || dir == 0) return -1;
    wm_sync_order(wm);
    if (wm->tile_count < 2) return -1;
    int idx = -1;
    for (int i = 0; i < wm->tile_count; i++)
        if (wm->tile_order[i] == wm->focus_id) { idx = i; break; }
    if (idx < 0) return -1;
    int target = idx + (dir > 0 ? 1 : -1);
    if (target < 0 || target >= wm->tile_count) return -1;
    int t = wm->tile_order[idx];
    wm->tile_order[idx] = wm->tile_order[target];
    wm->tile_order[target] = t;
    wm_apply_tiling(wm);
    return 0;
}

int wm_core_move_focus(struct wm_core *wm, int dx, int dy) {
    if (!wm || wm->tiling) return -1;
    struct wm_window *w = wm_core_find(wm, wm->focus_id);
    if (!w) return -1;
    return wm_core_move(wm, w->id, w->x + dx, w->y + dy);
}

int wm_core_resize_focus(struct wm_core *wm, int dw, int dh) {
    if (!wm || wm->tiling) return -1;
    struct wm_window *w = wm_core_find(wm, wm->focus_id);
    if (!w) return -1;
    return wm_core_resize(wm, w->id, w->w + dw, w->h + dh);
}

int wm_core_cycle_focus(struct wm_core *wm) {
    if (!wm) return -1;
    int ids[WM_CORE_MAX], n = 0;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        struct wm_window *w = &wm->wins[i];
        if (!w->used || w->minimized || w->ws != wm->ws) continue;
        ids[n++] = w->id;
    }
    if (n == 0) return -1;
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (wm_core_find(wm, ids[j])->z < wm_core_find(wm, ids[i])->z) {
                int t = ids[i]; ids[i] = ids[j]; ids[j] = t;
            }
        }
    }
    int idx = 0;
    for (int i = 0; i < n; i++) if (ids[i] == wm->focus_id) { idx = i; break; }
    int next = ids[(idx + 1) % n];
    (void)wm_core_focus(wm, next);
    return next;
}
