/* charOS /boot/apps/wls64: dizin listeleme yardimcisi. */
#include "user64/charos64.h"
#include "wutil.h"

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    char buf[256]; char *argv[16];
    wu_copy_args(buf, sizeof(buf));
    int argc = wu_split(buf, argv, 16);
    char path[128];
    if (argc >= 2) wu_resolve(argv[1], path, sizeof(path));
    else if (u_getcwd(path, sizeof(path)) <= 0) wu_copy(path, sizeof(path), "/");
    long fd = u_open(path, O_RDONLY | O_DIRECTORY);
    if (fd < 0) { wu_err("wls64: cannot open "); wu_err(path); wu_err("\n"); u_exit(1); }
    char name[128]; int cnt = 0;
    for (;;) {
        long r = u_readdir((int)fd, name, sizeof(name) - 1);
        if (r <= 0) break;
        name[r] = 0;
        u_puts(name); u_puts("  "); cnt++;
    }
    if (!cnt) u_puts("(empty)");
    u_puts("\n");
    (void)u_close((int)fd);
    u_exit(0);
}
