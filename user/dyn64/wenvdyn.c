/* Faz 3.3: env LD_LIBRARY_PATH + RUNPATH onceligi testi. */
#include "user64/charos64.h"
extern int env_val(void);
static int str_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    int v = env_val();
    const char *ldp = getenv("LD_LIBRARY_PATH");
    if (v == 0x11) {
        printf("[ENV] default val=0x11 ALL PASS\n");
        u_exit(0);
    }
    if (v == 0x22) {
        if (!ldp || !str_eq(ldp, "/tmp/envlib")) {
            printf("[ENV] env export FAIL [%s]\n", ldp ? ldp : "(null)");
            u_exit(3);
        }
        printf("[ENV] LD_LIBRARY_PATH val=0x22 ALL PASS\n");
        u_exit(0);
    }
    printf("[ENV] val FAIL %x\n", v);
    u_exit(2);
}
