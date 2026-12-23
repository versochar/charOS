/* M2A: charOS 64-bit Wayland benzeri minimal protokol (wl64).
 * Gercek Wayland wire formati degil; ayni nesne/olay ve paylasimli tampon
 * modelini tasiyan 64 baytlik sabit mesaj zarfidir. */
#ifndef CHAROS_USER_WL64_H
#define CHAROS_USER_WL64_H

/* Host testleri ve freestanding kullanicilar icin ortak temel tipler.
 * charos64.h zaten dahil edildiyse yeniden tanimlanmaz. */
#ifndef CHAROS64_USER_H
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
#endif

#define WL64_MSG_SIZE      64u
#define WL64_SOURCE_OFF    56u
#define WL64_SERVER_ID     1
#define WL64_OBJ_COMPOSITOR 1
#define WL64_OBJ_SEAT       2
#define WL64_SURFACE_BASE   10

struct wl64_msg {
    u32 object;
    u16 opcode;
    u16 len;       /* kullanilan metin bayt sayisi (NUL dahil olabilir) */
    u32 a, b, c, d;
    char text[32];
    u32 source;    /* kernel doldurur: server kuyrugunda conn_id, istemcide 1 */
    u32 pad;
};
_Static_assert(sizeof(struct wl64_msg) == WL64_MSG_SIZE, "wl64_msg 64 bayt olmali");

/* Istemci -> sunucu */
#define WL_OP_CREATE_SURFACE  1u
#define WL_OP_DESTROY_SURFACE 2u
#define WL_OP_SET_TITLE       3u
#define WL_OP_COMMIT          4u
#define WL_OP_MOVE            5u
#define WL_OP_DAMAGE          6u
#define WL_OP_I3_MSG          7u   /* i3-msg IPC komutu (parcali zarf) */
#define WL_OP_I3_SUBSCRIBE    8u   /* i3 IPC event abonelik (a=mask) */
#define WL_OP_TRAY_ADD        9u   /* object=id, a=0xRRGGBB, text=etiket */
#define WL_OP_TRAY_REMOVE     10u  /* object=id */
#define WL_OP_X11_DATA        11u
#define WL_OP_FRAME_SYNC      12u  /* object=sid: her basarili karede WL_EV_FRAME al */  /* a=offset, b=toplam, c=uzunluk, text=X11 wire parca */

/* Sunucu -> istemci */
#define WL_EV_CONFIGURE        1u
#define WL_EV_CLOSE            2u
#define WL_EV_POINTER_ENTER    3u
#define WL_EV_POINTER_MOTION   4u
#define WL_EV_POINTER_BUTTON   5u
#define WL_EV_KEY              6u
#define WL_EV_FOCUS            7u
#define WL_EV_I3_REPLY         8u   /* a=offset, b=total, c=chunk, d=seq, text=veri */
#define WL_EV_I3_EVENT         9u   /* object=event biti, a=offset, b=total, c=chunk, d=seq */
#define WL_EV_TRAY_CLICK       10u  /* object=id, a=button (1=sol, 2=sag) */
#define WL_EV_X11_DATA         11u
#define WL_EV_FRAME            12u  /* object=sid, a=frame seq */  /* a=offset, b=toplam, c=uzunluk, text=X11 wire parca */

/* Saf mesaj yardimcilari (wl64_proto.c; host test edilebilir) */
void wl64_msg_clear(struct wl64_msg *m);
int  wl64_msg_valid(const struct wl64_msg *m);
void wl64_copy_text(char dst[32], const char *src);
void wl64_msg_create_surface(struct wl64_msg *m, u32 surface_id, u32 shm_id, u32 w, u32 h);
void wl64_msg_destroy_surface(struct wl64_msg *m, u32 surface_id);
void wl64_msg_set_title(struct wl64_msg *m, u32 surface_id, const char *title);
void wl64_msg_commit(struct wl64_msg *m, u32 surface_id);
void wl64_msg_move(struct wl64_msg *m, u32 surface_id, int x, int y);
void wl64_msg_damage(struct wl64_msg *m, u32 surface_id, int x, int y, u32 w, u32 h);
void wl64_msg_i3_msg(struct wl64_msg *m, u32 seq, const char *cmd);
void wl64_msg_i3_msg_chunk(struct wl64_msg *m, u32 seq, u32 offset, u32 total,
                           const char *data, u32 len);
void wl64_msg_i3_subscribe(struct wl64_msg *m, u32 seq, u32 mask);
void wl64_msg_ev_i3_reply(struct wl64_msg *m, u32 seq, u32 offset, u32 total,
                          const char *data, u32 len);
void wl64_msg_ev_i3_event(struct wl64_msg *m, u32 event_bit, u32 seq,
                          u32 offset, u32 total, const char *data, u32 len);
void wl64_msg_ev_configure(struct wl64_msg *m, u32 surface_id, u32 w, u32 h);
void wl64_msg_ev_close(struct wl64_msg *m, u32 surface_id);
void wl64_msg_ev_pointer_enter(struct wl64_msg *m, u32 surface_id, int x, int y);
void wl64_msg_ev_pointer_motion(struct wl64_msg *m, u32 surface_id, int x, int y);
void wl64_msg_ev_pointer_button(struct wl64_msg *m, u32 surface_id, u32 button, u32 pressed);
void wl64_msg_ev_key(struct wl64_msg *m, u32 surface_id, u32 ascii, u32 pressed);
void wl64_msg_ev_focus(struct wl64_msg *m, u32 surface_id, u32 focused);
void wl64_msg_tray_add(struct wl64_msg *m, u32 id, u32 color, const char *label);
void wl64_msg_tray_remove(struct wl64_msg *m, u32 id);
void wl64_msg_ev_tray_click(struct wl64_msg *m, u32 id, u32 button);

/* Kullanici alani istemci/sunucu sarmalayicilari (libwl64.c) */
long wl64_listen(void);                       /* sunucu (compositor): 1 / -1 */
long wl64_connect(void);                      /* istemci: conn_id / -1 */
int  wl64_send_msg(int id, const struct wl64_msg *m);   /* 0 / -1 */
int  wl64_recv_msg(int id, struct wl64_msg *m);         /* 1/0/-1 */
int  wl64_close(int id);                                /* 0 / -1 */
int  wl64_surface_create(int conn, u32 surface_id, u32 shm_id, u32 w, u32 h);
int  wl64_surface_destroy(int conn, u32 surface_id);
int  wl64_surface_set_title(int conn, u32 surface_id, const char *title);
int  wl64_surface_commit(int conn, u32 surface_id);
int  wl64_surface_move(int conn, u32 surface_id, int x, int y);
int  wl64_surface_damage(int conn, u32 surface_id, int x, int y, u32 w, u32 h);
/* i3-msg IPC: komutu 32B parcalara bolup gonderir; abonelik istegi */
int  wl64_i3_send(int conn, u32 seq, const char *cmd);
int  wl64_i3_subscribe(int conn, u32 seq, u32 mask);
int  wl64_tray_add(int conn, u32 id, u32 color, const char *label);
int  wl64_tray_remove(int conn, u32 id);
/* shm olustur + map kisayolu; basarida 0, id/va cikar */
int  wl64_shm_create_map(u32 w, u32 h, u32 *out_id, u32 *out_va);

#endif /* CHAROS_USER_WL64_H */
