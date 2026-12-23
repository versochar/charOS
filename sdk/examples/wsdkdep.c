/* charOS SDK bagimlilik ornegi (wpkg64 dependency testi). */
#include "user64/charos64.h"
void _start(long argc, char **argv, char **envp)
{
    (void)argc; (void)argv; (void)envp;
    printf("[SDKDEP] ALL PASS\n");
    u_exit(0);
}
