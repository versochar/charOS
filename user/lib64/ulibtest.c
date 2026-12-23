/* 31AD/31AS/31AV: charOS-64 kullanici kutuphanesi (lib64) ring3 dogrulama.
 * libc + stdio + malloc + VFS/POSIX + socket loopback + pthread. */
#include "user64/charos64.h"

void _start(void) __attribute__((section(".text.start")));
static void fail(long code) { u_exit(code); }

/* --- qsort karsilastirma --- */
static int icmp(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}
/* --- pthread testleri --- */
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_counter;
static volatile int g_done;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static volatile int g_once_cnt;
static volatile int g_once = PTHREAD_ONCE_INIT;
static unsigned g_key;
static void once_init(void) { g_once_cnt++; }

static void *worker_fn(void *arg) {
    long id = (long)arg;
    for (int i = 0; i < 100; i++) {
        pthread_mutex_lock(&g_mtx);
        g_counter += 1;
        pthread_mutex_unlock(&g_mtx);
        if ((i + (int)id) & 1) pthread_yield();
    }
    pthread_once(&g_once, once_init);
    pthread_setspecific(g_key, (void *)(id + 100));
    if (pthread_getspecific(g_key) != (void *)(id + 100)) return (void *)0xDEAD;
    return (void *)(id * 10 + 1);
}
static void *waiter_fn(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_mtx);
    while (!g_done) pthread_cond_wait(&g_cond, &g_mtx);
    pthread_mutex_unlock(&g_mtx);
    return (void *)77;
}
static void *signaler_fn(void *arg) {
    (void)arg;
    pthread_yield();
    pthread_mutex_lock(&g_mtx);
    g_done = 1;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_mtx);
    return (void *)88;
}

