/* 31AD: charOS-64 kullanici kutuphanesi (freestanding C, ring3, -nostdlib). */
#include "user64/charos64.h"

long u_syscall3(long nr, long a, long b, long c) {
    register long rax __asm__("rax") = nr;
    register long rdi __asm__("rdi") = a;
    register long rsi __asm__("rsi") = b;
    register long rdx __asm__("rdx") = c;
    register long r10 __asm__("r10") = 0; /* a4 kullanilmayan cagrilarda sifir */
    __asm__ volatile("syscall"
                     : "+r"(rax)
                     : "r"(rdi), "r"(rsi), "r"(rdx), "r"(r10)
                     : "rcx", "r11", "memory");
    return rax;
}
long u_syscall4(long nr, long a, long b, long c, long d) {
    register long rax __asm__("rax") = nr;
    register long rdi __asm__("rdi") = a;
    register long rsi __asm__("rsi") = b;
    register long rdx __asm__("rdx") = c;
    register long r10 __asm__("r10") = d;
    __asm__ volatile("syscall"
                     : "+r"(rax)
                     : "r"(rdi), "r"(rsi), "r"(rdx), "r"(r10)
                     : "rcx", "r11", "memory");
    return rax;
}

void u_exit(long code) {
    (void)u_syscall3(SYS_EXIT, code, 0, 0);
    for (;;) __asm__ volatile("hlt");
}
long u_write(const void *buf, unsigned long len) {
    const char *p = (const char *)buf;
    unsigned long done = 0;
    while (done < len) {
        unsigned long n = len - done;
        if (n > 256) n = 256;
        long r = u_syscall3(SYS_WRITE, (long)(p + done), (long)n, 0);
        if (r <= 0) return done ? (long)done : r;
        done += (unsigned long)r;
    }
    return (long)done;
}
long u_getpid(void) { return u_syscall3(SYS_GETPID, 0, 0, 0); }
long u_getticks(void) { return u_syscall3(SYS_GETTICKS, 0, 0, 0); }
long u_sleep_ms(unsigned long ms) { return u_syscall3(SYS_SLEEP_MS, (long)ms, 0, 0); }
long u_yield(void) { return u_syscall3(SYS_YIELD, 0, 0, 0); }
long u_getuid(void) { return u_syscall3(SYS_GETUID, 0, 0, 0); }
long u_getgid(void) { return u_syscall3(SYS_GETGID, 0, 0, 0); }
long u_read(void *buf, unsigned long len) {
    return u_syscall3(SYS_READ, 0, (long)buf, (long)len);
}
long u_blk_info(void) { return u_syscall3(SYS_BLK_INFO, 0, 0, 0); }
long u_blk_read(unsigned long lba, void *buf, unsigned long count) {
    return u_syscall3(SYS_BLK_READ, (long)lba, (long)buf, (long)count);
}
long u_blk_write(unsigned long lba, const void *buf, unsigned long count) {
    return u_syscall3(SYS_BLK_WRITE, (long)lba, (long)buf, (long)count);
}
long u_net_mac(void *out6) { return u_syscall3(SYS_NET_MAC, (long)out6, 0, 0); }
long u_net_tx(const void *frame, unsigned long len) {
    return u_syscall3(SYS_NET_TX, (long)frame, (long)len, 0);
}
long u_brk(void *addr) { return u_syscall3(SYS_BRK, (long)addr, 0, 0); }
long u_mmap(unsigned long len) { return u_syscall3(SYS_MMAP, (long)len, 0, 0); }
long u_munmap(void *addr, unsigned long len) {
    return u_syscall3(SYS_MUNMAP, (long)addr, (long)len, 0);
}
long u_mprotect(void *addr, unsigned long len, int prot) {
    return u_syscall3(SYS_MPROTECT, (long)addr, (long)len, (long)prot);
}
long u_madvise(void *addr, unsigned long len, int advice) {
    return u_syscall3(SYS_MADVISE, (long)addr, (long)len, (long)advice);
}
long u_mremap(void *old_addr, unsigned long old_len, unsigned long new_len) {
    return u_syscall3(SYS_MREMAP, (long)old_addr, (long)old_len, (long)new_len);
}
long u_arch_prctl(int code, void *addr) {
    return u_syscall3(SYS_ARCH_PRCTL, (long)code, (long)addr, 0);
}
long u_clone_thread(unsigned long entry, unsigned long stack_ptr,
                    unsigned long arg, unsigned long fs_base) {
    return u_syscall4(SYS_CLONE, (long)entry, (long)stack_ptr,
                      (long)arg, (long)fs_base);
}
long u_thread_exit(long code) {
    return u_syscall3(SYS_THREAD_EXIT, code, 0, 0);
}
long u_getrandom(void *buf, unsigned long len) {
    return u_syscall3(SYS_GETRANDOM, (long)buf, (long)len, 0);
}
long u_fs_write(const char *path, const void *data, unsigned long len) {
    return u_syscall3(SYS_FS_WRITE, (long)path, (long)data, (long)len);
}
long u_fs_read(const char *path, void *buf, unsigned long max) {
    return u_syscall3(SYS_FS_READ, (long)path, (long)buf, (long)max);
}
long u_fs_unlink(const char *path) {
    return u_syscall3(SYS_FS_UNLINK, (long)path, 0, 0);
}
long u_fs_stat(const char *path, struct u_stat64 *st) {
    return u_syscall3(SYS_FS_STAT, (long)path, (long)st, 0);
}
long u_fs_mkdir(const char *path) {
    return u_syscall3(SYS_FS_MKDIR, (long)path, 0, 0);
}
long u_fs_list(const char *dir, char *buf, unsigned long max) {
    return u_syscall3(SYS_FS_LIST, (long)dir, (long)buf, (long)max);
}
long u_setuid(unsigned long uid) {
    return u_syscall3(SYS_SETUID, (long)uid, 0, 0);
}
long u_setgid(unsigned long gid) {
    return u_syscall3(SYS_SETGID, (long)gid, 0, 0);
}
long u_fs_chmod(const char *path, unsigned long perms) {
    return u_syscall3(SYS_FS_CHMOD, (long)path, (long)perms, 0);
}
long u_fs_rename(const char *oldpath, const char *newpath) {
    return u_syscall3(SYS_FS_RENAME, (long)oldpath, (long)newpath, 0);
}
long u_fs_chown(const char *path, unsigned long uid, unsigned long gid) {
    return u_syscall3(SYS_FS_CHOWN, (long)path, (long)uid, (long)gid);
}
long u_fs_rmdir(const char *path) {
    return u_syscall3(SYS_FS_RMDIR, (long)path, 0, 0);
}
long u_waitpid(long pid, int *status, long options) {
    return u_syscall3(SYS_WAITPID, pid, (long)status, options);
}

