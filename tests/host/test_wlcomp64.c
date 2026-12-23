/* M2A: wl64 protokol + wm_core host testi.
 * Calistirma: make test-wlcomp64 */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "user64/wl64.h"
#include "wm_core.h"

static int fails = 0;
#define CHECK(c, msg) do { \
    if (!(c)) { printf("FAIL %s\n", msg); fails++; } \
    else { printf("PASS %s\n", msg); } \
} while (0)

int main(void) {
    struct wl64_msg m;
    memset(&m, 0xAA, sizeof(m));
    CHECK(sizeof(struct wl64_msg) == 64, "wl64 mesaj 64B");
    CHECK(offsetof(struct wl64_msg, source) == 56, "source offset 56");
    CHECK(offsetof(struct wl64_msg, pad) == 60, "pad offset 60");
    wl64_msg_clear(&m);
    CHECK(m.object == 0 && m.opcode == 0 && m.source == 0 && wl64_msg_valid(&m),
          "clear/valid");
    m.len = 33;
    CHECK(!wl64_msg_valid(&m), "len siniri red");
    wl64_msg_create_surface(&m, 10, 7, 240, 140);
    CHECK(m.object == WL64_OBJ_COMPOSITOR && m.opcode == WL_OP_CREATE_SURFACE &&
          m.a == 10 && m.b == 7 && m.c == 240 && m.d == 140, "create_surface");
    wl64_msg_set_title(&m, 10, "Merhaba charOS");
    CHECK(m.object == 10 && m.opcode == WL_OP_SET_TITLE &&
          strcmp(m.text, "Merhaba charOS") == 0 && m.len == 15, "set_title");
    char longtitle[64];
    for (int i = 0; i < 63; i++) longtitle[i] = (char)('a' + (i % 26));
    longtitle[63] = 0;
    wl64_msg_set_title(&m, 10, longtitle);
    CHECK(strlen(m.text) == 31 && m.text[31] == 0 && m.len == 32, "title kirpma");
    wl64_msg_commit(&m, 10);
    CHECK(m.object == 10 && m.opcode == WL_OP_COMMIT && m.len == 0, "commit");
    wl64_msg_move(&m, 10, -5, 12);
    CHECK(m.object == 10 && m.opcode == WL_OP_MOVE &&
          (int)m.a == -5 && (int)m.b == 12, "move");
    wl64_msg_destroy_surface(&m, 10);
    CHECK(m.object == 10 && m.opcode == WL_OP_DESTROY_SURFACE, "destroy_surface");
    wl64_msg_ev_configure(&m, 10, 300, 200);
    CHECK(m.object == 10 && m.opcode == WL_EV_CONFIGURE && m.a == 300 && m.b == 200,
          "ev_configure");
    wl64_msg_ev_close(&m, 10);
    CHECK(m.object == 10 && m.opcode == WL_EV_CLOSE, "ev_close");
    wl64_msg_ev_pointer_enter(&m, 10, 3, 4);
    CHECK(m.opcode == WL_EV_POINTER_ENTER && (int)m.a == 3 && (int)m.b == 4,
          "ev_pointer_enter");
    wl64_msg_ev_pointer_motion(&m, 10, 5, 6);
    CHECK(m.opcode == WL_EV_POINTER_MOTION && (int)m.a == 5 && (int)m.b == 6,
          "ev_pointer_motion");
    wl64_msg_ev_pointer_button(&m, 10, 1, 1);
    CHECK(m.opcode == WL_EV_POINTER_BUTTON && m.a == 1 && m.b == 1,
          "ev_pointer_button");
    wl64_msg_ev_key(&m, 10, 'q', 1);
    CHECK(m.opcode == WL_EV_KEY && m.a == 'q' && m.b == 1, "ev_key");
    wl64_msg_ev_focus(&m, 10, 0);
    CHECK(m.opcode == WL_EV_FOCUS && m.a == 0, "ev_focus");
    wl64_msg_i3_msg(&m, 42, "workspace 2");
    CHECK(m.object == WL64_OBJ_COMPOSITOR && m.opcode == WL_OP_I3_MSG &&
          m.d == 42 && strcmp(m.text, "workspace 2") == 0 &&
          m.a == 0 && m.b == 11 && m.c == 11 && m.len == 11, "i3_msg");
    wl64_msg_i3_msg_chunk(&m, 43, 32, 70, "0123456789abcdef", 16);
    CHECK(m.opcode == WL_OP_I3_MSG && m.d == 43 && m.a == 32 &&
          m.b == 70 && m.c == 16 && m.len == 16 &&
          memcmp(m.text, "0123456789abcdef", 16) == 0, "i3_msg_chunk");
    wl64_msg_i3_subscribe(&m, 44, 1u | 8u);
    CHECK(m.opcode == WL_OP_I3_SUBSCRIBE && m.d == 44 && m.a == 9, "i3_subscribe");
    wl64_msg_ev_i3_reply(&m, 42, 32, 100, "abcdef", 6);
    CHECK(m.opcode == WL_EV_I3_REPLY && m.d == 42 && m.a == 32 &&
          m.b == 100 && m.c == 6 && m.len == 6 &&
          memcmp(m.text, "abcdef", 6) == 0, "ev_i3_reply");
    wl64_msg_ev_i3_event(&m, 8u, 77, 0, 5, "hello", 5);
    CHECK(m.opcode == WL_EV_I3_EVENT && m.object == 8u && m.d == 77 &&
          m.a == 0 && m.b == 5 && m.c == 5 &&
          memcmp(m.text, "hello", 5) == 0, "ev_i3_event");

    struct wm_core wm;
    wm_core_init(&wm, 1280, 800);
    CHECK(wm_core_focused(&wm) == -1 && wm_core_count(&wm) == 0, "wm init");
    wm_core_set_work_area(&wm, 0, 0, 1280, 772);
    int a = wm_core_open(&wm, 2, 11, 100, 100, 400, 300, "Terminal");
    int b = wm_core_open(&wm, 3, 12, 200, 150, 320, 240, "Dosya");
    CHECK(a > 0 && b > a && wm_core_count(&wm) == 2, "wm open");
    CHECK(wm_core_focused(&wm) == b, "yeni pencere odak");
    struct wm_window *wa = wm_core_find(&wm, a);
    struct wm_window *wb = wm_core_find(&wm, b);
    CHECK(wa && wb && strcmp(wa->title, "Terminal") == 0 &&
          strcmp(wb->title, "Dosya") == 0, "basliklar");
    CHECK(wm_core_hit_test(&wm, 250, 180) == b, "hit-test ustteki B");
    CHECK(wm_core_hit_test(&wm, 50, 50) == -1, "hit-test bos");
    CHECK(wm_core_hit_region(&wm, b, 200 + 160, 150 + 100) == WM_REGION_CLIENT,
          "hit client");
    CHECK(wm_core_hit_region(&wm, b, 200 + 20, 150 + 5) == WM_REGION_TITLE,
          "hit title");
    CHECK(wm_core_hit_region(&wm, b, 200 + 320 - 9, 150 + 9) == WM_REGION_CLOSE,
          "hit close");
    CHECK(wm_core_hit_region(&wm, b, 200 + 320 - 23, 150 + 9) == WM_REGION_MAXIMIZE,
          "hit maximize");
    CHECK(wm_core_hit_region(&wm, b, 200 + 0, 150 + 100) == WM_REGION_BORDER,
          "hit border");
    CHECK(wm_core_focus(&wm, a) == 0 && wm_core_focused(&wm) == a, "focus A");
    CHECK(wm_core_hit_test(&wm, 250, 180) == a, "A yukseltildi");
    int zl[8];
    int zn = wm_core_zlist(&wm, zl, 8);
    CHECK(zn == 2 && zl[0] == b && zl[1] == a, "zlist alt-ust");
    CHECK(wm_core_move(&wm, b, 500, 300) == 0 && wb->x == 500 && wb->y == 300,
          "move B");
    CHECK(wm_core_resize(&wm, b, 10, 10) == 0 && wb->w == 32 &&
          wb->h == WM_TITLE_H + 8, "resize min kirpma");
    CHECK(wm_core_resize(&wm, b, 360, 260) == 0 && wb->w == 360 && wb->h == 260,
          "resize B");
    CHECK(wm_core_drag_start(&wm, a, 120, 105) == 0, "drag start A");
    CHECK(wm_core_drag_to(&wm, 220, 205) == 0 && wa->x == 200 && wa->y == 200,
          "drag to");
    wm_core_drag_end(&wm);
    CHECK(wm_core_drag_to(&wm, 300, 300) == -1, "drag end");
    CHECK(wm_core_focus(&wm, b) == 0, "focus B");
    CHECK(wm_core_maximize(&wm, b, 1) == 0 && wb->maximized &&
          wb->x == 0 && wb->y == 0 && wb->w == 1280 && wb->h == 772, "maximize");
    CHECK(wm_core_move(&wm, b, 10, 10) == -1, "maximize move red");
    CHECK(wm_core_maximize(&wm, b, 0) == 0 && !wb->maximized &&
          wb->x == 500 && wb->y == 300 && wb->w == 360 && wb->h == 260,
          "restore geometry");
    CHECK(wm_core_minimize(&wm, b, 1) == 0 && wb->minimized &&
          wm_core_focused(&wm) == a, "minimize B -> odak A");
    CHECK(wm_core_hit_test(&wm, 700, 400) == -1, "minimize hit yok");
    CHECK(wm_core_focus(&wm, b) == -1, "minimize focus red");
    CHECK(wm_core_minimize(&wm, b, 0) == 0 && !wb->minimized &&
          wm_core_focused(&wm) == b, "restore B odak");
    CHECK(wm_core_set_title(&wm, a, "Yeni Baslik") == 0 &&
          strcmp(wa->title, "Yeni Baslik") == 0, "set_title");
    CHECK(wm_core_close(&wm, b) == 0 && wm_core_count(&wm) == 1 &&
          wm_core_focused(&wm) == a, "close B -> odak A");
    CHECK(wm_core_close(&wm, a) == 0 && wm_core_count(&wm) == 0 &&
          wm_core_focused(&wm) == -1, "close A bos");
    CHECK(wm_core_move(&wm, 999, 0, 0) == -1 && wm_core_focus(&wm, 999) == -1,
          "gecersiz id red");
    int ids[WM_CORE_MAX];
    int opened = 0;
    for (int i = 0; i < WM_CORE_MAX; i++) {
        ids[i] = wm_core_open(&wm, 2, 20 + i, 10 + i, 10 + i, 100, 80, "w");
        if (ids[i] > 0) opened++;
    }
    CHECK(opened == WM_CORE_MAX, "16 pencere siniri");
    CHECK(wm_core_open(&wm, 2, 99, 0, 0, 100, 80, "x") == -1, "17. pencere red");
    for (int i = 0; i < WM_CORE_MAX; i++) (void)wm_core_close(&wm, ids[i]);

    /* M3: tiling + calisma alanlari + odak dongusu */
    struct wm_core tw;
    wm_core_init(&tw, 1280, 800);
    wm_core_set_work_area(&tw, 0, 0, 1280, 772);
    int ta = wm_core_open(&tw, 2, 30, 120, 100, 242, 159, "A");
    int tb = wm_core_open(&tw, 3, 31, 480, 180, 242, 159, "B");
    CHECK(ta > 0 && tb > ta && wm_core_workspace(&tw) == 0 &&
          wm_core_tiling(&tw) == 0, "m3 baslangic");
    CHECK(wm_core_focused(&tw) == tb, "m3 odak B");
    CHECK(wm_core_cycle_focus(&tw) == ta && wm_core_focused(&tw) == ta,
          "m3 cycle A");
    CHECK(wm_core_cycle_focus(&tw) == tb && wm_core_focused(&tw) == tb,
          "m3 cycle B");
    CHECK(wm_core_set_tiling(&tw, 1) == 0 && wm_core_tiling(&tw) == 1,
          "m3 tiling ac");
    struct wm_window *twa = wm_core_find(&tw, ta);
    struct wm_window *twb = wm_core_find(&tw, tb);
    CHECK(twa->x == 8 && twa->y == 8 && twa->w == 690 && twa->h == 756,
          "m3 master A geometri");
    CHECK(twb->x == 706 && twb->y == 8 && twb->w == 566 && twb->h == 756,
          "m3 stack B geometri");
    CHECK(wm_core_move(&tw, ta, 10, 10) == -1 &&
          wm_core_resize(&tw, ta, 300, 200) == -1 &&
          wm_core_drag_start(&tw, ta, 20, 10) == -1, "m3 tiling move/resize red");
    CHECK(wm_core_set_workspace(&tw, 1) == 0 && wm_core_workspace(&tw) == 1,
          "m3 alan 2");
    CHECK(wm_core_focused(&tw) == -1 && wm_core_hit_test(&tw, 100, 100) == -1,
          "m3 bos alan");
    int tzl[4];
    CHECK(wm_core_zlist(&tw, tzl, 4) == 0, "m3 bos zlist");
    CHECK(wm_core_set_workspace(&tw, 0) == 0 && wm_core_workspace(&tw) == 0,
          "m3 alan 1");
    CHECK(wm_core_set_tiling(&tw, 0) == 0 && !wm_core_tiling(&tw) &&
          twa->x == 120 && twa->y == 100 && twa->w == 242 && twa->h == 159 &&
          twb->x == 480 && twb->y == 180, "m3 floating geri yukleme");
    CHECK(wm_core_set_workspace(&tw, 4) == -1, "m3 gecersiz alan");
    (void)wm_core_close(&tw, ta);
    (void)wm_core_close(&tw, tb);

    /* M3 takip: dwindle/accordion + swap/reorder + klavye move/resize */
    struct wm_core kw;
    wm_core_init(&kw, 1280, 800);
    wm_core_set_work_area(&kw, 0, 0, 1280, 772);
    int ka = wm_core_open(&kw, 2, 40, 100, 100, 240, 140, "A");
    int kb = wm_core_open(&kw, 2, 41, 300, 150, 240, 140, "B");
    int kc = wm_core_open(&kw, 2, 42, 500, 200, 240, 140, "C");
    CHECK(ka > 0 && kb > ka && kc > kb && wm_core_focused(&kw) == kc,
          "m3b baslangic");
    CHECK(wm_core_set_tiling(&kw, 1) == 0, "m3b tiling ac");
    struct wm_window *kwa = wm_core_find(&kw, ka);
    struct wm_window *kwb = wm_core_find(&kw, kb);
    struct wm_window *kwc = wm_core_find(&kw, kc);
    CHECK(kwa->x == 8 && kwa->w == 690 && kwa->h == 756 &&
          kwb->x == 706 && kwb->y == 8 && kwb->w == 566 && kwb->h == 374 &&
          kwc->x == 706 && kwc->y == 390 && kwc->w == 566 && kwc->h == 374,
          "m3b master 3 pencere");
    CHECK(wm_core_layout(&kw) == WM_LAYOUT_MASTER &&
          wm_core_cycle_layout(&kw) == 0 && wm_core_layout(&kw) == WM_LAYOUT_DWINDLE,
          "m3b dwindle sec");
    CHECK(kwa->x == 8 && kwa->y == 8 && kwa->w == 628 && kwa->h == 756 &&
          kwb->x == 644 && kwb->y == 8 && kwb->w == 628 && kwb->h == 374 &&
          kwc->x == 644 && kwc->y == 390 && kwc->w == 628 && kwc->h == 374,
          "m3b dwindle geometri");
    CHECK(wm_core_cycle_layout(&kw) == 0 && wm_core_layout(&kw) == WM_LAYOUT_ACCORDION &&
          kwa->x == 8 && kwa->w == 416 && kwb->x == 432 && kwb->w == 416 &&
          kwc->x == 856 && kwc->w == 416 && kwa->h == 756,
          "m3b accordion geometri");
    CHECK(wm_core_cycle_layout(&kw) == 0 && wm_core_layout(&kw) == WM_LAYOUT_MASTER &&
          kwa->x == 8 && kwa->w == 690, "m3b layout dongusu");
    CHECK(wm_core_focus(&kw, kb) == 0 && wm_core_swap_master(&kw) == 0 &&
          kwb->x == 8 && kwb->w == 690 && kwa->x == 706 && kwa->y == 8 &&
          kwc->x == 706 && kwc->y == 390, "m3b swap master B");
    CHECK(wm_core_reorder_focus(&kw, 1) == 0 &&
          kwa->x == 8 && kwa->w == 690 && kwb->x == 706 && kwb->y == 8 &&
          kwc->x == 706 && kwc->y == 390, "m3b reorder B->stack");
    CHECK(wm_core_move_focus(&kw, 16, 0) == -1 &&
          wm_core_resize_focus(&kw, 16, 0) == -1, "m3b tiling klavye move/resize red");
    CHECK(wm_core_set_tiling(&kw, 0) == 0 &&
          kwa->x == 100 && kwa->y == 100 && kwb->x == 300 && kwc->x == 500,
          "m3b floating geri yukleme 3");
    CHECK(wm_core_focus(&kw, kb) == 0 &&
          wm_core_move_focus(&kw, -16, 0) == 0 &&
          kwb->x == 284 && kwb->y == 150, "m3b klavye tasima");
    CHECK(wm_core_resize_focus(&kw, 16, 16) == 0 &&
          kwb->w == 256 && kwb->h == 156, "m3b klavye boyutlandirma");
    for (int i = 0; i < 20; i++) (void)wm_core_resize_focus(&kw, -16, -16);
    CHECK(kwb->w == 32 && kwb->h == WM_TITLE_H + 8, "m3b klavye min kirpma");
    (void)wm_core_close(&kw, ka);
    (void)wm_core_close(&kw, kb);
    (void)wm_core_close(&kw, kc);

    /* M3c: snap + fullscreen */
    struct wm_core sw;
    wm_core_init(&sw, 1280, 800);
    wm_core_set_work_area(&sw, 0, 0, 1280, 772);
    int sa = wm_core_open(&sw, 2, 50, 120, 100, 242, 159, "A");
    struct wm_window *swa = wm_core_find(&sw, sa);
    CHECK(wm_core_snap(&sw, sa, 1) == 0 && swa->snap_mode == 1 &&
          swa->x == 0 && swa->y == 0 && swa->w == 640 && swa->h == 772, "m3c snap sol");
    CHECK(wm_core_move(&sw, sa, 10, 10) == -1 && wm_core_resize(&sw, sa, 300, 200) == -1 &&
          wm_core_drag_start(&sw, sa, 20, 10) == -1 && wm_core_maximize(&sw, sa, 1) == -1,
          "m3c snap move/resize red");
    CHECK(wm_core_snap(&sw, sa, 2) == 0 && swa->snap_mode == 2 &&
          swa->x == 640 && swa->w == 640 && swa->h == 772, "m3c snap sag");
    CHECK(wm_core_snap(&sw, sa, 3) == 0 && swa->snap_mode == 3 &&
          swa->x == 0 && swa->y == 0 && swa->w == 1280 && swa->h == 772, "m3c snap max");
    CHECK(wm_core_snap(&sw, sa, 0) == 0 && swa->snap_mode == 0 &&
          swa->x == 120 && swa->y == 100 && swa->w == 242 && swa->h == 159,
          "m3c snap geri yukle");
    CHECK(wm_core_fullscreen(&sw, sa, 1) == 0 && swa->fullscreen &&
          swa->x == 0 && swa->y == 0 && swa->w == 1280 && swa->h == 800 &&
          wm_core_fullscreen_active(&sw) &&
          wm_core_hit_region(&sw, sa, 100, 100) == WM_REGION_CLIENT,
          "m3c fullscreen");
    CHECK(wm_core_move(&sw, sa, 10, 10) == -1 && wm_core_resize(&sw, sa, 300, 200) == -1 &&
          wm_core_drag_start(&sw, sa, 20, 10) == -1 && wm_core_maximize(&sw, sa, 1) == -1 &&
          wm_core_snap(&sw, sa, 1) == -1, "m3c fullscreen red");
    CHECK(wm_core_fullscreen(&sw, sa, 0) == 0 && !swa->fullscreen &&
          !wm_core_fullscreen_active(&sw) && swa->x == 120 && swa->y == 100 &&
          swa->w == 242 && swa->h == 159, "m3c fullscreen geri yukle");
    CHECK(wm_core_set_tiling(&sw, 1) == 0 && wm_core_fullscreen(&sw, sa, 1) == -1 &&
          wm_core_snap(&sw, sa, 1) == -1, "m3c tiling snap/fullscreen red");
    (void)wm_core_close(&sw, sa);

    if (fails) { printf("SONUC: %d FAIL\n", fails); return 1; }
    printf("SONUC: TUMU PASS\n");
    return 0;
}
