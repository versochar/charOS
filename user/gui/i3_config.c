/* charOS i3 uyarlamasi: i3 config + i3-msg komut ayristiricisi.
 * Desteklenen config alt kumesi: set $var, bindsym (modifier+key),
 * mode bloklari, bar { position/font/status_command/colors }, gaps,
 * workspace_layout, include, for_window/assign + criteria, marks,
 * scratchpad, client.* ve bar renkleri, font, baslangic exec. */
#include "i3_config.h"

static void cfg_zero(void *p, unsigned long n) {
    unsigned char *b = (unsigned char *)p;
    for (unsigned long i = 0; i < n; i++) b[i] = 0;
}
static int cfg_strlen(const char *s) {
    int n = 0;
    while (s && s[n]) n++;
    return n;
}
static int cfg_str_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static int cfg_str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == *b;
}
static int cfg_prefix_ci(const char *s, const char *p) {
    while (*p) {
        char cs = *s, cp = *p;
        if (cs >= 'A' && cs <= 'Z') cs = (char)(cs + 32);
        if (cp >= 'A' && cp <= 'Z') cp = (char)(cp + 32);
        if (cs != cp) return 0;
        s++; p++;
    }
    return 1;
}
static int cfg_is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static int cfg_has_char(const char *s, char c) {
    while (s && *s) { if (*s == c) return 1; s++; }
    return 0;
}
static const char *cfg_skip_space(const char *s) {
    while (s && cfg_is_space(*s)) s++;
    return s;
}
static void cfg_copy(char *dst, const char *src, int max) {
    int i = 0;
    if (!dst || max <= 0) return;
    if (src) while (i < max - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}
static int cfg_parse_int(const char *s, int *out) {
    int v = 0, any = 0, neg = 0;
    s = cfg_skip_space(s);
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); any = 1; s++; }
    if (!any) return 0;
    if (neg) v = -v;
    *out = v;
    return 1;
}
static int cfg_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int cfg_parse_color(const char *tok, unsigned int *out) {
    if (!tok || tok[0] != '#') return 0;
    int len = cfg_strlen(tok + 1);
    unsigned int v = 0;
    if (len == 6) {
        for (int i = 0; i < 6; i++) {
            int d = cfg_hex_digit(tok[1 + i]);
            if (d < 0) return 0;
            v = (v << 4) | (unsigned int)d;
        }
    } else if (len == 3) {
        for (int i = 0; i < 3; i++) {
            int d = cfg_hex_digit(tok[1 + i]);
            if (d < 0) return 0;
            v = (v << 8) | (unsigned int)(d * 0x11);
        }
    } else return 0;
    *out = v;
    return 1;
}
static int cfg_hex_at(const char *s, int i, int n) {
    for (int j = 0; j < n; j++) {
        char c = s[i + j];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return 0;
    }
    return 1;
}
static int cfg_color_token_at(const char *s, int i, int len) {
    if (s[i] != '#') return 0;
    if (i + 7 <= len && cfg_hex_at(s, i + 1, 6)) {
        int k = i + 7;
        return k == len || cfg_is_space(s[k]) || s[k] == ';' || s[k] == ']' || s[k] == '}';
    }
    if (i + 4 <= len && cfg_hex_at(s, i + 1, 3)) {
        int k = i + 4;
        return k == len || cfg_is_space(s[k]) || s[k] == ';' || s[k] == ']' || s[k] == '}';
    }
    return 0;
}
static int cfg_str_contains(const char *hay, const char *needle) {
    if (!hay || !needle) return 0;
    if (!needle[0]) return 1;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] == needle[j]) j++;
        if (!needle[j]) return 1;
    }
    return 0;
}
#define CFG_RE_MAX_NODES 128
#define CFG_RE_MAX_RES   8
#define CFG_RE_MAX_GROUPS 10

enum cfg_re_type {
    RE_EMPTY = 0, RE_CHAR, RE_ANY, RE_CLASS, RE_SEQ, RE_ALT,
    RE_REPEAT, RE_GROUP, RE_BACKREF, RE_BOL, RE_EOL,
    RE_LOOKAHEAD, RE_LOOKBEHIND
};
struct cfg_re_node {
    int type;
    int min, max;
    int group;
    int neg;
    char ch;
    unsigned char cls[64];
    int cls_neg;
    struct cfg_re_node *a, *b;
};
struct cfg_re_parser {
    const char *p;
    int ngroups;
    int err;
    struct cfg_re_node pool[CFG_RE_MAX_NODES];
    int used;
};
struct cfg_re_res {
    int pos;
    short cap[CFG_RE_MAX_GROUPS][2];
};
struct cfg_re_ctx { const char *s; int len; };

static struct cfg_re_node *re_new(struct cfg_re_parser *pr, int type) {
    if (pr->used >= CFG_RE_MAX_NODES) { pr->err = 1; return 0; }
    struct cfg_re_node *n = &pr->pool[pr->used++];
    cfg_zero(n, sizeof(*n));
    n->type = type;
    return n;
}
static struct cfg_re_node *re_parse_expr(struct cfg_re_parser *pr);

