/* M2A: wl64 kullanici alani istemci/sunucu sarmalayicilari.
 * 64B mesajlari u_ipc_* syscall'lari uzerinden tasir. */
#include "user64/charos64.h"
#include "user64/wl64.h"

long wl64_listen(void) { return u_ipc_listen(); }
long wl64_connect(void) { return u_ipc_connect(WL64_SERVER_ID); }

int wl64_send_msg(int id, const struct wl64_msg *m) {
    if (!m) return -1;
    return u_ipc_send(id, m) == 0 ? 0 : -1;
}

int wl64_recv_msg(int id, struct wl64_msg *m) {
    if (!m) return -1;
    long r = u_ipc_recv(id, m);
    return (int)r;
}

int wl64_close(int id) { return u_ipc_close(id) == 0 ? 0 : -1; }

int wl64_surface_create(int conn, u32 surface_id, u32 shm_id, u32 w, u32 h) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_create_surface(&m, surface_id, shm_id, w, h);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}

int wl64_surface_destroy(int conn, u32 surface_id) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_destroy_surface(&m, surface_id);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}

int wl64_surface_set_title(int conn, u32 surface_id, const char *title) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_set_title(&m, surface_id, title);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}

int wl64_surface_commit(int conn, u32 surface_id) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_commit(&m, surface_id);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}

int wl64_surface_move(int conn, u32 surface_id, int x, int y) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_move(&m, surface_id, x, y);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}

int wl64_surface_damage(int conn, u32 surface_id, int x, int y, u32 w, u32 h) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_damage(&m, surface_id, x, y, w, h);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}

int wl64_i3_send(int conn, u32 seq, const char *cmd) {
    (void)conn;
    if (!cmd) return -1;
    u32 total = 0;
    while (cmd[total]) total++;
    if (total == 0) {
        struct wl64_msg m;
        wl64_msg_i3_msg_chunk(&m, seq, 0, 0, 0, 0);
        return wl64_send_msg(WL64_SERVER_ID, &m);
    }
    u32 off = 0;
    while (off < total) {
        u32 chunk = total - off;
        if (chunk > 32u) chunk = 32u;
        struct wl64_msg m;
        wl64_msg_i3_msg_chunk(&m, seq, off, total, cmd + off, chunk);
        if (wl64_send_msg(WL64_SERVER_ID, &m) != 0) return -1;
        off += chunk;
    }
    return 0;
}

int wl64_i3_subscribe(int conn, u32 seq, u32 mask) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_i3_subscribe(&m, seq, mask);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}

int wl64_tray_add(int conn, u32 id, u32 color, const char *label) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_tray_add(&m, id, color, label);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}
int wl64_tray_remove(int conn, u32 id) {
    (void)conn;
    struct wl64_msg m;
    wl64_msg_tray_remove(&m, id);
    return wl64_send_msg(WL64_SERVER_ID, &m);
}

int wl64_shm_create_map(u32 w, u32 h, u32 *out_id, u32 *out_va) {
    long id = u_shm_create(w, h, 0);
    if (id < 0) return -1;
    long va = u_shm_map((int)id);
    if (va < 0) {
        (void)u_shm_destroy((int)id);
        return -1;
    }
    if (out_id) *out_id = (u32)id;
    if (out_va) *out_va = (u32)va;
    return 0;
}
