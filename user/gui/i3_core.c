/* charOS i3 uyarlamasi: i3 4.25 agac/calisma-alani/düzen çekirdegi.
 * Upstream: third_party/i3 (src/tree.c, src/workspace.c, src/move.c,
 * src/resize.c, src/con.c, include/data.h). X11/xcb bagimliliklari
 * cikarilip charOS wl64 yuzeylerine uyarlandi. */
#include "i3_core.h"

static void i3_zero(void *p, unsigned long n) {
    unsigned char *b = (unsigned char *)p;
    for (unsigned long i = 0; i < n; i++) b[i] = 0;
}
static void i3_copy_title(char *dst, const char *src) {
    int i = 0;
    if (src) {
        while (i < I3_TITLE_MAX - 1 && src[i]) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}
static void i3_copy_mark(char *dst, const char *src) {
    int i = 0;
    if (src) {
        while (i < I3_MARK_MAX - 1 && src[i]) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}
static int str_eq_mark(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static int con_alloc(struct i3_wm *wm, int type, int layout) {
    for (int i = 0; i < I3_MAX_CONS; i++) {
        if (wm->cons[i].used) continue;
        struct i3_con *c = &wm->cons[i];
        i3_zero(c, sizeof(*c));
        c->used = 1;
        c->type = type;
        c->layout = layout;
        c->parent = -1;
        c->first_child = -1;
        c->last_child = -1;
        c->next_sib = -1;
        c->prev_sib = -1;
        c->percent = 100;
        c->focused_child = -1;
        c->float_parent = -1;
        c->float_sib = -1;
        c->float_prev = -1;
        c->float_layout = I3_L_DEFAULT;
        c->z = 0;
        return i;
    }
    return -1;
}

static void link_child(struct i3_wm *wm, int parent, int child) {
    struct i3_con *p = &wm->cons[parent];
    struct i3_con *c = &wm->cons[child];
    c->parent = parent;
    c->next_sib = -1;
    c->prev_sib = p->last_child;
    if (p->last_child >= 0) wm->cons[p->last_child].next_sib = child;
    else p->first_child = child;
    p->last_child = child;
}

static void unlink_child(struct i3_wm *wm, int child) {
    struct i3_con *c = &wm->cons[child];
    int p = c->parent;
    if (p < 0) return;
    struct i3_con *par = &wm->cons[p];
    if (c->prev_sib >= 0) wm->cons[c->prev_sib].next_sib = c->next_sib;
    else par->first_child = c->next_sib;
    if (c->next_sib >= 0) wm->cons[c->next_sib].prev_sib = c->prev_sib;
    else par->last_child = c->prev_sib;
    if (par->focused_child == child) par->focused_child = -1;
    c->parent = -1;
    c->prev_sib = -1;
    c->next_sib = -1;
}

/* oldc'nin parent icindeki yerini/percentini newc alir */
static void replace_child(struct i3_wm *wm, int parent, int oldc, int newc) {
    struct i3_con *p = &wm->cons[parent];
    struct i3_con *o = &wm->cons[oldc];
    struct i3_con *n = &wm->cons[newc];
    int prev = o->prev_sib, next = o->next_sib;
    n->parent = parent;
    n->prev_sib = prev;
    n->next_sib = next;
    if (prev >= 0) wm->cons[prev].next_sib = newc;
    else p->first_child = newc;
    if (next >= 0) wm->cons[next].prev_sib = newc;
    else p->last_child = newc;
    n->percent = o->percent;
    if (p->focused_child == oldc) p->focused_child = newc;
    o->parent = -1;
    o->prev_sib = -1;
    o->next_sib = -1;
}

static int is_leaf(const struct i3_wm *wm, int idx) {
    return idx >= 0 && idx < I3_MAX_CONS && wm->cons[idx].used &&
           wm->cons[idx].win_id > 0;
}

static int workspace_of(struct i3_wm *wm, int idx) {
    while (idx >= 0) {
        if (wm->cons[idx].type == I3_CT_WORKSPACE) return idx;
        idx = wm->cons[idx].parent;
    }
    return -1;
}

static int ws_index_of(struct i3_wm *wm, int wcon) {
    for (int i = 0; i < I3_MAX_WORKSPACES; i++)
        if (wm->workspaces[i] == wcon) return i;
    return -1;
}

static void equalize_tiled(struct i3_wm *wm, int parent) {
    int n = 0;
    for (int c = wm->cons[parent].first_child; c >= 0; c = wm->cons[c].next_sib)
        if (!wm->cons[c].floating) n++;
    if (n <= 0) return;
    int base = 100 / n, rem = 100 - base * n, i = 0;
    for (int c = wm->cons[parent].first_child; c >= 0; c = wm->cons[c].next_sib) {
        if (wm->cons[c].floating) continue;
        wm->cons[c].percent = base + (i < rem ? 1 : 0);
        i++;
    }
}

static int first_tiled_leaf(struct i3_wm *wm, int idx) {
    if (idx < 0 || !wm->cons[idx].used) return -1;
    if (wm->cons[idx].win_id > 0)
        return wm->cons[idx].floating ? -1 : idx;
    for (int c = wm->cons[idx].first_child; c >= 0; c = wm->cons[c].next_sib) {
        if (wm->cons[c].floating) continue;
        int r = first_tiled_leaf(wm, c);
        if (r >= 0) return r;
    }
    return -1;
}
static int first_leaf_subtree(struct i3_wm *wm, int idx) {
    if (idx < 0 || !wm->cons[idx].used) return -1;
    if (wm->cons[idx].win_id > 0) return idx;
    for (int c = wm->cons[idx].first_child; c >= 0; c = wm->cons[c].next_sib) {
        int r = first_leaf_subtree(wm, c);
        if (r >= 0) return r;
    }
    return -1;
}
static int last_leaf_subtree(struct i3_wm *wm, int idx) {
    if (idx < 0 || !wm->cons[idx].used) return -1;
    if (wm->cons[idx].win_id > 0) return idx;
    for (int c = wm->cons[idx].last_child; c >= 0; c = wm->cons[c].prev_sib) {
        int r = last_leaf_subtree(wm, c);
        if (r >= 0) return r;
    }
    return -1;
}

static int top_floating_leaf(struct i3_wm *wm, int wcon) {
    int best = -1, bestz = -1;
    for (int c = wm->cons[wcon].first_child; c >= 0; c = wm->cons[c].next_sib) {
        if (!wm->cons[c].floating || wm->cons[c].win_id <= 0) continue;
        if (wm->cons[c].z > bestz) { bestz = wm->cons[c].z; best = c; }
    }
    return best;
}

static void refresh_focus_path(struct i3_wm *wm) {
    if (wm->focused < 0 || wm->focused >= I3_MAX_CONS ||
        !wm->cons[wm->focused].used || wm->cons[wm->focused].win_id <= 0) return;
    int cur = wm->focused;
    while (wm->cons[cur].parent >= 0) {
        int p = wm->cons[cur].parent;
        wm->cons[p].focused_child = cur;
        cur = p;
    }
    int wc = workspace_of(wm, wm->focused);
    int wsn = ws_index_of(wm, wc);
    if (wsn >= 0) wm->last_ws_focus[wsn] = wm->focused;
    if (wm->cons[wm->focused].floating) wm->last_floating_focus = wm->focused;
    else wm->last_tiled_focus = wm->focused;
}

static int set_focus(struct i3_wm *wm, int leaf) {
    if (!is_leaf(wm, leaf)) return -1;
    int wc = workspace_of(wm, leaf);
    int wsn = ws_index_of(wm, wc);
    if (wsn >= 0) {
        wm->current_ws = wsn;
        for (int o = 0; o < wm->noutputs; o++)
            if (wm->output_ws[o] == wsn) { wm->focused_output = o; break; }
    }
    wm->focused = leaf;
    refresh_focus_path(wm);
    return 0;
}

static void hide_subtree(struct i3_wm *wm, int idx) {
    if (idx < 0 || !wm->cons[idx].used) return;
    wm->cons[idx].visible = 0;
    for (int c = wm->cons[idx].first_child; c >= 0; c = wm->cons[c].next_sib)
        hide_subtree(wm, c);
}

static void layout_node(struct i3_wm *wm, int idx, struct i3_rect r) {
    struct i3_con *c = &wm->cons[idx];
    if (!c->used) return;
    c->rect = r;
    c->visible = 1;
    if (c->win_id > 0) return;

    if (c->layout == I3_L_STACKED || c->layout == I3_L_TABBED) {
        int n = 0;
        for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib)
            if (!wm->cons[ch].floating) n++;
        int bar = (c->layout == I3_L_TABBED) ? (n > 0 ? I3_TAB_H : 0) : I3_TAB_H * n;
        if (bar > r.h) bar = r.h;
        struct i3_rect cr = { r.x, r.y + bar, r.w, r.h - bar };
        int active = -1;
        if (wm->focused >= 0 && wm->cons[wm->focused].used) {
            int cur = wm->focused;
            while (wm->cons[cur].parent >= 0 && wm->cons[cur].parent != idx)
                cur = wm->cons[cur].parent;
            if (wm->cons[cur].parent == idx && !wm->cons[cur].floating) active = cur;
        }
        if (active < 0 && c->focused_child >= 0 &&
            wm->cons[c->focused_child].used &&
            wm->cons[c->focused_child].parent == idx &&
            !wm->cons[c->focused_child].floating)
            active = c->focused_child;
        if (active < 0) {
            for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib)
                if (!wm->cons[ch].floating) { active = ch; break; }
        }
        for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib) {
            if (wm->cons[ch].floating) continue;
            if (ch == active) layout_node(wm, ch, cr);
            else hide_subtree(wm, ch);
        }
        for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib) {
            if (!wm->cons[ch].floating) continue;
            wm->cons[ch].rect = wm->cons[ch].floating_rect;
            wm->cons[ch].visible = 1;
        }
        return;
    }

    int horizontal = (c->layout == I3_L_SPLITH || c->layout == I3_L_DEFAULT);
    int total = 0, count = 0;
    for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib) {
        if (wm->cons[ch].floating) continue;
        total += wm->cons[ch].percent > 0 ? wm->cons[ch].percent : 1;
        count++;
    }
    if (count == 0) {
        for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib) {
            if (!wm->cons[ch].floating) continue;
            wm->cons[ch].rect = wm->cons[ch].floating_rect;
            wm->cons[ch].visible = 1;
        }
        return;
    }
    if (total <= 0) total = count;
    int gap = wm->gap_inner > 0 ? wm->gap_inner : 0;
    int span0 = horizontal ? r.w : r.h;
    int usable = span0 - gap * (count - 1);
    if (usable < count * 8) { gap = 0; usable = span0; }
    int pos = horizontal ? r.x : r.y;
    int end = pos + usable;
    int idx_child = 0;
    for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib) {
        if (wm->cons[ch].floating) {
            wm->cons[ch].rect = wm->cons[ch].floating_rect;
            wm->cons[ch].visible = 1;
            continue;
        }
        int pct = wm->cons[ch].percent > 0 ? wm->cons[ch].percent : 1;
        int sz;
        if (idx_child == count - 1) sz = end - pos;
        else {
            sz = (int)((long long)usable * pct / total);
            if (sz < 8) sz = 8;
        }
        if (sz < 0) sz = 0;
        struct i3_rect cr;
        if (horizontal) { cr.x = pos; cr.y = r.y; cr.w = sz; cr.h = r.h; }
        else { cr.x = r.x; cr.y = pos; cr.w = r.w; cr.h = sz; }
        pos += sz + gap;
        layout_node(wm, ch, cr);
        idx_child++;
    }
}

