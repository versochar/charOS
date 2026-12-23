/* charOS i3 uyarlamasi: i3 config (bindsym/bar/gaps/mode/renk/font/
 * for_window/assign/include/exec) ve i3-msg komut ayristiricisi. */
#ifndef CHAROS_I3_CONFIG_H
#define CHAROS_I3_CONFIG_H

#include "i3_core.h"

#define I3_CFG_MAX_BINDINGS 96
#define I3_CFG_MAX_CMD      256
#define I3_CFG_MAX_LINE     512
#define I3_CFG_MAX_RULES    16
#define I3_CFG_MAX_ASSIGN   16
#define I3_CFG_MAX_EXEC     8
#define I3_CFG_MAX_INCLUDE  4
#define I3_CFG_CRIT_LEN     32

/* charOS girdi ozel tus kodlari (U_KEY_* ile ayni degerler) */
#define I3_KEY_LEFT    0x100u
#define I3_KEY_RIGHT   0x101u
#define I3_KEY_UP      0x102u
#define I3_KEY_DOWN    0x103u
#define I3_KEY_HOME    0x104u
#define I3_KEY_END     0x105u
#define I3_KEY_PGUP    0x106u
#define I3_KEY_PGDN    0x107u
#define I3_KEY_DELETE  0x108u

/* modifier bitleri (U_MOD_* ile ayni) */
#define I3_MOD_SHIFT   1u
#define I3_MOD_CTRL    2u
#define I3_MOD_ALT     4u
#define I3_MOD_CAPS    8u
#define I3_MOD_SUPER   16u

enum i3_cmd_type {
    I3_CMD_NONE = 0,
    I3_CMD_EXEC,
    I3_CMD_KILL,
    I3_CMD_FULLSCREEN,       /* arg: 0 toggle, 1 enable, 2 disable */
    I3_CMD_FLOATING,         /* arg: 0 toggle, 1 enable, 2 disable */
    I3_CMD_FOCUS_DIR,        /* arg: I3_LEFT/RIGHT/UP/DOWN */
    I3_CMD_FOCUS_PARENT,
    I3_CMD_FOCUS_MODE,
    I3_CMD_FOCUS_MARK,       /* text: mark */
    I3_CMD_FOCUS_MATCH,      /* kriterli odak: [con_mark="x"] focus */
    I3_CMD_MOVE_DIR,         /* arg: I3_LEFT/RIGHT/UP/DOWN */
    I3_CMD_SPLIT,            /* arg: I3_L_SPLITH / I3_L_SPLITV */
    I3_CMD_LAYOUT,           /* arg: I3_L_* veya -1 toggle split */
    I3_CMD_RESIZE,           /* arg: yon, arg2: miktar */
    I3_CMD_WORKSPACE,        /* arg: 0..9 */
    I3_CMD_MOVE_WORKSPACE,   /* arg: 0..9 */
    I3_CMD_RELOAD,
    I3_CMD_RESTART,
    I3_CMD_MODE,             /* arg: 0 default, 1 resize */
    I3_CMD_GAPS,             /* arg: 0 inner, 1 outer; arg2: miktar */
    I3_CMD_MARK,             /* text: mark adi */
    I3_CMD_UNMARK,           /* text: mark adi veya bos (hepsi) */
    I3_CMD_SCRATCHPAD,       /* arg: 0 show, 1 hide? text show */
    I3_CMD_MOVE_SCRATCHPAD,
    I3_CMD_SUBSCRIBE,        /* arg: event bitmask */
    I3_CMD_KEYBOARD_LAYOUT,  /* arg: 0 us, 1 tr */
    I3_CMD_CREATE_OUTPUT,    /* text: cikis adi */
    I3_CMD_FOCUS_OUTPUT,     /* text: cikis adi */
    I3_CMD_MOVE_WORKSPACE_TO_OUTPUT, /* text: cikis adi */
    I3_CMD_GET_VERSION,
    I3_CMD_GET_WORKSPACES,
    I3_CMD_GET_TREE,
    I3_CMD_GET_FOCUSED,
    I3_CMD_GET_MARKS,
    I3_CMD_GET_OUTPUTS,
    I3_CMD_GET_CONFIG,
    I3_CMD_GET_BINDING_STATE,
    I3_CMD_GET_BAR_CONFIG
};

