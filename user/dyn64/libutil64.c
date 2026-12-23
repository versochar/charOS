/* Faz 3.3: paylasimsiz backend kutuphanesi (libutil64.so).
 * charOS syscall ABI: SYS_WRITE=1 (buf,len); SYS_EXIT=0 (code);
 * SYS_OPEN=32 (path,flags,mode); SYS_CLOSE=33 (fd); SYS_PREAD=34 (fd,buf,len). */
typedef unsigned long u64;
static long sc3(long nr, long a, long b, long c) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(nr), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return r;
}
long util_raw_write(const void *buf, unsigned long len) {
    return sc3(1, (long)buf, (long)len, 0);
}
int util_puts(const char *s) {
    unsigned long n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    if (n) (void)sc3(1, (long)s, (long)n, 0);
    return (int)n;
}
long util_open(const char *path, long flags) {
    return sc3(32, (long)path, flags, 0);
}
long util_read(long fd, void *buf, long len) {
    return sc3(34, fd, (long)buf, len);
}
long util_close(long fd) {
    return sc3(33, fd, 0, 0);
}
