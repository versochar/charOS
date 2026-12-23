/* charOS X11 protokol cekirdegi (Faz 1).
 * Gercek X11 wire protokolunun ilk alt kumesi: baglanti kurulumu, atomlar,
 * pencere agaci, ozellikler, yonlendirilen Map/Configure istekleri, odak ve
 * temel olaylar. Agir cizim/uzantilar sonraki adimlarda eklenir. */
#include "x11_proto.h"

static void xzero(void *p, int n) {
    u8 *b = (u8 *)p;
    for (int i = 0; i < n; i++) b[i] = 0;
}
static void xcopy(void *d, const void *s, int n) {
    u8 *dd = (u8 *)d; const u8 *ss = (const u8 *)s;
    for (int i = 0; i < n; i++) dd[i] = ss[i];
}
static int xstrlen(const char *s) {
    int n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}
static int xstreq(const char *a, const char *b) {
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}
static u16 xrd16(const u8 *p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}
static u32 xrd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void xwr16(u8 *p, u16 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8);
}
static void xwr32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static int xpad4(int n) { return (n + 3) & ~3; }

static const char *const x11_predef_names[68] = {
    "PRIMARY", "SECONDARY", "ARC", "ATOM", "BITMAP", "CARDINAL", "COLORMAP",
    "CURSOR", "CUT_BUFFER0", "CUT_BUFFER1", "CUT_BUFFER2", "CUT_BUFFER3",
    "CUT_BUFFER4", "CUT_BUFFER5", "CUT_BUFFER6", "CUT_BUFFER7", "DRAWABLE",
    "FONT", "INTEGER", "PIXMAP", "POINT", "RECTANGLE", "RESOURCE_MANAGER",
    "RGB_COLOR_MAP", "RGB_BEST_MAP", "RGB_BLUE_MAP", "RGB_DEFAULT_MAP",
    "RGB_GRAY_MAP", "RGB_GREEN_MAP", "RGB_RED_MAP", "STRING", "VISUALID",
    "WINDOW", "WM_COMMAND", "WM_HINTS", "WM_CLIENT_MACHINE", "WM_ICON_NAME",
    "WM_ICON_SIZE", "WM_NAME", "WM_NORMAL_HINTS", "WM_SIZE_HINTS",
    "WM_ZOOM_HINTS", "MIN_SPACE", "NORM_SPACE", "MAX_SPACE", "END_SPACE",
    "SUPERSCRIPT_X", "SUPERSCRIPT_Y", "SUBSCRIPT_X", "SUBSCRIPT_Y",
    "UNDERLINE_POSITION", "UNDERLINE_THICKNESS", "STRIKEOUT_ASCENT",
    "STRIKEOUT_DESCENT", "ITALIC_ANGLE", "X_HEIGHT", "QUAD_WIDTH", "WEIGHT",
    "POINT_SIZE", "RESOLUTION", "COPYRIGHT", "NOTICE", "FONT_NAME",
    "FAMILY_NAME", "FULL_NAME", "CAP_HEIGHT", "WM_CLASS", "WM_TRANSIENT_FOR"
};

static struct x11_conn *conn_find(struct x11_srv *s, u32 id) {
    for (int i = 0; i < X11_MAX_CONNS; i++)
        if (s->conns[i].used && s->conns[i].id == id) return &s->conns[i];
    return 0;
}
static int conn_slot(struct x11_srv *s, const struct x11_conn *c) {
    return (int)(c - s->conns);
}
static struct x11_window *win_find(struct x11_srv *s, u32 id) {
    for (int i = 0; i < X11_MAX_WINDOWS; i++)
        if (s->windows[i].used && s->windows[i].id == id) return &s->windows[i];
    return 0;
}
static struct x11_window *win_alloc(struct x11_srv *s) {
    for (int i = 0; i < X11_MAX_WINDOWS; i++)
        if (!s->windows[i].used) return &s->windows[i];
    return 0;
}
static int atom_find_name(struct x11_srv *s, const char *name) {
    for (int i = 0; i < s->natoms; i++)
        if (s->atom_names[i][0] && xstreq(s->atom_names[i], name)) return i + 1;
    return 0;
}
static int atom_name_copy(char dst[X11_ATOM_NAME_MAX], const char *src, int n) {
    int i = 0;
    if (!dst || !src) return -1;
    while (i < n && i < X11_ATOM_NAME_MAX - 1 && src[i]) {
        dst[i] = src[i]; i++;
    }
    dst[i] = 0;
    return i;
}
static u32 atom_intern(struct x11_srv *s, const char *name, int create) {
    int id = atom_find_name(s, name);
    if (id) return (u32)id;
    if (!create) return 0;
    if (s->natoms >= X11_MAX_ATOMS) return 0;
    s->natoms++;
    atom_name_copy(s->atom_names[s->natoms - 1], name, xstrlen(name));
    return (u32)s->natoms;
}

static int conn_out(struct x11_conn *c, const u8 *data, int n) {
    if (!c || n < 0 || c->outlen + n > X11_OUTBUF_MAX) return -1;
    xcopy(c->out + c->outlen, data, n);
    c->outlen += n;
    return 0;
}
static void send_error(struct x11_srv *s, struct x11_conn *c, u16 seq,
                       u8 code, u32 resid, u8 major, u16 minor) {
    (void)s;
    u8 ev[32]; xzero(ev, 32);
    ev[0] = X11_EV_ERROR; ev[1] = code;
    xwr16(ev + 2, seq); xwr32(ev + 4, resid);
    xwr16(ev + 8, minor); ev[10] = major;
    (void)conn_out(c, ev, 32);
}

static void ev_notify_mask(struct x11_srv *s, u32 win_id, u32 mask, const u8 ev[32]) {
    struct x11_window *w = win_find(s, win_id);
    if (!w) return;
    for (int i = 0; i < X11_MAX_CONNS; i++) {
        if (!s->conns[i].used) continue;
        if (w->event_masks[i] & mask) (void)conn_out(&s->conns[i], ev, 32);
    }
}
static int has_selector(struct x11_srv *s, struct x11_window *w, u32 mask) {
    if (!w) return 0;
    for (int i = 0; i < X11_MAX_CONNS; i++)
        if (s->conns[i].used && (w->event_masks[i] & mask)) return 1;
    return 0;
}

