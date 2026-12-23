/* Faz 3.4: wawk — AWK alt kumesi (dinamik PIE).
 * Destek: -F ayrac, desen ifadeleri (karsilastirma/aritmetik), {print ...},
 * {printf ...}, NR/NF/$0..$NF, length/substr/toupper/tolower/index/int.
 * Sinir: kullanici degiskeni, dizi, dongu, regex deseni, getline yoktur. */
#include "user64/charos64.h"

#define AW_LINE 1024
#define AW_FIELDS 64
#define AW_FIELD 128
#define AW_PROG 768

struct aval {
    int num;
    long n;
    char s[192];
};

static char g_line[AW_LINE];
static char g_fields[AW_FIELDS][AW_FIELD];
static int g_nf;
static long g_nr;
static const char *g_filename;
static char g_fs[16] = " ";
static const char *g_ofs = " ";
static const char *g_ors = "\n";
static const char *g_p;
static char g_progbuf[AW_PROG];
static char g_action[AW_PROG];

static struct aval v_num(long n)
{
    struct aval v;
    v.num = 1;
    v.n = n;
    snprintf(v.s, sizeof(v.s), "%ld", n);
    return v;
}

static int parse_num_full(const char *s, long *out)
{
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) return 0;
    char *end = 0;
    long v = strtol(s, &end, 10);
    if (end == s) return 0;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
    if (*end) return 0;
    *out = v;
    return 1;
}

static struct aval v_str(const char *s)
{
    struct aval v;
    if (!s) s = "";
    int i = 0;
    while (s[i] && i < (int)sizeof(v.s) - 1) { v.s[i] = s[i]; i++; }
    v.s[i] = 0;
    v.num = parse_num_full(v.s, &v.n);
    return v;
}

static long to_long(struct aval v)
{
    if (v.num) return v.n;
    long n = 0;
    (void)parse_num_full(v.s, &n);
    return n;
}

static int truthy(struct aval v)
{
    if (v.num) return v.n != 0;
    return v.s[0] != 0;
}

static void skip_ws(void)
{
    while (*g_p == ' ' || *g_p == '\t' || *g_p == '\r' || *g_p == '\n') g_p++;
}

static struct aval parse_expr(void);

static struct aval field_val(long idx)
{
    if (idx == 0) return v_str(g_line);
    if (idx < 0 || idx > g_nf) return v_str("");
    return v_str(g_fields[idx - 1]);
}

static int ident_char(char c, int first)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') return 1;
    if (!first && c >= '0' && c <= '9') return 1;
    return 0;
}

static void read_ident(char *name, int cap)
{
    int n = 0;
    while (ident_char(*g_p, n == 0)) {
        if (n < cap - 1) name[n] = *g_p;
        g_p++;
        n++;
    }
    name[n < cap ? n : cap - 1] = 0;
}

static struct aval lookup_var(const char *name)
{
    if (!strcmp(name, "NR")) return v_num(g_nr);
    if (!strcmp(name, "NF")) return v_num(g_nf);
    if (!strcmp(name, "FS")) return v_str(g_fs);
    if (!strcmp(name, "OFS")) return v_str(g_ofs);
    if (!strcmp(name, "ORS")) return v_str(g_ors);
    if (!strcmp(name, "FILENAME")) return v_str(g_filename ? g_filename : "-");
    return v_num(0);
}

