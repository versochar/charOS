/* charOS i3 uyarlamasi: i3 4.25 (third_party/i3) agac/calisma-alani/düzen
 * modelinden uyarlanmis, cizimden bagimsiz pencere yoneticisi cekirdegi.
 * Orijinal i3: (c) 2009 Michael Stapelberg ve katkicilar, BSD lisansi.
 * Bu dosya i3'un Con/Workspace/layout/move/resize kavramlarini X11 ve
 * xcb'den bagimsiz olarak charOS wl64 yuzeylerine uyarlar. */
#ifndef CHAROS_I3_CORE_H
#define CHAROS_I3_CORE_H

#define I3_MAX_CONS        160
#define I3_MAX_WORKSPACES  10
#define I3_MAX_OUTPUTS     4
#define I3_BORDER          2
#define I3_TITLE_H         18
#define I3_TAB_H           18
#define I3_BAR_H           24
#define I3_TITLE_MAX       32
#define I3_MARK_MAX        24
#define I3_FLOAT_STEP      16
#define I3_FLOAT_MIN_W     80
#define I3_FLOAT_MIN_H     60

enum i3_con_type {
    I3_CT_ROOT = 0,
    I3_CT_OUTPUT = 1,
    I3_CT_WORKSPACE = 2,
    I3_CT_CON = 3,
    I3_CT_FLOATING = 4
};

enum i3_layout {
    I3_L_DEFAULT = 0,
    I3_L_STACKED = 1,
    I3_L_TABBED = 2,
    I3_L_DOCKAREA = 3,
    I3_L_OUTPUT = 4,
    I3_L_SPLITV = 5,
    I3_L_SPLITH = 6
};

enum i3_dir {
    I3_LEFT = 0,
    I3_RIGHT = 1,
    I3_UP = 2,
    I3_DOWN = 3
};

enum i3_region {
    I3_REGION_NONE = 0,
    I3_REGION_CLIENT = 1,
    I3_REGION_TITLE = 2,
    I3_REGION_CLOSE = 3,
    I3_REGION_BORDER = 4,
    I3_REGION_TAB = 5
};

#define I3_EDGE_LEFT   1
#define I3_EDGE_RIGHT  2
#define I3_EDGE_TOP    4
#define I3_EDGE_BOTTOM 8

struct i3_rect {
    int x, y, w, h;
};

struct i3_con {
    int used;
    int type;
    int layout;
    int parent;
    int first_child;
    int last_child;
    int next_sib;
    int prev_sib;
    int win_id;          /* >0: pencere yapragi */
    int percent;         /* kardesler arasindaki agirlik (1..100) */
    int focused_child;
    int floating;
    int fullscreen;
    int visible;
    int z;
    /* floating kapatilinca eski konteynerine donus bilgisi */
    int float_parent;
    int float_sib;       /* orijinal sonraki kardes (varsa) */
    int float_prev;      /* orijinal onceki kardes (varsa) */
    int float_after;
    int float_percent;
    int float_layout;
    int scratchpad;      /* gizli scratchpad penceresi */
    struct i3_rect rect;         /* hesaplanan dis cerceve */
    struct i3_rect floating_rect;
    char title[I3_TITLE_MAX];
    char mark[I3_MARK_MAX];
};

struct i3_wm {
    struct i3_con cons[I3_MAX_CONS];
    int root;
    int output;           /* ilk cikis konteyneri (geriye uyumluluk) */
    int output_cons[I3_MAX_OUTPUTS];
    char output_names[I3_MAX_OUTPUTS][16];
    int output_ws[I3_MAX_OUTPUTS];
    int noutputs;
    int focused_output;
    int workspaces[I3_MAX_WORKSPACES];
    int current_ws;
    int focused;          /* odakli yaprak con indeksi, yoksa -1 */
    int next_split;       /* yeni pencere icin L_SPLITH / L_SPLITV */
    int mode;             /* 0 normal, 1 resize modu */
    int screen_w, screen_h;
    int bar_h;
    int bar_top;
    int gap_inner, gap_outer;
    int work_x, work_y, work_w, work_h;
    int last_ws_focus[I3_MAX_WORKSPACES];
    int last_tiled_focus;
    int last_floating_focus;
    int z_top;
};

