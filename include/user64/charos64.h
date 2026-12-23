/* charOS 64-bit kullanici alani (ring3) C kutuphanesi — freestanding.
 * Syscall ABI: rax=nr, rdi=a1, rsi=a2, rdx=a3, sonuc rax.
 * 31AD/31AS: 0..79 syscall + POSIX libc/stdio/malloc/pthread/socket/VFS.
 */
#ifndef CHAROS64_USER_H
#define CHAROS64_USER_H
#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned long long u64;
typedef long long i64;
typedef unsigned int u32;
typedef int i32;
typedef unsigned short u16;
typedef unsigned char u8;
typedef unsigned long usize;
typedef long isize;
typedef long ssize_t;
typedef long off_t;

#ifndef NULL
#define NULL ((void *)0)
#endif
#define U64_PAGE_SIZE 4096UL

/* 64-bit syscall numaralari (kernel64.c k64_syscalls[] ile ayni) */
#define SYS_EXIT        0
#define SYS_WRITE       1
#define SYS_GETPID      2
#define SYS_GETTICKS    3
#define SYS_SLEEP_MS    4
#define SYS_YIELD       5
#define SYS_GETUID      6
#define SYS_GETGID      7
#define SYS_READ        8
#define SYS_BLK_INFO    9
#define SYS_BLK_READ    10
#define SYS_BLK_WRITE   11
#define SYS_NET_MAC     12
#define SYS_NET_TX      13
#define SYS_BRK         14
#define SYS_MMAP        15
#define SYS_MUNMAP      16
#define SYS_GETRANDOM   17
#define SYS_FS_WRITE    18
#define SYS_FS_READ     19
#define SYS_FS_UNLINK   20
#define SYS_FS_STAT     21
#define SYS_FS_MKDIR    22
#define SYS_FS_LIST     23
#define SYS_SETUID      24
#define SYS_SETGID      25
#define SYS_FS_CHMOD    26
#define SYS_FS_RENAME   27
#define SYS_FS_CHOWN    28
#define SYS_FS_RMDIR    29
#define SYS_WAITPID     30
#define SYS_KILL        31
#define SYS_OPEN        32
#define SYS_CLOSE       33
#define SYS_PREAD       34
#define SYS_PWRITE      35
#define SYS_LSEEK       36
#define SYS_FSTAT       37
#define SYS_DUP         38
#define SYS_DUP2        39
#define SYS_PIPE        40
#define SYS_READDIR     41
#define SYS_STAT        42
#define SYS_FTRUNCATE   43
#define SYS_FSYNC       44
#define SYS_GETPPID     45
#define SYS_GETCWD      46
#define SYS_UNAME       47
#define SYS_NVME_INFO   48
#define SYS_SOCKET      49
#define SYS_BIND        50
#define SYS_LISTEN      51
#define SYS_ACCEPT      52
#define SYS_CONNECT     53
#define SYS_SEND        54
#define SYS_RECV        55
#define SYS_SHUTDOWN    56
#define SYS_SETSOCKOPT  57
#define SYS_GETSOCKOPT  58
#define SYS_POLL        59
#define SYS_SELECT      60
#define SYS_FCNTL       61
#define SYS_IOCTL       62
#define SYS_GETTID      63
#define SYS_TGKILL      64
#define SYS_CLOCK_GETTIME 65
#define SYS_NANOSLEEP   66
#define SYS_MOUNT       67
#define SYS_UMOUNT      68
#define SYS_SYNC        69
#define SYS_CHDIR       70
#define SYS_ACCESS      71
#define SYS_FCHMOD      72
#define SYS_TRUNCATE    73
#define SYS_FCHOWN      74
#define SYS_UMASK       75
#define SYS_FUTEX       76
#define SYS_THREAD_SELF 77
#define SYS_THREAD_EXIT 78
#define SYS_THREAD_YIELD 79
#define SYS_SIGACTION   80
#define SYS_SIGRETURN   81
#define SYS_FORK        82
#define SYS_EXECVE      83
#define SYS_DISPLAY_INFO  84
#define SYS_DISPLAY_MAP   85
#define SYS_DISPLAY_FLUSH 86
#define SYS_SHM_CREATE    87
#define SYS_SHM_MAP       88
#define SYS_SHM_UNMAP     89
#define SYS_SHM_INFO      90
#define SYS_SHM_DESTROY   91
#define SYS_INPUT_READ    92
#define SYS_IPC_LISTEN    93
#define SYS_IPC_CONNECT   94
#define SYS_IPC_SEND      95
#define SYS_IPC_RECV      96
#define SYS_IPC_CLOSE     97
#define SYS_GUI_SPAWN     98
#define SYS_SET_KEYMAP    99
#define SYS_SPAWN_PTY     100
#define SYS_SPAWN_CHILD   101
#define SYS_SETPGID       102
#define SYS_GETPGRP       103
#define SYS_SETSID        104
#define SYS_UTIME         105
#define SYS_SYMLINK       106
#define SYS_LINK          107
#define SYS_READLINK      108
#define SYS_LSTAT         109
#define SYS_OPENAT        110
#define SYS_FSTATAT       111
#define SYS_MPROTECT      112
#define SYS_MADVISE       113
#define SYS_MREMAP        114
#define SYS_ARCH_PRCTL    115
#define SYS_CLONE         116
#define SYS_SIGPROCMASK   117
#define SYS_GETCPU        118
#define SYS_SIGQUEUE      119
#define SYS_SIGPENDING    120
#define SYS_SIGALTSTACK   121
#define SYS_SIGSUSPEND    122
#define SYS_SIGWAIT       123
#define SYS_RT_SIGQUEUEINFO 124
#define SYS_SANDBOX       125
#define SYS_SECCOMP       126
#define SYS_MOUNTNS       127
#define SYS_UNSHARE       128
#define SYS_CAPGET        129
#define SYS_CAPSET        130
#define SYS_UTS           131
#define SYS_NSGET         132
#define SYS_SECCOMP_EVENT 133
#define SYS_SECCOMP_EVENT_REPLY 134
#define SYS_SECCOMP_EVENT_CANCEL 135
#define AT_FDCWD          (-100)
#define AT_SYMLINK_NOFOLLOW 0x100
/* PTY / termios ioctl sabitleri (Linux uyumlu) */
#define TIOCGPTN    0x80045430UL
#define TIOCSPTLCK  0x40045431UL
#define TIOCGWINSZ  0x5413UL
#define TIOCSWINSZ  0x5414UL
#define TIOCGPGRP   0x540FUL
#define TIOCSPGRP   0x5410UL
#define TCGETS      0x5401UL
#define TCSETS      0x5402UL
#define TCSETSW     0x5403UL
#define TCSETSF     0x5404UL
#define FIONREAD    0x541BUL
#define TCFLSH      0x540BUL
#define TCSANOW     0
#define TCSADRAIN   1
#define TCSAFLUSH   2
#define TCIFLUSH    0
#define TCOFLUSH    1
#define TCIOFLUSH   2
#define TIOCSCTTY   0x540EUL
#define TIOCGPTPEER 0x5441UL
#define FIONBIO     0x5421UL
/* termios bayraklari (Linux asm-generic degerleri) */
#define IGNBRK      0x1u
#define BRKINT      0x2u
#define IGNPAR      0x4u
#define PARMRK      0x8u
#define INPCK       0x10u
#define ISTRIP      0x20u
#define INLCR       0x40u
#define IGNCR       0x80u
#define ICRNL       0x100u
#define IUCLC       0x200u
#define IXON        0x400u
#define IXANY       0x800u
#define IXOFF       0x1000u
#define IMAXBEL     0x2000u
#define IUTF8       0x4000u
#define OPOST       0x1u
#define OLCUC       0x2u
#define ONLCR       0x4u
#define OCRNL       0x8u
#define ONOCR       0x10u
#define ONLRET      0x20u
#define OFILL       0x40u
#define OFDEL       0x80u
#define CSIZE       0x30u
#define CS5         0x0u
#define CS6         0x10u
#define CS7         0x20u
#define CS8         0x30u
#define CSTOPB      0x40u
#define CREAD       0x80u
#define PARENB      0x100u
#define PARODD      0x200u
#define HUPCL       0x400u
#define CLOCAL      0x800u
#define ISIG        0x1u
#define ICANON      0x2u
#define XCASE       0x4u
#define ECHO        0x8u
#define ECHOE       0x10u
#define ECHOK       0x20u
#define ECHONL      0x40u
#define NOFLSH      0x80u
#define TOSTOP      0x100u
#define ECHOCTL     0x200u
#define ECHOPRT     0x400u
#define ECHOKE      0x800u
#define FLUSHO      0x1000u
#define PENDIN      0x4000u
#define IEXTEN      0x8000u
#define EXTPROC     0x10000u
/* c_cc dizinleri */
#define VINTR       0
#define VQUIT       1
#define VERASE      2
#define VKILL       3
#define VEOF        4
#define VTIME       5
#define VMIN        6
#define VSWTC       7
#define VSTART      8
#define VSTOP       9
#define VSUSP       10
#define VEOL        11
#define VREPRINT    12
#define VDISCARD    13
#define VWERASE     14
#define VLNEXT      15
#define VEOL2       16
#define NCCS        19
#define SIGINT      2
#define SIGQUIT     3
#define SIGKILL     9
#define SIGUSR1     10
#define SIGUSR2     12
#define SIGTERM     15
#define SIGCONT     18
#define SIGSTOP     19
#define SIGTSTP     20
#define SIGTTIN     21
#define SIGTTOU     22
#define WNOHANG     1
#define WUNTRACED   2
#define WCONTINUED  4
#define SIG_DFL     0UL
#define SIG_IGN     1UL
/* errno + IEEE libm sabitleri (ortak baslik) */
extern int errno;
#define EDOM   33
#define ERANGE 34
#define EINVAL 22
#define ENOMEM 12
#define SIGRTMIN    32
#define SIGRTMAX    63
typedef void (*sighandler_t)(int);
typedef unsigned long sigset_t;
#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
/* Faz 3.13: sinyal aksiyon bayraklari + siginfo/sigqueue ABI */
#define SA_SIGINFO   0x00000004
#define SA_ONSTACK   0x08000000
#define SA_RESTART   0x10000000
#define SA_NODEFER   0x40000000
#define SA_RESETHAND 0x80000000
#define SI_USER      0
#define SI_QUEUE    (-1)
#define SS_ONSTACK   1
#define SS_DISABLE   2
struct sigaltstack {
    void *ss_sp;
    int ss_flags;
    u64 ss_size;
};
union sigval { int sival_int; void *sival_ptr; };
typedef union sigval sigval_t;
typedef struct {
    int si_signo;
    int si_errno;
    int si_code;
    int __pad;
    union sigval si_value;
} siginfo_t;
struct sigaction {
    sighandler_t sa_handler;
    unsigned long sa_mask;
    int sa_flags;
    void (*sa_restorer)(void);
    void (*sa_sigaction)(int, siginfo_t *, void *);
};
/* u_sigaction_full icin cekirdek<->libc ortak arguman blogu. */
struct u_sigact_args {
    u64 new_mask;
    u64 new_flags;
    u64 old_handler;
    u64 old_mask;
    u64 old_flags;
    u32 do_set;
    u32 pad;
};
#define WIFEXITED(s)   (((s) & 0x7f) == 0)
#define WEXITSTATUS(s) (((s) >> 8) & 0xff)
#define WIFSIGNALED(s) (((s) & 0x7f) != 0 && ((s) & 0x7f) != 0x7f)
struct winsize { u16 ws_row, ws_col, ws_xpixel, ws_ypixel; };
struct termios_min {
    u32 iflag, oflag, cflag, lflag;
    u8 c_line;
    u8 c_cc[NCCS];
    u8 rsvd[28];
};
/* Faz 4.3: gorev basina sandbox ilkesi (SYS_SANDBOX op=1 uygular).
 * Cekirdek yalniz sbx_root altina yazma, sbx_root/sbx_home + salt-okunur
 * sistem yollarina okuma izni verir; geri donus yoktur. */
