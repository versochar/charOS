/* charOS X11 protokol cekirdegi host testi (Faz 1 baslangic).
 * Gercek X11 wire orneklerini besleyip setup/reply/event baytlarini dogrular. */
#include <stdio.h>
#include <string.h>
#include "x11_proto.h"

static int checks = 0, fails = 0;
#define CHECK(c, msg) do { checks++; if (!(c)) { printf("FAIL %s\n", msg); fails++; } \
                           else { printf("PASS %s\n", msg); } } while (0)

static u16 rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wr32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

static struct x11_srv g_srv;
static u8 out[8192];

static int feed(u32 id, const u8 *req, int n) {
    return x11_srv_feed(&g_srv, id, req, n);
}
static int drain(u32 id) {
    int n = x11_srv_drain(&g_srv, id, out, (int)sizeof(out));
    return n < 0 ? 0 : n;
}
static void setup_req(u8 b[12]) {
    memset(b, 0, 12);
    b[0] = 'l'; wr16(b + 2, 11); wr16(b + 4, 0);
}

static int send_intern(u32 id, const char *name, int only, u32 *atom_out, u16 *seq_out) {
    u8 b[128]; memset(b, 0, sizeof(b));
    int nl = (int)strlen(name);
    int total = 8 + ((nl + 3) & ~3);
    b[0] = X11_OP_INTERN_ATOM; b[1] = (u8)only;
    wr16(b + 2, (u16)(total / 4)); wr16(b + 4, (u16)nl);
    memcpy(b + 8, name, nl);
    if (feed(id, b, total) != 0) return -1;
    int n = drain(id);
    if (n < 32 || out[0] != 1) return -1;
    if (atom_out) *atom_out = rd32(out + 8);
    if (seq_out) *seq_out = rd16(out + 2);
    return n;
}
static int send_geometry(u32 id, u32 win, u8 *rep) {
    u8 b[8]; memset(b, 0, 8);
    b[0] = X11_OP_GET_GEOMETRY; wr16(b + 2, 2); wr32(b + 4, win);
    if (feed(id, b, 8) != 0) return -1;
    int n = drain(id);
    if (n >= 32) memcpy(rep, out, 32);
    return n;
}
static int send_query_tree(u32 id, u32 win, u8 *rep) {
    u8 b[8]; memset(b, 0, 8);
    b[0] = X11_OP_QUERY_TREE; wr16(b + 2, 2); wr32(b + 4, win);
    if (feed(id, b, 8) != 0) return -1;
    int n = drain(id);
    if (n > 0 && rep) memcpy(rep, out, n < 64 ? n : 64);
    return n;
}
static int send_configure(u32 id, u32 win, u16 mask, const u32 *vals, int nv) {
    u8 b[64]; memset(b, 0, sizeof(b));
    b[0] = X11_OP_CONFIGURE_WINDOW;
    wr16(b + 2, (u16)((12 + nv * 4) / 4)); wr32(b + 4, win);
    wr16(b + 8, mask);
    for (int i = 0; i < nv; i++) wr32(b + 12 + i * 4, vals[i]);
    return feed(id, b, 12 + nv * 4);
}