static int re_class_add(struct cfg_re_node *n, int *ci, char c) {
    if (*ci < 63) { n->cls[(*ci)++] = (unsigned char)c; return 1; }
    return 0;
}
static int re_class_range(struct cfg_re_node *n, int *ci, char a, char b) {
    if (*ci + 3 > 63) return 0;
    n->cls[(*ci)++] = (unsigned char)a;
    n->cls[(*ci)++] = '-';
    n->cls[(*ci)++] = (unsigned char)b;
    return 1;
}
static struct cfg_re_node *re_parse_atom(struct cfg_re_parser *pr) {
    const char *p = pr->p;
    if (!*p || *p == ')' || *p == '|') return 0;
    if (*p == '(') {
        p++;
        int look = 0, neg = 0, group = 0;
        if (*p == '?') {
            p++;
            if (*p == ':') p++;
            else if (*p == '=') { look = 1; p++; }
            else if (*p == '!') { look = 2; p++; }
            else if (*p == '<' && p[1] == '=') { look = 3; p += 2; }
            else if (*p == '<' && p[1] == '!') { look = 4; p += 2; }
            else { pr->err = 1; return 0; }
            if (look == 2 || look == 4) neg = 1;
        } else {
            if (pr->ngroups >= CFG_RE_MAX_GROUPS - 1) { pr->err = 1; return 0; }
            group = ++pr->ngroups;
        }
        pr->p = p;
        struct cfg_re_node *child = re_parse_expr(pr);
        if (!child || *pr->p != ')') { pr->err = 1; return 0; }
        pr->p++;
        if (look) {
            struct cfg_re_node *n = re_new(pr, look <= 2 ? RE_LOOKAHEAD : RE_LOOKBEHIND);
            if (!n) return 0;
            n->a = child; n->neg = neg;
            return n;
        }
        if (!group) return child;
        struct cfg_re_node *n = re_new(pr, RE_GROUP);
        if (!n) return 0;
        n->a = child; n->group = group;
        return n;
    }
    if (*p == '[') {
        struct cfg_re_node *n = re_new(pr, RE_CLASS);
        if (!n) return 0;
        p++;
        if (*p == '^') { n->cls_neg = 1; p++; }
        int ci = 0;
        if (*p == ']') { re_class_add(n, &ci, ']'); p++; }
        while (*p && *p != ']') {
            if (*p == '\\' && p[1]) {
                p++;
                char e = *p++;
                if (e == 'd') re_class_range(n, &ci, '0', '9');
                else if (e == 'w') {
                    re_class_range(n, &ci, 'a', 'z');
                    re_class_range(n, &ci, 'A', 'Z');
                    re_class_range(n, &ci, '0', '9');
                    re_class_add(n, &ci, '_');
                } else if (e == 's') {
                    re_class_add(n, &ci, ' '); re_class_add(n, &ci, '\t');
                    re_class_add(n, &ci, '\r'); re_class_add(n, &ci, '\n');
                } else re_class_add(n, &ci, e);
            } else {
                re_class_add(n, &ci, *p++);
            }
        }
        if (*p != ']') { pr->err = 1; return 0; }
        p++;
        n->cls[ci] = 0;
        pr->p = p;
        return n;
    }
    if (*p == '\\' && p[1]) {
        char e = p[1];
        if (e >= '1' && e <= '9') {
            struct cfg_re_node *n = re_new(pr, RE_BACKREF);
            if (!n) return 0;
            n->group = e - '0';
            pr->p = p + 2;
            return n;
        }
        if (e == 'd' || e == 'w' || e == 's') {
            struct cfg_re_node *n = re_new(pr, RE_CLASS);
            if (!n) return 0;
            n->cls[0] = '\\'; n->cls[1] = (unsigned char)e; n->cls[2] = 0;
            pr->p = p + 2;
            return n;
        }
        struct cfg_re_node *n = re_new(pr, RE_CHAR);
        if (!n) return 0;
        n->ch = e;
        pr->p = p + 2;
        return n;
    }
    if (*p == '.') { pr->p = p + 1; return re_new(pr, RE_ANY); }
    if (*p == '^') { pr->p = p + 1; return re_new(pr, RE_BOL); }
    if (*p == '$') { pr->p = p + 1; return re_new(pr, RE_EOL); }
    struct cfg_re_node *n = re_new(pr, RE_CHAR);
    if (!n) return 0;
    n->ch = *p++;
    pr->p = p;
    return n;
}
static struct cfg_re_node *re_parse_repeat(struct cfg_re_parser *pr) {
    struct cfg_re_node *atom = re_parse_atom(pr);
    if (!atom) return 0;
    while (*pr->p == '*' || *pr->p == '+' || *pr->p == '?' || *pr->p == '{') {
        int min = 0, max = -1;
        char q = *pr->p;
        if (q == '*') { pr->p++; }
        else if (q == '+') { pr->p++; min = 1; }
        else if (q == '?') { pr->p++; max = 1; }
        else {
            const char *save = pr->p;
            const char *p = pr->p + 1;
            int m = 0, any = 0;
            while (*p >= '0' && *p <= '9') { m = m * 10 + (*p - '0'); any = 1; p++; }
            if (!any) { pr->p = save; break; }
            min = m; max = m;
            if (*p == ',') {
                p++;
                if (*p >= '0' && *p <= '9') {
                    int nn = 0;
                    while (*p >= '0' && *p <= '9') { nn = nn * 10 + (*p - '0'); p++; }
                    max = nn;
                } else max = -1;
            }
            if (*p != '}') { pr->p = save; break; }
            pr->p = p + 1;
        }
        struct cfg_re_node *r = re_new(pr, RE_REPEAT);
        if (!r) return 0;
        r->a = atom; r->min = min; r->max = max;
        atom = r;
    }
    return atom;
}
static struct cfg_re_node *re_parse_seq(struct cfg_re_parser *pr) {
    struct cfg_re_node *node = 0;
    while (*pr->p && *pr->p != ')' && *pr->p != '|') {
        struct cfg_re_node *atom = re_parse_repeat(pr);
        if (!atom) break;
        if (!node) node = atom;
        else {
            struct cfg_re_node *seq = re_new(pr, RE_SEQ);
            if (!seq) return 0;
            seq->a = node; seq->b = atom; node = seq;
        }
    }
    if (!node) node = re_new(pr, RE_EMPTY);
    return node;
}
static struct cfg_re_node *re_parse_expr(struct cfg_re_parser *pr) {
    struct cfg_re_node *node = re_parse_seq(pr);
    while (*pr->p == '|') {
        pr->p++;
        struct cfg_re_node *rhs = re_parse_seq(pr);
        if (!rhs) return 0;
        struct cfg_re_node *alt = re_new(pr, RE_ALT);
        if (!alt) return 0;
        alt->a = node; alt->b = rhs; node = alt;
    }
    return node;
}
static int re_atom_match(const struct cfg_re_node *n, char c) {
    if (n->type == RE_ANY) return 1;
    if (n->type == RE_CHAR) return c == n->ch;
    if (n->type == RE_CLASS) {
        if (n->cls[0] == '\\' && n->cls[1] && n->cls[2] == 0) {
            char e = (char)n->cls[1];
            if (e == 'd') return c >= '0' && c <= '9';
            if (e == 'w') return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                   (c >= '0' && c <= '9') || c == '_';
            if (e == 's') return c == ' ' || c == '\t' || c == '\r' || c == '\n';
        }
        int in = 0;
        for (int i = 0; n->cls[i]; i++) {
            if (n->cls[i + 1] == '-' && n->cls[i + 2]) {
                if (c >= (char)n->cls[i] && c <= (char)n->cls[i + 2]) in = 1;
                i += 2;
            } else if ((unsigned char)c == n->cls[i]) in = 1;
        }
        return n->cls_neg ? !in : in;
    }
    return 0;
}
static void re_res_add(struct cfg_re_res *out, int *on, int max, int pos,
                       short cap[CFG_RE_MAX_GROUPS][2]) {
    if (*on >= max) return;
    for (int i = 0; i < *on; i++) {
        if (out[i].pos != pos) continue;
        int same = 1;
        for (int g = 0; g < CFG_RE_MAX_GROUPS; g++)
            if (out[i].cap[g][0] != cap[g][0] || out[i].cap[g][1] != cap[g][1]) {
                same = 0; break;
            }
        if (same) return;
    }
    out[*on].pos = pos;
    for (int g = 0; g < CFG_RE_MAX_GROUPS; g++) {
        out[*on].cap[g][0] = cap[g][0];
        out[*on].cap[g][1] = cap[g][1];
    }
    (*on)++;
}
static int re_match_node(const struct cfg_re_node *n, const struct cfg_re_ctx *ctx,
                         int pos, short cap[CFG_RE_MAX_GROUPS][2],
                         struct cfg_re_res *out, int max);
static int re_match_repeat(const struct cfg_re_node *n, const struct cfg_re_ctx *ctx,
                           int pos, short cap[CFG_RE_MAX_GROUPS][2], int count,
                           struct cfg_re_res *out, int max) {
    int on = 0;
    if (n->max < 0 || count < n->max) {
        struct cfg_re_res cr[CFG_RE_MAX_RES];
        int cn = re_match_node(n->a, ctx, pos, cap, cr, CFG_RE_MAX_RES);
        for (int i = 0; i < cn; i++) {
            if (cr[i].pos == pos && count > 0) continue;
            int rn = re_match_repeat(n, ctx, cr[i].pos, cr[i].cap, count + 1,
                                     out + on, max - on);
            on += rn;
            if (on >= max) break;
        }
    }
    if (count >= n->min) re_res_add(out, &on, max, pos, cap);
    return on;
}
static int re_match_node(const struct cfg_re_node *n, const struct cfg_re_ctx *ctx,
                         int pos, short cap[CFG_RE_MAX_GROUPS][2],
                         struct cfg_re_res *out, int max) {
    int on = 0;
    if (!n || max <= 0) return 0;
    switch (n->type) {
    case RE_EMPTY:
        re_res_add(out, &on, max, pos, cap);
        break;
    case RE_CHAR: case RE_ANY: case RE_CLASS:
        if (pos < ctx->len && re_atom_match(n, ctx->s[pos]))
            re_res_add(out, &on, max, pos + 1, cap);
        break;
    case RE_BOL:
        if (pos == 0) re_res_add(out, &on, max, pos, cap);
        break;
    case RE_EOL:
        if (pos == ctx->len) re_res_add(out, &on, max, pos, cap);
        break;
    case RE_SEQ: {
        struct cfg_re_res mid[CFG_RE_MAX_RES], tmp[CFG_RE_MAX_RES];
        int mn = re_match_node(n->a, ctx, pos, cap, mid, CFG_RE_MAX_RES);
        for (int i = 0; i < mn; i++) {
            int tn = re_match_node(n->b, ctx, mid[i].pos, mid[i].cap,
                                   tmp, CFG_RE_MAX_RES);
            for (int j = 0; j < tn; j++) re_res_add(out, &on, max, tmp[j].pos, tmp[j].cap);
        }
        break;
    }
    case RE_ALT: {
        struct cfg_re_res tmp[CFG_RE_MAX_RES];
        int an = re_match_node(n->a, ctx, pos, cap, tmp, CFG_RE_MAX_RES);
        for (int i = 0; i < an; i++) re_res_add(out, &on, max, tmp[i].pos, tmp[i].cap);
        int bn = re_match_node(n->b, ctx, pos, cap, tmp, CFG_RE_MAX_RES);
        for (int i = 0; i < bn; i++) re_res_add(out, &on, max, tmp[i].pos, tmp[i].cap);
        break;
    }
    case RE_REPEAT:
        on = re_match_repeat(n, ctx, pos, cap, 0, out, max);
        break;
    case RE_GROUP: {
        struct cfg_re_res tmp[CFG_RE_MAX_RES];
        int gn = re_match_node(n->a, ctx, pos, cap, tmp, CFG_RE_MAX_RES);
        for (int i = 0; i < gn; i++) {
            short c2[CFG_RE_MAX_GROUPS][2];
            for (int g = 0; g < CFG_RE_MAX_GROUPS; g++) {
                c2[g][0] = tmp[i].cap[g][0]; c2[g][1] = tmp[i].cap[g][1];
            }
            if (n->group > 0 && n->group < CFG_RE_MAX_GROUPS) {
                c2[n->group][0] = (short)pos;
                c2[n->group][1] = (short)tmp[i].pos;
            }
            re_res_add(out, &on, max, tmp[i].pos, c2);
        }
        break;
    }
    case RE_BACKREF: {
        if (n->group <= 0 || n->group >= CFG_RE_MAX_GROUPS) break;
        int s0 = cap[n->group][0], s1 = cap[n->group][1];
        if (s0 < 0 || s1 < s0) break;
        int l = s1 - s0;
        if (pos + l <= ctx->len) {
            int ok = 1;
            for (int i = 0; i < l; i++)
                if (ctx->s[pos + i] != ctx->s[s0 + i]) { ok = 0; break; }
            if (ok) re_res_add(out, &on, max, pos + l, cap);
        }
        break;
    }
    case RE_LOOKAHEAD: {
        struct cfg_re_res tmp[CFG_RE_MAX_RES];
        int ln = re_match_node(n->a, ctx, pos, cap, tmp, CFG_RE_MAX_RES);
        int ok = n->neg ? (ln == 0) : (ln > 0);
        if (ok) re_res_add(out, &on, max, pos, cap);
        break;
    }
    case RE_LOOKBEHIND: {
        int ok = 0;
        for (int st = 0; st <= pos && !ok; st++) {
            struct cfg_re_res tmp[CFG_RE_MAX_RES];
            int ln = re_match_node(n->a, ctx, st, cap, tmp, CFG_RE_MAX_RES);
            for (int i = 0; i < ln; i++) if (tmp[i].pos == pos) { ok = 1; break; }
        }
        if (n->neg) ok = !ok;
        if (ok) re_res_add(out, &on, max, pos, cap);
        break;
    }
    default: break;
    }
    return on;
}
static int cfg_re_branch(const char *pat, int plen, const char *text) {
    struct cfg_re_parser pr;
    cfg_zero(&pr, sizeof(pr));
    char b[128];
    if (plen >= (int)sizeof(b)) return 0;
    for (int i = 0; i < plen; i++) b[i] = pat[i];
    b[plen] = 0;
    pr.p = b;
    struct cfg_re_node *root = re_parse_expr(&pr);
    if (!root || pr.err || *pr.p != 0) return 0;
    struct cfg_re_ctx ctx;
    ctx.s = text;
    int len = 0; while (text[len]) len++;
    ctx.len = len;
    for (int start = 0; start <= len; start++) {
        short cap[CFG_RE_MAX_GROUPS][2];
        for (int g = 0; g < CFG_RE_MAX_GROUPS; g++) { cap[g][0] = -1; cap[g][1] = -1; }
        struct cfg_re_res out[CFG_RE_MAX_RES];
        int n = re_match_node(root, &ctx, start, cap, out, CFG_RE_MAX_RES);
        if (n > 0) return 1;
    }
    return 0;
}
static int cfg_pattern_match(const char *pat, const char *s) {
    if (!pat) return 0;
    if (!pat[0]) return 1;
    if (!s) s = "";
    int start = 0, in_class = 0;
    for (int i = 0; ; i++) {
        char c = pat[i];
        if (c == '\\' && pat[i + 1]) { i++; continue; }
        if (c == '[') in_class = 1;
        else if (c == ']') in_class = 0;
        if ((c == '|' && !in_class) || c == 0) {
            if (cfg_re_branch(pat + start, i - start, s)) return 1;
            if (c == 0) break;
            start = i + 1;
        }
    }
    return 0;
}
/* Siradaki tokeni al; tirnaklari soyar. 1=token var, 0=son. */
static int cfg_token(const char **ps, char *out, int max) {
    const char *s = cfg_skip_space(*ps);
    int i = 0;
    if (!*s) { if (out && max > 0) out[0] = 0; *ps = s; return 0; }
    if (*s == '"') {
        s++;
        while (*s && *s != '"') {
            if (*s == '\\' && s[1]) s++;
            if (out && i < max - 1) out[i++] = *s;
            s++;
        }
        if (*s == '"') s++;
    } else {
        while (*s && !cfg_is_space(*s)) {
            if (out && i < max - 1) out[i++] = *s;
            s++;
        }
    }
    if (out && max > 0) out[i] = 0;
    *ps = s;
    return 1;
}

