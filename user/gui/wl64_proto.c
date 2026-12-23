/* M2A: wl64 saf mesaj kuruculari (freestanding; host test edilebilir). */
#include "user64/wl64.h"

static void wl64_zero(void *p, u64 n) {
    u8 *b = (u8 *)p;
    for (u64 i = 0; i < n; i++) b[i] = 0;
}
static u64 wl64_strlen(const char *s) {
    u64 n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

void wl64_msg_clear(struct wl64_msg *m) {
    if (!m) return;
    wl64_zero(m, sizeof(*m));
}

void wl64_copy_text(char dst[32], const char *src) {
    if (!dst) return;
    int i = 0;
    if (src) {
        while (i < 31 && src[i]) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}

int wl64_msg_valid(const struct wl64_msg *m) {
    if (!m) return 0;
    if (m->len > 32u) return 0;
    return 1;
}

static void wl64_msg_base(struct wl64_msg *m, u32 object, u16 opcode) {
    wl64_msg_clear(m);
    m->object = object;
    m->opcode = opcode;
}

void wl64_msg_create_surface(struct wl64_msg *m, u32 surface_id, u32 shm_id, u32 w, u32 h) {
    if (!m) return;
    wl64_msg_base(m, WL64_OBJ_COMPOSITOR, WL_OP_CREATE_SURFACE);
    m->a = surface_id; m->b = shm_id; m->c = w; m->d = h;
}

void wl64_msg_destroy_surface(struct wl64_msg *m, u32 surface_id) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_OP_DESTROY_SURFACE);
}

void wl64_msg_set_title(struct wl64_msg *m, u32 surface_id, const char *title) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_OP_SET_TITLE);
    wl64_copy_text(m->text, title);
    u64 n = wl64_strlen(m->text);
    m->len = (u16)(n + 1u);
}

void wl64_msg_commit(struct wl64_msg *m, u32 surface_id) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_OP_COMMIT);
}

void wl64_msg_move(struct wl64_msg *m, u32 surface_id, int x, int y) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_OP_MOVE);
    m->a = (u32)x; m->b = (u32)y;
}

void wl64_msg_damage(struct wl64_msg *m, u32 surface_id, int x, int y, u32 w, u32 h) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_OP_DAMAGE);
    m->a = (u32)x; m->b = (u32)y; m->c = w; m->d = h;
}

void wl64_msg_i3_msg_chunk(struct wl64_msg *m, u32 seq, u32 offset, u32 total,
                           const char *data, u32 len) {
    if (!m) return;
    wl64_msg_base(m, WL64_OBJ_COMPOSITOR, WL_OP_I3_MSG);
    if (len > 32u) len = 32u;
    for (u32 i = 0; i < len; i++) m->text[i] = data ? data[i] : 0;
    m->a = offset;
    m->b = total;
    m->c = len;
    m->d = seq;
    m->len = (u16)len;
}

void wl64_msg_i3_msg(struct wl64_msg *m, u32 seq, const char *cmd) {
    if (!m) return;
    u32 n = 0;
    if (cmd) while (cmd[n]) n++;
    wl64_msg_i3_msg_chunk(m, seq, 0, n, cmd, n > 32u ? 32u : n);
}

void wl64_msg_i3_subscribe(struct wl64_msg *m, u32 seq, u32 mask) {
    if (!m) return;
    wl64_msg_base(m, WL64_OBJ_COMPOSITOR, WL_OP_I3_SUBSCRIBE);
    m->a = mask;
    m->d = seq;
}

void wl64_msg_ev_i3_reply(struct wl64_msg *m, u32 seq, u32 offset, u32 total,
                          const char *data, u32 len) {
    if (!m) return;
    wl64_msg_base(m, WL64_OBJ_COMPOSITOR, WL_EV_I3_REPLY);
    if (len > 32u) len = 32u;
    for (u32 i = 0; i < len; i++) m->text[i] = data ? data[i] : 0;
    m->a = offset;
    m->b = total;
    m->c = len;
    m->d = seq;
    m->len = (u16)len;
}

void wl64_msg_ev_i3_event(struct wl64_msg *m, u32 event_bit, u32 seq,
                          u32 offset, u32 total, const char *data, u32 len) {
    if (!m) return;
    wl64_msg_base(m, event_bit, WL_EV_I3_EVENT);
    if (len > 32u) len = 32u;
    for (u32 i = 0; i < len; i++) m->text[i] = data ? data[i] : 0;
    m->a = offset;
    m->b = total;
    m->c = len;
    m->d = seq;
    m->len = (u16)len;
}

void wl64_msg_ev_configure(struct wl64_msg *m, u32 surface_id, u32 w, u32 h) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_EV_CONFIGURE);
    m->a = w; m->b = h;
}

void wl64_msg_ev_close(struct wl64_msg *m, u32 surface_id) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_EV_CLOSE);
}

void wl64_msg_ev_pointer_enter(struct wl64_msg *m, u32 surface_id, int x, int y) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_EV_POINTER_ENTER);
    m->a = (u32)x; m->b = (u32)y;
}

void wl64_msg_ev_pointer_motion(struct wl64_msg *m, u32 surface_id, int x, int y) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_EV_POINTER_MOTION);
    m->a = (u32)x; m->b = (u32)y;
}

void wl64_msg_ev_pointer_button(struct wl64_msg *m, u32 surface_id, u32 button, u32 pressed) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_EV_POINTER_BUTTON);
    m->a = button; m->b = pressed ? 1u : 0u;
}

void wl64_msg_ev_key(struct wl64_msg *m, u32 surface_id, u32 ascii, u32 pressed) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_EV_KEY);
    m->a = ascii; m->b = pressed ? 1u : 0u;
}

void wl64_msg_ev_focus(struct wl64_msg *m, u32 surface_id, u32 focused) {
    if (!m) return;
    wl64_msg_base(m, surface_id, WL_EV_FOCUS);
    m->a = focused ? 1u : 0u;
}

void wl64_msg_tray_add(struct wl64_msg *m, u32 id, u32 color, const char *label) {
    if (!m) return;
    wl64_msg_base(m, id, WL_OP_TRAY_ADD);
    m->a = color & 0xFFFFFFu;
    wl64_copy_text(m->text, label);
    m->len = (u16)(wl64_strlen(m->text) + 1u);
}
void wl64_msg_tray_remove(struct wl64_msg *m, u32 id) {
    if (!m) return;
    wl64_msg_base(m, id, WL_OP_TRAY_REMOVE);
}
void wl64_msg_ev_tray_click(struct wl64_msg *m, u32 id, u32 button) {
    if (!m) return;
    wl64_msg_base(m, id, WL_EV_TRAY_CLICK);
    m->a = button;
}
