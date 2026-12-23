/* charOS wsh64 kabuk ayristiricisi: tirnak/kacis, operatorler, boru,
 * yonlendirme, arka plan, degisken/glob isaretleri, komut ikamesi ve
 * subshell. Syscall yok. */
#include "wsh_parse.h"

#define WSH_ERR_SYNTAX   (-1)
#define WSH_ERR_OVERFLOW (-2)
#define WSH_ERR_TOOLONG  (-3)
#define WSH_ERR_ARG      (-4)

struct wb {
    char text[WSH_PATH_MAX];
    unsigned long long exp[2];
    unsigned long long glob[2];
    unsigned long long split[2];
    int len;
    int started;
};

struct ps {
    struct wsh_program *out;
    int pi;
    int si;
    int pending_sep;
    int expect_stage;
    int redir_mode; /* 0 yok, 1 '<', 2 '>', 3 '>>' */
    struct wb wb;
    int pos;
};

static void wb_reset(struct wb *b) {
    b->len = 0;
    b->started = 0;
    b->text[0] = 0;
    b->exp[0] = b->exp[1] = 0;
    b->glob[0] = b->glob[1] = 0;
    b->split[0] = b->split[1] = 0;
}

static int wb_add_raw_s(struct wb *b, char c, int exp, int glob, int split) {
    if (b->len >= WSH_PATH_MAX - 1) return WSH_ERR_TOOLONG;
    b->text[b->len] = c;
    if (exp) b->exp[b->len >> 6] |= (1ULL << (b->len & 63));
    if (glob) b->glob[b->len >> 6] |= (1ULL << (b->len & 63));
    if (split) b->split[b->len >> 6] |= (1ULL << (b->len & 63));
    b->len++;
    b->text[b->len] = 0;
    b->started = 1;
    return 0;
}
static int wb_add_raw(struct wb *b, char c, int exp, int glob) {
    return wb_add_raw_s(b, c, exp, glob, 0);
}
/* Literal 0x01/0x02/0x03 girdi isaretleriyle catismasin diye
 * 0x01,0xFF/0xFE/0xFD ciftleriyle kacislanir; isaretler wb_add_raw_s kullanir. */
static int wb_add(struct wb *b, char c, int exp, int glob) {
    unsigned char u = (unsigned char)c;
    if (u == 0x01 || u == 0x02 || u == 0x03) {
        if (b->len + 2 > WSH_PATH_MAX - 1) return WSH_ERR_TOOLONG;
        int r = wb_add_raw(b, 0x01, exp, glob);
        if (r < 0) return r;
        return wb_add_raw(b, (char)(0x100 - u), 0, 0);
    }
    return wb_add_raw(b, c, exp, glob);
}

static void clear_program(struct wsh_program *p) {
    unsigned long i;
    for (i = 0; i < sizeof(*p); i++) ((unsigned char *)p)[i] = 0;
}

static int ensure_pipeline(struct ps *p) {
    if (p->pi >= 0) return 0;
    if (p->out->npipelines >= WSH_MAX_PIPELINES) return WSH_ERR_OVERFLOW;
    int idx = p->out->npipelines++;
    p->pi = idx;
    p->out->pipelines[idx].nstages = 0;
    p->out->pipelines[idx].background = 0;
    p->out->pipelines[idx].cont = WSH_CONT_END;
    if (p->pending_sep) {
        if (idx > 0) p->out->pipelines[idx - 1].cont = (unsigned char)p->pending_sep;
        p->pending_sep = 0;
    }
    return 0;
}

static int ensure_stage(struct ps *p) {
    int r = ensure_pipeline(p);
    if (r < 0) return r;
    if (p->si >= 0) { p->expect_stage = 0; return 0; }
    struct wsh_pipeline *pl = &p->out->pipelines[p->pi];
    if (pl->nstages >= WSH_MAX_STAGES) return WSH_ERR_OVERFLOW;
    int idx = pl->nstages++;
    p->si = idx;
    p->expect_stage = 0;
    return 0;
}

static int stage_empty(struct ps *p) {
    if (p->si < 0) return 1;
    struct wsh_stage *st = &p->out->pipelines[p->pi].stages[p->si];
    return st->nwords == 0 && !st->has_in && !st->has_out && !st->is_subshell;
}