void i3_init(struct i3_wm *wm, int screen_w, int screen_h, int bar_h) {
    if (!wm) return;
    i3_zero(wm, sizeof(*wm));
    wm->screen_w = screen_w > 0 ? screen_w : 1024;
    wm->screen_h = screen_h > 0 ? screen_h : 768;
    wm->bar_h = bar_h >= 0 ? bar_h : I3_BAR_H;
    wm->bar_top = 0;
    wm->gap_inner = 0;
    wm->gap_outer = 0;
    wm->work_x = 0; wm->work_y = 0;
    wm->work_w = wm->screen_w;
    wm->work_h = wm->screen_h - wm->bar_h;
    if (wm->work_h < 1) wm->work_h = wm->screen_h;
    wm->root = con_alloc(wm, I3_CT_ROOT, I3_L_SPLITH);
    wm->output = con_alloc(wm, I3_CT_OUTPUT, I3_L_OUTPUT);
    link_child(wm, wm->root, wm->output);
    wm->noutputs = 1;
    wm->focused_output = 0;
    wm->output_cons[0] = wm->output;
    wm->output_ws[0] = 0;
    {
        const char *on = "charOS-0";
        int oi = 0; while (on[oi] && oi < 15) { wm->output_names[0][oi] = on[oi]; oi++; }
        wm->output_names[0][oi] = 0;
    }
    for (int i = 0; i < I3_MAX_WORKSPACES; i++) {
        int ws = con_alloc(wm, I3_CT_WORKSPACE, I3_L_SPLITH);
        wm->workspaces[i] = ws;
        link_child(wm, wm->output, ws);
        wm->last_ws_focus[i] = -1;
    }
    wm->current_ws = 0;
    wm->focused = -1;
    wm->next_split = I3_L_SPLITH;
    wm->mode = 0;
    wm->last_tiled_focus = -1;
    wm->last_floating_focus = -1;
    wm->z_top = 0;
    i3_layout(wm);
}

void i3_set_screen(struct i3_wm *wm, int screen_w, int screen_h, int bar_h) {
    if (!wm) return;
    wm->screen_w = screen_w > 0 ? screen_w : 1024;
    wm->screen_h = screen_h > 0 ? screen_h : 768;
    wm->bar_h = bar_h >= 0 ? bar_h : I3_BAR_H;
    wm->work_x = 0;
    wm->work_y = wm->bar_top ? wm->bar_h : 0;
    wm->work_w = wm->screen_w;
    wm->work_h = wm->screen_h - wm->bar_h;
    if (wm->work_h < 1) wm->work_h = wm->screen_h;
    i3_layout(wm);
}

void i3_set_bar(struct i3_wm *wm, int bar_h, int at_top) {
    if (!wm) return;
    wm->bar_h = bar_h >= 0 ? bar_h : I3_BAR_H;
    wm->bar_top = at_top ? 1 : 0;
    wm->work_x = 0;
    wm->work_y = wm->bar_top ? wm->bar_h : 0;
    wm->work_w = wm->screen_w;
    wm->work_h = wm->screen_h - wm->bar_h;
    if (wm->work_h < 1) wm->work_h = wm->screen_h;
    i3_layout(wm);
}

void i3_set_gaps(struct i3_wm *wm, int inner, int outer) {
    if (!wm) return;
    wm->gap_inner = inner > 0 ? inner : 0;
    wm->gap_outer = outer > 0 ? outer : 0;
    i3_layout(wm);
}

void i3_set_workspace_layout(struct i3_wm *wm, int layout) {
    if (!wm) return;
    if (layout != I3_L_SPLITH && layout != I3_L_SPLITV &&
        layout != I3_L_STACKED && layout != I3_L_TABBED) return;
    for (int i = 0; i < I3_MAX_WORKSPACES; i++)
        wm->cons[wm->workspaces[i]].layout = layout;
    i3_layout(wm);
}

/* Bos calisma alanlarina varsayilan duzeni uygula (reload icin). */
void i3_apply_workspace_layout(struct i3_wm *wm, int layout) {
    if (!wm) return;
    if (layout != I3_L_SPLITH && layout != I3_L_SPLITV &&
        layout != I3_L_STACKED && layout != I3_L_TABBED) return;
    for (int i = 0; i < I3_MAX_WORKSPACES; i++) {
        int wc = wm->workspaces[i];
        if (wm->cons[wc].first_child < 0) wm->cons[wc].layout = layout;
    }
    i3_layout(wm);
}

int i3_find_window(const struct i3_wm *wm, int win_id) {
    if (!wm || win_id <= 0) return -1;
    for (int i = 0; i < I3_MAX_CONS; i++)
        if (wm->cons[i].used && wm->cons[i].win_id == win_id) return i;
    return -1;
}

int i3_window_workspace(const struct i3_wm *wm, int win_id) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0) return -1;
    int wc = workspace_of((struct i3_wm *)wm, leaf);
    return ws_index_of((struct i3_wm *)wm, wc);
}

