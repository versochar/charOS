/* Faz 3.9: cok cekirdekli kernel-thread dagitim testi (4 vCPU QMP). */
#include "user64/charos64.h"

#define MC_NW 3
static volatile int g_ready, g_go, g_alloc_fail, g_cpu_ok;
static volatile int g_cpu[MC_NW];
static volatile int g_mmap_n;
static u64 g_vas[MC_NW * 2];
static volatile int g_fd = -1;

static void *mc_worker(void *arg)
{
    long id = (long)arg;
    g_cpu[id] = (int)u_getcpu();
    __atomic_fetch_add(&g_ready, 1, __ATOMIC_SEQ_CST);
    while (!__atomic_load_n(&g_go, __ATOMIC_ACQUIRE)) __asm__ volatile("pause");
    for (int i = 0; i < 120; i++) {
        u8 *p = (u8 *)malloc(64);
        if (!p) { __atomic_store_n(&g_alloc_fail, 1, __ATOMIC_SEQ_CST); break; }
        for (int k = 0; k < 64; k++) p[k] = (u8)(id + i + k);
        if (p[0] != (u8)(id + i) || p[63] != (u8)(id + i + 63))
            __atomic_store_n(&g_alloc_fail, 1, __ATOMIC_SEQ_CST);
        free(p);
    }
    for (int i = 0; i < 2; i++) {
        long va = u_mmap(4096);
        if (va > 0) {
            int idx = __atomic_fetch_add(&g_mmap_n, 1, __ATOMIC_SEQ_CST);
            if (idx < MC_NW * 2) {
                g_vas[idx] = (u64)va;
                ((volatile u8 *)(unsigned long)va)[0] = (u8)(id * 8 + i + 1);
            }
        } else {
            __atomic_store_n(&g_alloc_fail, 1, __ATOMIC_SEQ_CST);
        }
    }
    if (id == 0) {
        int fd = open("/tmp/mc_shared.txt", O_WRONLY | O_CREAT | O_TRUNC);
        g_fd = fd;
        if (fd >= 0) write(fd, "mc", 2);
    }
    printf("[MC] worker id=%ld cpu=%d\n", id, g_cpu[id]);
    return (void *)(long)(g_cpu[id] + 100);
}

/* Faz 3.10: cross-CPU pthread_kill + handler yayilimi */
static volatile int g_sig_ready, g_sig_seen;
static volatile int g_sig_target_cpu;
static void mc_sig_handler(int sig) { g_sig_seen = sig; }
static void *mc_sig_worker(void *arg)
{
    (void)arg;
    g_sig_target_cpu = (int)u_getcpu();
    __atomic_store_n(&g_sig_ready, 1, __ATOMIC_SEQ_CST);
    for (volatile u64 spin = 0; spin < 500000000ULL && !g_sig_seen; spin++) { }
    return (void *)(long)g_sig_seen;
}

/* Faz 4.13: seccomp TSYNC + user-notify (listener token + event reply) */
static volatile int g_nw_ready, g_nw_go, g_nw_ready2, g_nw_go2;
static volatile long g_nw_result, g_nw_result2;
static void *mc_notify_worker(void *arg)
{
    (void)arg;
    __atomic_store_n(&g_nw_ready, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&g_nw_go, __ATOMIC_ACQUIRE)) __asm__ volatile("pause");
    long r = u_getuid();
    g_nw_result = r;
    __atomic_store_n(&g_nw_ready2, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&g_nw_go2, __ATOMIC_ACQUIRE)) __asm__ volatile("pause");
    long r2 = u_getuid();
    g_nw_result2 = r2;
    return (void *)r2;
}

