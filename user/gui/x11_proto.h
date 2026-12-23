/* charOS X11 protokol cekirdegi (Faz 1).
 * Gercek X11 wire protokolu (kucuk alt kume) icin sunucu durum makinesi.
 * Host test edilebilir; freestanding derlemede harici libc gerektirmez. */
#ifndef CHAROS_X11_PROTO_H
#define CHAROS_X11_PROTO_H

#ifndef CHAROS64_USER_H
#ifndef CHAROS_X11_BASE_TYPES
#define CHAROS_X11_BASE_TYPES
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
#endif
#endif

#define X11_PROTO_MAJOR 11u
#define X11_PROTO_MINOR 0u
#define X11_ROOT_WINDOW 0x00000100u
#define X11_ROOT_VISUAL 0x00000021u
#define X11_ROOT_COLORMAP 0x00000020u
#define X11_RESOURCE_MASK 0x001FFFFFu
#define X11_FIRST_CLIENT_BASE 0x00400000u
#define X11_CLIENT_STRIDE 0x00200000u

/* Sunucu kapasiteleri (ilk prototip; modul host'da test edilir). */
#define X11_MAX_CONNS      8
#define X11_INBUF_MAX      8192
#define X11_OUTBUF_MAX     4096
#define X11_MAX_WINDOWS    64
#define X11_MAX_ATOMS      128
#define X11_MAX_PROPS      128
#define X11_MAX_PROP_DATA  160
#define X11_ATOM_NAME_MAX  40

/* Cekirdek istek opcode'lari (X11 protocol) */
#define X11_OP_CREATE_WINDOW            1u
#define X11_OP_CHANGE_WINDOW_ATTRIBUTES 2u
#define X11_OP_GET_WINDOW_ATTRIBUTES    3u
#define X11_OP_DESTROY_WINDOW           4u
#define X11_OP_REPARENT_WINDOW          7u
#define X11_OP_MAP_WINDOW               8u
#define X11_OP_UNMAP_WINDOW             10u
#define X11_OP_CONFIGURE_WINDOW         12u
#define X11_OP_GET_GEOMETRY             14u
#define X11_OP_QUERY_TREE               15u
#define X11_OP_INTERN_ATOM              16u
#define X11_OP_GET_ATOM_NAME            17u
#define X11_OP_CHANGE_PROPERTY          18u
#define X11_OP_DELETE_PROPERTY          19u
#define X11_OP_GET_PROPERTY             20u
#define X11_OP_LIST_PROPERTIES          21u
#define X11_OP_SET_SELECTION_OWNER      22u
#define X11_OP_GET_SELECTION_OWNER      23u
#define X11_OP_SEND_EVENT               25u
#define X11_OP_GRAB_SERVER              36u
#define X11_OP_UNGRAB_SERVER            37u
#define X11_OP_QUERY_POINTER            38u
#define X11_OP_SET_INPUT_FOCUS          42u
#define X11_OP_GET_INPUT_FOCUS          43u
#define X11_OP_QUERY_KEYMAP             44u
#define X11_OP_CREATE_GC                55u
#define X11_OP_CHANGE_GC                56u
#define X11_OP_FREE_GC                  60u
#define X11_OP_PUT_IMAGE                72u
#define X11_OP_QUERY_EXTENSION          98u
#define X11_OP_LIST_EXTENSIONS          99u
#define X11_OP_NO_OPERATION             127u