unsigned long u_strlen(const char *s) {
    unsigned long n = 0;
    while (s && s[n]) n++;
    return n;
}
int u_strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
int u_memcmp(const void *a, const void *b, unsigned long n) {
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;
    for (unsigned long i = 0; i < n; i++) {
        if (p[i] != q[i]) return (int)p[i] - (int)q[i];
    }
    return 0;
}
void *u_memcpy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned long i = 0; i < n; i++) d[i] = s[i];
    return dst;
}
void *u_memset(void *dst, int c, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    for (unsigned long i = 0; i < n; i++) d[i] = (unsigned char)c;
    return dst;
}
char *u_strcpy(char *dst, const char *src) {
    char *r = dst;
    while ((*dst++ = *src++) != '\0') { }
    return r;
}
int u_utoa(u64 v, char *out, unsigned base) {
    static const char dig[] = "0123456789abcdef";
    char tmp[72];
    int n = 0, pos = 0;
    if (base < 2 || base > 16) { out[0] = '\0'; return 0; }
    if (v == 0) { out[0] = '0'; out[1] = '\0'; return 1; }
    while (v && n < 72) { tmp[n++] = dig[v % base]; v /= base; }
    while (n > 0) out[pos++] = tmp[--n];
    out[pos] = '\0';
    return pos;
}
void u_putc(char c) { (void)u_write(&c, 1); }
void u_puts(const char *s) {
    unsigned long n = u_strlen(s);
    if (n) (void)u_write(s, n);
}
void u_print_dec(u64 v) {
    char b[24];
    int i = 0;
    if (!v) { u_putc('0'); return; }
    while (v && i < 23) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0) u_putc(b[--i]);
}
void u_print_hex(u64 v) {
    static const char hx[] = "0123456789ABCDEF";
    u_putc('0'); u_putc('x');
    for (int i = 15; i >= 0; i--) u_putc(hx[(v >> (i * 4)) & 0xF]);
}