static int cfg_ws_index(const char *tok) {
    int n = 0, any = 0;
    const char *s = tok;
    while (*s >= '0' && *s <= '9') { n = n * 10 + (*s - '0'); any = 1; s++; }
    if (!any) return -1;
    if (*s && *s != ':') return -1;
    if (n < 1 || n > I3_MAX_WORKSPACES) return -1;
    return n - 1;
}
static int cfg_dir(const char *tok, int *out) {
    if (cfg_str_eq_ci(tok, "left")) { *out = I3_LEFT; return 1; }
    if (cfg_str_eq_ci(tok, "right")) { *out = I3_RIGHT; return 1; }
    if (cfg_str_eq_ci(tok, "up")) { *out = I3_UP; return 1; }
    if (cfg_str_eq_ci(tok, "down")) { *out = I3_DOWN; return 1; }
    return 0;
}
static int cfg_layout(const char *tok, int *out) {
    if (cfg_str_eq_ci(tok, "stacking") || cfg_str_eq_ci(tok, "stacked")) { *out = I3_L_STACKED; return 1; }
    if (cfg_str_eq_ci(tok, "tabbed")) { *out = I3_L_TABBED; return 1; }
    if (cfg_str_eq_ci(tok, "splith") || cfg_str_eq_ci(tok, "default")) { *out = I3_L_SPLITH; return 1; }
    if (cfg_str_eq_ci(tok, "splitv")) { *out = I3_L_SPLITV; return 1; }
    return 0;
}
static int cfg_key(const char *tok, unsigned int *out) {
    if (!tok || !tok[0]) return 0;
    if (cfg_str_eq_ci(tok, "Return") || cfg_str_eq_ci(tok, "Enter")) { *out = '\n'; return 1; }
    if (cfg_str_eq_ci(tok, "space")) { *out = ' '; return 1; }
    if (cfg_str_eq_ci(tok, "Tab")) { *out = '\t'; return 1; }
    if (cfg_str_eq_ci(tok, "Escape") || cfg_str_eq_ci(tok, "Esc")) { *out = 27; return 1; }
    if (cfg_str_eq_ci(tok, "BackSpace")) { *out = '\b'; return 1; }
    if (cfg_str_eq_ci(tok, "Left")) { *out = I3_KEY_LEFT; return 1; }
    if (cfg_str_eq_ci(tok, "Right")) { *out = I3_KEY_RIGHT; return 1; }
    if (cfg_str_eq_ci(tok, "Up")) { *out = I3_KEY_UP; return 1; }
    if (cfg_str_eq_ci(tok, "Down")) { *out = I3_KEY_DOWN; return 1; }
    if (cfg_str_eq_ci(tok, "Home")) { *out = I3_KEY_HOME; return 1; }
    if (cfg_str_eq_ci(tok, "End")) { *out = I3_KEY_END; return 1; }
    if (cfg_str_eq_ci(tok, "Prior") || cfg_str_eq_ci(tok, "Page_Up")) { *out = I3_KEY_PGUP; return 1; }
    if (cfg_str_eq_ci(tok, "Next") || cfg_str_eq_ci(tok, "Page_Down")) { *out = I3_KEY_PGDN; return 1; }
    if (cfg_str_eq_ci(tok, "Delete")) { *out = I3_KEY_DELETE; return 1; }
    if (cfg_str_eq_ci(tok, "semicolon")) { *out = ';'; return 1; }
    if (cfg_str_eq_ci(tok, "comma")) { *out = ','; return 1; }
    if (cfg_str_eq_ci(tok, "period")) { *out = '.'; return 1; }
    if (cfg_str_eq_ci(tok, "slash")) { *out = '/'; return 1; }
    if (cfg_str_eq_ci(tok, "minus")) { *out = '-'; return 1; }
    if (cfg_str_eq_ci(tok, "equal")) { *out = '='; return 1; }
    if (cfg_str_eq_ci(tok, "bracketleft")) { *out = '['; return 1; }
    if (cfg_str_eq_ci(tok, "bracketright")) { *out = ']'; return 1; }
    if (cfg_str_eq_ci(tok, "apostrophe")) { *out = '\''; return 1; }
    if (cfg_str_eq_ci(tok, "grave")) { *out = '`'; return 1; }
    if (cfg_str_eq_ci(tok, "backslash")) { *out = '\\'; return 1; }
    if (tok[1] == 0) {
        char c = tok[0];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        *out = (unsigned int)(unsigned char)c;
        return 1;
    }
    return 0;
}

/* "Mod4+Shift+space" -> mods + key */
static int cfg_combo(const char *combo, unsigned int *mods, unsigned int *key) {
    char buf[80];
    cfg_copy(buf, combo, sizeof(buf));
    char *parts[8];
    int np = 0;
    char *p = buf;
    if (*p) parts[np++] = p;
    while (*p) {
        if (*p == '+') {
            *p = 0;
            if (p[1] && np < 8) parts[np++] = p + 1;
        }
        p++;
    }
    if (np == 0) return 0;
    unsigned int m = 0;
    for (int i = 0; i < np - 1; i++) {
        const char *part = parts[i];
        if (cfg_str_eq_ci(part, "Mod4") || cfg_str_eq_ci(part, "Super") ||
            cfg_str_eq_ci(part, "Win")) m |= I3_MOD_SUPER;
        else if (cfg_str_eq_ci(part, "Shift")) m |= I3_MOD_SHIFT;
        else if (cfg_str_eq_ci(part, "Control") || cfg_str_eq_ci(part, "Ctrl")) m |= I3_MOD_CTRL;
        else if (cfg_str_eq_ci(part, "Mod1") || cfg_str_eq_ci(part, "Alt")) m |= I3_MOD_ALT;
        else return 0;
    }
    if (!cfg_key(parts[np - 1], key)) return 0;
    *mods = m;
    return 1;
}

