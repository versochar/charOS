/* 31AS: charOS-64 freestanding POSIX libc — string/ctype/stdlib/malloc/
 * stdio/printf/dirent/socket/unistd. Ring3, -nostdlib, -fno-builtin. */
#include "user64/charos64.h"

/* ------------------------- string / memory ------------------------- */
void *memcpy(void *d, const void *s, usize n) {
    u8 *a = (u8 *)d; const u8 *b = (const u8 *)s;
    for (usize i = 0; i < n; i++) a[i] = b[i];
    return d;
}
void *memmove(void *d, const void *s, usize n) {
    u8 *a = (u8 *)d; const u8 *b = (const u8 *)s;
    if (a < b) for (usize i = 0; i < n; i++) a[i] = b[i];
    else if (a > b) for (usize i = n; i > 0; i--) a[i - 1] = b[i - 1];
    return d;
}
void *memset(void *d, int c, usize n) {
    u8 *a = (u8 *)d;
    for (usize i = 0; i < n; i++) a[i] = (u8)c;
    return d;
}
int memcmp(const void *a, const void *b, usize n) {
    const u8 *x = (const u8 *)a, *y = (const u8 *)b;
    for (usize i = 0; i < n; i++) if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    return 0;
}
usize strlen(const char *s) { usize n = 0; while (s && s[n]) n++; return n; }
usize strnlen(const char *s, usize n) { usize i = 0; while (s && i < n && s[i]) i++; return i; }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(u8)*a - (int)(u8)*b;
}
int strncmp(const char *a, const char *b, usize n) {
    for (usize i = 0; i < n; i++) {
        if (a[i] != b[i] || !a[i]) return (int)(u8)a[i] - (int)(u8)b[i];
    }
    return 0;
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++) != 0) {} return r; }
char *strncpy(char *d, const char *s, usize n) {
    usize i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
char *strcat(char *d, const char *s) { char *r = d; while (*d) d++; while ((*d++ = *s++) != 0) {} return r; }
char *strncat(char *d, const char *s, usize n) {
    char *r = d; while (*d) d++;
    usize i = 0; for (; i < n && s[i]; i++) d[i] = s[i];
    d[i] = 0; return r;
}
char *strchr(const char *s, int c) {
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; }
}
char *strrchr(const char *s, int c) {
    const char *last = NULL;
    for (;; s++) { if (*s == (char)c) last = s; if (!*s) return (char *)last; }
}
char *strstr(const char *h, const char *n) {
    if (!*n) return (char *)h;
    for (; *h; h++) {
        usize i = 0; while (n[i] && h[i] == n[i]) i++;
        if (!n[i]) return (char *)h;
    }
    return NULL;
}
char *strdup(const char *s) {
    usize n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}
int abs(int x) { return x < 0 ? -x : x; }
int atoi(const char *s) { return (int)strtol(s, NULL, 10); }
long atol(const char *s) { return strtol(s, NULL, 10); }
long strtol(const char *s, char **end, int base) {
    if (!s) return 0;
    while (isspace((u8)*s)) s++;
    int neg = 0; if (*s == '-' || *s == '+') { neg = (*s == '-'); s++; }
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; base = 16; }
    else if (base == 0) base = s[0] == '0' ? 8 : 10;
    long v = 0; int any = 0;
    for (;;) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'z') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') d = *s - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d; any = 1; s++;
    }
    if (end) *end = any ? (char *)s : (char *)(s);
    return neg ? -v : v;
}
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int toupper(int c) { return islower(c) ? c - 32 : c; }
int tolower(int c) { return isupper(c) ? c + 32 : c; }

/* ------------------------- malloc / heap ------------------------- */
/* Heap tabani calisma zamaninda u_brk(0) ile secilir: erken BSP kullanici
 * gorevi 0x40014000, GUI gorevleri 0x40100000 tabanindadir. */