/* ---- 31AT/31AU: VFS, socket ve POSIX syscall sarmalayicilari ---- */
long u_open(const char *path, int flags) { return u_syscall3(SYS_OPEN, (long)path, flags, 0644); }
long u_close(int fd) { return u_syscall3(SYS_CLOSE, fd, 0, 0); }
long u_pread(int fd, void *buf, unsigned long len) { return u_syscall3(SYS_PREAD, fd, (long)buf, (long)len); }
long u_pwrite(int fd, const void *buf, unsigned long len) { return u_syscall3(SYS_PWRITE, fd, (long)buf, (long)len); }
long u_lseek(int fd, long off, int whence) { return u_syscall3(SYS_LSEEK, fd, off, whence); }
long u_fstat(int fd, struct stat *st) { return u_syscall3(SYS_FSTAT, fd, (long)st, 0); }
long u_stat(const char *path, struct stat *st) { return u_syscall3(SYS_STAT, (long)path, (long)st, 0); }
long u_stat_vfs(const char *path, struct stat *st) { return u_stat(path, st); }
long u_readdir(int fd, char *name, unsigned long max) { return u_syscall3(SYS_READDIR, fd, (long)name, (long)max); }
long u_dup(int fd) { return u_syscall3(SYS_DUP, fd, 0, 0); }
long u_dup2(int oldfd, int newfd) { return u_syscall3(SYS_DUP2, oldfd, newfd, 0); }
long u_pipe(int fds[2]) {
    unsigned int t[2]; t[0] = (unsigned)-1; t[1] = (unsigned)-1;
    long r = u_syscall3(SYS_PIPE, (long)t, 0, 0);
    if (r == 0) { fds[0] = (int)t[0]; fds[1] = (int)t[1]; }
    return r;
}
long u_truncate(const char *path, unsigned long len) { return u_syscall3(SYS_TRUNCATE, (long)path, (long)len, 0); }
long u_ftruncate(int fd, unsigned long len) { return u_syscall3(SYS_FTRUNCATE, fd, (long)len, 0); }
long u_fsync(int fd) { return u_syscall3(SYS_FSYNC, fd, 0, 0); }
long u_getppid(void) { return u_syscall3(SYS_GETPPID, 0, 0, 0); }
long u_getcwd(char *buf, unsigned long len) { return u_syscall3(SYS_GETCWD, (long)buf, (long)len, 0); }
long u_chdir(const char *path) { return u_syscall3(SYS_CHDIR, (long)path, 0, 0); }
long u_access(const char *path, int mode) { return u_syscall3(SYS_ACCESS, (long)path, mode, 0); }
long u_fchmod(int fd, unsigned long mode) { return u_syscall3(SYS_FCHMOD, fd, (long)mode, 0); }
long u_fchown(int fd, long uid, long gid) { return u_syscall3(SYS_FCHOWN, fd, uid, gid); }
long u_umask(long mask) { return u_syscall3(SYS_UMASK, mask, 0, 0); }
long u_clock_gettime(int clk, struct timespec *ts) { return u_syscall3(SYS_CLOCK_GETTIME, clk, (long)ts, 0); }
long u_nvme_info(void) { return u_syscall3(SYS_NVME_INFO, 0, 0, 0); }
long u_socket(int domain, int type, int proto) { return u_syscall3(SYS_SOCKET, domain, type, proto); }
long u_bind_ip(int fd, u32 ip, u16 port) { return u_syscall3(SYS_BIND, fd, (long)ip, port); }
long u_listen(int fd, int backlog) { return u_syscall3(SYS_LISTEN, fd, backlog, 0); }
long u_accept(int fd) { return u_syscall3(SYS_ACCEPT, fd, 0, 0); }
long u_connect_ip(int fd, u32 ip, u16 port) { return u_syscall3(SYS_CONNECT, fd, (long)ip, port); }
long u_send(int fd, const void *buf, unsigned long len) { return u_syscall3(SYS_SEND, fd, (long)buf, (long)len); }
long u_recv(int fd, void *buf, unsigned long len) { return u_syscall3(SYS_RECV, fd, (long)buf, (long)len); }
long u_shutdown(int fd, int how) { return u_syscall3(SYS_SHUTDOWN, fd, how, 0); }
long u_poll(struct pollfd *fds, unsigned long nfds, long timeout_ms) {
    return u_syscall3(SYS_POLL, (long)fds, (long)nfds, timeout_ms);
}
long u_fcntl(int fd, int cmd, long arg) { return u_syscall3(SYS_FCNTL, fd, cmd, arg); }
long u_ioctl(int fd, unsigned long req, void *arg) { return u_syscall3(SYS_IOCTL, fd, (long)req, (long)arg); }
/* M1B: ekran arka tamponu sarmalayicilari */
long u_display_info(u32 out[4]) { return u_syscall3(SYS_DISPLAY_INFO, (long)out, 0, 0); }
long u_display_map(void) { return u_syscall3(SYS_DISPLAY_MAP, 0, 0, 0); }
long u_display_flush(u32 x, u32 y, u32 w, u32 h) {
    /* 3-arg ABI: a3 = (w<<32)|h */
    return u_syscall3(SYS_DISPLAY_FLUSH, (long)x, (long)y,
                      (long)(((u64)w << 32) | (u64)h));
}
/* M1C: paylasimli yuzey sarmalayicilari */
long u_shm_create(u32 w, u32 h, u32 flags) {
    return u_syscall3(SYS_SHM_CREATE, (long)w, (long)h, (long)flags);
}
long u_shm_map(int id) { return u_syscall3(SYS_SHM_MAP, id, 0, 0); }
long u_shm_unmap(int id) { return u_syscall3(SYS_SHM_UNMAP, id, 0, 0); }
long u_shm_info(int id, u32 out[4]) { return u_syscall3(SYS_SHM_INFO, id, (long)out, 0); }
long u_shm_destroy(int id) { return u_syscall3(SYS_SHM_DESTROY, id, 0, 0); }
/* M1D: girdi olaylari */
long u_input_read(void *buf, unsigned long max_events) {
    return u_syscall3(SYS_INPUT_READ, (long)buf, (long)max_events, 0);
}
/* M1E: IPC mesaj kanali */
long u_ipc_listen(void) { return u_syscall3(SYS_IPC_LISTEN, 0, 0, 0); }
long u_ipc_connect(int server_id) { return u_syscall3(SYS_IPC_CONNECT, server_id, 0, 0); }
long u_ipc_send(int id, const void *msg64) { return u_syscall3(SYS_IPC_SEND, id, (long)msg64, 0); }
long u_ipc_recv(int id, void *msg64) { return u_syscall3(SYS_IPC_RECV, id, (long)msg64, 0); }
long u_ipc_close(int id) { return u_syscall3(SYS_IPC_CLOSE, id, 0, 0); }
long u_sandbox(int op, void *arg) { return u_syscall3(SYS_SANDBOX, op, (long)arg, 0); }
long u_seccomp(const struct u_seccomp_insn *prog, u32 len) { return u_syscall3(SYS_SECCOMP, (long)prog, (long)len, 0); }
long u_seccomp_flags(const struct u_seccomp_insn *prog, u32 len, u32 flags) {
    return u_syscall3(SYS_SECCOMP, (long)prog, (long)len, (long)flags);
}
long u_seccomp_event_get(u32 listener, struct u_seccomp_event *out) {
    return u_syscall3(SYS_SECCOMP_EVENT, (long)listener, (long)out, 0);
}
long u_seccomp_event_reply(u32 id, int action, int value) {
    return u_syscall3(SYS_SECCOMP_EVENT_REPLY, (long)id, (long)action, (long)value);
}
long u_seccomp_event_cancel(u32 id) {
    return u_syscall3(SYS_SECCOMP_EVENT_CANCEL, (long)id, 0, 0);
}
long u_mountns_add(const char *src, const char *dst, u32 flags) { return u_syscall3(SYS_MOUNTNS, (long)src, (long)dst, (long)flags); }
long u_unshare(u32 flags) { return u_syscall3(SYS_UNSHARE, (long)flags, 0, 0); }
long u_capget(struct u_caps *out) { return u_syscall3(SYS_CAPGET, (long)out, 0, 0); }
long u_capset(const struct u_caps *in) { return u_syscall3(SYS_CAPSET, (long)in, 0, 0); }
long u_uts(int op, char *buf, unsigned long len) { return u_syscall3(SYS_UTS, op, (long)buf, (long)len); }
long u_nsget(struct u_ns_info *out) { return u_syscall3(SYS_NSGET, (long)out, 0, 0); }
long u_gui_spawn(int kind) { return u_syscall3(SYS_GUI_SPAWN, kind, 0, 0); }
long u_gui_exec(const char *cmdline) { return u_syscall3(SYS_GUI_SPAWN, 0x1000, (long)cmdline, 0); }
long u_set_keymap(int layout) { return u_syscall3(SYS_SET_KEYMAP, layout, 0, 0); }