static int cfg_parse_criteria(const char **ps, struct i3_criteria *c) {
    const char *s = cfg_skip_space(*ps);
    if (*s != '[') return 0;
    s++;
    while (*s && *s != ']') {
        s = cfg_skip_space(s);
        if (*s == ']') break;
        char key[24];
        int ki = 0;
        while (*s && *s != '=' && *s != ']' && !cfg_is_space(*s) && ki < 23)
            key[ki++] = *s++;
        key[ki] = 0;
        s = cfg_skip_space(s);
        if (*s != '=') return 0;
        s++;
        s = cfg_skip_space(s);
        char val[64];
        int vi = 0;
        if (*s == '"') {
            s++;
            while (*s && *s != '"') {
                if (*s == '\\' && s[1]) s++;
                if (vi < 63) val[vi++] = *s;
                s++;
            }
            if (*s == '"') s++;
        } else {
            while (*s && *s != ']' && !cfg_is_space(*s) && vi < 63)
                val[vi++] = *s++;
        }
        val[vi] = 0;
        if (cfg_str_eq_ci(key, "title")) {
            cfg_copy(c->title, val, sizeof(c->title));
            c->has_title = 1;
        } else if (cfg_str_eq_ci(key, "class") || cfg_str_eq_ci(key, "instance") ||
                   cfg_str_eq_ci(key, "window_role") || cfg_str_eq_ci(key, "app_id")) {
            if (!c->has_class) {
                cfg_copy(c->class_name, val, sizeof(c->class_name));
                c->has_class = 1;
            }
        } else if (cfg_str_eq_ci(key, "con_mark") || cfg_str_eq_ci(key, "mark")) {
            cfg_copy(c->mark, val, sizeof(c->mark));
            c->has_mark = 1;
        } else if (cfg_str_eq_ci(key, "floating")) {
            c->has_floating = 1;
            c->floating = (cfg_str_eq_ci(val, "true") || cfg_str_eq_ci(val, "yes") ||
                           cfg_str_eq_ci(val, "1"));
        } else if (cfg_str_eq_ci(key, "fullscreen")) {
            c->has_fullscreen = 1;
            c->fullscreen = (cfg_str_eq_ci(val, "true") || cfg_str_eq_ci(val, "yes") ||
                             cfg_str_eq_ci(val, "1"));
        } else if (cfg_str_eq_ci(key, "id")) {
            int v = 0;
            if (cfg_parse_int(val, &v)) { c->has_id = 1; c->id = v; }
        } else if (cfg_str_eq_ci(key, "workspace")) {
            int ws = cfg_ws_index(val);
            if (ws >= 0) { c->has_workspace = 1; c->workspace = ws; }
        }
        s = cfg_skip_space(s);
        if (*s == ',') s++;
        else if (*s != ']') {
            /* i3 kriterleri boslukla ayrilabilir: [class="A" title="B"] */
            if (!*s) return 0;
        }
    }
    if (*s != ']') return 0;
    *ps = s + 1;
    return 1;
}

int i3_criteria_match(const struct i3_criteria *crit, const struct i3_wm *wm,
                      int win_id) {
    if (!crit || !wm) return 0;
    int leaf = i3_find_window(wm, win_id);
    if (leaf < 0) return 0;
    if (crit->has_title && !cfg_pattern_match(crit->title, wm->cons[leaf].title))
        return 0;
    if (crit->has_class && !cfg_pattern_match(crit->class_name, wm->cons[leaf].title))
        return 0;
    if (crit->has_mark) {
        if (!wm->cons[leaf].mark[0] ||
            !cfg_str_eq(wm->cons[leaf].mark, crit->mark)) return 0;
    }
    if (crit->has_floating &&
        ((wm->cons[leaf].floating ? 1 : 0) != (crit->floating ? 1 : 0))) return 0;
    if (crit->has_fullscreen &&
        ((wm->cons[leaf].fullscreen ? 1 : 0) != (crit->fullscreen ? 1 : 0))) return 0;
    if (crit->has_id && win_id != crit->id) return 0;
    if (crit->has_workspace &&
        i3_window_workspace(wm, win_id) != crit->workspace) return 0;
    return 1;
}

unsigned int i3_event_mask_from_text(const char *text) {
    if (!text) return 0;
    unsigned int mask = 0;
    if (cfg_str_contains(text, "workspace")) mask |= I3_EVT_WORKSPACE;
    if (cfg_str_contains(text, "output")) mask |= I3_EVT_OUTPUT;
    if (cfg_str_contains(text, "mode")) mask |= I3_EVT_MODE;
    if (cfg_str_contains(text, "window")) mask |= I3_EVT_WINDOW;
    if (cfg_str_contains(text, "binding")) mask |= I3_EVT_BINDING;
    if (cfg_str_contains(text, "shutdown")) mask |= I3_EVT_SHUTDOWN;
    if (cfg_str_contains(text, "tick")) mask |= I3_EVT_TICK;
    if (!mask) {
        int v = 0;
        if (cfg_parse_int(text, &v) && v > 0) mask = (unsigned int)v;
    }
    return mask;
}