static int flush_word(struct ps *p) {
    if (!p->wb.started) return 0;
    int r = ensure_stage(p);
    if (r < 0) return r;
    struct wsh_stage *st = &p->out->pipelines[p->pi].stages[p->si];
    if (p->redir_mode) {
        struct wsh_path *dst = 0;
        if (p->redir_mode == 1) {
            if (st->has_in) return WSH_ERR_SYNTAX;
            dst = &st->in_path;
        } else {
            if (st->has_out) return WSH_ERR_SYNTAX;
            dst = &st->out_path;
        }
        if (p->wb.len >= WSH_PATH_MAX) return WSH_ERR_TOOLONG;
        int i;
        for (i = 0; i < WSH_PATH_MAX; i++) dst->text[i] = 0;
        for (i = 0; i < p->wb.len; i++) dst->text[i] = p->wb.text[i];
        dst->text[p->wb.len] = 0;
        dst->expand_mask[0] = p->wb.exp[0];
        dst->expand_mask[1] = p->wb.exp[1];
        dst->glob_mask[0] = p->wb.glob[0];
        dst->glob_mask[1] = p->wb.glob[1];
        if (p->redir_mode == 1) st->has_in = 1;
        else { st->has_out = 1; st->append = (p->redir_mode == 3) ? 1 : 0; }
        p->redir_mode = 0;
    } else {
        if (st->is_subshell) return WSH_ERR_SYNTAX; /* subshell sonrasi kelime yok */
        if (st->nwords >= WSH_MAX_WORDS) return WSH_ERR_OVERFLOW;
        if (p->wb.len >= WSH_WORD_MAX) return WSH_ERR_TOOLONG;
        struct wsh_word *w = &st->words[st->nwords];
        int i;
        for (i = 0; i < WSH_WORD_MAX; i++) w->text[i] = 0;
        for (i = 0; i < p->wb.len; i++) w->text[i] = p->wb.text[i];
        w->text[p->wb.len] = 0;
        w->expand_mask = p->wb.exp[0];
        w->glob_mask = p->wb.glob[0];
        w->split_mask = p->wb.split[0];
        st->nwords++;
    }
    wb_reset(&p->wb);
    return 0;
}

static int dollar_expands(const char *s, int i, int n) {
    if (i + 1 >= n) return 0;
    char c = s[i + 1];
    if (c == '?') return 1;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') return 1;
    return 0;
}

/* Acilis '(' (open) konumundan tirnak/kacis ve ic ice parantezleri sayarak
 * dengeli ')' arar. span_start ham construct basidir ($( icin '$', subshell
 * icin '('); ham uzunluk cap-1'i gecerse hata. out icine NUL sonlu ham ic
 * metin yazilir, bos ic metin hatadir. Donus: ')' sonrasi indeks, hata -1. */
static int scan_group(const char *line, int n, int open, int span_start,
                      char *out, int cap) {
    int i = open + 1;
    int depth = 0;
    int q = 0; /* 0 yok, 1 tek tirnak, 2 cift tirnak */
    int len = 0;
    while (i < n) {
        char c = line[i];
        if (q == 1) {
            if (c == '\'') q = 0;
        } else if (q == 2) {
            if (c == '\\') {
                if (len >= cap - 2 || i + 1 >= n) return -1;
                out[len++] = c;
                out[len++] = line[i + 1];
                i += 2;
                continue;
            }
            if (c == '"') q = 0;
        } else {
            if (c == '\'') q = 1;
            else if (c == '"') q = 2;
            else if (c == '\\') {
                if (len >= cap - 2 || i + 1 >= n) return -1;
                out[len++] = c;
                out[len++] = line[i + 1];
                i += 2;
                continue;
            } else if (c == '(') {
                depth++;
            } else if (c == ')') {
                if (depth == 0) {
                    if (len == 0) return -1;
                    if (i - span_start + 1 > cap - 1) return -1;
                    out[len] = 0;
                    return i + 1;
                }
                depth--;
            }
        }
        if (len >= cap - 1) return -1;
        out[len++] = c;
        i++;
    }
    return -1;
}

