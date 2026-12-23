#ifndef LIBCHAROS_H
#define LIBCHAROS_H

/* 14A: ortak user kitaplığı — syscall sarmalayıcılar + brk heap + printf.
 * Tüm simgeler lib_ önekli (mevcut programlarla çakışmaz). Sayılar
 * kernel include/core/syscall.h ile aynıdır; #ifndef korumalı. */

typedef unsigned int lib_u32;
typedef int lib_i32;

#ifndef SYS_EXIT
#define SYS_EXIT 0
#define SYS_WRITE 1
#define SYS_READ 2
#define SYS_GETPID 3
#define SYS_YIELD 4
#define SYS_GETTICKS 5
#define SYS_OPEN 10
#define SYS_CLOSE 11
#define SYS_FORK 12
#define SYS_PIPE 13
#define SYS_SIGNAL 14
#define SYS_EXEC 15
#define SYS_NANOSLEEP 16
#define SYS_KILL 17
#define SYS_SIGRETURN 18
#define SYS_WAITPID 19
#define SYS_SEM_INIT 20
#define SYS_SEM_WAIT 21
#define SYS_SEM_POST 22
#define SYS_SEM_DESTROY 23
#define SYS_MMAP 90
#define SYS_MUNMAP 91
#define SYS_NICE 24
#define SYS_CLONE 130
#define SYS_BRK 138
#define SYS_FUTEX 139
#define SYS_GETUID 140
#define SYS_SETUID 141
#define SYS_GETGID 142
#define SYS_SETGID 143
#define SYS_SYSLOG 144
#define SYS_UPTIME 145
#define SYS_CHMOD 146
#define SYS_DUP2 147
#endif

/* 1.2/5.2: yeni syscall numaraları (userprog.c kendi tanımlarını yapsa da
 * burada korumalı olarak bulunur) */
#ifndef SYS_VOPEN
#define SYS_VOPEN   172
#define SYS_VREAD   173
#define SYS_VWRITE  174
#define SYS_VCLOSE  175
#define SYS_VMKDIR  176
#define SYS_VUNLINK 177
#define SYS_VRMDIR  178
#define SYS_VLIST   179
#define SYS_VSTAT   180
#define SYS_VMOUNT  181
#define SYS_VUMOUNT 182
#define SYS_MNTNS_UNSHARE 183
#define SYS_SOCKET  184
#define SYS_BIND    185
#define SYS_LISTEN  186
#define SYS_ACCEPT  187
#define SYS_CONNECT 188
#define SYS_SEND    189
#define SYS_RECV    190
#define SYS_POLL    197
#define SYS_SELECT  198
#define SYS_FCNTL   199
#define SYS_SENDTO  200
#define SYS_RECVFROM 201
#define SYS_SELECT64 202
#endif

/* VFS açma bayrakları (include/fs/vfs_core.h ile aynı) */
#define LIB_O_RDONLY 1
#define LIB_O_WRONLY 2
#define LIB_O_RDWR   3
#define LIB_O_CREAT  4
#define LIB_O_TRUNC  8
#define LIB_O_APPEND 16

/* soket sabitleri (include/net/socket.h ile aynı) */
#define LIB_AF_INET     2
#define LIB_SOCK_STREAM 1
#define LIB_SOCK_DGRAM  2
#define LIB_O_NONBLOCK  0x800
#define LIB_SOCK_EAGAIN (-3)
#define LIB_SOCK_EINPROGRESS (-2)
#define LIB_IP_LOOPBACK 0x7F000001u
#define LIB_POLLIN   0x01
#define LIB_POLLOUT  0x04
#define LIB_POLLHUP  0x08
#define LIB_POLLERR  0x10
#define LIB_POLLNVAL 0x20
struct lib_pollfd { int fd; short events; short revents; };
struct lib_fdset { lib_u32 rmask; lib_u32 wmask; };
struct lib_fdset64 { lib_u32 rlo, rhi, wlo, whi; };
struct lib_sockto_args { lib_u32 len; lib_u32 ip; lib_u32 port; };

