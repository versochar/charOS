/* Faz 4.3: minimum D-Bus benzeri oturum/sistem veri yolu + portal servisi.
 * Compositor IPC sunucusu (id=1) ile cakismamak icin yerel TCP loopback
 * (10.0.2.15:5555 session / :5556 system) uzerinden satir protokolu kullanir.
 * CALL <servis> <metot> [arg...] / HELLO <ad> / LIST / QUIT */
#include "user64/charos64.h"

static int send_all(int fd, const char *s, int n) {
    int off = 0;
    while (off < n) {
        long r = send(fd, s + off, (usize)(n - off), 0);
        if (r <= 0) return -1;
        off += (int)r;
    }
    return 0;
}
static const char *skip_sp(const char *p) { while (*p == ' ' || *p == '\t') p++; return p; }
static int next_word(const char **pp, char *out, int cap) {
    const char *p = skip_sp(*pp);
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    out[n] = 0;
    *pp = p;
    return n;
}
static void handle(const char *line, char *reply, int rcap, int *quit) {
    char a[32], b[64], c[64];
    const char *p = line;
    if (!next_word(&p, a, sizeof(a))) { snprintf(reply, rcap, "ERR empty\n"); return; }
    p = skip_sp(p);
    if (strcmp(a, "LIST") == 0) {
        snprintf(reply, rcap, "OK org.freedesktop.DBus org.freedesktop.portal.Desktop\n");
    } else if (strcmp(a, "QUIT") == 0) {
        snprintf(reply, rcap, "OK bye\n"); *quit = 1;
    } else if (strcmp(a, "HELLO") == 0) {
        next_word(&p, b, sizeof(b));
        snprintf(reply, rcap, "OK unique=:1.%s\n", b[0] ? b : "0");
        printf("[DBUS] HELLO name=%s\n", b[0] ? b : "anon");
    } else if (strcmp(a, "CALL") == 0) {
        next_word(&p, b, sizeof(b));
        next_word(&p, c, sizeof(c));
        p = skip_sp(p);
        char arg[160];
        int al = 0;
        while (*p && *p != '\r' && *p != '\n' && al + 1 < (int)sizeof(arg))
            arg[al++] = *p++;
        arg[al] = 0;
        if (strcmp(b, "org.freedesktop.DBus") == 0) {
            if (strcmp(c, "ListNames") == 0)
                snprintf(reply, rcap, "OK org.freedesktop.DBus org.freedesktop.portal.Desktop\n");
            else
                snprintf(reply, rcap, "OK service=%s method=%s\n", b, c);
        } else if (strcmp(b, "org.freedesktop.portal.Desktop") == 0) {
            if (strcmp(c, "OpenURI") == 0) {
                printf("[PORTAL] OpenURI uri=%s\n", arg);
                snprintf(reply, rcap, "OK OpenURI uri=%s\n", arg);
            } else if (strcmp(c, "Notification") == 0) {
                printf("[PORTAL] Notification summary=%s\n", arg);
                snprintf(reply, rcap, "OK Notification summary=%s\n", arg);
            } else if (strcmp(c, "FileChooser") == 0) {
                printf("[PORTAL] FileChooser title=%s result=/boot/apps/ca.pem\n", arg);
                snprintf(reply, rcap, "OK FileChooser path=/boot/apps/ca.pem\n");
            } else {
                printf("[DBUS] portal unknown method=%s\n", c);
                snprintf(reply, rcap, "ERR unknown-method %s\n", c);
            }
        } else {
            printf("[DBUS] CALL service=%s method=%s arg=%s\n", b, c, arg);
            snprintf(reply, rcap, "OK service=%s method=%s\n", b, c);
        }
    } else {
        printf("[DBUS] unknown command=%s\n", a);
        snprintf(reply, rcap, "ERR unknown-command\n");
    }
}
void _start(long argc, char **argv, char **envp) {
    (void)envp;
    int system_bus = 0;
    if (argc > 1 && strcmp(argv[1], "--system") == 0) system_bus = 1;
    u16 port = system_bus ? (u16)5556 : (u16)5555;
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) { printf("[DBUS] FAIL socket\n"); u_exit(1); }
    if (u_bind_ip(srv, U_LOCAL_IP, port) != 0) {
        printf("[DBUS] FAIL bind port=%u\n", (u32)port); close(srv); u_exit(1);
    }
    if (listen(srv, 4) != 0) { printf("[DBUS] FAIL listen\n"); u_exit(1); }
    printf("[DBUS] %s bus listening 10.0.2.15:%u portal=org.freedesktop.portal.Desktop\n",
           system_bus ? "system" : "session", (u32)port);
    (void)u_fcntl(srv, F_SETFL, O_NONBLOCK);
    int quit = 0;
    while (!quit) {
        int c = accept(srv, 0, 0);
        if (c < 0) { u_sleep_ms(5); continue; }
        char buf[256];
        int n = 0;
        while (n < (int)sizeof(buf) - 1) {
            long r = recv(c, buf + n, (usize)(sizeof(buf) - 1 - n), 0);
            if (r <= 0) break;
            n += (int)r;
            int nl = 0;
            for (int i = 0; i < n; i++) if (buf[i] == '\n') { nl = 1; break; }
            if (nl) break;
        }
        buf[n] = 0;
        if (n == 0) { close(c); continue; }
        char reply[256];
        handle(buf, reply, sizeof(reply), &quit);
        int rn = (int)strlen(reply);
        int sr = send_all(c, reply, rn);
        (void)rn; (void)sr;
        close(c);
    }
    close(srv);
    u_exit(0);
}
