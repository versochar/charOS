/* charOS 64-bit harici kabuk (wsh64): gercek boru/yonlendirme, degisken,
 * glob, builtin'ler, harici cocuk surec stdio'su ve temel is kontrolu. */
#include "user64/charos64.h"
#include "wsh_parse.h"

#define ENV_MAX   16
#define ENV_NAME  24
#define ENV_VAL   64
#define ARG_MAX   32
#define ARG_LEN   128
#define JOB_MAX   8
#define GLOB_DEPTH_MAX 8
#define GLOB_MATCH_MAX 32

static struct wsh_program *g_prog;
static char g_env_name[ENV_MAX][ENV_NAME];
static char g_env_val[ENV_MAX][ENV_VAL];
static int g_last_status;
static int g_exit_requested;
static int g_exit_code;
static int g_child_pgid;
static int g_interactive;
static int g_shell_pgrp;
static volatile int g_sigint;

struct wsh_job {
    int used;
    long pid;
    int pgid;
    int state;   /* 0 running, 1 stopped, 2 done */
    int status;
    int stop_reported;
    char cmd[64];
};
static struct wsh_job g_jobs[JOB_MAX];

static void on_sigint(int sig) {
    (void)sig;
    g_sigint = 1;
}
static int join_argv(int argc, char **argv, char *line, int cap);
static int subst_run(int idx, char *out, int cap);
static int run_line(const char *line);

static int eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static void out_s(const char *s) { if (s) (void)u_write(s, u_strlen(s)); }
static void out_nl(void) { out_s("\n"); }
static void out_c(char c) { (void)u_write(&c, 1); }
static void out_dec(long v) {
    char b[24]; int n = 0;
    unsigned long x = (unsigned long)(v < 0 ? -v : v);
    if (v < 0) out_c('-');
    if (x == 0) { out_c('0'); return; }
    while (x && n < 23) { b[n++] = (char)('0' + (x % 10)); x /= 10; }
    while (n > 0) out_c(b[--n]);
}
static void err_s(const char *s) { if (s) (void)u_write_fd(2, s, u_strlen(s)); }
static void err_nl(void) { err_s("\n"); }
static void err_cmd(const char *cmd, const char *msg) {
    err_s("wsh64: "); err_s(cmd); err_s(": "); err_s(msg); err_nl();
}
static int copy_str(char *dst, int cap, const char *src) {
    int i = 0;
    if (!dst || cap <= 0) return -1;
    if (src) while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
    return 0;
}
static int app_str(char *dst, int *len, int cap, const char *src) {
    if (!src) return 0;
    for (int i = 0; src[i]; i++) {
        if (*len >= cap - 1) return -1;
        dst[(*len)++] = src[i];
    }
    dst[*len] = 0;
    return 0;
}
static long parse_long(const char *s) {
    long v = 0; int neg = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}

/* ---- ortam degiskenleri ---- */
static int is_alpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
static int is_alnum(char c) { return is_alpha(c) || (c >= '0' && c <= '9'); }
static int valid_name(const char *s) {
    if (!s || !is_alpha(s[0])) return 0;
    for (int i = 1; s[i]; i++) if (!is_alnum(s[i])) return 0;
    return 1;
}
static int env_find(const char *name) {
    for (int i = 0; i < ENV_MAX; i++) {
        if (g_env_name[i][0] && eq(g_env_name[i], name)) return i;
    }
    return -1;
}
static void env_set(const char *name, const char *val) {
    if (!valid_name(name)) return;
    int idx = env_find(name);
    if (idx < 0) {
        for (int i = 0; i < ENV_MAX; i++) if (!g_env_name[i][0]) { idx = i; break; }
    }
    if (idx < 0) return;
    copy_str(g_env_name[idx], ENV_NAME, name);
    copy_str(g_env_val[idx], ENV_VAL, val ? val : "");
}
static const char *env_get(const char *name) {
    int idx = env_find(name);
    return idx >= 0 ? g_env_val[idx] : "";
}
static int split_assign(const char *s, char name[ENV_NAME], const char **val) {
    int i = 0;
    while (s[i] && s[i] != '=') i++;
    if (s[i] != '=' || i == 0 || i >= ENV_NAME) return 0;
    for (int j = 0; j < i; j++) name[j] = s[j];
    name[i] = 0;
    if (!valid_name(name)) return 0;
    *val = s + i + 1;
    return 1;
}

/* ---- genisletme ---- */
static int mask_bit(const unsigned long long *m, int i) {
    return (int)((m[i >> 6] >> (i & 63)) & 1ULL);
}
static int app_char(char *out, int *o, int cap, char c) {
    if (*o >= cap - 1) return -1;
    out[(*o)++] = c; out[*o] = 0;
    return 0;
}
static int app_char_g(char *out, int *o, int cap, char c,
                      unsigned char *gm, unsigned char gbit,
                      unsigned char *sm, unsigned char sbit) {
    if (*o >= cap - 1) return -1;
    out[*o] = c;
    if (gm) gm[*o] = gbit;
    if (sm) sm[*o] = sbit;
    (*o)++;
    out[*o] = 0;
    return 0;
}
static int app_str_g(char *out, int *o, int cap, const char *src,
                     unsigned char *gm, unsigned char gbit,
                     unsigned char *sm, unsigned char sbit) {
    if (!src) return 0;
    for (int i = 0; src[i]; i++)
        if (app_char_g(out, o, cap, src[i], gm, gbit, sm, sbit) < 0) return -1;
    return 0;
}
static int app_num_g(char *out, int *o, int cap, long v,
                     unsigned char *gm, unsigned char *sm, unsigned char sbit) {
    char b[24]; int n = 0;
    unsigned long x = (unsigned long)(v < 0 ? -v : v);
    if (v < 0) { if (app_char_g(out, o, cap, '-', gm, 0, sm, sbit) < 0) return -1; }
    if (x == 0) return app_char_g(out, o, cap, '0', gm, 0, sm, sbit);
    while (x && n < 23) { b[n++] = (char)('0' + (x % 10)); x /= 10; }
    while (n > 0) if (app_char_g(out, o, cap, b[--n], gm, 0, sm, sbit) < 0) return -1;
    return 0;
}

/* ---- aritmetik $(( ... )) ---- */
struct ar_state { const char *s; int i; int err; };
static void ar_ws(struct ar_state *st) {
    while (st->s[st->i] == ' ' || st->s[st->i] == '\t' || st->s[st->i] == '\n') st->i++;
}
static long long ar_expr(struct ar_state *st);
static long long ar_factor(struct ar_state *st) {
    ar_ws(st);
    char c = st->s[st->i];
    if (c == '(') {
        st->i++;
        long long v = ar_expr(st);
        ar_ws(st);
        if (st->s[st->i] != ')') { st->err = 1; return 0; }
        st->i++;
        return v;
    }
    if (c == '+') { st->i++; return ar_factor(st); }
    if (c == '-') { st->i++; return -ar_factor(st); }
    if (c == '$' && st->s[st->i + 1] == '?') {
        st->i += 2;
        return (long long)g_last_status;
    }
    if (c == '$' || is_alpha(c)) {
        char nm[ENV_NAME]; int n = 0;
        if (c == '$') st->i++;
        while (is_alnum(st->s[st->i]) && n < ENV_NAME - 1) nm[n++] = st->s[st->i++];
        nm[n] = 0;
        if (!n || !is_alpha(nm[0])) { st->err = 1; return 0; }
        return (long long)parse_long(env_get(nm));
    }
    if (c >= '0' && c <= '9') {
        long long v = 0;
        while (st->s[st->i] >= '0' && st->s[st->i] <= '9') {
            v = v * 10 + (st->s[st->i] - '0');
            st->i++;
        }
        return v;
    }
    st->err = 1;
    return 0;
}
static long long ar_term(struct ar_state *st) {
    long long v = ar_factor(st);
    for (;;) {
        ar_ws(st);
        char op = st->s[st->i];
        if (op != '*' && op != '/' && op != '%') return v;
        st->i++;
        long long r = ar_factor(st);
        if (op == '*') v = v * r;
        else if (r == 0) { st->err = 1; return 0; }
        else if (op == '/') v = v / r;
        else v = v % r;
    }
}
static long long ar_expr(struct ar_state *st) {
    long long v = ar_term(st);
    for (;;) {
        ar_ws(st);
        char op = st->s[st->i];
        if (op != '+' && op != '-') return v;
        st->i++;
        long long r = ar_term(st);
        if (op == '+') v = v + r; else v = v - r;
    }
}
static int arith_eval(const char *raw, long *out) {
    struct ar_state st; st.s = raw ? raw : ""; st.i = 0; st.err = 0;
    long long v = ar_expr(&st);
    ar_ws(&st);
    if (st.err || st.s[st.i] != 0) return -1;
    *out = (long)v;
    return 0;
}

