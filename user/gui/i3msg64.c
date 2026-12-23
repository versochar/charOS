/* charOS 64-bit i3-msg IPC istemcisi (i3msg64): compositora parcali
 * WL_OP_I3_MSG gonderir, WL_EV_I3_REPLY parcalarini toplar ve seri
 * konsola yazar. Arguman verilirse onu calistirir:
 *   i3msg64 get_version
 *   i3msg64 -t get_workspaces
 *   i3msg64 workspace 2
 * Arguman yoksa varsayilan sorgu setini calistirir. */
#include "user64/charos64.h"
#include "user64/wl64.h"

static int i3msg_send(int conn, u32 seq, const char *cmd, char *out, int max) {
    (void)conn;
    if (wl64_i3_send(conn, seq, cmd) < 0) return -1;
    int total = -1, got = 0;
    long start = u_getticks();
    while (u_getticks() - start < 2000) {
        struct wl64_msg r;
        int rr = wl64_recv_msg(conn, &r);
        if (rr == 1) {
            if (r.opcode == WL_EV_I3_REPLY) {
                if (r.d != seq) continue;
                int off = (int)r.a, tlen = (int)r.b, clen = (int)r.c;
                if (tlen < 0) tlen = 0;
                if (tlen > max - 1) tlen = max - 1;
                total = tlen;
                if (off >= 0 && off < max - 1) {
                    int n = clen;
                    if (n < 0) n = 0;
                    if (off + n > max - 1) n = max - 1 - off;
                    for (int i = 0; i < n; i++) out[off + i] = r.text[i];
                    if (off + n > got) got = off + n;
                }
                if (total <= 0 || got >= total) break;
            }
        } else if (rr < 0) {
            break;
        } else {
            u_sleep_ms(1);
        }
    }
    if (total < 0) return -1;
    if (total > got) total = got;
    out[total] = 0;
    return total;
}

static void i3msg_print(const char *label, const char *buf, int n) {
    u_puts("[I3MSG] ");
    u_puts(label);
    u_puts(": ");
    if (n >= 0) {
        for (int k = 0; k < n; k++) {
            char ch = buf[k];
            if (ch == '\n' || ch == '\r') continue;
            u_putc(ch);
        }
    } else {
        u_puts("(zaman asimi)");
    }
    u_puts("\n");
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long conn = -1;
    for (int tries = 0; tries < 200 && conn < 0; tries++) {
        conn = wl64_connect();
        if (conn < 0) u_sleep_ms(5);
    }
    if (conn < 0) {
        u_puts("[I3MSG] connect fail\n");
        u_exit(2);
    }
    static char buf[16384];
    const char *args = (const char *)(unsigned long)U_GUI_ARG_VA;
    char cmd[256];
    int ci = 0;
    if (args && args[0]) {
        const char *p = args;
        while (*p == ' ' || *p == '\t') p++;
        if (*p && *p != '-') {
            while (*p && *p != ' ' && *p != '\t') p++;
            while (*p == ' ' || *p == '\t') p++;
        }
        while (*p && ci < 255) cmd[ci++] = *p++;
    }
    cmd[ci] = 0;
    if (ci > 0) {
        int n = i3msg_send((int)conn, 1u, cmd, buf, sizeof(buf));
        i3msg_print(cmd, buf, n);
    } else {
        static const char *const cmds[] = {
            "get_version", "get_workspaces", "get_tree", "get_marks", "get_outputs"
        };
        for (int i = 0; i < 5; i++) {
            int n = i3msg_send((int)conn, (u32)(i + 1), cmds[i], buf, sizeof(buf));
            i3msg_print(cmds[i], buf, n);
        }
    }
    u_puts("[I3MSG] done\n");
    (void)wl64_close((int)conn);
    u_exit(0);
}
