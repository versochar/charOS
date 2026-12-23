/* Faz 3.3: dlclose unmap + slot yeniden kullanim + tekrar dlopen testi. */
#include "user64/charos64.h"
extern void *dlopen(const char *path, int flags);
extern void *dlsym(void *h, const char *name);
extern int dlclose(void *h);
void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    void *h1 = dlopen("libextra.so", 0);
    if (!h1) { printf("[DLCLOSE] ilk dlopen FAIL\n"); u_exit(2); }
    int (*mul)(int, int) = (int (*)(int, int))dlsym(h1, "extra_mul");
    if (!mul || mul(6, 7) != 42) { printf("[DLCLOSE] ilk dlsym FAIL\n"); u_exit(3); }
    if (dlclose(h1) != 0) { printf("[DLCLOSE] ilk dlclose FAIL\n"); u_exit(4); }
    if (dlsym(h1, "extra_mul") != 0) {
        printf("[DLCLOSE] stale handle hala cozuluyor FAIL\n");
        u_exit(5);
    }
    void *h2 = dlopen("libextra.so", 0);
    if (!h2) { printf("[DLCLOSE] ikinci dlopen FAIL\n"); u_exit(6); }
    int (*mag)(void) = (int (*)(void))dlsym(h2, "extra_magic");
    if (!mag || mag() != 0x1234) {
        printf("[DLCLOSE] ikinci dlsym FAIL\n");
        u_exit(7);
    }
    if (dlclose(h2) != 0) { printf("[DLCLOSE] ikinci dlclose FAIL\n"); u_exit(8); }
    printf("[DLCLOSE] unload+reload ALL PASS\n");
    u_exit(0);
}