/* ---- parametre genisletme ${...} ---- */
static int param_word_expand(const char *w, char *out, int cap, int depth);
static int param_eval(const char *raw, char *out, int cap, int depth);
static int p_app_str(char *out, int *o, int cap, const char *src) {
    if (!src) return 0;
    for (int i = 0; src[i]; i++) if (app_char(out, o, cap, src[i]) < 0) return -1;
    return 0;
}
static int param_word_expand(const char *w, char *out, int cap, int depth) {
    if (depth > 4) return -1;
    int o = 0; out[0] = 0;
    for (int i = 0; w && w[i]; ) {
        if (w[i] == '\\' && w[i + 1]) {
            if (app_char(out, &o, cap, w[i + 1]) < 0) return -1;
            i += 2; continue;
        }
        if (w[i] == '$') {
            if (w[i + 1] == '{') {
                int j = i + 2, dep = 1;
                while (w[j] && dep > 0) {
                    if (w[j] == '\\' && w[j + 1]) { j += 2; continue; }
                    if (w[j] == '$' && w[j + 1] == '{') { dep++; j += 2; continue; }
                    if (w[j] == '}') { dep--; if (dep == 0) break; }
                    j++;
                }
                if (!w[j] || dep != 0) return -1;
                char sub[WSH_SUBST_LEN]; int sl = j - (i + 2);
                if (sl < 0 || sl >= (int)sizeof(sub)) return -1;
                for (int k = 0; k < sl; k++) sub[k] = w[i + 2 + k];
                sub[sl] = 0;
                char ex[WSH_WORD_MAX * 2];
                if (param_eval(sub, ex, sizeof(ex), depth + 1) < 0) return -1;
                if (p_app_str(out, &o, cap, ex) < 0) return -1;
                i = j + 1; continue;
            }
            if (w[i + 1] == '?') {
                char num[24]; int nn = 0; int v = g_last_status;
                unsigned uv = (unsigned)(v < 0 ? -v : v);
                if (v < 0) num[nn++] = '-';
                if (uv == 0) num[nn++] = '0';
                while (uv && nn < 23) { num[nn++] = (char)('0' + (uv % 10)); uv /= 10; }
                char rev[24]; int rn = 0;
                int start = (num[0] == '-') ? 1 : 0;
                rev[rn++] = 0;
                /* basit basamak ters cevirme */
                char fin[24]; int fn = 0;
                if (v < 0) fin[fn++] = '-';
                for (int k = nn - 1; k >= start; k--) fin[fn++] = num[k];
                fin[fn] = 0;
                (void)rev;
                if (p_app_str(out, &o, cap, fin) < 0) return -1;
                i += 2; continue;
            }
            if (is_alpha(w[i + 1])) {
                int j = i + 1; char nm[ENV_NAME]; int n = 0;
                while (is_alnum(w[j]) && n < ENV_NAME - 1) nm[n++] = w[j++];
                nm[n] = 0;
                if (p_app_str(out, &o, cap, env_get(nm)) < 0) return -1;
                i = j; continue;
            }
        }
        if (app_char(out, &o, cap, w[i]) < 0) return -1;
        i++;
    }
    return 0;
}
static int param_eval(const char *raw, char *out, int cap, int depth) {
    if (!raw || !raw[0] || depth > 4) return -1;
    int len_only = 0, pos = 0;
    if (raw[pos] == '#') { len_only = 1; pos++; }
    char name[ENV_NAME]; int n = 0;
    if (raw[pos] == '?') { name[n++] = '?'; pos++; }
    else if (is_alpha(raw[pos])) {
        while (is_alnum(raw[pos]) && n < ENV_NAME - 1) name[n++] = raw[pos++];
    } else return -1;
    name[n] = 0;
    int isset = 1;
    const char *val;
    if (name[0] == '?' && name[1] == 0) {
        static char stbuf[24];
        int v = g_last_status; int o = 0;
        if (v < 0) { stbuf[o++] = '-'; v = -v; }
        char tmp[24]; int tn = 0;
        if (v == 0) tmp[tn++] = '0';
        while (v > 0) { tmp[tn++] = (char)('0' + (v % 10)); v /= 10; }
        while (tn > 0) stbuf[o++] = tmp[--tn];
        stbuf[o] = 0;
        val = stbuf;
    } else {
        int ei = env_find(name);
        isset = ei >= 0;
        val = ei >= 0 ? g_env_val[ei] : "";
    }
    if (len_only) {
        int vl = 0; while (val[vl]) vl++;
        char nb[24]; int nn = 0, v = vl;
        if (v == 0) nb[nn++] = '0';
        char tmp[24]; int tn = 0;
        while (v > 0) { tmp[tn++] = (char)('0' + (v % 10)); v /= 10; }
        while (tn > 0) nb[nn++] = tmp[--tn];
        nb[nn] = 0;
        int o = 0; out[0] = 0;
        return p_app_str(out, &o, cap, nb);
    }
    int empty = (!isset || val[0] == 0);
    if (!raw[pos]) {
        int o = 0; out[0] = 0;
        return p_app_str(out, &o, cap, val);
    }
    int colon = 0;
    if (raw[pos] == ':') { colon = 1; pos++; }
    char op = raw[pos++];
    if (op != '-' && op != '=' && op != '+' && op != '?') return -1;
    char arg[WSH_SUBST_LEN * 2];
    if (param_word_expand(raw + pos, arg, sizeof(arg), depth + 1) < 0) return -1;
    int missing = colon ? empty : !isset;
    int o = 0; out[0] = 0;
    if (op == '-') return p_app_str(out, &o, cap, missing ? arg : val);
    if (op == '=') {
        if (missing) {
            if (!valid_name(name)) return -1;
            env_set(name, arg);
            return p_app_str(out, &o, cap, arg);
        }
        return p_app_str(out, &o, cap, val);
    }
    if (op == '+') {
        int present = colon ? !empty : isset;
        return p_app_str(out, &o, cap, present ? arg : "");
    }
    /* :? / ? */
    if (missing) {
        err_s("wsh64: parametre hatasi: ");
        err_s(name);
        if (arg[0]) { err_s(": "); err_s(arg); }
        err_nl();
        return -1;
    }
    return p_app_str(out, &o, cap, val);
}

/* Genisletme: emask $NAME/$? konumlari; gm kaynak '*'/'?' glob konumlari;
 * smask tirnaksiz genisletme baslangiclari (alan bolme icin). out_gm/out_sm
 * cikti karakterlerine karsilik gelen glob uygunluk / bolme maskelerini tasir. */