int i3_layout(struct i3_wm *wm) {
    if (!wm) return -1;
    for (int i = 0; i < I3_MAX_CONS; i++) {
        if (!wm->cons[i].used) continue;
        wm->cons[i].visible = 0;
        wm->cons[i].rect.x = wm->cons[i].rect.y = 0;
        wm->cons[i].rect.w = wm->cons[i].rect.h = 0;
    }
    wm->cons[wm->root].rect = (struct i3_rect){0, 0, wm->screen_w, wm->screen_h};
    wm->cons[wm->root].visible = 1;
    if (wm->noutputs <= 1) {
        wm->cons[wm->output].rect = (struct i3_rect){wm->work_x, wm->work_y, wm->work_w, wm->work_h};
        wm->cons[wm->output].visible = 1;
    } else {
        int n = wm->noutputs;
        int avail = wm->work_w;
        int x = wm->work_x;
        for (int o = 0; o < n; o++) {
            int ow = (o == n - 1) ? (wm->work_x + avail - x) : (avail / n);
            struct i3_rect orct = {x, wm->work_y, ow, wm->work_h};
            wm->cons[wm->output_cons[o]].rect = orct;
            wm->cons[wm->output_cons[o]].visible = 1;
            x += ow;
        }
    }
    for (int w = 0; w < I3_MAX_WORKSPACES; w++) {
        int wc = wm->workspaces[w];
        int ow = -1;
        for (int o = 0; o < wm->noutputs; o++)
            if (wm->output_ws[o] == w) { ow = o; break; }
        if (ow < 0) {
            wm->cons[wc].rect = (struct i3_rect){0, 0, 0, 0};
            hide_subtree(wm, wc);
            continue;
        }
        struct i3_rect base;
        if (wm->noutputs <= 1)
            base = (struct i3_rect){wm->work_x, wm->work_y, wm->work_w, wm->work_h};
        else
            base = wm->cons[wm->output_cons[ow]].rect;
        wm->cons[wc].rect = (struct i3_rect){base.x + wm->gap_outer,
                                             base.y + wm->gap_outer,
                                             base.w - 2 * wm->gap_outer,
                                             base.h - 2 * wm->gap_outer};
        if (wm->cons[wc].rect.w < 32 || wm->cons[wc].rect.h < 32)
            wm->cons[wc].rect = base;
        wm->cons[wc].visible = 1;
        int fs = -1;
        for (int i = 0; i < I3_MAX_CONS; i++) {
            if (!wm->cons[i].used || wm->cons[i].win_id <= 0) continue;
            if (wm->cons[i].fullscreen && workspace_of(wm, i) == wc) { fs = i; break; }
        }
        if (fs >= 0) {
            for (int i = 0; i < I3_MAX_CONS; i++) {
                if (!wm->cons[i].used || wm->cons[i].win_id <= 0) continue;
                if (workspace_of(wm, i) == wc) wm->cons[i].visible = 0;
            }
            struct i3_rect fr;
            if (wm->noutputs <= 1) fr = (struct i3_rect){0, 0, wm->screen_w, wm->screen_h};
            else fr = base;
            wm->cons[fs].rect = fr;
            wm->cons[fs].visible = 1;
            for (int cur = wm->cons[fs].parent; cur >= 0; cur = wm->cons[cur].parent) {
                wm->cons[cur].rect = fr;
                wm->cons[cur].visible = 1;
                if (cur == wc) break;
            }
        } else {
            layout_node(wm, wc, wm->cons[wc].rect);
        }
    }
    return 0;
}

int i3_open_window(struct i3_wm *wm, int win_id, const char *title, int w, int h) {
    if (!wm || win_id <= 0) return -1;
    if (i3_find_window(wm, win_id) >= 0) return -1;
    int leaf = con_alloc(wm, I3_CT_CON, I3_L_DEFAULT);
    if (leaf < 0) return -1;
    wm->cons[leaf].win_id = win_id;
    i3_copy_title(wm->cons[leaf].title, title ? title : "window");
    wm->cons[leaf].percent = 100;
    int ws = wm->workspaces[wm->current_ws];
    int target = -1;
    int f = wm->focused;
    if (is_leaf(wm, f) && !wm->cons[f].floating && !wm->cons[f].fullscreen &&
        workspace_of(wm, f) == ws)
        target = f;
    else if (wm->last_tiled_focus >= 0 && is_leaf(wm, wm->last_tiled_focus) &&
             !wm->cons[wm->last_tiled_focus].floating &&
             workspace_of(wm, wm->last_tiled_focus) == ws)
        target = wm->last_tiled_focus;

    if (target < 0) {
        link_child(wm, ws, leaf);
        equalize_tiled(wm, ws);
    } else {
        int p = wm->cons[target].parent;
        if (p < 0) {
            link_child(wm, ws, leaf);
            equalize_tiled(wm, ws);
        } else if (wm->cons[p].layout == I3_L_STACKED ||
                   wm->cons[p].layout == I3_L_TABBED ||
                   wm->cons[p].layout == wm->next_split) {
            int next = wm->cons[target].next_sib;
            wm->cons[leaf].parent = p;
            wm->cons[leaf].prev_sib = target;
            wm->cons[leaf].next_sib = next;
            wm->cons[target].next_sib = leaf;
            if (next >= 0) wm->cons[next].prev_sib = leaf;
            else wm->cons[p].last_child = leaf;
            equalize_tiled(wm, p);
        } else {
            int wrapper = con_alloc(wm, I3_CT_CON, wm->next_split);
            if (wrapper < 0) { wm->cons[leaf].used = 0; return -1; }
            replace_child(wm, p, target, wrapper);
            link_child(wm, wrapper, target);
            link_child(wm, wrapper, leaf);
            wm->cons[target].percent = 50;
            wm->cons[leaf].percent = 50;
        }
    }
    wm->cons[leaf].floating = 0;
    wm->cons[leaf].fullscreen = 0;
    set_focus(wm, leaf);
    i3_layout(wm);
    (void)w; (void)h;
    return leaf;
}

static void collapse_container(struct i3_wm *wm, int idx) {
    while (idx >= 0 && wm->cons[idx].used && wm->cons[idx].type == I3_CT_CON) {
        int p = wm->cons[idx].parent;
        if (p < 0) break;
        if (wm->cons[idx].first_child < 0) {
            unlink_child(wm, idx);
            wm->cons[idx].used = 0;
            idx = p;
            continue;
        }
        if (wm->cons[idx].first_child == wm->cons[idx].last_child) {
            int child = wm->cons[idx].first_child;
            int pct = wm->cons[idx].percent;
            unlink_child(wm, child);
            replace_child(wm, p, idx, child);
            wm->cons[child].percent = pct;
            wm->cons[idx].used = 0;
            idx = p;
            continue;
        }
        break;
    }
}

static void detach_tiled_leaf(struct i3_wm *wm, int leaf) {
    int p = wm->cons[leaf].parent;
    unlink_child(wm, leaf);
    if (p >= 0 && wm->cons[p].used && wm->cons[p].type == I3_CT_CON)
        collapse_container(wm, p);
}

static int pick_focus_in_ws(struct i3_wm *wm, int wsn) {
    int wc = wm->workspaces[wsn];
    int cand = -1;
    if (wm->last_tiled_focus >= 0 && is_leaf(wm, wm->last_tiled_focus) &&
        !wm->cons[wm->last_tiled_focus].floating &&
        workspace_of(wm, wm->last_tiled_focus) == wc)
        cand = wm->last_tiled_focus;
    if (cand < 0) cand = first_tiled_leaf(wm, wc);
    if (cand < 0) cand = top_floating_leaf(wm, wc);
    if (cand < 0 && wm->last_floating_focus >= 0 &&
        is_leaf(wm, wm->last_floating_focus) &&
        workspace_of(wm, wm->last_floating_focus) == wc)
        cand = wm->last_floating_focus;
    return cand;
}

