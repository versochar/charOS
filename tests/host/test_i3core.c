/* charOS i3_core host testi: i3 agac/düzen/calisma alani uyarlamasi. */
#include <stdio.h>
#include <string.h>
#include "i3_core.h"

static int fails = 0;
#define CHECK(c, msg) do { \
    if (!(c)) { printf("FAIL %s\n", msg); fails++; } \
    else { printf("PASS %s\n", msg); } \
} while (0)

int main(void) {
    struct i3_wm wm;
    i3_init(&wm, 1280, 800, I3_BAR_H);
    CHECK(i3_workspace_current(&wm) == 0, "i3 init ws0");
    CHECK(wm.work_h == 800 - I3_BAR_H, "i3 work area bar");
    for (int i = 0; i < I3_MAX_WORKSPACES; i++)
        if (i3_workspace_used(&wm, i)) { CHECK(0, "bos alan kullanilamaz"); break; }
    CHECK(i3_focused_window(&wm) == -1, "i3 baslangic odak yok");

    int c1 = i3_open_window(&wm, 101, "TERM", 400, 300);
    CHECK(c1 > 0 && i3_focused_window(&wm) == 101, "i3 ilk pencere odak");
    struct i3_rect fr, cr;
    CHECK(i3_window_frame(&wm, 101, &fr, 0, 0, 0) == 0 &&
          fr.x == 0 && fr.y == 0 && fr.w == 1280 && fr.h == 776, "i3 tek pencere tam alan");
    CHECK(i3_client_rect(&wm, 101, &cr) == 0 &&
          cr.x == I3_BORDER && cr.y == I3_BORDER &&
          cr.w == 1280 - 2 * I3_BORDER && cr.h == 776 - 2 * I3_BORDER,
          "i3 tile istemci rect");
    CHECK(i3_workspace_used(&wm, 0) && !i3_workspace_used(&wm, 1), "i3 ws kullanim");

    int c2 = i3_open_window(&wm, 102, "DEMO", 400, 300);
    CHECK(c2 > 0 && i3_focused_window(&wm) == 102, "i3 ikinci pencere odak");
    struct i3_rect f1, f2;
    i3_window_frame(&wm, 101, &f1, 0, 0, 0);
    i3_window_frame(&wm, 102, &f2, 0, 0, 0);
    CHECK(f1.x == 0 && f1.y == 0 && f1.w == 640 && f1.h == 776 &&
          f2.x == 640 && f2.y == 0 && f2.w == 640 && f2.h == 776,
          "i3 yatay 50/50 split");
    CHECK(i3_focus_direction(&wm, I3_LEFT) == 0 &&
          i3_focused_window(&wm) == 101, "i3 focus left");
    CHECK(i3_focus_direction(&wm, I3_RIGHT) == 0 &&
          i3_focused_window(&wm) == 102, "i3 focus right");
    CHECK(i3_move_direction(&wm, I3_LEFT) == 0 &&
          i3_focused_window(&wm) == 102, "i3 move left");
    i3_window_frame(&wm, 102, &f2, 0, 0, 0);
    i3_window_frame(&wm, 101, &f1, 0, 0, 0);
    CHECK(f2.x == 0 && f1.x == 640, "i3 move sonrasi yer degisimi");

    /* split v: odakli pencereyi dikey konteynere sar */
    CHECK(i3_focus_window(&wm, 102) == 0, "i3 odak 102");
    CHECK(i3_split(&wm, I3_L_SPLITV) == 0, "i3 split v");
    int c3 = i3_open_window(&wm, 103, "TOP", 300, 200);
    CHECK(c3 > 0 && i3_focused_window(&wm) == 103, "i3 ucuncu pencere");
    i3_window_frame(&wm, 102, &f2, 0, 0, 0);
    i3_window_frame(&wm, 103, &f2, 0, 0, 0);
    struct i3_rect f3;
    i3_window_frame(&wm, 102, &f2, 0, 0, 0);
    i3_window_frame(&wm, 103, &f3, 0, 0, 0);
    i3_window_frame(&wm, 101, &f1, 0, 0, 0);
    CHECK(f1.x == 640 && f1.w == 640 && f2.x == 0 && f2.w == 640 &&
          f2.y == 0 && f2.h == 388 && f3.x == 0 && f3.y == 388 && f3.h == 388,
          "i3 dikey wrapper 50/50");

    /* tabbed layout: ust tab bar + odakli icerik */
    CHECK(i3_focus_window(&wm, 102) == 0 && i3_set_layout(&wm, I3_L_TABBED) == 0,
          "i3 tabbed");
    i3_window_frame(&wm, 102, &f2, 0, 0, 0);
    i3_window_frame(&wm, 103, &f3, 0, 0, 0);
    CHECK(f2.y == I3_TAB_H && f2.h == 776 - I3_TAB_H && f3.h == 0,
          "i3 tabbed aktif icerik");
    int reg = 0, edge = 0, hc = -1;
    CHECK(i3_hit_test(&wm, 320, 5, &reg, &edge, &hc) == 1 &&
          reg == I3_REGION_TAB && hc >= 0, "i3 tab hit");
    CHECK(i3_set_layout(&wm, I3_L_STACKED) == 0, "i3 stacked");
    i3_window_frame(&wm, 102, &f2, 0, 0, 0);
    CHECK(f2.y == 2 * I3_TAB_H && f2.h == 776 - 2 * I3_TAB_H, "i3 stacked icerik");
    CHECK(i3_set_layout(&wm, I3_L_SPLITH) == 0, "i3 split geri");

    /* resize (tiling) */
    CHECK(i3_focus_window(&wm, 102) == 0 && i3_resize(&wm, I3_RIGHT, 10) == 0,
          "i3 tile resize");
    i3_window_frame(&wm, 102, &f2, 0, 0, 0);
    CHECK(f2.w > 0 && f2.w < 640, "i3 tile resize geometri");

    /* floating + fullscreen */
    CHECK(i3_focus_window(&wm, 102) == 0 && i3_toggle_floating(&wm) == 0,
          "i3 floating ac");
    int fl = 0, fs = 0;
    i3_window_frame(&wm, 102, &f2, &fl, &fs, 0);
    CHECK(fl == 1 && f2.w == 1280 * 60 / 100 && f2.h == 776 * 60 / 100,
          "i3 floating geometri");
    CHECK(i3_move_floating(&wm, 102, 100, 80) == 0 &&
          i3_window_frame(&wm, 102, &f2, 0, 0, 0) == 0 &&
          f2.x == 100 && f2.y == 80, "i3 floating tasi");
    CHECK(i3_resize_floating_edge(&wm, 102, I3_EDGE_RIGHT, 20, 0) == 0 &&
          i3_window_frame(&wm, 102, &f2, 0, 0, 0) == 0 &&
          f2.w == 1280 * 60 / 100 + 20, "i3 floating resize");
    CHECK(i3_toggle_fullscreen(&wm) == 0 && i3_fullscreen_active(&wm) &&
          i3_window_frame(&wm, 102, &f2, 0, &fs, 0) == 0 &&
          fs == 1 && f2.x == 0 && f2.y == 0 && f2.w == 1280 && f2.h == 800,
          "i3 fullscreen");
    CHECK(i3_toggle_fullscreen(&wm) == 0 && !i3_fullscreen_active(&wm),
          "i3 fullscreen kapat");
    CHECK(i3_focus_mode_toggle(&wm) == 0 && i3_focused_window(&wm) != 102,
          "i3 focus mode toggle");
    CHECK(i3_focus_window(&wm, 102) == 0 && i3_toggle_floating(&wm) == 0,
          "i3 floating kapat");
    i3_window_frame(&wm, 102, &f2, &fl, &fs, 0);
    CHECK(fl == 0 && f2.w > 0, "i3 tile geri");

    /* calisma alani tasima + gecis */
    CHECK(i3_focus_window(&wm, 103) == 0 && i3_move_to_workspace(&wm, 1) == 0,
          "i3 ws1'e tasi");
    CHECK(i3_workspace_used(&wm, 1), "i3 ws1 kullanilir");
    CHECK(i3_focused_window(&wm) != 103, "i3 tasinan odak degil");
    CHECK(i3_workspace_switch(&wm, 1) == 0 && i3_focused_window(&wm) == 103,
          "i3 ws1 gecis");
    CHECK(i3_workspace_switch(&wm, 0) == 0, "i3 ws0 gecis");
    CHECK(i3_focus_window(&wm, 103) == 0, "i3 ws1 odak erisim");

    /* kapatma / konteyner daraltma */
    CHECK(i3_close_window(&wm, 103) == 0, "i3 103 kapat");
    CHECK(i3_find_window(&wm, 103) == -1, "i3 103 yok");
    CHECK(i3_focus_window(&wm, 102) == 0 && i3_close_window(&wm, 102) == 0,
          "i3 102 kapat");
    CHECK(i3_focused_window(&wm) == 101, "i3 101 odak");
    i3_window_frame(&wm, 101, &f1, 0, 0, 0);
    CHECK(f1.x == 0 && f1.y == 0 && f1.w == 1280 && f1.h == 776,
          "i3 kalan pencere tam alan");
    CHECK(i3_close_window(&wm, 101) == 0 && i3_focused_window(&wm) == -1,
          "i3 son pencere kapat");

    /* floating -> eski tiling konumuna donus (ayni calisma alani) */
    CHECK(i3_open_window(&wm, 201, "A", 100, 100) > 0 &&
          i3_open_window(&wm, 202, "B", 100, 100) > 0 &&
          i3_open_window(&wm, 203, "C", 100, 100) > 0, "i3 floating test 3 pencere");
    i3_window_frame(&wm, 201, &f1, 0, 0, 0);
    i3_window_frame(&wm, 202, &f2, 0, 0, 0);
    i3_window_frame(&wm, 203, &f3, 0, 0, 0);
    CHECK(f1.x < f2.x && f2.x < f3.x, "i3 floating oncesi sira A B C");
    CHECK(i3_focus_window(&wm, 202) == 0 && i3_toggle_floating(&wm) == 0,
          "i3 B floating");
    CHECK(i3_toggle_floating(&wm) == 0, "i3 B tile geri");
    i3_window_frame(&wm, 201, &f1, 0, 0, 0);
    i3_window_frame(&wm, 202, &f2, 0, 0, 0);
    i3_window_frame(&wm, 203, &f3, 0, 0, 0);
    CHECK(f1.x < f2.x && f2.x < f3.x && f2.w > 0,
          "i3 floating kapaninca eski konum (A B C)");
    CHECK(i3_close_window(&wm, 201) == 0 && i3_close_window(&wm, 202) == 0 &&
          i3_close_window(&wm, 203) == 0, "i3 floating test temizlik");

    /* daraltilan ic konteyner (dikey split) floating sonrasi geri gelir */
    CHECK(i3_open_window(&wm, 301, "L", 100, 100) > 0 &&
          i3_open_window(&wm, 302, "RT", 100, 100) > 0, "i3 ic konteyner L RT");
    CHECK(i3_focus_window(&wm, 302) == 0 && i3_split(&wm, I3_L_SPLITV) == 0 &&
          i3_open_window(&wm, 303, "RB", 100, 100) > 0, "i3 ic konteyner RB");
    CHECK(i3_focus_window(&wm, 302) == 0 && i3_toggle_floating(&wm) == 0 &&
          i3_toggle_floating(&wm) == 0, "i3 ic konteyner floating geri");
    i3_window_frame(&wm, 301, &f1, 0, 0, 0);
    i3_window_frame(&wm, 302, &f2, 0, 0, 0);
    i3_window_frame(&wm, 303, &f3, 0, 0, 0);
    CHECK(f1.x < f2.x && f2.x == f3.x && f2.y < f3.y &&
          f2.w == f3.w && f2.h == f3.h && f1.h == f2.h + f3.h,
          "i3 daralan dikey split floating sonrasi geri gelir");
    CHECK(i3_close_window(&wm, 301) == 0 && i3_close_window(&wm, 302) == 0 &&
          i3_close_window(&wm, 303) == 0, "i3 ic konteyner temizlik");

    /* marks + pencere takasi (tiling fare swap) */
    CHECK(i3_open_window(&wm, 401, "M1", 100, 100) > 0 &&
          i3_open_window(&wm, 402, "M2", 100, 100) > 0, "i3 marks 2 pencere");
    CHECK(i3_focus_window(&wm, 401) == 0 && i3_set_mark(&wm, 401, "one") == 0 &&
          i3_find_mark(&wm, "one") == 401, "i3 mark set/find");
    CHECK(i3_focus_window(&wm, 402) == 0 && i3_set_mark(&wm, 402, "two") == 0 &&
          i3_find_mark(&wm, "two") == 402, "i3 ikinci mark");
    i3_window_frame(&wm, 401, &f1, 0, 0, 0);
    i3_window_frame(&wm, 402, &f2, 0, 0, 0);
    struct i3_rect old1 = f1, old2 = f2;
    CHECK(i3_focus_window(&wm, 401) == 0 && i3_swap_windows(&wm, 401, 402) == 0,
          "i3 swap windows");
    i3_window_frame(&wm, 401, &f1, 0, 0, 0);
    i3_window_frame(&wm, 402, &f2, 0, 0, 0);
    CHECK(f1.x == old2.x && f1.y == old2.y && f1.w == old2.w && f1.h == old2.h &&
          f2.x == old1.x && f2.y == old1.y && f2.w == old1.w && f2.h == old1.h,
          "i3 swap sonrasi konumlar yer degistirdi");
    CHECK(i3_unmark(&wm, "one") == 0 && i3_find_mark(&wm, "one") == -1 &&
          i3_find_mark(&wm, "two") == 402, "i3 unmark");
    CHECK(i3_close_window(&wm, 401) == 0 && i3_close_window(&wm, 402) == 0,
          "i3 marks temizlik");

    /* scratchpad: gizle/goster, odak degisimi */
    CHECK(i3_open_window(&wm, 501, "S1", 100, 100) > 0 &&
          i3_open_window(&wm, 502, "S2", 100, 100) > 0, "i3 scratchpad 2 pencere");
    CHECK(i3_move_to_scratchpad(&wm) == 0 && i3_focused_window(&wm) == 501 &&
          i3_scratchpad_visible(&wm) == 0, "i3 move scratchpad gizli");
    CHECK(i3_scratchpad_show(&wm) == 0 && i3_focused_window(&wm) == 502 &&
          i3_scratchpad_visible(&wm) == 1, "i3 scratchpad show");
    int fl2 = 0;
    i3_window_frame(&wm, 502, &f2, &fl2, 0, 0);
    CHECK(fl2 == 1 && f2.w > 0, "i3 scratchpad floating");
    CHECK(i3_scratchpad_show(&wm) == 0 && i3_scratchpad_visible(&wm) == 0 &&
          i3_focused_window(&wm) == 501, "i3 scratchpad toggle hide");
    CHECK(i3_scratchpad_show(&wm) == 0 && i3_focused_window(&wm) == 502,
          "i3 scratchpad tekrar show");
    CHECK(i3_close_window(&wm, 502) == 0 && i3_close_window(&wm, 501) == 0,
          "i3 scratchpad temizlik");

    /* bos calisma alanlarina reload workspace_layout */
    i3_apply_workspace_layout(&wm, I3_L_TABBED);
    CHECK(wm.cons[wm.workspaces[0]].layout == I3_L_TABBED,
          "i3 apply_workspace_layout bos ws");
    (void)i3_apply_workspace_layout(&wm, I3_L_SPLITH);

    /* 10 calisma alani */
    for (int i = 0; i < I3_MAX_WORKSPACES; i++)
        if (i3_workspace_switch(&wm, i) != 0) { CHECK(0, "i3 ws switch"); break; }
    CHECK(i3_workspace_switch(&wm, 10) == -1, "i3 gecersiz ws");
    CHECK(i3_workspace_switch(&wm, 0) == 0, "i3 ws0 son");

    /* coklu sanal cikis (monitor) */
    struct i3_wm wm2;
    i3_init(&wm2, 1280, 800, I3_BAR_H);
    CHECK(i3_output_count(&wm2) == 1 && i3_output_workspace(&wm2, 0) == 0,
          "coklu cikis baslangic 1");
    CHECK(i3_add_output(&wm2, "charOS-1") == 1 && i3_output_count(&wm2) == 2,
          "coklu cikis ekle");
    struct i3_rect o0, o1;
    CHECK(i3_output_rect(&wm2, 0, &o0) == 0 && i3_output_rect(&wm2, 1, &o1) == 0 &&
          o0.x == 0 && o0.w == 640 && o1.x == 640 && o1.w == 640,
          "coklu cikis yan yana bolunmus");
    CHECK(i3_output_workspace(&wm2, 1) == 1, "ikinci cikis ws2 aktif");
    CHECK(i3_open_window(&wm2, 701, "LEFT", 100, 100) > 0, "cikis0 pencere");
    CHECK(i3_focus_output(&wm2, 1) == 0 && i3_workspace_current(&wm2) == 1,
          "focus output charOS-1");
    CHECK(i3_open_window(&wm2, 702, "RIGHT", 100, 100) > 0, "cikis1 pencere");
    i3_window_frame(&wm2, 701, &f1, 0, 0, 0);
    i3_window_frame(&wm2, 702, &f2, 0, 0, 0);
    CHECK(f1.x == 0 && f1.w == 640 && f2.x == 640 && f2.w == 640,
          "her cikis kendi penceresini tam alanda gosterir");
    CHECK(i3_move_workspace_to_output(&wm2, 0) == 0 &&
          i3_output_workspace(&wm2, 0) == 1 && i3_output_workspace(&wm2, 1) == 0,
          "move workspace to output takas");
    i3_window_frame(&wm2, 701, &f1, 0, 0, 0);
    i3_window_frame(&wm2, 702, &f2, 0, 0, 0);
    CHECK(f2.x == 0 && f1.x == 640, "workspace tasima sonrasi pencereler cikis degistirdi");
    CHECK(i3_add_output(&wm2, "charOS-2") == 2 && i3_output_count(&wm2) == 3,
          "ucuncu sanal cikis");

    if (fails) { printf("SONUC: %d FAIL\n", fails); return 1; }
    printf("SONUC: TUMU PASS\n");
    return 0;
}