struct u_sandbox {
    u32 flags;       /* U_SBX_* */
    char root[64];   /* uygulamaya ozel yazilabilir kok (mutlak yol) */
    char home[64];   /* istege bagli salt-okunur kullanici dizini */
};
#define U_SBX_NET_DENY   1u  /* socket/connect/bind reddedilir */
#define U_SBX_PID_VIEW   2u  /* getpid sanal olarak 1 doner */
#define U_SBX_ROOT_RO    4u  /* root yalniz salt-okunur */
struct u_sandbox_stat {
    u32 on;
    u32 flags;
    char root[64];
    char home[64];
};
/* Faz 4.4: klasik cBPF alt kumesi ile gorev basina seccomp filtresi.
 * Program geri donussuzdur; RET k degeri action (0 allow, 1 deny, 2 kill). */
#define U_SECCOMP_MAX_INSNS 64u
#define U_SECCOMP_ACT_ALLOW 0u
#define U_SECCOMP_ACT_DENY  1u
#define U_SECCOMP_ACT_KILL  2u
#define U_SECCOMP_ACT_NOTIFY 3u
#define U_SECCOMP_ACT_TRACE  4u
#define U_SECCOMP_F_TSYNC       1u
#define U_SECCOMP_F_NEW_LISTENER 8u
#define U_SECCOMP_SUPER_ALLOW  0
#define U_SECCOMP_SUPER_ERRNO  1
#define U_SECCOMP_SUPER_RETVAL 2
#define U_SECCOMP_OP_LD_NR   0x20u
#define U_SECCOMP_OP_JMP_EQ  0x30u
#define U_SECCOMP_OP_RET     0x06u
struct u_seccomp_insn {
    u16 code;
    u8 jt;
    u8 jf;
    u32 k;
};
struct u_seccomp_event {
    u32 id;
    u32 kind;   /* 0=notify, 1=trace */
    u32 nr;
    u32 args[3];
    u32 pid;
};
struct u_input_event { u32 type; u32 code; int x; int y; };
/* Klavye modifier bitleri (olayin x alani) ve ozel tus kodlari */
#define U_MOD_SHIFT    1
#define U_MOD_CTRL     2
#define U_MOD_ALT      4
#define U_MOD_CAPS     8
#define U_MOD_SUPER    16
#define U_MOD_ALTGR    32
#define U_KEY_LEFT     0x100u
#define U_KEY_RIGHT    0x101u
#define U_KEY_UP       0x102u
#define U_KEY_DOWN     0x103u
#define U_KEY_HOME     0x104u
#define U_KEY_END      0x105u
#define U_KEY_PGUP     0x106u
#define U_KEY_PGDN     0x107u
#define U_KEY_DELETE   0x108u
#define U_IPC_MSG_SIZE    64u
#define U_IPC_SOURCE_OFF  56u

