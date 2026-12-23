/* charOS /boot/apps/wkill64: pid'e sinyal gonder. */
#include "user64/charos64.h"
#include "wutil.h"

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    char buf[256]; char *argv[16];
    wu_copy_args(buf, sizeof(buf));
    int argc = wu_split(buf, argv, 16);
    if (argc < 2) { wu_err("wkill64: usage: wkill64 <pid> [sig]\n"); u_exit(1); }
    long pid = wu_long(argv[1]);
    int sig = argc >= 3 ? (int)wu_long(argv[2]) : SIGTERM;
    if (pid <= 0) { wu_err("wkill64: invalid pid\n"); u_exit(1); }
    if (u_kill(pid, sig) != 0) { wu_err("wkill64: signal failed\n"); u_exit(1); }
    u_exit(0);
}