/* i3 event abonelik bitleri */
#define I3_EVT_WORKSPACE 1u
#define I3_EVT_OUTPUT    2u
#define I3_EVT_MODE      4u
#define I3_EVT_WINDOW    8u
#define I3_EVT_BINDING   16u
#define I3_EVT_SHUTDOWN  32u
#define I3_EVT_TICK      64u

struct i3_criteria {
    char title[I3_CFG_CRIT_LEN];
    char class_name[I3_CFG_CRIT_LEN];
    char mark[I3_MARK_MAX];
    unsigned char has_title;
    unsigned char has_class;
    unsigned char has_mark;
    unsigned char has_floating;
    unsigned char floating;
    unsigned char has_fullscreen;
    unsigned char fullscreen;
    unsigned char has_id;
    unsigned char has_workspace;
    int id;
    int workspace;
};

struct i3_cmd {
    int type;
    int arg;
    int arg2;
    int has_crit;
    struct i3_criteria crit;
    char text[I3_CFG_MAX_CMD];
};

struct i3_binding {
    int used;
    int mode;                /* 0 normal, 1 resize */
    unsigned int mods;
    unsigned int key;
    struct i3_cmd cmd;
};

struct i3_rule {
    int used;
    struct i3_criteria crit;
    struct i3_cmd cmd;
};

struct i3_assignment {
    int used;
    struct i3_criteria crit;
    int workspace;
};

#define I3_COL_UNSET 0xFFFFFFFFu

struct i3_config {
    struct i3_binding bindings[I3_CFG_MAX_BINDINGS];
    int nbindings;
    int bar_position;        /* 0 alt, 1 ust */
    int gaps_inner;
    int gaps_outer;
    int workspace_layout;    /* I3_L_* */
    int keyboard_layout;     /* 0 us, 1 tr */
    int virtual_outputs;     /* 1..4 sanal monitor */
    int errors;
    int lines;
    int include_files;

    struct i3_rule rules[I3_CFG_MAX_RULES];
    int nrules;
    struct i3_assignment assigns[I3_CFG_MAX_ASSIGN];
    int nassigns;
    char startup_exec[I3_CFG_MAX_EXEC][I3_CFG_MAX_CMD];
    int nstartup_exec;

    unsigned int col_focus_border, col_focus_bg, col_focus_text, col_focus_ind;
    unsigned int col_focus_in_border, col_focus_in_bg, col_focus_in_text, col_focus_in_ind;
    unsigned int col_unfocus_border, col_unfocus_bg, col_unfocus_text, col_unfocus_ind;
    unsigned int col_urgent_border, col_urgent_bg, col_urgent_text, col_urgent_ind;
    unsigned int col_client_bg;
    unsigned int col_bar_bg, col_bar_status, col_bar_sep;
    unsigned int col_bar_focus_bg, col_bar_focus_fg;
    unsigned int col_bar_active_bg, col_bar_active_fg;
    unsigned int col_bar_inactive_bg, col_bar_inactive_fg;
    unsigned int col_bar_urgent_bg, col_bar_urgent_fg;
    unsigned int col_bar_binding_bg, col_bar_binding_fg;
    int font_size;
    char font_name[32];
    char status_command[64];
    char bar_font[32];
};

/* include dosyasini okuyup kalici tampon donduren callback (len cikis). */
typedef const char *(*i3_config_include_fn)(void *ctx, const char *path, int *out_len);

void i3_config_defaults(struct i3_config *cfg);
int i3_config_parse(struct i3_config *cfg, const char *text, int len);
int i3_config_parse_ex(struct i3_config *cfg, const char *text, int len,
                       i3_config_include_fn inc, void *ctx);
const char *i3_config_default_text(void);
const struct i3_binding *i3_config_find(const struct i3_config *cfg, int mode,
                                        unsigned int mods, unsigned int key);
int i3_cmd_parse(const char *text, struct i3_cmd *out);
const char *i3_cmd_name(int type);
int i3_criteria_match(const struct i3_criteria *crit, const struct i3_wm *wm,
                      int win_id);
unsigned int i3_event_mask_from_text(const char *text);

#endif /* CHAROS_I3_CONFIG_H */
