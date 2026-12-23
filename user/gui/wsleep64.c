/* charOS /boot/apps/wsleep64: milisaniye uyku yardimcisi. */
#include "user64/charos64.h"
#include "wutil.h"

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    char buf[256]; char *argv[16];
    wu_copy_args(buf, sizeof(buf));
    int argc = wu_split(buf, argv, 16);
    if (argc < 2) { wu_err("wsleep64: usage: wsleep64 <ms>\n"); u_exit(1); }
    long ms = wu_long(argv[1]);
    if (ms < 0) ms = 0;
    while (ms > 0) {
        unsigned long step = (unsigned long)(ms > 1000 ? 1000 : ms);
        u_sleep_ms(step);
        ms -= (long)step;
    }
    u_exit(0);
}