int i3_close_window(struct i3_wm *wm, int win_id) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0) return -1;
    int was_focused = (wm->focused == leaf);
    if (wm->cons[leaf].floating) {
        unlink_child(wm, leaf);
    } else {
        detach_tiled_leaf(wm, leaf);
    }
    for (int i = 0; i < I3_MAX_CONS; i++)
        if (wm->cons[i].used && wm->cons[i].focused_child == leaf)
            wm->cons[i].focused_child = -1;
    wm->cons[leaf].used = 0;
    if (wm->last_tiled_focus == leaf) wm->last_tiled_focus = -1;
    if (wm->last_floating_focus == leaf) wm->last_floating_focus = -1;
    for (int i = 0; i < I3_MAX_WORKSPACES; i++)
        if (wm->last_ws_focus[i] == leaf) wm->last_ws_focus[i] = -1;
    if (was_focused || wm->focused == leaf || !is_leaf(wm, wm->focused)) {
        wm->focused = pick_focus_in_ws(wm, wm->current_ws);
        if (wm->focused >= 0) refresh_focus_path(wm);
    }
    i3_layout(wm);
    return 0;
}

int i3_set_title(struct i3_wm *wm, int win_id, const char *title) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0) return -1;
    i3_copy_title(wm->cons[leaf].title, title ? title : "");
    return 0;
}

int i3_focus_window(struct i3_wm *wm, int win_id) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0) return -1;
    if (set_focus(wm, leaf) != 0) return -1;
    i3_layout(wm);
    return 0;
}

int i3_focused_window(const struct i3_wm *wm) {
    if (!wm || wm->focused < 0 || wm->focused >= I3_MAX_CONS) return -1;
    if (!wm->cons[wm->focused].used) return -1;
    return wm->cons[wm->focused].win_id;
}
int i3_focused_con(const struct i3_wm *wm) {
    return wm ? wm->focused : -1;
}

int i3_focus_direction(struct i3_wm *wm, int dir) {
    if (!wm || !is_leaf(wm, wm->focused)) return -1;
    int cur = wm->focused;
    while (wm->cons[cur].parent >= 0) {
        int p = wm->cons[cur].parent;
        int lay = wm->cons[p].layout;
        int want_prev = (dir == I3_LEFT || dir == I3_UP);
        int next = -1;
        if ((lay == I3_L_SPLITH && (dir == I3_LEFT || dir == I3_RIGHT)) ||
            (lay == I3_L_SPLITV && (dir == I3_UP || dir == I3_DOWN)) ||
            (lay == I3_L_STACKED || lay == I3_L_TABBED)) {
            next = want_prev ? wm->cons[cur].prev_sib : wm->cons[cur].next_sib;
        }
        while (next >= 0 && wm->cons[next].floating)
            next = want_prev ? wm->cons[next].prev_sib : wm->cons[next].next_sib;
        if (next >= 0) {
            int leaf = want_prev ? last_leaf_subtree(wm, next) : first_leaf_subtree(wm, next);
            if (leaf >= 0) {
                set_focus(wm, leaf);
                i3_layout(wm);
                return 0;
            }
        }
        cur = p;
    }
    return -1;
}

int i3_focus_parent(struct i3_wm *wm) {
    if (!wm || !is_leaf(wm, wm->focused)) return -1;
    /* yaprak-odakli modelde ust konteyner odagi yok; yakin kardes varsa ona gec */
    int p = wm->cons[wm->focused].parent;
    if (p < 0 || wm->cons[p].type != I3_CT_CON) return -1;
    int sib = wm->cons[wm->focused].next_sib;
    if (sib < 0) sib = wm->cons[wm->focused].prev_sib;
    if (sib < 0) return -1;
    int leaf = first_leaf_subtree(wm, sib);
    if (leaf < 0) return -1;
    set_focus(wm, leaf);
    i3_layout(wm);
    return 0;
}

int i3_focus_mode_toggle(struct i3_wm *wm) {
    if (!wm || !is_leaf(wm, wm->focused)) return -1;
    int ws = wm->workspaces[wm->current_ws];
    int target = -1;
    if (wm->cons[wm->focused].floating) {
        target = wm->last_tiled_focus;
        if (!is_leaf(wm, target) || wm->cons[target].floating ||
            workspace_of(wm, target) != ws)
            target = first_tiled_leaf(wm, ws);
    } else {
        target = top_floating_leaf(wm, ws);
    }
    if (target < 0 || target == wm->focused) return -1;
    set_focus(wm, target);
    i3_layout(wm);
    return 0;
}

static void swap_adjacent_siblings(struct i3_wm *wm, int a, int b) {
    int p = wm->cons[a].parent;
    if (p < 0 || wm->cons[b].parent != p) return;
    if (wm->cons[a].next_sib != b) { int t = a; a = b; b = t; }
    if (wm->cons[a].next_sib != b) return;
    int prev = wm->cons[a].prev_sib;
    int next = wm->cons[b].next_sib;
    struct i3_con *pa = &wm->cons[p];
    if (prev >= 0) wm->cons[prev].next_sib = b;
    else pa->first_child = b;
    wm->cons[b].prev_sib = prev;
    wm->cons[b].next_sib = a;
    wm->cons[a].prev_sib = b;
    wm->cons[a].next_sib = next;
    if (next >= 0) wm->cons[next].prev_sib = a;
    else pa->last_child = a;
    int tp = wm->cons[a].percent;
    wm->cons[a].percent = wm->cons[b].percent;
    wm->cons[b].percent = tp;
    if (pa->focused_child == a || pa->focused_child == b) {
        /* odakli yaprak ayni con'da kaldigi icin focused_child degismez */
    }
}

int i3_move_direction(struct i3_wm *wm, int dir) {
    if (!wm || !is_leaf(wm, wm->focused)) return -1;
    int f = wm->focused;
    if (wm->cons[f].floating) {
        if (dir == I3_LEFT) wm->cons[f].floating_rect.x -= I3_FLOAT_STEP;
        else if (dir == I3_RIGHT) wm->cons[f].floating_rect.x += I3_FLOAT_STEP;
        else if (dir == I3_UP) wm->cons[f].floating_rect.y -= I3_FLOAT_STEP;
        else wm->cons[f].floating_rect.y += I3_FLOAT_STEP;
        i3_layout(wm);
        return 0;
    }
    int cur = f;
    while (wm->cons[cur].parent >= 0) {
        int p = wm->cons[cur].parent;
        int lay = wm->cons[p].layout;
        int want_prev = (dir == I3_LEFT || dir == I3_UP);
        int match = ((lay == I3_L_SPLITH && (dir == I3_LEFT || dir == I3_RIGHT)) ||
                     (lay == I3_L_SPLITV && (dir == I3_UP || dir == I3_DOWN)) ||
                     (lay == I3_L_STACKED || lay == I3_L_TABBED));
        if (match) {
            int sib = want_prev ? wm->cons[cur].prev_sib : wm->cons[cur].next_sib;
            while (sib >= 0 && wm->cons[sib].floating)
                sib = want_prev ? wm->cons[sib].prev_sib : wm->cons[sib].next_sib;
            if (sib >= 0) {
                swap_adjacent_siblings(wm, cur, sib);
                refresh_focus_path(wm);
                i3_layout(wm);
                return 0;
            }
        }
        cur = p;
    }
    return -1;
}

int i3_split(struct i3_wm *wm, int layout) {
    if (!wm || (layout != I3_L_SPLITH && layout != I3_L_SPLITV)) return -1;
    wm->next_split = layout;
    return 0;
}

int i3_layout_toggle(struct i3_wm *wm) {
    if (!wm) return -1;
    int p = is_leaf(wm, wm->focused) ? wm->cons[wm->focused].parent : -1;
    if (p >= 0 && (wm->cons[p].layout == I3_L_SPLITH || wm->cons[p].layout == I3_L_SPLITV)) {
        wm->cons[p].layout = (wm->cons[p].layout == I3_L_SPLITH) ? I3_L_SPLITV : I3_L_SPLITH;
        wm->next_split = wm->cons[p].layout;
    } else {
        wm->next_split = (wm->next_split == I3_L_SPLITH) ? I3_L_SPLITV : I3_L_SPLITH;
    }
    i3_layout(wm);
    return 0;
}

int i3_set_layout(struct i3_wm *wm, int layout) {
    if (!wm || (layout != I3_L_STACKED && layout != I3_L_TABBED &&
                layout != I3_L_SPLITH && layout != I3_L_SPLITV)) return -1;
    int p = is_leaf(wm, wm->focused) ? wm->cons[wm->focused].parent : -1;
    if (p < 0) return -1;
    if (wm->cons[p].type == I3_CT_WORKSPACE || wm->cons[p].type == I3_CT_CON)
        wm->cons[p].layout = layout;
    else return -1;
    if (layout == I3_L_SPLITH || layout == I3_L_SPLITV) wm->next_split = layout;
    i3_layout(wm);
    return 0;
}

