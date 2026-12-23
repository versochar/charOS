/* charOS i3 config + i3-msg komut ayristirici host testi. */
#include <stdio.h>
#include <string.h>
#include "i3_config.h"

static int fails = 0;
#define CHECK(c, msg) do { \
    if (!(c)) { printf("FAIL %s\n", msg); fails++; } \
    else { printf("PASS %s\n", msg); } \
} while (0)

static int cmd_is(const char *s, int type) {
    struct i3_cmd c;
    if (!i3_cmd_parse(s, &c)) return 0;
    return c.type == type;
}
static const char test_inc_text[] =
    "bindsym $mod+y exec wldemo64 --title Included\n"
    "bindsym $mod+Shift+y mark incmark\n";
static const char *test_inc_cb(void *ctx, const char *path, int *out_len) {
    (void)ctx;
    if (!path || strcmp(path, "extra.conf") != 0) return 0;
    *out_len = (int)strlen(test_inc_text);
    return test_inc_text;
}

int main(void) {
    struct i3_config cfg;
    int n = i3_config_parse(&cfg, i3_config_default_text(), -1);
    CHECK(n > 40, "varsayilan config bindsym sayisi");
    CHECK(cfg.errors == 0, "varsayilan config hatasiz");
    CHECK(cfg.bar_position == 0, "bar varsayilan altta");
    CHECK(cfg.gaps_inner == 0 && cfg.gaps_outer == 0, "gaps varsayilan 0");
    CHECK(cfg.workspace_layout == I3_L_SPLITH, "workspace_layout varsayilan splith");

    const struct i3_binding *b;
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER, '\n');
    CHECK(b && b->cmd.type == I3_CMD_EXEC && strcmp(b->cmd.text, "wlterm64") == 0,
          "Super+Return -> exec wlterm64");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER | I3_MOD_SHIFT, 'Q');
    CHECK(b && b->cmd.type == I3_CMD_KILL, "Super+Shift+q -> kill (buyuk harf normalize)");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER | I3_MOD_SHIFT, '!');
    CHECK(b && b->cmd.type == I3_CMD_MOVE_WORKSPACE && b->cmd.arg == 0,
          "Super+Shift+1 -> move workspace 1");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER, '2');
    CHECK(b && b->cmd.type == I3_CMD_WORKSPACE && b->cmd.arg == 1,
          "Super+2 -> workspace 2");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER, '0');
    CHECK(b && b->cmd.type == I3_CMD_WORKSPACE && b->cmd.arg == 9,
          "Super+0 -> workspace 10");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER | I3_MOD_SHIFT, ' ');
    CHECK(b && b->cmd.type == I3_CMD_FLOATING && b->cmd.arg == 0,
          "Super+Shift+space -> floating toggle");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER, 'r');
    CHECK(b && b->cmd.type == I3_CMD_MODE && b->cmd.arg == 1,
          "Super+r -> resize modu");
    b = i3_config_find(&cfg, 1, 0, I3_KEY_RIGHT);
    CHECK(b && b->cmd.type == I3_CMD_RESIZE && b->cmd.arg == I3_RIGHT && b->cmd.arg2 == 4,
          "resize modu Right -> grow width 4");
    b = i3_config_find(&cfg, 1, 0, I3_KEY_LEFT);
    CHECK(b && b->cmd.type == I3_CMD_RESIZE && b->cmd.arg == I3_LEFT,
          "resize modu Left -> shrink width");
    b = i3_config_find(&cfg, 1, 0, '\n');
    CHECK(b && b->cmd.type == I3_CMD_MODE && b->cmd.arg == 0,
          "resize modu Return -> default");

    /* ozel config: set $mod, bar top, gaps, workspace_layout, yorum, exec */
    const char *custom =
        "# ozel\n"
        "set $mod Mod4\n"
        "set $term wldemo64\n"
        "gaps inner 7\n"
        "gaps outer 3\n"
        "workspace_layout tabbed\n"
        "virtual_outputs 2\n"
        "bar {\n"
        "  position top\n"
        "  colors {\n"
        "    background #000000\n"
        "  }\n"
        "}\n"
        "bindsym $mod+x exec --no-startup-id $term\n"
        "bindsym $mod+Shift+space floating enable\n"
        "bindsym $mod+Control+l focus right\n"
        "mode \"resize\" {\n"
        "  bindsym Return mode \"default\"\n"
        "}\n";
    int cn = i3_config_parse(&cfg, custom, (int)strlen(custom));
    CHECK(cn == 4 && cfg.errors == 0, "ozel config 4 binding");
    CHECK(cfg.bar_position == 1, "bar position top");
    CHECK(cfg.gaps_inner == 7 && cfg.gaps_outer == 3, "gaps inner/outer");
    CHECK(cfg.workspace_layout == I3_L_TABBED, "workspace_layout tabbed");
    CHECK(cfg.virtual_outputs == 2, "virtual_outputs 2");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER, 'x');
    CHECK(b && b->cmd.type == I3_CMD_EXEC && strcmp(b->cmd.text, "wldemo64") == 0,
          "$term degiskeni exec'e genisletildi");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER | I3_MOD_SHIFT, ' ');
    CHECK(b && b->cmd.type == I3_CMD_FLOATING && b->cmd.arg == 1,
          "floating enable ayristirildi");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER | I3_MOD_CTRL, 'l');
    CHECK(b && b->cmd.type == I3_CMD_FOCUS_DIR && b->cmd.arg == I3_RIGHT,
          "Control modifier");
    b = i3_config_find(&cfg, 1, 0, '\n');
    CHECK(b && b->cmd.type == I3_CMD_MODE && b->cmd.arg == 0,
          "ozel resize modu Return");

    /* i3-msg komut ayristirma */
    struct i3_cmd c;
    CHECK(cmd_is("workspace 2", I3_CMD_WORKSPACE) &&
          i3_cmd_parse("workspace 2", &c) && c.arg == 1, "cmd workspace 2");
    CHECK(cmd_is("workspace number 10", I3_CMD_WORKSPACE) &&
          i3_cmd_parse("workspace number 10", &c) && c.arg == 9, "cmd workspace number 10");
    CHECK(cmd_is("move container to workspace 3", I3_CMD_MOVE_WORKSPACE) &&
          i3_cmd_parse("move container to workspace 3", &c) && c.arg == 2,
          "cmd move container to workspace 3");
    CHECK(cmd_is("move to workspace 1", I3_CMD_MOVE_WORKSPACE) &&
          i3_cmd_parse("move to workspace 1", &c) && c.arg == 0,
          "cmd move to workspace 1");
    CHECK(cmd_is("split v", I3_CMD_SPLIT) &&
          i3_cmd_parse("split v", &c) && c.arg == I3_L_SPLITV, "cmd split v");
    CHECK(cmd_is("split horizontal", I3_CMD_SPLIT) &&
          i3_cmd_parse("split horizontal", &c) && c.arg == I3_L_SPLITH, "cmd split horizontal");
    CHECK(cmd_is("layout toggle split", I3_CMD_LAYOUT) &&
          i3_cmd_parse("layout toggle split", &c) && c.arg == -1, "cmd layout toggle split");
    CHECK(cmd_is("layout tabbed", I3_CMD_LAYOUT) &&
          i3_cmd_parse("layout tabbed", &c) && c.arg == I3_L_TABBED, "cmd layout tabbed");
    CHECK(cmd_is("floating enable", I3_CMD_FLOATING) &&
          i3_cmd_parse("floating enable", &c) && c.arg == 1, "cmd floating enable");
    CHECK(cmd_is("floating disable", I3_CMD_FLOATING) &&
          i3_cmd_parse("floating disable", &c) && c.arg == 2, "cmd floating disable");
    CHECK(cmd_is("fullscreen toggle", I3_CMD_FULLSCREEN), "cmd fullscreen toggle");
    CHECK(cmd_is("focus mode_toggle", I3_CMD_FOCUS_MODE), "cmd focus mode_toggle");
    CHECK(cmd_is("focus parent", I3_CMD_FOCUS_PARENT), "cmd focus parent");
    CHECK(cmd_is("focus left", I3_CMD_FOCUS_DIR) &&
          i3_cmd_parse("focus left", &c) && c.arg == I3_LEFT, "cmd focus left");
    CHECK(cmd_is("move right", I3_CMD_MOVE_DIR) &&
          i3_cmd_parse("move right", &c) && c.arg == I3_RIGHT, "cmd move right");
    CHECK(cmd_is("resize grow width 12 px", I3_CMD_RESIZE) &&
          i3_cmd_parse("resize grow width 12 px", &c) &&
          c.arg == I3_RIGHT && c.arg2 == 12, "cmd resize grow width 12 px");
    CHECK(cmd_is("resize shrink height 8", I3_CMD_RESIZE) &&
          i3_cmd_parse("resize shrink height 8", &c) &&
          c.arg == I3_DOWN && c.arg2 == 8, "cmd resize shrink height 8");
    CHECK(cmd_is("kill", I3_CMD_KILL), "cmd kill");
    CHECK(cmd_is("reload", I3_CMD_RELOAD), "cmd reload");
    CHECK(cmd_is("restart", I3_CMD_RESTART), "cmd restart");
    CHECK(cmd_is("mode \"resize\"", I3_CMD_MODE) &&
          i3_cmd_parse("mode \"resize\"", &c) && c.arg == 1, "cmd mode resize");
    CHECK(cmd_is("mode default", I3_CMD_MODE) &&
          i3_cmd_parse("mode default", &c) && c.arg == 0, "cmd mode default");
    CHECK(cmd_is("gaps inner 6", I3_CMD_GAPS) &&
          i3_cmd_parse("gaps inner 6", &c) && c.arg == 0 && c.arg2 == 6, "cmd gaps inner 6");
    CHECK(cmd_is("-t get_version", I3_CMD_GET_VERSION), "cmd -t get_version");
    CHECK(cmd_is("get_workspaces", I3_CMD_GET_WORKSPACES), "cmd get_workspaces");
    CHECK(cmd_is("get_tree", I3_CMD_GET_TREE), "cmd get_tree");
    CHECK(!i3_cmd_parse("bilinmeyen komut", &c), "bilinmeyen komut reddedilir");
    CHECK(!i3_cmd_parse("workspace 11", &c), "gecersiz workspace reddedilir");

    /* yeni komutlar: mark/unmark/scratchpad/subscribe/get_* */
    CHECK(cmd_is("mark alpha", I3_CMD_MARK) && i3_cmd_parse("mark alpha", &c) &&
          strcmp(c.text, "alpha") == 0, "cmd mark alpha");
    CHECK(cmd_is("unmark alpha", I3_CMD_UNMARK), "cmd unmark alpha");
    CHECK(cmd_is("scratchpad show", I3_CMD_SCRATCHPAD), "cmd scratchpad show");
    CHECK(cmd_is("move scratchpad", I3_CMD_MOVE_SCRATCHPAD), "cmd move scratchpad");
    CHECK(cmd_is("move container to scratchpad", I3_CMD_MOVE_SCRATCHPAD),
          "cmd move container to scratchpad");
    CHECK(cmd_is("focus mark alpha", I3_CMD_FOCUS_MARK), "cmd focus mark");
    CHECK(cmd_is("subscribe workspace window mode", I3_CMD_SUBSCRIBE) &&
          i3_cmd_parse("subscribe workspace window mode", &c) &&
          (c.arg & I3_EVT_WORKSPACE) && (c.arg & I3_EVT_WINDOW) &&
          (c.arg & I3_EVT_MODE), "cmd subscribe mask");
    CHECK(cmd_is("-t subscribe workspace window", I3_CMD_SUBSCRIBE),
          "cmd -t subscribe");
    CHECK(cmd_is("-t get_marks", I3_CMD_GET_MARKS), "cmd -t get_marks");
    CHECK(cmd_is("-t get_outputs", I3_CMD_GET_OUTPUTS), "cmd -t get_outputs");
    CHECK(cmd_is("-t get_config", I3_CMD_GET_CONFIG), "cmd -t get_config");
    CHECK(cmd_is("-t get_binding_state", I3_CMD_GET_BINDING_STATE),
          "cmd -t get_binding_state");
    CHECK(cmd_is("-t get_bar_config", I3_CMD_GET_BAR_CONFIG),
          "cmd -t get_bar_config");
    CHECK(cmd_is("create_output charOS-1", I3_CMD_CREATE_OUTPUT) &&
          i3_cmd_parse("create_output charOS-1", &c) &&
          strcmp(c.text, "charOS-1") == 0, "cmd create_output");
    CHECK(cmd_is("focus output charOS-1", I3_CMD_FOCUS_OUTPUT) &&
          i3_cmd_parse("focus output charOS-1", &c) &&
          strcmp(c.text, "charOS-1") == 0, "cmd focus output");
    CHECK(cmd_is("move workspace to output charOS-1", I3_CMD_MOVE_WORKSPACE_TO_OUTPUT) &&
          i3_cmd_parse("move workspace to output charOS-1", &c) &&
          strcmp(c.text, "charOS-1") == 0, "cmd move workspace to output");

    /* criteria on eki + for_window/assign + renkler + font + exec + include */
    CHECK(i3_cmd_parse("[class=\"Demo\" title=\"^DEMO A$\"] floating enable", &c) &&
          c.has_crit && c.crit.has_class && c.crit.has_title &&
          strcmp(c.crit.class_name, "Demo") == 0 &&
          c.type == I3_CMD_FLOATING, "criteria + komut");
    struct i3_wm wm;
    i3_init(&wm, 1024, 768, I3_BAR_H);
    int w1 = i3_open_window(&wm, 1, "Demo App", 100, 100);
    CHECK(w1 > 0 && i3_set_mark(&wm, 1, "alpha") == 0, "criteria wm hazir");
    CHECK(i3_cmd_parse("[class=\"Demo\"] floating enable", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "criteria class substring");
    CHECK(i3_cmd_parse("[title=\"^Demo App$\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "criteria title anchored");
    CHECK(i3_cmd_parse("[con_mark=\"alpha\"] focus", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "criteria con_mark");
    CHECK(i3_cmd_parse("[class=\"Other\"] kill", &c) &&
          !i3_criteria_match(&c.crit, &wm, 1), "criteria uyusmazlik");
    CHECK(i3_cmd_parse("[id=1 workspace=\"1\"] focus", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "criteria id + workspace");
    CHECK(i3_cmd_parse("[class=\"^Demo [A-Z][a-z]+$\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex class/range/plus/anchors");
    CHECK(i3_cmd_parse("[class=\"Other|Demo App\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex alternation");
    CHECK(i3_cmd_parse("[class=\"D.mo\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex dot");
    CHECK(i3_cmd_parse("[class=\"[Dd]emo\\\\s+App\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex class + \\s");
    CHECK(i3_cmd_parse("[class=\"^Other$\"] kill", &c) &&
          !i3_criteria_match(&c.crit, &wm, 1), "regex anchored mismatch");
    CHECK(i3_cmd_parse("[class=\"^(Demo) (App)$\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex gruplama");
    int w2 = i3_open_window(&wm, 2, "Echo Echo", 100, 100);
    CHECK(w2 > 0 && i3_cmd_parse("[class=\"^(\\\\w+) \\\\1$\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 2), "regex geri referans eslesme");
    CHECK(i3_cmd_parse("[class=\"^(\\\\w+) \\\\1$\"] kill", &c) &&
          !i3_criteria_match(&c.crit, &wm, 1), "regex geri referans uyusmazlik");
    CHECK(i3_cmd_parse("[class=\"Demo(?= App)\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex lookahead");
    CHECK(i3_cmd_parse("[class=\"Demo(?! App)\"] kill", &c) &&
          !i3_criteria_match(&c.crit, &wm, 1), "regex negatif lookahead");
    CHECK(i3_cmd_parse("[class=\"(?<=Demo) App\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex lookbehind");
    CHECK(i3_cmd_parse("[class=\"(?<!Other) App\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex negatif lookbehind");
    CHECK(i3_cmd_parse("[class=\"^Demo [A-Za-z]{3}$\"] kill", &c) &&
          i3_criteria_match(&c.crit, &wm, 1), "regex {m,n} niceleyici");
    CHECK(i3_cmd_parse("[class=\"^Demo\\\\s\\\\sApp$\"] kill", &c) &&
          !i3_criteria_match(&c.crit, &wm, 1), "regex \\s nicelik uyusmazlik");

    const char *rich =
        "set $mod Mod4\n"
        "font pango:monospace 14\n"
        "exec --no-startup-id wlterm64 -c \"echo hi\"\n"
        "client.focused #4c7899 #285577 #ffffff #2e9ef4\n"
        "client.unfocused #333333 #222222 #888888 #292d2e\n"
        "client.background #000000\n"
        "bar {\n"
        "  position top\n"
        "  font pango:monospace 14\n"
        "  status_command i3status\n"
        "  colors {\n"
        "    background #101010\n"
        "    statusline #eeeeee\n"
        "    focused_workspace #4c7899 #ffffff\n"
        "    inactive_workspace #202020 #777777\n"
        "  }\n"
        "}\n"
        "for_window [class=\"Demo\"] floating enable\n"
        "assign [class=\"Demo\"] workspace 3\n"
        "include extra.conf\n"
        "bindsym $mod+Shift+minus move scratchpad\n"
        "bindsym $mod+minus scratchpad show\n";
    int rn = i3_config_parse_ex(&cfg, rich, (int)strlen(rich), test_inc_cb, 0);
    CHECK(rn == 4 && cfg.errors == 0 && cfg.include_files == 1,
          "zengin config + include");
    CHECK(cfg.nrules == 1 && cfg.nassigns == 1 &&
          cfg.assigns[0].workspace == 2, "for_window + assign parse");
    CHECK(cfg.font_size == 14 && strstr(cfg.font_name, "monospace") != 0,
          "font parse");
    CHECK(cfg.nstartup_exec == 1 &&
          strstr(cfg.startup_exec[0], "wlterm64 -c") != 0,
          "baslangic exec parse");
    CHECK(cfg.col_focus_bg == 0x285577 && cfg.col_unfocus_bg == 0x222222 &&
          cfg.col_client_bg == 0x000000, "client renkleri parse");
    CHECK(cfg.bar_position == 1 && cfg.col_bar_bg == 0x101010 &&
          cfg.col_bar_focus_bg == 0x4c7899 && cfg.col_bar_inactive_fg == 0x777777,
          "bar renkleri parse");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER, 'y');
    CHECK(b && b->cmd.type == I3_CMD_EXEC &&
          strstr(b->cmd.text, "wldemo64 --title Included") != 0,
          "include bindingsym yuklendi");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER, '-');
    CHECK(b && b->cmd.type == I3_CMD_SCRATCHPAD, "Super+minus scratchpad show");
    b = i3_config_find(&cfg, 0, I3_MOD_SUPER | I3_MOD_SHIFT, '_');
    CHECK(b && b->cmd.type == I3_CMD_MOVE_SCRATCHPAD,
          "Super+Shift+minus move scratchpad");
    /* uzun komut (31 karakterden fazla) */
    const char *longcmd =
        "exec --no-startup-id wlterm64 -c \"echo bu-cok-uzun-bir-komut-satiri\"";
    CHECK(i3_cmd_parse(longcmd, &c) && c.type == I3_CMD_EXEC &&
          strlen(c.text) > 31 && strstr(c.text, "bu-cok-uzun") != 0,
          "31+ karakter exec komutu");

    if (fails) { printf("SONUC: %d FAIL\n", fails); return 1; }
    printf("SONUC: TUMU PASS\n");
    return 0;
}