int main(void) {
    x11_srv_init(&g_srv, 1280, 800);
    CHECK(x11_srv_root(&g_srv) == X11_ROOT_WINDOW, "root pencere kimligi");
    CHECK(x11_srv_window_count(&g_srv) == 1, "baslangicta yalniz root");
    CHECK(x11_srv_atom_lookup(&g_srv, "WM_NAME") == 39, "onceden tanimli WM_NAME atomu 39");

    const u32 C1 = 10, C2 = 11;
    CHECK(x11_srv_add_conn(&g_srv, C1) == 0, "istemci 1 baglantisi");
    CHECK(x11_srv_add_conn(&g_srv, C2) == 1, "istemci 2 (WM) baglantisi");
    CHECK(x11_srv_add_conn(&g_srv, C1) < 0, "ayni conn id reddedilir");
    CHECK(x11_srv_resource_base(&g_srv, C1) == X11_FIRST_CLIENT_BASE,
          "istemci 1 kaynak tabani");
    CHECK(x11_srv_resource_base(&g_srv, C2) ==
          X11_FIRST_CLIENT_BASE + X11_CLIENT_STRIDE, "istemci 2 kaynak tabani");

    /* Setup: istemci 1 */
    u8 setup[12]; setup_req(setup);
    CHECK(feed(C1, setup, 12) == 0, "setup istegi kabul edildi");
    int n = drain(C1);
    CHECK(n == 152, "setup yaniti 152 bayt (8+144)");
    CHECK(out[0] == 1 && rd16(out + 2) == 11 && rd16(out + 4) == 0, "setup basligi");
    CHECK(rd16(out + 6) == 36, "setup ek uzunluk 36 birim");
    u8 *body = out + 8;
    CHECK(rd32(body + 4) == X11_FIRST_CLIENT_BASE &&
          rd32(body + 8) == X11_RESOURCE_MASK, "setup kaynak id alanlari");
    CHECK(rd32(body + 0) == 1, "setup release=1");
    CHECK(rd16(body + 16) == 6 && memcmp(body + 32, "charOS", 6) == 0, "vendor charOS");
    CHECK(body[20] == 1 && body[21] == 4 && rd16(body + 18) == X11_INBUF_MAX / 4,
          "root/format/max-request alanlari");
    u8 *root = body + 32 + 8 + 32; /* vendor pad 8 + 4 format*8 */
    CHECK(rd32(root + 0) == X11_ROOT_WINDOW && rd16(root + 20) == 1280 &&
          rd16(root + 22) == 800 && root[38] == 24 && root[39] == 1,
          "setup root/ekran alanlari");
    u8 *vis = root + 40 + 8;
    CHECK(rd32(vis) == X11_ROOT_VISUAL && vis[4] == 4 && vis[5] == 8 &&
          rd32(vis + 8) == 0x00FF0000u, "setup visual TrueColor 24-bit");

    /* Setup parcali besleme: istemci 2 iki parcada */
    setup_req(setup);
    CHECK(feed(C2, setup, 5) == 0, "setup ilk parca bekletilir");
    CHECK(x11_srv_pending(&g_srv, C2) == 0, "parcali setup'ta henuz yanit yok");
    CHECK(feed(C2, setup + 5, 7) == 0, "setup ikinci parca");
    n = drain(C2);
    CHECK(n == 152 && out[0] == 1, "parcali setup tamamlandi");

    /* Atom intern / lookup / get-atom-name */
    u32 atom = 0; u16 seq0 = 0;
    CHECK(send_intern(C1, "WM_NAME", 0, &atom, &seq0) == 32 && atom == 39 &&
          seq0 == 1, "InternAtom WM_NAME -> 39, seq=1");
    CHECK(send_intern(C1, "NO_SUCH_ATOM", 1, &atom, 0) == 32 && atom == 0,
          "onlyIfExists olmayan atom -> 0");
    CHECK(send_intern(C1, "CUSTOM_ATOM_X", 0, &atom, 0) == 32 && atom > 68,
          "yeni atom atandi");
    u32 custom_atom = atom;
    CHECK(x11_srv_atom_lookup(&g_srv, "CUSTOM_ATOM_X") == (int)custom_atom,
          "atom lookup ayni degeri bulur");
    {
        u8 b[8]; memset(b, 0, 8);
        b[0] = X11_OP_GET_ATOM_NAME; wr16(b + 2, 2); wr32(b + 4, custom_atom);
        CHECK(feed(C1, b, 8) == 0, "GetAtomName istegi");
        n = drain(C1);
        CHECK(n == 48 && out[0] == 1 && rd16(out + 8) == 13 &&
              rd32(out + 4) == 4 && memcmp(out + 32, "CUSTOM_ATOM_X", 13) == 0,
              "GetAtomName yaniti (13 bayt + pad)");
    }

    /* Pencere olusturma + aile/geometri */
    const u32 W1 = X11_FIRST_CLIENT_BASE + 0x10;
    const u32 EVMASK = X11_MASK_STRUCTURE_NOTIFY | X11_MASK_PROPERTY_CHANGE |
                       X11_MASK_EXPOSURE | X11_MASK_FOCUS_CHANGE | X11_MASK_KEY_PRESS;
    {
        u8 b[64]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_CREATE_WINDOW; b[1] = 0;
        wr16(b + 2, 9); wr32(b + 4, W1); wr32(b + 8, X11_ROOT_WINDOW);
        wr16(b + 12, 10); wr16(b + 14, 20); wr16(b + 16, 300); wr16(b + 18, 200);
        wr16(b + 20, 2); wr16(b + 22, 1); wr32(b + 24, 0);
        wr32(b + 28, X11_CW_EVENT_MASK); wr32(b + 32, EVMASK);
        CHECK(feed(C1, b, 36) == 0, "CreateWindow istegi");
        CHECK(drain(C1) == 0, "CreateWindow dogrudan yanit uretmez");
    }
    CHECK(x11_srv_window_exists(&g_srv, W1), "pencere olusturuldu");
    CHECK(x11_srv_window_count(&g_srv) == 2, "pencere sayisi 2");
    {
        u8 rep[32]; memset(rep, 0, sizeof(rep));
        n = send_geometry(C1, W1, rep);
        CHECK(n == 32 && rep[0] == 1 && rep[1] == 24, "GetGeometry yaniti");
        CHECK(rd32(rep + 8) == X11_ROOT_WINDOW && (short)rd16(rep + 12) == 10 &&
              (short)rd16(rep + 14) == 20 && rd16(rep + 16) == 300 &&
              rd16(rep + 18) == 200 && rd16(rep + 20) == 2,
              "GetGeometry degerleri");
    }
    {
        u8 rep[64]; memset(rep, 0, sizeof(rep));
        n = send_query_tree(C1, X11_ROOT_WINDOW, rep);
        CHECK(n == 36 && rep[0] == 1 && rd32(rep + 4) == 1 &&
              rd32(rep + 8) == X11_ROOT_WINDOW && rd16(rep + 16) == 1 &&
              rd32(rep + 32) == W1, "QueryTree root cocuklarinda W1");
    }
    {
        u8 b[16]; memset(b, 0, sizeof(b));
        u8 rep[64]; memset(rep, 0, sizeof(rep));
        b[0] = X11_OP_CHANGE_WINDOW_ATTRIBUTES; wr16(b + 2, 4);
        wr32(b + 4, W1); wr32(b + 8, X11_CW_EVENT_MASK);
        wr32(b + 12, EVMASK | X11_MASK_STRUCTURE_NOTIFY);
        CHECK(feed(C1, b, 16) == 0 && drain(C1) == 0, "ChangeWindowAttributes");
        b[0] = X11_OP_GET_WINDOW_ATTRIBUTES; wr16(b + 2, 2); wr32(b + 4, W1);
        CHECK(feed(C1, b, 8) == 0, "GetWindowAttributes istegi");
        n = drain(C1);
        CHECK(n == 44 && out[0] == 1 && out[1] == 0 && rd32(out + 4) == 3 &&
              rd32(out + 8) == X11_ROOT_VISUAL && rd16(out + 12) == 1 &&
              out[26] == 0 && out[27] == 0 && rd32(out + 28) == X11_ROOT_COLORMAP,
              "GetWindowAttributes 44B yaniti");
        CHECK(rd32(out + 32) == (EVMASK | X11_MASK_STRUCTURE_NOTIFY) &&
              rd32(out + 36) == (EVMASK | X11_MASK_STRUCTURE_NOTIFY) &&
              rd16(out + 40) == 0, "GetWindowAttributes mask alanlari");
    }

    /* WM kaliplari: root uzerinde SubstructureRedirect + SubstructureNotify */
    const u32 WMG = X11_MASK_SUBSTRUCTURE_REDIRECT | X11_MASK_SUBSTRUCTURE_NOTIFY;
    {
        u8 b[16]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_CHANGE_WINDOW_ATTRIBUTES; wr16(b + 2, 4);
        wr32(b + 4, X11_ROOT_WINDOW); wr32(b + 8, X11_CW_EVENT_MASK); wr32(b + 12, WMG);
        CHECK(feed(C2, b, 16) == 0 && drain(C2) == 0, "WM root uzerinde redirect secer");
    }
    /* Istemci W1'i map etmeye calisir -> WM MapRequest almali, W1 mapped olmamali */
    {
        u8 b[8]; memset(b, 0, 8);
        b[0] = X11_OP_MAP_WINDOW; wr16(b + 2, 2); wr32(b + 4, W1);
        CHECK(feed(C1, b, 8) == 0, "MapWindow istemci");
        CHECK(drain(C1) == 0, "MapWindow istemciye dogrudan yanit yok");
        int wn = drain(C2);
        CHECK(wn == 32 && out[0] == X11_EV_MAP_REQUEST &&
              rd32(out + 4) == X11_ROOT_WINDOW && rd32(out + 8) == W1,
              "WM MapRequest aldi");
        CHECK(x11_srv_window_geometry(&g_srv, W1, 0,0,0,0,0,0) == 0, "geometri okunur");
        int mapped = 1;
        x11_srv_window_geometry(&g_srv, W1, 0,0,0,0,0,&mapped);
        CHECK(mapped == 0, "redirect edilen pencere map edilmedi");
    }
    /* ConfigureWindow redirect -> ConfigureRequest, pencere geometrisi degismez */
    {
        u32 vals[4] = { 50, 60, 400, 250 };
        CHECK(send_configure(C1, W1, X11_CONFIG_X | X11_CONFIG_Y |
                             X11_CONFIG_WIDTH | X11_CONFIG_HEIGHT, vals, 4) == 0,
              "ConfigureWindow istemci");
        CHECK(drain(C1) == 0, "ConfigureWindow istemciye yanit yok");
        int wn = drain(C2);
        CHECK(wn == 32 && out[0] == X11_EV_CONFIGURE_REQUEST &&
              rd32(out + 4) == X11_ROOT_WINDOW && rd32(out + 8) == W1 &&
              (short)rd16(out + 16) == 50 && (short)rd16(out + 18) == 60 &&
              rd16(out + 20) == 400 && rd16(out + 22) == 250 &&
              rd16(out + 26) == (X11_CONFIG_X | X11_CONFIG_Y |
                                 X11_CONFIG_WIDTH | X11_CONFIG_HEIGHT),
              "WM ConfigureRequest aldi");
        int x=0,y=0,w=0,h=0,bd=0;
        x11_srv_window_geometry(&g_srv, W1, &x,&y,&w,&h,&bd,0);
        CHECK(x == 10 && y == 20 && w == 300 && h == 200 && bd == 2,
              "configure redirect sonrasi geometri korunur");
    }

    /* Override-redirect pencere: dogrudan map/configure ve bildirimler */
    const u32 W2 = X11_FIRST_CLIENT_BASE + 0x11;
    {
        u8 b[64]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_CREATE_WINDOW; b[1] = 0;
        wr16(b + 2, 10); wr32(b + 4, W2); wr32(b + 8, X11_ROOT_WINDOW);
        wr16(b + 12, 5); wr16(b + 14, 6); wr16(b + 16, 100); wr16(b + 18, 50);
        wr16(b + 20, 0); wr16(b + 22, 1); wr32(b + 24, 0);
        wr32(b + 28, X11_CW_EVENT_MASK | X11_CW_OVERRIDE_REDIRECT);
        wr32(b + 32, 1); wr32(b + 36, X11_MASK_STRUCTURE_NOTIFY);
        CHECK(feed(C1, b, 40) == 0, "override-redirect CreateWindow");
        int n1 = drain(C1);
        int n2 = drain(C2);
        CHECK(n1 == 0 && n2 == 32 && out[0] == X11_EV_CREATE_NOTIFY &&
              rd32(out + 8) == W2,
              "override CreateWindow parent SubstructureNotify alir");
    }
    {
        u8 b[8]; memset(b, 0, 8);
        b[0] = X11_OP_MAP_WINDOW; wr16(b + 2, 2); wr32(b + 4, W2);
        CHECK(feed(C1, b, 8) == 0, "override MapWindow");
        int n1 = drain(C1); int t1 = n1 > 0 ? out[0] : 0;
        int n2 = drain(C2); int t2 = n2 > 0 ? out[0] : 0;
        /* C1 structure+parent WM substructure notify; ikisi de MapNotify alir */
        CHECK((n1 == 32 && t1 == X11_EV_MAP_NOTIFY) ||
              (n2 == 32 && t2 == X11_EV_MAP_NOTIFY),
              "override MapNotify olayi");
        int mapped = 0;
        x11_srv_window_geometry(&g_srv, W2, 0,0,0,0,0,&mapped);
        CHECK(mapped == 1, "override pencere mapped");
    }
    {
        u32 vals[2] = { 7, 8 };
        CHECK(send_configure(C1, W2, X11_CONFIG_X | X11_CONFIG_Y, vals, 2) == 0,
              "override ConfigureWindow");
        int n1 = drain(C1);
        (void)drain(C2);
        CHECK(n1 == 32 && out[0] == X11_EV_CONFIGURE_NOTIFY &&
              (short)rd16(out + 16) == 7 && (short)rd16(out + 18) == 8,
              "override ConfigureNotify");
        int x=0,y=0;
        x11_srv_window_geometry(&g_srv, W2, &x,&y,0,0,0,0);
        CHECK(x == 7 && y == 8, "override geometri guncellendi");
    }

    /* Ozellikler: Change/Get/List/Delete + PropertyNotify */
    {
        u8 b[64]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_CHANGE_PROPERTY; b[1] = 0; /* Replace */
        wr16(b + 2, 8); wr32(b + 4, W1); wr32(b + 8, X11_ATOM_WM_NAME);
        wr32(b + 12, X11_ATOM_STRING); b[16] = 8; wr32(b + 20, 5);
        memcpy(b + 24, "hello", 5);
        CHECK(feed(C1, b, 32) == 0, "ChangeProperty WM_NAME=hello");
        n = drain(C1);
        CHECK(n == 32 && out[0] == X11_EV_PROPERTY_NOTIFY &&
              rd32(out + 4) == W1 && rd32(out + 8) == X11_ATOM_WM_NAME &&
              out[16] == 0, "PropertyNotify NewValue");
        CHECK(x11_srv_property_count(&g_srv, W1) == 1, "ozellik sayisi 1");
    }
    {
        u8 b[24]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_GET_PROPERTY; wr16(b + 2, 6); wr32(b + 4, W1);
        wr32(b + 8, X11_ATOM_WM_NAME); wr32(b + 12, 0);
        wr32(b + 16, 0); wr32(b + 20, 100);
        CHECK(feed(C1, b, 24) == 0, "GetProperty istegi");
        n = drain(C1);
        CHECK(n == 40 && out[0] == 1 && out[1] == 8 && rd32(out + 4) == 2 &&
              rd32(out + 8) == X11_ATOM_STRING && rd32(out + 12) == 0 &&
              rd32(out + 16) == 5 && memcmp(out + 32, "hello", 5) == 0,
              "GetProperty yaniti");
    }
    {
        u8 b[24]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_GET_PROPERTY; wr16(b + 2, 6); wr32(b + 4, W1);
        wr32(b + 8, X11_ATOM_WM_NAME); wr32(b + 12, X11_ATOM_CARDINAL);
        CHECK(feed(C1, b, 24) == 0, "GetProperty yanlis tip");
        n = drain(C1);
        CHECK(n == 32 && out[0] == 1 && out[1] == 0 && rd32(out + 4) == 0 &&
              rd32(out + 8) == 0, "GetProperty tip uyusmazligi bos yanit");
    }
    {
        u8 b[8]; memset(b, 0, 8);
        b[0] = X11_OP_LIST_PROPERTIES; wr16(b + 2, 2); wr32(b + 4, W1);
        CHECK(feed(C1, b, 8) == 0, "ListProperties istegi");
        n = drain(C1);
        CHECK(n == 36 && out[0] == 1 && rd32(out + 4) == 1 &&
              rd16(out + 8) == 1 && rd32(out + 32) == X11_ATOM_WM_NAME,
              "ListProperties yaniti");
    }
    {
        u8 b[12]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_DELETE_PROPERTY; wr16(b + 2, 3); wr32(b + 4, W1);
        wr32(b + 8, X11_ATOM_WM_NAME);
        CHECK(feed(C1, b, 12) == 0, "DeleteProperty istegi");
        n = drain(C1);
        CHECK(n == 32 && out[0] == X11_EV_PROPERTY_NOTIFY && out[16] == 1 &&
              x11_srv_property_count(&g_srv, W1) == 0, "DeleteProperty + Deleted olayi");
    }

    /* Secim sahibi */
    {
        u8 b[16]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_SET_SELECTION_OWNER; wr16(b + 2, 4);
        wr32(b + 4, W1); wr32(b + 8, X11_ATOM_PRIMARY);
        CHECK(feed(C1, b, 16) == 0, "SetSelectionOwner");
        b[0] = X11_OP_GET_SELECTION_OWNER; wr16(b + 2, 2); wr32(b + 4, X11_ATOM_PRIMARY);
        CHECK(feed(C1, b, 8) == 0, "GetSelectionOwner");
        n = drain(C1);
        CHECK(n == 32 && out[0] == 1 && rd32(out + 8) == W1, "Selection owner W1");
    }

    /* Odak + QueryPointer */
    {
        u8 b[12]; memset(b, 0, sizeof(b));
        b[0] = X11_OP_SET_INPUT_FOCUS; wr16(b + 2, 3); wr32(b + 4, W1);
        CHECK(feed(C1, b, 12) == 0, "SetInputFocus W1");
        n = drain(C1);
        CHECK(n == 32 && out[0] == X11_EV_FOCUS_IN && rd32(out + 4) == W1,
              "FocusIn olayi");
        CHECK(x11_srv_focus(&g_srv) == W1, "sunucu odagi W1");
        u8 q[8]; memset(q, 0, sizeof(q));
        q[0] = X11_OP_GET_INPUT_FOCUS; wr16(q + 2, 2);
        CHECK(feed(C1, q, 8) == 0, "GetInputFocus");
        n = drain(C1);
        CHECK(n == 32 && out[0] == 1 && rd32(out + 8) == W1, "GetInputFocus yaniti");
        q[0] = X11_OP_QUERY_POINTER; wr16(q + 2, 2); wr32(q + 4, W1);
        CHECK(feed(C1, q, 8) == 0, "QueryPointer");
        n = drain(C1);
        CHECK(n == 32 && out[0] == 1 && out[1] == 1 && rd32(out + 8) == X11_ROOT_WINDOW,
              "QueryPointer yaniti");
    }

    /* Giris enjeksiyonu + Expose olayi */
    {
        int before = x11_srv_pending(&g_srv, C1);
        CHECK(before == 0, "girdi oncesi kuyruk bos");
        CHECK(x11_srv_send_key(&g_srv, W1, 'A', 0, 1, 7) == 0, "KeyPress enjeksiyonu");
        n = drain(C1);
        CHECK(n == 32 && out[0] == X11_EV_KEY_PRESS && out[1] == 'A' &&
              rd32(out + 12) == W1, "KeyPress olayi W1'e ulasti");
        CHECK(x11_srv_send_expose(&g_srv, W1, 1, 2, 30, 40, 8) == 0, "Expose enjeksiyonu");
        n = drain(C1);
        CHECK(n == 32 && out[0] == X11_EV_EXPOSE && rd32(out + 4) == W1 &&
              rd16(out + 8) == 1 && rd16(out + 10) == 2 &&
              rd16(out + 12) == 30 && rd16(out + 14) == 40, "Expose alanlari");
    }

    /* Hatali pencere -> BadWindow; sifir uzunluk -> BadLength */
    {
        u8 b[8]; memset(b, 0, 8);
        u32 bad = 0x00499999;
        b[0] = X11_OP_GET_GEOMETRY; wr16(b + 2, 2); wr32(b + 4, bad);
        CHECK(feed(C1, b, 8) == 0, "gecersiz pencere istegi");
        n = drain(C1);
        CHECK(n == 32 && out[0] == 0 && out[1] == X11_ERR_WINDOW &&
              rd32(out + 4) == bad && out[10] == X11_OP_GET_GEOMETRY,
              "BadWindow hata yaniti");
    }
    {
        u8 b[4]; memset(b, 0, 4);
        b[0] = X11_OP_NO_OPERATION; wr16(b + 2, 0);
        CHECK(feed(C1, b, 4) < 0, "sifir uzunluk reddedilir");
        n = drain(C1);
        CHECK(n == 32 && out[0] == 0 && out[1] == X11_ERR_LENGTH,
              "BadLength hata yaniti");
    }

    /* DestroyWindow: alt pencere yok, DestroyNotify + kaynak temizligi */
    {
        u8 b[8]; memset(b, 0, 8);
        /* Ayni baglantida hata sonrasi akis icin baska conn kullan */
        CHECK(feed(C2 == C2 ? 11 : C2, b, 0) == 0, "bos feed basarili");
        u32 atomic_win = 0; (void)atomic_win;
        /* W2'yi yok et: C1'de structure, root'ta WM substructure notify */
        b[0] = X11_OP_DESTROY_WINDOW; wr16(b + 2, 2); wr32(b + 4, W2);
        /* C1 akisinda onceki BadLength sonrasi bozuk olabilir; yeni pencere
         * icin C1 yerine baska bir istemci kullanmak gerekmiyor: prototip
         * ayni baglantida devam edebilir. */
        CHECK(feed(C1, b, 8) == 0, "DestroyWindow W2");
        int n1 = drain(C1); int t1 = n1 > 0 ? out[0] : 0;
        int n2 = drain(C2); int t2 = n2 > 0 ? out[0] : 0;
        CHECK((n1 == 32 && t1 == X11_EV_DESTROY_NOTIFY) ||
              (n2 == 32 && t2 == X11_EV_DESTROY_NOTIFY),
              "DestroyNotify olayi");
        CHECK(!x11_srv_window_exists(&g_srv, W2), "W2 yok edildi");
    }
    CHECK(x11_srv_remove_conn(&g_srv, C1) == 0, "baglanti kapatma");
    CHECK(x11_srv_pending(&g_srv, C1) == 0, "kapali baglanti pending 0");
    CHECK(x11_srv_remove_conn(&g_srv, C2) == 0, "WM baglantisi kapatma");

    printf("toplam kontrol: %d, hata: %d\n", checks, fails);
    if (fails == 0) printf("SONUC: X11 PROTO TEST PASS\n");
    return fails ? 1 : 0;
}