/* Olay kodlari */
#define X11_EV_ERROR              0u
#define X11_EV_REPLY              1u
#define X11_EV_KEY_PRESS          2u
#define X11_EV_KEY_RELEASE        3u
#define X11_EV_BUTTON_PRESS       4u
#define X11_EV_BUTTON_RELEASE     5u
#define X11_EV_MOTION_NOTIFY      6u
#define X11_EV_ENTER_NOTIFY       7u
#define X11_EV_LEAVE_NOTIFY       8u
#define X11_EV_FOCUS_IN           9u
#define X11_EV_FOCUS_OUT          10u
#define X11_EV_EXPOSE             12u
#define X11_EV_CREATE_NOTIFY      16u
#define X11_EV_DESTROY_NOTIFY     17u
#define X11_EV_UNMAP_NOTIFY       18u
#define X11_EV_MAP_NOTIFY         19u
#define X11_EV_MAP_REQUEST        20u
#define X11_EV_REPARENT_NOTIFY    21u
#define X11_EV_CONFIGURE_NOTIFY   22u
#define X11_EV_CONFIGURE_REQUEST  23u
#define X11_EV_PROPERTY_NOTIFY    28u
#define X11_EV_CLIENT_MESSAGE     33u

/* Olay maskeleri */
#define X11_MASK_KEY_PRESS          (1u << 0)
#define X11_MASK_KEY_RELEASE        (1u << 1)
#define X11_MASK_BUTTON_PRESS       (1u << 2)
#define X11_MASK_BUTTON_RELEASE     (1u << 3)
#define X11_MASK_ENTER_WINDOW       (1u << 4)
#define X11_MASK_LEAVE_WINDOW       (1u << 5)
#define X11_MASK_POINTER_MOTION     (1u << 6)
#define X11_MASK_EXPOSURE           (1u << 15)
#define X11_MASK_STRUCTURE_NOTIFY   (1u << 17)
#define X11_MASK_RESIZE_REDIRECT    (1u << 18)
#define X11_MASK_SUBSTRUCTURE_NOTIFY  (1u << 19)
#define X11_MASK_SUBSTRUCTURE_REDIRECT (1u << 20)
#define X11_MASK_FOCUS_CHANGE       (1u << 21)
#define X11_MASK_PROPERTY_CHANGE    (1u << 22)

/* ChangeWindowAttributes value-mask bitleri */
#define X11_CW_BACK_PIXMAP       (1u << 0)
#define X11_CW_BACK_PIXEL        (1u << 1)
#define X11_CW_BORDER_PIXMAP     (1u << 2)
#define X11_CW_BORDER_PIXEL      (1u << 3)
#define X11_CW_BIT_GRAVITY       (1u << 4)
#define X11_CW_WIN_GRAVITY       (1u << 5)
#define X11_CW_BACKING_STORE     (1u << 6)
#define X11_CW_BACKING_PLANES    (1u << 7)
#define X11_CW_BACKING_PIXEL     (1u << 8)
#define X11_CW_OVERRIDE_REDIRECT (1u << 9)
#define X11_CW_SAVE_UNDER        (1u << 10)
#define X11_CW_EVENT_MASK        (1u << 11)
#define X11_CW_DONT_PROPAGATE    (1u << 12)
#define X11_CW_COLORMAP          (1u << 13)
#define X11_CW_CURSOR            (1u << 14)

#define X11_CONFIG_X             (1u << 0)
#define X11_CONFIG_Y             (1u << 1)
#define X11_CONFIG_WIDTH         (1u << 2)
#define X11_CONFIG_HEIGHT        (1u << 3)
#define X11_CONFIG_BORDER_WIDTH  (1u << 4)
#define X11_CONFIG_SIBLING       (1u << 5)
#define X11_CONFIG_STACK_MODE    (1u << 6)

/* Hata kodlari */
#define X11_ERR_REQUEST      1u
#define X11_ERR_VALUE        2u
#define X11_ERR_WINDOW       3u
#define X11_ERR_PIXMAP       4u
#define X11_ERR_ATOM         5u
#define X11_ERR_MATCH        8u
#define X11_ERR_ACCESS       10u
#define X11_ERR_GC           13u
#define X11_ERR_ID_CHOICE    14u
#define X11_ERR_LENGTH       16u
#define X11_ERR_IMPLEMENTATION 17u

/* Onceden tanimli atomlar (Xatom.h ile ayni numaralar) */
#define X11_ATOM_PRIMARY       1u
#define X11_ATOM_ATOM          4u
#define X11_ATOM_CARDINAL      6u
#define X11_ATOM_STRING        31u
#define X11_ATOM_WINDOW        33u
#define X11_ATOM_WM_NAME       39u
#define X11_ATOM_WM_CLASS      67u
#define X11_ATOM_LAST_PREDEFINED 68u