/* start: line[start]=='$' ve line[start+1]=='(' konumu. Ham ic metni out'a
 * yazar; donus kapanis ')' sonrasi indeks, hata -1. */
static int parse_subst(const char *line, int n, int start, char *out, int cap) {
    if (start < 0 || start + 1 >= n) return -1;
    if (line[start] != '$' || line[start + 1] != '(') return -1;
    return scan_group(line, n, start + 1, start, out, cap);
}

/* Backtick komut ikamesi: `...`; \` \$ \\ \" kacislari cozulur. */
static int parse_backtick(const char *line, int n, int start, char *out, int cap) {
    int i = start + 1, len = 0;
    while (i < n) {
        char c = line[i];
        if (c == '`') {
            if (i == start + 1) return -1; /* bos backtick desteklenmez */
            if (len >= cap) return -1;
            out[len] = 0;
            return i + 1;
        }
        if (c == '\\' && i + 1 < n) {
            char nx = line[i + 1];
            if (nx == '`' || nx == '$' || nx == '\\' || nx == '"') {
                if (len >= cap - 1) return -1;
                out[len++] = nx; i += 2; continue;
            }
        }
        if (len >= cap - 1) return -1;
        out[len++] = c;
        i++;
    }
    return -1;
}
/* $(( ... )) aritmetik genisletme: eslesen kapanis )) aranir. */
static int parse_arith(const char *line, int n, int start, char *out, int cap) {
    if (start + 2 >= n || line[start] != '$' || line[start + 1] != '(' ||
        line[start + 2] != '(') return -1;
    int i = start + 3, len = 0, depth = 0;
    while (i < n) {
        char c = line[i];
        if (c == '\\' && i + 1 < n) {
            if (len >= cap - 2) return -1;
            out[len++] = c; out[len++] = line[i + 1]; i += 2; continue;
        }
        if (c == '(') depth++;
        else if (c == ')') {
            if (depth > 0) depth--;
            else if (i + 1 < n && line[i + 1] == ')') {
                if (len == 0) return -1;
                if (len >= cap) return -1;
                out[len] = 0;
                return i + 2;
            } else return -1;
        }
        if (len >= cap - 1) return -1;
        out[len++] = c;
        i++;
    }
    return -1;
}
/* ${ ... } parametre genisletme: icerik ham saklanir. */
static int parse_param(const char *line, int n, int start, char *out, int cap) {
    if (start + 1 >= n || line[start] != '$' || line[start + 1] != '{') return -1;
    int i = start + 2, len = 0, depth = 0;
    while (i < n) {
        char c = line[i];
        if (c == '\\' && i + 1 < n) {
            if (len >= cap - 2) return -1;
            out[len++] = c; out[len++] = line[i + 1]; i += 2; continue;
        }
        if (c == '$' && i + 1 < n && line[i + 1] == '{') {
            depth++;
            if (len >= cap - 2) return -1;
            out[len++] = '$'; out[len++] = '{'; i += 2; continue;
        }
        if (c == '}') {
            if (depth > 0) {
                depth--;
                if (len >= cap - 1) return -1;
                out[len++] = '}'; i++; continue;
            }
            if (len == 0) return -1;
            out[len] = 0;
            return i + 1;
        }
        if (len >= cap - 1) return -1;
        out[len++] = c;
        i++;
    }
    return -1;
}