int i3_workspace_current(const struct i3_wm *wm) {
    return wm ? wm->current_ws : -1;
}

int i3_workspace_used(const struct i3_wm *wm, int ws_num) {
    if (!wm || ws_num < 0 || ws_num >= I3_MAX_WORKSPACES) return 0;
    int wc = wm->workspaces[ws_num];
    return wm->cons[wc].first_child >= 0 ? 1 : 0;
}

int i3_workspace_switch(struct i3_wm *wm, int ws_num) {
    if (!wm || ws_num < 0 || ws_num >= I3_MAX_WORKSPACES) return -1;
    int fo = wm->focused_output;
    if (fo < 0 || fo >= wm->noutputs) fo = 0;
    int dup = -1;
    for (int o = 0; o < wm->noutputs; o++)
        if (o != fo && wm->output_ws[o] == ws_num) { dup = o; break; }
    if (dup >= 0) wm->output_ws[dup] = wm->output_ws[fo];
    wm->output_ws[fo] = ws_num;
    if (wm->current_ws == ws_num && wm->focused_output == fo) return 0;
    wm->current_ws = ws_num;
    wm->focused = pick_focus_in_ws(wm, ws_num);
    if (wm->focused >= 0) refresh_focus_path(wm);
    i3_layout(wm);
    return 0;
}

int i3_move_to_workspace(struct i3_wm *wm, int ws_num) {
    if (!wm || ws_num < 0 || ws_num >= I3_MAX_WORKSPACES) return -1;
    if (!is_leaf(wm, wm->focused)) return -1;
    if (ws_num == wm->current_ws) return 0;
    int leaf = wm->focused;
    int target_ws = wm->workspaces[ws_num];
    int floating = wm->cons[leaf].floating;
    if (floating) unlink_child(wm, leaf);
    else detach_tiled_leaf(wm, leaf);
    if (floating) {
        /* Baska calisma alanina tasinan floating pencere eski konteyner
         * ipucunu tasimaz; kapatilinca hedef alanin kokune doner. */
        wm->cons[leaf].float_parent = -1;
        wm->cons[leaf].float_sib = -1;
        wm->cons[leaf].float_prev = -1;
        wm->cons[leaf].float_after = 0;
        wm->cons[leaf].float_percent = 0;
        wm->cons[leaf].float_layout = I3_L_DEFAULT;
    }
    wm->cons[leaf].scratchpad = 0;
    wm->cons[leaf].floating = floating;
    wm->cons[leaf].visible = 0;
    link_child(wm, target_ws, leaf);
    wm->cons[leaf].percent = 100;
    if (!floating) equalize_tiled(wm, target_ws);
    wm->last_ws_focus[ws_num] = leaf;
    wm->focused = pick_focus_in_ws(wm, wm->current_ws);
    if (wm->focused >= 0) refresh_focus_path(wm);
    i3_layout(wm);
    return 0;
}

int i3_output_count(const struct i3_wm *wm) { return wm ? wm->noutputs : 0; }
int i3_output_con(const struct i3_wm *wm, int idx) {
    return (wm && idx >= 0 && idx < wm->noutputs) ? wm->output_cons[idx] : -1;
}
const char *i3_output_name(const struct i3_wm *wm, int idx) {
    return (wm && idx >= 0 && idx < wm->noutputs) ? wm->output_names[idx] : "";
}
int i3_output_workspace(const struct i3_wm *wm, int idx) {
    return (wm && idx >= 0 && idx < wm->noutputs) ? wm->output_ws[idx] : -1;
}
int i3_workspace_output(const struct i3_wm *wm, int ws_num) {
    if (!wm) return -1;
    for (int o = 0; o < wm->noutputs; o++)
        if (wm->output_ws[o] == ws_num) return o;
    return 0;
}
int i3_output_rect(const struct i3_wm *wm, int idx, struct i3_rect *r) {
    if (!wm || !r || idx < 0 || idx >= wm->noutputs) return -1;
    *r = wm->cons[wm->output_cons[idx]].rect;
    return 0;
}
int i3_add_output(struct i3_wm *wm, const char *name) {
    if (!wm || wm->noutputs >= I3_MAX_OUTPUTS) return -1;
    int oi = wm->noutputs;
    int oc = con_alloc(wm, I3_CT_OUTPUT, I3_L_OUTPUT);
    if (oc < 0) return -1;
    link_child(wm, wm->root, oc);
    wm->output_cons[oi] = oc;
    if (!name || !name[0]) name = (oi == 1) ? "charOS-1" :
                                  (oi == 2) ? "charOS-2" : "charOS-3";
    int ni = 0; while (name[ni] && ni < 15) { wm->output_names[oi][ni] = name[ni]; ni++; }
    wm->output_names[oi][ni] = 0;
    int chosen = -1;
    for (int w = 0; w < I3_MAX_WORKSPACES && chosen < 0; w++) {
        int used = 0;
        for (int o = 0; o < oi; o++) if (wm->output_ws[o] == w) used = 1;
        if (!used) chosen = w;
    }
    if (chosen < 0) { unlink_child(wm, oc); wm->cons[oc].used = 0; return -1; }
    int wc = wm->workspaces[chosen];
    unlink_child(wm, wc);
    link_child(wm, oc, wc);
    wm->output_ws[oi] = chosen;
    wm->noutputs++;
    i3_layout(wm);
    return oi;
}
int i3_focus_output(struct i3_wm *wm, int idx) {
    if (!wm || idx < 0 || idx >= wm->noutputs) return -1;
    wm->focused_output = idx;
    wm->current_ws = wm->output_ws[idx];
    wm->focused = pick_focus_in_ws(wm, wm->current_ws);
    if (wm->focused >= 0) refresh_focus_path(wm);
    i3_layout(wm);
    return 0;
}
int i3_move_workspace_to_output(struct i3_wm *wm, int out_idx) {
    if (!wm || out_idx < 0 || out_idx >= wm->noutputs) return -1;
    int fo = wm->focused_output;
    if (fo == out_idx) return 0;
    int ws_a = wm->output_ws[fo], ws_b = wm->output_ws[out_idx];
    wm->output_ws[fo] = ws_b;
    wm->output_ws[out_idx] = ws_a;
    int wca = wm->workspaces[ws_a], wcb = wm->workspaces[ws_b];
    unlink_child(wm, wca); unlink_child(wm, wcb);
    link_child(wm, wm->output_cons[out_idx], wca);
    link_child(wm, wm->output_cons[fo], wcb);
    wm->focused_output = out_idx;
    wm->current_ws = ws_a;
    wm->focused = pick_focus_in_ws(wm, ws_a);
    if (wm->focused >= 0) refresh_focus_path(wm);
    i3_layout(wm);
    return 0;
}