static int cmd_parse_body(const char *text, struct i3_cmd *out) {
    const char *s = cfg_skip_space(text);
    char tok[64];
    if (!cfg_token(&s, tok, sizeof(tok))) return 0;
    /* i3-msg -t get_version / --type get_tree / subscribe */
    if (cfg_str_eq(tok, "-t") || cfg_str_eq(tok, "--type")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        if (cfg_str_eq_ci(tok, "subscribe")) {
            const char *ev = cfg_skip_space(s);
            out->type = I3_CMD_SUBSCRIBE;
            out->arg = (int)i3_event_mask_from_text(ev);
            cfg_copy(out->text, ev, sizeof(out->text));
            return 1;
        }
        if (cfg_str_eq_ci(tok, "get_version")) { out->type = I3_CMD_GET_VERSION; return 1; }
        if (cfg_str_eq_ci(tok, "get_workspaces")) { out->type = I3_CMD_GET_WORKSPACES; return 1; }
        if (cfg_str_eq_ci(tok, "get_tree")) { out->type = I3_CMD_GET_TREE; return 1; }
        if (cfg_str_eq_ci(tok, "get_focused")) { out->type = I3_CMD_GET_FOCUSED; return 1; }
        if (cfg_str_eq_ci(tok, "get_marks")) { out->type = I3_CMD_GET_MARKS; return 1; }
        if (cfg_str_eq_ci(tok, "get_outputs")) { out->type = I3_CMD_GET_OUTPUTS; return 1; }
        if (cfg_str_eq_ci(tok, "get_config")) { out->type = I3_CMD_GET_CONFIG; return 1; }
        if (cfg_str_eq_ci(tok, "get_binding_state")) { out->type = I3_CMD_GET_BINDING_STATE; return 1; }
        if (cfg_str_eq_ci(tok, "get_bar_config")) { out->type = I3_CMD_GET_BAR_CONFIG; return 1; }
        return 0;
    }
    if (cfg_str_eq_ci(tok, "exec")) {
        const char *save = s;
        if (cfg_token(&s, tok, sizeof(tok)) && cfg_str_eq(tok, "--no-startup-id"))
            s = cfg_skip_space(s);
        else
            s = save;
        char cmd[I3_CFG_MAX_CMD];
        int i = 0;
        s = cfg_skip_space(s);
        if (*s == '"') {
            s++;
            while (*s && *s != '"' && i < I3_CFG_MAX_CMD - 1) cmd[i++] = *s++;
        } else {
            while (*s && i < I3_CFG_MAX_CMD - 1) cmd[i++] = *s++;
        }
        while (i > 0 && cfg_is_space(cmd[i - 1])) i--;
        cmd[i] = 0;
        if (i == 0) return 0;
        out->type = I3_CMD_EXEC;
        cfg_copy(out->text, cmd, I3_CFG_MAX_CMD);
        return 1;
    }
    if (cfg_str_eq_ci(tok, "kill") || cfg_str_eq_ci(tok, "close")) {
        out->type = I3_CMD_KILL; return 1;
    }
    if (cfg_str_eq_ci(tok, "fullscreen") || cfg_str_eq_ci(tok, "floating")) {
        int fl = cfg_str_eq_ci(tok, "floating");
        int arg = 0;
        if (cfg_token(&s, tok, sizeof(tok))) {
            if (cfg_str_eq_ci(tok, "enable")) arg = 1;
            else if (cfg_str_eq_ci(tok, "disable")) arg = 2;
            else if (cfg_str_eq_ci(tok, "toggle")) arg = 0;
            else return 0;
        }
        out->type = fl ? I3_CMD_FLOATING : I3_CMD_FULLSCREEN;
        out->arg = arg;
        return 1;
    }
    if (cfg_str_eq_ci(tok, "create_output")) {
        out->type = I3_CMD_CREATE_OUTPUT;
        if (cfg_token(&s, tok, sizeof(tok))) cfg_copy(out->text, tok, sizeof(out->text));
        return 1;
    }
    if (cfg_str_eq_ci(tok, "focus")) {
        const char *save = s;
        char orig[64]; cfg_copy(orig, tok, sizeof(orig));
        if (cfg_token(&s, tok, sizeof(tok)) && cfg_str_eq_ci(tok, "output")) {
            if (!cfg_token(&s, tok, sizeof(tok))) return 0;
            out->type = I3_CMD_FOCUS_OUTPUT;
            cfg_copy(out->text, tok, sizeof(out->text));
            return 1;
        }
        s = save; cfg_copy(tok, orig, sizeof(tok));
    }
    if (cfg_str_eq_ci(tok, "move")) {
        const char *save = s;
        char orig[64]; cfg_copy(orig, tok, sizeof(orig));
        if (cfg_token(&s, tok, sizeof(tok)) &&
            (cfg_str_eq_ci(tok, "workspace") || cfg_str_eq_ci(tok, "container"))) {
            if (cfg_token(&s, tok, sizeof(tok)) && cfg_str_eq_ci(tok, "to") &&
                cfg_token(&s, tok, sizeof(tok)) && cfg_str_eq_ci(tok, "output")) {
                if (!cfg_token(&s, tok, sizeof(tok))) return 0;
                out->type = I3_CMD_MOVE_WORKSPACE_TO_OUTPUT;
                cfg_copy(out->text, tok, sizeof(out->text));
                return 1;
            }
        }
        s = save; cfg_copy(tok, orig, sizeof(tok));
    }
    if (cfg_str_eq_ci(tok, "focus")) {
        const char *save = s;
        if (!cfg_token(&s, tok, sizeof(tok))) {
            out->type = I3_CMD_FOCUS_MATCH;
            return 1;
        }
        int d;
        if (cfg_dir(tok, &d)) { out->type = I3_CMD_FOCUS_DIR; out->arg = d; return 1; }
        if (cfg_str_eq_ci(tok, "parent")) { out->type = I3_CMD_FOCUS_PARENT; return 1; }
        if (cfg_str_eq_ci(tok, "mode_toggle")) { out->type = I3_CMD_FOCUS_MODE; return 1; }
        if (cfg_str_eq_ci(tok, "mark")) {
            if (!cfg_token(&s, tok, sizeof(tok))) return 0;
            out->type = I3_CMD_FOCUS_MARK;
            cfg_copy(out->text, tok, sizeof(out->text));
            return 1;
        }
        (void)save;
        return 0;
    }
    if (cfg_str_eq_ci(tok, "move")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        if (cfg_str_eq_ci(tok, "scratchpad")) {
            out->type = I3_CMD_MOVE_SCRATCHPAD; return 1;
        }
        int d;
        if (cfg_dir(tok, &d)) { out->type = I3_CMD_MOVE_DIR; out->arg = d; return 1; }
        if (cfg_str_eq_ci(tok, "container") || cfg_str_eq_ci(tok, "window")) {
            if (!cfg_token(&s, tok, sizeof(tok))) return 0;
            if (cfg_str_eq_ci(tok, "to")) {
                if (!cfg_token(&s, tok, sizeof(tok))) return 0;
                if (cfg_str_eq_ci(tok, "scratchpad")) {
                    out->type = I3_CMD_MOVE_SCRATCHPAD; return 1;
                }
                if (!cfg_str_eq_ci(tok, "workspace")) return 0;
                if (cfg_token(&s, tok, sizeof(tok)) && cfg_str_eq_ci(tok, "number")) {
                    if (!cfg_token(&s, tok, sizeof(tok))) return 0;
                }
                int ws = cfg_ws_index(tok);
                if (ws < 0) return 0;
                out->type = I3_CMD_MOVE_WORKSPACE; out->arg = ws; return 1;
            }
            if (cfg_str_eq_ci(tok, "scratchpad")) {
                out->type = I3_CMD_MOVE_SCRATCHPAD; return 1;
            }
            return 0;
        }
        if (!cfg_str_eq_ci(tok, "to")) return 0;
        if (!cfg_token(&s, tok, sizeof(tok)) || !cfg_str_eq_ci(tok, "workspace")) return 0;
        if (cfg_token(&s, tok, sizeof(tok)) && cfg_str_eq_ci(tok, "number")) {
            if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        }
        int ws = cfg_ws_index(tok);
        if (ws < 0) return 0;
        out->type = I3_CMD_MOVE_WORKSPACE; out->arg = ws; return 1;
    }
    if (cfg_str_eq_ci(tok, "split")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        if (cfg_str_eq_ci(tok, "h") || cfg_str_eq_ci(tok, "horizontal")) {
            out->type = I3_CMD_SPLIT; out->arg = I3_L_SPLITH; return 1;
        }
        if (cfg_str_eq_ci(tok, "v") || cfg_str_eq_ci(tok, "vertical")) {
            out->type = I3_CMD_SPLIT; out->arg = I3_L_SPLITV; return 1;
        }
        return 0;
    }
    if (cfg_str_eq_ci(tok, "layout")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        if (cfg_str_eq_ci(tok, "toggle")) {
            if (cfg_token(&s, tok, sizeof(tok)) && cfg_str_eq_ci(tok, "split")) {
                out->type = I3_CMD_LAYOUT; out->arg = -1; return 1;
            }
            return 0;
        }
        int lay;
        if (!cfg_layout(tok, &lay)) return 0;
        out->type = I3_CMD_LAYOUT; out->arg = lay; return 1;
    }
    if (cfg_str_eq_ci(tok, "resize")) {
        char how[24], what[24];
        if (!cfg_token(&s, how, sizeof(how))) return 0;
        if (!cfg_token(&s, what, sizeof(what))) return 0;
        int grow = cfg_str_eq_ci(how, "grow") ? 1 :
                   (cfg_str_eq_ci(how, "shrink") ? 0 : -1);
        if (grow < 0) return 0;
        int dir = -1;
        if (cfg_str_eq_ci(what, "width") || cfg_str_eq_ci(what, "horizontal"))
            dir = grow ? I3_RIGHT : I3_LEFT;
        else if (cfg_str_eq_ci(what, "height") || cfg_str_eq_ci(what, "vertical"))
            dir = grow ? I3_UP : I3_DOWN;
        else if (cfg_dir(what, &dir)) {
            if (!grow) {
                if (dir == I3_RIGHT) dir = I3_LEFT;
                else if (dir == I3_LEFT) dir = I3_RIGHT;
                else if (dir == I3_UP) dir = I3_DOWN;
                else if (dir == I3_DOWN) dir = I3_UP;
            }
        }
        if (dir < 0) return 0;
        int amount = 4;
        char num[24];
        const char *save = s;
        if (cfg_token(&s, num, sizeof(num))) {
            int v;
            if (cfg_parse_int(num, &v) && v > 0) {
                amount = v;
                if (amount > 100) amount = 100;
            } else {
                s = save;
            }
        }
        out->type = I3_CMD_RESIZE; out->arg = dir; out->arg2 = amount; return 1;
    }
    if (cfg_str_eq_ci(tok, "workspace")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        if (cfg_str_eq_ci(tok, "number")) {
            if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        }
        int ws = cfg_ws_index(tok);
        if (ws < 0) return 0;
        out->type = I3_CMD_WORKSPACE; out->arg = ws; return 1;
    }
    if (cfg_str_eq_ci(tok, "mark")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        out->type = I3_CMD_MARK;
        cfg_copy(out->text, tok, sizeof(out->text));
        return 1;
    }
    if (cfg_str_eq_ci(tok, "unmark")) {
        out->type = I3_CMD_UNMARK;
        if (cfg_token(&s, tok, sizeof(tok))) cfg_copy(out->text, tok, sizeof(out->text));
        return 1;
    }
    if (cfg_str_eq_ci(tok, "scratchpad")) {
        if (cfg_token(&s, tok, sizeof(tok))) {
            if (cfg_str_eq_ci(tok, "show")) { out->type = I3_CMD_SCRATCHPAD; out->arg = 0; return 1; }
            if (cfg_str_eq_ci(tok, "hide")) { out->type = I3_CMD_SCRATCHPAD; out->arg = 1; return 1; }
            return 0;
        }
        out->type = I3_CMD_SCRATCHPAD; out->arg = 0; return 1;
    }
    if (cfg_str_eq_ci(tok, "subscribe")) {
        const char *ev = cfg_skip_space(s);
        out->type = I3_CMD_SUBSCRIBE;
        out->arg = (int)i3_event_mask_from_text(ev);
        cfg_copy(out->text, ev, sizeof(out->text));
        return 1;
    }
    if (cfg_str_eq_ci(tok, "keyboard_layout") || cfg_str_eq_ci(tok, "keymap")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        out->type = I3_CMD_KEYBOARD_LAYOUT;
        out->arg = (cfg_str_eq_ci(tok, "tr") || cfg_str_eq_ci(tok, "turkish") ||
                    cfg_str_eq_ci(tok, "trq")) ? 1 : 0;
        return 1;
    }
    if (cfg_str_eq_ci(tok, "reload")) { out->type = I3_CMD_RELOAD; return 1; }
    if (cfg_str_eq_ci(tok, "restart")) { out->type = I3_CMD_RESTART; return 1; }
    if (cfg_str_eq_ci(tok, "mode")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        out->type = I3_CMD_MODE;
        out->arg = (cfg_str_eq_ci(tok, "default") || cfg_str_eq_ci(tok, "normal")) ? 0 : 1;
        return 1;
    }
    if (cfg_str_eq_ci(tok, "gaps")) {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
        int which;
        if (cfg_str_eq_ci(tok, "inner")) which = 0;
        else if (cfg_str_eq_ci(tok, "outer")) which = 1;
        else return 0;
        int v = 0;
        if (!cfg_token(&s, tok, sizeof(tok)) || !cfg_parse_int(tok, &v) || v < 0) return 0;
        if (v > 200) v = 200;
        out->type = I3_CMD_GAPS; out->arg = which; out->arg2 = v; return 1;
    }
    if (cfg_str_eq_ci(tok, "get_version")) { out->type = I3_CMD_GET_VERSION; return 1; }
    if (cfg_str_eq_ci(tok, "get_workspaces")) { out->type = I3_CMD_GET_WORKSPACES; return 1; }
    if (cfg_str_eq_ci(tok, "get_tree")) { out->type = I3_CMD_GET_TREE; return 1; }
    if (cfg_str_eq_ci(tok, "get_focused")) { out->type = I3_CMD_GET_FOCUSED; return 1; }
    if (cfg_str_eq_ci(tok, "get_marks")) { out->type = I3_CMD_GET_MARKS; return 1; }
    if (cfg_str_eq_ci(tok, "get_outputs")) { out->type = I3_CMD_GET_OUTPUTS; return 1; }
    if (cfg_str_eq_ci(tok, "get_config")) { out->type = I3_CMD_GET_CONFIG; return 1; }
    if (cfg_str_eq_ci(tok, "get_binding_state")) { out->type = I3_CMD_GET_BINDING_STATE; return 1; }
    if (cfg_str_eq_ci(tok, "get_bar_config")) { out->type = I3_CMD_GET_BAR_CONFIG; return 1; }
    return 0;
}

