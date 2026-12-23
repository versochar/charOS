/* Faz 3.3: ikinci dinamik uygulama — paylasimli libc open/read/close/write
 * uzerinden dosya kopyalar. Varsayilan /etc/motd. */
typedef unsigned long u64;
static long sc3(long nr, long a, long b, long c) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(nr), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return r;
}
static void die(int code) { (void)sc3(0, code, 0, 0); for (;;) {} }
extern int puts(const char *s);
extern int printf(const char *fmt, ...);
extern int open(const char *path, int flags);
extern long read(int fd, void *buf, unsigned long len);
extern long write(int fd, const void *buf, unsigned long len);
extern int close(int fd);

static char g_buf[1024];

void _start(long argc, char **argv, char **envp) {
    (void)envp;
    const char *path = (argc >= 2 && argv && argv[1]) ? argv[1] : "/etc/motd";
    int fd = open(path, 0);
    if (fd < 0) { puts("[CATDYN] open FAIL\n"); die(2); }
    long total = 0;
    for (;;) {
        long n = read(fd, g_buf, sizeof(g_buf));
        if (n < 0) { puts("[CATDYN] read FAIL\n"); die(3); }
        if (n == 0) break;
        long off = 0;
        while (off < n) {
            long w = write(1, g_buf + off, (unsigned long)(n - off));
            if (w <= 0) { puts("[CATDYN] write FAIL\n"); die(4); }
            off += w;
        }
        total += n;
    }
    close(fd);
    if (total < 0) total = 0;
    printf("[CATDYN] done bytes=%ld\n", total);
    (void)sc3(0, 0, 0, 0);
    for (;;) {}
}
