/* Faz 3.3: paylasimli libc uzerine char64 demo/ctor sembolleri. */
extern int printf(const char *fmt, ...);
int char64_global = 7;
static int char64_ctor_val = 0;
__attribute__((constructor)) static void char64_ctor(void) { char64_ctor_val = 0x5A; }
int char64_ctor_value(void) { return char64_ctor_val; }
int char64_add(int a, int b) { return a + b; }
int char64_add_global(int a) { return char64_global + a; }
int char64_hello(const char *name) {
    printf("[DYN] libc hello %s\n", name ? name : "");
    char64_global++;
    return char64_global;
}