void i3_init(struct i3_wm *wm, int screen_w, int screen_h, int bar_h);
void i3_set_screen(struct i3_wm *wm, int screen_w, int screen_h, int bar_h);
void i3_set_bar(struct i3_wm *wm, int bar_h, int at_top);
void i3_set_gaps(struct i3_wm *wm, int inner, int outer);
void i3_set_workspace_layout(struct i3_wm *wm, int layout);
void i3_apply_workspace_layout(struct i3_wm *wm, int layout);

/* pencere yasam dongusu */
int i3_open_window(struct i3_wm *wm, int win_id, const char *title, int w, int h);
int i3_close_window(struct i3_wm *wm, int win_id);
int i3_find_window(const struct i3_wm *wm, int win_id);
int i3_window_workspace(const struct i3_wm *wm, int win_id);
int i3_set_title(struct i3_wm *wm, int win_id, const char *title);

/* odak ve gezinme */
int i3_focus_window(struct i3_wm *wm, int win_id);
int i3_focused_window(const struct i3_wm *wm);
int i3_focused_con(const struct i3_wm *wm);
int i3_focus_direction(struct i3_wm *wm, int dir);
int i3_focus_parent(struct i3_wm *wm);
int i3_focus_mode_toggle(struct i3_wm *wm);

/* tasima / duzen / resize (i3 komutlari) */
int i3_move_direction(struct i3_wm *wm, int dir);
int i3_split(struct i3_wm *wm, int layout);
int i3_layout_toggle(struct i3_wm *wm);
int i3_set_layout(struct i3_wm *wm, int layout);
int i3_toggle_floating(struct i3_wm *wm);
int i3_toggle_fullscreen(struct i3_wm *wm);
int i3_fullscreen_active(const struct i3_wm *wm);
int i3_resize(struct i3_wm *wm, int dir, int delta);
int i3_move_floating(struct i3_wm *wm, int win_id, int x, int y);
int i3_resize_floating_edge(struct i3_wm *wm, int win_id, int edge, int dx, int dy);
int i3_swap_windows(struct i3_wm *wm, int win_a, int win_b);

/* marks + scratchpad */
int i3_set_mark(struct i3_wm *wm, int win_id, const char *mark);
int i3_unmark(struct i3_wm *wm, const char *mark);
int i3_find_mark(const struct i3_wm *wm, const char *mark);
int i3_move_to_scratchpad(struct i3_wm *wm);
int i3_scratchpad_show(struct i3_wm *wm);
int i3_scratchpad_visible(const struct i3_wm *wm);

/* calisma alanlari */
int i3_workspace_switch(struct i3_wm *wm, int ws_num);
int i3_workspace_current(const struct i3_wm *wm);
int i3_workspace_used(const struct i3_wm *wm, int ws_num);
int i3_move_to_workspace(struct i3_wm *wm, int ws_num);
/* coklu sanal cikis (monitor) modeli */
int i3_add_output(struct i3_wm *wm, const char *name);
int i3_focus_output(struct i3_wm *wm, int idx);
int i3_move_workspace_to_output(struct i3_wm *wm, int out_idx);
int i3_output_count(const struct i3_wm *wm);
int i3_output_con(const struct i3_wm *wm, int idx);
const char *i3_output_name(const struct i3_wm *wm, int idx);
int i3_output_workspace(const struct i3_wm *wm, int idx);
int i3_workspace_output(const struct i3_wm *wm, int ws_num);
int i3_output_rect(const struct i3_wm *wm, int idx, struct i3_rect *r);

/* geometri / cizim yardimcilari */
int i3_layout(struct i3_wm *wm);
int i3_visible_cons(struct i3_wm *wm, int *out, int max);
int i3_window_frame(const struct i3_wm *wm, int win_id, struct i3_rect *frame,
                    int *floating, int *fullscreen, int *focused);
int i3_client_rect(const struct i3_wm *wm, int win_id, struct i3_rect *client);
int i3_hit_test(struct i3_wm *wm, int x, int y, int *out_region, int *out_edge,
                int *out_con);

#endif /* CHAROS_I3_CORE_H */
