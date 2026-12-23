/* Faz 3.3: ayni adli iki sembol versiyonu (VER_1 ve VER_2) cozum testi. */
#include "user64/charos64.h"
extern int ver_api_v1(void);
__asm__(".symver ver_api_v1,ver_api@VER_1");
extern int ver_api(void);
void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    int a = ver_api_v1();
    int b = ver_api();
    if (a != 1 || b != 2) {
        printf("[VER] FAIL v1=%d v2=%d\n", a, b);
        u_exit(2);
    }
    printf("[VER] VER_1=1 VER_2=2 ALL PASS\n");
    u_exit(0);
}
