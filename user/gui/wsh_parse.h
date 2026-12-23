#ifndef WSH_PARSE_H
#define WSH_PARSE_H

/* wsh64 kabuk sozdizimi modeli. Host'ta test edilebilir, syscall icermez. */
#define WSH_MAX_PIPELINES 8
#define WSH_MAX_STAGES    8
#define WSH_MAX_WORDS     16
#define WSH_WORD_MAX      64
#define WSH_PATH_MAX      80
#define WSH_SUBST_MAX     16
#define WSH_SUBST_LEN     128
#define WSH_SUBSHELL_LEN  240

enum wsh_cont {
    WSH_CONT_END = 0,
    WSH_CONT_SEQ = 1,
    WSH_CONT_AND = 2,
    WSH_CONT_OR  = 3
};

/* expand_mask biti: ilgili konumdaki '$' genisletilir ($NAME / $?).
 * glob_mask biti: ilgili konumdaki '*' veya '?' tirnaklanmamis glob karakteri.
 * split_mask biti: tirnaksiz genisletmenin basladigi bayt (alan bolme icin).
 * Komut ikamesi 0x01+indeks, aritmetik 0x02+indeks, parametre 0x03+indeks
 * ciftleriyle isaretlenir; bu konumlarda expand/glob maskeleri 0 kalir.
 * Literal 0x01/0x02/0x03 girdi 0x01,0xFF/0xFE/0xFD ciftleriyle kacislanir. */
struct wsh_word {
    char text[WSH_WORD_MAX];
    unsigned long long expand_mask;
    unsigned long long glob_mask;
    unsigned long long split_mask;
};

struct wsh_path {
    char text[WSH_PATH_MAX];
    unsigned long long expand_mask[2];
    unsigned long long glob_mask[2];
};

struct wsh_stage {
    struct wsh_word words[WSH_MAX_WORDS];
    int nwords;
    struct wsh_path in_path;
    struct wsh_path out_path;
    unsigned char has_in, has_out, append;
    unsigned char is_subshell;
    char subshell_cmd[WSH_SUBSHELL_LEN];
};

struct wsh_pipeline {
    struct wsh_stage stages[WSH_MAX_STAGES];
    int nstages;
    unsigned char background;
    unsigned char cont;
};

struct wsh_program {
    struct wsh_pipeline pipelines[WSH_MAX_PIPELINES];
    int npipelines;
    int error_pos;
    char subst_pool[WSH_SUBST_MAX][WSH_SUBST_LEN];
    int subst_count;
    char arith_pool[WSH_SUBST_MAX][WSH_SUBST_LEN];
    int arith_count;
    char param_pool[WSH_SUBST_MAX][WSH_SUBST_LEN];
    int param_count;
};

/* 0 = basarili; <0 = hata (sozdizimi/overflow/arguman). */
int wsh_parse(const char *line, struct wsh_program *out);

#endif