/* open bayraklari */
#define O_RDONLY    0
#define O_WRONLY    1
#define O_RDWR      2
#define O_CREAT     0100
#define O_EXCL      0200
#define O_TRUNC     01000
#define O_APPEND    02000
#define O_NONBLOCK  04000
#define O_DIRECTORY 0200000

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define POLLIN   1
#define POLLOUT  4
#define POLLERR  8
#define POLLHUP  16
#define POLLNVAL 32
#define F_GETFL  1
#define F_SETFL  2
#define F_GETFD  3
#define F_SETFD  4
#define AF_INET  2
#define SOCK_STREAM 1
#define SOCK_DGRAM  2
#define INADDR_ANY 0u
#define U_LOCAL_IP 0x0A00020Fu /* 10.0.2.15 (QEMU slirp) */

struct u_stat64 {
    u32 len;
    u32 mode;
    u32 type;   /* 1 = dosya, 2 = dizin */
    u32 owner;
    u32 group;
};
/* VFS stat (kernel k64_vstat ile ayni duzen) */
struct stat {
    u64 st_size;
    u32 st_mode;
    u32 st_uid;
    u32 st_gid;
    u32 st_type;
    u32 st_ino;
    u32 st_nlink;
    u32 _rsvd;
    u64 st_mtime; /* monotonik ms (VFS/tmpfs; FS icin oturum bellegi) */
};
struct timespec { i64 tv_sec; i64 tv_nsec; };
struct sockaddr { u16 sa_family; char sa_data[14]; };
struct in_addr { u32 s_addr; };
struct sockaddr_in {
    u16 sin_family;
    u16 sin_port;
    struct in_addr sin_addr;
    u8 sin_zero[8];
};
struct pollfd { int fd; short events; short revents; };
typedef struct udir DIR;
struct dirent { u64 d_ino; char d_name[256]; };
DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);
/* ---- POSIX regex/glob/getopt/env (paylasimli libc) ---- */
typedef struct { int re; char pat[128]; } regex_t;
typedef struct { int rm_so, rm_eo; } regmatch_t;
#define REG_EXTENDED 1
#define REG_ICASE    2
#define REG_NOSUB    4
#define REG_NEWLINE  8
#define REG_NOMATCH  1
typedef struct { usize gl_pathc; char **gl_pathv; usize gl_offs; } glob_t;
#define GLOB_NOSORT  1
#define GLOB_NOMATCH 3
int regcomp(regex_t *preg, const char *regex, int cflags);
int regexec(const regex_t *preg, const char *string, usize nmatch,
            regmatch_t *pmatch, int eflags);
