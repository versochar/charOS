/* Faz 3.11: gercek dinamik execve + argc/argv/envp dogrulama uygulamasi. */
#include "user64/charos64.h"

void _start(long argc, char **argv, char **envp)
{
    int fail = 0;
    const char *e = getenv("EXEC_ENV_TEST");
    const char *evp = 0;
    for (int i = 0; envp && envp[i]; i++) {
        const char *s = envp[i];
        const char *k = "EXEC_ENV_TEST=";
        int j = 0;
        while (k[j] && s[j] == k[j]) j++;
        if (!k[j]) { evp = s + j; break; }
    }
    if (argc != 4) fail = 1;
    if (argc > 0 && strcmp(argv[0], "fake-argv0") != 0) fail = 1;
    if (argc > 1 && strcmp(argv[1], "iki kelime") != 0) fail = 1;
    if (argc > 2 && strcmp(argv[2], "quote'x") != 0) fail = 1;
    if (argc > 3 && strcmp(argv[3], "bosluklu iki") != 0) fail = 1;
    if (!e || strcmp(e, "hello world") != 0) fail = 1;
    if (!evp || strcmp(evp, "hello world") != 0) fail = 1;
    printf("[EXECARGV] argc=%ld a0=%s a1=%s a2=%s env=%s\n",
           argc, argc > 0 ? argv[0] : "", argc > 1 ? argv[1] : "",
           argc > 2 ? argv[2] : "", e ? e : "(null)");
    if (fail) { printf("[EXECARGV] FAIL\n"); u_exit(1); }
    printf("[EXECARGV] ALL PASS\n");
    u_exit(0);
}
