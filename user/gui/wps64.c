/* charOS /boot/apps/wps64: temel surec bilgisi (kullanici API'si sinirli). */
#include "user64/charos64.h"
#include "wutil.h"

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    u_puts("PID PPID CMD\n");
    u_print_dec((u64)u_getpid());
    u_puts(" ");
    u_print_dec((u64)u_getppid());
    u_puts(" wps64\n");
    u_exit(0);
}
