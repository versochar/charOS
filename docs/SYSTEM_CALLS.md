# charOS System Call ABI

**Sürüm:** 0.1.1 · **Mimari:** x86 32-bit (protected mode, Ring 3 → Ring 0)

## 1. Çağrı Mekanizması

| Öğe | Değer |
|-----|-------|
| Kesiş | `int $0x80` (trap gate, DPL=3, IDT 0x80) |
| Çağrı numarası | `EAX` |
| Argüman 1 | `EBX` |
| Argüman 2 | `ECX` |
| Argüman 3 | `EDX` |
| Dönüş değeri | `EAX` (hata: `(uint32_t)-1`) |
| Korunan | `EBP`, `ESI`, `EDI`, `ESP` (çerçeve `pusha` ile geri yüklenir) |
| Bozulan | `EAX` (dönüş), `EFLAGS` |

Kullanıcı kütüphanesi (`user/libcharos.h`) sarmalayıcısı:

```c
static inline uint32_t syscall(uint32_t n, uint32_t a, uint32_t b, uint32_t c);
```

Çağrı numaraları `include/core/syscall.h`'de tanımlıdır (tek doğruluk kaynağı).

## 2. Güvenlik Sözleşmesi

- **Kullanıcı tamponları asla doğrudan çekirdek tarafından okunmaz/yazılmaz.**
  `is_user_buf_valid()` her sayfanın mevcut adres uzayında eşlenmiş olduğunu
  doğrular; `copy_from_user()` / `copy_to_user()` 32KB'lık `bounce_buf`
  üzerinden kopyalar.
- Yol/argüman string'leri `copy_user_str()` ile kopyalanır: her bayt erişilmeden
  önce sayfa doğrulanır, `addr < 0x400000` (çekirdek uzayı) reddedilir.
- `sys_open`, `sys_chmod`, `sys_exec`, `sys_lsdir` ham kullanıcı pointer'ı
  filesystem'e **geçirmez**.
- Yetki bitleri (`CAP_*`, `include/process/cap.h`) ve sandbox maskesi
  (`sys_sb_*`) dispatcher'da uygulanır.

## 3. Çağrı Tablosu