static void send_create_notify(struct x11_srv *s, struct x11_window *parent,
                               struct x11_window *w, u16 seq) {
    if (!parent) return;
    u8 ev[32]; xzero(ev, 32);
    ev[0] = X11_EV_CREATE_NOTIFY; xwr16(ev + 2, seq);
    xwr32(ev + 4, parent->id); xwr32(ev + 8, w->id);
    xwr16(ev + 12, (u16)(short)w->x); xwr16(ev + 14, (u16)(short)w->y);
    xwr16(ev + 16, (u16)w->width); xwr16(ev + 18, (u16)w->height);
    xwr16(ev + 20, (u16)w->border_width); ev[22] = (u8)(w->override_redirect ? 1 : 0);
    ev_notify_mask(s, parent->id, X11_MASK_SUBSTRUCTURE_NOTIFY, ev);
}
static void send_map_notify(struct x11_srv *s, struct x11_window *w, u16 seq) {
    u8 ev[32]; xzero(ev, 32);
    ev[0] = X11_EV_MAP_NOTIFY; xwr16(ev + 2, seq);
    xwr32(ev + 4, w->id); xwr32(ev + 8, w->id);
    ev[12] = (u8)(w->override_redirect ? 1 : 0);
    ev_notify_mask(s, w->id, X11_MASK_STRUCTURE_NOTIFY, ev);
    ev_notify_mask(s, w->parent, X11_MASK_SUBSTRUCTURE_NOTIFY, ev);
}
static void send_unmap_notify(struct x11_srv *s, struct x11_window *w, u16 seq) {
    u8 ev[32]; xzero(ev, 32);
    ev[0] = X11_EV_UNMAP_NOTIFY; xwr16(ev + 2, seq);
    xwr32(ev + 4, w->id); xwr32(ev + 8, w->id);
    ev_notify_mask(s, w->id, X11_MASK_STRUCTURE_NOTIFY, ev);
    ev_notify_mask(s, w->parent, X11_MASK_SUBSTRUCTURE_NOTIFY, ev);
}
static void send_destroy_notify(struct x11_srv *s, struct x11_window *w, u16 seq) {
    u8 ev[32]; xzero(ev, 32);
    ev[0] = X11_EV_DESTROY_NOTIFY; xwr16(ev + 2, seq);
    xwr32(ev + 4, w->id); xwr32(ev + 8, w->id);
    ev_notify_mask(s, w->id, X11_MASK_STRUCTURE_NOTIFY, ev);
    ev_notify_mask(s, w->parent, X11_MASK_SUBSTRUCTURE_NOTIFY, ev);
}
static void send_configure_notify(struct x11_srv *s, struct x11_window *w, u16 seq) {
    u8 ev[32]; xzero(ev, 32);
    ev[0] = X11_EV_CONFIGURE_NOTIFY; xwr16(ev + 2, seq);
    xwr32(ev + 4, w->id); xwr32(ev + 8, w->id);
    xwr16(ev + 16, (u16)(short)w->x); xwr16(ev + 18, (u16)(short)w->y);
    xwr16(ev + 20, (u16)w->width); xwr16(ev + 22, (u16)w->height);
    xwr16(ev + 24, (u16)w->border_width);
    ev[26] = (u8)(w->override_redirect ? 1 : 0);
    ev_notify_mask(s, w->id, X11_MASK_STRUCTURE_NOTIFY, ev);
    ev_notify_mask(s, w->parent, X11_MASK_SUBSTRUCTURE_NOTIFY, ev);
}
static void send_property_notify(struct x11_srv *s, u32 window, u32 atom,
                                 int deleted, u16 seq) {
    u8 ev[32]; xzero(ev, 32);
    ev[0] = X11_EV_PROPERTY_NOTIFY; xwr16(ev + 2, seq);
    xwr32(ev + 4, window); xwr32(ev + 8, atom);
    ev[16] = (u8)(deleted ? 1 : 0);
    ev_notify_mask(s, window, X11_MASK_PROPERTY_CHANGE, ev);
}
static void send_focus_notify(struct x11_srv *s, u32 window, int in, u16 seq) {
    if (!window) return;
    u8 ev[32]; xzero(ev, 32);
    ev[0] = (u8)(in ? X11_EV_FOCUS_IN : X11_EV_FOCUS_OUT);
    xwr16(ev + 2, seq);
    xwr32(ev + 4, window);
    ev_notify_mask(s, window, X11_MASK_FOCUS_CHANGE, ev);
}

static int setup_reply(struct x11_srv *s, struct x11_conn *c) {
    u8 b[8 + 144];
    xzero(b, sizeof(b));
    int vendor_len = 6;
    const char *vendor = "charOS";
    int nformats = 4;
    int body_len = 32 + xpad4(vendor_len) + nformats * 8 + 40 + 8 + 24;
    b[0] = 1; /* Setup success */
    xwr16(b + 2, X11_PROTO_MAJOR); xwr16(b + 4, X11_PROTO_MINOR);
    xwr16(b + 6, (u16)(body_len / 4));
    u8 *p = b + 8;
    xwr32(p + 0, 1);                       /* release */
    xwr32(p + 4, c->rid_base);
    xwr32(p + 8, c->rid_mask);
    xwr32(p + 12, 0);                      /* motion buffer size */
    xwr16(p + 16, (u16)vendor_len);
    xwr16(p + 18, (u16)(X11_INBUF_MAX / 4));
    p[20] = 1;                             /* roots */
    p[21] = (u8)nformats;
    p[22] = 0;                             /* image byte order LSB */
    p[23] = 0;                             /* bitmap bit order LSB */
    p[24] = 32; p[25] = 32;                /* scanline unit/pad */
    p[26] = 8; p[27] = 255;                /* keycode range */
    int o = 32;
    for (int i = 0; i < vendor_len; i++) p[o++] = (u8)vendor[i];
    while (o < 32 + xpad4(vendor_len)) p[o++] = 0;
    static const u8 fmts[4][3] = { {1,1,32}, {8,8,32}, {24,32,32}, {32,32,32} };
    for (int i = 0; i < 4; i++) {
        p[o++] = fmts[i][0]; p[o++] = fmts[i][1]; p[o++] = fmts[i][2]; p[o++] = 0;
        xwr32(p + o, 0); o += 4;
    }
    /* xWindowRoot 40B */
    xwr32(p + o + 0, s->root);
    xwr32(p + o + 4, X11_ROOT_COLORMAP);
    xwr32(p + o + 8, 0x00FFFFFFu);
    xwr32(p + o + 12, 0);
    xwr32(p + o + 16, 0);
    xwr16(p + o + 20, (u16)s->width);
    xwr16(p + o + 22, (u16)s->height);
    xwr16(p + o + 24, 0); xwr16(p + o + 26, 0);
    xwr16(p + o + 28, 1); xwr16(p + o + 30, 1);
    xwr32(p + o + 32, X11_ROOT_VISUAL);
    p[o + 36] = 0; p[o + 37] = 0; p[o + 38] = 24; p[o + 39] = 1;
    o += 40;
    /* xDepth 8B */
    p[o + 0] = 24; p[o + 1] = 0;
    xwr16(p + o + 2, 1); xwr32(p + o + 4, 0);
    o += 8;
    /* xVisualType 24B */
    xwr32(p + o + 0, X11_ROOT_VISUAL);
    p[o + 4] = 4; /* TrueColor */
    p[o + 5] = 8;
    xwr16(p + o + 6, 256);
    xwr32(p + o + 8, 0x00FF0000u);
    xwr32(p + o + 12, 0x0000FF00u);
    xwr32(p + o + 16, 0x000000FFu);
    xwr32(p + o + 20, 0);
    o += 24;
    return conn_out(c, b, 8 + o);
}

