/* charOS tray istemcisi (wltray64): wl64 tray protokolu ile i3bar'a
 * kayit olur, tiklama olayini seri loga yazar. */
#include "user64/charos64.h"
#include "user64/wl64.h"

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long conn = -1;
    for (int tries = 0; tries < 200 && conn < 0; tries++) {
        conn = wl64_connect();
        if (conn < 0) u_sleep_ms(5);
    }
    if (conn < 0) { u_puts("[TRAY] connect fail\n"); u_exit(2); }
    if (wl64_tray_add((int)conn, 1u, 0x00CC8844u, "T") != 0) {
        u_puts("[TRAY] add fail\n"); u_exit(3);
    }
    u_puts("[TRAY] registered\n");
    for (;;) {
        struct wl64_msg m;
        int r = wl64_recv_msg((int)conn, &m);
        if (r == 1) {
            if (m.opcode == WL_EV_TRAY_CLICK) {
                u_puts("[TRAY] click id="); u_print_dec((u64)m.object);
                u_puts(" button="); u_print_dec((u64)m.a); u_puts("\n");
            } else if (m.opcode == WL_EV_CLOSE) break;
        } else if (r < 0) break;
        else u_sleep_ms(5);
    }
    u_exit(0);
}