int i3_toggle_floating(struct i3_wm *wm) {
    if (!wm || !is_leaf(wm, wm->focused)) return -1;
    int leaf = wm->focused;
    int ws = wm->workspaces[wm->current_ws];
    if (!wm->cons[leaf].floating) {
        /* Orijinal tiling konteyner/kardes konumunu sakla; floating
         * kapatilinca pencere buraya geri yerlestirilir (i3 floating_disable
         * davranisinin charOS'a uyarlanmis hali). */
        int p = wm->cons[leaf].parent;
        wm->cons[leaf].float_parent = p;
        wm->cons[leaf].float_sib = wm->cons[leaf].next_sib;
        wm->cons[leaf].float_prev = wm->cons[leaf].prev_sib;
        wm->cons[leaf].float_after = (wm->cons[leaf].next_sib < 0) ? 1 : 0;
        wm->cons[leaf].float_percent = wm->cons[leaf].percent;
        wm->cons[leaf].float_layout = (p >= 0) ? wm->cons[p].layout : I3_L_DEFAULT;
        detach_tiled_leaf(wm, leaf);
        wm->cons[leaf].floating = 1;
        int w = wm->work_w * 60 / 100;
        int h = wm->work_h * 60 / 100;
        if (w < I3_FLOAT_MIN_W) w = I3_FLOAT_MIN_W;
        if (h < I3_FLOAT_MIN_H) h = I3_FLOAT_MIN_H;
        int x = wm->work_x + (wm->work_w - w) / 2;
        int y = wm->work_y + (wm->work_h - h) / 2;
        wm->cons[leaf].floating_rect = (struct i3_rect){x, y, w, h};
        wm->cons[leaf].z = ++wm->z_top;
        link_child(wm, ws, leaf);
        wm->cons[leaf].percent = 100;
    } else {
        unlink_child(wm, leaf);
        wm->cons[leaf].floating = 0;
        wm->cons[leaf].scratchpad = 0;
        int target = -1, before = -1, after = -1;
        int next = wm->cons[leaf].float_sib;
        int prev = wm->cons[leaf].float_prev;
        int p = wm->cons[leaf].float_parent;
        int lay = wm->cons[leaf].float_layout;
        int next_ok = next >= 0 && next < I3_MAX_CONS && wm->cons[next].used &&
                      !wm->cons[next].floating && wm->cons[next].parent >= 0 &&
                      workspace_of(wm, next) == ws;
        int prev_ok = prev >= 0 && prev < I3_MAX_CONS && wm->cons[prev].used &&
                      !wm->cons[prev].floating && wm->cons[prev].parent >= 0 &&
                      workspace_of(wm, prev) == ws;
        int p_ok = p >= 0 && p < I3_MAX_CONS && wm->cons[p].used &&
                   (wm->cons[p].type == I3_CT_WORKSPACE ||
                    wm->cons[p].type == I3_CT_CON) &&
                   workspace_of(wm, p) == ws;
        int restored = 0;
        if (!p_ok && (next_ok || prev_ok) &&
            (lay == I3_L_SPLITH || lay == I3_L_SPLITV ||
             lay == I3_L_STACKED || lay == I3_L_TABBED)) {
            /* Orijinal konteyner floating sirasinda tek cocukla daralmis;
             * kaydedilen duzenle (orn. dikey split) yeniden olustur. */
            int anchor = next_ok ? next : prev;
            int before_anchor = next_ok ? 1 : 0;
            int pp = wm->cons[anchor].parent;
            if (pp >= 0 && pp < I3_MAX_CONS && wm->cons[pp].used) {
                int wrapper = con_alloc(wm, I3_CT_CON, lay);
                if (wrapper >= 0) {
                    replace_child(wm, pp, anchor, wrapper);
                    if (before_anchor) {
                        link_child(wm, wrapper, leaf);
                        link_child(wm, wrapper, anchor);
                    } else {
                        link_child(wm, wrapper, anchor);
                        link_child(wm, wrapper, leaf);
                    }
                    wm->cons[leaf].percent = 50;
                    wm->cons[anchor].percent = 50;
                    equalize_tiled(wm, wrapper);
                    restored = 1;
                }
            }
        }
        if (!restored) {
            if (p_ok) {
                target = p;
                if (next_ok && wm->cons[next].parent == p) before = next;
                else if (prev_ok && wm->cons[prev].parent == p) after = prev;
            } else if (next_ok) {
                target = wm->cons[next].parent;
                before = next;
            } else if (prev_ok) {
                target = wm->cons[prev].parent;
                after = prev;
            }
            if (target < 0) target = ws;
            if (before >= 0) {
                struct i3_con *ref = &wm->cons[before];
                int pv = ref->prev_sib;
                wm->cons[leaf].parent = target;
                wm->cons[leaf].prev_sib = pv;
                wm->cons[leaf].next_sib = before;
                ref->prev_sib = leaf;
                if (pv >= 0) wm->cons[pv].next_sib = leaf;
                else wm->cons[target].first_child = leaf;
            } else if (after >= 0) {
                struct i3_con *ref = &wm->cons[after];
                int nx = ref->next_sib;
                wm->cons[leaf].parent = target;
                wm->cons[leaf].prev_sib = after;
                wm->cons[leaf].next_sib = nx;
                ref->next_sib = leaf;
                if (nx >= 0) wm->cons[nx].prev_sib = leaf;
                else wm->cons[target].last_child = leaf;
            } else {
                link_child(wm, target, leaf);
            }
            wm->cons[leaf].percent = wm->cons[leaf].float_percent > 0 ?
                                     wm->cons[leaf].float_percent : 100;
            equalize_tiled(wm, target);
        }
        wm->cons[leaf].float_parent = -1;
        wm->cons[leaf].float_sib = -1;
        wm->cons[leaf].float_prev = -1;
        wm->cons[leaf].float_after = 0;
        wm->cons[leaf].float_percent = 0;
        wm->cons[leaf].float_layout = I3_L_DEFAULT;
    }
    set_focus(wm, leaf);
    i3_layout(wm);
    return 0;
}

int i3_toggle_fullscreen(struct i3_wm *wm) {
    if (!wm || !is_leaf(wm, wm->focused)) return -1;
    int leaf = wm->focused;
    wm->cons[leaf].fullscreen = !wm->cons[leaf].fullscreen;
    set_focus(wm, leaf);
    i3_layout(wm);
    return 0;
}

int i3_fullscreen_active(const struct i3_wm *wm) {
    if (!wm) return 0;
    int wc = wm->workspaces[wm->current_ws];
    for (int i = 0; i < I3_MAX_CONS; i++) {
        if (!wm->cons[i].used || wm->cons[i].win_id <= 0) continue;
        if (wm->cons[i].fullscreen && workspace_of((struct i3_wm *)wm, i) == wc)
            return 1;
    }
    return 0;
}

int i3_resize(struct i3_wm *wm, int dir, int delta) {
    if (!wm || !is_leaf(wm, wm->focused) || delta == 0) return -1;
    int leaf = wm->focused;
    if (wm->cons[leaf].floating) {
        struct i3_rect *r = &wm->cons[leaf].floating_rect;
        if (dir == I3_RIGHT) r->w += delta;
        else if (dir == I3_LEFT) r->w -= delta;
        else if (dir == I3_UP) r->h += delta;
        else if (dir == I3_DOWN) r->h -= delta;
        if (r->w < I3_FLOAT_MIN_W) r->w = I3_FLOAT_MIN_W;
        if (r->h < I3_FLOAT_MIN_H) r->h = I3_FLOAT_MIN_H;
        i3_layout(wm);
        return 0;
    }
    int cur = leaf;
    while (wm->cons[cur].parent >= 0) {
        int p = wm->cons[cur].parent;
        int lay = wm->cons[p].layout;
        int match = ((dir == I3_LEFT || dir == I3_RIGHT) && lay == I3_L_SPLITH) ||
                    ((dir == I3_UP || dir == I3_DOWN) && lay == I3_L_SPLITV);
        if (match) {
            int sign = (dir == I3_RIGHT || dir == I3_UP) ? 1 : -1;
            int sib = sign > 0 ? wm->cons[cur].next_sib : wm->cons[cur].prev_sib;
            while (sib >= 0 && wm->cons[sib].floating)
                sib = sign > 0 ? wm->cons[sib].next_sib : wm->cons[sib].prev_sib;
            if (sib < 0) {
                sib = sign > 0 ? wm->cons[cur].prev_sib : wm->cons[cur].next_sib;
                while (sib >= 0 && wm->cons[sib].floating)
                    sib = sign > 0 ? wm->cons[sib].prev_sib : wm->cons[sib].next_sib;
            }
            if (sib < 0) return -1;
            int oldcur = wm->cons[cur].percent > 0 ? wm->cons[cur].percent : 1;
            int oldsib = wm->cons[sib].percent > 0 ? wm->cons[sib].percent : 1;
            int newcur = oldcur + sign * delta;
            if (newcur < 5) newcur = 5;
            if (newcur > 95) newcur = 95;
            int diff = newcur - oldcur;
            int newsib = oldsib - diff;
            if (newsib < 5) {
                newsib = 5;
                newcur = oldcur + (oldsib - 5);
                if (newcur < 5) newcur = 5;
                if (newcur > 95) newcur = 95;
            }
            wm->cons[cur].percent = newcur;
            wm->cons[sib].percent = newsib;
            i3_layout(wm);
            return 0;
        }
        cur = p;
    }
    return -1;
}

int i3_move_floating(struct i3_wm *wm, int win_id, int x, int y) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0 || !wm->cons[leaf].floating) return -1;
    wm->cons[leaf].floating_rect.x = x;
    wm->cons[leaf].floating_rect.y = y;
    i3_layout(wm);
    return 0;
}