| Nr | Ad | Argümanlar | Dönüş | Yetki |
|----|----|-----------|-------|-------|
| 0 | EXIT | status | dönmez | — |
| 1 | WRITE | fd, buf, count | yazılan / -1 | — |
| 2 | READ | fd, buf, count | okunan / -1 | — |
| 3 | GETPID | — | pid | — |
| 4 | YIELD | — | 0 | — |
| 5 | GETTICKS | — | tick (100Hz) | — |
| 10 | OPEN | path, mode | fd / -1 | dosya izni |
| 11 | CLOSE | fd | 0 / -1 | — |
| 12 | FORK | — | çocukta 0, ebeveynde pid | — |
| 13 | PIPE | pipefd[2] | 0 / -1 | — |
| 14 | SIGNAL | sig, handler | 0 / -1 | — |
| 15 | EXEC | path, args | 0 / -1 | dosya `X` |
| 16 | NANOSLEEP | ticks | 0 | — |
| 17 | KILL | pid, sig | 0 / -1 | aynı uid / root |
| 18 | SIGRETURN | — | 0 / -1 | — |
| 19 | WAITPID | pid, status, options | pid / 0 / -1 | ebeveyn |
| 20 | SEM_INIT | value | id / -1 | — |
| 21 | SEM_WAIT | id | 0 / -1 | — |
| 22 | SEM_POST | id | 0 / -1 | — |
| 23 | SEM_DESTROY | id | 0 / -1 | — |
| 24 | NICE | inc | yeni öncelik | — |
| 90 | MMAP | addr, len, prot\|flags<<8 | adres / -1 | `MAP_FIXED` yalnız 48–64MB |
| 91 | MUNMAP | addr, len | 0 / -1 | — |
| 130 | CLONE | entry, stack | tid / -1 | stack kullanıcı sayfası olmalı |
| 131 | BLKREAD | lba, buf | 0 / -1 | — |
| 132 | BLKWRITE | lba, buf | 0 / -1 | `CAP_SYS_RAWIO` |
| 133 | DFSAVE | name, buf, len | yazılan / -1 | — |
| 134 | DFLOAD | name, buf, len | okunan / -1 | — |
| 135 | BLKINFO | — | sektör sayısı | — |
| 136 | INPUT | buf (6B) | 1 olay / 0 | — |
| 137 | FBINFO | buf (12B) | 1 / 0 | — |
| 138 | BRK | yeni sınır (0=sorgu) | güncel sınır | 80–96MB |
| 139 | FUTEX | uaddr, op, val | 0 / -1 | — |
| 140 | GETUID | — | uid | — |
| 141 | SETUID | uid | yeni uid / -1 | `CAP_SETUID` |
| 142 | GETGID | — | gid | — |
| 143 | SETGID | gid | yeni gid / -1 | `CAP_SETGID` |
| 144 | SYSLOG | op, buf, len | bayt / -1 | — |
| 145 | UPTIME | — | saniye | — |
| 146 | CHMOD | path, mode | 0 / -1 | sahip / root / `CAP_FOWNER` |
| 147 | DUP2 | oldfd, newfd | newfd / -1 | — |
| 148 | TLS_SET | addr | önceki taban | — |
| 149 | TLS_GET | — | taban | — |
| 150 | DFMKDIR | path | 0 / -1 | — |
| 151 | DFREMOVE | path | 0 / -1 | — |
| 152 | DFTRUNCATE | path | 0 / -1 | — |
| 153 | DFSTAT | path | `(is_dir<<31)\|size` / -1 | — |
| 154 | DFLIST | path, buf, max | bayt / -1 | — |
| 155 | DFCHECK | — | 0 tutarlı / -1 | — |
| 156 | LSDIR | path, buf, max | bayt / -1 | — |
| 157 | VTSWITCH | vt (1 GUI, 2–4 metin) | 0 / -1 | — |
| 158 | TASKLIST | buf, max | bayt / -1 | — |
| 159 | GETGROUPS | buf, size | bayt | — |
| 160 | SETGROUPS | buf, size | 0 / -1 | `CAP_SETGID` |
| 161 | CAPGET | pid (0=ben) | maske / -1 | — |
| 162 | CAPSET | maske | yeni maske / -1 | root serbest, diğerleri daraltma |
| 163 | SB_ALLOW | nr | 0 / -1 | — |
| 164 | SB_DENY | nr | 0 / -1 | — |
| 165 | SB_ON | — | 0 | — |
| 166 | DOCNAME | nr, buf, max | len / -1 | — |
| 167 | DOCDESC | nr, buf, max | len / -1 | — |
| 168 | AUTH | token | 0 ok / -1 | — |
| 169 | CAPAUDIT | idx | 0/1 / -1 | — |
| 170 | REBOOT | — | dönmez / -1 | `CAP_SYS_ADMIN` |
| 171 | SHUTDOWN | — | dönmez / -1 | `CAP_SYS_ADMIN` |
| 172 | VOPEN | path, flags | vfs fd (>=32) / -1 | LSM file_open + VFS izin |
| 173 | VREAD | fd, buf, len | bayt / -1 | VFS inode ops read |
| 174 | VWRITE | fd, buf, len | bayt / -1 | VFS inode ops write |
| 175 | VCLOSE | fd | 0 / -1 | VFS ref bırak |
| 176 | VMKDIR | path, mode | 0 / -1 | VFS parent izin |
| 177 | VUNLINK | path | 0 / -1 | VFS parent izin |
| 178 | VRMDIR | path | 0 / -1 | VFS parent izin |
| 179 | VLIST | path, buf, max | "ad\n" bayt / -1 | VFS readdir |
| 180 | VSTAT | path, out[5] | 0 / -1 | mode,size,ino,uid,gid |
| 181 | VMOUNT | path, fstype | 0 / -1 | 0=chfs 1=diskfs sb |
| 182 | VUMOUNT | path | 0 / -1 | etkin namespace |
| 183 | MNTNS_UNSHARE | — | ns id / -1 | görev namespace klonu |
| 184 | SOCKET | domain, type, proto | fd / -1 | AF_INET, SOCK_STREAM |
| 185 | BIND | fd, port, ip | 0 / -1 | ip=0 INADDR_ANY |
| 186 | LISTEN | fd, backlog | 0 / -1 | max 4 kuyruk |
| 187 | ACCEPT | fd | yeni fd / -1 | bloklamaz; bekleyen yoksa -1 |
| 188 | CONNECT | fd, ip, port | 0 / -1 | 127.0.0.1 loopback veya tcp pcb |
| 189 | SEND | fd, buf, len | bayt / -1 | loopback / tcp_send_data |
| 190 | RECV | fd, buf, len | bayt / 0 / -1 | loopback / tcp_recv_data |
| 191 | MPROTECT | addr, len, prot | 0 / -1 | W^X: PROT_WRITE|PROT_EXEC reddedilir; VMA böl + PTE izin güncelle |
| 192 | SECCOMP_SET | uprog, len | 0 / -1 | BPF-benzeri 8B talimat dizisi; etkinse tekrar yüklenemez |
| 193 | SECCOMP_ON | — | 0 / -1 | filtreyi geri dönüşsüz etkinleştir |
| 195 | LSM_RULE | path, ops, allow | 0 / -1 | root; en uzun önek + işlem maskesi |
| 196 | LSM_CLEAR | — | 0 / -1 | root; tüm LSM kurallarını temizle |
| 197 | POLL | upfds, nfds, timeout_ms | hazır fd sayısı / 0 / -1 | `pollfd[16]` (`int fd; short events; short revents`); soket + pipe + dosya/konsol/pseudo (5.2g); timeout ms |
| 198 | SELECT | u{rmask,wmask}, nfds, timeout_ms | hazır fd sayısı / 0 / -1 | 32-bit r/w bitmaskeleri (nfds≤16), aynı timeout/yield davranışı; sinyalde -1 (EINTR) |
| 199 | FCNTL | fd, cmd, flags | değer / 0 / -1 | 5.2e: cmd 0=get, 1=set; `O_NONBLOCK=0x800`; yalnız soket fd |
| 200 | SENDTO | fd, ubuf, u{len,ip,port} | bayt / -1 | 5.2f: UDP datagram gönder; kullanıcı struct 12B |
| 201 | RECVFROM | fd, ubuf, u{len,ip,port} | bayt / 0 / -3 / -1 | 5.2f: UDP datagram al + kaynak ip/port geri yaz; nonblock EAGAIN=-3 |
| 202 | SELECT64 | u{rlo,rhi,wlo,whi}, nfds, timeout_ms | hazır fd sayısı / 0 / -1 | 5.2h: 0..63 fd (VFS fd >=32 dahil) 4×32 bitmask select; timeout/EINTR aynı |
| 203 | LSM_TASK_RULE | label, prefix, ops \| (allow<<8) | 0 / -1 | 3D++: root; görev-domeni etiketli kural |
| 204 | LSM_LABEL | label | 0 / -1 | 3D++: root; mevcut görevin LSM domain etiketi (fork miras) |
| 205 | LSM_CONTEXT | role, type, — | 0 / -1 | 3D+++: root; "role:type" LSM bağlamı (jokerli rol/tip kurallarıyla) |
| 206 | SECCOMP_MAP_CREATE | kind, max_entries | id / -1 | 3F+++: seccomp stateful map (0=array,1=hash, max 16, 8 map) |
| 207 | SECCOMP_MAP_SET | id, key, value | 0 / -1 | 3F+++: map anahtarına değer yaz |
| 208 | SECCOMP_MAP_GET | id, key, u32* out | 0 / -1 | 3F+++: map anahtarını oku |
| 209 | LSM_TRANS_RULE | from, prefix, to | 0 / -1 | 3D++++: root; EXEC rol/tip geçiş kuralı |
| 210 | LSM_TRANS_APPLY | path, ops, — | 1/0/-1 | 3D++++: geçişi uygula (task etiketi güncellenir) |
| 211 | LSM_MLS_SET | level, cats, — | 0 / -1 | 3D++++: root; görev MLS seviyesi (0..15) + 16-bit kategori |
| 212 | LSM_MLS_PATH | prefix, level, cats | 0 / -1 | 3D++++: root; yol MLS etiketi |
| 213 | SECCOMP_EVENT_GET | uout24, —, — | count/1/0/-1 | 3F++++: notify/trace FIFO oku (uout=0 sayı) |
| 214 | VACL_SET | path, entries12, count | 0 / -1 | 1.4/1.4b: VFS POSIX ACL ata/temizle (owner/root + LSM write); diskfs'te kalıcı `acl_lba` zinciri + journal op=4; chFS RAM-only |
| 215 | VACL_GET | path, out12, max_entries | count / -1 | 1.4/1.4b: VFS POSIX ACL oku (read/owner/root); diskfs lookup'ta diskten yüklenir; max_entries küçükse -1 |
| 216 | SECCOMP_SUPERVISOR | enable | 0 / -1 | 3F+++++: root; bloklayan notify/trace supervisor modunu aç/kapat |
| 217 | SECCOMP_EVENT_WAIT | out28 | 1 / -1 | 3F+++++: supervisor bekleyen olayı alır (bloklayan); struct {id,kind,nr,args[3],pid} |
| 218 | SECCOMP_EVENT_REPLY | id, action, value | 0 / -1 | 3F+++++: root; ALLOW=0, ERRNO=1 (-value), RETVAL=2 (value); tracee uyandırılır |
| 219 | SECCOMP_ATTACH | tracee_pid | 0 / -1 | 3F+++++: root; hedef görevin per-task supervisor listener'ı current pid olur |
| 220 | SECCOMP_EVENT_CANCEL | id | 0 / -1 | 3F+++++: pending/delivered olayı iptal; tracee -EINTR (-4) alır |
| 221 | PTRACE_GETREGS | pid, out64 | 0 / -1 | 3F+++++: bloklu tracee user register çerçevesi (64B struct registers) |
| 222 | PTRACE_SETREGS | pid, in64 | 0 / -1 | 3F+++++: GPR/eip/eflags yaz; cs/ss/ds/int_no/err_code korunur |
| 223 | PTRACE_PEEKDATA | pid, addr, uout4 | 0 / -1 | 3F+++++: bloklu tracee CR3'ünde 4B hizalı okuma |
| 224 | PTRACE_POKEDATA | pid, addr, value | 0 / -1 | 3F+++++: 4B yazma; CoW/RO sayfada CoW kırma |
| 225 | PTRACE_SINGLESTEP | pid, enable | 0 / -1 | 3F+++++: EFLAGS.TF set/clear; #DB -> kind=1 nr=0xFFFFFFFE trace olayı |
| 226 | PTRACE_PEEKUSER | pid, offset, uout4 | 0 / -1 | 3F++++++: bloklu tracee kullanıcı alanından 4B oku (hizasiz/sınır dışı offset -1) |
| 227 | PTRACE_POKEUSER | pid, offset, value | 0 / -1 | 3F++++++: kullanıcı alanına 4B yaz; DR0-3/DR6/DR7 + GPR/EFLAGS/ESP/EIP; DR7 bit8/bit10 rezerve reddi, geçerli DR7 tracee dönüşünde donanıma yüklenir |