static struct aval parse_primary(void)
{
    skip_ws();
    if (*g_p == '(') {
        g_p++;
        struct aval v = parse_expr();
        skip_ws();
        if (*g_p == ')') g_p++;
        return v;
    }
    if (*g_p == '"') {
        g_p++;
        char buf[192];
        int n = 0;
        while (*g_p && *g_p != '"') {
            char c = *g_p++;
            if (c == '\\' && *g_p) {
                char e = *g_p++;
                if (e == 'n') c = '\n';
                else if (e == 't') c = '\t';
                else if (e == 'r') c = '\r';
                else c = e;
            }
            if (n < (int)sizeof(buf) - 1) buf[n++] = c;
        }
        if (*g_p == '"') g_p++;
        buf[n] = 0;
        return v_str(buf);
    }
    if (*g_p == '$') {
        g_p++;
        skip_ws();
        long idx = 0;
        if (*g_p == '(') {
            g_p++;
            struct aval iv = parse_expr();
            skip_ws();
            if (*g_p == ')') g_p++;
            idx = to_long(iv);
        } else if (*g_p >= '0' && *g_p <= '9') {
            char *end = 0;
            idx = strtol(g_p, &end, 10);
            g_p = end;
        } else if (ident_char(*g_p, 1)) {
            char nm[32];
            read_ident(nm, sizeof(nm));
            idx = to_long(lookup_var(nm));
        }
        return field_val(idx);
    }
    if (*g_p >= '0' && *g_p <= '9') {
        char *end = 0;
        long n = strtol(g_p, &end, 10);
        g_p = end;
        return v_num(n);
    }
    if (ident_char(*g_p, 1)) {
        char name[32];
        read_ident(name, sizeof(name));
        skip_ws();
        if (*g_p == '(') {
            g_p++;
            if (!strcmp(name, "length")) {
                skip_ws();
                long ln;
                if (*g_p == ')') {
                    ln = (long)strlen(g_line);
                } else {
                    struct aval a = parse_expr();
                    ln = (long)strlen(a.s);
                }
                skip_ws();
                if (*g_p == ')') g_p++;
                return v_num(ln);
            }
            if (!strcmp(name, "substr")) {
                struct aval s = parse_expr();
                skip_ws();
                if (*g_p == ',') g_p++;
                struct aval m = parse_expr();
                long start = to_long(m);
                long count = 1;
                skip_ws();
                if (*g_p == ',') {
                    g_p++;
                    struct aval n = parse_expr();
                    count = to_long(n);
                }
                skip_ws();
                if (*g_p == ')') g_p++;
                char buf[192];
                int sl = (int)strlen(s.s);
                if (start < 1) start = 1;
                if (count < 0) count = 0;
                int idx = (int)start - 1;
                int k = 0;
                while (idx < sl && k < count && k < (int)sizeof(buf) - 1)
                    buf[k++] = s.s[idx++];
                buf[k] = 0;
                return v_str(buf);
            }
            if (!strcmp(name, "toupper") || !strcmp(name, "tolower") ||
                !strcmp(name, "int")) {
                struct aval a = parse_expr();
                skip_ws();
                if (*g_p == ')') g_p++;
                if (!strcmp(name, "int")) return v_num(to_long(a));
                char buf[192];
                int i = 0;
                while (a.s[i] && i < (int)sizeof(buf) - 1) {
                    buf[i] = (name[0] == 't' && name[1] == 'o' && name[2] == 'u')
                                 ? (char)toupper((u8)a.s[i])
                                 : (char)tolower((u8)a.s[i]);
                    i++;
                }
                buf[i] = 0;
                return v_str(buf);
            }
            if (!strcmp(name, "index")) {
                struct aval s = parse_expr();
                skip_ws();
                if (*g_p == ',') g_p++;
                struct aval t = parse_expr();
                skip_ws();
                if (*g_p == ')') g_p++;
                char *m = strstr(s.s, t.s);
                return v_num(m ? (long)(m - s.s) + 1 : 0);
            }
            /* bilinmeyen islev: argumanlari yut */
            int depth = 1;
            while (*g_p && depth > 0) {
                if (*g_p == '(') depth++;
                else if (*g_p == ')') depth--;
                g_p++;
            }
            return v_num(0);
        }
        return lookup_var(name);
    }
    return v_str("");
}

static struct aval parse_unary(void)
{
    skip_ws();
    if (*g_p == '-') {
        g_p++;
        struct aval v = parse_unary();
        return v_num(-to_long(v));
    }
    if (*g_p == '+') {
        g_p++;
        return parse_unary();
    }
    return parse_primary();
}

static struct aval parse_term(void)
{
    struct aval l = parse_unary();
    for (;;) {
        skip_ws();
        char op = *g_p;
        if (op != '*' && op != '/' && op != '%') break;
        g_p++;
        struct aval r = parse_unary();
        long a = to_long(l), b = to_long(r);
        if (op == '*') l = v_num(a * b);
        else if (op == '/') l = v_num(b == 0 ? 0 : a / b);
        else l = v_num(b == 0 ? 0 : a % b);
    }
    return l;
}

static struct aval parse_add(void)
{
    struct aval l = parse_term();
    for (;;) {
        skip_ws();
        char op = *g_p;
        if (op != '+' && op != '-') break;
        g_p++;
        struct aval r = parse_term();
        long a = to_long(l), b = to_long(r);
        l = v_num(op == '+' ? a + b : a - b);
    }
    return l;
}

