/* Faz 3.3: -z lazy PIE uygulamasi; PLT/GOT ilk cagrida cozulmeli. */
#include "user64/charos64.h"
extern int lazy_add(int, int);
extern int lazy_magic(void);
void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    int a = lazy_add(20, 22);
    if (a != 42) { printf("[LAZY] add FAIL %d\n", a); u_exit(2); }
    if (lazy_magic() != 0x2A) { printf("[LAZY] magic FAIL\n"); u_exit(3); }
    if (lazy_add(1, 2) != 3) { printf("[LAZY] add2 FAIL\n"); u_exit(4); }
    printf("[LAZY] ALL PASS\n");
    u_exit(0);
}