void _start(void) {
    /* 1: temel syscall sarmalayicilari */
    if (u_getpid() != 0x64) fail(11);
    if (u_getuid() != 0 || u_getgid() != 0) fail(12);
    if (u_yield() != 0) fail(13);
    long t0 = u_getticks();
    if (u_sleep_ms(2) != 0) fail(14);
    if (u_getticks() < t0) fail(15);

    /* 2: brk + mmap/munmap + getrandom */
    if (u_brk((void *)0x40018000ULL) != 0x40018000L) fail(16);
    volatile unsigned int *brp = (volatile unsigned int *)0x40017000ULL;
    *brp = 0xC0FFEE12u;
    if (*brp != 0xC0FFEE12u) fail(17);
    long mp = u_mmap(8192);
    if (mp < 0) fail(18);
    volatile unsigned int *m = (volatile unsigned int *)mp;
    m[0] = 0x1234ABCDu; m[1024] = 0x55667788u;
    if (m[0] != 0x1234ABCDu || m[1024] != 0x55667788u) fail(19);
    if (u_munmap((void *)mp, 8192) != 0) fail(20);
    unsigned char rnd[16]; u_memset(rnd, 0, sizeof(rnd));
    if (u_getrandom(rnd, sizeof(rnd)) != 16) fail(21);
    int nz = 0; for (int i = 0; i < 16; i++) if (rnd[i]) nz = 1;
    if (!nz) fail(22);

    /* 3: string / bellek / sayi */
    char sbuf[32];
    strcpy(sbuf, "ULIB64");
    if (strlen(sbuf) != 6 || strcmp(sbuf, "ULIB64") != 0 || strncmp(sbuf, "ULI", 3) != 0) fail(23);
    memset(sbuf, 'A', 5); sbuf[5] = 0;
    if (strcmp(sbuf, "AAAAA") != 0) fail(24);
    char num[24];
    if (u_utoa(12345, num, 10) != 5 || strcmp(num, "12345") != 0) fail(25);
    char t2[32]; strcpy(t2, "abc"); strcat(t2, "def");
    if (strcmp(t2, "abcdef") != 0 || !strchr(t2, 'd') || strstr(t2, "cde") != t2 + 2) fail(26);
    if (strtol("0x2a", NULL, 0) != 42 || atoi("-17") != -17) fail(27);
    char *dupstr = strdup("dup!"); if (!dupstr || strcmp(dupstr, "dup!") != 0) fail(28); free(dupstr);
    if (!isdigit('7')) fail(291);
    if (!isalpha('z')) fail(292);
    if (toupper('q') != 'Q') fail(293);
    if (!isspace('\n')) fail(294);

    /* 4: malloc/calloc/realloc/free + qsort/bsearch */
    unsigned char *a = (unsigned char *)malloc(64);
    unsigned char *b = (unsigned char *)calloc(32, 1);
    unsigned char *c = (unsigned char *)malloc(16);
    if (!a || !b || !c) fail(30);
    for (int i = 0; i < 64; i++) a[i] = (unsigned char)(i + 1);
    for (int i = 0; i < 32; i++) if (b[i] != 0) fail(31);
    a = (unsigned char *)realloc(a, 128);
    if (!a || a[63] != 64 || a[0] != 1) fail(32);
    free(b); free(c);
    unsigned char *d = (unsigned char *)malloc(16);
    if (!d) fail(33);
    free(a); free(d);
    int arr[8] = { 7, 1, 5, 2, 8, 3, 6, 4 };
    qsort(arr, 8, sizeof(int), icmp);
    for (int i = 0; i < 8; i++) if (arr[i] != i + 1) fail(34);
    int key = 6; int *found = (int *)bsearch(&key, arr, 8, sizeof(int), icmp);
    if (!found || *found != 6) fail(35);

    /* 5: stdio + printf */
    char fmtbuf[128];
    int fn = snprintf(fmtbuf, sizeof(fmtbuf), "%s:%d:%04x:%-3s:%c:%llu",
                      "fmt", -42, 0xAB, "x", 'Q', 1234567890123ULL);
    if (fn <= 0 || strcmp(fmtbuf, "fmt:-42:00ab:x  :Q:1234567890123") != 0) fail(36);
    if (printf("[ULIB64] printf %d %x %s %c ok\n", 42, 0xAB, "str", 'Q') <= 0) fail(37);
    (void)u_fs_unlink("/ulib/file"); (void)u_fs_unlink("/ulib/t"); (void)u_fs_unlink("/ulib/u");
    (void)u_fs_rmdir("/ulib");
    if (mkdir("/ulib", 0755) != 0) fail(380);
    FILE *wf = fopen("/ulib/file", "w+");
    if (!wf) fail(38);
    if (fputs("line1\nline2\n", wf) < 0) fail(39);
    if (fseek(wf, 0, SEEK_SET) != 0) fail(40);
    char lb[32];
    if (!fgets(lb, sizeof(lb), wf) || strcmp(lb, "line1\n") != 0) fail(41);
    if (ftell(wf) != 6) fail(42);
    if (fseek(wf, 6, SEEK_SET) != 0) fail(43);
    char rb[16]; memset(rb, 0, sizeof(rb));
    if (fread(rb, 1, 5, wf) != 5 || memcmp(rb, "line2", 5) != 0) fail(44);
    if (fgetc(wf) != '\n') fail(45);
    if (fgetc(wf) != -1 || !feof(wf)) fail(46);
    if (fclose(wf) != 0) fail(47);
    FILE *rf = fopen("/ulib/file", "r");
    if (!rf) fail(48);
    if (fgets(lb, sizeof(lb), rf) == NULL || strcmp(lb, "line1\n") != 0) fail(49);
    if (fclose(rf) != 0) fail(50);

    /* 6: VFS/POSIX fd + stat + readdir + pipe */
    (void)u_fs_unlink("/ulib/file");
    (void)u_fs_unlink("/ulib/t"); (void)u_fs_unlink("/ulib/u");
    int fd = open("/ulib/t", O_CREAT | O_RDWR | O_TRUNC, 0644);
    if (fd < 0) fail(52);
    if (write(fd, "POSIX64", 7) != 7) fail(53);
    if (lseek(fd, 5, SEEK_SET) != 5) fail(54);
    if (write(fd, "VFS!", 4) != 4) fail(55);
    if (lseek(fd, 0, SEEK_SET) != 0) fail(56);
    memset(rb, 0, sizeof(rb));
    if (read(fd, rb, 16) != 9 || memcmp(rb, "POSIXVFS!", 9) != 0) fail(57);
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size != 9 || st.st_type != 1) fail(58);
    if (close(fd) != 0) fail(59);
    if (stat("/ulib/t", &st) != 0 || st.st_size != 9) fail(60);
    DIR *dir = opendir("/ulib");
    if (!dir) fail(61);
    struct dirent *de = readdir(dir);
    if (!de || strcmp(de->d_name, "t") != 0) fail(62);
    if (readdir(dir) != NULL) fail(63);
    closedir(dir);
    int pfd[2];
    if (pipe(pfd) != 0) fail(64);
    if (write(pfd[1], "PIPE", 4) != 4) fail(65);
    memset(rb, 0, sizeof(rb));
    if (read(pfd[0], rb, 8) != 4 || memcmp(rb, "PIPE", 4) != 0) fail(66);
    int pfd2 = dup(pfd[1]);
    if (pfd2 < 0) fail(67);
    if (write(pfd2, "Z", 1) != 1) fail(68);
    if (read(pfd[0], rb, 2) != 1 || rb[0] != 'Z') fail(69);
    close(pfd2); close(pfd[0]); close(pfd[1]);
    /* /proc + /dev */
    int p = open("/proc/version", O_RDONLY);
    if (p < 0) fail(70);
    memset(rb, 0, sizeof(rb));
    if (read(p, rb, 10) != 10 || memcmp(rb, "charOS 0.1", 10) != 0) fail(71);
    close(p);
    int dn = open("/dev/null", O_RDWR);
    if (dn < 0) fail(72);
    if (write(dn, "abc", 3) != 3 || read(dn, rb, 4) != 0) fail(73);
    close(dn);

    /* 7: socket loopback (server + client, iki yonlu veri) */
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) fail(80);
    if (u_bind_ip(srv, U_LOCAL_IP, 19123) != 0) fail(81);
    if (listen(srv, 4) != 0) fail(82);
    int cli = socket(AF_INET, SOCK_STREAM, 0);
    if (cli < 0) fail(83);
    if (u_connect_ip(cli, U_LOCAL_IP, 19123) != 0) fail(84);
    struct pollfd pf = { srv, POLLIN, 0 };
    if (poll(&pf, 1, 10) != 1 || !(pf.revents & POLLIN)) fail(82);
    int acc = accept(srv, NULL, NULL);
    if (acc < 0) fail(85);
    if (send(cli, "PING!", 5, 0) != 5) fail(86);
    char nb[16]; memset(nb, 0, sizeof(nb));
    if (recv(acc, nb, sizeof(nb), 0) != 5 || memcmp(nb, "PING!", 5) != 0) fail(87);
    if (send(acc, "PONG", 4, 0) != 4) fail(88);
    memset(nb, 0, sizeof(nb));
    if (recv(cli, nb, sizeof(nb), 0) != 4 || memcmp(nb, "PONG", 4) != 0) fail(89);
    close(cli); close(acc); close(srv);

    /* 8: pthread — create/join, mutex, cond, once, TLS */
    if (pthread_key_create(&g_key, NULL) != 0) fail(89);
    pthread_t th[4];
    for (long i = 0; i < 4; i++) if (pthread_create(&th[i], NULL, worker_fn, (void *)i) != 0) fail(90);
    for (long i = 0; i < 4; i++) {
        void *rv = NULL;
        if (pthread_join(th[i], &rv) != 0) fail(91);
        if (rv != (void *)(i * 10 + 1)) fail(92);
    }
    if (g_counter != 400) fail(93);
    if (g_once_cnt != 1) fail(94);
    if (g_key >= 8) fail(95);
    /* cond var: waiter once bloklar, signaler uyandirir */
    pthread_t tw, ts;
    g_done = 0; g_mtx.owner = NULL; g_mtx.lock = 0; g_mtx.count = 0;
    if (pthread_create(&tw, NULL, waiter_fn, NULL) != 0) fail(96);
    if (pthread_create(&ts, NULL, signaler_fn, NULL) != 0) fail(97);
    void *rvw = NULL, *rvs = NULL;
    if (pthread_join(tw, &rvw) != 0 || rvw != (void *)77) fail(98);
    if (pthread_join(ts, &rvs) != 0 || rvs != (void *)88) fail(99);
    /* detached thread */
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_t td;
    if (pthread_create(&td, &at, worker_fn, (void *)9) != 0) fail(100);
    for (int i = 0; i < 20; i++) pthread_yield();
    if (pthread_equal(pthread_self(), td)) fail(101);

    (void)u_fs_unlink("/ulib/t"); (void)u_fs_unlink("/ulib/file"); (void)u_fs_unlink("/ulib/u");
    (void)u_fs_rmdir("/ulib");
    puts("ULIB64-OK");
    u_exit(0);
}