int i3_cmd_parse(const char *text, struct i3_cmd *out) {
    if (!text || !out) return 0;
    cfg_zero(out, sizeof(*out));
    const char *s = cfg_skip_space(text);
    if (*s == '[') {
        if (!cfg_parse_criteria(&s, &out->crit)) return 0;
        out->has_crit = 1;
    }
    return cmd_parse_body(s, out);
}

const char *i3_cmd_name(int type) {
    switch (type) {
    case I3_CMD_EXEC: return "exec";
    case I3_CMD_KILL: return "kill";
    case I3_CMD_FULLSCREEN: return "fullscreen";
    case I3_CMD_FLOATING: return "floating";
    case I3_CMD_FOCUS_DIR: return "focus";
    case I3_CMD_FOCUS_PARENT: return "focus parent";
    case I3_CMD_FOCUS_MODE: return "focus mode_toggle";
    case I3_CMD_FOCUS_MARK: return "focus mark";
    case I3_CMD_FOCUS_MATCH: return "focus";
    case I3_CMD_MOVE_DIR: return "move";
    case I3_CMD_SPLIT: return "split";
    case I3_CMD_LAYOUT: return "layout";
    case I3_CMD_RESIZE: return "resize";
    case I3_CMD_WORKSPACE: return "workspace";
    case I3_CMD_MOVE_WORKSPACE: return "move to workspace";
    case I3_CMD_RELOAD: return "reload";
    case I3_CMD_RESTART: return "restart";
    case I3_CMD_MODE: return "mode";
    case I3_CMD_GAPS: return "gaps";
    case I3_CMD_MARK: return "mark";
    case I3_CMD_UNMARK: return "unmark";
    case I3_CMD_SCRATCHPAD: return "scratchpad";
    case I3_CMD_MOVE_SCRATCHPAD: return "move scratchpad";
    case I3_CMD_SUBSCRIBE: return "subscribe";
    case I3_CMD_KEYBOARD_LAYOUT: return "keyboard_layout";
    case I3_CMD_CREATE_OUTPUT: return "create_output";
    case I3_CMD_FOCUS_OUTPUT: return "focus output";
    case I3_CMD_MOVE_WORKSPACE_TO_OUTPUT: return "move workspace to output";
    case I3_CMD_GET_VERSION: return "get_version";
    case I3_CMD_GET_WORKSPACES: return "get_workspaces";
    case I3_CMD_GET_TREE: return "get_tree";
    case I3_CMD_GET_FOCUSED: return "get_focused";
    case I3_CMD_GET_MARKS: return "get_marks";
    case I3_CMD_GET_OUTPUTS: return "get_outputs";
    case I3_CMD_GET_CONFIG: return "get_config";
    case I3_CMD_GET_BINDING_STATE: return "get_binding_state";
    case I3_CMD_GET_BAR_CONFIG: return "get_bar_config";
    default: return "nop";
    }
}

struct cfg_state {
    char names[12][24];
    char vals[12][64];
    int nvars;
    i3_config_include_fn inc;
    void *ctx;
    int depth;
};

static int cfg_find_var(char names[][24], int n, const char *name, int len) {
    for (int i = 0; i < n; i++) {
        int k = cfg_strlen(names[i]);
        if (k == len) {
            int same = 1;
            for (int j = 0; j < len; j++)
                if (names[i][j] != name[j]) { same = 0; break; }
            if (same) return i;
        }
    }
    return -1;
}
static void cfg_expand(char *dst, int max, const char *src, struct cfg_state *st) {
    int o = 0;
    while (*src && o < max - 1) {
        if (*src == '$') {
            int l = 0;
            while (src[1 + l] && ((src[1 + l] >= 'a' && src[1 + l] <= 'z') ||
                                  (src[1 + l] >= 'A' && src[1 + l] <= 'Z') ||
                                  (src[1 + l] >= '0' && src[1 + l] <= '9') ||
                                  src[1 + l] == '_')) l++;
            int vi = l > 0 ? cfg_find_var(st->names, st->nvars, src + 1, l) : -1;
            if (vi >= 0) {
                const char *v = st->vals[vi];
                while (*v && o < max - 1) dst[o++] = *v++;
                src += 1 + l;
                continue;
            }
        }
        dst[o++] = *src++;
    }
    dst[o] = 0;
}

static void cfg_add_binding(struct i3_config *cfg, int mode, unsigned int mods,
                            unsigned int key, const struct i3_cmd *cmd) {
    if (cfg->nbindings >= I3_CFG_MAX_BINDINGS) { cfg->errors++; return; }
    struct i3_binding *b = &cfg->bindings[cfg->nbindings++];
    b->used = 1; b->mode = mode; b->mods = mods; b->key = key; b->cmd = *cmd;
}
static int cfg_parse_bindsym(struct i3_config *cfg, const char *s, int mode) {
    char tok[48];
    if (!cfg_token(&s, tok, sizeof(tok))) return 0;
    while (tok[0] == '-' && tok[1] == '-') {
        if (!cfg_token(&s, tok, sizeof(tok))) return 0;
    }
    unsigned int mods = 0, key = 0;
    if (!cfg_combo(tok, &mods, &key)) { cfg->errors++; return 0; }
    struct i3_cmd cmd;
    if (!i3_cmd_parse(s, &cmd)) { cfg->errors++; return 0; }
    cfg_add_binding(cfg, mode, mods, key, &cmd);
    return 1;
}

static void cfg_parse_client_colors(struct i3_config *cfg, const char *key,
                                    const char *s) {
    char tok[32];
    unsigned int cols[5] = {I3_COL_UNSET, I3_COL_UNSET, I3_COL_UNSET, I3_COL_UNSET, I3_COL_UNSET};
    for (int i = 0; i < 5; i++) {
        if (!cfg_token(&s, tok, sizeof(tok))) break;
        unsigned int c = 0;
        if (cfg_parse_color(tok, &c)) cols[i] = c;
    }
    if (cfg_str_eq_ci(key, "client.focused")) {
        cfg->col_focus_border = cols[0]; cfg->col_focus_bg = cols[1];
        cfg->col_focus_text = cols[2]; cfg->col_focus_ind = cols[3];
    } else if (cfg_str_eq_ci(key, "client.focused_inactive")) {
        cfg->col_focus_in_border = cols[0]; cfg->col_focus_in_bg = cols[1];
        cfg->col_focus_in_text = cols[2]; cfg->col_focus_in_ind = cols[3];
    } else if (cfg_str_eq_ci(key, "client.unfocused")) {
        cfg->col_unfocus_border = cols[0]; cfg->col_unfocus_bg = cols[1];
        cfg->col_unfocus_text = cols[2]; cfg->col_unfocus_ind = cols[3];
    } else if (cfg_str_eq_ci(key, "client.urgent")) {
        cfg->col_urgent_border = cols[0]; cfg->col_urgent_bg = cols[1];
        cfg->col_urgent_text = cols[2]; cfg->col_urgent_ind = cols[3];
    } else if (cfg_str_eq_ci(key, "client.background")) {
        cfg->col_client_bg = cols[0];
    }
}

