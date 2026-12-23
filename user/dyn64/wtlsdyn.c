/* Faz 3.3: TLS (PT_TLS, DTPMOD64/DTPOFF64, __tls_get_addr) uygulama testi. */
#include "user64/charos64.h"
extern __thread int tls_var;
extern int tls_get(void);
extern void tls_set(int);
extern int tls_add(int);
__thread int app_tls = 11;

static void die(int c) { u_exit(c); }
void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    if (tls_get() != 0x1234) { printf("[TLS] init FAIL %x\n", tls_get()); die(2); }
    tls_set(7);
    if (tls_get() != 7 || tls_var != 7 || tls_add(5) != 12) {
        printf("[TLS] lib FAIL %d\n", tls_get()); die(3);
    }
    if (app_tls != 11) { printf("[TLS] app init FAIL\n"); die(4); }
    app_tls = 33;
    if (app_tls != 33) { printf("[TLS] app write FAIL\n"); die(5); }
    /* ayni modulde ikinci erisim onceki degeri ezmemeli */
    if (tls_get() != 7) { printf("[TLS] cross FAIL\n"); die(6); }
    printf("[TLS] lib+app ALL PASS\n");
    u_exit(0);
}