int i3_resize_floating_edge(struct i3_wm *wm, int win_id, int edge, int dx, int dy) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0 || !wm->cons[leaf].floating) return -1;
    struct i3_rect *r = &wm->cons[leaf].floating_rect;
    if (edge & I3_EDGE_LEFT) {
        int nx = r->x + dx, nw = r->w - dx;
        if (nw < I3_FLOAT_MIN_W) { nx = r->x + r->w - I3_FLOAT_MIN_W; nw = I3_FLOAT_MIN_W; }
        r->x = nx; r->w = nw;
    }
    if (edge & I3_EDGE_RIGHT) {
        r->w += dx;
        if (r->w < I3_FLOAT_MIN_W) r->w = I3_FLOAT_MIN_W;
    }
    if (edge & I3_EDGE_TOP) {
        int ny = r->y + dy, nh = r->h - dy;
        if (nh < I3_FLOAT_MIN_H) { ny = r->y + r->h - I3_FLOAT_MIN_H; nh = I3_FLOAT_MIN_H; }
        r->y = ny; r->h = nh;
    }
    if (edge & I3_EDGE_BOTTOM) {
        r->h += dy;
        if (r->h < I3_FLOAT_MIN_H) r->h = I3_FLOAT_MIN_H;
    }
    i3_layout(wm);
    return 0;
}

int i3_swap_windows(struct i3_wm *wm, int win_a, int win_b) {
    if (!wm || win_a <= 0 || win_b <= 0) return -1;
    if (win_a == win_b) return 0;
    int a = i3_find_window(wm, win_a);
    int b = i3_find_window(wm, win_b);
    if (a < 0 || b < 0 || a == b) return -1;
    if (!is_leaf(wm, a) || !is_leaf(wm, b)) return -1;
    if (wm->cons[a].floating || wm->cons[b].floating) return -1;
    if (wm->cons[a].scratchpad || wm->cons[b].scratchpad) return -1;
    if (workspace_of(wm, a) != workspace_of(wm, b)) return -1;
    int was_a = (wm->focused == a), was_b = (wm->focused == b);
    int tw = wm->cons[a].win_id;
    char tt[I3_TITLE_MAX], tm[I3_MARK_MAX];
    for (int i = 0; i < I3_TITLE_MAX; i++) tt[i] = wm->cons[a].title[i];
    for (int i = 0; i < I3_MARK_MAX; i++) tm[i] = wm->cons[a].mark[i];
    wm->cons[a].win_id = wm->cons[b].win_id;
    i3_copy_title(wm->cons[a].title, wm->cons[b].title);
    i3_copy_mark(wm->cons[a].mark, wm->cons[b].mark);
    wm->cons[b].win_id = tw;
    i3_copy_title(wm->cons[b].title, tt);
    i3_copy_mark(wm->cons[b].mark, tm);
    if (was_a) set_focus(wm, b);
    else if (was_b) set_focus(wm, a);
    i3_layout(wm);
    return 0;
}

int i3_set_mark(struct i3_wm *wm, int win_id, const char *mark) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0) return -1;
    if (!mark || !mark[0]) { wm->cons[leaf].mark[0] = 0; return 0; }
    for (int i = 0; i < I3_MAX_CONS; i++) {
        if (!wm->cons[i].used || wm->cons[i].win_id <= 0 || i == leaf) continue;
        if (wm->cons[i].mark[0] && str_eq_mark(wm->cons[i].mark, mark))
            wm->cons[i].mark[0] = 0;
    }
    i3_copy_mark(wm->cons[leaf].mark, mark);
    return 0;
}

int i3_unmark(struct i3_wm *wm, const char *mark) {
    if (!wm) return -1;
    int n = 0;
    if (!mark || !mark[0]) {
        for (int i = 0; i < I3_MAX_CONS; i++) {
            if (wm->cons[i].used && wm->cons[i].mark[0]) {
                wm->cons[i].mark[0] = 0; n++;
            }
        }
        return n > 0 ? 0 : -1;
    }
    for (int i = 0; i < I3_MAX_CONS; i++) {
        if (wm->cons[i].used && wm->cons[i].mark[0] &&
            str_eq_mark(wm->cons[i].mark, mark)) {
            wm->cons[i].mark[0] = 0; n++;
        }
    }
    return n > 0 ? 0 : -1;
}

int i3_find_mark(const struct i3_wm *wm, const char *mark) {
    if (!wm || !mark || !mark[0]) return -1;
    for (int i = 0; i < I3_MAX_CONS; i++) {
        if (!wm->cons[i].used || wm->cons[i].win_id <= 0) continue;
        if (wm->cons[i].mark[0] && str_eq_mark(wm->cons[i].mark, mark))
            return wm->cons[i].win_id;
    }
    return -1;
}

int i3_move_to_scratchpad(struct i3_wm *wm) {
    if (!wm || !is_leaf(wm, wm->focused)) return -1;
    int leaf = wm->focused;
    if (wm->cons[leaf].scratchpad && wm->cons[leaf].parent < 0) return 0;
    if (wm->cons[leaf].floating) unlink_child(wm, leaf);
    else detach_tiled_leaf(wm, leaf);
    wm->cons[leaf].floating = 1;
    wm->cons[leaf].scratchpad = 1;
    wm->cons[leaf].fullscreen = 0;
    wm->cons[leaf].visible = 0;
    wm->cons[leaf].float_parent = -1;
    wm->cons[leaf].float_sib = -1;
    wm->cons[leaf].float_prev = -1;
    wm->cons[leaf].float_after = 0;
    wm->cons[leaf].float_percent = 0;
    wm->cons[leaf].float_layout = I3_L_DEFAULT;
    wm->cons[leaf].z = ++wm->z_top;
    int w = wm->work_w * 60 / 100;
    int h = wm->work_h * 60 / 100;
    if (w < I3_FLOAT_MIN_W) w = I3_FLOAT_MIN_W;
    if (h < I3_FLOAT_MIN_H) h = I3_FLOAT_MIN_H;
    wm->cons[leaf].floating_rect = (struct i3_rect){
        wm->work_x + (wm->work_w - w) / 2,
        wm->work_y + (wm->work_h - h) / 2, w, h };
    wm->focused = pick_focus_in_ws(wm, wm->current_ws);
    if (wm->focused >= 0) refresh_focus_path(wm);
    i3_layout(wm);
    return 0;
}

int i3_scratchpad_show(struct i3_wm *wm) {
    if (!wm) return -1;
    int leaf = -1, bestz = -1;
    for (int i = 0; i < I3_MAX_CONS; i++) {
        if (!wm->cons[i].used || wm->cons[i].win_id <= 0) continue;
        if (!wm->cons[i].scratchpad) continue;
        if (wm->cons[i].z > bestz) { bestz = wm->cons[i].z; leaf = i; }
    }
    if (leaf < 0) return -1;
    int ws = wm->workspaces[wm->current_ws];
    if (wm->cons[leaf].parent == ws) {
        if (wm->focused == leaf) {
            unlink_child(wm, leaf);
            wm->cons[leaf].visible = 0;
            wm->focused = pick_focus_in_ws(wm, wm->current_ws);
            if (wm->focused >= 0) refresh_focus_path(wm);
            i3_layout(wm);
            return 0;
        }
        set_focus(wm, leaf);
        i3_layout(wm);
        return 0;
    }
    if (wm->cons[leaf].parent >= 0) unlink_child(wm, leaf);
    wm->cons[leaf].floating = 1;
    wm->cons[leaf].fullscreen = 0;
    wm->cons[leaf].visible = 1;
    int w = wm->work_w * 60 / 100;
    int h = wm->work_h * 60 / 100;
    if (w < I3_FLOAT_MIN_W) w = I3_FLOAT_MIN_W;
    if (h < I3_FLOAT_MIN_H) h = I3_FLOAT_MIN_H;
    wm->cons[leaf].floating_rect = (struct i3_rect){
        wm->work_x + (wm->work_w - w) / 2,
        wm->work_y + (wm->work_h - h) / 2, w, h };
    wm->cons[leaf].z = ++wm->z_top;
    link_child(wm, ws, leaf);
    wm->cons[leaf].percent = 100;
    set_focus(wm, leaf);
    i3_layout(wm);
    return 0;
}