int wsh_parse(const char *line, struct wsh_program *out) {
    if (!out) return WSH_ERR_ARG;
    clear_program(out);
    if (!line) return WSH_ERR_ARG;
    int n = 0;
    while (line[n]) n++;

    struct ps p;
    p.out = out;
    p.pi = -1;
    p.si = -1;
    p.pending_sep = 0;
    p.expect_stage = 0;
    p.redir_mode = 0;
    p.pos = 0;
    wb_reset(&p.wb);

    int quote = 0; /* 0 yok, 1 tek, 2 cift */
    int i = 0;
#define FAIL(code) do { out->error_pos = i; return (code); } while (0)
    while (i < n) {
        char c = line[i];
        if (quote == 0) {
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                int r = flush_word(&p);
                if (r < 0) FAIL(r);
                i++;
                continue;
            }
            if (c == '\'' || c == '"') {
                if (!p.wb.started) {
                    int r = ensure_stage(&p);
                    if (r < 0) FAIL(r);
                    p.wb.started = 1;
                }
                quote = (c == '\'') ? 1 : 2;
                i++;
                continue;
            }
            if (c == '\\') {
                if (!p.wb.started) {
                    int r = ensure_stage(&p);
                    if (r < 0) FAIL(r);
                }
                i++;
                if (i >= n) FAIL(WSH_ERR_SYNTAX);
                int r = wb_add(&p.wb, line[i++], 0, 0);
                if (r < 0) FAIL(r);
                continue;
            }
            /* operatorler (iki karakterli olanlar once) */
            if (c == '>' || c == '|' || c == '&') {
                int two = (i + 1 < n && line[i + 1] == c) ? 1 : 0;
                if (c == '|' && two) {
                    int r = flush_word(&p);
                    if (r < 0) FAIL(r);
                    if (p.redir_mode || p.si < 0 || p.expect_stage) FAIL(WSH_ERR_SYNTAX);
                    p.pending_sep = WSH_CONT_OR;
                    p.pi = -1;
                    p.si = -1;
                    p.expect_stage = 0;
                    i += 2;
                    continue;
                }
                if (c == '&' && two) {
                    int r = flush_word(&p);
                    if (r < 0) FAIL(r);
                    if (p.redir_mode || p.si < 0) FAIL(WSH_ERR_SYNTAX);
                    p.pending_sep = WSH_CONT_AND;
                    p.pi = -1;
                    p.si = -1;
                    p.expect_stage = 0;
                    i += 2;
                    continue;
                }
            }
            if (c == '>' || c == '<') {
                int r = flush_word(&p);
                if (r < 0) FAIL(r);
                if (p.redir_mode) FAIL(WSH_ERR_SYNTAX);
                r = ensure_stage(&p);
                if (r < 0) FAIL(r);
                struct wsh_stage *st = &out->pipelines[p.pi].stages[p.si];
                if (c == '<') {
                    if (st->has_in) FAIL(WSH_ERR_SYNTAX);
                    p.redir_mode = 1;
                    i++;
                } else if (i + 1 < n && line[i + 1] == '>') {
                    if (st->has_out) FAIL(WSH_ERR_SYNTAX);
                    p.redir_mode = 3;
                    i += 2;
                } else {
                    if (st->has_out) FAIL(WSH_ERR_SYNTAX);
                    p.redir_mode = 2;
                    i++;
                }
                continue;
            }
            if (c == '|') {
                int r = flush_word(&p);
                if (r < 0) FAIL(r);
                if (p.redir_mode || p.si < 0 || p.expect_stage) FAIL(WSH_ERR_SYNTAX);
                p.si = -1;
                p.expect_stage = 1;
                i++;
                continue;
            }
            if (c == ';' || c == '&') {
                int r = flush_word(&p);
                if (r < 0) FAIL(r);
                if (p.redir_mode || p.si < 0) FAIL(WSH_ERR_SYNTAX);
                if (c == '&') out->pipelines[p.pi].background = 1;
                p.pending_sep = WSH_CONT_SEQ;
                p.pi = -1;
                p.si = -1;
                p.expect_stage = 0;
                i++;
                continue;
            }
            if (c == '(' && !p.wb.started && !p.redir_mode && stage_empty(&p)) {
                int r = ensure_stage(&p);
                if (r < 0) FAIL(r);
                struct wsh_stage *st = &out->pipelines[p.pi].stages[p.si];
                int end = scan_group(line, n, i, i, st->subshell_cmd,
                                     WSH_SUBSHELL_LEN);
                if (end < 0) FAIL(WSH_ERR_SYNTAX);
                st->is_subshell = 1;
                i = end;
                if (i < n) {
                    char nx = line[i];
                    if ((nx >= 'A' && nx <= 'Z') || (nx >= 'a' && nx <= 'z') ||
                        nx == '$' || nx == '(')
                        FAIL(WSH_ERR_SYNTAX);
                }
                continue;
            }
            if (c == '$') {
                if (!p.wb.started) {
                    int r = ensure_stage(&p);
                    if (r < 0) FAIL(r);
                }
                if (i + 2 < n && line[i + 1] == '(' && line[i + 2] == '(') {
                    if (out->arith_count >= WSH_SUBST_MAX) FAIL(WSH_ERR_OVERFLOW);
                    int idx = out->arith_count;
                    int end = parse_arith(line, n, i, out->arith_pool[idx], WSH_SUBST_LEN);
                    if (end < 0) FAIL(WSH_ERR_SYNTAX);
                    int r = wb_add_raw_s(&p.wb, 0x02, 0, 0, 1);
                    if (r < 0) FAIL(r);
                    r = wb_add_raw(&p.wb, (char)idx, 0, 0);
                    if (r < 0) FAIL(r);
                    out->arith_count = idx + 1;
                    i = end;
                    continue;
                }
                if (i + 1 < n && line[i + 1] == '(') {
                    if (out->subst_count >= WSH_SUBST_MAX)
                        FAIL(WSH_ERR_OVERFLOW);
                    int idx = out->subst_count;
                    int end = parse_subst(line, n, i, out->subst_pool[idx],
                                          WSH_SUBST_LEN);
                    if (end < 0) FAIL(WSH_ERR_SYNTAX);
                    int r = wb_add_raw_s(&p.wb, 0x01, 0, 0, 1);
                    if (r < 0) FAIL(r);
                    r = wb_add_raw(&p.wb, (char)idx, 0, 0);
                    if (r < 0) FAIL(r);
                    out->subst_count = idx + 1;
                    i = end;
                    continue;
                }
                if (i + 1 < n && line[i + 1] == '{') {
                    if (out->param_count >= WSH_SUBST_MAX) FAIL(WSH_ERR_OVERFLOW);
                    int idx = out->param_count;
                    int end = parse_param(line, n, i, out->param_pool[idx], WSH_SUBST_LEN);
                    if (end < 0) FAIL(WSH_ERR_SYNTAX);
                    int r = wb_add_raw_s(&p.wb, 0x03, 0, 0, 1);
                    if (r < 0) FAIL(r);
                    r = wb_add_raw(&p.wb, (char)idx, 0, 0);
                    if (r < 0) FAIL(r);
                    out->param_count = idx + 1;
                    i = end;
                    continue;
                }
                int dexp = dollar_expands(line, i, n);
                int r = wb_add_raw_s(&p.wb, '$', dexp, 0, dexp ? 1 : 0);
                if (r < 0) FAIL(r);
                i++;
                continue;
            }
            if (c == '`') {
                if (!p.wb.started) {
                    int r = ensure_stage(&p);
                    if (r < 0) FAIL(r);
                }
                if (out->subst_count >= WSH_SUBST_MAX) FAIL(WSH_ERR_OVERFLOW);
                int idx = out->subst_count;
                int end = parse_backtick(line, n, i, out->subst_pool[idx], WSH_SUBST_LEN);
                if (end < 0) FAIL(WSH_ERR_SYNTAX);
                int r = wb_add_raw_s(&p.wb, 0x01, 0, 0, 1);
                if (r < 0) FAIL(r);
                r = wb_add_raw(&p.wb, (char)idx, 0, 0);
                if (r < 0) FAIL(r);
                out->subst_count = idx + 1;
                i = end;
                continue;
            }
            if (c == '*' || c == '?') {
                if (!p.wb.started) {
                    int r = ensure_stage(&p);
                    if (r < 0) FAIL(r);
                }
                int r = wb_add(&p.wb, c, 0, 1);
                if (r < 0) FAIL(r);
                i++;
                continue;
            }
            if (!p.wb.started) {
                int r = ensure_stage(&p);
                if (r < 0) FAIL(r);
            }
            {
                int r = wb_add(&p.wb, c, 0, 0);
                if (r < 0) FAIL(r);
            }
            i++;
            continue;
        } else if (quote == 1) {
            if (c == '\'') { quote = 0; i++; continue; }
            int r = wb_add(&p.wb, c, 0, 0);
            if (r < 0) FAIL(r);
            i++;
            continue;
        } else {
            if (c == '"') { quote = 0; i++; continue; }
            if (c == '\\') {
                i++;
                if (i >= n) FAIL(WSH_ERR_SYNTAX);
                int r = wb_add(&p.wb, line[i++], 0, 0);
                if (r < 0) FAIL(r);
                continue;
            }
            if (c == '$') {
                if (i + 2 < n && line[i + 1] == '(' && line[i + 2] == '(') {
                    if (out->arith_count >= WSH_SUBST_MAX) FAIL(WSH_ERR_OVERFLOW);
                    int idx = out->arith_count;
                    int end = parse_arith(line, n, i, out->arith_pool[idx], WSH_SUBST_LEN);
                    if (end < 0) FAIL(WSH_ERR_SYNTAX);
                    int r = wb_add_raw(&p.wb, 0x02, 0, 0);
                    if (r < 0) FAIL(r);
                    r = wb_add_raw(&p.wb, (char)idx, 0, 0);
                    if (r < 0) FAIL(r);
                    out->arith_count = idx + 1;
                    i = end;
                    continue;
                }
                if (i + 1 < n && line[i + 1] == '(') {
                    if (out->subst_count >= WSH_SUBST_MAX)
                        FAIL(WSH_ERR_OVERFLOW);
                    int idx = out->subst_count;
                    int end = parse_subst(line, n, i, out->subst_pool[idx],
                                          WSH_SUBST_LEN);
                    if (end < 0) FAIL(WSH_ERR_SYNTAX);
                    int r = wb_add_raw(&p.wb, 0x01, 0, 0);
                    if (r < 0) FAIL(r);
                    r = wb_add_raw(&p.wb, (char)idx, 0, 0);
                    if (r < 0) FAIL(r);
                    out->subst_count = idx + 1;
                    i = end;
                    continue;
                }
                if (i + 1 < n && line[i + 1] == '{') {
                    if (out->param_count >= WSH_SUBST_MAX) FAIL(WSH_ERR_OVERFLOW);
                    int idx = out->param_count;
                    int end = parse_param(line, n, i, out->param_pool[idx], WSH_SUBST_LEN);
                    if (end < 0) FAIL(WSH_ERR_SYNTAX);
                    int r = wb_add_raw(&p.wb, 0x03, 0, 0);
                    if (r < 0) FAIL(r);
                    r = wb_add_raw(&p.wb, (char)idx, 0, 0);
                    if (r < 0) FAIL(r);
                    out->param_count = idx + 1;
                    i = end;
                    continue;
                }
                int dexp = dollar_expands(line, i, n);
                int r = wb_add_raw(&p.wb, '$', dexp, 0);
                if (r < 0) FAIL(r);
                i++;
                continue;
            }
            if (c == '`') {
                if (out->subst_count >= WSH_SUBST_MAX) FAIL(WSH_ERR_OVERFLOW);
                int idx = out->subst_count;
                int end = parse_backtick(line, n, i, out->subst_pool[idx], WSH_SUBST_LEN);
                if (end < 0) FAIL(WSH_ERR_SYNTAX);
                int r = wb_add_raw(&p.wb, 0x01, 0, 0);
                if (r < 0) FAIL(r);
                r = wb_add_raw(&p.wb, (char)idx, 0, 0);
                if (r < 0) FAIL(r);
                out->subst_count = idx + 1;
                i = end;
                continue;
            }
            int r = wb_add(&p.wb, c, 0, 0);
            if (r < 0) FAIL(r);
            i++;
            continue;
        }
    }
    if (quote != 0) FAIL(WSH_ERR_SYNTAX);
    {
        int r = flush_word(&p);
        if (r < 0) FAIL(r);
    }
    if (p.redir_mode) FAIL(WSH_ERR_SYNTAX);
    if (p.expect_stage) FAIL(WSH_ERR_SYNTAX);
    if (p.pending_sep == WSH_CONT_AND || p.pending_sep == WSH_CONT_OR) FAIL(WSH_ERR_SYNTAX);
    return 0;
#undef FAIL
}