void regfree(regex_t *preg);
int glob(const char *pattern, int flags, int (*errfunc)(const char *, int),
         glob_t *pglob);
void globfree(glob_t *pglob);
extern char *optarg;
extern int optind, opterr, optopt;
int getopt(int argc, char *const argv[], const char *optstring);
extern char **environ;

/* ---- ham syscall + temel sarmalayicilar (31AD) ---- */
#define PROT_NONE   0
#define PROT_READ   1
#define PROT_WRITE  2
#define PROT_EXEC   4
#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1003
#define MREMAP_MAYMOVE 1
#define MADV_DONTNEED 4

long u_syscall3(long nr, long a, long b, long c);
long u_syscall4(long nr, long a, long b, long c, long d);
void u_exit(long code) __attribute__((noreturn));
long u_write(const void *buf, unsigned long len);
long u_getpid(void);
long u_getticks(void);
long u_sleep_ms(unsigned long ms);
long u_yield(void);
long u_getuid(void);
long u_getgid(void);
long u_read(void *buf, unsigned long len);
long u_blk_info(void);
long u_blk_read(unsigned long lba, void *buf, unsigned long count);
long u_blk_write(unsigned long lba, const void *buf, unsigned long count);
long u_net_mac(void *out6);
long u_net_tx(const void *frame, unsigned long len);
long u_brk(void *addr);
long u_mmap(unsigned long len);
long u_munmap(void *addr, unsigned long len);
long u_mprotect(void *addr, unsigned long len, int prot);
long u_madvise(void *addr, unsigned long len, int advice);
long u_mremap(void *old_addr, unsigned long old_len, unsigned long new_len);
long u_arch_prctl(int code, void *addr);
long u_clone_thread(unsigned long entry, unsigned long stack_ptr,
                    unsigned long arg, unsigned long fs_base);