static int expand_text(const char *src, const unsigned long long *emask,
                       const unsigned long long *gm, const unsigned long long *smask,
                       int src_cap, int cap, char *out, unsigned char *out_gm,
                       unsigned char *out_sm) {
    int o = 0;
    out[0] = 0;
    if (out_gm) for (int k = 0; k < cap; k++) out_gm[k] = 0;
    if (out_sm) for (int k = 0; k < cap; k++) out_sm[k] = 0;
    for (int i = 0; src && src[i]; ) {
        unsigned char sc = (unsigned char)src[i];
        if (sc == 0x01) {
            if (i + 1 >= src_cap) return -1;
            int next = (unsigned char)src[i + 1];
            if (next >= 0xFD) { /* kacislanmis literal 0x01/0x02/0x03 */
                unsigned char lit = (next == 0xFF) ? 0x01 : (next == 0xFE) ? 0x02 : 0x03;
                if (app_char_g(out, &o, cap, (char)lit, out_gm, 0, out_sm, 0) < 0) return -1;
                i += 2; continue;
            }
            if (!g_prog || next >= g_prog->subst_count) return -1;
            unsigned char sbit = smask ? (unsigned char)mask_bit(smask, i) : 0;
            char sub[WSH_SUBST_LEN];
            if (subst_run(next, sub, sizeof(sub)) < 0) return -1;
            if (app_str_g(out, &o, cap, sub, out_gm, 0, out_sm, sbit) < 0) return -1;
            i += 2; continue;
        }
        if (sc == 0x02 || sc == 0x03) {
            if (i + 1 >= src_cap) return -1;
            int next = (unsigned char)src[i + 1];
            unsigned char sbit = smask ? (unsigned char)mask_bit(smask, i) : 0;
            char val[WSH_SUBST_LEN * 2];
            if (sc == 0x02) {
                if (!g_prog || next >= g_prog->arith_count) return -1;
                long av = 0;
                if (arith_eval(g_prog->arith_pool[next], &av) < 0) return -1;
                if (app_num_g(out, &o, cap, av, out_gm, out_sm, sbit) < 0) return -1;
            } else {
                if (!g_prog || next >= g_prog->param_count) return -1;
                if (param_eval(g_prog->param_pool[next], val, sizeof(val), 0) < 0) return -1;
                if (app_str_g(out, &o, cap, val, out_gm, 0, out_sm, sbit) < 0) return -1;
            }
            i += 2; continue;
        }
        if (src[i] == '$' && mask_bit(emask, i)) {
            unsigned char sbit = smask ? (unsigned char)mask_bit(smask, i) : 0;
            if (src[i + 1] == '?') {
                if (app_num_g(out, &o, cap, g_last_status, out_gm, out_sm, sbit) < 0) return -1;
                i += 2; continue;
            }
            int j = i + 1;
            if (is_alpha(src[j])) {
                while (src[j] && is_alnum(src[j])) j++;
                char nm[ENV_NAME]; int n = 0;
                for (int k = i + 1; k < j && n < ENV_NAME - 1; k++) nm[n++] = src[k];
                nm[n] = 0;
                if (app_str_g(out, &o, cap, env_get(nm), out_gm, 0, out_sm, sbit) < 0) return -1;
                i = j; continue;
            }
        }
        unsigned char gbit = gm ? (unsigned char)mask_bit(gm, i) : 0;
        if (app_char_g(out, &o, cap, src[i], out_gm, gbit, out_sm, 0) < 0) return -1;
        i++;
    }
    return 0;
}
static int expand_word(const struct wsh_word *w, char *out, int cap,
                       unsigned char *out_gm, unsigned char *out_sm) {
    return expand_text(w->text, &w->expand_mask, &w->glob_mask, &w->split_mask,
                       WSH_WORD_MAX, cap, out, out_gm, out_sm);
}
static int expand_path(const struct wsh_path *p, char *out, int cap) {
    return expand_text(p->text, p->expand_mask, p->glob_mask, 0,
                       WSH_PATH_MAX, cap, out, 0, 0);
}
static int has_active_glob(const char *s, const unsigned char *gm) {
    for (int i = 0; s && s[i]; i++)
        if ((s[i] == '*' || s[i] == '?') && (!gm || gm[i])) return 1;
    return 0;
}
static int pattern_match_mask(const char *pat, const unsigned char *pm,
                              const char *str) {
    int pi = 0, si = 0, star = -1, mark = 0;
    while (str[si]) {
        int star_act = pat[pi] == '*' && pm[pi];
        int q_act = pat[pi] == '?' && pm[pi];
        if (star_act) { star = pi; mark = si; pi++; }
        else if (pat[pi] && (q_act || pat[pi] == str[si])) { pi++; si++; }
        else if (star >= 0) { pi = star + 1; si = ++mark; }
        else return 0;
    }
    while (pat[pi] == '*' && pm[pi]) pi++;
    return pat[pi] == 0;
}
static void join_path(char *out, int cap, const char *base, const char *name) {
    int o = 0;
    if (!base || !base[0]) {
        copy_str(out, cap, name); return;
    }
    if (eq(base, "/")) {
        if (app_char(out, &o, cap, '/') < 0) return;
        (void)app_str(out, &o, cap, name); return;
    }
    (void)app_str(out, &o, cap, base);
    if (app_char(out, &o, cap, '/') < 0) return;
    (void)app_str(out, &o, cap, name);
}
static int glob_exists(const char *path) {
    long fd = u_open(path, O_RDONLY);
    if (fd < 0) fd = u_open(path, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return 0;
    (void)u_close((int)fd);
    return 1;
}
static void glob_add(const char *path, char out[][ARG_LEN], int max, int *count) {
    if (*count >= GLOB_MATCH_MAX || *count >= max) return;
    copy_str(out[*count], ARG_LEN, path);
    (*count)++;
}
static void glob_base_dir(const char *base, char *dir, int cap) {
    if (!base || !base[0]) {
        if (u_getcwd(dir, cap) <= 0) copy_str(dir, cap, "/");
        return;
    }
    if (base[0] == '/') { copy_str(dir, cap, base); return; }
    char cwd[80];
    if (u_getcwd(cwd, sizeof(cwd)) <= 0) copy_str(cwd, sizeof(cwd), "/");
    int o = 0; dir[0] = 0;
    (void)app_str(dir, &o, cap, cwd);
    if (o == 0 || dir[o - 1] != '/') (void)app_char(dir, &o, cap, '/');
    (void)app_str(dir, &o, cap, base);
}
/* Segment tabanli ozyinelemeli glob: tam "**" sifir veya daha fazla dizin
 * seviyesi esler; gizli girdiler sonraki desen "." ile baslamadikca atlanir.
 * pm, pat ile hizali glob uygunluk maskesidir. */
static int glob_walk(const char *base, const char *pat,
                     const unsigned char *pm, int depth,
                     char out[][ARG_LEN], int max, int *count) {
    if (depth > GLOB_DEPTH_MAX || *count >= GLOB_MATCH_MAX || *count >= max) return 0;
    while (*pat == '/') { pat++; pm++; }
    if (!*pat) {
        if (base && base[0] && glob_exists(base)) glob_add(base, out, max, count);
        return 0;
    }
    const char *st = pat;
    const char *cur = st;
    const unsigned char *smst = pm;
    const unsigned char *curm = pm;
    while (*pat && *pat != '/') { pat++; pm++; }
    int sl = (int)(pat - st);
    if (sl >= ARG_LEN) sl = ARG_LEN - 1;
    char seg[ARG_LEN];
    unsigned char sm[ARG_LEN];
    for (int k = 0; k < sl; k++) {
        seg[k] = st[k];
        sm[k] = smst[k] ? 1 : 0;
    }
    seg[sl] = 0; sm[sl] = 0;
    const char *rest = pat;
    const unsigned char *rm = pm;
    while (*rest == '/') { rest++; rm++; }

    if (sl == 2 && seg[0] == '*' && seg[1] == '*' && sm[0] && sm[1]) {
        /* Sifir seviye: "**" desenden cikarilir, derinlik harcanmaz. */
        if (*rest) (void)glob_walk(base, rest, rm, depth, out, max, count);
        else if (base && base[0] && glob_exists(base)) glob_add(base, out, max, count);
        if (depth >= GLOB_DEPTH_MAX) return 0;
        char dir[ARG_LEN];
        glob_base_dir(base, dir, sizeof(dir));
        long fd = u_open(dir, O_RDONLY | O_DIRECTORY);
        if (fd < 0) return 0;
        char name[128];
        for (;;) {
            if (*count >= GLOB_MATCH_MAX || *count >= max) break;
            long r = u_readdir((int)fd, name, sizeof(name) - 1);
            if (r <= 0) break;
            name[r] = 0;
            if (eq(name, ".") || eq(name, "..")) continue;
            if (name[0] == '.' && rest[0] != '.') continue;
            char nextb[ARG_LEN];
            join_path(nextb, ARG_LEN, base, name);
            /* Cocukta ayni "**" kalir; sadece dizin derinligi artar. */
            (void)glob_walk(nextb, cur, curm, depth + 1, out, max, count);
        }
        (void)u_close((int)fd);
        return 0;
    }
    if (!has_active_glob(seg, sm)) {
        char nextb[ARG_LEN];
        join_path(nextb, ARG_LEN, base, seg);
        if (!*rest) {
            if (glob_exists(nextb)) glob_add(nextb, out, max, count);
            return 0;
        }
        return glob_walk(nextb, rest, rm, depth, out, max, count);
    }
    char dir[ARG_LEN];
    glob_base_dir(base, dir, sizeof(dir));
    long fd = u_open(dir, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return 0;
    char name[128];
    for (;;) {
        if (*count >= GLOB_MATCH_MAX || *count >= max) break;
        long r = u_readdir((int)fd, name, sizeof(name) - 1);
        if (r <= 0) break;
        name[r] = 0;
        if (eq(name, ".") || eq(name, "..")) continue;
        if (name[0] == '.' && seg[0] != '.') continue;
        if (!pattern_match_mask(seg, sm, name)) continue;
        char nextb[ARG_LEN];
        join_path(nextb, ARG_LEN, base, name);
        if (*rest) (void)glob_walk(nextb, rest, rm, depth, out, max, count);
        else glob_add(nextb, out, max, count);
    }
    (void)u_close((int)fd);
    return 0;
}
static int glob_expand(const char *pat, const unsigned char *gm,
                       char out[][ARG_LEN], int max, int *count) {
    *count = 0;
    if (!has_active_glob(pat, gm)) {
        if (max <= 0) return -1;
        copy_str(out[0], ARG_LEN, pat);
        *count = 1;
        return 0;
    }
    const char *base = (pat[0] == '/') ? "/" : "";
    return glob_walk(base, pat, gm, 0, out, max, count);
}
static int word_assignment_raw(const char *t) {
    int i = 0;
    if (!is_alpha(t[0])) return 0;
    while (is_alnum(t[i])) i++;
    return t[i] == '=';
}
static int stage_add_field(const char *fld, int flen, const unsigned char *fgm,
                           char args[][ARG_LEN], int *n) {
    char fbuf[ARG_LEN];
    unsigned char fm[ARG_LEN];
    if (flen >= ARG_LEN) flen = ARG_LEN - 1;
    for (int k = 0; k < flen; k++) { fbuf[k] = fld[k]; fm[k] = fgm ? fgm[k] : 0; }
    fbuf[flen] = 0;
    fm[flen] = 0;
    if (flen > 0 && has_active_glob(fbuf, fm)) {
        int got = 0;
        if (*n < ARG_MAX && glob_expand(fbuf, fm, &args[*n], ARG_MAX - *n, &got) == 0 && got > 0) {
            *n += got;
            return 0;
        }
    }
    if (*n >= ARG_MAX) return -1;
    copy_str(args[*n], ARG_LEN, fbuf);
    (*n)++;
    return 0;
}
static int ifs_has(const char *ifs, char c) {
    for (int i = 0; ifs && ifs[i]; i++) if (ifs[i] == c) return 1;
    return 0;
}
static int ifs_is_ws(char c) { return c == ' ' || c == '\t' || c == '\n'; }
/* IFS'e gore alan bolme: tsm[k] yalniz tirnaksiz genisletmeden gelen
 * karakterlerde 1'dir; kaynak literali asla bolunmez. IFS bos ise bolme yok. */
static int split_fields(const char *tmp, const unsigned char *tgm,
                        const unsigned char *tsm, int len,
                        char args[][ARG_LEN], int *n) {
    const char *ifs;
    if (env_find("IFS") >= 0) ifs = env_get("IFS");
    else ifs = " \t\n";
    if (!ifs[0]) return stage_add_field(tmp, len, tgm, args, n);
    int i = 0;
    while (i < len) {
        while (i < len && tsm[i] && ifs_has(ifs, tmp[i]) && ifs_is_ws(tmp[i])) i++;
        if (i >= len) break;
        char fbuf[ARG_LEN];
        unsigned char fm[ARG_LEN];
        int flen = 0;
        while (i < len) {
            char c = tmp[i];
            if (tsm[i] && ifs_has(ifs, c)) break;
            if (flen < ARG_LEN - 1) { fbuf[flen] = c; fm[flen] = tgm[i]; flen++; }
            i++;
        }
        fbuf[flen] = 0;
        if (flen > 0) {
            if (stage_add_field(fbuf, flen, fm, args, n) < 0) return -1;
            if (i >= len) break;
            /* Alan sonrasi ayirici: IFS bosluklari + en fazla bir bosluk-disi IFS */
            while (i < len && tsm[i] && ifs_has(ifs, tmp[i]) && ifs_is_ws(tmp[i])) i++;
            if (i < len && tsm[i] && ifs_has(ifs, tmp[i]) && !ifs_is_ws(tmp[i])) i++;
            while (i < len && tsm[i] && ifs_has(ifs, tmp[i]) && ifs_is_ws(tmp[i])) i++;
            if (i >= len) break;
        } else {
            /* Alan basinda bosluk-disi IFS karakteri: bos alan uretir */
            if (i >= len || !(tsm[i] && ifs_has(ifs, tmp[i]) && !ifs_is_ws(tmp[i])))
                break;
            if (stage_add_field("", 0, fm, args, n) < 0) return -1;
            i++;
            while (i < len && tsm[i] && ifs_has(ifs, tmp[i]) && ifs_is_ws(tmp[i])) i++;
            if (i >= len) break;
        }
    }
    return 0;
}
static int expand_stage_args(const struct wsh_stage *st, char args[][ARG_LEN], int *argc) {
    int n = 0;
    for (int i = 0; i < st->nwords; i++) {
        char tmp[ARG_LEN];
        unsigned char tgm[ARG_LEN], tsm[ARG_LEN];
        if (expand_word(&st->words[i], tmp, sizeof(tmp), tgm, tsm) < 0) return -1;
        if (word_assignment_raw(st->words[i].text)) {
            if (n >= ARG_MAX) return -1;
            copy_str(args[n], ARG_LEN, tmp);
            n++;
            continue;
        }
        int len = (int)u_strlen(tmp);
        if (len == 0) {
            if (st->words[i].split_mask) continue; /* tirnaksiz bos genisletme: alan yok */
            if (n >= ARG_MAX) return -1;
            args[n][0] = 0;
            n++;
            continue;
        }
        int has_split_chars = 0;
        for (int k = 0; k < len; k++) if (tsm[k]) { has_split_chars = 1; break; }
        if (!has_split_chars) {
            if (stage_add_field(tmp, len, tgm, args, &n) < 0) return -1;
            continue;
        }
        if (split_fields(tmp, tgm, tsm, len, args, &n) < 0) return -1;
    }
    *argc = n;
    return 0;
}
static void resolve_path(const char *in, char *out, int cap) {
    if (!in || !in[0]) { out[0] = 0; return; }
    if (in[0] == '/') { copy_str(out, cap, in); return; }
    char cwd[80];
    if (u_getcwd(cwd, sizeof(cwd)) <= 0) { copy_str(out, cap, in); return; }
    int o = 0; out[0] = 0;
    (void)app_str(out, &o, cap, cwd);
    if (o == 0 || out[o - 1] != '/') (void)app_char(out, &o, cap, '/');
    (void)app_str(out, &o, cap, in);
}
static int expand_redir_path(const struct wsh_path *p, char *out, int cap) {
    char tmp[ARG_LEN];
    if (expand_path(p, tmp, sizeof(tmp)) < 0) return -1;
    if (!tmp[0]) return -1;
    char resolved[ARG_LEN];
    resolve_path(tmp, resolved, sizeof(resolved));
    copy_str(out, cap, resolved);
    return 0;
}

/* ---- is listesi / is kontrolu ---- */
static int status_is_stopped(int st) { return (st & 0x7f) == 0x7f; }
static int status_stop_sig(int st) { return (st >> 8) & 0xff; }
static int decode_status(int st) {
    if (status_is_stopped(st)) return 128 + status_stop_sig(st);
    return (st >> 8) & 0xff;
}
static void job_print_state(int i, const char *word) {
    out_c('['); out_dec(i + 1); out_s("] "); out_s(word);
    out_s(" "); out_s(g_jobs[i].cmd); out_nl();
}
static void job_poll(void) {
    for (int i = 0; i < JOB_MAX; i++) {
        if (!g_jobs[i].used) continue;
        int st = 0;
        long r = u_waitpid(g_jobs[i].pid, &st, WNOHANG | WUNTRACED | WCONTINUED);
        if (r != g_jobs[i].pid) continue;
        if (st == 0xffff) {
            g_jobs[i].state = 0;
            g_jobs[i].stop_reported = 0;
        } else if (status_is_stopped(st)) {
            int sig = status_stop_sig(st);
            if (g_jobs[i].state != 1 || !g_jobs[i].stop_reported) {
                g_jobs[i].state = 1;
                g_jobs[i].stop_reported = 1;
                g_jobs[i].status = 128 + sig;
                if (sig == SIGTTIN) job_print_state(i, "Stopped(SIGTTIN)");
                else if (sig == SIGTTOU) job_print_state(i, "Stopped(SIGTTOU)");
                else job_print_state(i, "Stopped");
            }
        } else {
            g_jobs[i].status = decode_status(st);
            g_jobs[i].state = 2;
            job_print_state(i, "Done");
            g_jobs[i].used = 0;
        }
    }
}
static void job_list(void) {
    job_poll();
    int n = 0;
    for (int i = 0; i < JOB_MAX; i++) {
        if (!g_jobs[i].used) continue;
        out_c('['); out_dec(i + 1); out_s("] pid="); out_dec(g_jobs[i].pid);
        out_s(g_jobs[i].state == 1 ? " stopped " : " running ");
        out_s(g_jobs[i].cmd); out_nl();
        n++;
    }
    if (!n) out_s("(aktif is yok)\n");
}
static int job_add(long pid, int pgid, const char *cmd) {
    for (int i = 0; i < JOB_MAX; i++) {
        if (g_jobs[i].used) continue;
        g_jobs[i].used = 1; g_jobs[i].pid = pid;
        g_jobs[i].pgid = pgid > 0 ? pgid : (int)pid;
        g_jobs[i].state = 0; g_jobs[i].status = -1;
        g_jobs[i].stop_reported = 0;
        copy_str(g_jobs[i].cmd, sizeof(g_jobs[i].cmd), cmd ? cmd : "?");
        return i;
    }
    return -1;
}
static int job_resolve(const char *arg) {
    while (*arg == ' ' || *arg == '\t') arg++;
    if (!*arg) {
        for (int i = JOB_MAX - 1; i >= 0; i--) if (g_jobs[i].used) return i;
        return -1;
    }
    if (*arg == '%') {
        arg++;
        int idx = 0;
        while (*arg >= '0' && *arg <= '9') idx = idx * 10 + (*arg++ - '0');
        idx = idx > 0 ? idx - 1 : 0;
        return (idx >= 0 && idx < JOB_MAX && g_jobs[idx].used) ? idx : -1;
    }
    long pid = parse_long(arg);
    for (int i = 0; i < JOB_MAX; i++) if (g_jobs[i].used && g_jobs[i].pid == pid) return i;
    return -1;
}
static int wait_pid_status(long pid) {
    int st = 0;
    long r;
    while ((r = u_waitpid(pid, &st, 0)) == 0) u_sleep_ms(1);
    if (r < 0) return 127;
    return decode_status(st);
}
static void job_cmdline(int argc, char **argv, char *out, int cap) {
    if (join_argv(argc, argv, out, cap) < 0 || !out[0])
        copy_str(out, cap, argc > 0 ? argv[0] : "?");
}
static int wait_foreground_job(long pid, int pgid, const char *cmd) {
    int oldp = g_shell_pgrp ? g_shell_pgrp : (int)u_getpgrp();
    if (g_interactive && pgid > 0) {
        u32 fg = (u32)pgid;
        (void)u_ioctl(0, TIOCSPGRP, &fg);
    }
    int st = 0;
    long r;
    int opts = g_interactive ? WUNTRACED : 0;
    while ((r = u_waitpid(pid, &st, opts)) == 0) u_sleep_ms(1);
    if (g_interactive && oldp > 0) {
        u32 back = (u32)oldp;
        (void)u_ioctl(0, TIOCSPGRP, &back);
    }
    if (r == pid && status_is_stopped(st)) {
        int sig = status_stop_sig(st);
        int idx = job_add(pid, pgid, cmd);
        if (idx >= 0) {
            g_jobs[idx].state = 1;
            g_jobs[idx].stop_reported = 1;
            g_jobs[idx].status = 128 + sig;
            if (sig == SIGTTIN) job_print_state(idx, "Stopped(SIGTTIN)");
            else if (sig == SIGTTOU) job_print_state(idx, "Stopped(SIGTTOU)");
            else job_print_state(idx, "Stopped");
        }
        return 128 + sig;
    }
    if (r < 0) return 127;
    return decode_status(st);
}

/* ---- builtin'ler ---- */
static void cat_fd(int fd) {
    char b[256];
    for (;;) {
        long n = u_read_fd(fd, b, sizeof(b));
        if (n == 0) break;
        if (n < 0) { if (n == -11 || n == -4) { u_sleep_ms(1); continue; } break; }
        long off = 0;
        while (off < n) {
            long w = u_write_fd(1, b + off, (unsigned long)(n - off));
            if (w <= 0) break;
            off += w;
        }
    }
}
static int builtin_cat(int argc, char **argv) {
    if (argc < 2) { cat_fd(0); return 0; }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char path[ARG_LEN]; resolve_path(argv[i], path, sizeof(path));
        long fd = u_open(path, O_RDONLY);
        if (fd < 0) { err_s("cat: cannot open "); err_s(path); err_nl(); rc = 1; continue; }
        cat_fd((int)fd);
        (void)u_close((int)fd);
    }
    return rc;
}
static int builtin_ls(int argc, char **argv) {
    char path[ARG_LEN];
    if (argc >= 2) resolve_path(argv[1], path, sizeof(path));
    else if (u_getcwd(path, sizeof(path)) <= 0) copy_str(path, sizeof(path), "/");
    long fd = u_open(path, O_RDONLY | O_DIRECTORY);
    if (fd < 0) { err_s("ls: cannot open "); err_s(path); err_nl(); return 1; }
    char name[128]; int cnt = 0;
    for (;;) {
        long r = u_readdir((int)fd, name, sizeof(name) - 1);
        if (r <= 0) break;
        name[r] = 0; out_s(name); out_s("  "); cnt++;
    }
    if (!cnt) out_s("(empty)");
    out_nl();
    (void)u_close((int)fd);
    return 0;
}
static int builtin_echo(int argc, char **argv) {
    int start = 1, nl = 1;
    if (argc >= 2 && eq(argv[1], "-n")) { nl = 0; start = 2; }
    for (int i = start; i < argc; i++) {
        if (i > start) out_c(' ');
        out_s(argv[i]);
    }
    if (nl) out_nl();
    return 0;
}
static int builtin_clock(void) {
    struct timespec ts;
    if (u_clock_gettime(1, &ts) != 0 || ts.tv_sec <= 0) { out_s("--:--\n"); return 0; }
    int sec = (int)(ts.tv_sec % 86400);
    int h = sec / 3600, m = (sec % 3600) / 60;
    char b[6]; b[0] = (char)('0' + h / 10); b[1] = (char)('0' + h % 10);
    b[2] = ':'; b[3] = (char)('0' + m / 10); b[4] = (char)('0' + m % 10); b[5] = 0;
    out_s(b); out_nl(); return 0;
}
static int builtin_pwd(void) {
    char cwd[128];
    if (u_getcwd(cwd, sizeof(cwd)) <= 0) copy_str(cwd, sizeof(cwd), "?");
    out_s(cwd); out_nl(); return 0;
}
static int builtin_sleep(int argc, char **argv) {
    long ms = argc >= 2 ? parse_long(argv[1]) : 100;
    if (ms < 0) ms = 0;
    while (ms > 0) {
        unsigned long step = (unsigned long)(ms > 1000 ? 1000 : ms);
        u_sleep_ms(step);
        ms -= (long)step;
    }
    return 0;
}
static int builtin_ext(int argc, char **argv) {
    if (argc < 2) { err_s("ext: usage: ext <prog> [args]\n"); return 1; }
    char line[256]; int o = 0; line[0] = 0;
    for (int i = 1; i < argc; i++) {
        if (i > 1) (void)app_char(line, &o, sizeof(line), ' ');
        if (app_str(line, &o, sizeof(line), argv[i]) < 0) { err_s("ext: args too long\n"); return 1; }
    }
    long pid = u_spawn_child(argv[1], line);
    if (pid < 0) { err_s("ext: spawn fail: "); err_s(argv[1]); err_nl(); return 1; }
    return wait_pid_status(pid);
}
static int builtin_export(int argc, char **argv) {
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char nm[ENV_NAME]; const char *val = 0;
        if (split_assign(argv[i], nm, &val)) { env_set(nm, val); continue; }
        if (valid_name(argv[i])) { if (env_find(argv[i]) < 0) env_set(argv[i], ""); continue; }
        err_cmd("export", "gecersiz isim"); rc = 1;
    }
    return rc;
}
static int builtin_cd(int argc, char **argv) {
    if (argc < 2) { err_s("cd: usage: cd <dizin>\n"); return 1; }
    char path[ARG_LEN]; resolve_path(argv[1], path, sizeof(path));
    if (u_chdir(path) != 0) { err_s("cd: gecersiz dizin: "); err_s(path); err_nl(); return 1; }
    return 0;
}
static int builtin_exit(int argc, char **argv) {
    int code = argc >= 2 ? (int)parse_long(argv[1]) : g_last_status;
    g_exit_requested = 1; g_exit_code = code & 0xff;
    return g_exit_code;
}
static int builtin_help(void) {
    out_s("wsh64: echo printf clock date cat ls pwd uname pid sleep ext export cd true false jobs wait fg bg kill exit help\n");
    out_s("  | > >> < ; && || & $VAR $? * ?\n");
    return 0;
}
static int builtin_wait(int argc, char **argv) {
    job_poll();
    int last = 0;
    if (argc >= 2) {
        int idx = job_resolve(argv[1]);
        if (idx < 0) { err_s("wait: is yok\n"); return 1; }
        int st = 0; long r;
        while ((r = u_waitpid(g_jobs[idx].pid, &st, 0)) == 0) u_sleep_ms(1);
        if (r == g_jobs[idx].pid) {
            last = decode_status(st);
            g_jobs[idx].used = 0;
        } else last = 127;
        return last;
    }
    for (int i = 0; i < JOB_MAX; i++) {
        if (!g_jobs[i].used) continue;
        int st = 0; long r;
        while ((r = u_waitpid(g_jobs[i].pid, &st, 0)) == 0) u_sleep_ms(1);
        if (r == g_jobs[i].pid) last = decode_status(st);
        g_jobs[i].used = 0;
    }
    return last;
}
static int builtin_jobs(void) { job_list(); return 0; }
static int builtin_fg(int argc, char **argv) {
    job_poll();
    int idx = job_resolve(argc >= 2 ? argv[1] : "");
    if (idx < 0) { err_s("fg: is yok\n"); return 1; }
    struct wsh_job *j = &g_jobs[idx];
    int pgid = j->pgid > 0 ? j->pgid : (int)j->pid;
    (void)u_kill(-(long)pgid, SIGCONT);
    j->state = 0; j->stop_reported = 0;
    int oldp = g_shell_pgrp ? g_shell_pgrp : (int)u_getpgrp();
    if (g_interactive && pgid > 0) {
        u32 fg = (u32)pgid;
        (void)u_ioctl(0, TIOCSPGRP, &fg);
    }
    int st = 0; long r;
    int opts = g_interactive ? WUNTRACED : 0;
    while ((r = u_waitpid(j->pid, &st, opts)) == 0) u_sleep_ms(1);
    if (g_interactive && oldp > 0) {
        u32 back = (u32)oldp;
        (void)u_ioctl(0, TIOCSPGRP, &back);
    }
    if (r == j->pid && status_is_stopped(st)) {
        int sig = status_stop_sig(st);
        j->state = 1; j->stop_reported = 1; j->status = 128 + sig;
        job_print_state(idx, "Stopped");
        return 128 + sig;
    }
    if (r == j->pid) {
        int code = decode_status(st);
        j->used = 0;
        return code;
    }
    return 127;
}
static int builtin_bg(int argc, char **argv) {
    job_poll();
    int idx = job_resolve(argc >= 2 ? argv[1] : "");
    if (idx < 0) { err_s("bg: is yok\n"); return 1; }
    int pgid = g_jobs[idx].pgid > 0 ? g_jobs[idx].pgid : (int)g_jobs[idx].pid;
    (void)u_kill(-(long)pgid, SIGCONT);
    g_jobs[idx].state = 0;
    g_jobs[idx].stop_reported = 0;
    return 0;
}
static int builtin_kill(int argc, char **argv) {
    if (argc < 2) { err_s("kill: usage: kill [-sig] <pid>|%n\n"); return 1; }
    job_poll();
    int sig = SIGTERM;
    int argi = 1;
    if (argv[1][0] == '-' && argv[1][1]) {
        sig = (int)parse_long(argv[1] + 1);
        argi = 2;
        if (argc < 3) { err_s("kill: pid yok\n"); return 1; }
    } else if (argc >= 3) {
        sig = (int)parse_long(argv[2]);
    }
    int idx = job_resolve(argv[argi]);
    long pid = idx >= 0 ? g_jobs[idx].pid : parse_long(argv[argi]);
    if (pid <= 0) { err_s("kill: pid yok\n"); return 1; }
    long target = pid;
    if (idx >= 0) {
        int pgid = g_jobs[idx].pgid > 0 ? g_jobs[idx].pgid : (int)g_jobs[idx].pid;
        target = -(long)pgid;
    }
    if (u_kill(target, sig) != 0) { err_s("kill: sinyal gonderilemedi\n"); return 1; }
    return 0;
}
static int is_stateful(const char *cmd) {
    return eq(cmd, "export") || eq(cmd, "cd") || eq(cmd, "fg") || eq(cmd, "bg") ||
           eq(cmd, "wait") || eq(cmd, "kill") || eq(cmd, "exit");
}
static int is_builtin(const char *cmd) {
    return is_stateful(cmd) || eq(cmd, "echo") || eq(cmd, "printf") ||
           eq(cmd, "clock") || eq(cmd, "date") || eq(cmd, "i3status") ||
           eq(cmd, "cat") || eq(cmd, "ls") || eq(cmd, "pwd") || eq(cmd, "uname") ||
           eq(cmd, "pid") || eq(cmd, "sleep") || eq(cmd, "ext") || eq(cmd, "run") ||
           eq(cmd, "help") || eq(cmd, "true") || eq(cmd, "false") ||
           eq(cmd, "jobs");
}
static int run_builtin(int argc, char **argv) {
    if (argc <= 0) return 0;
    const char *cmd = argv[0];
    if (eq(cmd, "echo") || eq(cmd, "printf")) return builtin_echo(argc, argv);
    if (eq(cmd, "clock") || eq(cmd, "date") || eq(cmd, "i3status")) return builtin_clock();
    if (eq(cmd, "cat")) return builtin_cat(argc, argv);
    if (eq(cmd, "ls")) return builtin_ls(argc, argv);
    if (eq(cmd, "pwd")) return builtin_pwd();
    if (eq(cmd, "uname")) { out_s("charOS 64-bit wsh64\n"); return 0; }
    if (eq(cmd, "pid")) { out_dec(u_getpid()); out_nl(); return 0; }
    if (eq(cmd, "sleep")) return builtin_sleep(argc, argv);
    if (eq(cmd, "ext") || eq(cmd, "run")) return builtin_ext(argc, argv);
    if (eq(cmd, "export")) return builtin_export(argc, argv);
    if (eq(cmd, "cd")) return builtin_cd(argc, argv);
    if (eq(cmd, "exit")) return builtin_exit(argc, argv);
    if (eq(cmd, "help")) return builtin_help();
    if (eq(cmd, "true")) return 0;
    if (eq(cmd, "false")) return 1;
    if (eq(cmd, "jobs")) return builtin_jobs();
    if (eq(cmd, "wait")) return builtin_wait(argc, argv);
    if (eq(cmd, "fg")) return builtin_fg(argc, argv);
    if (eq(cmd, "bg")) return builtin_bg(argc, argv);
    if (eq(cmd, "kill")) return builtin_kill(argc, argv);
    err_cmd(cmd, "bilinmeyen builtin");
    return 127;
}
static void apply_assignments(int *argc, char **argv) {
    int shift = 0;
    while (shift < *argc) {
        char nm[ENV_NAME]; const char *val = 0;
        if (!split_assign(argv[shift], nm, &val)) break;
        env_set(nm, val);
        shift++;
    }
    if (shift > 0) {
        for (int i = shift; i < *argc; i++) argv[i - shift] = argv[i];
        *argc -= shift;
    }
}

