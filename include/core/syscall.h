#ifndef CHAROS_CORE_SYSCALL_H
#define CHAROS_CORE_SYSCALL_H

#include <stdint.h>
#include <core/isr.h>

/* Syscall numaraları */
#define SYS_EXIT    0
#define SYS_WRITE   1
#define SYS_READ    2
#define SYS_GETPID  3
#define SYS_YIELD   4
#define SYS_GETTICKS 5
#define SYS_OPEN   10
#define SYS_CLOSE  11
#define SYS_FORK   12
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
#define SYS_BLKREAD 131  /* 13G: sektör oku (lba, userbuf512) */
#define SYS_BLKWRITE 132 /* 13G: sektör yaz (lba, userbuf512) */
#define SYS_DFSAVE 133   /* 13H: diskfs dosyaya yaz (name, buf, len) */
#define SYS_DFLOAD 134   /* 13H: diskfs dosyadan oku (name, buf, len) */
#define SYS_BLKINFO 135  /* 13G: toplam sektör sayısı */
#define SYS_INPUT 136    /* 18A: hub'dan olay al (userbuf6, _) */
#define SYS_FBINFO 137   /* 18B: fb modu al (userbuf12 {w,h,bpp}) */
#define SYS_BRK 138      /* 14A: program break (yeni adres / 0=sorgu) */
#define SYS_FUTEX 139    /* 14D: futex bekle/uyandır (uaddr, op, val) */
#define SYS_GETUID 140   /* 14E: uid al */
#define SYS_SETUID 141   /* 14E: uid ayarla (root her şeye, diğerleri kendine) */
#define SYS_GETGID 142   /* 14E: gid al */
#define SYS_SETGID 143   /* 14E: gid ayarla */
#define SYS_SYSLOG 144   /* 14F: halka tampona yaz/oku (op, buf, len) */
#define SYS_UPTIME 145   /* 14F: saniye (ticks/100) */
#define SYS_CHMOD 146    /* 14E: dosya modu (path, mode) */
#define SYS_DUP2 147    /* 14C: fd yönlendirme (oldfd, newfd) */
#define SYS_TLS_SET 148 /* 15C: TLS tabanı ata (addr) -> önceki değer */
#define SYS_TLS_GET 149 /* 15C: TLS tabanını al */
/* 17 serisi: kalıcı disk FS API'leri (diskfs v2) */
#define SYS_DFMKDIR 150   /* 17A: dizin oluştur (path) */
#define SYS_DFREMOVE 151  /* 17C: dosya/dizin sil (path) */
#define SYS_DFTRUNCATE 152 /* 17D: dosyayı 0'la (path) */
#define SYS_DFSTAT 153    /* 17F: boyut/is_dir (path) -> (is_dir<<31)|size / -1 */
#define SYS_DFLIST 154    /* 17F: alt öğeleri listele (dirpath, buf, max) */
#define SYS_DFCHECK 155   /* 17H: bütünlük denetimi -> 0 ok / -1 bozuk */
#define SYS_LSDIR 156     /* 19J: chfs listeleme (dirpath, buf, max) -> bayt / -1 */
#define SYS_VTSWITCH 157  /* 19K: sanal terminali değştir (1=GUI, 2..4=metin) */
#define SYS_TASKLIST 158  /* 20A: process listesi -> satırlar "pid name state prio uid gid" */
/* 20C: ek gruplar + Linux tarzı capability'ler */
#define SYS_GETGROUPS 159 /* (buf, size) -> yazılan gid bayt/bid / -1 */
#define SYS_SETGROUPS 160 /* (buf, size) -> tamamlandı; root gerekir */
#define SYS_CAPGET 161    /* (pid) -> o anki task capability bitmask */
#define SYS_CAPSET 162    /* (caps) -> ayarla; root serbest, diğerleri kendininkinin alt kümesi */
#define SYS_SB_ALLOW 163  /* 23.5: sandbox'ta nr serbest bırak (nr) -> 0 / -1 */
#define SYS_SB_DENY 164   /* 23.5: sandbox'ta nr engelle (nr) -> 0 / -1 */
#define SYS_SB_ON 165     /* 23.5: sandbox zorlamayı aç (geri dönüşsüz) -> 0 */
#define SYS_DOCNAME 166   /* 29.4: syscall adı (nr, buf, max) -> len / -1 */
#define SYS_DOCDESC 167   /* 29.4: syscall açıklaması (nr, buf, max) -> len / -1 */
#define SYS_AUTH 168      /* 37.3: kimlik doğrulama -> 0 ok / -1 ret */
#define SYS_CAPAUDIT 169  /* 37.7: capability denetim log oku (idx, out_3) -> 0/-1 */
#define SYS_REBOOT 170    /* 30C: yeniden başlat (CAP_SYS_ADMIN) -> dönmez */
#define SYS_SHUTDOWN 171  /* 30C: kapat (CAP_SYS_ADMIN) -> dönmez */
/* 1.2/1.3 VFS syscall arayüzü (vfs_core + chfs/diskfs adaptörleri) */
#define SYS_VOPEN   172   /* (path, flags) -> vfs fd (>=32) / -1 */
#define SYS_VREAD   173   /* (fd, buf, len) -> bayt / -1 */
#define SYS_VWRITE  174   /* (fd, buf, len) -> bayt / -1 */
#define SYS_VCLOSE  175   /* (fd) -> 0 / -1 */
#define SYS_VMKDIR  176   /* (path, mode) -> 0 / -1 */
#define SYS_VUNLINK 177   /* (path) -> 0 / -1 */
#define SYS_VRMDIR  178   /* (path) -> 0 / -1 */
#define SYS_VLIST   179   /* (path, buf, max) -> "ad\n" bayt / -1 */
#define SYS_VSTAT   180   /* (path, out5[5]) -> 0 / -1 */
#define SYS_VMOUNT  181   /* (path, fstype: 0=chfs 1=diskfs) -> 0 / -1 */
#define SYS_VUMOUNT 182   /* (path) -> 0 / -1 */
#define SYS_MNTNS_UNSHARE 183 /* () -> yeni namespace id / -1 */
/* 5.2 soket syscall'ları (fd tablosu üzerinden; FD_SOCKET) */
#define SYS_SOCKET  184   /* (domain, type, proto) -> fd / -1 */
#define SYS_BIND    185   /* (fd, port, ip) -> 0 / -1 */
#define SYS_LISTEN  186   /* (fd, backlog) -> 0 / -1 */
#define SYS_ACCEPT  187   /* (fd) -> yeni fd / -1 */
#define SYS_CONNECT 188   /* (fd, ip, port) -> 0 / -1 */
#define SYS_SEND    189   /* (fd, buf, len) -> bayt / -1 */
#define SYS_RECV    190   /* (fd, buf, len) -> bayt / -1 */
#define SYS_MPROTECT 191  /* (addr, len, prot) -> 0 / -1 (W^X) */
#define SYS_SECCOMP_SET 192 /* (uprog, len) -> 0 / -1 */
#define SYS_SECCOMP_ON  193 /* () -> 0 / -1 (girisdönüşsüz) */
#define SYS_LSM_RULE    195 /* (path, ops, allow) -> 0 / -1 (root) */
#define SYS_LSM_CLEAR   196 /* () -> 0 / -1 (root) */
/* 5.2c: soket poll/select (hazir olay bekleme) */
#define SYS_POLL    197   /* (upfds: 8B {int32 fd; int16 events; int16 revents}, nfds, timeout_ms) */
#define SYS_SELECT  198   /* (u{rmask,wmask}, nfds, timeout_ms) -> hazir fd sayisi */
#define SYS_FCNTL   199   /* 5.2e: (fd, cmd: 0=get 1=set, flags) O_NONBLOCK */
#define SYS_SENDTO  200   /* 5.2f: (fd, ubuf, u{len,ip,port}) UDP sendto */
#define SYS_RECVFROM 201  /* 5.2f: (fd, ubuf, u{len,ip,port}) UDP recvfrom */
#define SYS_SELECT64 202  /* 5.2h: (u{4x32 mask}, nfds<=64, timeout_ms) 64 fd select */
#define SYS_LSM_TASK_RULE 203 /* 3D++: (label, prefix, ops | (allow<<8)) root */
#define SYS_LSM_LABEL 204     /* 3D++: (label) root; görev domain etiketi */
#define SYS_LSM_CONTEXT 205   /* 3D+++: (role, type, _) root; "role:type" etiketi */
#define SYS_SECCOMP_MAP_CREATE 206 /* (kind, max_entries, _) -> map id / -1 */
#define SYS_SECCOMP_MAP_SET    207 /* (id, key, value) -> 0 / -1 */
#define SYS_SECCOMP_MAP_GET    208 /* (id, key, u32 out) -> 0 / -1 */
#define SYS_LSM_TRANS_RULE     209 /* (from_ctx, path_prefix, to_ctx) root; EXEC gecisi */
#define SYS_LSM_TRANS_APPLY    210 /* (path, ops, _) -> 1 uygulandi / 0 yok / -1 */
#define SYS_LSM_MLS_SET        211 /* (level, cats, _) root; gorev MLS seviyesi */
#define SYS_LSM_MLS_PATH       212 /* (prefix, level, cats) root; yol MLS etiketi */
#define SYS_SECCOMP_EVENT_GET  213 /* (uout24, _, _) -> count(0 if uout=0)/1 olay/0 bos/-1 */
/* 1.4: VFS POSIX tarzi ACL (12B giris: tag,id,perm) */
#define SYS_VACL_SET           214 /* (path, entries, count) -> 0 / -1 (owner/root) */
#define SYS_VACL_GET           215 /* (path, out, max_entries) -> count / -1 */
/* 3F+++++: bloklayan seccomp notify/trace supervisor mekanizmasi */
#define SYS_SECCOMP_SUPERVISOR  216 /* (enable) -> 0 / -1 (root) */
#define SYS_SECCOMP_EVENT_WAIT  217 /* (out28) -> 1 olay / -1 (bloklayan) */
#define SYS_SECCOMP_EVENT_REPLY 218 /* (id, action, value) -> 0 / -1 (root) */
#define SYS_SECCOMP_ATTACH      219 /* (tracee_pid, _, _) -> 0 / -1 (per-task listener) */
#define SYS_SECCOMP_EVENT_CANCEL 220 /* (id, _, _) -> 0 / -1 (pending/delivered iptal) */
#define SYS_PTRACE_GETREGS      221 /* (pid, out_regs, _) -> 0 / -1 */
#define SYS_PTRACE_SETREGS      222 /* (pid, in_regs, _) -> 0 / -1 */
#define SYS_PTRACE_PEEKDATA     223 /* (pid, addr, uout4) -> 0 / -1 */
#define SYS_PTRACE_POKEDATA     224 /* (pid, addr, value) -> 0 / -1 */
#define SYS_PTRACE_SINGLESTEP   225 /* (pid, enable, _) -> 0 / -1 */
#define SYS_PTRACE_PEEKUSER     226 /* (pid, offset, uout4) -> 0 / -1; DR0-7 0..31, EFLAGS 32, GPR/ESP/EIP 36..68 */
#define SYS_PTRACE_POKEUSER     227 /* (pid, offset, value) -> 0 / -1; DR0-3/DR6/DR7 + kullanici reg yaz */
/* 1.4c: VFS xattr + default ACL */
#define SYS_VXATTR_SET   228 /* (path, name, u{val,len}) -> 0 / -1 */
#define SYS_VXATTR_GET   229 /* (path, name, u{out,max}) -> len / -1 */
#define SYS_VXATTR_LIST  230 /* (path, out, max) -> NUL ayrik bayt / -1 */
#define SYS_VXATTR_REMOVE 231 /* (path, name, _) -> 0 / -1 */
#define SYS_VACL_DEF_SET 232 /* (path, entries, count) -> 0 / -1 */
#define SYS_VACL_DEF_GET 233 /* (path, out, max) -> count / -1 */
/* 3D+++++: MLS range + SELinux TE + AppArmor profil modu */
#define SYS_LSM_MLS_RANGE_PATH 234 /* (prefix, lo, hi) root */
#define SYS_LSM_MLS_RANGE_SET  235 /* (lo, hi, _) root; gorev MLS range */
#define SYS_LSM_MLS_RANGE_GET  236 /* (out{lo,hi}, _, _) */
#define SYS_LSM_TE_RULE        237 /* (subj_type, obj_type, ops|allow<<8) root */
#define SYS_LSM_PATH_TYPE      238 /* (prefix, obj_type, _) root */
#define SYS_LSM_PROFILE_MODE   239 /* (label, mode 0=enforce 1=complain, _) root */
/* 22.2: capability bitleri process/cap.h'e taşındı (tek doğruluk kaynağı) */
#include <process/cap.h>
#define WNOHANG 1         /* 19G: waitpid bloklanmadan yokla */

void syscall_init(void);
void syscall_handler(struct registers* regs);
struct registers* syscall_get_regs(void);

#endif