long u_thread_exit(long code);
long u_getrandom(void *buf, unsigned long len);
long u_fs_write(const char *path, const void *data, unsigned long len);
long u_fs_read(const char *path, void *buf, unsigned long max);
long u_fs_unlink(const char *path);
long u_fs_stat(const char *path, struct u_stat64 *st);
long u_fs_mkdir(const char *path);
long u_fs_list(const char *dir, char *buf, unsigned long max);
long u_setuid(unsigned long uid);
long u_setgid(unsigned long gid);
long u_fs_chmod(const char *path, unsigned long perms);
long u_fs_rename(const char *oldpath, const char *newpath);
long u_fs_chown(const char *path, unsigned long uid, unsigned long gid);
long u_fs_rmdir(const char *path);
long u_waitpid(long pid, int *status, long options);
/* yeni nesil POSIX/VFS/socket/thread syscall sarmalayicilari */
long u_open(const char *path, int flags);
long u_close(int fd);
long u_pread(int fd, void *buf, unsigned long len);
long u_pwrite(int fd, const void *buf, unsigned long len);
long u_lseek(int fd, long off, int whence);
long u_fstat(int fd, struct stat *st);
long u_stat(const char *path, struct stat *st);
long u_utime(const char *path, unsigned long long mtime_ms);
long u_symlink(const char *target, const char *linkpath);
long u_link(const char *oldpath, const char *newpath);
long u_readlink(const char *path, char *buf, unsigned long max);
long u_lstat(const char *path, struct stat *st);
long u_openat(int dirfd, const char *path, int flags, int mode);
long u_fstatat(int dirfd, const char *path, struct stat *st, int flags);
long u_readdir(int fd, char *name, unsigned long max);
long u_dup(int fd);
long u_dup2(int oldfd, int newfd);
long u_pipe(int fds[2]);
long u_truncate(const char *path, unsigned long len);
long u_ftruncate(int fd, unsigned long len);
long u_fsync(int fd);
long u_getppid(void);
long u_getcwd(char *buf, unsigned long len);
long u_chdir(const char *path);
long u_access(const char *path, int mode);
long u_fchmod(int fd, unsigned long mode);
long u_fchown(int fd, long uid, long gid);
long u_umask(long mask);
long u_clock_gettime(int clk, struct timespec *ts);
long u_nvme_info(void);
long u_socket(int domain, int type, int proto);
long u_bind_ip(int fd, u32 ip, u16 port);
long u_listen(int fd, int backlog);
long u_accept(int fd);
long u_connect_ip(int fd, u32 ip, u16 port);
long u_send(int fd, const void *buf, unsigned long len);
long u_recv(int fd, void *buf, unsigned long len);
long u_shutdown(int fd, int how);
long u_poll(struct pollfd *fds, unsigned long nfds, long timeout_ms);
long u_fcntl(int fd, int cmd, long arg);
long u_ioctl(int fd, unsigned long req, void *arg);
/* M1B: ekran arka tamponu syscall sarmalayicilari */
long u_display_info(u32 out[4]);   /* {width,height,pitch,bpp}; 1 aktif / 0 yok / -1 */
long u_display_map(void);          /* arka tampon VA / -1 */
long u_display_flush(u32 x, u32 y, u32 w, u32 h); /* 0 / -1 */
/* M1C: paylasimli yuzey sarmalayicilari */
long u_shm_create(u32 w, u32 h, u32 flags); /* yuzey id / -1 */
long u_shm_map(int id);                     /* VA / -1 */
long u_shm_unmap(int id);                   /* 0 / -1 */
long u_shm_info(int id, u32 out[4]);        /* {w,h,stride,size}; 0 / -1 */
long u_shm_destroy(int id);                 /* 0 / -1 */
/* M1D: girdi olaylari (struct u_input_event dizisi) */
long u_input_read(void *buf, unsigned long max_events); /* olay sayisi / -1 */
/* M1E: 64B IPC mesaj kanali */
long u_ipc_listen(void);                         /* server id (1) / -1 */
long u_ipc_connect(int server_id);               /* conn id / -1 */
long u_ipc_send(int id, const void *msg64);      /* 0 / -1 */
long u_ipc_recv(int id, void *msg64);            /* 1/0/-1 */
long u_ipc_close(int id);                        /* 0 / -1 */
long u_sandbox(int op, void *arg);               /* op 1=uygula, 2=durum */
long u_seccomp(const struct u_seccomp_insn *prog, u32 len); /* geri donussuz filtre */
long u_seccomp_flags(const struct u_seccomp_insn *prog, u32 len, u32 flags);
long u_seccomp_event_get(u32 listener, struct u_seccomp_event *out);
long u_seccomp_event_reply(u32 id, int action, int value);
long u_seccomp_event_cancel(u32 id);
/* Faz 4.5: gorev basina VFS mount namespace (bind/pivot gorunumu).
 * dst="/" kok mount; src ayni zamanda host yol erisimi icin eklenir. */