/* ---- surec/pipeline yurutme ---- */
static void close_fd_range(int lo, int hi) {
    for (int fd = lo; fd <= hi; fd++) (void)u_close(fd);
}
static int join_argv(int argc, char **argv, char *line, int cap) {
    int o = 0; line[0] = 0;
    for (int i = 0; i < argc; i++) {
        if (i > 0) if (app_char(line, &o, cap, ' ') < 0) return -1;
        if (app_str(line, &o, cap, argv[i]) < 0) return -1;
    }
    return 0;
}
static void child_builtin_exec(int argc, char **argv, int in_fd, int out_fd) {
    if (in_fd != 0) { if (u_dup2(in_fd, 0) < 0) u_exit(126); }
    if (out_fd != 1) { if (u_dup2(out_fd, 1) < 0) u_exit(126); }
    close_fd_range(3, 31);
    /* Kabuk ebeveyninin is kontrolu icin yok saydigi sinyalleri cocukta
     * varsayilana dondur; aksi halde arka plan isi SIGTTIN/TTOU'yu yok sayar. */
    (void)u_sigaction(SIGINT, 0);
    (void)u_sigaction(SIGTSTP, 0);
    (void)u_sigaction(SIGTTIN, 0);
    (void)u_sigaction(SIGTTOU, 0);
    apply_assignments(&argc, argv);
    if (argc <= 0) u_exit(0);
    int st = run_builtin(argc, argv);
    u_exit(st & 0xff);
}
static void wait_terminal_fg(void) {
    int myp = (int)u_getpgrp();
    for (int tries = 0; tries < 500; tries++) {
        u32 fg = 0;
        int ispty = 0;
        if (u_ioctl(0, TIOCGPGRP, &fg) == 0 && fg != 0) ispty = 1;
        else if (u_ioctl(1, TIOCGPGRP, &fg) == 0 && fg != 0) ispty = 1;
        if (!ispty) return;
        if ((int)fg == myp) return;
        u_sleep_ms(1);
    }
}
static long fork_builtin(int argc, char **argv, int in_fd, int out_fd, int pgid,
                         int set_pgrp, int wait_fg) {
    long pid = u_fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (set_pgrp) (void)u_setpgid(0, pgid);
        if (wait_fg) wait_terminal_fg();
        child_builtin_exec(argc, argv, in_fd, out_fd);
    }
    return pid;
}
static long fork_subshell(const struct wsh_stage *st, int in_fd, int out_fd,
                          int pgid, int set_pgrp, int wait_fg) {
    char cmd[WSH_SUBSHELL_LEN];
    copy_str(cmd, sizeof(cmd), st ? st->subshell_cmd : "");
    long pid = u_fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (set_pgrp) (void)u_setpgid(0, pgid);
        if (wait_fg) wait_terminal_fg();
        if (in_fd != 0) { if (u_dup2(in_fd, 0) < 0) u_exit(126); }
        if (out_fd != 1) { if (u_dup2(out_fd, 1) < 0) u_exit(126); }
        close_fd_range(3, 31);
        (void)u_sigaction(SIGINT, 0);
        (void)u_sigaction(SIGTSTP, 0);
        (void)u_sigaction(SIGTTIN, 0);
        (void)u_sigaction(SIGTTOU, 0);
        g_interactive = 0;
        /* k64 fork mmap sayfalarini kopyalamaz; cocukta ayri parser alani ac. */
        long mp = u_mmap(sizeof(struct wsh_program));
        if (mp < 0) u_exit(126);
        g_prog = (struct wsh_program *)(unsigned long)mp;
        int status = run_line(cmd);
        u_exit(status & 0xff);
    }
    return pid;
}
static int spawn_external(int argc, char **argv, const int fds[3], long *out_pid) {
    char line[256];
    if (join_argv(argc, argv, line, sizeof(line)) < 0) { err_s("wsh64: komut satiri cok uzun\n"); return -1; }
    long pid = -1;
    int has_slash = 0;
    for (int i = 0; argv[0][i]; i++) if (argv[0][i] == '/') { has_slash = 1; break; }
    if (!has_slash && argv[0][0]) {
        char bin[96];
        int o = 0;
        if (app_str(bin, &o, sizeof(bin), "/bin/") == 0 &&
            app_str(bin, &o, sizeof(bin), argv[0]) == 0) {
            pid = fds ? u_spawn_child_fds(bin, line, fds) : u_spawn_child(bin, line);
        }
    }
    if (pid < 0)
        pid = fds ? u_spawn_child_fds(argv[0], line, fds) : u_spawn_child(argv[0], line);
    if (pid < 0) { err_s("wsh64: komut bulunamadi: "); err_s(argv[0]); err_nl(); return -1; }
    if (out_pid) *out_pid = pid;
    return 0;
}
static int open_redirs(const struct wsh_stage *st, int *in_fd, int *out_fd) {
    *in_fd = -1; *out_fd = -1;
    if (st->has_in) {
        char p[ARG_LEN];
        if (expand_redir_path(&st->in_path, p, sizeof(p)) < 0) { err_s("wsh64: giris yolu gecersiz\n"); return -1; }
        long fd = u_open(p, O_RDONLY);
        if (fd < 0) { err_s("wsh64: giris acilamadi: "); err_s(p); err_nl(); return -1; }
        *in_fd = (int)fd;
    }
    if (st->has_out) {
        char p[ARG_LEN];
        if (expand_redir_path(&st->out_path, p, sizeof(p)) < 0) { err_s("wsh64: cikis yolu gecersiz\n"); return -1; }
        int fl = O_WRONLY | O_CREAT | (st->append ? O_APPEND : O_TRUNC);
        long fd = u_open(p, fl);
        if (fd < 0) { err_s("wsh64: cikis acilamadi: "); err_s(p); err_nl(); if (*in_fd >= 0) (void)u_close(*in_fd); *in_fd = -1; return -1; }
        *out_fd = (int)fd;
    }
    return 0;
}
static int stage_stateful_name(const struct wsh_stage *st) {
    if (!st || st->is_subshell) return 0;
    if (st->nwords <= 0) return 0;
    return is_stateful(st->words[0].text);
}
static int is_parent_builtin(const char *cmd) {
    return is_stateful(cmd) || eq(cmd, "jobs") || eq(cmd, "help");
}
static int run_pipeline(const struct wsh_pipeline *pl) {
    int n = pl->nstages;
    if (n <= 0) return 0;
    char args[ARG_MAX][ARG_LEN];
    char *argv[ARG_MAX + 1];
    char cmdline[64];
    int has_redir_any = 0;
    for (int i = 0; i < n; i++)
        if (pl->stages[i].has_in || pl->stages[i].has_out) has_redir_any = 1;
    if ((n > 1 || has_redir_any || pl->background) && stage_stateful_name(&pl->stages[0])) {
        err_s("wsh64: stateful builtin boru/yonlendirme desteklenmez: ");
        err_s(pl->stages[0].words[0].text); err_nl();
        return 2;
    }
    if (n == 1 && !has_redir_any && !pl->background) {
        int issub = pl->stages[0].is_subshell;
        int argc = 0;
        if (expand_stage_args(&pl->stages[0], args, &argc) < 0) { err_s("wsh64: genisletme hatasi\n"); return 2; }
        for (int i = 0; i < argc; i++) argv[i] = args[i];
        argv[argc] = 0;
        if (issub) {
            if (g_interactive) {
                g_child_pgid = 0;
                long pid = fork_subshell(&pl->stages[0], 0, 1, 0, 1, 1);
                if (pid < 0) return 127;
                (void)u_setpgid(pid, pid);
                return wait_foreground_job(pid, (int)pid, "subshell");
            }
            long pid = fork_subshell(&pl->stages[0], 0, 1, 0, 0, 0);
            if (pid < 0) return 127;
            return wait_pid_status(pid);
        }
        apply_assignments(&argc, argv);
        if (argc <= 0) return 0;
        if (g_interactive) {
            if (is_parent_builtin(argv[0])) return run_builtin(argc, argv);
            job_cmdline(argc, argv, cmdline, sizeof(cmdline));
            long pid = 0;
            if (is_builtin(argv[0])) {
                g_child_pgid = 0;
                pid = fork_builtin(argc, argv, 0, 1, 0, 1, 1);
            } else if (spawn_external(argc, argv, 0, &pid) < 0) {
                return 127;
            }
            if (pid < 0) return 127;
            (void)u_setpgid(pid, pid);
            return wait_foreground_job(pid, (int)pid, cmdline);
        }
        if (is_builtin(argv[0])) return run_builtin(argc, argv);
        long pid = 0;
        if (spawn_external(argc, argv, 0, &pid) < 0) return 127;
        return wait_pid_status(pid);
    }
    if (n == 1) {
        int issub = pl->stages[0].is_subshell;
        int argc = 0;
        if (expand_stage_args(&pl->stages[0], args, &argc) < 0) { err_s("wsh64: genisletme hatasi\n"); return 2; }
        for (int i = 0; i < argc; i++) argv[i] = args[i];
        argv[argc] = 0;
        if (!issub && argc > 0 && is_stateful(argv[0])) {
            err_s("wsh64: stateful builtin boru/yonlendirme desteklenmez: ");
            err_s(argv[0]); err_nl(); return 2;
        }
        int in_fd = -1, out_fd = -1;
        if (open_redirs(&pl->stages[0], &in_fd, &out_fd) < 0) return 1;
        int fin = in_fd >= 0 ? in_fd : 0;
        int fout = out_fd >= 0 ? out_fd : 1;
        long pid = 0;
        int builtin = !issub && argc > 0 && is_builtin(argv[0]);
        if (issub) copy_str(cmdline, sizeof(cmdline), "subshell");
        else if (argc > 0) job_cmdline(argc, argv, cmdline, sizeof(cmdline));
        else copy_str(cmdline, sizeof(cmdline), "redir");
        int use_pgrp = g_interactive ? 1 : 0;
        if (issub) {
            g_child_pgid = 0;
            pid = fork_subshell(&pl->stages[0], fin, fout, 0, use_pgrp,
                                use_pgrp && !pl->background);
        } else if (builtin) {
            g_child_pgid = 0;
            pid = fork_builtin(argc, argv, fin, fout, 0, use_pgrp,
                               use_pgrp && !pl->background);
        } else if (argc > 0) {
            int fds[3] = {fin, fout, 2};
            if (spawn_external(argc, argv, fds, &pid) < 0) pid = -1;
        } else {
            if (in_fd >= 0) (void)u_close(in_fd);
            if (out_fd >= 0) (void)u_close(out_fd);
            return 0;
        }
        if (in_fd >= 0) (void)u_close(in_fd);
        if (out_fd >= 0) (void)u_close(out_fd);
        if (pid < 0) return 127;
        if (use_pgrp) (void)u_setpgid(pid, pid);
        if (pl->background) {
            job_add(pid, (int)pid, cmdline);
            return 0;
        }
        if (g_interactive) return wait_foreground_job(pid, (int)pid, cmdline);
        return wait_pid_status(pid);
    }
    /* cok asamali boru */
    for (int i = 0; i < n; i++) {
        if (stage_stateful_name(&pl->stages[i])) {
            err_s("wsh64: stateful builtin boru/yonlendirme desteklenmez: ");
            err_s(pl->stages[i].words[0].text); err_nl();
            return 2;
        }
    }
    int pipes[WSH_MAX_STAGES][2];
    for (int i = 0; i < n - 1; i++) pipes[i][0] = pipes[i][1] = -1;
    for (int i = 0; i < n - 1; i++) {
        if (u_pipe(pipes[i]) != 0) {
            for (int k = 0; k < i; k++) { (void)u_close(pipes[k][0]); (void)u_close(pipes[k][1]); }
            err_s("wsh64: pipe basarisiz\n"); return 1;
        }
    }
    long pids[WSH_MAX_STAGES];
    for (int i = 0; i < n; i++) pids[i] = -1;
    int pgid = 0;
    int rc = 0;
    for (int i = 0; i < n; i++) {
        int issub = pl->stages[i].is_subshell;
        int argc = 0;
        if (expand_stage_args(&pl->stages[i], args, &argc) < 0) { err_s("wsh64: genisletme hatasi\n"); rc = 2; break; }
        for (int k = 0; k < argc; k++) argv[k] = args[k];
        argv[argc] = 0;
        if (!issub && argc <= 0) { err_s("wsh64: bos komut\n"); rc = 2; break; }
        if (!issub && is_stateful(argv[0])) {
            err_s("wsh64: stateful builtin boru/yonlendirme desteklenmez: ");
            err_s(argv[0]); err_nl(); rc = 2; break;
        }
        int in_fd = -1, out_fd = -1;
        if (open_redirs(&pl->stages[i], &in_fd, &out_fd) < 0) { rc = 1; break; }
        int fin = in_fd >= 0 ? in_fd : (i > 0 ? pipes[i - 1][0] : 0);
        int fout = out_fd >= 0 ? out_fd : (i < n - 1 ? pipes[i][1] : 1);
        long pid = 0;
        int use_pgrp = g_interactive ? 1 : 0;
        if (issub) {
            g_child_pgid = (i == 0) ? 0 : pgid;
            pid = fork_subshell(&pl->stages[i], fin, fout, g_child_pgid, use_pgrp,
                                use_pgrp && !pl->background);
            if (pid < 0) rc = 127;
        } else if (is_builtin(argv[0])) {
            g_child_pgid = (i == 0) ? 0 : pgid;
            pid = fork_builtin(argc, argv, fin, fout, g_child_pgid, use_pgrp,
                               use_pgrp && !pl->background);
            if (pid < 0) rc = 127;
        } else {
            int fds[3] = {fin, fout, 2};
            if (spawn_external(argc, argv, fds, &pid) < 0) { pid = -1; rc = 127; }
        }
        if (in_fd >= 0) (void)u_close(in_fd);
        if (out_fd >= 0) (void)u_close(out_fd);
        pids[i] = pid;
        if (pid > 0) {
            if (i == 0) pgid = (int)pid;
            if (use_pgrp) {
                (void)u_setpgid(pid, pgid);
                if (!pl->background) {
                    u32 fg = (u32)pgid;
                    (void)u_ioctl(0, TIOCSPGRP, &fg);
                }
            }
        }
        if (rc != 0) break;
    }
    for (int i = 0; i < n - 1; i++) {
        if (pipes[i][0] >= 0) (void)u_close(pipes[i][0]);
        if (pipes[i][1] >= 0) (void)u_close(pipes[i][1]);
    }
    if (rc != 0) {
        for (int i = 0; i < n; i++) if (pids[i] > 0) (void)u_kill(pids[i], SIGKILL);
        for (int i = 0; i < n; i++) if (pids[i] > 0) (void)wait_pid_status(pids[i]);
        return rc;
    }
    if (pl->background) {
        job_add(pids[n - 1] > 0 ? pids[n - 1] : pgid, pgid, "pipeline");
        return 0;
    }
    int old_pgrp = g_shell_pgrp ? g_shell_pgrp : (int)u_getpgrp();
    if (g_interactive && pgid > 0) {
        u32 fg = (u32)pgid;
        (void)u_ioctl(0, TIOCSPGRP, &fg);
    }
    int last = 0, stopped = 0, stop_sig = 0;
    long stop_pid = 0;
    int opts = g_interactive ? WUNTRACED : 0;
    for (int i = 0; i < n; i++) {
        if (pids[i] <= 0) { if (i == n - 1) last = 127; continue; }
        int st = 0; long r;
        while ((r = u_waitpid(pids[i], &st, opts)) == 0) u_sleep_ms(1);
        if (r == pids[i] && status_is_stopped(st)) {
            stopped = 1; stop_sig = status_stop_sig(st); stop_pid = pids[i];
            if (i == n - 1) last = 128 + stop_sig;
            break;
        }
        if (r == pids[i]) {
            if (i == n - 1) last = decode_status(st);
        } else if (i == n - 1) last = 127;
    }
    if (g_interactive && old_pgrp > 0) {
        u32 back = (u32)old_pgrp;
        (void)u_ioctl(0, TIOCSPGRP, &back);
    }
    if (stopped) {
        int idx = job_add(stop_pid > 0 ? stop_pid : pgid, pgid, "pipeline");
        if (idx >= 0) {
            g_jobs[idx].state = 1; g_jobs[idx].stop_reported = 1;
            g_jobs[idx].status = 128 + stop_sig;
            job_print_state(idx, "Stopped");
        }
        return 128 + stop_sig;
    }
    return last;
}