**PTRACE_PEEKUSER/POKEUSER kullanıcı alanı (32-bit, 4B):** `0..31` = DR0..DR7
(`0,4,8,12,16,20,24,28`; DR4/DR5 yalnız saklama, donanıma yüklenmez), `32` =
EFLAGS, `36` = EAX, `40` = EBX, `44` = ECX, `48` = EDX, `52` = ESI, `56` = EDI,
`60` = EBP, `64` = ESP (`useresp`), `68` = EIP. Toplam alan 72 bayttır; 4B
hizalı olmayan veya `>= 72` offsetler `-1` döner. POKEUSER ile DR7'ye yazılan
L0..L3/G0..G3 etkin bitleri (alt 8 bit) tracee kullanıcıya dönerken DR0-3/DR7
olarak CPU'ya yüklenir; `#DB` DR6 B0..B3 ile yakalanınca DR7/DR6 temizlenir,
EIP ilerletilmez ve `kind=1, nr=SECCOMP_EVENT_DRBREAK (0xFFFFFFFD)` olayı
`args[0]=eip, args[1]=dr6, args[2]=eşleşen DR adresi` ile supervisor'a iletilir.

## 4. ABI Kararlılığı

- `kernel/core/doc.c` her syscall için ad/açıklama tutar.
- `kernel/core/abi.c` kritik numaraları **mühürler** (`abi_frozen_check()`);
  mühür ihlal edilirse [30] aşaması FAIL verir.
