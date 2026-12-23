/* charOS /boot/apps/wwc64: satir/kelime/bayt sayaci. */
#include "user64/charos64.h"
#include "wutil.h"

struct wc_res { unsigned long lines, words, bytes; };

static int wc_fd(int fd, struct wc_res *r) {
    char b[128];
    int inword = 0;
    for (;;) {
        long n = u_read_fd(fd, b, sizeof(b));
        if (n == 0) break;
        if (n < 0) { if (n == -11 || n == -4) { u_sleep_ms(1); continue; } return -1; }
        r->bytes += (unsigned long)n;
        for (long i = 0; i < n; i++) {
            char c = b[i];
            if (c == '\n') r->lines++;
            if (wu_space(c)) {
                if (inword) { r->words++; inword = 0; }
            } else inword = 1;
        }
    }
    if (inword) r->words++;
    return 0;
}

static void print_res(const struct wc_res *r, const char *name) {
    u_print_dec(r->lines); u_puts(" ");
    u_print_dec(r->words); u_puts(" ");
    u_print_dec(r->bytes);
    if (name) { u_puts(" "); u_puts(name); }
    u_puts("\n");
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    char buf[256]; char *argv[16];
    wu_copy_args(buf, sizeof(buf));
    int argc = wu_split(buf, argv, 16);
    if (argc < 2) {
        struct wc_res r = {0, 0, 0};
        if (wc_fd(0, &r) != 0) u_exit(1);
        print_res(&r, 0);
        u_exit(0);
    }
    int rc = 0;
    struct wc_res total = {0, 0, 0};
    for (int i = 1; i < argc; i++) {
        char path[128];
        wu_resolve(argv[i], path, sizeof(path));
        long fd = u_open(path, O_RDONLY);
        if (fd < 0) { wu_err("wwc64: cannot open "); wu_err(path); wu_err("\n"); rc = 1; continue; }
        struct wc_res r = {0, 0, 0};
        if (wc_fd((int)fd, &r) != 0) rc = 1;
        (void)u_close((int)fd);
        print_res(&r, path);
        total.lines += r.lines; total.words += r.words; total.bytes += r.bytes;
    }
    if (argc > 2) print_res(&total, "total");
    u_exit(rc);
}