static struct aval parse_cmp(void)
{
    struct aval l = parse_add();
    skip_ws();
    int op = 0;
    if (g_p[0] == '=' && g_p[1] == '=') { op = 1; g_p += 2; }
    else if (g_p[0] == '!' && g_p[1] == '=') { op = 2; g_p += 2; }
    else if (g_p[0] == '<' && g_p[1] == '=') { op = 3; g_p += 2; }
    else if (g_p[0] == '>' && g_p[1] == '=') { op = 4; g_p += 2; }
    else if (g_p[0] == '<') { op = 5; g_p++; }
    else if (g_p[0] == '>') { op = 6; g_p++; }
    if (!op) return l;
    struct aval r = parse_add();
    int c;
    if (l.num && r.num) {
        long a = l.n, b = r.n;
        c = a < b ? -1 : (a > b ? 1 : 0);
    } else {
        c = strcmp(l.s, r.s);
    }
    int res = 0;
    if (op == 1) res = c == 0;
    else if (op == 2) res = c != 0;
    else if (op == 3) res = c <= 0;
    else if (op == 4) res = c >= 0;
    else if (op == 5) res = c < 0;
    else if (op == 6) res = c > 0;
    return v_num(res);
}

static struct aval parse_expr(void)
{
    return parse_cmp();
}

static void reset_parser(const char *s)
{
    g_p = s;
    skip_ws();
}

static void print_value(struct aval v)
{
    fputs(v.s, stdout);
}

static void do_printf(int nargs, struct aval *args)
{
    const char *fmt = args[0].s;
    int ai = 1;
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { fputc(*p, stdout); continue; }
        p++;
        if (*p == '%') { fputc('%', stdout); continue; }
        int lng = 0;
        if (*p == 'l') { lng = 1; p++; }
        char spec = *p;
        if (!spec) break;
        struct aval v = ai < nargs ? args[ai++] : v_num(0);
        if (spec == 's') {
            fputs(v.s, stdout);
        } else if (spec == 'd' || spec == 'i') {
            printf("%ld", to_long(v));
        } else if (spec == 'u') {
            printf("%lu", (unsigned long)to_long(v));
        } else if (spec == 'x') {
            printf("%lx", (unsigned long)to_long(v));
        } else if (spec == 'X') {
            printf("%lX", (unsigned long)to_long(v));
        } else {
            fputc('%', stdout);
            if (lng) fputc('l', stdout);
            fputc(spec, stdout);
        }
    }
}

static void eval_stmt(char *stmt)
{
    reset_parser(stmt);
    skip_ws();
    if (!strncmp(g_p, "print", 5) && (g_p[5] == 0 || isspace((u8)g_p[5]))) {
        g_p += 5;
        skip_ws();
        if (!*g_p) {
            print_value(field_val(0));
            fputs(g_ors, stdout);
            return;
        }
        int first = 1;
        while (*g_p) {
            struct aval v = parse_expr();
            if (!first) fputs(g_ofs, stdout);
            print_value(v);
            first = 0;
            skip_ws();
            if (*g_p == ',') { g_p++; skip_ws(); continue; }
            break;
        }
        fputs(g_ors, stdout);
        return;
    }
    if (!strncmp(g_p, "printf", 6) && (g_p[6] == 0 || isspace((u8)g_p[6]))) {
        g_p += 6;
        struct aval args[12];
        int n = 0;
        while (*g_p && n < 12) {
            skip_ws();
            if (!*g_p) break;
            args[n++] = parse_expr();
            skip_ws();
            if (*g_p == ',') { g_p++; continue; }
            break;
        }
        if (n > 0) do_printf(n, args);
        return;
    }
    /* ifade ifadesi: degeri yut */
    (void)parse_expr();
}