- `syscall_abi_check()` kayıtlı ama belgesiz syscall sayısını döndürür (0 olmalı).
- Yeni syscall eklerken: `syscall.h` sabiti → dispatcher kaydı → `doc.c` girdisi
  (nr sıralı) → gerekirse host testi.

## 5. Kesinti (EINTR) Semantiği

Bloklayan syscall'lar teslim edilen bir sinyalle kesilebilir ve `-1` döner
(bu OS'ta `errno` yoktur; `-1` hata/kesinti işaretidir):

| Syscall | Kesilebilir | Not |
|---------|-------------|-----|
| `WAITPID` (19) | evet | ölü çocuk varsa önce biçilir; yoksa `-1` |
| `READ`/`WRITE` (boru) | evet | veri boruda **kalır** (kayıp yok); kısmi yazım varsa o döner |
| `SEM_WAIT` (21) | evet | bekleme kuyruğundan kendini çıkarır (kuyruk şişmez) |
| `FUTEX` wait (139) | evet | slot serbest bırakılır |
| `NANOSLEEP` (16) | evet | uykuyu erken keser |

Kural: **uyumadan ÖNCE** pending sinyal varsa hiç bloklanmaz. `signal_send`
zaten çalıştıysa görevi bir daha uyandırmaz; bu yüzden kontrol bloğa girişte
yapılır. Uyanma sonrası da kontrol edilir (uyanma sinyalle olduysa).

Teslim, syscall çıkışında `signal_deliver_regs()` ile trap çerçevesine yapılır:
kullanıcı `-1` görür, sonra handler koşar, `sigreturn` orijinal bağlamı geri
yükler.

## 6. Bilinen Sınırlar

- `sigreturn` (18) etkin değildir; sinyal teslimi trap çerçevesini yamalamıyor
  (bkz. `docs/KNOWN_ISSUES.md` KI-016).
- Syscall başına en fazla 3 argüman; daha fazlası struct/bellek üzerinden taşınır.
- Tampon kopyaları 32KB ile sınırlıdır (`BOUNCE_SIZE`).

> Not (3H/5.2d/5.2e): Soket fd'leri görev ölümünde `fs_close`/`fs_close_table` ile otomatik kapanır; fork soket fd'lerini `sock_ref` ile paylaşır. 197/198/199 bu sürümde etkin. `SOCK_DGRAM` (type=2) UDP sunar: `bind`+`connect` (hedef IP/port)+`send`/`recv`/`poll` veya `SENDTO`/`RECVFROM` (kaynak adres raporu); nonblocking `recv` boşsa `-3`, nonblocking TCP `connect` devam ediyorsa `-2` döner; blocking mod varsayılan olarak bekler; `poll`/`select` sinyalde `-1` (EINTR).

> 64-bit erken çekirdek (31K/31L/31M): kendi syscall tablosu (SYSCALL/SYSRETQ) — 0 exit, 1 write(serial), 2 getpid(0x64), 3 getticks(ms), 4 sleep_ms(ms), 5 yield, 6 getuid(0), 7 getgid(0), 8 read(serial nonblock), 9 blk_info, 10 blk_read(lba,up,count), 11 blk_write(lba,up,count), 12 net_mac(up), 13 net_tx(up,len), 14 brk(addr), 15 mmap(len), 16 munmap(addr,len), 17 getrandom(up,len), 18 fs_write(name,data,len), 19 fs_read(name,buf,max), 20 fs_unlink(name), 21 fs_stat(name,out[5]=len/mode/type/owner/group), 22 fs_mkdir(path), 23 fs_list(dir,buf,max), 24 setuid(uid), 25 setgid(gid), 26 fs_chmod(name,perms), 27 fs_rename(old,new), 28 fs_chown(name,uid,gid), 29 fs_rmdir(path), 30 waitpid(pid,status_ptr,options), 31 kill(pid,sig) (31AB/31AL/31AN; 32 giriş, 0..31; 31AN kill sleeping/blocked gorevi -EINTR ile uyandirir; 31AL waitpid bloklayan ebeveyn/çocuk bekleme, cocuk exit -> zombie + durum yazımı; C64FS002 ağaç FS, 32 giriş, owner/group/mode erişim denetimi). PIC+PIT IRQ0 100Hz kesinti tabanlı zamanlayıcı + ATA PIO primary master blok sürücüsü + PCI e1000 ağ sürücüsü + kullanıcı bellek yönetimi kullanır.


### 1.4c / 3D+++++ yeni syscall'lari (228-239)
| Nr | Ad | Argumanlar | Donus | Aciklama |
|----|----|------------|-------|----------|
| 228 | VXATTR_SET | path, name, u{val,len} | 0/-1 | VFS xattr ata (owner/root); ACL xattr'lari ACL'e yonlenir |
| 229 | VXATTR_GET | path, name, u{out,max} | len/-1 | VFS xattr oku (out=0 ise uzunluk) |
| 230 | VXATTR_LIST | path, out, max | bayt/-1 | NUL ayrik xattr isim listesi |
| 231 | VXATTR_REMOVE | path, name, - | 0/-1 | xattr sil |
| 232 | VACL_DEF_SET | path, entries12, count | 0/-1 | dizin varsayilan ACL ata/temizle |
| 233 | VACL_DEF_GET | path, out, max | count/-1 | varsayilan ACL oku |
| 234 | LSM_MLS_RANGE_PATH | prefix, lo, hi | 0/-1 | yol MLS range etiketi (root) |
| 235 | LSM_MLS_RANGE_SET | lo, hi, - | 0/-1 | gorev MLS range ayarla (root) |
| 236 | LSM_MLS_RANGE_GET | out{lo,hi}, -, - | 0/-1 | gorev MLS range oku |
| 237 | LSM_TE_RULE | subj_type, obj_type, ops|allow<<8 | 0/-1 | SELinux TE kurali (root) |
| 238 | LSM_PATH_TYPE | prefix, obj_type, - | 0/-1 | yol nesne tip etiketi (root) |
| 239 | LSM_PROFILE_MODE | label, mode, - | 0/-1 | AppArmor profil modu 0=enforce 1=complain (root) |

`lo = LSM_MLS_PACK_LO(low_level, high_level, low_cats)`, `hi = LSM_MLS_PACK_HI(high_cats)`.