static void cfg_parse_bar_color(struct i3_config *cfg, const char *key, const char *s) {
    char tok[32];
    unsigned int c0 = I3_COL_UNSET, c1 = I3_COL_UNSET;
    if (cfg_token(&s, tok, sizeof(tok))) { unsigned int c; if (cfg_parse_color(tok, &c)) c0 = c; }
    if (cfg_token(&s, tok, sizeof(tok))) { unsigned int c; if (cfg_parse_color(tok, &c)) c1 = c; }
    if (cfg_str_eq_ci(key, "background")) cfg->col_bar_bg = c0;
    else if (cfg_str_eq_ci(key, "statusline")) cfg->col_bar_status = c0;
    else if (cfg_str_eq_ci(key, "separator")) cfg->col_bar_sep = c0;
    else if (cfg_str_eq_ci(key, "focused_workspace")) {
        cfg->col_bar_focus_bg = c0; cfg->col_bar_focus_fg = c1;
    } else if (cfg_str_eq_ci(key, "active_workspace")) {
        cfg->col_bar_active_bg = c0; cfg->col_bar_active_fg = c1;
    } else if (cfg_str_eq_ci(key, "inactive_workspace")) {
        cfg->col_bar_inactive_bg = c0; cfg->col_bar_inactive_fg = c1;
    } else if (cfg_str_eq_ci(key, "urgent_workspace")) {
        cfg->col_bar_urgent_bg = c0; cfg->col_bar_urgent_fg = c1;
    } else if (cfg_str_eq_ci(key, "binding_mode")) {
        cfg->col_bar_binding_bg = c0; cfg->col_bar_binding_fg = c1;
    }
}

static void cfg_parse_text(struct i3_config *cfg, const char *text, int len,
                           struct cfg_state *st) {
    int in_bar = 0, bar_depth = 0, in_bar_colors = 0;
    int in_mode = 0, mode_depth = 0, mode_id = 0;
    int pos = 0;
    while (pos < len) {
        char raw[I3_CFG_MAX_LINE];
        int ri = 0;
        while (pos < len && text[pos] != '\n' && ri < I3_CFG_MAX_LINE - 1)
            raw[ri++] = text[pos++];
        if (pos < len && text[pos] == '\n') pos++;
        raw[ri] = 0;
        int inq = 0;
        for (int i = 0; i < ri; i++) {
            if (raw[i] == '"') inq = !inq;
            if (raw[i] == '#' && !inq && !cfg_color_token_at(raw, i, ri)) {
                raw[i] = 0; ri = i; break;
            }
        }
        while (ri > 0 && cfg_is_space(raw[ri - 1])) raw[--ri] = 0;
        const char *start = raw;
        while (*start && cfg_is_space(*start)) start++;
        if (!*start) continue;
        cfg->lines++;
        char line[I3_CFG_MAX_LINE];
        cfg_expand(line, sizeof(line), start, st);
        const char *s = cfg_skip_space(line);

        if (in_bar) {
            if (*s == '}') {
                if (--bar_depth <= 0) { in_bar = 0; bar_depth = 0; in_bar_colors = 0; }
                else if (in_bar_colors && bar_depth == 1) in_bar_colors = 0;
                continue;
            }
            if (in_bar_colors) {
                char key[32];
                const char *p = s;
                if (cfg_token(&p, key, sizeof(key))) cfg_parse_bar_color(cfg, key, p);
                if (cfg_has_char(s, '{')) bar_depth++;
                continue;
            }
            if (cfg_prefix_ci(s, "colors") && cfg_has_char(s, '{')) {
                in_bar_colors = 1; bar_depth++; continue;
            }
            if (cfg_prefix_ci(s, "position")) {
                char tok[24];
                const char *p = s + 8;
                if (cfg_token(&p, tok, sizeof(tok))) {
                    if (cfg_str_eq_ci(tok, "top")) cfg->bar_position = 1;
                    else if (cfg_str_eq_ci(tok, "bottom")) cfg->bar_position = 0;
                }
            } else if (cfg_prefix_ci(s, "font")) {
                const char *p = s + 4;
                cfg_copy(cfg->bar_font, cfg_skip_space(p), sizeof(cfg->bar_font));
            } else if (cfg_prefix_ci(s, "status_command")) {
                const char *p = s + 14;
                cfg_copy(cfg->status_command, cfg_skip_space(p), sizeof(cfg->status_command));
            }
            if (cfg_has_char(s, '{')) bar_depth++;
            continue;
        }
        if (in_mode) {
            if (*s == '}') {
                if (--mode_depth <= 0) { in_mode = 0; mode_depth = 0; mode_id = 0; }
                continue;
            }
            if (cfg_prefix_ci(s, "bindsym")) {
                const char *p = s + 7;
                (void)cfg_parse_bindsym(cfg, p, mode_id);
            }
            if (cfg_has_char(s, '{')) mode_depth++;
            continue;
        }
        if (cfg_prefix_ci(s, "set ")) {
            char tok[24];
            const char *p = s + 4;
            if (cfg_token(&p, tok, sizeof(tok)) && tok[0] == '$' && st->nvars < 12) {
                p = cfg_skip_space(p);
                int vi = cfg_find_var(st->names, st->nvars, tok + 1, cfg_strlen(tok + 1));
                if (vi < 0) vi = st->nvars++;
                cfg_copy(st->names[vi], tok + 1, 24);
                cfg_copy(st->vals[vi], p, 64);
            }
            continue;
        }
        if (cfg_prefix_ci(s, "include") &&
            (s[7] == ' ' || s[7] == '\t')) {
            char path[64];
            const char *p = s + 7;
            if (cfg_token(&p, path, sizeof(path))) {
                if (st->inc && st->depth < I3_CFG_MAX_INCLUDE) {
                    int ilen = 0;
                    const char *itext = st->inc(st->ctx, path, &ilen);
                    if (itext && ilen > 0) {
                        cfg->include_files++;
                        st->depth++;
                        cfg_parse_text(cfg, itext, ilen, st);
                        st->depth--;
                    } else cfg->errors++;
                } else cfg->errors++;
            }
            continue;
        }
        if (cfg_prefix_ci(s, "bindsym")) {
            (void)cfg_parse_bindsym(cfg, s + 7, 0);
            continue;
        }
        if (cfg_prefix_ci(s, "for_window") &&
            (s[10] == ' ' || s[10] == '\t')) {
            struct i3_cmd cmd;
            if (!i3_cmd_parse(s + 10, &cmd) || !cmd.has_crit) cfg->errors++;
            else if (cfg->nrules < I3_CFG_MAX_RULES) {
                struct i3_rule *r = &cfg->rules[cfg->nrules++];
                r->used = 1; r->crit = cmd.crit; r->cmd = cmd;
                r->cmd.has_crit = 0;
            } else cfg->errors++;
            continue;
        }
        if (cfg_prefix_ci(s, "assign") &&
            (s[6] == ' ' || s[6] == '\t')) {
            struct i3_cmd cmd;
            if (!i3_cmd_parse(s + 6, &cmd) || !cmd.has_crit ||
                (cmd.type != I3_CMD_WORKSPACE && cmd.type != I3_CMD_MOVE_WORKSPACE))
                cfg->errors++;
            else if (cfg->nassigns < I3_CFG_MAX_ASSIGN) {
                struct i3_assignment *a = &cfg->assigns[cfg->nassigns++];
                a->used = 1; a->crit = cmd.crit; a->workspace = cmd.arg;
            } else cfg->errors++;
            continue;
        }
        if (cfg_prefix_ci(s, "exec") && (s[4] == ' ' || s[4] == '\t')) {
            struct i3_cmd cmd;
            if (!i3_cmd_parse(s, &cmd) || cmd.type != I3_CMD_EXEC) cfg->errors++;
            else if (cfg->nstartup_exec < I3_CFG_MAX_EXEC)
                cfg_copy(cfg->startup_exec[cfg->nstartup_exec++], cmd.text,
                         I3_CFG_MAX_CMD);
            else cfg->errors++;
            continue;
        }
        if (cfg_prefix_ci(s, "client.")) {
            char key[32];
            const char *p = s;
            if (cfg_token(&p, key, sizeof(key))) cfg_parse_client_colors(cfg, key, p);
            continue;
        }
        if (cfg_prefix_ci(s, "font") && (s[4] == ' ' || s[4] == '\t')) {
            const char *p = cfg_skip_space(s + 4);
            cfg_copy(cfg->font_name, p, sizeof(cfg->font_name));
            char last[24];
            const char *q = p;
            while (cfg_token(&q, last, sizeof(last))) {
                int sz = 0;
                if (cfg_parse_int(last, &sz) && sz >= 4 && sz <= 72) cfg->font_size = sz;
            }
            continue;
        }
        if (cfg_prefix_ci(s, "bar") && cfg_has_char(s, '{')) {
            in_bar = 1; bar_depth = 1; in_bar_colors = 0;
            continue;
        }
        if (cfg_prefix_ci(s, "mode")) {
            char tok[32];
            const char *p = s + 4;
            if (cfg_token(&p, tok, sizeof(tok)) && cfg_has_char(p, '{')) {
                in_mode = 1; mode_depth = 1;
                mode_id = (cfg_str_eq_ci(tok, "default") || cfg_str_eq_ci(tok, "normal")) ? 0 : 1;
                continue;
            }
        }
        if (cfg_prefix_ci(s, "gaps")) {
            char a[24], b[24];
            const char *p = s + 4;
            if (cfg_token(&p, a, sizeof(a)) && cfg_token(&p, b, sizeof(b))) {
                int v;
                if (cfg_parse_int(b, &v) && v >= 0) {
                    if (cfg_str_eq_ci(a, "inner")) cfg->gaps_inner = v;
                    else if (cfg_str_eq_ci(a, "outer")) cfg->gaps_outer = v;
                }
            }
            continue;
        }
        if (cfg_prefix_ci(s, "workspace_layout")) {
            char tok[24];
            const char *p = s + 16;
            int lay;
            if (cfg_token(&p, tok, sizeof(tok)) && cfg_layout(tok, &lay))
                cfg->workspace_layout = lay;
            continue;
        }
        if (cfg_prefix_ci(s, "keyboard_layout")) {
            char tok[24];
            const char *p = s + 15;
            if (cfg_token(&p, tok, sizeof(tok)))
                cfg->keyboard_layout = (cfg_str_eq_ci(tok, "tr") ||
                                        cfg_str_eq_ci(tok, "turkish") ||
                                        cfg_str_eq_ci(tok, "trq")) ? 1 : 0;
            continue;
        }
        if (cfg_prefix_ci(s, "virtual_outputs")) {
            char tok[24];
            const char *p = s + 15;
            int v = 0;
            if (cfg_token(&p, tok, sizeof(tok)) && cfg_parse_int(tok, &v) &&
                v >= 1 && v <= I3_MAX_OUTPUTS) cfg->virtual_outputs = v;
            continue;
        }
    }
}

