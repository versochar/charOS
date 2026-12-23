/* Faz 3.3: dinamik PIE POSIX libc kapsam testi.
 * Paylasimli libc uzerinden stdio/printf, malloc/realloc, env, dirent,
 * regex, glob, getopt ve pthread mutex/self yuzeyini dogrular. */
#include "user64/charos64.h"

static void die(int code) { u_exit(code); }

void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv;
    if (envp) environ = envp;
    printf("[POSIX] start\n");
    char buf[128];
    int n = snprintf(buf, sizeof(buf), "%s:%d:%04x:%s", "x", 42, 0xAB, "ok");
    if (n < 0 || strcmp(buf, "x:42:00ab:ok") != 0) { printf("[POSIX] snprintf FAIL %s\n", buf); die(2); }
    char *p = (char *)malloc(128);
    if (!p) { printf("[POSIX] malloc FAIL\n"); die(3); }
    for (int i = 0; i < 128; i++) p[i] = (char)(i + 1);
    p = (char *)realloc(p, 512);
    if (!p) { printf("[POSIX] realloc FAIL\n"); die(4); }
    for (int i = 0; i < 128; i++) if (p[i] != (char)(i + 1)) { printf("[POSIX] realloc data FAIL\n"); die(5); }
    free(p);
    char *z = (char *)calloc(32, 1);
    if (!z) { printf("[POSIX] calloc FAIL\n"); die(6); }
    for (int i = 0; i < 32; i++) if (z[i] != 0) { printf("[POSIX] calloc zero FAIL\n"); die(7); }
    free(z);
    const char *ev = getenv("CHAROS");
    if (!ev || strcmp(ev, "64") != 0) { printf("[POSIX] getenv CHAROS FAIL\n"); die(8); }
    if (!getenv("HOME") || strcmp(getenv("HOME"), "/") != 0) { printf("[POSIX] getenv HOME FAIL\n"); die(9); }
    if (getenv("NOPE_XYZ")) { printf("[POSIX] getenv NOPE FAIL\n"); die(10); }
    FILE *f = fopen("/etc/motd", "r");
    if (!f) { printf("[POSIX] fopen FAIL\n"); die(11); }
    if (!fgets(buf, sizeof(buf), f) || strstr(buf, "charOS") == NULL) {
        printf("[POSIX] fgets FAIL\n"); fclose(f); die(12);
    }
    fclose(f);
    DIR *d = opendir("/boot/apps");
    if (!d) { printf("[POSIX] opendir FAIL\n"); die(13); }
    int dc = 0; struct dirent *de;
    while ((de = readdir(d)) != NULL) dc++;
    closedir(d);
    if (dc < 8) { printf("[POSIX] readdir FAIL %d\n", dc); die(14); }
    regex_t re; regmatch_t m;
    if (regcomp(&re, "^lib[a-z0-9]+\\.so$", REG_EXTENDED) != 0) { printf("[POSIX] regcomp FAIL\n"); die(15); }
    if (regexec(&re, "libc.so", 1, &m, 0) != 0 || m.rm_so != 0 || m.rm_eo != 7) {
        printf("[POSIX] regexec FAIL %d..%d\n", m.rm_so, m.rm_eo); die(16);
    }
    if (regexec(&re, "nope", 0, NULL, 0) != REG_NOMATCH) { printf("[POSIX] regex nomatch FAIL\n"); die(17); }
    regfree(&re);
    glob_t g;
    if (glob("/boot/apps/lib*.so", 0, NULL, &g) != 0 || g.gl_pathc < 4) {
        printf("[POSIX] glob FAIL\n"); die(18);
    }
    globfree(&g);
    char *av[6]; av[0] = "prog"; av[1] = "-a"; av[2] = "-b"; av[3] = "val"; av[4] = "file"; av[5] = NULL;
    optind = 1;
    if (getopt(5, av, "ab:") != 'a' || getopt(5, av, "ab:") != 'b' ||
        !optarg || strcmp(optarg, "val") != 0 || getopt(5, av, "ab:") != -1 ||
        optind != 4) { printf("[POSIX] getopt FAIL optind=%d\n", optind); die(19); }
    pthread_mutex_t mu;
    if (pthread_mutex_init(&mu, NULL) != 0 || pthread_mutex_lock(&mu) != 0 ||
        pthread_mutex_unlock(&mu) != 0 || pthread_mutex_destroy(&mu) != 0) {
        printf("[POSIX] pthread mutex FAIL\n"); die(20);
    }
    if (!pthread_self()) { printf("[POSIX] pthread_self FAIL\n"); die(21); }
    printf("[POSIX] printf 42 ok\n");
    printf("[POSIX] ALL PASS\n");
    u_exit(0);
}