static void run_action(void)
{
    char *p = g_action;
    while (*p) {
        while (*p == ';' || *p == '\n' || *p == '\r' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *start = p;
        int depth = 0, instr = 0;
        while (*p) {
            char c = *p;
            if (instr) {
                if (c == '\\' && p[1]) p += 2;
                else { if (c == '"') instr = 0; p++; }
            } else if (c == '"') { instr = 1; p++; }
            else if (c == '(') { depth++; p++; }
            else if (c == ')') { if (depth > 0) depth--; p++; }
            else if ((c == ';' || c == '\n') && depth == 0) break;
            else p++;
        }
        char saved = *p;
        *p = 0;
        eval_stmt(start);
        if (saved) p++;
    }
}

static void split_fields(void)
{
    g_nf = 0;
    if (!g_line[0]) return;
    if (g_fs[0] == ' ' && g_fs[1] == 0) {
        const char *p = g_line;
        while (*p) {
            while (*p && isspace((u8)*p)) p++;
            if (!*p) break;
            const char *s = p;
            while (*p && !isspace((u8)*p)) p++;
            if (g_nf >= AW_FIELDS) break;
            int n = (int)(p - s);
            if (n > AW_FIELD - 1) n = AW_FIELD - 1;
            memcpy(g_fields[g_nf], s, (usize)n);
            g_fields[g_nf][n] = 0;
            g_nf++;
        }
        return;
    }
    char sep = g_fs[0];
    const char *s = g_line;
    for (;;) {
        const char *e = s;
        while (*e && *e != sep) e++;
        if (g_nf < AW_FIELDS) {
            int n = (int)(e - s);
            if (n > AW_FIELD - 1) n = AW_FIELD - 1;
            memcpy(g_fields[g_nf], s, (usize)n);
            g_fields[g_nf][n] = 0;
            g_nf++;
        }
        if (!*e) break;
        s = e + 1;
    }
}

static int awk_main(int argc, char **argv)
{
    const char *prog = 0;
    char *files[16];
    int nfiles = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-F")) {
            if (i + 1 >= argc) return 2;
            const char *fs = argv[++i];
            int n = 0;
            while (fs[n] && n < (int)sizeof(g_fs) - 1) { g_fs[n] = fs[n]; n++; }
            g_fs[n] = 0;
        } else if (a[0] == '-' && a[1] == 'F' && a[2]) {
            int n = 0;
            while (a[2 + n] && n < (int)sizeof(g_fs) - 1) { g_fs[n] = a[2 + n]; n++; }
            g_fs[n] = 0;
        } else if (!prog) {
            prog = a;
        } else if (nfiles < 16) {
            files[nfiles++] = argv[i];
        } else {
            return 2;
        }
    }
    if (!prog) {
        fprintf(stderr, "wawk: program yok\n");
        return 2;
    }
    int pn = 0;
    while (prog[pn] && pn < AW_PROG - 1) { g_progbuf[pn] = prog[pn]; pn++; }
    g_progbuf[pn] = 0;

    char *pattern = 0;
    char *lb = strchr(g_progbuf, '{');
    char *rb = strrchr(g_progbuf, '}');
    if (lb && rb && rb > lb) {
        *lb = 0;
        *rb = 0;
        pattern = g_progbuf;
        int an = 0;
        while (lb[1 + an] && an < AW_PROG - 1) { g_action[an] = lb[1 + an]; an++; }
        g_action[an] = 0;
    } else {
        pattern = g_progbuf;
        g_action[0] = 0;
    }

    if (nfiles == 0) files[nfiles++] = (char *)"-";
    for (int fi = 0; fi < nfiles; fi++) {
        FILE *f = stdout;
        if (strcmp(files[fi], "-") != 0) {
            f = fopen(files[fi], "r");
            if (!f) {
                fprintf(stderr, "wawk: %s acilamadi\n", files[fi]);
                return 1;
            }
        }
        g_filename = files[fi];
        while (fgets(g_line, sizeof(g_line), f)) {
            int len = (int)strlen(g_line);
            while (len > 0 && (g_line[len - 1] == '\n' || g_line[len - 1] == '\r'))
                g_line[--len] = 0;
            g_nr++;
            split_fields();
            int match = 1;
            if (pattern) {
                reset_parser(pattern);
                if (*g_p) {
                    struct aval v = parse_expr();
                    match = truthy(v);
                }
            }
            if (!match) continue;
            if (g_action[0]) run_action();
            else {
                print_value(field_val(0));
                fputs(g_ors, stdout);
            }
        }
        if (f != stdout) fclose(f);
    }
    return 0;
}

void _start(long argc, char **argv, char **envp)
{
    (void)envp;
    u_exit(awk_main((int)argc, argv));
}