/* 32AR: sinyal/fork/exec sarmalayicilari */
long u_sigaction(int sig, unsigned long handler) { return u_syscall3(SYS_SIGACTION, sig, (long)handler, 0); }
long u_sigaction_old(int sig, unsigned long handler, unsigned long *old) {
    return u_syscall3(SYS_SIGACTION, sig, (long)handler, (long)old);
}
long u_sigprocmask(int how, const unsigned long *set, unsigned long *old) {
    return u_syscall3(SYS_SIGPROCMASK, (long)how, (long)set, (long)old);
}
long u_sigaction_full(int sig, unsigned long handler, unsigned long mask,
                      unsigned long flags, unsigned long *oldh,
                      unsigned long *oldmask, unsigned long *oldflags, int do_set) {
    struct u_sigact_args arg;
    arg.new_mask = mask;
    arg.new_flags = flags;
    arg.old_handler = 0;
    arg.old_mask = 0;
    arg.old_flags = 0;
    arg.do_set = do_set ? 1u : 0u;
    arg.pad = 0;
    long r = u_syscall4(SYS_SIGACTION, sig, (long)handler, 0, (long)&arg);
    if (r == 0) {
        if (oldh) *oldh = arg.old_handler;
        if (oldmask) *oldmask = arg.old_mask;
        if (oldflags) *oldflags = arg.old_flags;
    }
    return r;
}
long u_sigqueue(long pid, int sig, unsigned long val) {
    return u_syscall3(SYS_SIGQUEUE, pid, sig, (long)val);
}
long u_sigpending(unsigned long *set) {
    return u_syscall3(SYS_SIGPENDING, (long)set, 0, 0);
}
long u_sigaltstack(const struct sigaltstack *ss, struct sigaltstack *old) {
    return u_syscall3(SYS_SIGALTSTACK, (long)ss, (long)old, 0);
}
long u_sigsuspend(const unsigned long *set) {
    return u_syscall3(SYS_SIGSUSPEND, (long)set, 0, 0);
}
long u_sigwait(const unsigned long *set) {
    return u_syscall3(SYS_SIGWAIT, (long)set, 0, 0);
}
long u_rt_sigqueueinfo(long pid, int sig, const siginfo_t *info) {
    return u_syscall3(SYS_RT_SIGQUEUEINFO, pid, sig, (long)info);
}
long u_getcpu(void) { return u_syscall3(SYS_GETCPU, 0, 0, 0); }
long u_sigreturn(void) { return u_syscall3(SYS_SIGRETURN, 0, 0, 0); }
long u_fork(void) { return u_syscall3(SYS_FORK, 0, 0, 0); }
long u_execve(const char *path, char *const argv[], char *const envp[]) {
    return u_syscall3(SYS_EXECVE, (long)path, (long)argv, (long)envp);
}
long u_kill(long pid, int sig) { return u_syscall3(SYS_KILL, pid, sig, 0); }
long u_read_fd(int fd, void *buf, unsigned long len) {
    return u_syscall3(SYS_PREAD, fd, (long)buf, (long)len);
}
long u_write_fd(int fd, const void *buf, unsigned long len) {
    return u_syscall3(SYS_PWRITE, fd, (long)buf, (long)len);
}
long u_spawn_pty(const char *prog, const char *args, int slave_fd) {
    return u_syscall3(SYS_SPAWN_PTY, (long)prog, (long)args, slave_fd);
}
long u_spawn_child(const char *prog, const char *args) {
    return u_syscall3(SYS_SPAWN_CHILD, (long)prog, (long)args, 0);
}
long u_spawn_child_fds(const char *prog, const char *args, const int fds[3]) {
    return u_syscall3(SYS_SPAWN_CHILD, (long)prog, (long)args, (long)fds);
}
long u_posix_openpt(int flags) {
    return u_open("/dev/ptmx", flags | O_RDWR);
}
long u_tcgetattr(int fd, struct termios_min *t) {
    return u_ioctl(fd, TCGETS, t);
}
long u_tcsetattr(int fd, int optional_actions, const struct termios_min *t) {
    unsigned long req;
    if (optional_actions == TCSANOW) req = TCSETS;
    else if (optional_actions == TCSADRAIN) req = TCSETSW;
    else if (optional_actions == TCSAFLUSH) req = TCSETSF;
    else return -22;
    return u_ioctl(fd, req, (void *)t);
}
long u_tcflush(int fd, int queue_selector) {
    return u_ioctl(fd, TCFLSH, (void *)(long)queue_selector);
}
long u_grantpt(int fd) {
    u32 ptn = 0;
    return u_ioctl(fd, TIOCGPTN, &ptn) == 0 ? 0 : -1;
}
long u_unlockpt(int fd) {
    u32 zero = 0;
    return u_ioctl(fd, TIOCSPTLCK, &zero);
}
long u_ptsname(int fd, char *buf, unsigned long size) {
    if (!buf || size < 11) return -1;
    u32 ptn = 0;
    if (u_ioctl(fd, TIOCGPTN, &ptn) != 0) return -1;
    const char *pre = "/dev/pts/";
    int i = 0;
    while (pre[i]) { if ((unsigned long)i >= size - 1) return -1; buf[i] = pre[i]; i++; }
    char num[12];
    int n = 0;
    u32 v = ptn;
    if (v == 0) num[n++] = '0';
    else {
        while (v && n < 11) { num[n++] = (char)('0' + (v % 10)); v /= 10; }
        for (int a = 0, b = n - 1; a < b; a++, b--) { char t = num[a]; num[a] = num[b]; num[b] = t; }
    }
    for (int k = 0; k < n; k++) {
        if ((unsigned long)(i + k) >= size - 1) return -1;
        buf[i + k] = num[k];
    }
    buf[i + n] = 0;
    return 0;
}
long u_setpgid(long pid, long pgid) { return u_syscall3(SYS_SETPGID, pid, pgid, 0); }
long u_getpgrp(void) { return u_syscall3(SYS_GETPGRP, 0, 0, 0); }
long u_setsid(void) { return u_syscall3(SYS_SETSID, 0, 0, 0); }
long u_utime(const char *path, unsigned long long mtime_ms) {
    return u_syscall3(SYS_UTIME, (long)path, (long)mtime_ms, 0);
}
long u_symlink(const char *target, const char *linkpath) {
    return u_syscall3(SYS_SYMLINK, (long)target, (long)linkpath, 0);
}
long u_link(const char *oldpath, const char *newpath) {
    return u_syscall3(SYS_LINK, (long)oldpath, (long)newpath, 0);
}
long u_readlink(const char *path, char *buf, unsigned long max) {
    return u_syscall3(SYS_READLINK, (long)path, (long)buf, (long)max);
}
long u_lstat(const char *path, struct stat *st) {
    return u_syscall3(SYS_LSTAT, (long)path, (long)st, 0);
}
long u_openat(int dirfd, const char *path, int flags, int mode) {
    return u_syscall4(SYS_OPENAT, dirfd, (long)path, flags, mode);
}
long u_fstatat(int dirfd, const char *path, struct stat *st, int flags) {
    return u_syscall4(SYS_FSTATAT, dirfd, (long)path, (long)st, flags);
}