void x11_srv_init(struct x11_srv *s, int width, int height) {
    xzero(s, (int)sizeof(*s));
    s->width = width > 0 ? width : 1280;
    s->height = height > 0 ? height : 800;
    s->root = X11_ROOT_WINDOW;
    s->focus = s->root;
    s->natoms = 68;
    for (int i = 0; i < 68; i++)
        atom_name_copy(s->atom_names[i], x11_predef_names[i], X11_ATOM_NAME_MAX);
    struct x11_window *r = &s->windows[0];
    r->used = 1; r->id = X11_ROOT_WINDOW; r->owner_slot = -1; r->parent = 0;
    r->is_root = 1; r->mapped = 1; r->map_state = 2; r->depth = 24;
    r->wclass = 1; r->visual = X11_ROOT_VISUAL; r->colormap = X11_ROOT_COLORMAP;
    r->width = s->width; r->height = s->height; r->border_width = 0;
}

int x11_srv_add_conn(struct x11_srv *s, u32 conn_id) {
    if (!conn_id || conn_find(s, conn_id)) return -1;
    for (int i = 0; i < X11_MAX_CONNS; i++) {
        if (s->conns[i].used) continue;
        struct x11_conn *c = &s->conns[i];
        xzero(c, (int)sizeof(*c));
        c->used = 1; c->id = conn_id;
        c->rid_base = X11_FIRST_CLIENT_BASE + (u32)i * X11_CLIENT_STRIDE;
        c->rid_mask = X11_RESOURCE_MASK;
        return i;
    }
    return -1;
}
int x11_srv_remove_conn(struct x11_srv *s, u32 conn_id) {
    struct x11_conn *c = conn_find(s, conn_id);
    if (!c) return -1;
    int slot = conn_slot(s, c);
    for (int i = 0; i < X11_MAX_WINDOWS; i++) {
        if (!s->windows[i].used) continue;
        s->windows[i].event_masks[slot] = 0;
        if (s->windows[i].owner_slot == slot) s->windows[i].owner_slot = -1;
    }
    c->used = 0;
    return 0;
}
u32 x11_srv_root(const struct x11_srv *s) { return s->root; }
u32 x11_srv_focus(const struct x11_srv *s) { return s->focus; }
u32 x11_srv_resource_base(const struct x11_srv *s, u32 conn_id) {
    struct x11_conn *c = conn_find((struct x11_srv *)s, conn_id);
    return c ? c->rid_base : 0;
}
int x11_srv_window_count(const struct x11_srv *s) {
    int n = 0;
    for (int i = 0; i < X11_MAX_WINDOWS; i++) if (s->windows[i].used) n++;
    return n;
}
int x11_srv_window_exists(const struct x11_srv *s, u32 id) {
    return win_find((struct x11_srv *)s, id) != 0;
}
int x11_srv_window_geometry(const struct x11_srv *s, u32 id, int *x, int *y,
                            int *w, int *h, int *border, int *mapped) {
    struct x11_window *win = win_find((struct x11_srv *)s, id);
    if (!win) return -1;
    if (x) *x = win->x;
    if (y) *y = win->y;
    if (w) *w = win->width;
    if (h) *h = win->height;
    if (border) *border = win->border_width;
    if (mapped) *mapped = win->mapped;
    return 0;
}
int x11_srv_atom_lookup(const struct x11_srv *s, const char *name) {
    return atom_find_name((struct x11_srv *)s, name);
}
const char *x11_srv_atom_name(const struct x11_srv *s, u32 atom) {
    if (atom == 0 || atom > (u32)s->natoms) return 0;
    return s->atom_names[atom - 1];
}
int x11_srv_property_count(const struct x11_srv *s, u32 window) {
    int n = 0;
    for (int i = 0; i < X11_MAX_PROPS; i++)
        if (s->props[i].used && s->props[i].window == window) n++;
    return n;
}
int x11_srv_pending(struct x11_srv *s, u32 conn_id) {
    struct x11_conn *c = conn_find(s, conn_id);
    return c ? c->outlen : 0;
}
int x11_srv_drain(struct x11_srv *s, u32 conn_id, u8 *out, int cap) {
    struct x11_conn *c = conn_find(s, conn_id);
    if (!c || !out || cap < 0) return -1;
    int n = c->outlen < cap ? c->outlen : cap;
    xcopy(out, c->out, n);
    for (int i = n; i < c->outlen; i++) c->out[i - n] = c->out[i];
    c->outlen -= n;
    return n;
}

static void destroy_window_recursive(struct x11_srv *s, u32 id, int notify, u16 seq) {
    struct x11_window *w = win_find(s, id);
    if (!w || w->is_root) return;
    for (int i = 0; i < X11_MAX_WINDOWS; i++) {
        if (s->windows[i].used && s->windows[i].parent == id)
            destroy_window_recursive(s, s->windows[i].id, notify, seq);
    }
    w = win_find(s, id);
    if (!w) return;
    if (notify) send_destroy_notify(s, w, seq);
    for (int i = 0; i < X11_MAX_PROPS; i++)
        if (s->props[i].used && s->props[i].window == id) s->props[i].used = 0;
    if (s->focus == id) s->focus = s->root;
    w->used = 0;
}