typedef struct mblk {
    u64 size;
    struct mblk *next;
    u64 free;
    u64 magic;
} mblk;
#define MBLK_MAGIC 0x6D626C6B36344653ULL
#define MBLK_HDR ((usize)sizeof(mblk))
static mblk *mfirst;
static u64 mh_start, mh_end, mh_limit;
static volatile int mlock;
static void m_lock(void) {
    while (__atomic_exchange_n(&mlock, 1, __ATOMIC_ACQUIRE)) u_yield();
}
static void m_unlock(void) {
    __atomic_store_n(&mlock, 0, __ATOMIC_RELEASE);
}
static int minit(void) {
    if (mfirst) return 0;
    u64 base = (u64)u_brk(0);
    if (base < 0x40010000ULL || base >= 0x40F00000ULL) return -1;
    mh_limit = (base >= 0x40100000ULL) ? 0x40FFF000ULL : 0x40100000ULL;
    if ((u64)u_brk((void *)base) != (long)base) return -1;
    mh_start = base; mh_end = base; mfirst = NULL;
    return 0;
}
static mblk *m_grow(usize need) {
    if (minit() != 0) return NULL;
    u64 want = need + MBLK_HDR;
    u64 newend = (mh_end + want + 4095ULL) & ~4095ULL;
    if (newend <= mh_end || newend > mh_limit) return NULL;
    if ((u64)u_brk((void *)newend) != (u64)(long)newend) return NULL;
    mblk *b = (mblk *)mh_end;
    b->size = newend - mh_end - MBLK_HDR;
    b->next = NULL; b->free = 1; b->magic = MBLK_MAGIC;
    if (!mfirst) mfirst = b;
    else { mblk *t = mfirst; while (t->next) t = t->next; t->next = b; }
    mh_end = newend;
    return b;
}
static void m_split(mblk *b, usize need) {
    if (b->size >= need + MBLK_HDR + 16) {
        mblk *n = (mblk *)((u8 *)b + MBLK_HDR + need);
        n->size = b->size - need - MBLK_HDR;
        n->next = b->next; n->free = 1; n->magic = MBLK_MAGIC;
        b->size = need; b->next = n;
    }
}
static void *malloc_raw(usize n) {
    if (n == 0) n = 1;
    n = (n + 15UL) & ~15UL;
    mblk *b = mfirst;
    for (; b; b = b->next) {
        if (b->free && b->size >= n) { b->free = 0; m_split(b, n); return (u8 *)b + MBLK_HDR; }
    }
    b = m_grow(n);
    if (!b) return NULL;
    b->free = 0; m_split(b, n);
    return (u8 *)b + MBLK_HDR;
}
static void free_raw(void *p) {
    if (!p) return;
    mblk *b = (mblk *)((u8 *)p - MBLK_HDR);
    if (b->magic != MBLK_MAGIC) return;
    b->free = 1;
    /* komsu bloklarla birlestir */
    for (mblk *t = mfirst; t; t = t->next) {
        if (t->free && t->next && t->next->free &&
            (u8 *)t + MBLK_HDR + t->size == (u8 *)t->next) {
            t->size += MBLK_HDR + t->next->size;
            t->next = t->next->next;
            /* basa don ki zincirlesin */
            t = mfirst;
            if (!t) break;
        }
    }
}
void *malloc(usize n) {
    m_lock();
    void *p = malloc_raw(n);
    m_unlock();
    return p;
}
void free(void *p) {
    if (!p) return;
    m_lock();
    free_raw(p);
    m_unlock();
}
void *calloc(usize nmemb, usize size) {
    usize total = nmemb * size;
    if (size && total / size != nmemb) return NULL;
    void *p = malloc(total); if (p) memset(p, 0, total); return p;
}
void *realloc(void *p, usize n) {
    if (!p) return malloc(n);
    if (n == 0) { free(p); return NULL; }
    m_lock();
    mblk *b = (mblk *)((u8 *)p - MBLK_HDR);
    if (b->magic != MBLK_MAGIC) { m_unlock(); return NULL; }
    if (b->size >= n) {
        m_split(b, (n + 15UL) & ~15UL);
        m_unlock();
        return p;
    }
    void *np = malloc_raw(n);
    if (!np) { m_unlock(); return NULL; }
    memcpy(np, p, b->size);
    free_raw(p);
    m_unlock();
    return np;
}
/* qsort: basit yigin uzerinde insertion sort (kucuk/orta diziler icin) */
void qsort(void *base, usize nmemb, usize size, int (*cmp)(const void *, const void *)) {
    u8 *a = (u8 *)base;
    for (usize i = 1; i < nmemb; i++) {
        for (usize j = i; j > 0; j--) {
            u8 *x = a + (j - 1) * size, *y = a + j * size;
            if (cmp(x, y) <= 0) break;
            for (usize k = 0; k < size; k++) { u8 t = x[k]; x[k] = y[k]; y[k] = t; }
        }
    }
}
void *bsearch(const void *key, const void *base, usize nmemb, usize size,
              int (*cmp)(const void *, const void *)) {
    const u8 *a = (const u8 *)base; usize lo = 0, hi = nmemb;
    while (lo < hi) {
        usize mid = lo + (hi - lo) / 2;
        int c = cmp(key, a + mid * size);
        if (c == 0) return (void *)(a + mid * size);
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return NULL;
}
/* atexit + exit */
#define ATEXIT_MAX 16
static void (*atexit_fns[ATEXIT_MAX])(void);
static int atexit_n;
int atexit(void (*fn)(void)) {
    if (!fn || atexit_n >= ATEXIT_MAX) return -1;
    atexit_fns[atexit_n++] = fn; return 0;
}
void exit(int code) {
    while (atexit_n > 0) { void (*f)(void) = atexit_fns[--atexit_n]; if (f) f(); }
    u_exit(code);
    for (;;) {}
}
void abort(void) { u_exit(134); for (;;) {} }
char **environ;
char *getenv(const char *name) {
    if (!name || !name[0] || !environ) return NULL;
    usize nl = strlen(name);
    for (char **e = environ; *e; e++) {
        if (!strncmp(*e, name, nl) && (*e)[nl] == '=') return *e + nl + 1;
    }
    return NULL;
}
static unsigned long rng = 0x12345678UL;
long random(void) { rng = rng * 1103515245UL + 12345UL; return (long)((rng >> 16) & 0x7FFF); }
void srandom(unsigned long seed) { rng = seed ? seed : 1; }

/* ------------------------- stdio / printf ------------------------- */
struct ufile {
    int fd;
    int eof, err;
    int pushback;
    int has_pushback;
};
static struct ufile f_stdin = { 0, 0, 0, 0, 0 };
static struct ufile f_stdout = { 1, 0, 0, 0, 0 };
static struct ufile f_stderr = { 2, 0, 0, 0, 0 };
FILE *stdin = &f_stdin;
FILE *stdout = &f_stdout;
FILE *stderr = &f_stderr;

FILE *fopen(const char *path, const char *mode) {
    if (!path || !mode) return NULL;
    int flags = O_RDONLY;
    if (mode[0] == 'w') flags = O_WRONLY | O_CREAT | O_TRUNC;
    else if (mode[0] == 'a') flags = O_WRONLY | O_CREAT | O_APPEND;
    else if (mode[0] == 'r') flags = O_RDONLY;
    else return NULL;
    if (strchr(mode, '+')) flags = (flags & ~3) | O_RDWR;
    int fd = (int)u_open(path, flags);
    if (fd < 0) return NULL;
    FILE *f = (FILE *)malloc(sizeof(FILE));
    if (!f) { u_close(fd); return NULL; }
    f->fd = fd; f->eof = 0; f->err = 0; f->pushback = 0; f->has_pushback = 0;
    return f;
}
int fclose(FILE *f) {
    if (!f) return -1;
    int r = (f->fd > 2) ? (int)u_close(f->fd) : 0;
    if (f->fd > 2) free(f);
    return r;
}
usize fread(void *ptr, usize size, usize nmemb, FILE *f) {
    if (!f || !ptr || size == 0 || nmemb == 0) return 0;
    usize total = size * nmemb; u8 *p = (u8 *)ptr; usize got = 0;
    if (f->has_pushback) {
        p[got++] = (u8)f->pushback; f->has_pushback = 0;
    }
    while (got < total) {
        long r = read(f->fd, p + got, total - got);
        if (r <= 0) { if (r == 0) f->eof = 1; else f->err = 1; break; }
        got += (usize)r;
    }
    return got / size;
}
usize fwrite(const void *ptr, usize size, usize nmemb, FILE *f) {
    if (!f || !ptr || size == 0 || nmemb == 0) return 0;
    usize total = size * nmemb; const u8 *p = (const u8 *)ptr; usize put = 0;
    while (put < total) {
        long r = write(f->fd, p + put, total - put);
        if (r <= 0) { f->err = 1; break; }
        put += (usize)r;
    }
    return put / size;
}
int fgetc(FILE *f) {
    if (!f) return -1;
    if (f->has_pushback) { f->has_pushback = 0; return f->pushback; }
    u8 c; long r = read(f->fd, &c, 1);
    if (r == 0) { f->eof = 1; return -1; }
    if (r < 0) { f->err = 1; return -1; }
    return (int)c;
}
int getc(FILE *f) { return fgetc(f); }
int ungetc(int c, FILE *f) {
    if (!f || c < 0) return -1;
    f->pushback = c; f->has_pushback = 1; f->eof = 0; return c;
}
int fputc(int c, FILE *f) {
    if (!f) return -1;
    u8 b = (u8)c;
    long r = write(f->fd, &b, 1);
    if (r != 1) { f->err = 1; return -1; }
    return c;
}
int putc(int c, FILE *f) { return fputc(c, f); }
char *fgets(char *s, int size, FILE *f) {
    if (!s || size <= 0 || !f) return NULL;
    int i = 0;
    while (i < size - 1) {
        int c = fgetc(f);
        if (c < 0) { if (i == 0) return NULL; break; }
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    s[i] = 0; return s;
}
int fputs(const char *s, FILE *f) {
    usize n = strlen(s); if (!n) return 0;
    usize w = fwrite(s, 1, n, f); return w == n ? 0 : -1;
}
int fseek(FILE *f, long off, int whence) {
    if (!f) return -1;
    f->has_pushback = 0; f->eof = 0;
    return u_lseek(f->fd, off, whence) < 0 ? -1 : 0;
}
long ftell(FILE *f) { return f ? u_lseek(f->fd, 0, SEEK_CUR) : -1; }
void rewind(FILE *f) { if (f) (void)fseek(f, 0, SEEK_SET); }
int feof(FILE *f) { return f ? f->eof : 0; }
int ferror(FILE *f) { return f ? f->err : 0; }
void clearerr(FILE *f) { if (f) { f->eof = 0; f->err = 0; } }
int fflush(FILE *f) { (void)f; return 0; }
int fileno(FILE *f) { return f ? f->fd : -1; }
int remove(const char *path) { return unlink(path); }
int rename(const char *a, const char *b) { return (int)u_fs_rename(a, b); }

/* printf cekirdegi */
struct pout { char *buf; usize size; usize pos; int fd; };
static void po_ch(struct pout *o, char c) {
    if (o->buf) { if (o->pos + 1 < o->size) o->buf[o->pos] = c; }
    else if (o->fd >= 0) { (void)u_pwrite(o->fd, &c, 1); }
    o->pos++;
}
static void po_pad(struct pout *o, char c, int n) { while (n-- > 0) po_ch(o, c); }
static void po_str(struct pout *o, const char *s, int len, int width, int left) {
    int slen = len;
    if (!left) po_pad(o, ' ', width - slen);
    for (int i = 0; i < slen; i++) po_ch(o, s[i]);
    if (left) po_pad(o, ' ', width - slen);
}
static int vfmt(struct pout *o, const char *fmt, __builtin_va_list ap) {
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { po_ch(o, *p); continue; }
        p++;
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0;
        for (;; p++) {
            if (*p == '-') left = 1; else if (*p == '0') zero = 1;
            else if (*p == '+') plus = 1; else if (*p == ' ') space = 1;
            else if (*p == '#') alt = 1; else break;
        }
        int width = 0, prec = -1;
        if (*p == '*') { width = __builtin_va_arg(ap, int); if (width < 0) { left = 1; width = -width; } p++; }
        else while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); p++; }
        if (*p == '.') {
            p++; prec = 0;
            if (*p == '*') { prec = __builtin_va_arg(ap, int); p++; }
            else while (*p >= '0' && *p <= '9') { prec = prec * 10 + (*p - '0'); p++; }
        }
        int lng = 0;
        if (*p == 'l') { lng = 1; p++; if (*p == 'l') { lng = 2; p++; } }
        else if (*p == 'z') { lng = 2; p++; }
        else if (*p == 'h') { p++; if (*p == 'h') p++; }
        char spec = *p;
        if (!spec) break;
        if (spec == '%') { po_ch(o, '%'); continue; }
        if (spec == 'c') {
            char c = (char)__builtin_va_arg(ap, int);
            if (!left) po_pad(o, ' ', width - 1);
            po_ch(o, c);
            if (left) po_pad(o, ' ', width - 1);
            continue;
        }
        if (spec == 's') {
            const char *s = __builtin_va_arg(ap, const char *);
            if (!s) s = "(null)";
            int n = (int)strlen(s);
            if (prec >= 0 && n > prec) n = prec;
            po_str(o, s, n, width, left);
            continue;
        }
        if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'x' || spec == 'X' ||
            spec == 'o' || spec == 'p') {
            int negative = 0;
            u64 v;
            if (spec == 'p') {
                v = (u64)__builtin_va_arg(ap, void *);
                alt = 1; spec = 'x'; lng = 2;
            } else if (spec == 'd' || spec == 'i') {
                i64 sv;
                if (lng == 2) sv = __builtin_va_arg(ap, i64);
                else if (lng == 1) sv = __builtin_va_arg(ap, long);
                else sv = __builtin_va_arg(ap, int);
                if (sv < 0) { negative = 1; v = (u64)(-(sv + 1)) + 1ULL; } else v = (u64)sv;
            } else {
                if (lng == 2) v = __builtin_va_arg(ap, u64);
                else if (lng == 1) v = __builtin_va_arg(ap, unsigned long);
                else v = __builtin_va_arg(ap, unsigned int);
            }
            char tmp[72]; int n = 0;
            unsigned base = (spec == 'x' || spec == 'X') ? 16u : (spec == 'o' ? 8u : 10u);
            if (v == 0) tmp[n++] = '0';
            else while (v) {
                unsigned d = (unsigned)(v % base);
                tmp[n++] = (char)(d < 10 ? '0' + d : (spec == 'X' ? 'A' : 'a') + d - 10);
                v /= base;
            }
            if (prec == 0 && n == 1 && tmp[0] == '0') n = 0;
            int zpad = 0;
            while (prec > n) { tmp[n++] = '0'; zpad = 1; } (void)zpad;
            char pre[4]; int pn = 0;
            if (negative) pre[pn++] = '-';
            else if ((spec == 'd' || spec == 'i') && plus) pre[pn++] = '+';
            else if ((spec == 'd' || spec == 'i') && space) pre[pn++] = ' ';
            if (alt && (spec == 'x' || spec == 'X')) { pre[pn++] = '0'; pre[pn++] = (spec == 'X' ? 'X' : 'x'); }
            int total = pn + n;
            if (!left && !zero) po_pad(o, ' ', width - total);
            for (int i = 0; i < pn; i++) po_ch(o, pre[i]);
            if (!left && zero) po_pad(o, '0', width - total);
            while (n > 0) po_ch(o, tmp[--n]);
            if (left) po_pad(o, ' ', width - total);
            continue;
        }
        po_ch(o, '%'); po_ch(o, spec);
    }
    if (o->buf && o->size > 0) o->buf[(o->pos < o->size) ? o->pos : o->size - 1] = 0;
    return (int)o->pos;
}
int vsnprintf(char *buf, usize size, const char *fmt, __builtin_va_list ap) {
    struct pout o = { buf, size, 0, -1 };
    return vfmt(&o, fmt, ap);
}
int snprintf(char *buf, usize size, const char *fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = vsnprintf(buf, size, fmt, ap);
    __builtin_va_end(ap); return r;
}
int sprintf(char *buf, const char *fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = vsnprintf(buf, 0x7FFFFFFFUL, fmt, ap);
    __builtin_va_end(ap); return r;
}
static void io_lock_acquire(void);
static void io_lock_release(void);
int vfprintf(FILE *f, const char *fmt, __builtin_va_list ap) {
    io_lock_acquire();
    struct pout o = { NULL, 0, 0, f ? f->fd : 1 };
    int r = vfmt(&o, fmt, ap);
    io_lock_release();
    return r;
}
int vprintf(const char *fmt, __builtin_va_list ap) {
    io_lock_acquire();
    struct pout o = { NULL, 0, 0, 1 };
    int r = vfmt(&o, fmt, ap);
    io_lock_release();
    return r;
}
int printf(const char *fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = vprintf(fmt, ap); __builtin_va_end(ap); return r;
}
int fprintf(FILE *f, const char *fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = vfprintf(f, fmt, ap); __builtin_va_end(ap); return r;
}
int puts(const char *s) {
    usize n = strlen(s);
    if (n) (void)u_pwrite(1, s, n);
    (void)u_pwrite(1, "\n", 1);
    return (int)n + 1;
}
int putchar(int c) { char ch = (char)c; (void)u_pwrite(1, &ch, 1); return c; }
int getchar(void) { return fgetc(stdin); }
void perror(const char *s) {
    if (s && *s) { (void)fputs(s, stderr); (void)fputs(": ", stderr); }
    (void)fputs("error\n", stderr);
}

