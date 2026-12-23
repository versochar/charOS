/* charOS /boot/apps/wcat64: dosya/stdin -> stdout kopyalama. */
#include "user64/charos64.h"
#include "wutil.h"

static void cat_fd(int fd) {
    char b[256];
    for (;;) {
        long n = u_read_fd(fd, b, sizeof(b));
        if (n == 0) break;
        if (n < 0) { if (n == -11 || n == -4) { u_sleep_ms(1); continue; } break; }
        long off = 0;
        while (off < n) {
            long w = u_write_fd(1, b + off, (unsigned long)(n - off));
            if (w <= 0) break;
            off += w;
        }
    }
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    char buf[256]; char *argv[16];
    wu_copy_args(buf, sizeof(buf));
    int argc = wu_split(buf, argv, 16);
    if (argc < 2) { cat_fd(0); u_exit(0); }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char path[128];
        wu_resolve(argv[i], path, sizeof(path));
        long fd = u_open(path, O_RDONLY);
        if (fd < 0) { wu_err("wcat64: cannot open "); wu_err(path); wu_err("\n"); rc = 1; continue; }
        cat_fd((int)fd);
        (void)u_close((int)fd);
    }
    u_exit(rc);
}
