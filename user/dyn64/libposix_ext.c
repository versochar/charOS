/* Faz 3.3: paylasimli libc POSIX ekleri — getopt, regex (regex64 sarmali),
 * glob (* ve ? segment eslesmesi, opendir/readdir uzerinden). */
#include "user64/charos64.h"

extern int regex64_compile(const char *pat);
extern int regex64_search_span(int re, const char *s, int *start_out, int *end_out);

char *optarg;
int optind = 1;
int opterr = 1;
int optopt;
static int g_optpos;

int getopt(int argc, char *const argv[], const char *optstring) {
    optarg = NULL;
    if (!argv || !optstring || optind < 1) return -1;
    if (g_optpos == 0) g_optpos = 1;
    if (optind >= argc) return -1;
    const char *arg = argv[optind];
    if (!arg || arg[0] != '-' || arg[1] == 0) return -1;
    if (arg[1] == '-' && arg[2] == 0) { optind++; return -1; }
    char c = arg[g_optpos++];
    if (arg[g_optpos] == 0) { optind++; g_optpos = 1; }
    const char *p = optstring;
    if (*p == ':') p++;
    for (; *p; p++) {
        if (*p != c) continue;
        int need = (p[1] == ':');
        if (!need) return (int)(unsigned char)c;
        if (g_optpos > 1) {
            optarg = (char *)(arg + g_optpos - 1);
            optind++;
            g_optpos = 1;
        } else if (optind < argc) {
            optarg = (char *)argv[optind++];
        } else {
            optopt = (int)(unsigned char)c;
            return '?';
        }
        return (int)(unsigned char)c;
    }
    optopt = (int)(unsigned char)c;
    return '?';
}

int regcomp(regex_t *preg, const char *regex, int cflags) {
    (void)cflags;
    if (!preg || !regex) return 1;
    int r = regex64_compile(regex);
    if (r < 0) return 1;
    preg->re = r;
    int n = 0;
    while (regex[n] && n < 127) { preg->pat[n] = regex[n]; n++; }
    preg->pat[n] = 0;
    return 0;
}
int regexec(const regex_t *preg, const char *string, usize nmatch,
            regmatch_t *pmatch, int eflags) {
    (void)eflags;
    if (!preg || !string) return REG_NOMATCH;
    int st = 0, en = 0;
    int r = regex64_search_span(preg->re, string, &st, &en);
    if (r != 0) return REG_NOMATCH;
    if (nmatch > 0 && pmatch) {
        pmatch[0].rm_so = st;
        pmatch[0].rm_eo = en;
        for (usize i = 1; i < nmatch; i++) { pmatch[i].rm_so = -1; pmatch[i].rm_eo = -1; }
    }
    return 0;
}
void regfree(regex_t *preg) { if (preg) preg->re = -1; }

static int glob_match(const char *p, const char *s) {
    while (*p) {
        if (*p == '*') {
            p++;
            if (!*p) return 1;
            while (*s) { if (glob_match(p, s)) return 1; s++; }
            return 0;
        }
        if (!*s) return 0;
        if (*p == '?' || *p == *s) { p++; s++; continue; }
        return 0;
    }
    return *s == 0;
}

int glob(const char *pattern, int flags, int (*errfunc)(const char *, int),
         glob_t *pglob) {
    (void)errfunc;
    if (!pattern || !pglob) return GLOB_NOMATCH;
    pglob->gl_pathc = 0;
    pglob->gl_pathv = NULL;
    pglob->gl_offs = 0;
    char dir[128], leaf[128];
    int slash = -1;
    for (int i = 0; pattern[i]; i++) if (pattern[i] == '/') slash = i;
    if (slash < 0) { dir[0] = '.'; dir[1] = 0; leaf[0] = 0; }
    else if (slash == 0) { dir[0] = '/'; dir[1] = 0; }
    else {
        int n = slash < 127 ? slash : 127;
        for (int i = 0; i < n; i++) dir[i] = pattern[i];
        dir[n] = 0;
    }
    const char *lf = slash < 0 ? pattern : pattern + slash + 1;
    int li = 0;
    while (lf[li] && li < 127) { leaf[li] = lf[li]; li++; }
    leaf[li] = 0;
    int has_wild = 0;
    for (int i = 0; leaf[i]; i++) if (leaf[i] == '*' || leaf[i] == '?') has_wild = 1;
    if (!has_wild) {
        struct stat st;
        if (u_stat(pattern, &st) != 0) return GLOB_NOMATCH;
        char **v = (char **)malloc(2 * sizeof(char *));
        if (!v) return 1;
        usize plen = strlen(pattern) + 1;
        char *cp = (char *)malloc(plen);
        if (!cp) { free(v); return 1; }
        memcpy(cp, pattern, plen);
        v[0] = cp; v[1] = NULL;
        pglob->gl_pathv = v; pglob->gl_pathc = 1;
        return 0;
    }
    DIR *d = opendir(dir);
    if (!d) return GLOB_NOMATCH;
    char **list = (char **)malloc(65 * sizeof(char *));
    if (!list) { closedir(d); return 1; }
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < 64) {
        if (de->d_name[0] == '.' && (de->d_name[1] == 0 ||
            (de->d_name[1] == '.' && de->d_name[2] == 0))) continue;
        if (!glob_match(leaf, de->d_name)) continue;
        char full[256];
        int oi = 0;
        if (slash >= 0) {
            for (int i = 0; dir[i] && oi < 250; i++) full[oi++] = dir[i];
            if (oi == 0 || full[oi - 1] != '/') full[oi++] = '/';
        }
        for (int i = 0; de->d_name[i] && oi < 254; i++) full[oi++] = de->d_name[i];
        full[oi] = 0;
        char *cp = (char *)malloc((usize)oi + 1);
        if (!cp) continue;
        memcpy(cp, full, (usize)oi + 1);
        list[n++] = cp;
    }
    closedir(d);
    if (n == 0) { free(list); return GLOB_NOMATCH; }
    if (!(flags & GLOB_NOSORT)) {
        for (int i = 1; i < n; i++) {
            char *key = list[i]; int j = i - 1;
            while (j >= 0 && strcmp(list[j], key) > 0) { list[j + 1] = list[j]; j--; }
            list[j + 1] = key;
        }
    }
    list[n] = NULL;
    pglob->gl_pathv = list;
    pglob->gl_pathc = (usize)n;
    return 0;
}
void globfree(glob_t *pglob) {
    if (!pglob || !pglob->gl_pathv) return;
    for (usize i = 0; i < pglob->gl_pathc; i++) free(pglob->gl_pathv[i]);
    free(pglob->gl_pathv);
    pglob->gl_pathv = NULL;
    pglob->gl_pathc = 0;
}