/* ------------------------- POSIX wrappers ------------------------- */
int errno;
#define CHAROS_ERESTARTSYS (-512L)
long read(int fd, void *buf, usize len) {
    long r;
    do { r = u_pread(fd, buf, len); } while (r == CHAROS_ERESTARTSYS);
    return r;
}
long write(int fd, const void *buf, usize len) {
    long r;
    do { r = u_pwrite(fd, buf, len); } while (r == CHAROS_ERESTARTSYS);
    return r;
}
int open(const char *path, int flags, ...) { return (int)u_open(path, flags); }
int close(int fd) { return (int)u_close(fd); }
long lseek(int fd, long off, int whence) { return u_lseek(fd, off, whence); }
int pipe(int fds[2]) { return (int)u_pipe(fds); }
int dup(int fd) { return (int)u_dup(fd); }
int dup2(int oldfd, int newfd) { return (int)u_dup2(oldfd, newfd); }
int stat(const char *path, struct stat *st) { return (int)u_stat(path, st); }
int fstat(int fd, struct stat *st) { return (int)u_fstat(fd, st); }
int mkdir(const char *path, int mode) { (void)mode; return (int)u_fs_mkdir(path); }
int rmdir(const char *path) { return (int)u_fs_rmdir(path); }
int unlink(const char *path) { return (int)u_fs_unlink(path); }
int chmod(const char *path, int mode) { return (int)u_fs_chmod(path, (unsigned long)mode); }
int chown(const char *path, int uid, int gid) { return (int)u_fs_chown(path, (unsigned long)uid, (unsigned long)gid); }
int access(const char *path, int mode) { return (int)u_access(path, mode); }
int chdir(const char *path) { return (int)u_chdir(path); }
char *getcwd(char *buf, usize size) {
    long r = u_getcwd(buf, size); return r < 0 ? NULL : buf;
}
int truncate(const char *path, off_t len) { return (int)u_truncate(path, (unsigned long)len); }
long fork(void) { return u_fork(); }
long waitpid(long pid, int *status, int options) {
    long r;
    do { r = u_waitpid(pid, status, (long)options); } while (r == CHAROS_ERESTARTSYS);
    return r;
}
int execve(const char *path, char *const argv[], char *const envp[]) {
    return (int)u_execve(path, argv, envp);
}
static volatile int g_io_lock;
static void io_lock_acquire(void) {
    while (__atomic_exchange_n(&g_io_lock, 1, __ATOMIC_ACQUIRE)) u_yield();
}
static void io_lock_release(void) { __atomic_store_n(&g_io_lock, 0, __ATOMIC_RELEASE); }
unsigned long signal(int sig, unsigned long handler) {
    if (sig < 1 || sig > SIGRTMAX || sig == SIGKILL || sig == SIGSTOP)
        return (unsigned long)-1;
    unsigned long oldh = 0, oldm = 0, oldf = 0;
    if (u_sigaction_full(sig, handler, 0, 0, &oldh, &oldm, &oldf, 1) != 0)
        return (unsigned long)-1;
    return oldh;
}
int sigemptyset(sigset_t *set) { if (!set) return -1; *set = 0; return 0; }
int sigfillset(sigset_t *set) { if (!set) return -1; *set = ~0UL; return 0; }
int sigaddset(sigset_t *set, int sig) {
    if (!set || sig < 1 || sig > SIGRTMAX) return -1;
    *set |= (1UL << sig);
    return 0;
}
int sigdelset(sigset_t *set, int sig) {
    if (!set || sig < 1 || sig > SIGRTMAX) return -1;
    *set &= ~(1UL << sig);
    return 0;
}
int sigismember(const sigset_t *set, int sig) {
    if (!set || sig < 1 || sig > SIGRTMAX) return -1;
    return (*set & (1UL << sig)) ? 1 : 0;
}
int sigprocmask(int how, const sigset_t *set, sigset_t *oldset) {
    return (int)u_sigprocmask(how, set, oldset);
}
int pthread_sigmask(int how, const sigset_t *set, sigset_t *oldset) {
    return sigprocmask(how, set, oldset);
}
int sigpending(sigset_t *set) {
    if (!set) return -1;
    return (int)u_sigpending(set);
}
int sigaction(int sig, const struct sigaction *act, struct sigaction *oldact) {
    if (sig < 1 || sig > SIGRTMAX || sig == SIGKILL || sig == SIGSTOP)
        return -1;
    unsigned long oldh = 0, oldm = 0, oldf = 0;
    if (act) {
        unsigned long h = (act->sa_flags & SA_SIGINFO)
            ? (unsigned long)act->sa_sigaction : (unsigned long)act->sa_handler;
        if (u_sigaction_full(sig, h, act->sa_mask,
                             (unsigned long)(unsigned int)act->sa_flags,
                             &oldh, &oldm, &oldf, 1) != 0) return -1;
    } else {
        if (u_sigaction_full(sig, 0, 0, 0, &oldh, &oldm, &oldf, 0) != 0)
            return -1;
    }
    if (oldact) {
        oldact->sa_handler = (sighandler_t)oldh;
        oldact->sa_sigaction = (oldf & SA_SIGINFO)
            ? (void (*)(int, siginfo_t *, void *))oldh : NULL;
        oldact->sa_mask = oldm;
        oldact->sa_flags = (int)oldf;
        oldact->sa_restorer = NULL;
    }
    return 0;
}
int sigqueue(long pid, int sig, const union sigval value) {
    union { union sigval v; unsigned long u; } raw;
    raw.u = 0;
    raw.v = value;
    return (int)u_sigqueue(pid, sig, raw.u);
}
int raise(int sig) {
    long tid = u_syscall3(SYS_THREAD_SELF, 0, 0, 0);
    return (int)u_kill(tid, sig);
}
int sigaltstack(const struct sigaltstack *ss, struct sigaltstack *old) {
    return (int)u_sigaltstack(ss, old);
}
int sigsuspend(const sigset_t *set) {
    if (!set) return -1;
    return (int)u_sigsuspend(set);
}
int sigwait(const sigset_t *set, int *sig) {
    if (!set) return -1;
    long r = u_sigwait(set);
    if (r > 0) { if (sig) *sig = (int)r; return 0; }
    return (int)r;
}
int rt_sigqueueinfo(long pid, int sig, const siginfo_t *info) {
    if (!info) return -1;
    return (int)u_rt_sigqueueinfo(pid, sig, info);
}
int kill(long pid, int sig) { return (int)u_kill(pid, sig); }
long getpid(void) { return u_getpid(); }
long getppid(void) { return u_getppid(); }
void _exit(int code) { u_exit((long)code); }
int socket(int domain, int type, int proto) { return (int)u_socket(domain, type, proto); }
u16 htons(u16 v) { return (u16)((v << 8) | (v >> 8)); }
u16 ntohs(u16 v) { return htons(v); }
u32 htonl(u32 v) { return ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) | ((v & 0xFF0000u) >> 8) | (v >> 24); }
u32 ntohl(u32 v) { return htonl(v); }
int bind(int fd, const struct sockaddr *addr, unsigned long len) {
    (void)len;
    if (!addr) return -1;
    const struct sockaddr_in *in = (const struct sockaddr_in *)addr;
    return (int)u_bind_ip(fd, ntohl(in->sin_addr.s_addr), ntohs(in->sin_port));
}
int listen(int fd, int backlog) { return (int)u_listen(fd, backlog); }
int accept(int fd, struct sockaddr *addr, unsigned long *len) {
    (void)addr; (void)len;
    long r;
    do { r = u_accept(fd); } while (r == CHAROS_ERESTARTSYS);
    return (int)r;
}
int connect(int fd, const struct sockaddr *addr, unsigned long len) {
    (void)len;
    if (!addr) return -1;
    const struct sockaddr_in *in = (const struct sockaddr_in *)addr;
    return (int)u_connect_ip(fd, ntohl(in->sin_addr.s_addr), ntohs(in->sin_port));
}
long send(int fd, const void *buf, usize len, int flags) {
    (void)flags; long r;
    do { r = u_send(fd, buf, len); } while (r == CHAROS_ERESTARTSYS);
    return r;
}
long recv(int fd, void *buf, usize len, int flags) {
    (void)flags; long r;
    do { r = u_recv(fd, buf, len); } while (r == CHAROS_ERESTARTSYS);
    return r;
}
int shutdown(int fd, int how) { return (int)u_shutdown(fd, how); }
int poll(struct pollfd *fds, unsigned long nfds, int timeout) {
    long r;
    do { r = u_poll(fds, nfds, timeout); } while (r == CHAROS_ERESTARTSYS);
    return (int)r;
}
u32 inet_addr(const char *ip) {
    u32 parts[4] = {0,0,0,0}; int pi = 0;
    for (const char *p = ip; ; p++) {
        if (*p >= '0' && *p <= '9') parts[pi] = parts[pi] * 10 + (u32)(*p - '0');
        else if (*p == '.' || *p == 0) { if (pi < 3) pi++; if (!*p) break; }
        else return 0xFFFFFFFFu;
    }
    u32 host = (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
    return htonl(host);
}
char *inet_ntoa(struct in_addr a) {
    static char buf[16]; u32 h = ntohl(a.s_addr);
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u", (h >> 24) & 255, (h >> 16) & 255, (h >> 8) & 255, h & 255);
    return buf;
}
unsigned int sleep(unsigned int sec) {
    long r;
    do { r = u_sleep_ms((unsigned long)sec * 1000UL); } while (r == CHAROS_ERESTARTSYS);
    return 0;
}
int usleep(unsigned int usec) {
    long r;
    do { r = u_sleep_ms((usec + 999u) / 1000u); } while (r == CHAROS_ERESTARTSYS);
    return 0;
}
struct udir { int fd; struct dirent ent; };
DIR *opendir(const char *path) {
    int fd = (int)u_open(path, O_RDONLY);
    if (fd < 0) return NULL;
    DIR *d = (DIR *)malloc(sizeof(DIR));
    if (!d) { u_close(fd); return NULL; }
    d->fd = fd; return d;
}
struct dirent *readdir(DIR *d) {
    if (!d) return NULL;
    long n = u_readdir(d->fd, d->ent.d_name, sizeof(d->ent.d_name) - 1);
    if (n <= 0) return NULL;
    d->ent.d_name[n] = 0; d->ent.d_ino = 0;
    return &d->ent;
}
int closedir(DIR *d) {
    if (!d) return -1;
    u_close(d->fd); free(d); return 0;
}