static int find_prop(struct x11_srv *s, u32 window, u32 atom) {
    for (int i = 0; i < X11_MAX_PROPS; i++)
        if (s->props[i].used && s->props[i].window == window && s->props[i].atom == atom)
            return i;
    return -1;
}
static int new_prop(struct x11_srv *s) {
    for (int i = 0; i < X11_MAX_PROPS; i++)
        if (!s->props[i].used) {
            xzero(&s->props[i], (int)sizeof(s->props[i]));
            s->props[i].used = 1;
            return i;
        }
    return -1;
}

static void handle_create_window(struct x11_srv *s, struct x11_conn *c, int slot,
                                 const u8 *req, int len, u16 seq) {
    if (len < 32) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u32 wid = xrd32(req + 4), parent_id = xrd32(req + 8);
    struct x11_window *parent = win_find(s, parent_id);
    if (!parent) { send_error(s, c, seq, X11_ERR_WINDOW, parent_id, req[0], 0); return; }
    if (win_find(s, wid)) { send_error(s, c, seq, X11_ERR_ID_CHOICE, wid, req[0], 0); return; }
    struct x11_window *w = win_alloc(s);
    if (!w) { send_error(s, c, seq, X11_ERR_ID_CHOICE, wid, req[0], 0); return; }
    xzero(w, (int)sizeof(*w));
    w->used = 1; w->id = wid; w->owner_slot = slot; w->parent = parent_id;
    w->depth = req[1];
    w->x = (short)xrd16(req + 12); w->y = (short)xrd16(req + 14);
    w->width = xrd16(req + 16); w->height = xrd16(req + 18);
    w->border_width = xrd16(req + 20);
    w->wclass = xrd16(req + 22);
    w->visual = xrd32(req + 24);
    u32 vmask = xrd32(req + 28);
    int off = 32;
    int too_short = 0;
    for (int bit = 0; bit < 15; bit++) {
        if (!(vmask & (1u << bit))) continue;
        if (off + 4 > len) { too_short = 1; break; }
        u32 val = xrd32(req + off); off += 4;
        if (bit == 1) w->backing_pixel = val;
        else if (bit == 3) w->border_pixel = val;
        else if (bit == 9) w->override_redirect = val ? 1 : 0;
        else if (bit == 11) w->event_masks[slot] = val;
        else if (bit == 12) w->do_not_propagate = val;
        else if (bit == 13) w->colormap = val;
    }
    if (too_short) { w->used = 0; send_error(s, c, seq, X11_ERR_LENGTH, wid, req[0], 0); return; }
    if (!w->depth) w->depth = (u8)parent->depth;
    if (!w->visual) w->visual = X11_ROOT_VISUAL;
    if (!w->colormap) w->colormap = X11_ROOT_COLORMAP;
    w->map_state = 0;
    send_create_notify(s, parent, w, seq);
}

static void handle_change_attrs(struct x11_srv *s, struct x11_conn *c, int slot,
                                const u8 *req, int len, u16 seq) {
    if (len < 12) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u32 wid = xrd32(req + 4);
    struct x11_window *w = win_find(s, wid);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    u32 vmask = xrd32(req + 8);
    int off = 12;
    for (int bit = 0; bit < 15; bit++) {
        if (!(vmask & (1u << bit))) continue;
        if (off + 4 > len) { send_error(s, c, seq, X11_ERR_LENGTH, wid, req[0], 0); return; }
        u32 val = xrd32(req + off); off += 4;
        if (bit == 1) w->backing_pixel = val;
        else if (bit == 3) w->border_pixel = val;
        else if (bit == 9) w->override_redirect = val ? 1 : 0;
        else if (bit == 11) w->event_masks[slot] = val;
        else if (bit == 12) w->do_not_propagate = val;
        else if (bit == 13) w->colormap = val;
    }
}

static void handle_get_win_attrs(struct x11_srv *s, struct x11_conn *c, int slot,
                                 const u8 *req, int len, u16 seq) {
    u32 wid = len >= 8 ? xrd32(req + 4) : 0;
    struct x11_window *w = win_find(s, wid);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq);
    xwr32(r + 8, w->visual);
    xwr16(r + 12, w->wclass);
    r[14] = 0; r[15] = 0;
    xwr32(r + 16, 0);
    xwr32(r + 20, w->backing_pixel);
    r[24] = 0; r[25] = 0; r[26] = w->map_state;
    r[27] = (u8)(w->override_redirect ? 1 : 0);
    xwr32(r + 28, w->colormap);
    u32 all = 0;
    for (int i = 0; i < X11_MAX_CONNS; i++) all |= w->event_masks[i];
    /* allEventMasks/yourEventMask/doNotPropagate xGetWindowAttributesReply
     * icinde 32..44 arasindadir; reply base 32 bayttir, 44 bayt icin
     * ekstra 12 bayt gerekir (X11 protocol'de bu alanlar base reply'in
     * devamidir; bu nedenle 44 bayt dogrudan gonderilir). */
    u8 r2[44]; xzero(r2, 44); xcopy(r2, r, 32);
    xwr32(r2 + 4, 3); /* 32B + 12B ek alan */
    xwr32(r2 + 32, all);
    xwr32(r2 + 36, w->event_masks[slot]);
    xwr16(r2 + 40, (u16)w->do_not_propagate);
    xwr16(r2 + 42, 0);
    /* xGetWindowAttributesReply 44 bayttir; reply length 0'dir. */
    (void)conn_out(c, r2, 44);
}

static void handle_map_window(struct x11_srv *s, struct x11_conn *c,
                              const u8 *req, int len, u16 seq, int map) {
    u32 wid = len >= 8 ? xrd32(req + 4) : 0;
    struct x11_window *w = win_find(s, wid);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    if (w->is_root) return;
    struct x11_window *parent = win_find(s, w->parent);
    if (map) {
        if (!w->override_redirect && parent &&
            has_selector(s, parent, X11_MASK_SUBSTRUCTURE_REDIRECT)) {
            u8 ev[32]; xzero(ev, 32);
            ev[0] = X11_EV_MAP_REQUEST; xwr16(ev + 2, seq);
            xwr32(ev + 4, parent->id); xwr32(ev + 8, w->id);
            ev_notify_mask(s, parent->id, X11_MASK_SUBSTRUCTURE_REDIRECT, ev);
            return;
        }
        if (!w->mapped) {
            w->mapped = 1; w->map_state = 2;
            if (parent && parent->mapped) { /* viewable */ }
            send_map_notify(s, w, seq);
        }
    } else if (w->mapped) {
        w->mapped = 0; w->map_state = 0;
        send_unmap_notify(s, w, seq);
    }
}

