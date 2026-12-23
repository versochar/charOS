/* M2A: charOS 64-bit pencere yoneticisi cekirdek mantigi (host test edilebilir).
 * Cizim/IO yapmaz; pencere listesi, z-sirasi, odak, hit-test, tasima,
 * maximize/minimize ve geometri durumunu yonetir. */
#ifndef CHAROS_USER_WM_CORE_H
#define CHAROS_USER_WM_CORE_H

#define WM_CORE_MAX     16
#define WM_TITLE_H      18
#define WM_BORDER       1
#define WM_BTN          14
#define WM_BTN_PAD      2
#define WM_TITLE_MAX    32
#define WM_WORKSPACES   4
#define WM_TILING_GAP   8
#define WM_PANEL_H      28
#define WM_LAYOUT_MASTER    0
#define WM_LAYOUT_DWINDLE   1
#define WM_LAYOUT_ACCORDION 2

enum wm_region {
    WM_REGION_NONE = 0,
    WM_REGION_CLIENT = 1,
    WM_REGION_TITLE = 2,
    WM_REGION_CLOSE = 3,
    WM_REGION_MAXIMIZE = 4,
    WM_REGION_BORDER = 5
};

struct wm_window {
    int used;
    int id;
    int conn;
    int shm_id;
    int x, y, w, h;
    int sx, sy, sw, sh;
    int mapped;
    int focused;
    int minimized;
    int maximized;
    int fullscreen;
    int snap_mode; /* 0 yok, 1 sol yari, 2 sag yari, 3 calisma alani */
    int z;
    int ws;
    int fx, fy, fw, fh; /* floating geometri (tiling kapaninca geri yuklenir) */
    int minw, minh, maxw, maxh;
    char title[WM_TITLE_MAX];
};

struct wm_core {
    struct wm_window wins[WM_CORE_MAX];
    int next_id;
    int focus_id;
    int z_top;
    int drag_id;
    int drag_dx, drag_dy;
    int screen_w, screen_h;
    int work_x, work_y, work_w, work_h;
    int ws;
    int tiling;
    int gap;
    int layout;
    int tile_order[WM_CORE_MAX];
    int tile_count;
};

void wm_core_init(struct wm_core *wm, int screen_w, int screen_h);
void wm_core_set_work_area(struct wm_core *wm, int x, int y, int w, int h);
struct wm_window *wm_core_find(struct wm_core *wm, int id);
int wm_core_open(struct wm_core *wm, int conn, int shm_id, int x, int y, int w, int h, const char *title);
int wm_core_close(struct wm_core *wm, int id);
int wm_core_focus(struct wm_core *wm, int id);
int wm_core_focus_top(struct wm_core *wm);
int wm_core_focused(const struct wm_core *wm);
int wm_core_minimize(struct wm_core *wm, int id, int on);
int wm_core_maximize(struct wm_core *wm, int id, int on);
int wm_core_fullscreen(struct wm_core *wm, int id, int on);
int wm_core_snap(struct wm_core *wm, int id, int mode);
int wm_core_fullscreen_active(const struct wm_core *wm);
int wm_core_move(struct wm_core *wm, int id, int x, int y);
int wm_core_resize(struct wm_core *wm, int id, int w, int h);
int wm_core_set_title(struct wm_core *wm, int id, const char *title);
int wm_core_raise(struct wm_core *wm, int id);
int wm_core_lower(struct wm_core *wm, int id);
int wm_core_hit_test(const struct wm_core *wm, int x, int y);
int wm_core_hit_region(const struct wm_core *wm, int id, int x, int y);
int wm_core_drag_start(struct wm_core *wm, int id, int x, int y);
int wm_core_drag_to(struct wm_core *wm, int x, int y);
void wm_core_drag_end(struct wm_core *wm);
int wm_core_zlist(const struct wm_core *wm, int *out, int max);
int wm_core_count(const struct wm_core *wm);
int wm_core_minimized(const struct wm_core *wm, int id);
int wm_core_conn_of(const struct wm_core *wm, int id);
/* M3: Hyprland benzeri master-stack tiling + calisma alanlari */
int wm_core_workspace(const struct wm_core *wm);
int wm_core_set_workspace(struct wm_core *wm, int ws);
int wm_core_tiling(const struct wm_core *wm);
int wm_core_set_tiling(struct wm_core *wm, int on);
int wm_core_cycle_focus(struct wm_core *wm);
int wm_core_layout(const struct wm_core *wm);
int wm_core_set_layout(struct wm_core *wm, int layout);
int wm_core_cycle_layout(struct wm_core *wm);
int wm_core_swap_master(struct wm_core *wm);
int wm_core_reorder_focus(struct wm_core *wm, int dir);
int wm_core_move_focus(struct wm_core *wm, int dx, int dy);
int wm_core_resize_focus(struct wm_core *wm, int dw, int dh);

#endif /* CHAROS_USER_WM_CORE_H */
