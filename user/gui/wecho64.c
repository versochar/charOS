/* charOS harici yardimci surec (wecho64): U_GUI_ARG_VA'daki metni stdout'a
 * (PTY slave fd 1) yazar ve cikar. Gercek harici surec stdio testi icin. */
#include "user64/charos64.h"

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    const char *a = (const char *)(unsigned long)U_GUI_ARG_VA;
    if (!a) a = "";
    while (*a == ' ' || *a == '\t') a++;
    /* argv[0] program adiysa atla */
    const char *p = a;
    if (*p) {
        while (*p && *p != ' ' && *p != '\t') p++;
        while (*p == ' ' || *p == '\t') p++;
    }
    if (*p) a = p;
    if (*a) {
        (void)u_write(a, u_strlen(a));
        (void)u_write("\n", 1);
    }
    u_exit(0);
}