/* Faz 3.14: VFS yolundan execve + cok thread'li lider execve */
static volatile int g_spin_ready;
static void *mc_spin_worker(void *arg)
{
    (void)arg;
    __atomic_fetch_add(&g_spin_ready, 1, __ATOMIC_SEQ_CST);
    for (;;) __asm__ volatile("pause");
    return NULL;
}
static int mc_copy_file(const char *src, const char *dst)
{
    int in = open(src, O_RDONLY);
    if (in < 0) return -1;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC);
    if (out < 0) { close(in); return -1; }
    u8 buf[512];
    int ok = 1;
    for (;;) {
        long n = read(in, buf, sizeof(buf));
        if (n < 0) { ok = 0; break; }
        if (n == 0) break;
        long off = 0;
        while (off < n) {
            long w = write(out, buf + off, n - off);
            if (w <= 0) { ok = 0; break; }
            off += w;
        }
        if (!ok) break;
    }
    close(in); close(out);
    return ok ? 0 : -1;
}

/* Faz 3.10: uzak CPU'daki worker _exit(55) tum thread grubunu bitirmeli */
static volatile int g_exit_ready, g_exit_go, g_exit_claim;
static volatile int g_exit_leader_cpu;
static void *mc_exit_worker(void *arg)
{
    (void)arg;
    int c = (int)u_getcpu();
    __atomic_fetch_add(&g_exit_ready, 1, __ATOMIC_SEQ_CST);
    while (!__atomic_load_n(&g_exit_go, __ATOMIC_ACQUIRE)) __asm__ volatile("pause");
    if (c != g_exit_leader_cpu &&
        __atomic_exchange_n(&g_exit_claim, 1, __ATOMIC_SEQ_CST) == 0) {
        printf("[MC] exit_worker cpu=%d\n", c);
        _exit(55);
    }
    for (;;) __asm__ volatile("pause");
}

