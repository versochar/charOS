/* charOS 64-bit i3 IPC event istemcisi (i3event64).
 * WL_OP_I3_SUBSCRIBE ile workspace/window/mode/binding olaylarina abone
 * olur, WL_EV_I3_EVENT parcalarini toplayip seri konsola yazar. */
#include "user64/charos64.h"
#include "user64/wl64.h"

static const char *ev_name(u32 bit) {
    switch (bit) {
    case 1u: return "workspace";
    case 2u: return "output";
    case 4u: return "mode";
    case 8u: return "window";
    case 16u: return "binding";
    case 32u: return "shutdown";
    case 64u: return "tick";
    default: return "event";
    }
}
static u32 parse_mask(const char *s) {
    if (!s || !s[0]) return 1u | 4u | 8u | 16u;
    u32 m = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] == 'w' && s[i + 1] == 'o' && s[i + 2] == 'r') { m |= 1u; i += 2; }
        else if (s[i] == 'w' && s[i + 1] == 'i') { m |= 8u; i++; }
        else if (s[i] == 'm' && s[i + 1] == 'o') { m |= 4u; i++; }
        else if (s[i] == 'b' && s[i + 1] == 'i') { m |= 16u; i++; }
        else if (s[i] == 'o' && s[i + 1] == 'u') { m |= 2u; i++; }
        else if (s[i] == 't' && s[i + 1] == 'i') { m |= 64u; i++; }
        else if (s[i] == 's' && s[i + 1] == 'h') { m |= 32u; i++; }
    }
    return m ? m : (1u | 4u | 8u | 16u);
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long conn = -1;
    for (int tries = 0; tries < 200 && conn < 0; tries++) {
        conn = wl64_connect();
        if (conn < 0) u_sleep_ms(5);
    }
    if (conn < 0) {
        u_puts("[I3EVENT] connect fail\n");
        u_exit(2);
    }
    const char *args = (const char *)(unsigned long)U_GUI_ARG_VA;
    const char *ap = args;
    if (ap && ap[0]) {
        while (*ap == ' ' || *ap == '\t') ap++;
        if (*ap && *ap != '-') {
            while (*ap && *ap != ' ' && *ap != '\t') ap++;
            while (*ap == ' ' || *ap == '\t') ap++;
        }
    }
    u32 mask = parse_mask(ap && ap[0] ? ap : 0);
    if (wl64_i3_subscribe((int)conn, 1u, mask) < 0) {
        u_puts("[I3EVENT] subscribe send fail\n");
        u_exit(3);
    }
    u_puts("[I3EVENT] subscribed mask=");
    u_print_dec((u64)mask);
    u_puts("\n");
    static char buf[4096];
    int active = 0, ev_count = 0;
    u32 ev_bit = 0, ev_seq = 0;
    int total = 0, got = 0;
    long start = u_getticks();
    while (u_getticks() - start < 7000) {
        struct wl64_msg r;
        int rr = wl64_recv_msg((int)conn, &r);
        if (rr == 1) {
            if (r.opcode == WL_EV_I3_REPLY) {
                /* abonelik yaniti */
                continue;
            }
            if (r.opcode != WL_EV_I3_EVENT) continue;
            int off = (int)r.a;
            int tlen = (int)r.b;
            int chunk = (int)r.c;
            if (!active || r.object != ev_bit || r.d != ev_seq || off == 0) {
                active = 1; ev_bit = r.object; ev_seq = r.d;
                total = tlen;
                if (total > (int)sizeof(buf) - 1) total = (int)sizeof(buf) - 1;
                got = 0;
            }
            if (off >= 0 && off < (int)sizeof(buf) - 1) {
                int n = chunk;
                if (n < 0) n = 0;
                if (off + n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1 - off;
                for (int i = 0; i < n; i++) buf[off + i] = r.text[i];
                if (off + n > got) got = off + n;
            }
            if (total <= 0 || got >= total) {
                int n = total;
                if (n > got) n = got;
                buf[n] = 0;
                u_puts("[I3EVENT] ");
                u_puts(ev_name(ev_bit));
                u_puts(": ");
                for (int i = 0; i < n; i++) {
                    char ch = buf[i];
                    if (ch == '\n' || ch == '\r') continue;
                    u_putc(ch);
                }
                u_puts("\n");
                active = 0;
                ev_count++;
                if (ev_count >= 4) break;
            }
        } else if (rr < 0) {
            break;
        } else {
            u_sleep_ms(1);
        }
    }
    u_puts("[I3EVENT] done events=");
    u_print_dec((u64)ev_count);
    u_puts("\n");
    (void)wl64_close((int)conn);
    u_exit(0);
}