#define U_MNT_RO 1u
long u_mountns_add(const char *src, const char *dst, u32 flags);
/* Faz 4.6: namespace + capability ABI (Linux bayrak degerleri). */
#define U_CLONE_NEWNS     0x00020000u
#define U_CLONE_NEWCGROUP 0x02000000u
#define U_CLONE_NEWUTS    0x04000000u
#define U_CLONE_NEWIPC    0x08000000u
#define U_CLONE_NEWUSER   0x10000000u
#define U_CLONE_NEWPID    0x20000000u
#define U_CLONE_NEWNET    0x40000000u
#define U_CAP_SETGID      6u
#define U_CAP_SETUID      7u
#define U_CAP_NET_ADMIN   12u
#define U_CAP_SYS_ADMIN   21u
struct u_caps { u32 eff, perm, inh; };
struct u_ns_info {
    u32 user, mnt, pid, net, ipc, uts, cgroup, vpid;
    u32 cap_eff, cap_perm, cap_inh;
    char host[32];
};
long u_unshare(u32 flags);
long u_capget(struct u_caps *out);
long u_capset(const struct u_caps *in);
long u_uts(int op, char *buf, unsigned long len);
long u_nsget(struct u_ns_info *out);
#define U_GUI_ARG_VA   0x40025000ULL  /* exec komut satiri (kernel argv sayfasi) */
/* M3: baslatici uygulama istemi (0=demo, 1=terminal, 2=i3msg, 3=i3event) */
long u_gui_spawn(int kind);
long u_gui_exec(const char *cmdline);
long u_set_keymap(int layout);
long u_stat_vfs(const char *path, struct stat *st);
long u_sigaction(int sig, unsigned long handler);
long u_sigaction_old(int sig, unsigned long handler, unsigned long *old);
long u_sigaction_full(int sig, unsigned long handler, unsigned long mask,
                      unsigned long flags, unsigned long *oldh,
                      unsigned long *oldmask, unsigned long *oldflags, int do_set);
long u_sigprocmask(int how, const unsigned long *set, unsigned long *old);
long u_sigqueue(long pid, int sig, unsigned long val);
long u_sigpending(unsigned long *set);
long u_sigaltstack(const struct sigaltstack *ss, struct sigaltstack *old);
long u_sigsuspend(const unsigned long *set);
long u_sigwait(const unsigned long *set);
long u_rt_sigqueueinfo(long pid, int sig, const siginfo_t *info);
long u_getcpu(void);
long u_sigreturn(void);
long u_fork(void);
long u_execve(const char *path, char *const argv[], char *const envp[]);
long u_kill(long pid, int sig);
long u_read_fd(int fd, void *buf, unsigned long len);
long u_write_fd(int fd, const void *buf, unsigned long len);
long u_spawn_pty(const char *prog, const char *args, int slave_fd);
long u_spawn_child(const char *prog, const char *args);
long u_spawn_child_fds(const char *prog, const char *args, const int fds[3]);
long u_posix_openpt(int flags);
long u_tcgetattr(int fd, struct termios_min *t);
long u_tcsetattr(int fd, int optional_actions, const struct termios_min *t);
long u_tcflush(int fd, int queue_selector);
long u_grantpt(int fd);
long u_unlockpt(int fd);
long u_ptsname(int fd, char *buf, unsigned long size);
long u_setpgid(long pid, long pgid);
long u_getpgrp(void);
long u_setsid(void);