static void handle_destroy_window(struct x11_srv *s, struct x11_conn *c,
                                  const u8 *req, int len, u16 seq) {
    u32 wid = len >= 8 ? xrd32(req + 4) : 0;
    struct x11_window *w = win_find(s, wid);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    if (w->is_root) { send_error(s, c, seq, X11_ERR_MATCH, wid, req[0], 0); return; }
    destroy_window_recursive(s, wid, 1, seq);
}

static void handle_configure_window(struct x11_srv *s, struct x11_conn *c,
                                    const u8 *req, int len, u16 seq) {
    if (len < 12) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u32 wid = xrd32(req + 4);
    struct x11_window *w = win_find(s, wid);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    u16 mask = xrd16(req + 8);
    int off = 12;
    u32 vals[7]; int have[7] = {0};
    for (int bit = 0; bit < 7; bit++) {
        if (!(mask & (1u << bit))) continue;
        if (off + 4 > len) { send_error(s, c, seq, X11_ERR_LENGTH, wid, req[0], 0); return; }
        vals[bit] = xrd32(req + off); have[bit] = 1; off += 4;
    }
    struct x11_window *parent = win_find(s, w->parent);
    if (parent && !w->override_redirect &&
        has_selector(s, parent, X11_MASK_SUBSTRUCTURE_REDIRECT)) {
        u8 ev[32]; xzero(ev, 32);
        ev[0] = X11_EV_CONFIGURE_REQUEST; xwr16(ev + 2, seq);
        xwr32(ev + 4, parent->id); xwr32(ev + 8, w->id);
        xwr32(ev + 12, 0);
        xwr16(ev + 16, (u16)(short)(have[0] ? (int)vals[0] : w->x));
        xwr16(ev + 18, (u16)(short)(have[1] ? (int)vals[1] : w->y));
        xwr16(ev + 20, (u16)(have[2] ? vals[2] : (u32)w->width));
        xwr16(ev + 22, (u16)(have[3] ? vals[3] : (u32)w->height));
        xwr16(ev + 24, (u16)(have[4] ? vals[4] : (u32)w->border_width));
        xwr16(ev + 26, mask);
        ev_notify_mask(s, parent->id, X11_MASK_SUBSTRUCTURE_REDIRECT, ev);
        return;
    }
    int moved = 0;
    if (have[0]) { w->x = (int)vals[0]; moved = 1; }
    if (have[1]) { w->y = (int)vals[1]; moved = 1; }
    if (have[2]) { w->width = (int)vals[2]; moved = 1; }
    if (have[3]) { w->height = (int)vals[3]; moved = 1; }
    if (have[4]) { w->border_width = (int)vals[4]; moved = 1; }
    if (moved) send_configure_notify(s, w, seq);
}

static void handle_get_geometry(struct x11_srv *s, struct x11_conn *c,
                                const u8 *req, int len, u16 seq) {
    u32 wid = len >= 8 ? xrd32(req + 4) : 0;
    struct x11_window *w = win_find(s, wid);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; r[1] = w->depth; xwr16(r + 2, seq);
    xwr32(r + 8, s->root);
    xwr16(r + 12, (u16)(short)w->x); xwr16(r + 14, (u16)(short)w->y);
    xwr16(r + 16, (u16)w->width); xwr16(r + 18, (u16)w->height);
    xwr16(r + 20, (u16)w->border_width);
    (void)conn_out(c, r, 32);
}
static void handle_query_tree(struct x11_srv *s, struct x11_conn *c,
                              const u8 *req, int len, u16 seq) {
    u32 wid = len >= 8 ? xrd32(req + 4) : 0;
    struct x11_window *w = win_find(s, wid);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    u32 kids[X11_MAX_WINDOWS]; int n = 0;
    for (int i = 0; i < X11_MAX_WINDOWS; i++)
        if (s->windows[i].used && s->windows[i].parent == wid && !s->windows[i].is_root)
            kids[n++] = s->windows[i].id;
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq);
    xwr32(r + 4, (u32)n);
    xwr32(r + 8, s->root); xwr32(r + 12, w->parent);
    xwr16(r + 16, (u16)n);
    (void)conn_out(c, r, 32);
    for (int i = 0; i < n; i++) {
        u8 b[4]; xwr32(b, kids[i]); (void)conn_out(c, b, 4);
    }
}

static void handle_intern_atom(struct x11_srv *s, struct x11_conn *c,
                               const u8 *req, int len, u16 seq) {
    if (len < 8) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u16 nbytes = xrd16(req + 4);
    int only = req[1] ? 1 : 0;
    if (8 + xpad4(nbytes) > len) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    char name[X11_ATOM_NAME_MAX];
    atom_name_copy(name, (const char *)(req + 8), nbytes);
    u32 atom = atom_intern(s, name, !only);
    if (atom == 0 && !only) { send_error(s, c, seq, X11_ERR_ATOM, 0, req[0], 0); return; }
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq); xwr32(r + 8, atom);
    (void)conn_out(c, r, 32);
}
static void handle_get_atom_name(struct x11_srv *s, struct x11_conn *c,
                                 const u8 *req, int len, u16 seq) {
    u32 atom = len >= 8 ? xrd32(req + 4) : 0;
    if (atom == 0 || atom > (u32)s->natoms) {
        send_error(s, c, seq, X11_ERR_ATOM, atom, req[0], 0); return;
    }
    const char *nm = s->atom_names[atom - 1];
    int nl = xstrlen(nm);
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq);
    xwr32(r + 4, (u32)(xpad4(nl) / 4));
    xwr16(r + 8, (u16)nl);
    (void)conn_out(c, r, 32);
    u8 pad[4] = {0,0,0,0};
    (void)conn_out(c, (const u8 *)nm, nl);
    int padn = xpad4(nl) - nl;
    if (padn) (void)conn_out(c, pad, padn);
}

