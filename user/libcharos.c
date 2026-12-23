/* 14A: libcharos — ortak user kitaplığı (freestanding, Ring3). */
#include "libcharos.h"

/* 3A: kullanıcı alanı stack canary (libcharos.c/userprog.c bu bayrakla derlenir) */
unsigned int __stack_chk_guard = 0xC0FFEE11u;
void __stack_chk_fail(void) {
    lib_write(2, "[SEC] user stack smashing detected\n", 36);
    lib_syscall(SYS_EXIT, 139, 0, 0);
    for (;;) { }
}
void __stack_chk_fail_local(void) { __stack_chk_fail(); }

lib_u32 lib_syscall(lib_u32 n, lib_u32 a, lib_u32 b, lib_u32 c) {
    /* 4A-güvenlik: sabit eax/ebx/ecx/edx kisitlari — inlined kullanimda
     * GCC eski "r" kisitlariyla operandlari carpistirip yanlis syscall
     * numarasi uretiyordu (SYS_VOPEN yerine pointer adresi). */
    lib_u32 ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(n), "b"(a), "c"(b), "d"(c)
                     : "memory");
    return ret;
}

void lib_exit(int status) {
    lib_syscall(SYS_EXIT, (lib_u32)status, 0, 0);
    for (;;) asm volatile("hlt");
}

lib_u32 lib_write(int fd, const char* buf, lib_u32 len) {
    return lib_syscall(SYS_WRITE, (lib_u32)fd, (lib_u32)buf, len);
}

lib_u32 lib_read(int fd, char* buf, lib_u32 len) {
    return lib_syscall(SYS_READ, (lib_u32)fd, (lib_u32)buf, len);
}

int lib_getpid(void) {
    return (int)lib_syscall(SYS_GETPID, 0, 0, 0);
}

/* ---- mini string ---- */
lib_u32 lib_strlen(const char* s) {
    lib_u32 n = 0;
    while (s[n]) n++;
    return n;
}

int lib_strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char* lib_strcpy(char* dst, const char* src) {
    char* d = dst;
    while ((*d++ = *src++)) { }
    return dst;
}