/* string / bellek / sayi / cikti (31AD) */
unsigned long u_strlen(const char *s);
int u_strcmp(const char *a, const char *b);
int u_memcmp(const void *a, const void *b, unsigned long n);
void *u_memcpy(void *dst, const void *src, unsigned long n);
void *u_memset(void *dst, int c, unsigned long n);
char *u_strcpy(char *dst, const char *src);
int u_utoa(u64 v, char *out, unsigned base);
void u_putc(char c);
void u_puts(const char *s);
void u_print_dec(u64 v);
void u_print_hex(u64 v);

/* ---- libc: string/memory/stdlib/ctype ---- */
void *memcpy(void *d, const void *s, usize n);
void *memmove(void *d, const void *s, usize n);
void *memset(void *d, int c, usize n);
int memcmp(const void *a, const void *b, usize n);
usize strlen(const char *s);
usize strnlen(const char *s, usize n);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, usize n);
char *strcpy(char *d, const char *s);
char *strncpy(char *d, const char *s, usize n);
char *strcat(char *d, const char *s);
char *strncat(char *d, const char *s, usize n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
char *strdup(const char *s);
int atoi(const char *s);
long atol(const char *s);
long strtol(const char *s, char **end, int base);
int abs(int x);
int isdigit(int c);
int isalpha(int c);
int isalnum(int c);
int isspace(int c);
int isupper(int c);
int islower(int c);
int isxdigit(int c);
int toupper(int c);
int tolower(int c);

void *malloc(usize n);
void *calloc(usize nmemb, usize size);
void *realloc(void *p, usize n);
void free(void *p);
void qsort(void *base, usize nmemb, usize size, int (*cmp)(const void *, const void *));
void *bsearch(const void *key, const void *base, usize nmemb, usize size,
              int (*cmp)(const void *, const void *));
int atexit(void (*fn)(void));
void exit(int code) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
char *getenv(const char *name);
long random(void);
void srandom(unsigned long seed);

/* ---- stdio ---- */
typedef struct ufile FILE;
extern FILE *stdin, *stdout, *stderr;
FILE *fopen(const char *path, const char *mode);
int fclose(FILE *f);
usize fread(void *ptr, usize size, usize nmemb, FILE *f);
usize fwrite(const void *ptr, usize size, usize nmemb, FILE *f);
int fgetc(FILE *f);
int getc(FILE *f);
int ungetc(int c, FILE *f);
int fputc(int c, FILE *f);
int putc(int c, FILE *f);
char *fgets(char *s, int size, FILE *f);
int fputs(const char *s, FILE *f);
int fseek(FILE *f, long off, int whence);
long ftell(FILE *f);
void rewind(FILE *f);
int feof(FILE *f);
int ferror(FILE *f);
void clearerr(FILE *f);
int fflush(FILE *f);
int fileno(FILE *f);
int remove(const char *path);
int rename(const char *a, const char *b);
int printf(const char *fmt, ...);
int fprintf(FILE *f, const char *fmt, ...);
int sprintf(char *buf, const char *fmt, ...);
int snprintf(char *buf, usize size, const char *fmt, ...);
int vprintf(const char *fmt, __builtin_va_list ap);
int vfprintf(FILE *f, const char *fmt, __builtin_va_list ap);
int vsnprintf(char *buf, usize size, const char *fmt, __builtin_va_list ap);
int puts(const char *s);
int putchar(int c);
int getchar(void);
void perror(const char *s);

/* ---- unistd / POSIX / socket ---- */
long read(int fd, void *buf, usize len);
long write(int fd, const void *buf, usize len);
int open(const char *path, int flags, ...);
int close(int fd);
long lseek(int fd, long off, int whence);
int pipe(int fds[2]);
int dup(int fd);
int dup2(int oldfd, int newfd);
int socket(int domain, int type, int proto);
int bind(int fd, const struct sockaddr *addr, unsigned long len);
int listen(int fd, int backlog);
int accept(int fd, struct sockaddr *addr, unsigned long *len);
int connect(int fd, const struct sockaddr *addr, unsigned long len);
long send(int fd, const void *buf, usize len, int flags);
long recv(int fd, void *buf, usize len, int flags);
int shutdown(int fd, int how);
int poll(struct pollfd *fds, unsigned long nfds, int timeout);
u16 htons(u16 v);
u16 ntohs(u16 v);
u32 htonl(u32 v);
u32 ntohl(u32 v);
u32 inet_addr(const char *ip);
char *inet_ntoa(struct in_addr a);
unsigned int sleep(unsigned int sec);
int usleep(unsigned int usec);
int stat(const char *path, struct stat *st);
int fstat(int fd, struct stat *st);
int mkdir(const char *path, int mode);
int rmdir(const char *path);
int unlink(const char *path);
int chmod(const char *path, int mode);
int chown(const char *path, int uid, int gid);
int access(const char *path, int mode);
int chdir(const char *path);
char *getcwd(char *buf, usize size);
int truncate(const char *path, off_t len);
long fork(void);
long waitpid(long pid, int *status, int options);
int execve(const char *path, char *const argv[], char *const envp[]);
unsigned long signal(int sig, unsigned long handler);
int sigaction(int sig, const struct sigaction *act, struct sigaction *oldact);
int sigqueue(long pid, int sig, const union sigval value);
int sigpending(sigset_t *set);
int sigaltstack(const struct sigaltstack *ss, struct sigaltstack *old);
int sigsuspend(const sigset_t *set);
int sigwait(const sigset_t *set, int *sig);
int rt_sigqueueinfo(long pid, int sig, const siginfo_t *info);
int raise(int sig);
int sigprocmask(int how, const sigset_t *set, sigset_t *oldset);
int pthread_sigmask(int how, const sigset_t *set, sigset_t *oldset);
int sigemptyset(sigset_t *set);
int sigfillset(sigset_t *set);
int sigaddset(sigset_t *set, int sig);
int sigdelset(sigset_t *set, int sig);
int sigismember(const sigset_t *set, int sig);
int kill(long pid, int sig);
long getpid(void);
long getppid(void);
void _exit(int code) __attribute__((noreturn));

/* ---- pthread (31AV: isbirlikci fiber TCB + mutex + cond + TLS) ---- */
typedef struct upthread *pthread_t;
typedef struct { volatile int lock; void *owner; int count; } pthread_mutex_t;
typedef struct { volatile unsigned seq; } pthread_cond_t;
typedef struct { int detachstate; } pthread_attr_t;

#define PTHREAD_MUTEX_INITIALIZER { 0, NULL, 0 }
#define PTHREAD_COND_INITIALIZER  { 0 }
#define PTHREAD_MUTEX_INITIALIZER_LOCAL { 0, NULL, 0 }
#define PTHREAD_ONCE_INIT 0

int pthread_create(pthread_t *th, const pthread_attr_t *attr,
                   void *(*fn)(void *), void *arg);
int pthread_join(pthread_t th, void **retval);
int pthread_detach(pthread_t th);
void pthread_exit(void *retval) __attribute__((noreturn));
pthread_t pthread_self(void);
int pthread_equal(pthread_t a, pthread_t b);
int pthread_kill(pthread_t th, int sig);
int pthread_yield(void);
int sched_yield(void);
int pthread_mutex_init(pthread_mutex_t *m, const void *attr);
int pthread_mutex_destroy(pthread_mutex_t *m);
int pthread_mutex_lock(pthread_mutex_t *m);
int pthread_mutex_trylock(pthread_mutex_t *m);
int pthread_mutex_unlock(pthread_mutex_t *m);
int pthread_cond_init(pthread_cond_t *c, const void *attr);
int pthread_cond_destroy(pthread_cond_t *c);
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m);
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                           const struct timespec *abstime);
int pthread_cond_signal(pthread_cond_t *c);
int pthread_cond_broadcast(pthread_cond_t *c);
int pthread_once(volatile int *once, void (*init)(void));
int pthread_key_create(unsigned *key, void (*destructor)(void *));
int pthread_key_delete(unsigned key);
int pthread_setspecific(unsigned key, const void *value);
void *pthread_getspecific(unsigned key);
int pthread_attr_init(pthread_attr_t *a);
int pthread_attr_destroy(pthread_attr_t *a);
int pthread_attr_setdetachstate(pthread_attr_t *a, int state);
#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1

#ifdef __cplusplus
}
#endif
#endif