static void handle_change_property(struct x11_srv *s, struct x11_conn *c,
                                   const u8 *req, int len, u16 seq) {
    if (len < 24) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    int mode = req[1];
    u32 wid = xrd32(req + 4), prop = xrd32(req + 8), type = xrd32(req + 12);
    u8 fmt = req[16];
    u32 units = xrd32(req + 20);
    if (!win_find(s, wid)) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    if (fmt != 8 && fmt != 16 && fmt != 32) {
        send_error(s, c, seq, X11_ERR_VALUE, fmt, req[0], 0); return;
    }
    u32 unit_bytes = fmt / 8u;
    u32 bytes = units * unit_bytes;
    if (bytes > X11_MAX_PROP_DATA || 24 + xpad4((int)bytes) > len) {
        send_error(s, c, seq, X11_ERR_LENGTH, wid, req[0], 0); return;
    }
    int pi = find_prop(s, wid, prop);
    if (mode == 0) {
        if (pi < 0) pi = new_prop(s);
        if (pi < 0) { send_error(s, c, seq, X11_ERR_ACCESS, wid, req[0], 0); return; }
        s->props[pi].window = wid; s->props[pi].atom = prop;
        s->props[pi].type = type; s->props[pi].format = fmt;
        s->props[pi].nbytes = bytes;
        xcopy(s->props[pi].data, req + 24, (int)bytes);
    } else {
        if (pi < 0) pi = new_prop(s);
        if (pi < 0) { send_error(s, c, seq, X11_ERR_ACCESS, wid, req[0], 0); return; }
        struct x11_property *p = &s->props[pi];
        if (!p->used || p->type != type || p->format != fmt) {
            p->used = 1; p->window = wid; p->atom = prop; p->type = type;
            p->format = fmt; p->nbytes = 0;
        }
        if (mode == 1) { /* Prepend */
            if (p->nbytes + bytes > X11_MAX_PROP_DATA) {
                send_error(s, c, seq, X11_ERR_ACCESS, wid, req[0], 0); return;
            }
            for (int i = (int)p->nbytes - 1; i >= 0; i--)
                p->data[i + (int)bytes] = p->data[i];
            xcopy(p->data, req + 24, (int)bytes);
            p->nbytes += bytes;
        } else { /* Append */
            if (p->nbytes + bytes > X11_MAX_PROP_DATA) {
                send_error(s, c, seq, X11_ERR_ACCESS, wid, req[0], 0); return;
            }
            xcopy(p->data + p->nbytes, req + 24, (int)bytes);
            p->nbytes += bytes;
        }
    }
    send_property_notify(s, wid, prop, 0, seq);
}
static void handle_delete_property(struct x11_srv *s, struct x11_conn *c,
                                   const u8 *req, int len, u16 seq) {
    if (len < 12) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u32 wid = xrd32(req + 4), prop = xrd32(req + 8);
    if (!win_find(s, wid)) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    int pi = find_prop(s, wid, prop);
    if (pi >= 0) { s->props[pi].used = 0; send_property_notify(s, wid, prop, 1, seq); }
}
static void handle_get_property(struct x11_srv *s, struct x11_conn *c, int slot,
                                const u8 *req, int len, u16 seq) {
    (void)slot;
    if (len < 24) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u32 wid = xrd32(req + 4), prop = xrd32(req + 8), reqtype = xrd32(req + 12);
    u32 longoff = xrd32(req + 16), longlen = xrd32(req + 20);
    if (!win_find(s, wid)) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    int pi = find_prop(s, wid, prop);
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq);
    if (pi < 0) { (void)conn_out(c, r, 32); return; }
    struct x11_property *p = &s->props[pi];
    if (reqtype != 0 && p->type != reqtype) { (void)conn_out(c, r, 32); return; }
    u32 item = p->format / 8u;
    if (item == 0) item = 1;
    u64 offset = (u64)longoff * item;
    u32 have = 0, nbytes_after = 0;
    if (offset < p->nbytes) {
        u32 remain = p->nbytes - (u32)offset;
        u32 maxb = longlen ? (u32)(((u64)longlen * item > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (longlen * item)) : X11_MAX_PROP_DATA;
        have = remain < maxb ? remain : maxb;
        nbytes_after = remain - have;
    }
    r[1] = p->format;
    xwr32(r + 4, (u32)(xpad4((int)have) / 4));
    xwr32(r + 8, p->type);
    xwr32(r + 12, nbytes_after);
    xwr32(r + 16, item ? have / item : 0);
    (void)conn_out(c, r, 32);
    if (have) {
        (void)conn_out(c, p->data + (int)offset, (int)have);
        int padn = xpad4((int)have) - (int)have;
        u8 pad[4] = {0,0,0,0};
        if (padn) (void)conn_out(c, pad, padn);
    }
    if (req[1]) { p->used = 0; send_property_notify(s, wid, prop, 1, seq); }
}
static void handle_list_properties(struct x11_srv *s, struct x11_conn *c,
                                   const u8 *req, int len, u16 seq) {
    u32 wid = len >= 8 ? xrd32(req + 4) : 0;
    if (!win_find(s, wid)) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    u32 atoms[X11_MAX_PROPS]; int n = 0;
    for (int i = 0; i < X11_MAX_PROPS; i++)
        if (s->props[i].used && s->props[i].window == wid) atoms[n++] = s->props[i].atom;
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq);
    xwr32(r + 4, (u32)n);
    xwr16(r + 8, (u16)n);
    (void)conn_out(c, r, 32);
    for (int i = 0; i < n; i++) { u8 b[4]; xwr32(b, atoms[i]); (void)conn_out(c, b, 4); }
}

