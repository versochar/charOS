/* charOS PTY/spawn yardimci testi (wptytest64): posix_openpt/grantpt/
 * unlockpt/ptsname/TIOCGPTPEER ve spawn_child_fds secili stdio + dogrulama. */
#include "user64/charos64.h"

static int pref(const char *s, const char *p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}
static void console_line(long cfd, const char *s) {
    if (cfd >= 0) (void)u_write_fd((int)cfd, s, u_strlen(s));
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long cfd = u_open("/dev/console", O_WRONLY);
    int pty_ok = 0;
    long master = u_posix_openpt(O_RDWR | O_NONBLOCK);
    if (master >= 0) {
        if (u_grantpt((int)master) == 0 && u_unlockpt((int)master) == 0) {
            char path[32];
            if (u_ptsname((int)master, path, sizeof(path)) == 0 && pref(path, "/dev/pts/")) {
                int slave = (int)u_ioctl((int)master, TIOCGPTPEER,
                                         (void *)(long)(O_RDWR | O_NONBLOCK));
                if (slave >= 0) {
                    const char *m1 = "pty-peer";
                    long w1 = u_write_fd(slave, m1, 8);
                    char b[32];
                    long n1 = u_read_fd((int)master, b, sizeof(b));
                    int ok1 = (w1 == 8 && n1 == 8 && b[0] == 'p' && b[7] == 'r');
                    const char *m2 = "pty-back\n";
                    long w2 = u_write_fd((int)master, m2, 9);
                    long n2 = u_read_fd(slave, b, sizeof(b));
                    int ok2 = (w2 == 9 && n2 >= 9 && pref(b, "pty-back"));
                    if (ok1 && ok2) pty_ok = 1;
                    (void)u_close(slave);
                }
            }
        }
        (void)u_close((int)master);
    }
    u_puts(pty_ok ? "[WPTY] PASS helpers+TIOCGPTPEER\n" : "[WPTY] FAIL\n");
    console_line(cfd, pty_ok ? "[WPTY] PASS helpers+TIOCGPTPEER\n" : "[WPTY] FAIL\n");

    int sp_ok = 0;
    int pfd[2];
    if (u_pipe(pfd) == 0) {
        int fds[3] = {0, pfd[1], 2};
        long pid = u_spawn_child_fds("wecho64", "wecho64 selected-ok", fds);
        (void)u_close(pfd[1]);
        if (pid > 0) {
            char b[64];
            long n = u_read_fd(pfd[0], b, sizeof(b));
            int st = 0;
            long wr = 0;
            while ((wr = u_waitpid(pid, &st, 0)) == 0) u_sleep_ms(1);
            if (wr == pid && n >= 11 && pref(b, "selected-ok")) sp_ok++;
        }
        (void)u_close(pfd[0]);
    }
    long bad1 = u_spawn_child_fds("wecho64", "wecho64 x", (const int *)0x1234);
    int badfds[3] = {0, 30, 2};
    long bad2 = u_spawn_child_fds("wecho64", "wecho64 x", badfds);
    if (bad1 < 0 && bad2 < 0) sp_ok += 2;
    u_puts(sp_ok == 3 ? "[WSPAWN] PASS selected-fds+validation\n" : "[WSPAWN] FAIL\n");
    console_line(cfd, sp_ok == 3 ? "[WSPAWN] PASS selected-fds+validation\n" : "[WSPAWN] FAIL\n");
    if (cfd >= 0) (void)u_close((int)cfd);
    u_exit(0);
}
