/* Faz 3.3: R_X86_64_COPY testi (non-PIC PIE nesnesi, string sabiti yok). */
extern int copy_var;
extern int copy_arr[4];
extern int copy_get(void);
static void raw_write(const char *s, long n) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(1), "D"(s), "S"(n), "d"(0)
                     : "rcx", "r11", "memory");
    (void)r;
}
static void raw_exit(long code) {
    (void)code;
    __asm__ volatile("syscall" :: "a"(0), "D"(code), "S"(0), "d"(0)
                     : "rcx", "r11", "memory");
    for (;;) {}
}
void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    char m[16];
    if (copy_var != 0x5A5A || copy_arr[0] != 1 || copy_arr[2] != 3) raw_exit(2);
    copy_var = 7;
    copy_arr[2] = 30;
    if (copy_get() != 37) raw_exit(3);
    m[0]='['; m[1]='C'; m[2]='O'; m[3]='P'; m[4]='Y'; m[5]=']'; m[6]=' ';
    m[7]='O'; m[8]='K'; m[9]='\n';
    raw_write(m, 10);
    raw_exit(0);
}