static void handle_set_selection(struct x11_srv *s, struct x11_conn *c,
                                 const u8 *req, int len, u16 seq) {
    if (len < 16) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u32 owner = xrd32(req + 4), sel = xrd32(req + 8);
    if (sel == 0 || sel > (u32)s->natoms) {
        send_error(s, c, seq, X11_ERR_ATOM, sel, req[0], 0); return;
    }
    if (owner != 0 && !win_find(s, owner)) {
        send_error(s, c, seq, X11_ERR_WINDOW, owner, req[0], 0); return;
    }
    s->sel_owners[sel - 1] = owner;
}
static void handle_get_selection(struct x11_srv *s, struct x11_conn *c,
                                 const u8 *req, int len, u16 seq) {
    u32 sel = len >= 8 ? xrd32(req + 4) : 0;
    if (sel == 0 || sel > (u32)s->natoms) {
        send_error(s, c, seq, X11_ERR_ATOM, sel, req[0], 0); return;
    }
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq);
    xwr32(r + 8, s->sel_owners[sel - 1]);
    (void)conn_out(c, r, 32);
}
static void handle_set_focus(struct x11_srv *s, struct x11_conn *c,
                             const u8 *req, int len, u16 seq) {
    if (len < 12) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u32 focus = xrd32(req + 4);
    if (focus != 0 && !win_find(s, focus)) {
        send_error(s, c, seq, X11_ERR_WINDOW, focus, req[0], 0); return;
    }
    u32 old = s->focus;
    s->focus = focus;
    if (old && old != focus) send_focus_notify(s, old, 0, seq);
    if (focus && focus != old) send_focus_notify(s, focus, 1, seq);
}
static void handle_get_focus(struct x11_srv *s, struct x11_conn *c,
                             int len, u16 seq) {
    (void)len;
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq);
    xwr32(r + 8, s->focus);
    (void)conn_out(c, r, 32);
}
static void handle_query_pointer(struct x11_srv *s, struct x11_conn *c,
                                 const u8 *req, int len, u16 seq) {
    u32 wid = len >= 8 ? xrd32(req + 4) : 0;
    struct x11_window *w = win_find(s, wid);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, wid, req[0], 0); return; }
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; r[1] = 1; xwr16(r + 2, seq);
    xwr32(r + 8, s->root); xwr32(r + 12, 0);
    xwr16(r + 16, (u16)(short)s->pointer_x);
    xwr16(r + 18, (u16)(short)s->pointer_y);
    xwr16(r + 20, (u16)(short)(s->pointer_x - w->x));
    xwr16(r + 22, (u16)(short)(s->pointer_y - w->y));
    xwr16(r + 24, (u16)s->pointer_mask);
    (void)conn_out(c, r, 32);
}
static void handle_query_extension(struct x11_srv *s, struct x11_conn *c,
                                   const u8 *req, int len, u16 seq) {
    (void)s;
    if (len < 8) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u16 nbytes = xrd16(req + 4);
    if (8 + xpad4(nbytes) > len) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    (void)nbytes;
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; xwr16(r + 2, seq);
    r[8] = 0; r[9] = 0; r[10] = 0; r[11] = 0;
    (void)conn_out(c, r, 32);
}
static void handle_list_extensions(struct x11_conn *c, u16 seq) {
    u8 r[32]; xzero(r, 32);
    r[0] = X11_EV_REPLY; r[1] = 0; xwr16(r + 2, seq);
    (void)conn_out(c, r, 32);
}
static void handle_send_event(struct x11_srv *s, struct x11_conn *c,
                              const u8 *req, int len, u16 seq) {
    if (len < 44) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    u32 dest = xrd32(req + 4);
    u32 mask = xrd32(req + 8);
    struct x11_window *w = win_find(s, dest);
    if (!w) { send_error(s, c, seq, X11_ERR_WINDOW, dest, req[0], 0); return; }
    u8 ev[32]; xcopy(ev, req + 12, 32);
    xwr16(ev + 2, seq);
    if (mask == 0) {
        if (w->owner_slot >= 0 && s->conns[w->owner_slot].used)
            (void)conn_out(&s->conns[w->owner_slot], ev, 32);
    } else {
        ev_notify_mask(s, dest, mask, ev);
    }
    (void)c;
}

static void handle_put_image(struct x11_srv *s, struct x11_conn *c,
                             const u8 *req, int len, u16 seq) {
    if (len < 24) { send_error(s, c, seq, X11_ERR_LENGTH, 0, req[0], 0); return; }
    int format = req[1];
    u32 drawable = xrd32(req + 4);
    int w = xrd16(req + 12), h = xrd16(req + 14);
    int dx = (short)xrd16(req + 16), dy = (short)xrd16(req + 18);
    int leftpad = req[20], depth = req[21];
    if (!win_find(s, drawable)) {
        send_error(s, c, seq, X11_ERR_WINDOW, drawable, req[0], 0); return;
    }
    if (format != 2 || leftpad != 0 || (depth != 24 && depth != 32)) return;
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024) {
        send_error(s, c, seq, X11_ERR_VALUE, drawable, req[0], 0); return;
    }
    int need = w * h * 4;
    if (24 + need > len) { send_error(s, c, seq, X11_ERR_LENGTH, drawable, req[0], 0); return; }
    if (s->put_image)
        s->put_image(s->put_image_ctx, drawable, dx, dy, w, h, depth, req + 24, need);
}
static void handle_request(struct x11_srv *s, int slot, struct x11_conn *c,
                           const u8 *req, int len, u16 seq) {
    u8 op = req[0];
    switch (op) {
    case X11_OP_CREATE_WINDOW:
        handle_create_window(s, c, slot, req, len, seq); break;
    case X11_OP_CHANGE_WINDOW_ATTRIBUTES:
        handle_change_attrs(s, c, slot, req, len, seq); break;
    case X11_OP_GET_WINDOW_ATTRIBUTES:
        handle_get_win_attrs(s, c, slot, req, len, seq); break;
    case X11_OP_DESTROY_WINDOW:
        handle_destroy_window(s, c, req, len, seq); break;
    case X11_OP_MAP_WINDOW:
        handle_map_window(s, c, req, len, seq, 1); break;
    case X11_OP_UNMAP_WINDOW:
        handle_map_window(s, c, req, len, seq, 0); break;
    case X11_OP_CONFIGURE_WINDOW:
        handle_configure_window(s, c, req, len, seq); break;
    case X11_OP_PUT_IMAGE:
        handle_put_image(s, c, req, len, seq); break;
    case X11_OP_GET_GEOMETRY:
        handle_get_geometry(s, c, req, len, seq); break;
    case X11_OP_QUERY_TREE:
        handle_query_tree(s, c, req, len, seq); break;
    case X11_OP_INTERN_ATOM:
        handle_intern_atom(s, c, req, len, seq); break;
    case X11_OP_GET_ATOM_NAME:
        handle_get_atom_name(s, c, req, len, seq); break;
    case X11_OP_CHANGE_PROPERTY:
        handle_change_property(s, c, req, len, seq); break;
    case X11_OP_DELETE_PROPERTY:
        handle_delete_property(s, c, req, len, seq); break;
    case X11_OP_GET_PROPERTY:
        handle_get_property(s, c, slot, req, len, seq); break;
    case X11_OP_LIST_PROPERTIES:
        handle_list_properties(s, c, req, len, seq); break;
    case X11_OP_SET_SELECTION_OWNER:
        handle_set_selection(s, c, req, len, seq); break;
    case X11_OP_GET_SELECTION_OWNER:
        handle_get_selection(s, c, req, len, seq); break;
    case X11_OP_SEND_EVENT:
        handle_send_event(s, c, req, len, seq); break;
    case X11_OP_SET_INPUT_FOCUS:
        handle_set_focus(s, c, req, len, seq); break;
    case X11_OP_GET_INPUT_FOCUS:
        handle_get_focus(s, c, len, seq); break;
    case X11_OP_QUERY_POINTER:
        handle_query_pointer(s, c, req, len, seq); break;
    case X11_OP_QUERY_EXTENSION:
        handle_query_extension(s, c, req, len, seq); break;
    case X11_OP_LIST_EXTENSIONS:
        handle_list_extensions(c, seq); break;
    case X11_OP_GRAB_SERVER:
    case X11_OP_UNGRAB_SERVER:
    case X11_OP_NO_OPERATION:
    case X11_OP_CREATE_GC:
    case X11_OP_CHANGE_GC:
    case X11_OP_FREE_GC:
        break;
    case 26: case 27: case 28: case 29: case 30: case 31: case 32:
    case 33: case 34: case 35: case 41: case 45: case 46: case 47:
    case 48: case 49: case 50: case 51: case 52: case 53: case 54:
    case 57: case 58: case 59: case 61: case 62: case 63: case 64: case 65: case 100: case 101: case 102:
    case 103: case 104: case 105: case 106: case 107: case 108:
    case 109: case 110: case 111: case 112: case 113: case 114:
    case 115: case 116: case 117: case 118: case 119:
        /* Ilk prototipte kabul edilir ama etkisizdir (cizim/girdi katmani
         * sonraki adimda gercek uygulamasini alacak). */
        break;
    default:
        send_error(s, c, seq, X11_ERR_REQUEST, 0, op, 0);
        break;
    }
}

