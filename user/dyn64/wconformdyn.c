/* Faz 3.5: wconformdyn — hedefte POSIX/libc uyumluluk testi (dinamik PIE).
 * libc/stdio/unistd/dirent/socket/mmap/pthread/per-thread TLS/signal/fork/exec
 * yuzeylerini gercek islemlerle dogrular; [CONF] ALL PASS yalniz hepsi gecerse. */
#include "user64/charos64.h"

static int g_pass, g_fail;

static void ck(int cond, const char *name)
{
    if (cond) g_pass++;
    else { g_fail++; printf("[CONF] FAIL %s\n", name); }
}

static int cmp_int(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

/* --- pthread/TLS test globals --- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_counter;
static volatile int g_once_state = PTHREAD_ONCE_INIT;
static volatile int g_once_count;
static volatile int g_key_dtor_sum;
static unsigned g_key;
static volatile int g_cond_ready;
static pthread_mutex_t g_cond_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static __thread int g_tls = 5;
extern int tls_get(void);
extern void tls_set(int v);

static void once_init(void) { g_once_count++; }

static void key_dtor(void *p) { g_key_dtor_sum += (int)(long)p; }

static void *inc_worker(void *arg)
{
    for (int i = 0; i < 4; i++) {
        pthread_mutex_lock(&g_mu);
        g_counter++;
        pthread_mutex_unlock(&g_mu);
        pthread_yield();
    }
    pthread_once(&g_once_state, once_init);
    pthread_setspecific(g_key, (void *)5L);
    return arg;
}

static void *cond_worker(void *arg)
{
    pthread_mutex_lock(&g_cond_mu);
    g_cond_ready = 1;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_cond_mu);
    return arg;
}

static volatile int g_preempt_flag;
static void *preempt_worker(void *arg)
{
    (void)arg;
    g_preempt_flag = 1;
    return (void *)0x77L;
}

static void *tls_worker(void *arg)
{
    int id = (int)(long)arg;
    if (g_tls != 5) return (void *)(long)(-1000 - g_tls);
    if (tls_get() != 0x1234) return (void *)(long)(-2000 - tls_get());
    g_tls = id;
    tls_set(id + 100);
    pthread_yield();
    if (g_tls != id) return (void *)(long)(-3000 - g_tls);
    if (tls_get() != id + 100) return (void *)(long)(-4000 - tls_get());
    return (void *)(long)(g_tls + tls_get());
}

static volatile int g_fd_result;
static void *fd_worker(void *arg)
{
    (void)arg;
    int fd = open("/tmp/kthr_fd.txt", O_WRONLY | O_CREAT | O_TRUNC);
    g_fd_result = fd;
    if (fd >= 0) write(fd, "thr", 3);
    return (void *)(long)fd;
}

static u64 g_mmap_vas[40];
static volatile int g_mmap_count;
static volatile int g_alloc_fail;
static void *mmap_alloc_worker(void *arg)
{
    int id = (int)(long)arg;
    for (int i = 0; i < 20; i++) {
        long va = u_mmap(4096);
        if (va > 0) {
            int idx = __atomic_fetch_add(&g_mmap_count, 1, __ATOMIC_SEQ_CST);
            if (idx < 40) {
                g_mmap_vas[idx] = (u64)va;
                ((volatile u8 *)(unsigned long)va)[0] = (u8)(id * 20 + i);
            }
        } else {
            g_alloc_fail = 1;
        }
        u8 *p = (u8 *)malloc(128);
        if (!p) { g_alloc_fail = 1; continue; }
        memset(p, 0xA5, 128);
        if (p[0] != 0xA5 || p[127] != 0xA5) g_alloc_fail = 1;
        free(p);
    }
    return NULL;
}

/* --- signal test --- */
static volatile int g_sig_seen;
static void sig_handler(int sig) { g_sig_seen = sig; }

static volatile int g_tdir_ready, g_tdir_seen;
static volatile int g_sa_seen;
static void sa_handler_fn(int sig) { g_sa_seen = sig; }

static void *exit_worker(void *arg)
{
    (void)arg;
    _exit(55);
    return NULL;
}
static void tdir_handler(int sig) { g_tdir_seen = sig; }
static void *tdir_worker(void *arg)
{
    (void)arg;
    g_tdir_ready = 1;
    for (volatile u64 spin = 0; spin < 500000000ULL && !g_tdir_seen; spin++) { }
    return (void *)(long)g_tdir_seen;
}

/* --- Faz 3.13: tam sinyal API testleri --- */
static volatile int g_mask_order[4], g_mask_n, g_mask_h2, g_mask_inner;
static volatile int g_mask_h2_seen;
static void mask_h1(int sig)
{
    (void)sig;
    sigset_t cur, pend;
    sigprocmask(SIG_BLOCK, NULL, &cur);
    int b1 = sigismember(&cur, SIGUSR1);
    int b2 = sigismember(&cur, SIGUSR2);
    raise(SIGUSR2);
    if (!g_mask_h2_seen) g_mask_inner |= 1;
    sigpending(&pend);
    if (sigismember(&pend, SIGUSR2)) g_mask_inner |= 2;
    if (b1 && b2) g_mask_inner |= 4;
    if (g_mask_n < 4) g_mask_order[g_mask_n++] = 1;
}
static void mask_h2(int sig)
{
    (void)sig;
    g_mask_h2_seen = 1;
    if (g_mask_n < 4) g_mask_order[g_mask_n++] = 2;
}

static volatile int g_nest_depth, g_nest_max, g_nest_ok;
static void nest_h1(int sig)
{
    (void)sig;
    g_nest_depth++;
    if (g_nest_depth > g_nest_max) g_nest_max = g_nest_depth;
    raise(SIGUSR2);
    if (g_nest_ok == 2) g_nest_ok = 3;
    g_nest_depth--;
}
static void nest_h2(int sig)
{
    (void)sig;
    g_nest_depth++;
    if (g_nest_depth > g_nest_max) g_nest_max = g_nest_depth;
    if (g_nest_depth == 2) g_nest_ok = 2;
    g_nest_depth--;
}

static volatile int g_reset_count;
static void reset_h(int sig) { (void)sig; g_reset_count++; }

static volatile int g_rt_count, g_rt_bad;
static volatile int g_rt_vals[4], g_rt_sigs[4];
static void rt_h(int sig, siginfo_t *si, void *uc)
{
    (void)uc;
    int idx = __atomic_fetch_add(&g_rt_count, 1, __ATOMIC_SEQ_CST);
    if (idx < 4) {
        g_rt_sigs[idx] = sig;
        g_rt_vals[idx] = si ? si->si_value.sival_int : -9999;
        if (!si || si->si_code != SI_QUEUE || si->si_signo != sig) g_rt_bad = 1;
    }
}

static volatile int g_restart_seen;
static void restart_h(int sig) { (void)sig; g_restart_seen++; }

/* Faz 3.15: kalan sinyal API parcalari */
static u8 g_altstack[16384] __attribute__((aligned(16)));
static volatile int g_alt_ok;
static void alt_h(int sig) {
    (void)sig;
    char probe;
    u64 a = (u64)(unsigned long)&probe;
    if (a >= (u64)(unsigned long)g_altstack &&
        a < (u64)(unsigned long)g_altstack + sizeof(g_altstack))
        g_alt_ok = 1;
}
static volatile int g_sus_seen;
static void sus_h(int sig) { (void)sig; g_sus_seen++; }
static volatile int g_rtq_val, g_rtq_bad;
static void rtq_h(int sig, siginfo_t *si, void *uc) {
    (void)sig; (void)uc;
    if (!si) { g_rtq_bad = 1; return; }
    g_rtq_val = si->si_value.sival_int;
    if (si->si_code != SI_QUEUE) g_rtq_bad = 1;
}
static volatile int g_sw_wrong;
static void sw_h(int sig) { (void)sig; g_sw_wrong++; }

int conf_main(void)
{
    /* string / memory / stdlib / ctype */
    char b[64];
    strcpy(b, "hello");
    strcat(b, " world");
    ck(strlen(b) == 11 && strcmp(b, "hello world") == 0, "string");
    ck(strncmp(b, "hello", 5) == 0 && strchr(b, 'w') && strrchr(b, 'l') && strstr(b, "lo w"), "string2");
    memcpy(b, "abcdef", 7);
    memmove(b + 2, b, 4);
    ck(memcmp(b, "ababcd", 6) == 0, "memmove");
    char *dup = strdup("kopya");
    ck(dup && strcmp(dup, "kopya") == 0, "strdup");
    free(dup);
    char *endp = 0;
    ck(strtol("  -123x", &endp, 10) == -123 && endp && *endp == 'x' && atoi("42") == 42, "strtol");
    ck(isdigit('7') && isalpha('z') && isspace(' ') && toupper('a') == 'A' && tolower('Z') == 'z', "ctype");
    ck(snprintf(b, sizeof(b), "%s:%d:%04x", "x", 42, 0xab) == 9 &&
       strcmp(b, "x:42:00ab") == 0, "snprintf");

    int *arr = (int *)malloc(5 * sizeof(int));
    ck(arr != NULL, "malloc");
    if (arr) {
        arr[0] = 5; arr[1] = 1; arr[2] = 4; arr[3] = 2; arr[4] = 3;
        qsort(arr, 5, sizeof(int), cmp_int);
        ck(arr[0] == 1 && arr[4] == 5, "qsort");
        int key3 = 3;
        int *found = (int *)bsearch(&key3, arr, 5, sizeof(int), cmp_int);
        ck(found && *found == 3, "bsearch");
        arr = (int *)realloc(arr, 8 * sizeof(int));
        ck(arr && arr[4] == 5, "realloc");
        free(arr);
    }
    int *z = (int *)calloc(4, sizeof(int));
    ck(z && z[0] == 0 && z[3] == 0 && abs(-7) == 7, "calloc/abs");
    free(z);

    /* stdio / file */
    FILE *f = fopen("/tmp/conf_io.txt", "w");
    ck(f != NULL, "fopen w");
    if (f) {
        const char *txt = "line1\nline2\n";
        ck(fwrite(txt, 1, strlen(txt), f) == strlen(txt), "fwrite");
        fclose(f);
    }
    f = fopen("/tmp/conf_io.txt", "r");
    char line[32];
    ck(f && fgets(line, sizeof(line), f) && strcmp(line, "line1\n") == 0 && ftell(f) == 6,
       "fgets/ftell");
    if (f) {
        ck(fgets(line, sizeof(line), f) && strcmp(line, "line2\n") == 0, "fgets2");
        fclose(f);
    }
    struct stat st;
    ck(stat("/tmp/conf_io.txt", &st) == 0 && st.st_size == 12 && st.st_type == 1, "stat");
    f = fopen("/tmp/conf_fmt.txt", "w+");
    ck(f != NULL, "fopen w+");
    if (f) {
        fprintf(f, "a=%d", 77);
        fseek(f, 0, SEEK_SET);
        memset(line, 0, sizeof(line));
        ck(fread(line, 1, 4, f) == 4 && strcmp(line, "a=77") == 0, "fprintf/fread");
        fclose(f);
        remove("/tmp/conf_fmt.txt");
    }
    unlink("/tmp/conf_io.txt");

    /* open/read/write/lseek/ftruncate/mkdir/chdir/getcwd/rename/access/rmdir */
    ck(mkdir("/tmp/confdir", 0755) == 0, "mkdir");
    ck(chdir("/tmp/confdir") == 0, "chdir");
    char cwd[128];
    ck(getcwd(cwd, sizeof(cwd)) && strcmp(cwd, "/tmp/confdir") == 0, "getcwd");
    int fd = open("f1", O_WRONLY | O_CREAT | O_TRUNC);
    ck(fd >= 0, "open create");
    if (fd >= 0) {
        ck(write(fd, "abcdef", 6) == 6, "write");
        ck(lseek(fd, 0, SEEK_SET) == 0, "lseek0");
        close(fd);
    }
    ck(stat("f1", &st) == 0 && st.st_size == 6, "stat rel");
    fd = open("f1", O_RDWR);
    ck(fd >= 0, "open rdwr");
    if (fd >= 0) {
        char rb[8];
        memset(rb, 0, sizeof(rb));
        ck(read(fd, rb, 6) == 6 && strcmp(rb, "abcdef") == 0, "read");
        ck(u_ftruncate(fd, 3) == 0, "ftruncate");
        close(fd);
    }
    ck(stat("f1", &st) == 0 && st.st_size == 3, "truncate size");
    ck(rename("f1", "f2") == 0 && access("f2", 0) == 0, "rename/access");
    ck(unlink("f2") == 0, "unlink rel");
    ck(chdir("/") == 0 && rmdir("/tmp/confdir") == 0, "rmdir");

    /* dirent */
    DIR *d = opendir("/boot/apps");
    int saw_libc = 0, saw_conf = 0;
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, "libc.so") == 0) saw_libc = 1;
            if (strcmp(de->d_name, "wconformdyn.elf") == 0) saw_conf = 1;
        }
        closedir(d);
    }
    ck(saw_libc && saw_conf, "dirent");

    /* env / getopt / regex / glob */
    ck(getenv("CHAROS") && strcmp(getenv("CHAROS"), "64") == 0 && environ != NULL, "env");
    char *av[5];
    av[0] = (char *)"prog"; av[1] = (char *)"-a"; av[2] = (char *)"-b";
    av[3] = (char *)"val"; av[4] = NULL;
    optind = 1;
    ck(getopt(4, av, "ab:") == 'a' && getopt(4, av, "ab:") == 'b' &&
       optarg && strcmp(optarg, "val") == 0 && getopt(4, av, "ab:") == -1, "getopt");
    regex_t re;
    regmatch_t rm;
    ck(regcomp(&re, "^lib[a-z0-9]+\\.so$", REG_EXTENDED) == 0, "regcomp");
    ck(regexec(&re, "libc.so", 1, &rm, 0) == 0 && rm.rm_so == 0 && rm.rm_eo == 7, "regexec");
    ck(regexec(&re, "nope", 0, NULL, 0) == REG_NOMATCH, "regex nomatch");
    regfree(&re);
    glob_t gl;
    ck(glob("/boot/apps/lib*.so", 0, NULL, &gl) == 0 && gl.gl_pathc > 0, "glob");
    if (gl.gl_pathc) globfree(&gl);

    /* pipe + socket + mmap */
    int fds[2];
    ck(pipe(fds) == 0, "pipe");
    if (fds[0] >= 0 && fds[1] >= 0) {
        char pb[4];
        ck(write(fds[1], "abc", 3) == 3, "pipe write");
        close(fds[1]);
        memset(pb, 0, sizeof(pb));
        ck(read(fds[0], pb, 3) == 3 && strcmp(pb, "abc") == 0, "pipe read");
        close(fds[0]);
    }
    int sk = socket(AF_INET, SOCK_STREAM, 0);
    ck(sk >= 0, "socket");
    if (sk >= 0) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons(45678);
        sa.sin_addr.s_addr = 0;
        ck(bind(sk, (struct sockaddr *)&sa, sizeof(sa)) == 0, "bind");
        ck(listen(sk, 4) == 0, "listen");
        close(sk);
    }
    long va = u_mmap(8192);
    ck(va > 0, "mmap");
    if (va > 0) {
        volatile u8 *mp = (volatile u8 *)(unsigned long)va;
        mp[0] = 0x5A; mp[4096] = 0xA5;
        ck(u_mprotect((void *)(unsigned long)va, 8192, 3) == 0, "mprotect");
        mp[0] = 0x11;
        ck(mp[0] == 0x11 && mp[4096] == 0xA5, "mprotect data");
        ck(u_munmap((void *)(unsigned long)va, 8192) == 0, "munmap");
    }

    /* pthread mutex/once/key/cond */
    pthread_t th1, th2;
    ck(pthread_key_create(&g_key, key_dtor) == 0, "key_create");
    ck(pthread_create(&th1, NULL, inc_worker, (void *)1L) == 0 &&
       pthread_create(&th2, NULL, inc_worker, (void *)2L) == 0, "pthread_create");
    void *r1 = 0, *r2 = 0;
    ck(pthread_join(th1, &r1) == 0 && pthread_join(th2, &r2) == 0 &&
       r1 == (void *)1L && r2 == (void *)2L, "pthread_join");
    ck(g_counter == 8, "mutex counter");
    ck(g_once_count == 1, "pthread_once");
    ck(g_key_dtor_sum == 10, "pthread_key dtor");
    ck(pthread_key_delete(g_key) == 0, "key_delete");
    g_cond_ready = 0;
    ck(pthread_create(&th1, NULL, cond_worker, NULL) == 0, "cond create");
    pthread_mutex_lock(&g_cond_mu);
    while (!g_cond_ready) pthread_cond_wait(&g_cond, &g_cond_mu);
    pthread_mutex_unlock(&g_cond_mu);
    pthread_join(th1, NULL);
    ck(g_cond_ready == 1, "pthread_cond");

    /* gercek kernel thread: ana thread yield etmeden calisan worker calismali */
    g_preempt_flag = 0;
    ck(pthread_create(&th1, NULL, preempt_worker, NULL) == 0, "preempt create");
    for (volatile u64 spin = 0; spin < 200000000ULL && !g_preempt_flag; spin++) { }
    int preempt_ran = g_preempt_flag;
    void *pr = 0;
    ck(pthread_join(th1, &pr) == 0 && preempt_ran == 1 && pr == (void *)0x77L,
       "kernel-thread preemption");

    /* paylasimli fd tablosu: worker'in actigi fd ana thread'de gorunmeli */
    unlink("/tmp/kthr_fd.txt");
    g_fd_result = -1;
    int fd_join_ok = (pthread_create(&th1, NULL, fd_worker, NULL) == 0);
    void *fdr = NULL;
    if (fd_join_ok) pthread_join(th1, &fdr);
    int shared_fd_ok = 0;
    if (fd_join_ok && g_fd_result >= 0) {
        char fb[8];
        memset(fb, 0, sizeof(fb));
        if (lseek(g_fd_result, 0, SEEK_SET) == 0 &&
            read(g_fd_result, fb, 3) == 3 && strcmp(fb, "thr") == 0)
            shared_fd_ok = 1;
        close(g_fd_result);
    }
    unlink("/tmp/kthr_fd.txt");
    ck(shared_fd_ok, "shared FD table (thread open -> main read)");

    /* paylasimli brk/mmap state + thread-safe malloc */
    g_mmap_count = 0;
    g_alloc_fail = 0;
    memset(g_mmap_vas, 0, sizeof(g_mmap_vas));
    ck(pthread_create(&th1, NULL, mmap_alloc_worker, (void *)1L) == 0 &&
       pthread_create(&th2, NULL, mmap_alloc_worker, (void *)2L) == 0, "mmap create");
    pthread_join(th1, NULL);
    pthread_join(th2, NULL);
    int unique = (g_mmap_count == 40 && !g_alloc_fail);
    for (int i = 0; i < g_mmap_count && unique; i++) {
        if (g_mmap_vas[i] == 0) unique = 0;
        for (int j = i + 1; j < g_mmap_count; j++)
            if (g_mmap_vas[i] == g_mmap_vas[j]) { unique = 0; break; }
    }
    for (int i = 0; i < g_mmap_count; i++)
        if (g_mmap_vas[i]) (void)u_munmap((void *)(unsigned long)g_mmap_vas[i], 4096);
    ck(unique, "shared mmap state + thread-safe malloc");

    /* thread-directed signal: pthread_kill(worker, SIGUSR2) */
    g_tdir_ready = 0; g_tdir_seen = 0;
    signal(SIGUSR2, (unsigned long)tdir_handler);
    pthread_t kth;
    int kc = pthread_create(&kth, NULL, tdir_worker, NULL);
    while (kc == 0 && !g_tdir_ready) pthread_yield();
    int kk = (kc == 0) ? pthread_kill(kth, SIGUSR2) : -1;
    void *kret = NULL;
    int kj = (kc == 0) ? pthread_join(kth, &kret) : -1;
    signal(SIGUSR2, SIG_DFL);
    ck(kc == 0 && kk == 0 && kj == 0 && g_tdir_seen == SIGUSR2 &&
       kret == (void *)(long)SIGUSR2, "thread-directed signal (pthread_kill)");

    /* sigaction: handler + oldact + teslim */
    struct sigaction sa, oldsa, dflsa;
    memset(&sa, 0, sizeof(sa));
    memset(&oldsa, 0, sizeof(oldsa));
    sa.sa_handler = sa_handler_fn;
    g_sa_seen = 0;
    int sa_ok = (sigaction(SIGUSR2, &sa, &oldsa) == 0 &&
                 oldsa.sa_handler == SIG_DFL);
    int sa_kill = (kill(getpid(), SIGUSR2) == 0);
    memset(&dflsa, 0, sizeof(dflsa));
    dflsa.sa_handler = SIG_DFL;
    sigaction(SIGUSR2, &dflsa, NULL);
    ck(sa_ok && sa_kill && g_sa_seen == SIGUSR2, "sigaction handler + oldact");

    /* sigprocmask: bloklu sinyal pending kalir, acilinca teslim edilir */
    sigset_t sset, sold;
    signal(SIGUSR1, (unsigned long)sig_handler);
    g_sig_seen = 0;
    int sb = (sigemptyset(&sset) == 0 && sigaddset(&sset, SIGUSR1) == 0 &&
              sigprocmask(SIG_BLOCK, &sset, &sold) == 0);
    int sk_ok = (kill(getpid(), SIGUSR1) == 0);
    int masked_ok = (g_sig_seen == 0);
    int su = (sigprocmask(SIG_SETMASK, &sold, NULL) == 0);
    signal(SIGUSR1, SIG_DFL);
    ck(sb && sk_ok && masked_ok && su && g_sig_seen == SIGUSR1,
       "sigprocmask block/unblock pending");

    /* Faz 3.13: sa_mask handler sirasinda uygulanir, pending ertelenir */
    signal(SIGUSR1, SIG_DFL);
    signal(SIGUSR2, SIG_DFL);
    struct sigaction ma, mb;
    memset(&ma, 0, sizeof(ma));
    memset(&mb, 0, sizeof(mb));
    ma.sa_handler = mask_h1;
    sigemptyset(&ma.sa_mask);
    sigaddset(&ma.sa_mask, SIGUSR2);
    mb.sa_handler = mask_h2;
    g_mask_n = 0; g_mask_h2_seen = 0; g_mask_inner = 0; g_mask_h2 = 0;
    int ma_ok = (sigaction(SIGUSR1, &ma, NULL) == 0 &&
                 sigaction(SIGUSR2, &mb, NULL) == 0);
    int ma_raise = (ma_ok && raise(SIGUSR1) == 0);
    ck(ma_raise && g_mask_n == 2 && g_mask_order[0] == 1 && g_mask_order[1] == 2 &&
       g_mask_inner == 7 && g_mask_h2_seen == 1,
       "sa_mask blocks peer signal during handler + pending deferred");
    signal(SIGUSR1, SIG_DFL);
    signal(SIGUSR2, SIG_DFL);

    /* Faz 3.13: ic ice handler (SIGUSR1 handler'i icinde SIGUSR2) */
    memset(&ma, 0, sizeof(ma));
    memset(&mb, 0, sizeof(mb));
    ma.sa_handler = nest_h1;
    mb.sa_handler = nest_h2;
    g_nest_depth = 0; g_nest_max = 0; g_nest_ok = 0;
    int na_ok = (sigaction(SIGUSR1, &ma, NULL) == 0 &&
                 sigaction(SIGUSR2, &mb, NULL) == 0);
    int na_raise = (na_ok && raise(SIGUSR1) == 0);
    ck(na_raise && g_nest_ok == 3 && g_nest_max == 2 && g_nest_depth == 0,
       "nested signal handler delivery + sigreturn restore");
    signal(SIGUSR1, SIG_DFL);
    signal(SIGUSR2, SIG_DFL);

    /* Faz 3.13: SA_RESETHAND ilk teslimden sonra handler'i DFL yapar */
    memset(&ma, 0, sizeof(ma));
    ma.sa_handler = reset_h;
    ma.sa_flags = SA_RESETHAND;
    g_reset_count = 0;
    struct sigaction rq;
    memset(&rq, 0, sizeof(rq));
    int rs_ok = (sigaction(SIGUSR2, &ma, NULL) == 0 &&
                 raise(SIGUSR2) == 0 && g_reset_count == 1);
    int rs_query = (sigaction(SIGUSR2, NULL, &rq) == 0 && rq.sa_handler == SIG_DFL);
    ck(rs_ok && rs_query, "SA_RESETHAND resets disposition after first delivery");
    signal(SIGUSR2, SIG_DFL);

    /* Faz 3.13: RT sinyal + sigqueue degerleri + SA_SIGINFO */
    memset(&ma, 0, sizeof(ma));
    ma.sa_sigaction = rt_h;
    ma.sa_flags = SA_SIGINFO;
    sigset_t rtset, rtold, rtpend;
    sigemptyset(&rtset);
    sigaddset(&rtset, SIGRTMIN);
    g_rt_count = 0; g_rt_bad = 0;
    for (int i = 0; i < 4; i++) { g_rt_vals[i] = 0; g_rt_sigs[i] = 0; }
    int rt_ok = (sigaction(SIGRTMIN, &ma, NULL) == 0 &&
                 sigprocmask(SIG_BLOCK, &rtset, &rtold) == 0);
    union sigval rv1, rv2;
    rv1.sival_int = 111; rv2.sival_int = 222;
    int rt_q = (rt_ok && sigqueue(getpid(), SIGRTMIN, rv1) == 0 &&
                sigqueue(getpid(), SIGRTMIN, rv2) == 0);
    int rt_before = g_rt_count;
    int rt_pend = (sigpending(&rtpend) == 0 && sigismember(&rtpend, SIGRTMIN) == 1);
    int rt_unblock = (rt_ok && sigprocmask(SIG_SETMASK, &rtold, NULL) == 0);
    ck(rt_q && rt_before == 0 && rt_pend && rt_unblock && g_rt_count == 2 &&
       g_rt_sigs[0] == SIGRTMIN && g_rt_sigs[1] == SIGRTMIN &&
       g_rt_vals[0] == 111 && g_rt_vals[1] == 222 && g_rt_bad == 0,
       "RT signal queue + SA_SIGINFO sigqueue values");
    memset(&ma, 0, sizeof(ma));
    ma.sa_handler = SIG_DFL;
    sigaction(SIGRTMIN, &ma, NULL);

    /* Faz 3.13: SA_RESTART bloklu read'i kesip yeniden baslatir */
    int pfd[2];
    int rp_ok = (pipe(pfd) == 0);
    signal(SIGUSR1, SIG_DFL);
    memset(&ma, 0, sizeof(ma));
    ma.sa_handler = restart_h;
    ma.sa_flags = SA_RESTART;
    g_restart_seen = 0;
    int rp_set = (rp_ok && sigaction(SIGUSR1, &ma, NULL) == 0);
    long rch = -1;
    if (rp_set) {
        rch = fork();
        if (rch == 0) {
            close(pfd[0]);
            usleep(50000);
            kill(getppid(), SIGUSR1);
            usleep(50000);
            char c = 'R';
            write(pfd[1], &c, 1);
            close(pfd[1]);
            _exit(0);
        } else if (rch > 0) {
            close(pfd[1]);
            char c = 0;
            long nr = read(pfd[0], &c, 1);
            int st2 = 0;
            long wr = waitpid(rch, &st2, 0);
            close(pfd[0]);
            ck(nr == 1 && c == 'R' && g_restart_seen == 1 &&
               wr == rch && WIFEXITED(st2) && WEXITSTATUS(st2) == 0,
               "SA_RESTART interrupted read retries and completes");
        }
    }
    if (!rp_set) ck(0, "SA_RESTART pipe setup");
    signal(SIGUSR1, SIG_DFL);

    /* Faz 3.13: SA_RESTART yokken bloklu read EINTR doner */
    int pfd2[2];
    int rp2_ok = (pipe(pfd2) == 0);
    memset(&ma, 0, sizeof(ma));
    ma.sa_handler = restart_h;
    ma.sa_flags = 0;
    g_restart_seen = 0;
    int rp2_set = (rp2_ok && sigaction(SIGUSR1, &ma, NULL) == 0);
    if (rp2_set) {
        long rc2 = fork();
        if (rc2 == 0) {
            close(pfd2[0]);
            usleep(40000);
            kill(getppid(), SIGUSR1);
            usleep(40000);
            char c = 'N';
            write(pfd2[1], &c, 1);
            close(pfd2[1]);
            _exit(0);
        } else if (rc2 > 0) {
            close(pfd2[1]);
            char c = 0;
            long nr = read(pfd2[0], &c, 1);
            int st3 = 0;
            long wr = waitpid(rc2, &st3, 0);
            close(pfd2[0]);
            ck(nr == -4 && g_restart_seen == 1 && wr == rc2,
               "blocked read returns EINTR without SA_RESTART");
        }
    } else ck(0, "EINTR pipe setup");
    signal(SIGUSR1, SIG_DFL);

    /* Faz 3.15: sigaltstack + SA_ONSTACK */
    struct sigaltstack ass, aos;
    memset(&ass, 0, sizeof(ass));
    memset(&aos, 0, sizeof(aos));
    ass.ss_sp = g_altstack;
    ass.ss_flags = 0;
    ass.ss_size = sizeof(g_altstack);
    g_alt_ok = 0;
    int alt_set = (sigaltstack(&ass, &aos) == 0);
    memset(&ma, 0, sizeof(ma));
    ma.sa_handler = alt_h;
    ma.sa_flags = SA_ONSTACK;
    int alt_act = (sigaction(SIGUSR2, &ma, NULL) == 0);
    int alt_raise = raise(SIGUSR2);
    ck(alt_set && alt_act && alt_raise == 0 && g_alt_ok == 1,
       "sigaltstack + SA_ONSTACK handler alt yiginda calisir");
    signal(SIGUSR2, SIG_DFL);
    memset(&ass, 0, sizeof(ass));
    ass.ss_flags = SS_DISABLE;
    sigaltstack(&ass, NULL);

    /* Faz 3.15: sigsuspend sinyal gelene kadar bloklar, handler sonrasi doner */
    g_sus_seen = 0;
    signal(SIGUSR2, SIG_DFL);
    memset(&ma, 0, sizeof(ma));
    ma.sa_handler = sus_h;
    int sus_act = (sigaction(SIGUSR2, &ma, NULL) == 0);
    long susp_pid = fork();
    if (susp_pid == 0) {
        usleep(40000);
        kill(getppid(), SIGUSR2);
        usleep(20000);
        _exit(0);
    } else if (susp_pid > 0) {
        sigset_t su_empty;
        sigemptyset(&su_empty);
        int sr = sus_act ? sigsuspend(&su_empty) : -999;
        int sst = 0;
        long sw = waitpid(susp_pid, &sst, 0);
        ck(sr < 0 && g_sus_seen == 1 && sw == susp_pid,
           "sigsuspend handler ile uyanir ve kesintiyle doner");
    } else ck(0, "sigsuspend fork");
    signal(SIGUSR2, SIG_DFL);

    /* Faz 3.15: rt_sigqueueinfo degeri SA_SIGINFO handler'a ulasir */
    siginfo_t rqsi;
    memset(&rqsi, 0, sizeof(rqsi));
    rqsi.si_signo = SIGUSR2;
    rqsi.si_code = SI_QUEUE;
    rqsi.si_value.sival_int = 0x5678;
    g_rtq_val = 0; g_rtq_bad = 0;
    memset(&ma, 0, sizeof(ma));
    ma.sa_sigaction = rtq_h;
    ma.sa_flags = SA_SIGINFO;
    int rq_act = (sigaction(SIGUSR2, &ma, NULL) == 0);
    int rq_send = rt_sigqueueinfo(getpid(), SIGUSR2, &rqsi);
    ck(rq_act && rq_send == 0 && g_rtq_val == 0x5678 && !g_rtq_bad,
       "rt_sigqueueinfo siginfo degeri handler'a ulasir");
    signal(SIGUSR2, SIG_DFL);

    /* Faz 3.15: sigwait bloklu RT sinyali handler cagirmadan alir */
    sigset_t swset, swold;
    sigemptyset(&swset);
    sigaddset(&swset, SIGRTMIN + 2);
    g_sw_wrong = 0;
    signal(SIGRTMIN + 2, (unsigned long)sw_h);
    memset(&rqsi, 0, sizeof(rqsi));
    rqsi.si_signo = SIGRTMIN + 2;
    rqsi.si_code = SI_QUEUE;
    rqsi.si_value.sival_int = 0x2345;
    int sw_block = (sigprocmask(SIG_BLOCK, &swset, &swold) == 0);
    int sw_send = sw_block && (rt_sigqueueinfo(getpid(), SIGRTMIN + 2, &rqsi) == 0);
    int sw_got = 0;
    int sw_rc = sw_block ? sigwait(&swset, &sw_got) : -999;
    sigprocmask(SIG_SETMASK, &swold, NULL);
    signal(SIGRTMIN + 2, SIG_DFL);
    ck(sw_send && sw_rc == 0 && sw_got == SIGRTMIN + 2 && g_sw_wrong == 0,
       "sigwait bloklu RT sinyali handler cagirmadan alir");

    /* worker _exit process genelinde sonlandirmali (thread-only degil) */
    long ep = fork();
    if (ep == 0) {
        pthread_t ew;
        if (pthread_create(&ew, NULL, exit_worker, NULL) != 0) _exit(98);
        for (int i = 0; i < 20000; i++) u_yield();
        _exit(66);
    } else if (ep > 0) {
        int est = 0;
        long ew = waitpid(ep, &est, 0);
        ck(ew == ep && WIFEXITED(est) && WEXITSTATUS(est) == 55,
           "worker _exit terminates process");
    }

    /* per-thread TLS (uygulama + paylasimli kutuphane) */
    g_tls = 77;
    void *t1 = 0, *t2 = 0;
    ck(pthread_create(&th1, NULL, tls_worker, (void *)11L) == 0 &&
       pthread_create(&th2, NULL, tls_worker, (void *)22L) == 0, "tls create");
    ck(pthread_join(th1, &t1) == 0 && pthread_join(th2, &t2) == 0, "tls join");
    ck((long)t1 == 11 + 111 && (long)t2 == 22 + 122, "per-thread TLS izolasyon");
    ck(g_tls == 77, "ana thread TLS korunumu");

    /* signal + fork/waitpid + fork/exec */
    unsigned long oldh = signal(SIGUSR1, (unsigned long)sig_handler);
    g_sig_seen = 0;
    ck(oldh == SIG_DFL, "signal old handler");
    ck(kill(getpid(), SIGUSR1) == 0 && g_sig_seen == SIGUSR1, "signal delivery");
    signal(SIGUSR1, SIG_IGN);
    g_sig_seen = 0;
    kill(getpid(), SIGUSR1);
    ck(g_sig_seen == 0, "SIG_IGN");
    signal(SIGUSR1, SIG_DFL);

    static volatile int fork_var = 10;
    long pid = fork();
    if (pid == 0) {
        fork_var = 55;
        _exit(42);
    }
    ck(pid > 0, "fork parent");
    if (pid > 0) {
        int status = 0;
        long w = waitpid(pid, &status, 0);
        ck(w == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42, "fork/waitpid/exit");
        ck(fork_var == 10, "fork bellek izolasyonu");
    }
    pid = fork();
    if (pid == 0) {
        execve("/mem/exec64", NULL, NULL);
        _exit(99);
    }
    ck(pid > 0, "exec fork parent");
    if (pid > 0) {
        int status = 0;
        long w = waitpid(pid, &status, 0);
        ck(w == pid && WIFEXITED(status) && WEXITSTATUS(status) == 77, "fork+execve");
    }
    /* Faz 3.11: gercek dinamik execve + argv/envp (ldso64 hedefi dogrudan yukler) */
    pid = fork();
    if (pid == 0) {
        char *av[] = { "fake-argv0", "iki kelime", "quote'x", "bosluklu iki", NULL };
        char *ev[] = { "EXEC_ENV_TEST=hello world", "PATH=/bin", NULL };
        execve("/boot/apps/wargv64dyn.elf", av, ev);
        _exit(99);
    }
    ck(pid > 0, "dynamic exec fork parent");
    if (pid > 0) {
        int status = 0;
        long w = waitpid(pid, &status, 0);
        ck(w == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0,
           "fork+dynamic execve argv/envp");
    }

    printf("[CONF] pass=%d fail=%d\n", g_pass, g_fail);
    if (g_fail == 0) printf("[CONF] ALL PASS\n");
    u_exit(g_fail ? 1 : 0);
}

void _start(long argc, char **argv, char **envp)
{
    (void)argc; (void)argv; (void)envp;
    u_exit(conf_main());
}