int i3_scratchpad_visible(const struct i3_wm *wm) {
    if (!wm) return 0;
    int n = 0;
    for (int i = 0; i < I3_MAX_CONS; i++)
        if (wm->cons[i].used && wm->cons[i].win_id > 0 &&
            wm->cons[i].scratchpad && wm->cons[i].parent >= 0) n++;
    return n;
}

int i3_visible_cons(struct i3_wm *wm, int *out, int max) {
    if (!wm || !out || max <= 0) return 0;
    int n = 0;
    int wc = wm->workspaces[wm->current_ws];
    /* once döşemeli yapraklar (agac sirasi), sonra floating z sirasi */
    int stack[I3_MAX_CONS];
    int sp = 0;
    stack[sp++] = wc;
    while (sp > 0) {
        int idx = stack[--sp];
        if (idx < 0 || !wm->cons[idx].used || !wm->cons[idx].visible) continue;
        if (wm->cons[idx].win_id > 0) {
            if (!wm->cons[idx].floating && n < max) out[n++] = idx;
            continue;
        }
        /* cocuklari saga dogru yig ki pop ile soldan baslasin */
        for (int c = wm->cons[idx].last_child; c >= 0; c = wm->cons[c].prev_sib)
            if (!wm->cons[c].floating && sp < I3_MAX_CONS) stack[sp++] = c;
    }
    int fl[I3_MAX_CONS], fn = 0;
    for (int c = wm->cons[wc].first_child; c >= 0; c = wm->cons[c].next_sib) {
        if (!wm->cons[c].floating || wm->cons[c].win_id <= 0) continue;
        if (wm->cons[c].visible && fn < I3_MAX_CONS) fl[fn++] = c;
    }
    for (int i = 0; i < fn; i++)
        for (int j = i + 1; j < fn; j++)
            if (wm->cons[fl[j]].z < wm->cons[fl[i]].z) {
                int t = fl[i]; fl[i] = fl[j]; fl[j] = t;
            }
    for (int i = 0; i < fn && n < max; i++) out[n++] = fl[i];
    return n;
}

int i3_window_frame(const struct i3_wm *wm, int win_id, struct i3_rect *frame,
                    int *floating, int *fullscreen, int *focused) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0) return -1;
    if (frame) *frame = wm->cons[leaf].rect;
    if (floating) *floating = wm->cons[leaf].floating;
    if (fullscreen) *fullscreen = wm->cons[leaf].fullscreen;
    if (focused) *focused = (wm->focused == leaf);
    return 0;
}

int i3_client_rect(const struct i3_wm *wm, int win_id, struct i3_rect *client) {
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0 || !client) return -1;
    struct i3_rect r = wm->cons[leaf].rect;
    if (wm->cons[leaf].fullscreen) {
        *client = r;
        return 0;
    }
    if (wm->cons[leaf].floating) {
        client->x = r.x + I3_BORDER;
        client->y = r.y + I3_BORDER + I3_TITLE_H;
        client->w = r.w - 2 * I3_BORDER;
        client->h = r.h - 2 * I3_BORDER - I3_TITLE_H;
    } else {
        client->x = r.x + I3_BORDER;
        client->y = r.y + I3_BORDER;
        client->w = r.w - 2 * I3_BORDER;
        client->h = r.h - 2 * I3_BORDER;
    }
    if (client->w < 1) client->w = 1;
    if (client->h < 1) client->h = 1;
    return 0;
}

static int hit_floating(struct i3_wm *wm, int x, int y, int *region, int *edge, int *out) {
    int best = -1, bestz = -1;
    for (int i = 0; i < I3_MAX_CONS; i++) {
        struct i3_con *c = &wm->cons[i];
        if (!c->used || c->win_id <= 0 || !c->floating || !c->visible) continue;
        if (x < c->rect.x || y < c->rect.y ||
            x >= c->rect.x + c->rect.w || y >= c->rect.y + c->rect.h) continue;
        if (c->z > bestz) { bestz = c->z; best = i; }
    }
    if (best < 0) return 0;
    struct i3_con *c = &wm->cons[best];
    int rx = c->rect.x, ry = c->rect.y, rw = c->rect.w, rh = c->rect.h;
    *out = best; *edge = 0;
    int cbx = rx + rw - I3_BORDER - 16;
    int cby = ry + I3_BORDER;
    if (x >= cbx && x < cbx + 16 && y >= cby && y < cby + I3_TITLE_H) {
        *region = I3_REGION_CLOSE;
        return 1;
    }
    if (y < ry + I3_BORDER) { *region = I3_REGION_BORDER; *edge = I3_EDGE_TOP; return 1; }
    if (y < ry + I3_BORDER + I3_TITLE_H) { *region = I3_REGION_TITLE; return 1; }
    if (x < rx + 3) { *region = I3_REGION_BORDER; *edge = I3_EDGE_LEFT; return 1; }
    if (x >= rx + rw - 3) { *region = I3_REGION_BORDER; *edge = I3_EDGE_RIGHT; return 1; }
    if (y >= ry + rh - 3) { *region = I3_REGION_BORDER; *edge = I3_EDGE_BOTTOM; return 1; }
    *region = I3_REGION_CLIENT;
    return 1;
}

static int hit_tiled(struct i3_wm *wm, int idx, int x, int y, int *region,
                     int *edge, int *out) {
    struct i3_con *c = &wm->cons[idx];
    if (!c->used || !c->visible) return 0;
    if (x < c->rect.x || y < c->rect.y ||
        x >= c->rect.x + c->rect.w || y >= c->rect.y + c->rect.h) return 0;
    if (c->win_id > 0) {
        *region = I3_REGION_CLIENT; *edge = 0; *out = idx;
        return 1;
    }
    if (c->layout == I3_L_STACKED || c->layout == I3_L_TABBED) {
        int n = 0;
        for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib)
            if (!wm->cons[ch].floating) n++;
        if (n > 0) {
            int i = 0;
            for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib) {
                if (wm->cons[ch].floating) continue;
                struct i3_rect tr;
                if (c->layout == I3_L_TABBED) {
                    tr.x = c->rect.x + c->rect.w * i / n;
                    tr.w = c->rect.w / n;
                    tr.y = c->rect.y; tr.h = I3_TAB_H;
                } else {
                    tr.x = c->rect.x; tr.w = c->rect.w;
                    tr.y = c->rect.y + i * I3_TAB_H; tr.h = I3_TAB_H;
                }
                if (x >= tr.x && x < tr.x + tr.w &&
                    y >= tr.y && y < tr.y + tr.h) {
                    int leaf = first_leaf_subtree(wm, ch);
                    if (leaf < 0) leaf = last_leaf_subtree(wm, ch);
                    if (leaf >= 0) {
                        *out = leaf; *region = I3_REGION_TAB; *edge = 0;
                        return 1;
                    }
                }
                i++;
            }
        }
    }
    for (int ch = c->first_child; ch >= 0; ch = wm->cons[ch].next_sib) {
        if (wm->cons[ch].floating) continue;
        if (hit_tiled(wm, ch, x, y, region, edge, out)) return 1;
    }
    return 0;
}

int i3_hit_test(struct i3_wm *wm, int x, int y, int *out_region, int *out_edge,
                int *out_con) {
    if (!wm) return 0;
    if (out_region) *out_region = I3_REGION_NONE;
    if (out_edge) *out_edge = 0;
    if (out_con) *out_con = -1;
    int reg = 0, edge = 0, con = -1;
    if (hit_floating(wm, x, y, &reg, &edge, &con)) {
        if (out_region) *out_region = reg;
        if (out_edge) *out_edge = edge;
        if (out_con) *out_con = con;
        return 1;
    }
    int nout = wm->noutputs > 0 ? wm->noutputs : 1;
    for (int o = 0; o < nout; o++) {
        int ws = (o < wm->noutputs) ? wm->output_ws[o] : wm->current_ws;
        if (ws < 0 || ws >= I3_MAX_WORKSPACES) continue;
        int wc = wm->workspaces[ws];
        if (hit_tiled(wm, wc, x, y, &reg, &edge, &con)) {
            if (out_region) *out_region = reg;
            if (out_edge) *out_edge = edge;
            if (out_con) *out_con = con;
            return 1;
        }
    }
    return 0;
}