static int run_line(const char *line) {
    int r = wsh_parse(line, g_prog);
    if (r < 0) {
        err_s("wsh64: sozdizimi hatasi (kod="); out_dec(r); err_s(")\n");
        return 2;
    }
    int st = g_last_status;
    for (int i = 0; i < g_prog->npipelines; i++) {
        int run = 1;
        if (i > 0) {
            unsigned char c = g_prog->pipelines[i - 1].cont;
            if (c == WSH_CONT_AND && g_last_status != 0) run = 0;
            else if (c == WSH_CONT_OR && g_last_status == 0) run = 0;
        }
        if (run) {
            st = run_pipeline(&g_prog->pipelines[i]);
            g_last_status = st;
            if (g_exit_requested) break;
        }
    }
    return g_exit_requested ? g_exit_code : g_last_status;
}

/* $(...) ikamesini ayri bir cocuk kabukta calistirir; ciktiyi \n/\r kirparak
 * out'a yazar (en fazla cap-1 bayt), kalanini okuyup bosaltir. g_last_status
 * korunur; basarisizlikta -1 doner. */
static int subst_run(int idx, char *out, int cap) {
    if (!out || cap <= 0) return -1;
    out[0] = 0;
    if (!g_prog || idx < 0 || idx >= g_prog->subst_count) return -1;
    char cmd[WSH_SUBST_LEN];
    copy_str(cmd, sizeof(cmd), g_prog->subst_pool[idx]);
    int p[2];
    if (u_pipe(p) != 0) return -1;
    long pid = u_fork();
    if (pid < 0) {
        (void)u_close(p[0]);
        (void)u_close(p[1]);
        return -1;
    }
    if (pid == 0) {
        (void)u_close(p[0]);
        if (u_dup2(p[1], 1) < 0) u_exit(126);
        if (p[1] != 1) (void)u_close(p[1]);
        close_fd_range(3, 31);
        (void)u_sigaction(SIGINT, 0);
        (void)u_sigaction(SIGTSTP, 0);
        (void)u_sigaction(SIGTTIN, 0);
        (void)u_sigaction(SIGTTOU, 0);
        g_interactive = 0;
        /* k64 fork mmap sayfalarini kopyalamaz; cocukta ayri parser alani ac. */
        long mp = u_mmap(sizeof(struct wsh_program));
        if (mp < 0) u_exit(126);
        g_prog = (struct wsh_program *)(unsigned long)mp;
        int st = run_line(cmd);
        u_exit(st & 0xff);
    }
    (void)u_close(p[1]);
    int o = 0;
    for (;;) {
        char buf[64];
        long r = u_read_fd(p[0], buf, sizeof(buf));
        if (r == 0) break;
        if (r < 0) {
            if (r == -11 || r == -4) { u_sleep_ms(1); continue; }
            break;
        }
        for (long k = 0; k < r; k++)
            if (o < cap - 1) out[o++] = buf[k];
    }
    out[o] = 0;
    (void)u_close(p[0]);
    int saved = g_last_status;
    int st = 0;
    long wr;
    while ((wr = u_waitpid(pid, &st, 0)) == 0) u_sleep_ms(1);
    g_last_status = saved;
    while (o > 0 && (out[o - 1] == '\n' || out[o - 1] == '\r')) out[--o] = 0;
    return 0;
}