void i3_config_defaults(struct i3_config *cfg) {
    if (!cfg) return;
    cfg_zero(cfg, sizeof(*cfg));
    cfg->bar_position = 0;
    cfg->gaps_inner = 0;
    cfg->gaps_outer = 0;
    cfg->workspace_layout = I3_L_SPLITH;
    cfg->keyboard_layout = 0;
    cfg->virtual_outputs = 1;
    cfg->font_size = 8;
    cfg->col_focus_border = I3_COL_UNSET; cfg->col_focus_bg = I3_COL_UNSET;
    cfg->col_focus_text = I3_COL_UNSET; cfg->col_focus_ind = I3_COL_UNSET;
    cfg->col_focus_in_border = I3_COL_UNSET; cfg->col_focus_in_bg = I3_COL_UNSET;
    cfg->col_focus_in_text = I3_COL_UNSET; cfg->col_focus_in_ind = I3_COL_UNSET;
    cfg->col_unfocus_border = I3_COL_UNSET; cfg->col_unfocus_bg = I3_COL_UNSET;
    cfg->col_unfocus_text = I3_COL_UNSET; cfg->col_unfocus_ind = I3_COL_UNSET;
    cfg->col_urgent_border = I3_COL_UNSET; cfg->col_urgent_bg = I3_COL_UNSET;
    cfg->col_urgent_text = I3_COL_UNSET; cfg->col_urgent_ind = I3_COL_UNSET;
    cfg->col_client_bg = I3_COL_UNSET;
    cfg->col_bar_bg = I3_COL_UNSET; cfg->col_bar_status = I3_COL_UNSET;
    cfg->col_bar_sep = I3_COL_UNSET;
    cfg->col_bar_focus_bg = I3_COL_UNSET; cfg->col_bar_focus_fg = I3_COL_UNSET;
    cfg->col_bar_active_bg = I3_COL_UNSET; cfg->col_bar_active_fg = I3_COL_UNSET;
    cfg->col_bar_inactive_bg = I3_COL_UNSET; cfg->col_bar_inactive_fg = I3_COL_UNSET;
    cfg->col_bar_urgent_bg = I3_COL_UNSET; cfg->col_bar_urgent_fg = I3_COL_UNSET;
    cfg->col_bar_binding_bg = I3_COL_UNSET; cfg->col_bar_binding_fg = I3_COL_UNSET;
}

int i3_config_parse_ex(struct i3_config *cfg, const char *text, int len,
                       i3_config_include_fn inc, void *ctx) {
    if (!cfg || !text) return -1;
    i3_config_defaults(cfg);
    if (len < 0) len = cfg_strlen(text);
    struct cfg_state st;
    cfg_zero(&st, sizeof(st));
    st.inc = inc; st.ctx = ctx; st.depth = 0;
    cfg_parse_text(cfg, text, len, &st);
    return cfg->nbindings;
}

int i3_config_parse(struct i3_config *cfg, const char *text, int len) {
    return i3_config_parse_ex(cfg, text, len, 0, 0);
}

const struct i3_binding *i3_config_find(const struct i3_config *cfg, int mode,
                                        unsigned int mods, unsigned int key) {
    if (!cfg) return 0;
    mods &= (I3_MOD_SHIFT | I3_MOD_CTRL | I3_MOD_ALT | I3_MOD_SUPER);
    if (key >= 'A' && key <= 'Z') key = key - 'A' + 'a';
    if (mods & I3_MOD_SHIFT) {
        static const char from[] = "!@#$%^&*()_+{}|:\"~<>?";
        static const char to[]   = "1234567890-=[]\\;',./";
        for (int i = 0; from[i]; i++)
            if (key == (unsigned int)(unsigned char)from[i]) {
                key = (unsigned int)(unsigned char)to[i];
                break;
            }
    }
    for (int i = 0; i < cfg->nbindings; i++) {
        const struct i3_binding *b = &cfg->bindings[i];
        if (!b->used || b->mode != mode) continue;
        if (b->mods == mods && b->key == key) return b;
    }
    return 0;
}

const char *i3_config_default_text(void) {
    static const char def[] =
        "# charOS i3 4.25-charOS varsayilan yapilandirmasi\n"
        "# /boot/i3.conf dosyasindan okunur; /etc/i3/config olarak gorunur.\n"
        "set $mod Mod4\n"
        "gaps inner 0\n"
        "gaps outer 0\n"
        "workspace_layout default\n"
        "bar {\n"
        "    position bottom\n"
        "}\n"
        "bindsym $mod+Return exec wlterm64\n"
        "bindsym $mod+d exec launcher\n"
        "bindsym $mod+m exec i3msg64\n"
        "bindsym $mod+Shift+m exec i3event64\n"
        "bindsym $mod+Shift+q kill\n"
        "bindsym $mod+f fullscreen toggle\n"
        "bindsym $mod+Shift+space floating toggle\n"
        "bindsym $mod+space focus mode_toggle\n"
        "bindsym $mod+a focus parent\n"
        "bindsym $mod+h split h\n"
        "bindsym $mod+v split v\n"
        "bindsym $mod+e layout toggle split\n"
        "bindsym $mod+s layout stacking\n"
        "bindsym $mod+w layout tabbed\n"
        "bindsym $mod+r mode \"resize\"\n"
        "bindsym $mod+minus scratchpad show\n"
        "bindsym $mod+Shift+minus move scratchpad\n"
        "bindsym $mod+1 workspace 1\n"
        "bindsym $mod+2 workspace 2\n"
        "bindsym $mod+3 workspace 3\n"
        "bindsym $mod+4 workspace 4\n"
        "bindsym $mod+5 workspace 5\n"
        "bindsym $mod+6 workspace 6\n"
        "bindsym $mod+7 workspace 7\n"
        "bindsym $mod+8 workspace 8\n"
        "bindsym $mod+9 workspace 9\n"
        "bindsym $mod+0 workspace 10\n"
        "bindsym $mod+Shift+1 move container to workspace 1\n"
        "bindsym $mod+Shift+2 move container to workspace 2\n"
        "bindsym $mod+Shift+3 move container to workspace 3\n"
        "bindsym $mod+Shift+4 move container to workspace 4\n"
        "bindsym $mod+Shift+5 move container to workspace 5\n"
        "bindsym $mod+Shift+6 move container to workspace 6\n"
        "bindsym $mod+Shift+7 move container to workspace 7\n"
        "bindsym $mod+Shift+8 move container to workspace 8\n"
        "bindsym $mod+Shift+9 move container to workspace 9\n"
        "bindsym $mod+Shift+0 move container to workspace 10\n"
        "bindsym $mod+j focus left\n"
        "bindsym $mod+k focus down\n"
        "bindsym $mod+l focus up\n"
        "bindsym $mod+semicolon focus right\n"
        "bindsym $mod+Left focus left\n"
        "bindsym $mod+Down focus down\n"
        "bindsym $mod+Up focus up\n"
        "bindsym $mod+Right focus right\n"
        "bindsym $mod+Shift+j move left\n"
        "bindsym $mod+Shift+k move down\n"
        "bindsym $mod+Shift+l move up\n"
        "bindsym $mod+Shift+semicolon move right\n"
        "bindsym $mod+Shift+Left move left\n"
        "bindsym $mod+Shift+Down move down\n"
        "bindsym $mod+Shift+Up move up\n"
        "bindsym $mod+Shift+Right move right\n"
        "mode \"resize\" {\n"
        "    bindsym Left resize shrink width 4 px\n"
        "    bindsym Right resize grow width 4 px\n"
        "    bindsym Up resize grow height 4 px\n"
        "    bindsym Down resize shrink height 4 px\n"
        "    bindsym h resize shrink width 4 px\n"
        "    bindsym j resize shrink width 4 px\n"
        "    bindsym k resize shrink height 4 px\n"
        "    bindsym l resize grow height 4 px\n"
        "    bindsym semicolon resize grow width 4 px\n"
        "    bindsym Return mode \"default\"\n"
        "    bindsym Escape mode \"default\"\n"
        "}\n";
    return def;
}
