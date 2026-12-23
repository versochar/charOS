/* charOS SDK ornek uygulamasi: yalnizca genel baslik + paylasimli libc. */
#include "user64/charos64.h"

void _start(long argc, char **argv, char **envp)
{
    (void)argv; (void)envp;
    printf("[SDK] hello charOS argc=%ld\n", argc);
    printf("[SDK] hello charOS ALL PASS\n");
    u_exit(0);
}