static int read_line(char *line, int cap) {
    static char rbuf[512];
    static int rlen, rpos;
    int n = 0;
    if (g_sigint) { g_sigint = 0; out_s("^C\n"); return -2; }
    for (;;) {
        if (rpos >= rlen) {
            long r;
            rpos = rlen = 0;
            for (;;) {
                r = u_read(rbuf, sizeof(rbuf));
                if (r == -11) { u_sleep_ms(1); continue; }
                if (r == -4) {
                    if (g_sigint) { g_sigint = 0; out_s("^C\n"); return -2; }
                    u_sleep_ms(1); continue;
                }
                break;
            }
            if (r < 0) return -1;
            if (r == 0) {
                if (n > 0) { line[n] = 0; return n; }
                return -1;
            }
            rlen = (int)r;
            rpos = 0;
        }
        while (rpos < rlen) {
            char c = rbuf[rpos++];
            if (c == '\n' || c == '\r') { line[n] = 0; return n; }
            if (c == '\b' || c == 127) { if (n > 0) n--; continue; }
            if (c == 3) { out_s("^C\n"); n = 0; rpos = rlen; return -2; }
            if (c == 4) { if (n == 0) return -1; line[n] = 0; return n; }
            if (n < cap - 1) line[n++] = c;
        }
        if (rlen < (int)sizeof(rbuf)) {
            if (n > 0) { line[n] = 0; return n; }
        } else {
            /* Tam parca: VEOF ile tam parca uzunlugunda teslim edilmis satirsa
             * cekirdekte bekleyen bayt yoktur; FIONREAD==0 ise satiri bitir. */
            u32 avail = 0;
            if (u_ioctl(0, FIONREAD, &avail) == 0 && avail == 0 && n > 0) {
                line[n] = 0; return n;
            }
        }
    }
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long mp = u_mmap(sizeof(struct wsh_program));
    if (mp < 0) { err_s("wsh64: parser bellegi ayrilamadi\n"); u_exit(1); }
    g_prog = (struct wsh_program *)(unsigned long)mp;
    if (env_find("PATH") < 0) env_set("PATH", "/bin");
    const char *args = (const char *)(unsigned long)U_GUI_ARG_VA;
    if (!args) args = "";
    const char *p = args;
    while (*p == ' ' || *p == '\t') p++;
    if (*p && *p != '-') {
        while (*p && *p != ' ' && *p != '\t') p++;
        while (*p == ' ' || *p == '\t') p++;
    }
    if (p[0] == '-' && p[1] == 'c') {
        p += 2;
        while (*p == ' ' || *p == '\t') p++;
        char cmd[240];
        if (*p == '"') {
            int n = 0; p++;
            while (*p && *p != '"' && n < 239) cmd[n++] = *p++;
            cmd[n] = 0;
        } else {
            int n = 0;
            while (*p && n < 239) cmd[n++] = *p++;
            cmd[n] = 0;
        }
        (void)run_line(cmd);
        u_exit(g_exit_requested ? g_exit_code : g_last_status);
    }
    g_interactive = 1;
    g_shell_pgrp = (int)u_getpgrp();
    if (g_shell_pgrp <= 0) g_shell_pgrp = (int)u_getpid();
    (void)u_sigaction(SIGINT, (unsigned long)on_sigint);
    (void)u_sigaction(SIGTSTP, 1);
    (void)u_sigaction(SIGTTIN, 1);
    (void)u_sigaction(SIGTTOU, 1);
    {
        u32 pg = (u32)g_shell_pgrp;
        (void)u_ioctl(0, TIOCSPGRP, &pg);
    }
    out_s("charOS wsh64 (PTY)\n");
    char line[240];
    for (;;) {
        out_s("sh> ");
        int n = read_line(line, sizeof(line));
        if (n == -1) u_exit(g_last_status);
        if (n == -2) continue;
        if (n <= 0) continue;
        (void)run_line(line);
        if (g_exit_requested) u_exit(g_exit_code);
    }
}