int x11_srv_feed(struct x11_srv *s, u32 conn_id, const u8 *data, int len) {
    struct x11_conn *c = conn_find(s, conn_id);
    if (!c || len < 0) return -1;
    if (data && len > 0) {
        if (c->inlen + len > X11_INBUF_MAX) return -1;
        xcopy(c->in + c->inlen, data, len);
        c->inlen += len;
    }
    int progress = 1;
    while (progress) {
        progress = 0;
        if (!c->setup_done) {
            if (c->inlen < 12) break;
            u8 order = c->in[0];
            u16 major = xrd16(c->in + 2);
            u16 an = xrd16(c->in + 6), ad = xrd16(c->in + 8);
            int need = 12 + xpad4(an) + xpad4(ad);
            if (need > X11_INBUF_MAX) return -1;
            if (c->inlen < need) break;
            c->order = order;
            for (int i = need; i < c->inlen; i++) c->in[i - need] = c->in[i];
            c->inlen -= need;
            if (major != X11_PROTO_MAJOR || (order != 'l' && order != 'B')) return -1;
            c->setup_done = 1;
            if (setup_reply(s, c) != 0) return -1;
            progress = 1;
            continue;
        }
        if (c->inlen < 4) break;
        u8 op = c->in[0];
        u16 words = xrd16(c->in + 2);
        if (words == 0) {
            u16 seq = ++c->seq;
            send_error(s, c, seq, X11_ERR_LENGTH, 0, op, 0);
            for (int i = 4; i < c->inlen; i++) c->in[i - 4] = c->in[i];
            c->inlen -= 4;
            return -1;
        }
        int total = (int)words * 4;
        if (total < 4 || total > X11_INBUF_MAX) {
            u16 seq = ++c->seq;
            send_error(s, c, seq, X11_ERR_LENGTH, 0, op, 0);
            c->inlen = 0;
            return -1;
        }
        if (c->inlen < total) break;
        u16 seq = ++c->seq;
        int slot = conn_slot(s, c);
        handle_request(s, slot, c, c->in, total, seq);
        for (int i = total; i < c->inlen; i++) c->in[i - total] = c->in[i];
        c->inlen -= total;
        progress = 1;
    }
    return 0;
}

int x11_srv_send_key(struct x11_srv *s, u32 window, u32 keycode, u32 state,
                     int pressed, u16 seq) {
    struct x11_window *w = win_find(s, window);
    if (!w) return -1;
    u8 ev[32]; xzero(ev, 32);
    ev[0] = (u8)(pressed ? X11_EV_KEY_PRESS : X11_EV_KEY_RELEASE);
    ev[1] = (u8)keycode;
    xwr16(ev + 2, seq);
    xwr32(ev + 8, s->root); xwr32(ev + 12, window); xwr32(ev + 16, 0);
    xwr16(ev + 20, (u16)(short)s->pointer_x);
    xwr16(ev + 22, (u16)(short)s->pointer_y);
    xwr16(ev + 24, (u16)(short)(s->pointer_x - w->x));
    xwr16(ev + 26, (u16)(short)(s->pointer_y - w->y));
    xwr16(ev + 28, (u16)state);
    ev[30] = 1;
    ev_notify_mask(s, window, pressed ? X11_MASK_KEY_PRESS : X11_MASK_KEY_RELEASE, ev);
    return 0;
}
int x11_srv_send_expose(struct x11_srv *s, u32 window, int x, int y, int w, int h, u16 seq) {
    struct x11_window *win = win_find(s, window);
    if (!win) return -1;
    u8 ev[32]; xzero(ev, 32);
    ev[0] = X11_EV_EXPOSE; xwr16(ev + 2, seq);
    xwr32(ev + 4, window);
    xwr16(ev + 8, (u16)(short)x); xwr16(ev + 10, (u16)(short)y);
    xwr16(ev + 12, (u16)w); xwr16(ev + 14, (u16)h);
    ev_notify_mask(s, window, X11_MASK_EXPOSURE, ev);
    return 0;
}

void x11_srv_set_put_image(struct x11_srv *s, void *ctx,
                           void (*cb)(void*, u32, int, int, int, int, int,
                                      const u8*, int)) {
    if (!s) return;
    s->put_image_ctx = ctx;
    s->put_image = cb;
}