struct x11_conn {
    int used;
    u32 id;
    u32 rid_base;
    u32 rid_mask;
    u16 seq;
    u8 order;
    int setup_done;
    int inlen;
    u8 in[X11_INBUF_MAX];
    int outlen;
    u8 out[X11_OUTBUF_MAX];
};

struct x11_window {
    int used;
    u32 id;
    int owner_slot;          /* -1: sunucu/root */
    u32 parent;
    int is_root;
    int mapped;
    int override_redirect;
    int map_installed;
    u8 map_state;            /* 0 IsUnmapped, 1 IsUnviewable, 2 IsViewable */
    u8 depth;
    u16 wclass;
    u32 visual;
    int x, y;
    int width, height;
    int border_width;
    u32 backing_pixel;
    u32 border_pixel;
    u32 colormap;
    u32 do_not_propagate;
    u32 event_masks[X11_MAX_CONNS];
};

struct x11_property {
    int used;
    u32 window;
    u32 atom;
    u32 type;
    u8 format;
    u32 nbytes;
    u8 data[X11_MAX_PROP_DATA];
};

struct x11_srv {
    int width, height;
    u32 root;
    u32 focus;
    int pointer_x, pointer_y;
    u32 pointer_mask;
    char atom_names[X11_MAX_ATOMS][X11_ATOM_NAME_MAX];
    int natoms;
    u32 sel_owners[X11_MAX_ATOMS];
    struct x11_conn conns[X11_MAX_CONNS];
    struct x11_window windows[X11_MAX_WINDOWS];
    struct x11_property props[X11_MAX_PROPS];
    void *put_image_ctx;
    void (*put_image)(void *ctx, u32 win, int x, int y, int w, int h, int depth,
                      const u8 *data, int data_len);
};

void x11_srv_init(struct x11_srv *s, int width, int height);
int  x11_srv_add_conn(struct x11_srv *s, u32 conn_id);
int  x11_srv_remove_conn(struct x11_srv *s, u32 conn_id);

/* Istemci X11 bayt akisini isler; eksik istek sonraki feed icin bekletilir. */
int  x11_srv_feed(struct x11_srv *s, u32 conn_id, const u8 *data, int len);
/* Baglantiya biriken sunucu->istemci baytlarini bosaltir. */
int  x11_srv_drain(struct x11_srv *s, u32 conn_id, u8 *out, int cap);
int  x11_srv_pending(struct x11_srv *s, u32 conn_id);

/* Durum sorgulari (test/baglama icin) */
u32  x11_srv_root(const struct x11_srv *s);
u32  x11_srv_focus(const struct x11_srv *s);
u32  x11_srv_resource_base(const struct x11_srv *s, u32 conn_id);
int  x11_srv_window_count(const struct x11_srv *s);
int  x11_srv_window_exists(const struct x11_srv *s, u32 id);
int  x11_srv_window_geometry(const struct x11_srv *s, u32 id, int *x, int *y,
                             int *w, int *h, int *border, int *mapped);
int  x11_srv_atom_lookup(const struct x11_srv *s, const char *name);
const char *x11_srv_atom_name(const struct x11_srv *s, u32 atom);
int  x11_srv_property_count(const struct x11_srv *s, u32 window);

/* Sunucudan istemciye ham olay enjeksiyonu (girdi katmani sonradan baglar). */
int  x11_srv_send_key(struct x11_srv *s, u32 window, u32 keycode,
                      u32 state, int pressed, u16 seq);
int  x11_srv_send_expose(struct x11_srv *s, u32 window, int x, int y,
                         int w, int h, u16 seq);
void x11_srv_set_put_image(struct x11_srv *s, void *ctx,
                           void (*cb)(void*, u32, int, int, int, int, int,
                                      const u8*, int));

#endif /* CHAROS_X11_PROTO_H */