struct lib_vstat {
    lib_u32 mode;
    lib_u32 size;
    lib_u32 ino;
    lib_u32 uid;
    lib_u32 gid;
};

lib_u32 lib_syscall(lib_u32 n, lib_u32 a, lib_u32 b, lib_u32 c);
void lib_exit(int status);
lib_u32 lib_write(int fd, const char* buf, lib_u32 len);
lib_u32 lib_read(int fd, char* buf, lib_u32 len);
int lib_getpid(void);

/* brk heap (tek iş parçacıklı v1; thread'ler haricen serileştirir) */
void* lib_malloc(lib_u32 size);
void lib_free(void* p);
void* lib_calloc(lib_u32 n, lib_u32 size);

/* stdio-lite */
int lib_putchar(char c);
int lib_puts(const char* s);
int lib_printf(const char* fmt, ...);

/* mini string */
lib_u32 lib_strlen(const char* s);
int lib_strcmp(const char* a, const char* b);
char* lib_strcpy(char* dst, const char* src);
void* lib_memcpy(void* dst, const void* src, lib_u32 n);
void* lib_memset(void* s, int c, lib_u32 n);

/* 4A: POSIX benzeri libc sarmalayıcıları (libcharos) */
int  lib_open(const char* path, int flags);
int  lib_close(int fd);
int  lib_pipe(int fds[2]);
int  lib_fork(void);
int  lib_waitpid(int pid, int* status, int options);
int  lib_execve(const char* path, const char* args);
int  lib_dup2(int oldfd, int newfd);
int  lib_getuid(void);
int  lib_getgid(void);
int  lib_sleep_ticks(lib_u32 ticks);
lib_u32 lib_brk(lib_u32 addr);
void* lib_mmap(lib_u32 len, int prot, int flags);
int  lib_munmap(void* addr, lib_u32 len);

/* 1.2: VFS syscall sarmalayıcıları */
int  lib_vopen(const char* path, int flags);
int  lib_vread(int fd, void* buf, lib_u32 len);
int  lib_vwrite(int fd, const void* buf, lib_u32 len);
int  lib_vclose(int fd);
int  lib_vmkdir(const char* path, lib_u32 mode);
int  lib_vunlink(const char* path);
int  lib_vrmdir(const char* path);
int  lib_vlist(const char* path, char* out, lib_u32 max);
int  lib_vstat(const char* path, struct lib_vstat* st);
int  lib_vmount(const char* path, int fstype);
int  lib_vumount(const char* path);
int  lib_mntns_unshare(void);

/* 5.2: BSD soket API sarmalayıcıları */
int  lib_socket(int domain, int type, int proto);
int  lib_bind(int fd, lib_u32 port, lib_u32 ip);
int  lib_listen(int fd, int backlog);
int  lib_accept(int fd);
int  lib_connect(int fd, lib_u32 ip, lib_u32 port);
int  lib_send(int fd, const void* buf, lib_u32 len);
int  lib_recv(int fd, void* buf, lib_u32 len);
int  lib_poll(struct lib_pollfd* fds, int nfds, int timeout_ms);
int  lib_select(int nfds, struct lib_fdset* fds, int timeout_ms);
int  lib_select64(int nfds, struct lib_fdset64* fds, int timeout_ms);
int  lib_fcntl(int fd, int cmd, int arg);
int  lib_sendto(int fd, const void* buf, lib_u32 len, lib_u32 ip, lib_u32 port);
int  lib_recvfrom(int fd, void* buf, lib_u32 len, lib_u32* ip, lib_u32* port);
lib_u32 lib_inet_addr(int a, int b, int c, int d);
lib_u32 lib_htons(lib_u32 v);
int  lib_sec_canary_ok(void); /* 3A: kullanıcı stack canary kurulu mu? */

#endif