void* lib_memcpy(void* dst, const void* src, lib_u32 n) {
    char* d = (char*)dst;
    const char* s = (const char*)src;
    for (lib_u32 i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void* lib_memset(void* s, int c, lib_u32 n) {
    char* p = (char*)s;
    for (lib_u32 i = 0; i < n; i++) p[i] = (char)c;
    return s;
}

/* ---- brk heap: bump + free-list (first-fit, birleştiren) ---- */
struct lib_block {
    lib_u32 size;              /* kullanıcı baytı */
    int free;
    struct lib_block* next;
};

static struct lib_block* lib_head = 0;
static lib_u32 lib_brk_cur = 0;    /* bilinen kırılım */

static lib_u32 lib_sbrk(lib_u32 inc) {
    if (lib_brk_cur == 0) {
        lib_brk_cur = lib_syscall(SYS_BRK, 0, 0, 0);
        if (lib_brk_cur == 0) return 0;
    }
    lib_u32 old = lib_brk_cur;
    lib_u32 want = old + inc;
    lib_u32 got = lib_syscall(SYS_BRK, want, 0, 0);
    if (got < want) return 0;
    lib_brk_cur = got;
    return old;
}

void* lib_malloc(lib_u32 size) {
    if (size == 0) size = 1;
    size = (size + 7) & ~7u; /* 8 hizala */
    struct lib_block* b = lib_head;
    struct lib_block* prev = 0;
    while (b) {
        if (b->free && b->size >= size) {
            b->free = 0;
            return (void*)(b + 1);
        }
        prev = b;
        b = b->next;
    }
    lib_u32 total = size + sizeof(struct lib_block);
    lib_u32 addr = lib_sbrk(total);
    if (!addr) return 0;
    b = (struct lib_block*)addr;
    b->size = size;
    b->free = 0;
    b->next = 0;
    if (prev) prev->next = b;
    else lib_head = b;
    return (void*)(b + 1);
}

void lib_free(void* p) {
    if (!p) return;
    struct lib_block* b = ((struct lib_block*)p) - 1;
    b->free = 1;
    /* İleri birleştirme */
    while (b->next && b->next->free &&
           (char*)b + sizeof(struct lib_block) + b->size == (char*)b->next) {
        b->size += sizeof(struct lib_block) + b->next->size;
        b->next = b->next->next;
    }
}

void* lib_calloc(lib_u32 n, lib_u32 size) {
    lib_u32 total = n * size;
    void* p = lib_malloc(total);
    if (p) lib_memset(p, 0, total);
    return p;
}

/* ---- stdio-lite ---- */
int lib_putchar(char c) {
    return (int)lib_write(1, &c, 1);
}

int lib_puts(const char* s) {
    int n = (int)lib_write(1, s, lib_strlen(s));
    lib_putchar('\n');
    return n + 1;
}

static void lib_putdec(lib_u32 v) {
    char buf[11];
    int i = 0;
    if (v == 0) buf[i++] = '0';
    while (v) { buf[i++] = '0' + (v % 10); v /= 10; }
    while (i) lib_putchar(buf[--i]);
}

static void lib_puthex(lib_u32 v) {
    const char* h = "0123456789ABCDEF";
    int started = 0;
    for (int sh = 28; sh >= 0; sh -= 4) {
        int d = (v >> sh) & 0xF;
        if (d || started || sh == 0) { lib_putchar(h[d]); started = 1; }
    }
}

int lib_printf(const char* fmt, ...) {
    /* 3A: __builtin_va_* — stack canary/derleyici yerleşimi değişse de doğru
     * (eski &fmt+1 hack'i SSP ile bozuluyordu). */
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int count = 0;
    for (const char* p = fmt; *p; p++) {
        if (*p != '%') { lib_putchar(*p); count++; continue; }
        p++;
        if (*p == 'd' || *p == 'u') {
            lib_u32 v = __builtin_va_arg(ap, lib_u32);
            lib_u32 t = v, digits = 1;
            while (t >= 10) { t /= 10; digits++; }
            if (*p == 'd' && (int)v < 0) { lib_putchar('-'); count++; }
            lib_putdec(v);
            count += digits;
        } else if (*p == 'x') {
            lib_u32 v = __builtin_va_arg(ap, lib_u32);
            lib_u32 t = v, digits = 1;
            while (t >= 16) { t /= 16; digits++; }
            lib_puthex(v);
            count += digits;
        } else if (*p == 's') {
            const char* s = __builtin_va_arg(ap, const char*);
            int n = (int)lib_strlen(s);
            lib_write(1, s, n);
            count += n;
        } else if (*p == 'c') {
            lib_putchar((char)__builtin_va_arg(ap, int));
            count++;
        } else if (*p == '%') {
            lib_putchar('%');
            count++;
        } else {
            lib_putchar('%');
            lib_putchar(*p);
            count += 2;
        }
    }
    __builtin_va_end(ap);
    return count;
}

/* ============================================================
 * 4A: POSIX benzeri libc sarmalayıcıları
 * ============================================================ */
int lib_open(const char* path, int flags) {
    return (int)lib_syscall(SYS_OPEN, (lib_u32)path, (lib_u32)flags, 0);
}
int lib_close(int fd) {
    return (int)lib_syscall(SYS_CLOSE, (lib_u32)fd, 0, 0);
}
int lib_pipe(int fds[2]) {
    return (int)lib_syscall(SYS_PIPE, (lib_u32)fds, 0, 0);
}
int lib_fork(void) {
    return (int)lib_syscall(SYS_FORK, 0, 0, 0);
}
int lib_waitpid(int pid, int* status, int options) {
    return (int)lib_syscall(SYS_WAITPID, (lib_u32)pid, (lib_u32)status, (lib_u32)options);
}
int lib_execve(const char* path, const char* args) {
    return (int)lib_syscall(SYS_EXEC, (lib_u32)path, (lib_u32)args, 0);
}
int lib_dup2(int oldfd, int newfd) {
    return (int)lib_syscall(SYS_DUP2, (lib_u32)oldfd, (lib_u32)newfd, 0);
}
int lib_getuid(void) { return (int)lib_syscall(SYS_GETUID, 0, 0, 0); }
int lib_getgid(void) { return (int)lib_syscall(SYS_GETGID, 0, 0, 0); }
int lib_sleep_ticks(lib_u32 ticks) { return (int)lib_syscall(SYS_NANOSLEEP, ticks, 0, 0); }
lib_u32 lib_brk(lib_u32 addr) { return lib_syscall(SYS_BRK, addr, 0, 0); }
void* lib_mmap(lib_u32 len, int prot, int flags) {
    lib_u32 pf = ((lib_u32)(prot & 0xFF)) | (((lib_u32)(flags & 0xFF)) << 8);
    return (void*)lib_syscall(SYS_MMAP, 0, len, pf);
}
int lib_munmap(void* addr, lib_u32 len) {
    return (int)lib_syscall(SYS_MUNMAP, (lib_u32)addr, len, 0);
}

/* 1.2 VFS */
int lib_vopen(const char* path, int flags) {
    return (int)lib_syscall(SYS_VOPEN, (lib_u32)path, (lib_u32)flags, 0);
}
int lib_vread(int fd, void* buf, lib_u32 len) {
    return (int)lib_syscall(SYS_VREAD, (lib_u32)fd, (lib_u32)buf, len);
}
int lib_vwrite(int fd, const void* buf, lib_u32 len) {
    return (int)lib_syscall(SYS_VWRITE, (lib_u32)fd, (lib_u32)buf, len);
}
int lib_vclose(int fd) { return (int)lib_syscall(SYS_VCLOSE, (lib_u32)fd, 0, 0); }
int lib_vmkdir(const char* path, lib_u32 mode) {
    return (int)lib_syscall(SYS_VMKDIR, (lib_u32)path, mode, 0);
}
int lib_vunlink(const char* path) {
    return (int)lib_syscall(SYS_VUNLINK, (lib_u32)path, 0, 0);
}
int lib_vrmdir(const char* path) {
    return (int)lib_syscall(SYS_VRMDIR, (lib_u32)path, 0, 0);
}
int lib_vlist(const char* path, char* out, lib_u32 max) {
    return (int)lib_syscall(SYS_VLIST, (lib_u32)path, (lib_u32)out, max);
}
int lib_vstat(const char* path, struct lib_vstat* st) {
    return (int)lib_syscall(SYS_VSTAT, (lib_u32)path, (lib_u32)st, 0);
}
int lib_vmount(const char* path, int fstype) {
    return (int)lib_syscall(SYS_VMOUNT, (lib_u32)path, (lib_u32)fstype, 0);
}
int lib_vumount(const char* path) {
    return (int)lib_syscall(SYS_VUMOUNT, (lib_u32)path, 0, 0);
}
int lib_mntns_unshare(void) {
    return (int)lib_syscall(SYS_MNTNS_UNSHARE, 0, 0, 0);
}

/* 5.2 soketler */
int lib_socket(int domain, int type, int proto) {
    return (int)lib_syscall(SYS_SOCKET, (lib_u32)domain, (lib_u32)type, (lib_u32)proto);
}
int lib_bind(int fd, lib_u32 port, lib_u32 ip) {
    return (int)lib_syscall(SYS_BIND, (lib_u32)fd, port, ip);
}
int lib_listen(int fd, int backlog) {
    return (int)lib_syscall(SYS_LISTEN, (lib_u32)fd, (lib_u32)backlog, 0);
}
int lib_accept(int fd) {
    return (int)lib_syscall(SYS_ACCEPT, (lib_u32)fd, 0, 0);
}
int lib_connect(int fd, lib_u32 ip, lib_u32 port) {
    return (int)lib_syscall(SYS_CONNECT, (lib_u32)fd, ip, port);
}
int lib_send(int fd, const void* buf, lib_u32 len) {
    return (int)lib_syscall(SYS_SEND, (lib_u32)fd, (lib_u32)buf, len);
}
int lib_recv(int fd, void* buf, lib_u32 len) {
    return (int)lib_syscall(SYS_RECV, (lib_u32)fd, (lib_u32)buf, len);
}
int lib_poll(struct lib_pollfd* fds, int nfds, int timeout_ms) {
    return (int)lib_syscall(SYS_POLL, (lib_u32)fds, (lib_u32)nfds, (lib_u32)timeout_ms);
}
int lib_select(int nfds, struct lib_fdset* fds, int timeout_ms) {
    return (int)lib_syscall(SYS_SELECT, (lib_u32)fds, (lib_u32)nfds, (lib_u32)timeout_ms);
}
int lib_select64(int nfds, struct lib_fdset64* fds, int timeout_ms) {
    return (int)lib_syscall(SYS_SELECT64, (lib_u32)fds, (lib_u32)nfds, (lib_u32)timeout_ms);
}
int lib_fcntl(int fd, int cmd, int arg) {
    return (int)lib_syscall(SYS_FCNTL, (lib_u32)fd, (lib_u32)cmd, (lib_u32)arg);
}
int lib_sendto(int fd, const void* buf, lib_u32 len, lib_u32 ip, lib_u32 port) {
    struct lib_sockto_args a;
    a.len = len; a.ip = ip; a.port = port;
    return (int)lib_syscall(SYS_SENDTO, (lib_u32)fd, (lib_u32)buf, (lib_u32)&a);
}
int lib_recvfrom(int fd, void* buf, lib_u32 len, lib_u32* ip, lib_u32* port) {
    struct lib_sockto_args a;
    a.len = len; a.ip = 0; a.port = 0;
    int r = (int)lib_syscall(SYS_RECVFROM, (lib_u32)fd, (lib_u32)buf, (lib_u32)&a);
    if (r >= 0) { if (ip) *ip = a.ip; if (port) *port = a.port; }
    return r;
}
lib_u32 lib_inet_addr(int a, int b, int c, int d) {
    return ((lib_u32)(a & 0xFF) << 24) | ((lib_u32)(b & 0xFF) << 16) |
           ((lib_u32)(c & 0xFF) << 8) | (lib_u32)(d & 0xFF);
}
lib_u32 lib_htons(lib_u32 v) {
    return ((v & 0xFF) << 8) | ((v >> 8) & 0xFF);
}

int lib_sec_canary_ok(void) { return __stack_chk_guard != 0; }
