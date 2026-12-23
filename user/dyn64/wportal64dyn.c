/* Faz 4.3: xdg-desktop-portal istemcisi (D-Bus benzeri oturum veri yoluna
 * minimum OpenURI / Notification / FileChooser cagrilari gonderir). */
#include "user64/charos64.h"

static void usage(void) {
    printf("kullanim: wportal64dyn [--system] open-uri <uri>\n"
           "          wportal64dyn [--system] notification <ozet>\n"
           "          wportal64dyn [--system] filechooser <baslik>\n"
           "          wportal64dyn [--system] call <servis> <metot> [arg]\n");
}
void _start(long argc, char **argv, char **envp) {
    (void)envp;
    int i = 1, system_bus = 0;
    if (i < argc && strcmp(argv[i], "--system") == 0) { system_bus = 1; i++; }
    if (i >= argc) { usage(); u_exit(2); }
    const char *cmd = argv[i++];
    char req[256];
    if (strcmp(cmd, "open-uri") == 0) {
        if (i >= argc) { usage(); u_exit(2); }
        snprintf(req, sizeof(req),
                 "CALL org.freedesktop.portal.Desktop OpenURI %s\n", argv[i]);
    } else if (strcmp(cmd, "notification") == 0) {
        if (i >= argc) { usage(); u_exit(2); }
        snprintf(req, sizeof(req),
                 "CALL org.freedesktop.portal.Desktop Notification %s\n", argv[i]);
    } else if (strcmp(cmd, "filechooser") == 0) {
        if (i >= argc) { usage(); u_exit(2); }
        snprintf(req, sizeof(req),
                 "CALL org.freedesktop.portal.Desktop FileChooser %s\n", argv[i]);
    } else if (strcmp(cmd, "call") == 0) {
        if (i + 1 >= argc) { usage(); u_exit(2); }
        snprintf(req, sizeof(req), "CALL %s %s %s\n", argv[i], argv[i + 1],
                 (i + 2 < argc) ? argv[i + 2] : "");
    } else {
        usage(); u_exit(2);
    }
    u16 port = system_bus ? (u16)5556 : (u16)5555;
    int fd = -1;
    for (int t = 0; t < 80 && fd < 0; t++) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) { u_sleep_ms(20); continue; }
        if (u_connect_ip(fd, U_LOCAL_IP, port) != 0) {
            close(fd); fd = -1; u_sleep_ms(25);
        }
    }
    if (fd < 0) { printf("[PORTAL] FAIL bus yok port=%u\n", (u32)port); u_exit(1); }
    (void)u_fcntl(fd, F_SETFL, O_NONBLOCK);
    int n = (int)strlen(req);
    if (send(fd, req, (usize)n, 0) != n) {
        printf("[PORTAL] FAIL send\n"); close(fd); u_exit(1);
    }
    char rb[256];
    int got = 0;
    u64 t0 = u_getticks();
    while (got < (int)sizeof(rb) - 1 && (u_getticks() - t0) < 5000) {
        long r = recv(fd, rb + got, (usize)(sizeof(rb) - 1 - got), 0);
        if (r == -11 || r == -4) { u_sleep_ms(5); continue; }
        if (r <= 0) break;
        got += (int)r;
        int nl = 0;
        for (int k = 0; k < got; k++) if (rb[k] == '\n') { nl = 1; break; }
        if (nl) break;
    }
    close(fd);
    rb[got] = 0;
    for (int k = 0; k < got; k++) if (rb[k] == '\n' || rb[k] == '\r') rb[k] = 0;
    if (strncmp(rb, "OK", 2) != 0) {
        printf("[PORTAL] FAIL reply=%s\n", rb); u_exit(1);
    }
    printf("[PORTAL] OK reply=%s\n", rb);
    u_exit(0);
}