void _start(long argc, char **argv, char **envp)
{
    (void)argc; (void)argv; (void)envp;
    int fail = 0;
    pthread_t th[MC_NW];
    unlink("/tmp/mc_shared.txt");
    for (long i = 0; i < MC_NW; i++)
        if (pthread_create(&th[i], NULL, mc_worker, (void *)i) != 0) {
            printf("[MC] create FAIL %ld\n", i);
            u_exit(2);
        }
    while (__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) < MC_NW) u_yield();
    __atomic_store_n(&g_go, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < MC_NW; i++) {
        void *rv = NULL;
        if (pthread_join(th[i], &rv) != 0) fail = 1;
    }
    int mask = 0;
    for (int i = 0; i < MC_NW; i++)
        if (g_cpu[i] >= 0 && g_cpu[i] < 4) mask |= (1 << g_cpu[i]);
    int ncpu = 0;
    for (int i = 0; i < 4; i++) if (mask & (1 << i)) ncpu++;
    printf("[MC] unique_cpus=%d mask=0x%x\n", ncpu, mask);
    if (ncpu < 2) { printf("[MC] FAIL dagitim tek cpu\n"); fail = 1; }
    if (__atomic_load_n(&g_alloc_fail, __ATOMIC_SEQ_CST)) {
        printf("[MC] FAIL malloc/mmap\n"); fail = 1;
    }
    int mapped = __atomic_load_n(&g_mmap_n, __ATOMIC_SEQ_CST);
    int uniq = (mapped == MC_NW * 2);
    for (int i = 0; i < mapped && uniq; i++) for (int j = i + 1; j < mapped; j++)
        if (g_vas[i] == g_vas[j]) { uniq = 0; break; }
    if (!uniq) { printf("[MC] FAIL mmap cakismasi mapped=%d\n", mapped); fail = 1; }
    for (int i = 0; i < mapped; i++)
        if (g_vas[i]) (void)u_munmap((void *)(unsigned long)g_vas[i], 4096);
    int fd_ok = 0;
    if (g_fd >= 0) {
        char fb[4];
        memset(fb, 0, sizeof(fb));
        if (lseek(g_fd, 0, SEEK_SET) == 0 && read(g_fd, fb, 2) == 2 &&
            fb[0] == 'm' && fb[1] == 'c') fd_ok = 1;
        close(g_fd);
    }
    unlink("/tmp/mc_shared.txt");
    if (!fd_ok) { printf("[MC] FAIL paylasimli fd\n"); fail = 1; }
    /* Faz 3.10: cross-CPU sinyal (handler thread olusturulduktan sonra kurulur) */
    signal(SIGUSR2, SIG_DFL);
    g_sig_ready = 0; g_sig_seen = 0; g_sig_target_cpu = -1;
    pthread_t sth;
    int sc = pthread_create(&sth, NULL, mc_sig_worker, NULL);
    while (sc == 0 && !__atomic_load_n(&g_sig_ready, __ATOMIC_ACQUIRE)) u_yield();
    if (sc == 0) {
        unsigned long oldh = signal(SIGUSR2, (unsigned long)mc_sig_handler);
        int sk = pthread_kill(sth, SIGUSR2);
        void *srv = NULL;
        if (pthread_join(sth, &srv) != 0 || sk != 0 || oldh != SIG_DFL ||
            g_sig_seen != SIGUSR2 || srv != (void *)(long)SIGUSR2) {
            printf("[MC] FAIL pthread_kill sk=%d seen=%d ret=%ld\n",
                   sk, g_sig_seen, (long)srv);
            fail = 1;
        } else {
            printf("[MC] pthread_kill ok cpu=%d\n", g_sig_target_cpu);
        }
        signal(SIGUSR2, SIG_DFL);
    } else {
        printf("[MC] FAIL sig thread create\n");
        fail = 1;
    }

    /* Faz 3.10: cross-CPU worker _exit -> surec status 55 */
    g_exit_ready = 0; g_exit_go = 0; g_exit_claim = 0;
    long ep = fork();
    if (ep == 0) {
        g_exit_leader_cpu = (int)u_getcpu();
        pthread_t ew[3];
        for (int i = 0; i < 3; i++)
            if (pthread_create(&ew[i], NULL, mc_exit_worker, NULL) != 0) _exit(98);
        while (__atomic_load_n(&g_exit_ready, __ATOMIC_ACQUIRE) < 3) u_yield();
        __atomic_store_n(&g_exit_go, 1, __ATOMIC_RELEASE);
        for (int i = 0; i < 100000; i++) u_yield();
        _exit(66);
    } else if (ep > 0) {
        int est = 0;
        long wr = waitpid(ep, &est, 0);
        if (wr != ep || !WIFEXITED(est) || WEXITSTATUS(est) != 55) {
            printf("[MC] FAIL worker_exit wr=%ld st=0x%x\n", wr, est);
            fail = 1;
        } else {
            printf("[MC] worker_exit status=55\n");
        }
    } else {
        printf("[MC] FAIL fork\n");
        fail = 1;
    }

    /* Faz 3.14: /tmp VFS yolu + cok thread'li surecte lider execve */
    unlink("/tmp/mcargv.elf");
    int cpok = (mc_copy_file("/boot/apps/wargv64dyn.elf", "/tmp/mcargv.elf") == 0);
    long mxp = fork();
    if (mxp == 0) {
        g_spin_ready = 0;
        pthread_t xt[3];
        for (int i = 0; i < 3; i++)
            if (pthread_create(&xt[i], NULL, mc_spin_worker, NULL) != 0) _exit(97);
        while (__atomic_load_n(&g_spin_ready, __ATOMIC_ACQUIRE) < 3) u_yield();
        char *av[] = { "fake-argv0", "iki kelime", "quote'x", "bosluklu iki", NULL };
        char *ev[] = { "EXEC_ENV_TEST=hello world", "PATH=/bin", NULL };
        execve("/tmp/mcargv.elf", av, ev);
        _exit(77);
    } else if (mxp > 0) {
        int mst = 0;
        long mw = waitpid(mxp, &mst, 0);
        if (!cpok || mw != mxp || !WIFEXITED(mst) || WEXITSTATUS(mst) != 0) {
            printf("[MC] FAIL mtexec_vfs cp=%d wr=%ld st=0x%x\n", cpok, mw, mst);
            fail = 1;
        } else {
            printf("[MC] mtexec_vfs status=0\n");
        }
    } else {
        printf("[MC] FAIL mtexec fork\n");
        fail = 1;
    }
    unlink("/tmp/mcargv.elf");

    /* Faz 4.13: seccomp TSYNC + NEW_LISTENER + NOTIFY blocking/reply */
    {
        static const struct u_seccomp_insn sc_prog[4] = {
            { U_SECCOMP_OP_LD_NR, 0, 0, 0 },
            { U_SECCOMP_OP_JMP_EQ, 1, 0, SYS_GETUID },
            { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_ALLOW },
            { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_NOTIFY },
        };
        g_nw_ready = 0; g_nw_go = 0; g_nw_result = -777;
        g_nw_ready2 = 0; g_nw_go2 = 0; g_nw_result2 = -777;
        pthread_t nth;
        if (pthread_create(&nth, NULL, mc_notify_worker, NULL) != 0) {
            printf("[MC] FAIL seccomp_notify thread create\n"); fail = 1;
        } else {
            while (!__atomic_load_n(&g_nw_ready, __ATOMIC_ACQUIRE)) u_yield();
            long tok = u_seccomp_flags(sc_prog, 4,
                                       U_SECCOMP_F_TSYNC | U_SECCOMP_F_NEW_LISTENER);
            int nt_ok = (tok > 0);
            struct u_seccomp_event ev;
            long got = 0;
            if (nt_ok) {
                __atomic_store_n(&g_nw_go, 1, __ATOMIC_RELEASE);
                for (int spin = 0; spin < 4000000; spin++) {
                    got = u_seccomp_event_get((u32)tok, &ev);
                    if (got == 1) break;
                    u_yield();
                }
                if (got == 1 && ev.kind == 0 && ev.nr == SYS_GETUID) {
                    if (u_seccomp_event_reply(ev.id, U_SECCOMP_SUPER_RETVAL, 4242) != 0)
                        nt_ok = 0;
                    if (nt_ok) {
                        for (int spin = 0; spin < 4000000; spin++) {
                            if (__atomic_load_n(&g_nw_ready2, __ATOMIC_ACQUIRE)) break;
                            u_yield();
                        }
                        if (!__atomic_load_n(&g_nw_ready2, __ATOMIC_ACQUIRE)) nt_ok = 0;
                    }
                    if (nt_ok) {
                        __atomic_store_n(&g_nw_go2, 1, __ATOMIC_RELEASE);
                        long got2 = 0;
                        struct u_seccomp_event ev2;
                        for (int spin = 0; spin < 4000000; spin++) {
                            got2 = u_seccomp_event_get((u32)tok, &ev2);
                            if (got2 == 1) break;
                            u_yield();
                        }
                        if (got2 == 1 && ev2.kind == 0 && ev2.nr == SYS_GETUID &&
                            ev2.pid != 0 &&
                            u_seccomp_event_reply(ev2.id, U_SECCOMP_SUPER_ALLOW, 0) == 0)
                            nt_ok = 1;
                        else { nt_ok = 0; if (got2 == 1) (void)u_seccomp_event_cancel(ev2.id); }
                    }
                } else {
                    nt_ok = 0;
                    if (got == 1) (void)u_seccomp_event_cancel(ev.id);
                }
            } else {
                __atomic_store_n(&g_nw_go, 1, __ATOMIC_RELEASE);
            }
            void *nrv = NULL;
            if (pthread_join(nth, &nrv) != 0) nt_ok = 0;
            if (!nt_ok || got != 1 || ev.kind != 0 || ev.nr != SYS_GETUID ||
                ev.pid == 0 || g_nw_result != 4242 || g_nw_result2 != 0) {
                printf("[MC] seccomp_tsync_notify FAIL tok=%ld got=%ld nr=%u pid=%u result=%ld allow=%ld\n",
                       tok, got, got == 1 ? ev.nr : 0, got == 1 ? ev.pid : 0u,
                       g_nw_result, g_nw_result2);
                fail = 1;
            } else {
                printf("[MC] seccomp_tsync_notify tok=%ld nr=%u pid=%u result=%ld allow=%ld\n",
                       tok, ev.nr, ev.pid, g_nw_result, g_nw_result2);
            }
        }
    }

    if (fail) { printf("[MC] FAIL\n"); u_exit(1); }
    printf("[MC] ALL PASS\n");
    u_exit(0);
}
