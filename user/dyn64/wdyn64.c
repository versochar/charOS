/* Faz 3.2: gercek dinamik ET_DYN (PIE) test uygulamasi.
 * ldso64 tarafindan yuklenir; libc.so + libdl.so bagimlidir. */
typedef unsigned long u64;
static long sc3(long nr, long a, long b) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(nr), "D"(a), "S"(b)
                     : "rcx", "r11", "memory");
    return r;
}
static void die(int code) { (void)sc3(0, code, 0); for (;;) {} }
extern int puts(const char *s);
extern int printf(const char *fmt, ...);
extern int char64_add(int a, int b);
extern int char64_add_global(int a);
extern int char64_hello(const char *name);
extern int char64_ctor_value(void);
extern void *dlopen(const char *path, int flags);
extern void *dlsym(void *h, const char *name);
extern char *dlerror(void);

void _start(long argc, char **argv, char **envp) {
    (void)envp;
    printf("[DYN] app start argc=%s\n", (argc >= 2 && argv && argv[1]) ? argv[1] : "");
    if (argc < 2 || !argv || !argv[1]) { puts("[DYN] argv FAIL"); die(2); }
    if (char64_ctor_value() != 0x5A) { puts("[DYN] ctor FAIL"); die(3); }
    if (char64_add(20, 22) != 42) { puts("[DYN] add FAIL"); die(4); }
    if (char64_add_global(5) != 12) { puts("[DYN] global FAIL"); die(5); }
    if (char64_hello(argv[1]) != 8) { puts("[DYN] hello FAIL"); die(6); }
    void *eh = dlopen("libextra.so", 0);
    if (!eh) {
        puts("[DYN] dlopen FAIL ");
        char *e = dlerror();
        if (e) puts(e);
        puts("\n");
        die(7);
    }
    int (*mul)(int, int) = (int (*)(int, int))dlsym(eh, "extra_mul");
    int (*mag)(void) = (int (*)(void))dlsym(eh, "extra_magic");
    if (!mul || !mag || mul(6, 7) != 42 || mag() != 0x1234) {
        puts("[DYN] dlsym FAIL");
        die(8);
    }
    puts("[DYN] ALL PASS");
    (void)sc3(0, 0, 0);
    for (;;) {}
}
