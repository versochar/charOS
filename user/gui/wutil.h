#ifndef WUTIL_H
#define WUTIL_H

static inline int wu_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}
static inline int wu_split(char *buf, char *argv[], int max) {
    int argc = 0, i = 0;
    while (buf[i]) {
        while (buf[i] && wu_space(buf[i])) i++;
        if (!buf[i]) break;
        if (argc < max) argv[argc++] = buf + i;
        while (buf[i] && !wu_space(buf[i])) i++;
        if (buf[i]) buf[i++] = 0;
    }
    return argc;
}
#ifdef CHAROS_DYN_PORT
extern const char *g_dyn_argline;
static inline void wu_copy_args(char *dst, int cap) {
    const char *a = g_dyn_argline ? g_dyn_argline : "";
    int i = 0;
    while (a[i] && i < cap - 1) { dst[i] = a[i]; i++; }
    dst[i] = 0;
}
#else
static inline void wu_copy_args(char *dst, int cap) {
    const char *a = (const char *)(unsigned long)U_GUI_ARG_VA;
    if (!a) a = "";
    int i = 0;
    while (a[i] && i < cap - 1) { dst[i] = a[i]; i++; }
    dst[i] = 0;
}
#endif
static inline void wu_copy(char *dst, int cap, const char *src) {
    int i = 0;
    if (!src) { if (cap > 0) dst[0] = 0; return; }
    while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}
static inline long wu_long(const char *s) {
    long v = 0; int neg = 0;
    while (*s && wu_space(*s)) s++;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}
static inline int wu_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static inline void wu_resolve(const char *in, char *out, int cap) {
    if (!in || !in[0]) { out[0] = 0; return; }
    if (in[0] == '/') { wu_copy(out, cap, in); return; }
    char cwd[128];
    if (u_getcwd(cwd, sizeof(cwd)) <= 0) { wu_copy(out, cap, in); return; }
    int o = 0;
    while (cwd[o] && o < cap - 1) { out[o] = cwd[o]; o++; }
    if (o > 0 && out[o - 1] != '/' && o < cap - 1) out[o++] = '/';
    int i = 0;
    while (in[i] && o < cap - 1) out[o++] = in[i++];
    out[o] = 0;
}
static inline void wu_err(const char *s) {
    if (s) (void)u_write_fd(2, s, u_strlen(s));
}
static inline int wu_contains(const char *hay, const char *needle) {
    if (!needle[0]) return 1;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] == needle[j]) j++;
        if (!needle[j]) return 1;
    }
    return 0;
}

#endif
