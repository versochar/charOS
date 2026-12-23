/* charOS /boot/apps/wgrep64: satir icinde alt dizgi arama. */
#include "user64/charos64.h"
#include "wutil.h"

static int grep_fd(int fd, const char *pat, int *matched) {
    char chunk[128];
    char line[256];
    int len = 0;
    for (;;) {
        long n = u_read_fd(fd, chunk, sizeof(chunk));
        if (n == 0) break;
        if (n < 0) { if (n == -11 || n == -4) { u_sleep_ms(1); continue; } return -1; }
        for (long i = 0; i < n; i++) {
            char c = chunk[i];
            if (c == '\n') {
                line[len] = 0;
                if (wu_contains(line, pat)) {
                    u_write(line, (unsigned long)len); u_write("\n", 1); *matched = 1;
                }
                len = 0;
            } else if (len < 255) {
                line[len++] = c;
            }
        }
    }
    if (len > 0) {
        line[len] = 0;
        if (wu_contains(line, pat)) {
            u_write(line, (unsigned long)len); u_write("\n", 1); *matched = 1;
        }
    }
    return 0;
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    char buf[256]; char *argv[16];
    wu_copy_args(buf, sizeof(buf));
    int argc = wu_split(buf, argv, 16);
    if (argc < 2) { wu_err("wgrep64: usage: wgrep64 <pattern> [file...]\n"); u_exit(2); }
    const char *pat = argv[1];
    int matched = 0, rc = 0;
    if (argc < 3) {
        if (grep_fd(0, pat, &matched) != 0) rc = 2;
    } else {
        for (int i = 2; i < argc; i++) {
            char path[128];
            wu_resolve(argv[i], path, sizeof(path));
            long fd = u_open(path, O_RDONLY);
            if (fd < 0) { wu_err("wgrep64: cannot open "); wu_err(path); wu_err("\n"); rc = 2; continue; }
            if (grep_fd((int)fd, pat, &matched) != 0) rc = 2;
            (void)u_close((int)fd);
        }
    }
    if (rc) u_exit(rc);
    u_exit(matched ? 0 : 1);
}
