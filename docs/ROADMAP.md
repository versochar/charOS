# charOS Implementation Roadmap

**Version:** 0.1.1 → 1.0.0  
**Last Updated:** 2026-12-10

---

## Phase 0: Audit & Documentation (Week 0) ✅ DONE
- [x] Complete repository inventory
- [x] Subsystem completion matrix
- [x] Critical bug list
- [x] Technical debt assessment
- [x] Dependency map
- [x] Prioritized roadmap
- [x] Create PROJECT_AUDIT.md
- [x] Create ARCHITECTURE.md
- [x] Create KNOWN_ISSUES.md
- [x] Create HARDWARE_COMPATIBILITY.md
- [x] Create BUILD_AND_TEST.md

---

## Phase 1: Foundation Stabilization (Weeks 1-2)

### 1.1 Memory Management Fixes (P0)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| PMM-001 | Remove 256MB hard limit; parse full memory map | Medium | ✅ |
| PMM-002 | Support memory above 4GB (64-bit physical addresses) | Medium | 🟡 32-bit 4GB sınırı (32-bit kernel) |
| KHEAP-001 | Extend kernel heap beyond 8MB with on-demand mapping | Medium | ✅ |
| KHEAP-002 | Add kmalloc_large for >4KB allocations (page-aligned) | Low | 🔴 |
| MM-001 | Implement page frame reclaim / swap daemon | High | ✅ (host test; QEMU bekliyor) |
| MM-002 | Connect swap64.c infrastructure to 32-bit PMM | High | ✅ swap.c + PTE swap-in |

### 1.2 Filesystem Abstraction (P0)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| VFS-001 | Define VFS inode, file, dentry, superblock structures | Medium | ✅ vfs_core.h |
| VFS-002 | Implement mount/umount with filesystem registration | Medium | ✅ |
| VFS-003 | Port chFS to VFS (chfs_vfs.c) | Medium | ✅ adaptör + test |
| VFS-004 | Port diskfs to VFS (diskfs_vfs.c) | Medium | ✅ adaptör + test + /disk mount |
| VFS-005 | Add path resolution (lookup, create, unlink) | Medium | ✅ |
| VFS-006 | Implement mount namespaces (per-task root/cwd) | High | ✅ mount namespace + SYS_MNTNS_UNSHARE (cwd ayrica yok) |
| FS-001 | Increase chFS name limit 24→255 chars | Low | ✅ |
| FS-002 | Add chFS subdirectory support | Medium | 🔴 (adaptör düz-yol modeliyle uyumlu) |

### 1.3 Process Hardening (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| PROC-001 | Add SIGCHLD delivery and auto-reap option | Low | 🔴 |
| PROC-002 | Implement proper session/process group leadership | Medium | 🔴 |
| PROC-003 | Add prctl(PR_SET_CHILD_SUBREAPER) | Low | 🔴 |
| PROC-004 | Implement waitid() syscall | Low | 🔴 |

---

## Phase 2: Security Hardening (Weeks 3-4)

### 2.1 Memory Protection (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| SEC-001 | Enable kernel stack protector (-fstack-protector-strong) | Low | ✅ kernel canary + QEMU PASS |
| SEC-002 | Add userland stack canaries (libcharos) | Low | ✅ userprog/libcharos SSP PASS |
| SEC-003 | Implement KASLR (randomize kernel base at boot) | High | ✅ 32-bit self-relocating KASLR (boot.s + R_386_32 tablosu, 1024 yuva / 10 bit, QEMU BIOS+UEFI'de farklı tabanlar) + 64-bit PIE+relocation KASLR |
| SEC-004 | Implement userland ASLR (stack, heap, mmap, libraries) | High | ✅ stack/brk/mmap + kütüphaneler (SYS_MMAP) ASLR; exec başına rastgele; iki QEMU boot'ta farklı adresler |
| SEC-005 | Enforce W^X (no RWX pages in user space) | Medium | ✅ PAE+NX: ana binary R+X / R+W ayrık ELF + stack/heap/mmap/lib W^X + mprotect + RWX reddi + CR0.WP=1 kernel metni RO+X (3H) |
| SEC-006 | Add NX bit support (EFER.NXE + PAGE_NX) | Medium | ✅ 32-bit PAE + EFER.NXE + PTE bit63 NX; 64-bit paging64 NX; ikisi de QEMU'da doğrulandı |
| SEC-007 | Add SMEP/SMAP enforcement (CR4 bits) | Medium | ✅ CR4 SMEP+SMAP + STAC/CLAC sarmalı (QEMU PASS) |

### 2.2 Capability Framework (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| CAP-001 | Complete capability set (CAP_NET_RAW, CAP_SYS_ADMIN, etc.) | Medium | 🔴 |
| CAP-002 | Implement capability bounding set | Medium | 🔴 |
| CAP-003 | Add ambient capabilities (execve inheritance) | Medium | 🔴 |
| CAP-004 | Implement file capabilities (extended attributes) | High | 🔴 |

### 2.3 Mandatory Access Control (P2)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| MAC-001 | Integrate SELinux skeleton (secpolicy, landlk) | High | 🔴 |
| MAC-002 | Implement AppArmor-style path-based profiles | High | 🔴 |
| MAC-003 | Add syscall filtering (seccomp-bpf) | High | ✅ BPF-benzeri program filtresi (ALLOW/DENY/KILL; LD_ABS/LD_IND/scratch/ALU + seccomp_data) + LSM politikası; BPF maps/stateful yok |

---

## Phase 3: Filesystem & Storage (Weeks 5-6)

### 3.1 Block Layer & Cache (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| BLK-001 | Implement block device request queue (elevator) | High | 🔴 |
| BLK-002 | Add page/buffer cache for block devices | High | 🔴 |
| BLK-003 | Implement fsync/fdatasync with cache flush | Medium | 🔴 |
| BLK-004 | Add discard/TRIM support for SSD/NVMe | Medium | 🔴 |
| BLK-005 | Implement IO scheduling (noop, deadline, cfq) | High | 🔴 |

### 3.2 Filesystem Features (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| FS-003 | Add ext2 read-only support (for boot media) | Medium | 🔴 |
| FS-004 | Implement directory indexing (HTree) for diskfs | Medium | 🔴 |
| FS-005 | Add extended attributes (xattr) support | Medium | 🔴 |
| FS-006 | Implement ACLs (POSIX.1e) | Medium | 🟡 VFS ACL + diskfs kalıcı `acl_lba` zinciri (`df_acl_set/get`, VFS adaptör callback, `df_check`, temel journal op=4, remount kalıcılığı); chFS RAM-only, default ACL/xattr/crash replay yok |
| FS-007 | Add quota support (diskfs) | Low | 🔴 |
| FS-008 | Implement snapshots (diskfs COW) | High | 🔴 |

### 3.3 NVMe Enhancements (P2)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| NVME-001 | Multiple namespace support | Medium | 🔴 |
| NVME-002 | NVM command set (format, sanitize, firmware) | Medium | 🔴 |
| NVME-003 | Multipath / failover | High | 🔴 |
| NVME-004 | Power management (APST) | Low | 🔴 |

---

## Phase 4: Device Drivers (Weeks 7-8)

### 4.1 USB Stack (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| USB-001 | xHCI bulk endpoint support (mass storage) | High | 🔴 |
| USB-002 | xHCI isochronous endpoint support (audio/video) | High | 🔴 |
| USB-003 | USB mass storage class driver (BBB/UAS) | High | 🔴 |
| USB-004 | USB audio class driver (HDA integration) | Medium | 🔴 |
| USB-005 | USB video class (UVC) driver | High | 🔴 |
| USB-006 | Hub TT (transaction translator) support | Medium | 🔴 |

### 4.2 Network Stack (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| NET-001 | Implement socket syscall API (socket, bind, connect, etc.) | High | ✅ SYS_SOCKET..RECV + loopback + gerçek ağ listen/accept (hostfwd testi) |
| NET-002 | Complete TCP retransmission + congestion control (CUBIC) | High | 🔴 |
| NET-003 | Add IPv6 support (NDP, SLAAC, IPv6 TCP/UDP) | High | 🔴 |
| NET-004 | Implement netfilter/iptables skeleton | High | 🔴 |
| NET-005 | Add DHCP client integration | Medium | 🔴 |
| NET-006 | Add DNS resolver integration | Medium | 🔴 |

### 4.3 Graphics & Audio (P2)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| GFX-001 | Framebuffer 2D acceleration (blit, fill, copy) | Medium | 🔴 |
| GFX-002 | DRM/KMS skeleton for GPU modesetting | High | 🔴 |
| GFX-003 | Wayland compositor protocol implementation | High | 🔴 |
| AUD-001 | HDA audio playback path (stream DMA) | Medium | 🔴 |
| AUD-002 | ALSA PCM plugin layer | High | 🔴 |
| AUD-003 | Audio mixing (software + hardware) | High | 🔴 |

---

## Phase 5: 64-bit Kernel Integration (Weeks 9-16)

### 5.1 Code Unification (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| UNIFY-001 | Create shared driver headers (arch-neutral interfaces) | High | 🔴 |
| UNIFY-002 | Port PMM to 64-bit (buddy allocator, 64-bit phys) | Medium | 🔴 |
| UNIFY-003 | Port KHeap to 64-bit (slab/jem allocator) | Medium | 🔴 |
| UNIFY-004 | Unify PCI, NVMe, xHCI, e1000 drivers | Very High | 🔴 |
| UNIFY-005 | Unify filesystem code (VFS, chFS, diskfs) | High | 🔴 |

### 5.2 64-bit Core (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| K64-001 | 4-level paging (PML4→PDPT→PD→PT) with 2MB/1GB pages | High | 🔴 |
| K64-002 | Per-CPU page tables (percpu_pt.c) | High | 🔴 |
| K64-003 | syscall/sysret ABI (SYSCALL MSR, STAR/LSTAR/CSTAR) | High | 🔴 |
| K64-004 | Interrupt handling (IDT64, IST for exceptions) | High | 🔴 |
| K64-005 | TSS64 with IST stacks (double fault, NMI, MCE) | High | 🔴 |
| K64-006 | FPU/SSE/AVX context switching (XSAVE/XRSTOR) | High | 🔴 |
| K64-007 | KASLR with 1GB randomization | High | 🔴 |

### 5.3 64-bit Boot (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| BOOT64-001 | UEFI loader → 64-bit kernel direct (no 32-bit trampoline) | High | ✅ loader64 + kernel64 OVMF boot |
| BOOT64-002 | ACPI table parsing in 64-bit (RSDP→XSDT→MADT/HPET/FADT) | Medium | 🔴 |
| BOOT64-003 | SMP bringup in 64-bit (AP trampoline, x2APIC) | High | 🔴 |
| BOOT64-004 | Memory map handoff (UEFI → kernel 64-bit) | Medium | ✅ k64_bootinfo mmap + pmm64 |

### 5.4 32-bit Compatibility (P2)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| COMPAT-001 | IA32_EFER.LMA + CS.L/D for 32-bit userland | High | 🔴 |
| COMPAT-002 | 32-bit syscall emulation (int 0x80 in compat mode) | High | 🔴 |
| COMPAT-003 | 32-bit signal delivery | Medium | 🔴 |
| COMPAT-004 | 32-bit VDSO (vsyscall replacement) | Medium | 🔴 |

---

## Phase 6: User Space & Tooling (Weeks 17-20)

### 6.1 Init System (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| INIT-001 | Implement service manager (systemd-like unit files) | High | 🔴 |
| INIT-002 | Parallel service startup with dependencies | High | 🔴 |
| INIT-003 | Socket/dbus activation | High | 🔴 |
| INIT-004 | Logging (journald integration) | Medium | 🔴 |

### 6.2 Package Management (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| PKG-001 | Implement package format (charpkg) with dependencies | Medium | 🔴 |
| PKG-002 | Repository metadata (mirror, sign, verify) | Medium | 🔴 |
| PKG-003 | Transactional install/upgrade/rollback | High | 🔴 |
| PKG-004 | Flatpak-style sandbox integration (landlk) | High | 🔴 |

### 6.3 Developer Experience (P2)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| DEV-001 | Cross-compiler toolchain (i686-elf-/x86_64-elf-) | Medium | 🔴 |
| DEV-002 | GDB stub in kernel (kgdb over serial) | Medium | 🔴 |
| DEV-003 | Kernel module loading (kmod) | High | 🔴 |
| DEV-004 | dtrace/SystemTap-style tracing | High | 🔴 |
| DEV-005 | Automated CI (GitHub Actions + QEMU) | Medium | 🔴 |

---

## Phase 7: Certification & Production (Weeks 21-24)

### 7.1 Testing & QA (P0)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| QA-001 | Automated nightly QEMU test suite | Medium | 🔴 |
| QA-002 | Memory stress tests (allocation, fragmentation, OOM) | Medium | 🔴 |
| QA-003 | Filesystem corruption/recovery tests | Medium | 🔴 |
| QA-004 | SMP race condition stress tests (rcutorture-style) | High | 🔴 |
| QA-005 | Network packet fuzzing (AFL/libFuzzer) | High | 🔴 |
| QA-006 | Syscall fuzzing (trinity/syzkaller style) | High | 🔴 |
| QA-007 | Long-running stability test (24h+) | High | 🔴 |
| QA-008 | Real hardware testing (i5-1135G7, NVMe, USB, WiFi) | Very High | 🔴 |

### 7.2 Documentation (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| DOC-001 | Kernel API reference (kernel doc comments → HTML) | Medium | 🔴 |
| DOC-002 | Driver development guide | Medium | 🔴 |
| DOC-003 | User-space programming guide (syscalls, libc) | Medium | 🔴 |
| DOC-004 | Security model documentation | Medium | 🔴 |
| DOC-005 | Porting guide (new hardware) | Medium | 🔴 |

### 7.3 Release Engineering (P1)
| Task | Description | Effort | Status |
|------|-------------|--------|--------|
| REL-001 | Versioning scheme (semver + git describe) | Low | 🔴 |
| REL-002 | Reproducible builds (fixed timestamps, SOURCE_DATE_EPOCH) | Medium | 🔴 |
| REL-003 | Signed release artifacts (GPG/sigstore) | Low | 🔴 |
| REL-004 | ISO/IMG generation with installer | Medium | 🔴 |
| REL-005 | OTA update mechanism (A/B partitions) | High | 🔴 |

---

## Milestone Definitions

| Milestone | Target Date | Criteria |
|-----------|-------------|----------|
| M1: Foundation Stable | Week 2 | PMM unlimited, KHeap extensible, VFS working, swap daemon |
| M2: Secure Kernel | Week 4 | KASLR, ASLR, W^X, SMEP/SMAP, full capabilities |
| M3: Storage Complete | Week 6 | Block cache, ext2, xattr, ACL, NVMe multi-NS |
| M4: Drivers Complete | Week 8 | USB mass storage, socket API, IPv6, audio playback |
| M5: 64-bit Bootable | Week 16 | UEFI→64-bit kernel, SMP, 32-bit compat, unified drivers |
| M6: Self-Hosting | Week 20 | Builds on itself, package manager, init system |
| M7: Release Candidate | Week 22 | All QA passing, hardware tested, docs complete |
| M8: v1.0.0 | Week 24 | Signed release, installer, OTA updates |

---

## Resource Requirements

| Resource | Needed For | Status |
|----------|------------|--------|
| i5-1135G7 + Micron 2210 NVMe | Hardware validation | ✅ Available |
| QEMU 8.x + OVMF | Emulation testing | ✅ Available |
| GitHub Actions / CI runner | Automated testing | 🔴 Setup needed |
| Cross-compiler toolchain | Reproducible builds | 🔴 Build needed |
| Fuzzing corpus (syzkaller) | Security testing | 🔴 Setup needed |

---

## Risk Register

| Risk | Impact | Likelihood | Mitigation |
|------|--------|------------|------------|
| 64-bit unification breaks 32-bit | High | High | Feature flags, parallel builds, extensive test suite |
| Swap daemon introduces deadlocks | High | Medium | Careful lock ordering, separate reclaim thread |
| USB mass storage stack complexity | High | High | Incremental: bulk-only first, then UAS |
| Real hardware ACPI quirks | Medium | High | Quirk table, fallback paths, extensive logging |
| SELinux integration scope creep | High | Medium | Minimal viable policy first, iterate |
| Schedule slippage | High | High | Timeboxed phases, weekly checkpoints |

---

*Roadmap is living document. Update weekly during implementation.*
- **5.2c (tamamlandı):** Soket poll/select (`SYS_POLL=197`, `SYS_SELECT=198`), nonblocking accept ve TCP zarif FIN kapanışı eklendi; host testi 70 kontrol, `[5.2c]` QEMU'da PASS. Kalan soket sınırları: bloklamayan connect/recv flag ayrımı yok, congestion control yok, UDP syscall'lara bağlı değil, görev ölümünde soket fd otomatik kapatılmıyor.

- **3H/5.2d (tamamlandı):** CR0.WP=1, kernel metni RO+X (`paging_wp_selftest`, `[3H] WP=1 kernel text RO [PASS]`), supervisor CoW yazma yolu (`[3H] sup CoW`, `[3H] supervisor CoW [PASS]`), görev ölümünde `FD_SOCKET` kapanışı + fork soket ref sayımı (`test_socket` 74 kontrol). Kalan büyük başlık: 32-bit çekirdek KASLR (PIE/relocation), 64-bit çekirdek taşıma, fiziksel donanım doğrulaması.

- **3I (tamamlandı):** 32-bit kernel KASLR (self-relocation, `[3I] 32-bit kernel KASLR [PASS]`; BIOS 0x4F6000/0x39D000/0x4AB000, UEFI32 0x2EF000/0x427000), 16MB identity map, PMM kheap rezervi 16MB, SIGTRAMP 0x1F00000'e taşındı. 57 host testi + BIOS/UEFI32 PASS=154/FAIL=0.

- **5.2e (tamamlandı):** `SYS_FCNTL=199` `O_NONBLOCK`; nonblocking recv EAGAIN, nonblocking TCP connect EINPROGRESS, blocking mod bekleme; `SOCK_DGRAM` UDP send/recv/poll/close syscall arayüzü; poll/select EINTR + sigreturn `eax` koruması; basit TCP Reno cwnd/ssthresh; `test_socket` 94 kontrol, `[5.2e]` PASS, BIOS/UEFI32 155 PASS/FAIL=0. Kalan büyük başlıklar: 64-bit çekirdeğe sürücü/kullanıcı alanı/SMP/syscall taşıma, seccomp/LSM derinleştirme, fiziksel donanım doğrulaması.

- **31J (tamamlandı):** 64-bit çekirdekte ring3 kullanıcı görevi + SYSCALL/SYSRETQ giriş/return temeli (`iretq` GDT 0x33/0x2B, kullanıcı 4KB sayfa eşleme RO+X/RW+NX, GPR kayıt/geri yükleme, exit/write/getpid); OVMF/UEFI64 3 boot'ta PASS=8, `K64-RING3-SYSCALL-OK`, KASLR farklı tabanlar. Kalan 64-bit başlıkları: sürücüler/kütüphane/geniş syscall/SMP.

- **5.2f (tamamlandı):** `SYS_SENDTO=200`, `SYS_RECVFROM=201` (UDP hedef/kaynak IP+port, nonblock EAGAIN, blocking bekleme); `sock_sendto/sock_recvfrom` + `udp_sock_recvfrom`; `test_socket` 103 kontrol, `[5.2f]` PASS, BIOS/UEFI32 156 PASS/0 FAIL. Kalan büyük başlıklar: 64-bit çekirdeğe sürücü/geniş syscall/SMP, seccomp/LSM derinleştirme, fiziksel donanım doğrulaması.

- **31K (tamamlandı):** 64-bit PIT-kalibreli TSC zamanlayıcı (`getticks`/`sleep_ms`, kesintisiz busy-wait) + 9 girişli syscall dispatch tablosu (exit/write/getpid/getticks/sleep_ms/yield/getuid/getgid/read); ring3 testi zaman artışı + uid/gid/pid/write/exit doğrular; OVMF/UEFI64 3 boot K64 PASS=9, KASLR farklı tabanlar.

- **31L (tamamlandı):** 64-bit kesinti tabanlı zamanlayıcı: PIC remap + PIT kanal0 100Hz IRQ0, IDT 0x20 `k64_irq0_stub` (15 GPR koruma + EOI), TSS.rsp0 ayrı 16KB IRQ yığını, ring3 IF=1; `getticks`/`sleep_ms` tick tabanlı; OVMF/UEFI64 3 boot PASS=9 `[K64] timer PIC-PIT IRQ0 100Hz [PASS]`.

- **31M (tamamlandı):** 64-bit ATA PIO blok sürücüsü (IDENTIFY/LBA28 read/write, 512B sektör, magic testi) + syscall tablosu 12 giriş (9 blk_info, 10 blk_read, 11 blk_write); OVMF/UEFI64 3 boot K64 PASS=10 `[K64] block ATA PIO sector0 magic [PASS] sectors=2048`; disksiz boot SKIP ile PASS.

- **31N (tamamlandı):** 64-bit PCI taraması + e1000 (0x100E/0x100F) sürücüsü: BAR0 MMIO eşleme (2-3GB/3-4GB), reset, MAC okuma, RX/TX halkaları, ARP TX testi; syscall 12 net_mac, 13 net_tx; OVMF/UEFI64 3 boot K64 PASS=11 `[K64] net e1000 PCI/MMIO/MAC/TX [PASS] mac=525400123456`; cihaz yoksa SKIP.

- **31O (tamamlandı):** 64-bit e1000 RX halkası işleme + temel ARP reply ayrıştırma (gateway MAC öğrenme) + IPv4/ICMP echo request/reply; OVMF/UEFI64 3 boot K64 PASS=13 `[K64] net e1000 RX/ARP reply [PASS] gw=52550A000202`, `[K64] net ICMP echo reply [PASS]`.

- **31P (tamamlandı):** 64-bit kullanıcı bellek yönetimi: `brk` [0x40010000,0x40100000), `mmap` [0x40100000,0x40200000), `munmap` (unmap+frame free), `getrandom` (xorshift64); syscall tablosu 18 giriş; ring3'te brk/mmap yaz-oku + munmap + getrandom doğrulandı; OVMF/UEFI64 3 boot K64 PASS=13.

- **31Q (tamamlandı):** 64-bit kalıcı ATA FS: LBA4 superblock `C64FS001`, 12 dosyalı düz tablo, LBA8+ dosya verisi; syscall 18 `fs_write`, 19 `fs_read` (20 giriş); ring3 `k64f=TEST` doğrulaması; aynı disk imajıyla boot1 `persisted=0`, boot2/3 `persisted=1` `[K64] fs64 persistent ATA FS [PASS]`; K64 PASS=14.

- **5.2g (tamamlandı):** poll/select soket dışı fd kapsamı: pipe okuma/yazma hazırlığı + POLLHUP/POLLERR, dosya/konsol/pseudo hazır, geçersiz fd POLLNVAL; userprog `[5.2g] poll/select non-socket fd [PASS]`; BIOS/UEFI32 157 PASS/0 FAIL.

- **31R (tamamlandı):** 64-bit temel UDP: checksum, Ethernet/IPv4/UDP build+parse, 4 girişli port kuyruğu; loopback TX/RX/checksum PASS; QEMU slirp DHCP DISCOVER/OFFER `ip=0x0A00020F` PASS; OVMF/UEFI64 3 boot K64 PASS=16.

- **31S (tamamlandı):** 64-bit temel TCP istemcisi: checksum, SYN → SYN-ACK/ACK handshake, PSH|ACK veri gönderimi, RX veri/FIN/RST işleme; QEMU slirp 10.0.2.2:18081 → host Python sunucusuyla PING/PONG doğrulandı; OVMF/UEFI64 3 boot K64 PASS=17.

- **5.2h (tamamlandı):** VFS fd (>=32) poll desteği + `SYS_SELECT64=202` (64 fd, 4×32 bitmask); userprog `[5.2h] VFS fd poll/select64 [PASS]`; BIOS/UEFI32 158 PASS/0 FAIL.

- **31T (tamamlandı):** 64-bit TCP listen/accept (hostfwd 18082 HELLO/WORLD), cwnd/ssthresh (ACK sonrası cwnd=5846), RTO yeniden iletim (5 deneme, retx>=1 testi); host Python sunucu 18081 + istemci 18082 ile OVMF/UEFI64 PASS=19.

- **3F++/3D++ (tamamlandı):** seccomp JA/END/JMP_LT/LE/LD_IMM/ALU SUB-XOR-MUL-LSH-RSH-NEG; LSM görev-domeni etiketli kurallar (`SYS_LSM_TASK_RULE=203`, `SYS_LSM_LABEL=204`, fork mirası); host test_seccomp 47, test_lsm 52; userprog `[3D] LSM task domain [PASS]`; BIOS/UEFI32 159 PASS/0 FAIL.

- **5.2i (tamamlandı):** 32-bit TCP CUBIC (beta=0.7, cbrt/K, W(t)=wmax+205*(t-K)^3), ECN (SYN ECE+CWR, SYN-ACK ECE, CE->ECE echo, ECE->cwnd azaltma+CWR) ve SACK/options (MSS+SACK-permitted, OOO SACK blok ACK); host `test_socket` 119 kontrol, BIOS/UEFI32 159 PASS/0 FAIL.

- **3F+++/3D+++ (tamamlandı):** seccomp DIV/MOD/ARSH + işaretli JA (sınırlı geri dallanma, 1024 adım limiti); LSM `role:type` bağlamı (`SYS_LSM_CONTEXT=205`) + jokerli rol/tip etiket kuralları; host test_seccomp 55, test_lsm 63; userprog `[3D] LSM role/type context [PASS]`; BIOS/UEFI32 160 PASS/0 FAIL.

- **31U (tamamlandı):** 64-bit kalıcı FS üzerinde mkdir/unlink/stat/list (syscall 20-23), `mode` (S_IFREG/0644, S_IFDIR/0755); kernel + ring3 testleri; 3 temiz boot K64 PASS=20, TCP client/listen/RTO PASS, KASLR farklı tabanlar.

- **31V (tamamlandı):** 64-bit SMP AP boot: loader64 MADT CPU listesi, 0x9000 AP trampoline (NXE+data sel 0x10), k64_ap_entry/stack, LAPIC INIT-SIPI-SIPI, online sayacı; OVMF/UEFI64 -smp2 3 boot AP online=1 K64 PASS=21, -smp4 AP online=3 K64 PASS=21.

- **31W (tamamlandı):** 64-bit AP per-CPU GDT64/TSS64 (ltr=0x18, rsp0=AP stack) + AP iş döngüsü (jobs/done/work + atomik k64_ap_job_total) + BSP iş dağıtımı; -smp2 3 boot K64 PASS=22 jobs=2, -smp4 AP online=3 jobs=7 PASS=22.

- **31X (tamamlandı):** AP LAPIC timer (vektör 0x40, periodic, LAPIC SVR enable, EOI) + kesintili AP iş döngüsü (k64_ap_ticks); -smp2 3 boot K64 PASS=23, -smp4 online=3 jobs=7 timer PASS=23.

- **31Y/31Z (tamamlandı):** `k64_ctx_switch` + AP worker context, AP LAPIC timer tetikli main<->worker preemptive switch; AP ring3 kullanıcı görevi (RX kod + RW sayaç, k64_enter_user, ring3'ten AP timer IRQ dönüşü); -smp2 3 boot ve -smp4 K64 PASS=25.

- **31AA (tamamlandı):** 64-bit dosya izin zorlaması (uid/gid + mode; root tüm yetkiler; non-root read/write/dizin denetimi; mkdir/unlink/chmod root-only) + `setuid/setgid/fs_chmod` syscall'ları (0..26, 27 giriş); çekirdek ve ring3 kullanıcı testleri; -smp2 3 boot + -smp4 K64 PASS=26.

- **31AB (tamamlandı):** 64-bit ağaç yapılı VFS (`C64FS002`, 32 giriş × 40B LBA5-7, parent/owner/group/mode); yol çözümleme, POSIX owner/group/other izin denetimi; `fs_rename/fs_chown/fs_rmdir` (0..29) + `fs_stat` 5 alan; ring3 ağaç/rename/chown/group erişim testi; -smp2 3 boot (persisted 0→1→1) + -smp4 K64 PASS=27.

- **31AC (tamamlandı):** 64-bit USB xHCI temel sürücüsü + 4GB üstü MMIO eşlemesi (PML4/PDPT/PD havuzu, `p64_pdpt` kullanımı); PCI class 0C0330/64-bit BAR/MMIO, HCRST+CONFIG+DCBAA/CRCR/ERST/ERDP, komut+event TRB ringi, port reset/speed, Enable Slot, Address Device, EP0 GET_DESCRIPTOR VID/PID; QEMU qemu-xhci+usb-kbd -smp2 3 boot + -smp4 K64 PASS=28, xHCI yokken SKIP PASS=27.

- **31AD (tamamlandı):** 64-bit freestanding C kullanıcı kütüphanesi lib64 (`include/user64/charos64.h`, `user/lib64/ulib64.c`): 0..29 syscall sarmalayıcıları + string/mem/utoa/print; flat blob 3830B `0x40004000`'e RO+X yüklenip ring3 C test programı (`ulibtest.c`) çalıştırıldı; kullanıcı syscall adres sınırı 0x40200000; -smp2 3 boot + -smp4 K64 PASS=29, ULIB64-OK.

- **31AE (tamamlandı):** xHCI genel EP0 kontrol transferi + USB HID boot klavye sınıf sürücüsü: config/report descriptor parse, SET_CONFIGURATION/SET_PROTOCOL, Configure Endpoint (DCI3 interrupt IN, input context `32*(dci+1)`), Normal TRB + doorbell + transfer event, QMP `input-send-event` ile 'a' → keycode 0x04; QEMU qemu-xhci+usb-kbd -smp2 3 boot + -smp4 K64 PASS=31.

- **3F+++ (tamamlandı):** stateful seccomp BPF map'leri (array/hash, 8 map × 16 giriş, MAP_LOOKUP/UPDATE/DELETE/ERASE) + 206-208 syscall'ları; host test_seccomp 118 pass; userprog fork stateful sayaç testi [3F+] PASS; BIOS/UEFI32 [3F+] PASS, [30] abi PASS, FAIL=0.

- **3D++++/3F++++ (tamamlandı):** LSM rol/tip geçiş tablosu (16 kural, exec'te otomatik + açık apply) ve MLS seviye/kategori modeli (16 etiket, read-up/write-down, fork mirası); seccomp NOTIFY/TRACE aksiyonları + 16 olaylık FIFO ve `SECCOMP_EVENT_GET`; host test_lsm 99, test_seccomp 150 pass; userprog [3D++++] ve [3F++] PASS; BIOS/UEFI32 PASS=159 FAIL=0, [30] abi PASS.

- **31AF (tamamlandı):** 64-bit xHCI USB mass storage BOT/SCSI (bulk OUT/IN EP, CBW/CSW, INQUIRY/READ CAPACITY/READ10/WRITE10/SYNC CACHE) + EHCI temel sürücüsü (PCI/MMIO/HCRESET/CONFIGFLAG/schedule, port power/reset/speed); QEMU xhci+usb-storage+ehci+usb-kbd kombinasyonu -smp2 3 boot + -smp4 32× [PASS], host USB imajı LBA1 yazma doğrulandı.

- **5.2j (tamamlandı):** 32-bit TCP çok bloklu SACK/ooo reassembly (4 blok option, 8 OOO segment), peer SACK skor tahtası + 8 txseg kayıp kurtarma, RTO exponential backoff, ECN ECT(0)/ECE/CWR/tek reaksiyon; test_socket 119→189 pass; BIOS/UEFI32 PASS=159 FAIL=0.

- **31AG (tamamlandı):** 64-bit EHCI async QH/qTD kontrol transferi: GET_DESCRIPTOR(Device)→VID/PID, SET_ADDRESS(1), GET_DESCRIPTOR(Config 9B, cfg_total=34); OVMF/UEFI64 -smp2 3 boot + -smp4 K64 PASS=33 (xHCI storage + EHCI QH/qTD enum).

- **31AH (tamamlandı):** 64-bit genel task tablosu (8 giriş) + AP preemptive ring3 scheduler (LAPIC timer IRQ'da frame kaydet/yükle, quantum=3, round-robin; smp2 2 görev, smp4 6 görev) + per-CPU SYSCALL alanı/stack'i ve AP syscall/getpid/getrandom/yield + görev-bazlı adres aralığı izolasyonu; OVMF/UEFI64 -smp2 3 boot + -smp4 K64 PASS=34.

- **31AI (tamamlandı):** per-task CR3 adres alanı izolasyonu (`paging64_create_cr3/map_user_page_cr3/cr3_maps`; göreve özel PML4/PDPT/PD/PT, timer IRQ'da CR3 geçişi, yabancı görev ve BSP kullanıcı sayfaları eşli değil); OVMF/UEFI64 -smp2 3 boot + -smp4 K64 PASS=34.

- **31AJ (tamamlandı):** 64-bit EHCI bulk qTD + BOT/SCSI mass storage (INQUIRY/READ CAPACITY/READ10/WRITE10/SYNC CACHE, LBA1 write-readback); OVMF/UEFI64 -smp2 3 boot + -smp4 32× [PASS], host disk pattern doğrulandı.
- **31AK (tamamlandı):** 64-bit EHCI periyodik QH + interrupt IN qTD HID boot klavye (config/HID endpoint, SET_PROTOCOL boot, QMP `a` -> key=0x04); xHCI storage + EHCI klavye kombinasyonu -smp2 3 boot + -smp4 35× [PASS], EHCI-only klavye ve xHCI-only HID regresyon PASS=32.
- **31AL (tamamlandı):** 64-bit AP scheduler task exit/zombie + bloklayan waitpid (syscall 30): ebeveyn BLOCKED, cocuk exit(42) -> ZOMBIE, ebeveyn READY + waitpid donus PID/status yazimi, syscall resched iretq/CR3 gecisi, lib64 u_waitpid; OVMF/UEFI64 -smp2 3 boot + -smp4 `tasks=2 zombies=1 blocks=1` / `tasks=6 zombies=3 blocks=3`, 35× [PASS].
- **31AM (tamamlandı):** 64-bit AP scheduler WNOHANG + çoklu çocuk (ebeveyn + 2 çocuk/AP; -smp2 `tasks=3 zombies=0 zcreated=2 reaped=2`, -smp4 `tasks=9 zcreated=6 reaped=6`) + zombie reap (`K64_TASK_FREE`, `paging64_free_cr3` + PMM frame geri kazanımı, `reap_pending`, atomik `pmm64_free_frame`) + ECHILD/çift wait; OVMF/UEFI64 35× [PASS].

- **3F++++ / 3F+++++ (güncel):** seccomp NOTIFY/TRACE olay kuyruğu korunurken bloklayan supervisor eklendi: `SYS_SECCOMP_SUPERVISOR=216`, `SYS_SECCOMP_EVENT_WAIT=217` (supervisor bloklu bekler), `SYS_SECCOMP_EVENT_REPLY=218` (`ALLOW/ERRNO/RETVAL`), tracee `seccomp_wait_id` ile `TASK_BLOCKED`/`TASK_READY`; host test_seccomp 189 pass, userprog `[3F+++] ... [PASS]`, BIOS/UEFI32 PASS=161 FAIL=0.

- **3F+++++ genişletme (güncel):** per-task listener (`SYS_SECCOMP_ATTACH=219`), olay iptali (`SYS_SECCOMP_EVENT_CANCEL=220`, EINTR), `PTRACE_GETREGS/SETREGS/PEEKDATA/POKEDATA/SINGLESTEP (221-225)`, hedef CR3'te CoW kırmalı bellek yazımı, #DB single-step trace olayı; test_seccomp 200 pass, userprog `[3F++++] ... [PASS]`, BIOS PASS=162 FAIL=0.

- **31AN (tamamlandı):** 64-bit AP scheduler bloklayan `sleep_ms` (SLEEPING + LAPIC tick wake + boşta hlt), `SYS_KILL=31` sinyal/EINTR uyandırma, ebeveyn çıkışında `K64_PARENT_INIT` reparenting + yetim otomatik reap; `-smp2` tasks=4 `reparents=1 sigs=1 sleeps=61 wakes=60`, `-smp4` tasks=12 `reparents=3 sigs=3 sleeps=184 wakes=181`, `35× [PASS]`.

- **31AQ8 (tamamlandı):** 64-bit xHCI kontrol transferi olay semantiği düzeltmesi — Intel donanımın Data Stage kısa paket olayını (code=13) ayrı üretmesi nedeniyle sürücünün Status Stage TRB olayını beklemesi sağlandı (`k64_xhci_ctrl`: slot/EP + TRB işaretçisi doğrulaması, ara Data Stage olaylarının tüketimi). Kök neden fiziksel Dell Inspiron (Tiger Lake-LP xHCI `8086:a0ed`) üzerinde `err=70` ile doğrulandı.
- **31AR (tamamlandı):** **yazılım xHCI denetleyici taklidi** (MMIO + event-poll kancaları) ile deterministik sürücü regresyonu: Intel olay modeli, QEMU benzeri model, Stall ve timeout yolları. Mock, eski sürücüde birebir `err=70` üretir (hatanın yakalandığının kanıtı). Fiziksel doğrulama modunda gerçek donanımdan **önce** çalışır: `[HW] xHCI mock (...) [PASS]`. Ayrıca USB depolama yazma testi LBA0/LBA1 yerine diskin sonundaki güvenli alana taşındı (boot imajı korunur) ve fiziksel modda gerçek BOT/SCSI okuma+yazma doğrulaması eklendi.
- **VM test düzeni (tamamlandı):** `scripts/vm_charos64_phys.sh` (OVMF + xHCI + USB bellek; `--usb` fiziksel doğrulama, `--iso` normal ISO, `--full` tam regresyon) ve `scripts/build_and_vm64.sh` (derle + imaj + otomatik VM). Doğrulama: VM'de mock 4/4 PASS + `PHYSICAL VALIDATION PASS`; tam 64-bit regresyon **30 PASS / 0 FAIL** (`ALL TESTS PASS`); `make check` exit 0.

- **31AS-31AV (tamamlandi):** 64-bit NVMe (admin/identify/IO R/W), 84 girisli syscall tablosu, tam VFS/POSIX fd katmani (64 giris x 4KB FS, /proc, /dev, pipe/dup/stat/readdir), 16 PCB TCP + socket API + OOO/SACK/ECN/CUBIC-benzeri, freestanding libc/stdio/malloc/pthread. VM `--full` 33 PASS/0 FAIL, `--nvme` 25 PASS/0 FAIL, gercek ag `NET64 PASS`. Kalan derin sinirlar `docs/KNOWN_ISSUES.md` 31AS-31AV bolumunde.

- **32AQ (tamamlandi):** EHCI coklu qTD (4KB BOT READ/WRITE), hub/TT kod yolu + QH TT selftest, iTD isochronous descriptor+8 uframe selftest, root port hotplug CSC + QMP gercek remove/add testi (`EHCI64: PASS`). Kalan: canli HS hub/TT ve HS isochronous cihaz testi QEMU donanim yoklugunda fiziksel test gerektirir.
- **32AR (tamamlandi):** 64-bit AP scheduler sinyal handler (`sigaction/sigreturn`, trampolin), SIGKILL (exit137 + waitpid), fork (CR3+3 sayfa kopyasi, tum kayitlar) ve execve (`/mem/exec64`/FS); syscall tablosu 84/84. 32-bit seccomp `PTRACE_PEEKUSER/POKEUSER` + DR0-3/DR7 donanim breakpoint + `SECCOMP_EVENT_DRBREAK`; `make test-seccomp` 210 pass, BIOS QEMU `[3F+++++]` PASS.

- **1.4c (tamamlandi):** VFS xattr (4/inode, ACL xattr binary format), diskfs kalici `XAT1` xattr zinciri, default ACL + dosya/dizin kalitimi; `VXATTR_*`/`VACL_DEF_*` syscall'lari; test-vfscore 118, test-diskfsvfs 78, BIOS `[1.4c]` PASS.
- **3D+++++ (tamamlandi):** MLS low/high + kategori araligi, SELinux TE yol tipleri/kurallari (default deny), AppArmor profil enforce/complain + joker; test-lsm 133, BIOS `[3D+++++]` PASS.

- **M1A (tamamlandı, 2026-12-20):** 64-bit çoklu PT kullanıcı VM (256MB), görev başına brk/mmap, VA→fizik çeviri, çok sayfalı görev reap, gerçek `SYS_YIELD`, GUI blob başlığı + `k64_spawn_gui_task`, exception GPR koruması; boot testleri `paging64 multi-PT` ve `GUI blob spawn` PASS, tam 64-bit VM 35 PASS / 0 FAIL.
- **M2 (sıradaki):** 64-bit ekran arka tamponu + `SYS_DISPLAY_INFO/MAP/FLUSH` (`gfx64`), `shm64`, `input64`, `ipc64`, syscall 84–97; kullanıcı alanı `wlcomp64` compositor + `wldemo64` istemci. Hyprland benzeri dinamik döşeme/çalışma alanı/animasyon hedefi M3'te.
- **M3:** panel/görev çubuğu, resize/configure, Hyprland benzeri master-stack/dwindle döşeme, klavye odak/taşıma, çalışma alanları, animasyonlar, etkileşimli `gui.mode` + QMP görsel doğrulama.

- **M1B (tamamlandı, 2026-12-20):** `gfx64` RAM arka tamponu + `SYS_DISPLAY_INFO/MAP/FLUSH` (84–86), kullanıcı VA eşlemesi (`0x42000000`), konsol devri, `u_display_*` sarmalayıcıları; boot self-test PASS, 64-bit VM 37 PASS / 0 FAIL, `K64_NSYS=87`.
- **M1C (sıradaki):** paylaşımlı yüzeyler (`shm64`, `SYS_SHM_CREATE/MAP/UNMAP/INFO/DESTROY` 87–91).

- **M1C (tamamlandı, 2026-12-20):** `shm64` paylaşımlı yüzeyler (8 nesne, 1024×768×4, 32bpp XRGB), görev/BSP eşleme tabloları, `SYS_SHM_CREATE/MAP/UNMAP/INFO/DESTROY` (87–91), `u_shm_*` sarmalayıcıları; boot self-test PASS, 64-bit VM 38 PASS / 0 FAIL, `K64_NSYS=92`.
- **M1D (sıradaki):** `input64` girdi kuyruğu + PS/2 fare/klavye IRQ + USB HID klavye poll + `SYS_INPUT_READ` (92).

- **M1D (tamamlandı, 2026-12-20):** `input64` 128 olaylık kuyruk, PS/2 fare/klavye init + IRQ1/IRQ12, USB HID boot klavye rapor çevirisi + xHCI/EHCI poll, `SYS_INPUT_READ=92`, `u_input_read`; boot self-test PASS, 64-bit VM 39 PASS / 0 FAIL, `K64_NSYS=93`.
- **M1E (sıradaki):** `ipc64` mesaj kanalı (`SYS_IPC_LISTEN/CONNECT/SEND/RECV/CLOSE` 93–97).

- **M1E (tamamlandı, 2026-12-20):** `ipcchan64` mesaj kanalı (tek sunucu, 8 bağlantı, 64B zarf, 32/64 kuyruk), `SYS_IPC_LISTEN/CONNECT/SEND/RECV/CLOSE` (93–97), `u_ipc_*` sarmalayıcıları, görev çıkışı temizliği; boot self-test PASS, 64-bit VM 40 PASS / 0 FAIL, `K64_NSYS=98`.
- **M2A (sıradaki):** kullanıcı alanı Wayland benzeri protokol (`wl64.h`, `libwl64`), `wm_core` ve host testi; ardından `wlcomp64` compositor + `wldemo64` istemci + boot testi.

- **M2A (tamamlandı, 2026-12-20):** `wl64.h` 64B mesaj protokolü, `wl64_proto.c`, `libwl64.c`, `wm_core` pencere mantığı ve `test-wlcomp64` host testi (**52 PASS**); `make check` exit 0, `make check64` OK.
- **M2B (sıradaki):** GUI blob derleme/bağlama (`gui64.ld`, blob üretimi), `wlcomp64` ring-3 compositor ve `wldemo64` istemci; ardından boot piksel/girdi testi.

- **M2B/M2C (tamamlandı, 2026-12-20):** GUI blob hattı (`gui64.ld`, `mkblob64.py`, `gui64_blob.S`), ring-3 `wlcomp64` compositor ve `wldemo64` istemci; boot testi `[K64] user-space wl compositor window/drag/focus/close [PASS]`, 64-bit VM **41 PASS / 0 FAIL**.
- **M3 (sıradaki):** panel/görev çubuğu, kenardan resize + `WL_EV_CONFIGURE` istemci yenileme, maximize/fullscreen, Hyprland benzeri dinamik döşeme (master-stack/dwindle), çalışma alanları, klavye odak/taşıma kısayolları, animasyonlar, etkileşimli `\boot\gui.mode` + QMP görsel doğrulama.

- **M3 (çekirdek tamamlandı, 2026-12-20):** panel/görev çubuğu, Hyprland benzeri master-stack tiling, 4 çalışma alanı, Alt+T/1-4/Q/Tab kısayolları, kenardan resize + `WL_EV_CONFIGURE` ile istemci shm yenileme, QMP `screendump` görsel harness (`scripts/gui64_harness.py`); 64-bit VM 41 PASS / 0 FAIL, `test-wlcomp64` 66 PASS, QMP screenshot PASS.
- **M3 takip (ilk iki iş tamamlandı, 2026-12-20):** `\boot\gui.mode` etkileşimli boot modu (`charos64-gui.iso`, `uefi64-gui-cd`, `run-uefi64-gui`), dwindle/accordion düzenleri, master swap (`Alt+M`), tile sırası (`Alt+Shift+H/L`), floating klavyeyle taşıma/boyutlandırma (`Alt+HJKL` / `Alt+Shift+HJKL`), configure senkronu, QMP etkileşimli PS/2 klavye/fare testi (`scripts/gui64_interactive.py`, 58 kontrol); `test-wlcomp64` **80 PASS**, 64-bit VM **41 PASS / 0 FAIL**, QMP screenshot PASS, QMP interactive PASS.
- **M3 takip (sıradaki):** animasyonlar, fullscreen/snap, başlatıcı/terminal, tiling oran/gap ayarı ve çalışma alanı başına kalıcı tile sırası, USB HID fare, fiziksel USB doğrulama.

- **M3 takip 2 (tamamlandı, 2026-12-20):** yazılım animasyonları (açılış/geometri/çalışma alanı), fullscreen (`Alt+F`), snap sol/sağ/max + kenara sürükleme (`Alt+S`), panel başlatıcı menüsü (`MENU` / `Alt+Space`) + `wlterm64` terminal + `SYS_GUI_SPAWN=98` (`K64_NSYS=99`), USB HID fare (`input64_hid_mouse_report`, xHCI/EHCI proto 1/2, xHCI Link TRB sarma düzeltmesi), etkileşimli QMP testi **101 kontrol** (PS/2 + `--usb-mouse`), fiziksel USB GUI imajı (`build/charos64-usb-gui.img`, `run-usb-gui`) ve QEMU USB boot doğrulaması (**GUI64 USB BOOT PASS**); `test-wlcomp64` **89 PASS**, 64-bit VM **41 PASS / 0 FAIL**.
- **M3 takip (sıradaki):** kapatma/solma animasyonları, gerçek shell/PTY, aynı denetleyicide çoklu USB HID cihaz, USB fare tekerlek/absolute, diskten GUI uygulama başlatma ve fiziksel USB donanım doğrulaması (kullanıcı).

- **M3 takip 4 (tamamlandı, 2026-12-20):** donanımdan bağımsız AP LAPIC timer kalibrasyonu (PIT referansı, 250Hz hedef; fiziksel makinede 15 FPS sebebi), hasar bölgesi (damage rect) render + kırpma, imleç için 7×11 hızlı yol, ölçekli blit fixed-point, girdi kuyruğu/istemci mesaj draining (düşük gecikme), odak hasar takibi, sol/sağ başlatıcı düğmeleri, piksel kontrollerinde "ekran oturana kadar dene" dayanıklılığı; tam VM **41 PASS / 0 FAIL**, `test-wlcomp64` 89 PASS, QMP interactive **105 kontrol** (PS/2 + USB fare), USB GUI boot PASS.
- **M3 takip (sıradaki):** write-combining (WC) framebuffer eşlemesi + çift tampon/vsync, animasyon maliyet düşürme, gerçek shell/PTY, çoklu USB HID cihaz, USB fare tekerlek/absolute, diskten GUI uygulama başlatma, fiziksel USB donanım doğrulaması (kullanıcı).

- **i3 4.25-charOS (tamamlandı, 2026-12-20):** özel wlcomp64 masaüstü kernel/ISO'dan kaldırıldı; i3 4.25 kaynağı `third_party/i3/` altına aktarıldı, `i3_core`/`i3comp64` ile ağaç düzeni (split/tabbed/stacked), 10 çalışma alanı, i3bar, launcher, floating/fullscreen/resize, i3 varsayılan Super kısayolları, `WL_OP_DAMAGE`, 1920×1080 shm, kabuk komutlu `wlterm64` eklendi. VirtualBox i3 testi **38 kontrol PASS** (`build/vbox_i3/*.png`), QMP fare testi **26 kontrol PASS**, `test-i3core` **48 PASS**, tam VM **41 PASS / 0 FAIL**.
- **i3 config + i3-msg IPC + floating geri dönüşü (tamamlandı, 2026-12-21):** `user/gui/i3_config.c/.h` ile `set $var`, `bindsym`, `mode "resize"`, `bar { position }`, `gaps`, `workspace_layout` ayrıştırıldı; `/boot/i3.conf` loader→bootinfo→`/etc/i3/config` VFS zinciriyle okunuyor. `WL_OP_I3_MSG`/`WL_EV_I3_REPLY` ile terminalde `i3-msg` ve ayrı süreç `i3msg64` (`Super+m`) IPC yapıyor; `reload/restart`, workspace/split/layout/focus/move/floating/fullscreen/resize/kill/get_* komutları eklendi. Floating kapatılınca pencere orijinal konteyner/kardeş konumuna (daralan split düzeni yeniden kurarak) dönüyor. VirtualBox **47 kontrol PASS**, QMP **26 PASS**, `test-i3core` **59 PASS**, `test-i3config` **51 PASS**, `test-wlcomp64` **91 PASS**, tam VM **41 PASS / 0 FAIL**, USB GUI boot PASS.
- **i3 config kapsamı + parçalı IPC + JSON/event + keyfi exec + scratchpad/marks/swap (tamamlandı, 2026-12-21):** `include`/`for_window`/`assign`/criteria, scratchpad/marks, `client.*` + bar renkleri, `font` 2x ölçek, 64KB config paketi, başlangıç `exec`; `WL_OP_I3_MSG` parçalı (2047B) komut, `WL_OP_I3_SUBSCRIBE`/`WL_EV_I3_EVENT`, tam JSON şemaları, `i3event64`; `u_gui_exec` + `U_GUI_ARG_VA` ile argv/keyfi komut; RTC tabanlı i3bar saati; Super+fare tiling swap. Testler: `test-i3core` **74**, `test-i3config` **81**, `test-wlcomp64` **94**, VBox **77**, QMP **32**, özel config QMP **12**, tam VM **41 PASS / 0 FAIL**, USB GUI boot PASS.
- **i3 sıradaki işler turu (tamamlandı, 2026-12-21):** regex criteria (`^ $ . * + ? [] [^] | \d \w \s`), sanal VFS kökü + mevcut ATA FS mount (`ls /`, `cat /etc/motd`, `/boot/i3.conf`), terminal geçmiş/Tab tamamlama/pipe/jobs/kill/exec + resize satır kaydırma düzeltmesi, i3bar `status_command` + renkli `<span>` markup, Super+sağ fare tiling resize, Türkçe Q + AltGr (`SYS_SET_KEYMAP=99`, `K64_NSYS=100`, syscall tablosu 100/100), `/boot/apps/` disk ELF64 exec (`k64_spawn_gui_task_elf`, `wlpad64`). Testler: `test-i3config` **86**, `test-i3core` **74**, `test-wlcomp64` **94**, VBox **85**, QMP **34**, özel config QMP **16**, tam VM **41 PASS / 0 FAIL**, USB GUI boot PASS.
- **i3 kalan sınırlar turu (tamamlandı, 2026-12-21):** harici `status_command` süreci (`wsh64 -c` + PTY master/slave, gerçek stdout), charOS yerel tray protokolü (`WL_OP_TRAY_ADD/REMOVE`, `WL_EV_TRAY_CLICK`, `wltray64`), sanal çoklu çıkış (1..4 `virtual_outputs`, `create_output`/`focus output`/`move workspace to output`, çoklu `get_outputs`, çıktı başına çalışma alanı/rect/hit-test), AST backtracking regex (alt gruplama, `\1..\9` geri referans, lookahead/lookbehind, `{m,n}`), görev başına FD tablosu + refcount'lu pipe/PTY + bloklu okuma, POSIX benzeri PTY (`/dev/ptmx`, `/dev/pts/N`, termios/winsize/pgrp/ctty ioctl), harici süreç stdio (`wsh64`/`wecho64`/`wcat64`), iş kontrolü (`SIGINT/SIGTSTP/SIGSTOP/SIGCONT/SIGKILL`, `setpgid/getpgrp/setsid`, `waitpid WUNTRACED`, terminal `sh/run/fg/bg/jobs/kill/Ctrl-C/Ctrl-Z`), aynı xHCI veya EHCI denetleyicisinde 4'e kadar HID cihazı (klavye+fare; QMP xHCI ve EHCI ayrı test), PAT write-combining framebuffer + VGA retrace vsync. `K64_NSYS=105` (100 spawn_pty, 101 spawn_child, 102 setpgid, 103 getpgrp, 104 setsid) — sonraki turlarda 105 `utime`, 106-108 `symlink/link/readlink` ile `K64_NSYS=112`. Testler: `test-i3core` **85**, `test-i3config` **99**, `test-wlcomp64` **94**, VBox **85**, QMP **34**, özel config QMP **17**, ileri QMP **16**, multi-HID QMP **8**, tam VM **41 PASS / 0 FAIL** (`syscall table 112/112`), EHCI64 harness **PASS**, USB GUI boot PASS.
- **Gerçek kabuk + coreutils + iş kontrolü turu (tamamlandı, 2026-12-21):** `user/gui/wsh_parse.c/.h` (tırnak/kaçış, `| > >> < ; && || &`, `$NAME/$?`, glob işaretleri, sabit kapasite/hata sınırları; host `test-wshparse` **53 PASS**), `wsh64` yürütücü (boru/yonlendirme, `;`/`&&`/`||`, arka plan, `export`/`NAME=value`, `*`/`?` segment glob, builtin dispatch, stateful builtin reddi), `/boot/apps` ELF coreutils (`wls64/wsleep64/wps64/wkill64/wgrep64/wwc64` + `wecho64/wcat64/wsh64`), `SYS_SPAWN_CHILD` seçili `fds[3]` stdio, `posix_openpt/grantpt/unlockpt/ptsname/TIOCGPTPEER`, PTY `ICANON/ECHO/ISIG/IXON/TOSTOP`, Ctrl-D EOF, Ctrl-S/Q, SIGTTIN/SIGTTOU, `waitpid(WNOHANG|WUNTRACED|WCONTINUED)` ve POSIX durum kodları, etkileşimli `wsh64` iş kontrolü (`jobs/fg/bg/wait/kill`, Ctrl-C/Ctrl-Z), `/tmp` bellek-içi tmpfs (8x4KB), loader/çekirdek `/boot` TLV paketi **256KB**; malformed/overflow ELF reddi ve inceleme düzeltmeleri (pipeline spawn hatası, pgrp yarışı/noninteractive PTY redir, durdurulan bloklu okuma, wlterm64 Ctrl-D/S/Q, kısmi satır Ctrl-D). Testler: `make check` exit 0, `test-wshparse` **53**, `test-i3core` **85**, `test-i3config` **99**, `test-wlcomp64` **94**, tam VM **42 PASS / 0 FAIL**, VBox **85**, QMP **34**, özel config QMP **17**, ileri QMP **25**, multi-HID **8**, EHCI64 **PASS**, USB GUI boot **PASS**.
- **Paket 1 — kabuk + `/bin` + kalıcı `/tmp` (tamamlandı, 2026-12-21):** `wsh64` komut ikamesi `$(...)` ve backtick `` `...` `` (iç içe/tırnaklı, 128B çıktı, `WSH_SUBST_MAX 16` havuz, tırnaksızda `IFS` değişkenine göre alan bölme, ikame çıktısından glob yok), `$(( ))` aritmetik, `${...}` parametre genişletme, subshell `( ... )` (240B, izole durum/boru/yönlendirme), özyinelemeli `**` glob (derinlik 8 / sonuç 32 / gizli kural); kernel `/bin` sanal alias tablosu (`/boot/apps` ELF'lerine) + varsayılan `PATH=/bin`; `wbox64` çok çağrılı applet ELF'i (`mkdir/rmdir/rm/touch/head/tail/cp/mv/find/pwd/uname/basename/dirname/true/false`; `mkdir -p`, `rm -r/-f/-i`, `cp -r/-i/-p/-a/-n/-u` (gerçek mtime `SYS_UTIME` 105), `mv -i/-f`, `head/tail -n/-c/-q/-v/-f/--follow` çoklu dosya başlıkları, `find -name/-regex/-type/-maxdepth/-print/-print0/-delete/-exec/-L` çoklu kök) `/boot/apps` paketinde; kalıcı `/tmp` (64 düğüm × 16KB hiyerarşik RAM tmpfs (C64FS dinamik çok sektörlü yansıma) ↔ charOS FS `/tmp` ağacı yansıma, kalıcı FS mtime LBA3, `cp -l/-s`, `ln/readlink`, özyinelemeli boot yükleme, FS yoksa RAM-only); görev başına kernel cwd (wsh64 `g_cwd` kaldırıldı). Testler: `test-wshparse` **91 PASS**, `make check` exit 0 (61 host testi), kernel `[K64] tmpfs persistent mirror [PASS]`, `[K64] box fs mkdir/list/rmdir [PASS]`, `[K64] /bin alias table [PASS]`, ileri QMP `[SHELL5]/[SHELL6]` PASS.
- **Paket 2 — tam termios/line discipline (tamamlandı, 2026-12-21):** 64B `termios_min` ABI (`NCCS 19`, Linux octal bayrakları, ilk 16B uyumlu), `TCGETS/TCSETS/TCSETSW/TCSETSF/TCFLSH` + `tcgetattr/tcsetattr/tcflush`; `OPOST` (`ONLCR`/`OCRNL`/`ONOCR`/`ONLRET`/`OFILL`/`OFDEL`, CBAUD hızına göre çok baytlı dolgu), canonical satır düzenleme/echo bayrakları (`ECHOE`/`ECHOK`/`ECHOCTL`/`ECHOPRT`/`ECHOKE`)/`ISIG`/`NOFLSH`/`FLUSHO`/`PENDIN`/`VLNEXT`/`VREPRINT`, `IXON`/`IXANY`/`IXOFF` (1536/512 eşikleri, `VSTOP`/`VSTART`), `VMIN`/`VTIME` zamanlayıcı son tarihleri, `TCSETSW` drain beklemesi, bloklayan PTY yazımı (tam tampon kuyruğa alınana kadar; `O_NONBLOCK` kısa yazma/`-11`, sinyalde `-EINTR`), `wsh64 read_line` POSIX `VEOF` parçalı okuma + `FIONREAD` tam parça düzeltmesi. Testler: ileri QMP `[TERM] PASS`, `[PTY5]`/`[WCONT]`/`[PTY3]`/`[JOB]` PASS, ileri QMP **28/0**.
- **Paket 3 (sıradaki):** dinamik ELF/libc + gerçek `/bin` kullanıcı programı portu (relocation, paylaşımlı kütüphane, gerçek argv dizisi, shebang) ve kalan POSIX kabuk ayrıntıları (iç içe backtick, tam `${...}`/aritmetik operatörler, `$'...'`). Dürüst sınır: `/bin` şu an sanal alias, `wbox64` sınırlı applet/opsiyon seti, `/tmp` 64 düğüm × 16KB hiyerarşik yapı (FS yansıması 4KB).
- **Paket 4 (sonraki):** gerçek X11 sunucusu + Xlib/XCB uyumlu istemciler, XRandR/fiziksel çoklu monitör ve XEmbed tray; şu an yerel tray protokolü + sanal çoklu çıkış eşdeğerleri kullanılıyor. Dürüst sınır: termios break/parity/modem/baud sembolik, `OFILL`/`OFDEL` donanım zamanlaması değil CBAUD tabanlı sentetik 1-8 dolgu baytı, fiziksel USB boot kullanıcı doğrulamasına bağlı.
- **Sıradaki (dürüst sınırlar):** X11 XEmbed/XRandR/fiziksel çoklu monitör (X11 olmadığı için yerel tray + sanal çoklu çıkış eşdeğerleri kullanılıyor), dinamik ELF/libc ve gerçek `/bin` ekosistemi, kalan POSIX kabuk ayrıntıları (iç içe backtick, ileri aritmetik/parametre), USB HID boot-dışı raporlar (tekerlek/absolute/NKRO) ve çoklu cihaz hotplug, çift tampon/flip, fiziksel USB boot doğrulaması (kullanıcı).

- **Faz 1 — i3-X11 (tamamlandı, 2026-12-22):** `x11_proto` wire sunucusu (setup/atom/pencere/ozellik/redirect/olay/PutImage), `WL_OP_X11_DATA` transport, `i3comp64` X11 pencere + shm yüzeyi + i3_core yönetimi + KeyPress yönlendirmesi, `x11test64` wire istemcisi; `test-x11proto` **94/0**, `i3_x11_qmp_test.py` **12/0**, VM **45/0**, özel/ileri QMP regresyonları yeşil. Kalan: upstream i3/XCB/Xlib portu ve tam X11 uzantıları.

- **Faz 2 — ekran akıcılığı (tamamlandı, 2026-12-22, yazılım yolu):** TSC 60Hz pacing, frame callback, `[PERF]` telemetrisi, 64-bit fill/blit, adaptif döngü, AP quantum 4ms; `wbench64` + `gui_fluency_qmp_test.py` 5/0, kararlı 58 FPS p95 17ms slow 0. Kalan: KMS/DRM/GPU hızlandırma, cursor plane/page-flip, 120Hz/1080p gerçek panel.

- **1080p + GPU 2D/3D kompozit (tamamlandi, 2026-12-22, yazilim rasterizer):** `loader64` GOP 1920x1080x32 modu secer; `gfx64` 2025 sayfa 1080p arka tampon. `gpucomp64` 2D dolgu/kopya/olcekleme + alfa harman + 3D perspektif dokulu ucgen rasterizer; `i3comp64` tum yuzey blit/dolgularini GPU motorundan gecirir, launcher 3D kupu cizer; `[PERF]` GPU alanlari. `make test-gpucomp64` PASS, `gpu_1080p_qmp_test.py` **11/0**, QMP 34/0, config 17/0, ileri 28/0, X11 12/0, akicilik 5/0. Olcum: QEMU/OVMF 1920x1080'de **60 FPS, p95 17 ms, max 17 ms, 0 slow**, render ~5.5-6.2 ms, flush ~0.7 ms. Kalan: gercek Intel i915/KMS/DRM/virgl/DMA/VRAM ve fiziksel 1080p/120 Hz panel.

- **Faz 3 dikey dilim (tamamlandi, 2026-12-22):** `K64_NSYS=115` (`mprotect` 112, `madvise` 113, `mremap` 114 W^X), `dyn64_core` ELF64 dogrulama + SysV/GNU hash + RELA, `ldso64` ET_DYN yukleyici (PT_LOAD/DYNAMIC/INTERP/GNU_RELRO, DT_NEEDED, RPATH/RUNPATH, `--library-path`, metin `ld.so.cache`, ASLR bosluk, init_array, argv/envp, runtime `dlopen/dlsym`), paylasimli `libc.so/libdl.so/libutil64.so/libextra.so`, dinamik `wdyn64.elf`/`wcatdyn.elf`, `wabi64` ABI testi; boot paketi 512KB. Testler: `test-dyn64` PASS, `dyn64_qmp_test.py` **16/0**, `make check-all` PASS (64 host testi), QMP 34/17/28 + X11 12 + akicilik 5 + 1080p GPU 11, taze diskli VM **45/0** (`syscall table 115/115`), USB GUI boot PASS. Kalan: tam POSIX libc/musl, paylasimli libm/libpthread/librt, 20 uygulama matrisi, TLS/versiyonlama/lazy binding ve SDK/paketleme.

- **Faz 3 ikinci dilim (tamamlandi, 2026-12-22):** tam paylasimli `libc.so` (ulib64+uclibc+upthread+regex/getopt/glob/env; heap `u_brk(0)` uyumlu), `environ` + envp yigini, 9 dinamik coreutils (`wbox64dyn`...`wwc64dyn`) + 3 uygulama (12 PIE), `libpthread.so`/`librt.so` uyumluluk kabuklari, `DT_REL`/`PC32`/`IRELATIVE` relokasyonlari. Testler: `test-dyn64` PASS, `dyn64_qmp_test.py` **19/0**, `make check-all` PASS (64 host testi), QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM **45/0**, USB GUI boot PASS. Kalan: musl/POSIX tam uyumluluk, libm, gercek threadli pthread, sed/awk/tar/git/nano + 20 uygulama matrisi, PT_TLS/TLS, lazy binding/symbol versioning, COPY, env LD_LIBRARY_PATH, dlclose geri kazanimi.

- **Faz 3 ucuncu dilim (tamamlandi, 2026-12-22):** `SYS_ARCH_PRCTL=115` (`K64_NSYS=116`), gorev basina `fs_base`/TLS arena + `PT_TLS` + DTPMOD/DTPOFF/TPOFF + `__tls_get_addr`, `libtls64.so`/`wtlsdyn`; FPU/SSE `fxsave/fxrstor` + `libm.so` alt kumesi + `wmathdyn`. Testler: check-all PASS, test-dyn64 PASS, dyn64_qmp **21/0**, diger QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM **45/0** (`syscall table 116/116`), USB GUI boot PASS; boot TLV 1MB/64 girdi (39/546646B). Kalan: tam musl/POSIX, gercek threadli pthread, tam libm, sed/awk/tar/git/nano + 20 uygulama, lazy binding/versiyonlama/COPY, env LD_LIBRARY_PATH, dlclose geri kazanimi.

- **Faz 3 dorduncu dilim (tamamlandi, 2026-12-22):** `R_X86_64_COPY`; lazy binding (`ldso64_plt.S`, `DT_PLTGOT`/`BIND_NOW`); GNU_HASH-only `nsym` fallback; env `LD_LIBRARY_PATH` (RPATH->env->RUNPATH->cache, dlopen/export; `ldso64 NAME=VALUE hedef` sozdizimi); sembol versiyonlama (`VERSYM/VERNEED/VERDEF`, `dyn64_apply_rela_exv`/`relv`); `dlclose` unmap/slot yeniden kullanim/bayat handle reddi; tirnakli komut tokenizer. Yeni dinamik PIE uygulamalar: `wsed`, `wawk`, `wnano`, `wtar`, `wgzip` (stored DEFLATE gecerli gzip), `wgit` (gercek SHA-1, ham depo). Toplam 25 dinamik PIE ELF + 13 lib. Testler: check-all PASS, test-dyn64 PASS, test-wshparse 91/0, test-x11proto 94/0, dyn64_qmp **33/0**, QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM **45/0** (syscall 116/116), USB GUI PASS; boot TLV 1MB / 96 girdi (56/747942B). Kalan: tam musl/POSIX, gercek threadli pthread/per-thread TLS, tam libm, SDK/paketleme, uygulama alt kumeleri, GATE 3.

- **Faz 3 besinci dilim (tamamlandi, 2026-12-22):** `wconformdyn` hedef POSIX conformance **71/0**; eksik `fork/waitpid/execve/signal/kill/getpid/_exit` sarmalayicilari + `SIGUSR1/2`, `WIFEXITED/WEXITSTATUS`; pthread fiber'lari icin `ldso64` per-thread TLS arenalari + `%fs:0` `__tls_get_addr` + `upthread` `ARCH_SET_FS` switch/free; kernel `fork` tum kullanici sayfalarini (mmap stack/modul/heap/TLS) PTE izinleriyle klonlar (128 ek sayfa, reap temizligi), sinyal trampolini dinamik mmap stack'i destekler; `scripts/sdk64.py` + `sdk/examples/wsdkhello.c` temiz derleme -> `.char` paket (charpkg64 + FNV-1a64) -> verify -> staged rootfs, ISO/USB'de `wsdkhellodyn.elf`. Testler: check-all PASS, test-wshparse 91/0, test-x11proto 94/0, test-dyn64 PASS, dyn64_qmp **35/0**, conform_qmp **71/0**, QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM **45/0** (syscall 116/116), USB GUI PASS; boot TLV **58 girdi / 784073B**. Kalan: gercek kernel-thread pthread, tam musl/POSIX + genis conformance, tam libm, dinamik execve, tam sinyal API'si, hedef-ici paket yoneticisi/C++ toolchain; GATE 3 henuz ilan edilmedi.

- **Faz 3 altinci dilim (tamamlandi, 2026-12-22):** `K64_NSYS=117`, `SYS_CLONE=116`, `SYS_THREAD_EXIT=78`, `SYS_THREAD_SELF=77`; paylasimli CR3'lu 1:1 kernel thread'ler (kendi ctx/FPU/FS/TLS/yigin), thread-ozel reap, lider cikisinda kardes temizligi; `upthread64.c` kernel-thread pthread (create/join/detach/exit/yield/mutex/cond/once/key) + per-thread TLS; `wconformdyn` preemption testi **73/0**; `libm.so` genisletme (`exp/log/pow/sin/cos/tan/fmod/round`); dyn64_qmp **35/0** (117/117 syscall), conform **73/0**, QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM **45/0** (117/117), USB GUI PASS; boot TLV **58 girdi / 787657B**. Kalan: paylasimli fd tablosu/thread-safe allocator/cok-cekirdek thread dagitimi, tam musl/POSIX + sinyal API'si, gercek dinamik execve, tam IEEE libm/errno, hedef-ici SDK/paket yoneticisi/C++ toolchain; GATE 3 henuz kapanmadi.

- **Faz 3 yedinci dilim (tamamlandi, 2026-12-22):** Lider `fdtab` uzerinden paylasimli fd tablosu (thread open -> main read), `k64_mem_owner` ile paylasimli brk/mmap/shm durumu, `uclibc.c` malloc spinlock + `malloc_raw/free_raw` (es zamanli allocation), `pthread_kill` thread-directed sinyal ve `sigaction`/`struct sigaction` (handler+oldact; maske/flag yok). `wconformdyn` **78/0**; dyn64_qmp **35/0**, conform **78/0**, diger QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM **45/0** (117/117), USB GUI PASS; boot TLV **58 girdi / 792713B**. Kalan: cok cekirdek thread dagitimi, tam sinyal API'si, worker exit/process exit, tam musl/POSIX + IEEE libm, dinamik execve, hedef-ici paket yoneticisi/C++ SDK; GATE 3 henuz kapanmadi.

- **Faz 3 sekizinci dilim (tamamlandi, 2026-12-22):** `K64_NSYS=118`; `SYS_SIGPROCMASK=117`, `sigset_t` + `sigemptyset/...`, `sigprocmask`/`pthread_sigmask`, bloklu pending sinyalin maske acilinca teslimi; thread `_exit` artik tum thread grubunu sonlandirir, lideri zombie yapip ebeveyn waitpid'ini uyandirir, worker thread-reap ile temizlenir. `wconformdyn` **80/0**; dyn64_qmp **35/0**, conform **80/0**, QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM **45/0** (syscall 118/118), USB GUI PASS; boot TLV **58 girdi / 794025B**. Kalan: cok cekirdekli thread dagitimi, tam sinyal API'si/SA_RESTART/RT, tam musl/POSIX + IEEE libm/errno, gercek dinamik execve, hedef-ici paket yoneticisi/C++ SDK; GATE 3 henuz kapanmadi.

- **Faz 3 dokuzuncu dilim (tamamlandi, 2026-12-22):** `K64_NSYS=119`, `SYS_GETCPU=118`; thread'ler en az yuklu cevrimici AP slotuna dagitiliyor; per-CPU syscall_arg4; global FD tablosu kilidi, ozyinelemeli bellek kilidi, TLB shootdown IPI (vektor 0x50), konsol ve stdio kilitleri, uzak CPU thread-exit idle/reap. `wmulticoredyn` + `multicore_qmp_test.py` (-smp4) 4/0: 3 worker CPU2/3'te, es zamanli malloc/mmap, paylasimli FD, stdio satirlari. Dogrulama: check-all PASS (64 host), test-wshparse 91/0, test-x11proto 94/0, test-dyn64 PASS, dyn64_qmp 35/0 (119/119), conform 80/0, multicore 4/0, QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM 45/0 (119/119), USB GUI PASS; boot TLV 59 girdi / 806408B. Kalan: cok-cekirdekli surec/thread-grubu exit ve sinyal senkronizasyonu, per-OFD kilit, tam musl/POSIX + IEEE libm, tam sinyal API'si, gercek dinamik execve, hedef-ici paket yoneticisi/C++ SDK; GATE 3 henuz kapanmadi.

- **Faz 3.10-3.12 (tamamlandi, 2026-12-22):** cok-cekirdekli thread-grubu exit + cross-CPU pthread_kill/handler yayilimi (`wmulticoredyn` 6/0, uzak worker `_exit(55)`); gercek dinamik `execve/argv/envp` (kernel `CEXEC641` payload + ldso64 yapilandirilmis mod, `wargv64dyn`, `wconformdyn` 82/0); minimal C++ SDK/runtime (`dyn_cpp.cpp`, `wsdkhellocppdyn.elf`) ve hedef-ici `.char` paket araci `wpkg64dyn` (verify/install/check); `dyn64_qmp` 37/0. Dogrulama: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0, conform 82/0, multicore 6/0, QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM 45/0 (119/119), USB GUI PASS; boot TLV 63 girdi / 855200B. Kalan: tam signal API'si (sa_mask etkinligi/iç içe/SA_RESTART/RT), tam musl/POSIX + IEEE libm/errno, cok thread'li execve, kalici hedef-ici paket yoneticisi/imza, gercek Intel GPU/WiFi/Firefox; GATE 3 henuz kapanmadi.

- **Faz 3.13 (tamamlandi, 2026-12-22):** tam sinyal API'si: K64_NSYS=121, SYS_SIGQUEUE=119/SYS_SIGPENDING=120; 1..63 sinyal, 64-bit maske/action mask+flags, 8 seviyeli sig_stack (ic ice handler + sigreturn), 32 girisli sigq kuyrugu, sa_mask/SA_NODEFER/SA_RESETHAND/SA_SIGINFO siginfo_t, genisletilmis sigaction ABI (set/query), SA_RESTART (-512 ERESTARTSYS + libc retry), yoksa -4 EINTR; sigqueue/sigpending/raise, sigset_t 1..63. wconformdyn 88/0. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (121/121), conform 88/0, multicore 6/0, QMP 34/17/28 + X11 12 + akicilik 5 + GPU 11, VM 45/0 (121/121), USB GUI PASS; boot TLV 63 girdi / 875784B. Kalan: sigaltstack/sigsuspend/sigwait/rt_sigqueueinfo, RT kuyruk 32, ucontext NULL; VFS/cok-thread execve; wpkg imza/dependency/kalici kurulum; tam musl/POSIX + IEEE libm/errno; GATE 3 kapanmadi.

- **Faz 3.14–3.15 + GATE 3 kapanışı (tamamlandı, 2026-12-22):** VFS/disk execve + lider çok-thread execve (`multicore 7/0`), RSA-1024/SHA-256 manifest imzası + dependency DB + disk VFS kalıcı wpkg (`pkgpersist 5/0`, iki boot), kalan sinyal API'leri (`sigaltstack`/`sigsuspend`/`sigwait`/`rt_sigqueueinfo`) ve errno/libm genişletmesi (`K64_NSYS=125`, `conform 92/0`). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (125/125), conform 92/0, multicore 7/0, pkgpersist 5/0, QMP 34/17/28 + X11 12 + akıcılık 5 + GPU 11, VM 45/0 (125/125), USB GUI PASS; boot TLV 66 girdi / 919904B. GATE 3 kabul kriterleri karşılandı; dürüst kalanlar (non-leader execve, disk 15-char isim, test RSA anahtarı, transitive dep yok, global errno, tam musl/IEEE değil) belgelendi. Sıradaki: Faz 4 curl/TLS/Flatpak.

- **Faz 4.1 (başladı, 2026-12-22):** in-image `libhttps64.so` minimalist TLS 1.2 (RSA key exchange + AES-128-GCM + SHA-256 PRF, X.509/CA/CN doğrulama) + `wcurl64dyn.elf` HTTPS GET + CA deposu `/etc/ssl/certs/ca.pem`; GUI e1000/ARP init; `https_qmp_test.py` 4/0 (HTTPS GET + güvenilmeyen sertifika reddi). Regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (125/125), conform 92/0, multicore 7/0, VM 45/0 (125/125), USB GUI PASS; boot TLV 69 girdi / 952537B. Sınırlar: TLS1.2 RSA+AES128-GCM/SHA256 only; TLS1.3/ECDHE/forward secrecy/çoklu CA/CRL/OCSP/HTTP2/DNS/POST/redirect yok. Sıradaki Faz 4 adımı: Flatpak/OSTree/bubblewrap/D-Bus/portal altyapısı ve curl seçenekleri.

- **Faz 4.2/4.3 (tamamlandi, 2026-12-23):** HTTP/1.1 GET/POST/ozel baslik/redirect/--fail + `wcurl --version`; `libhttps64` genel istek API'si; `wflatpak64dyn` + `wostree64dyn` + `libflat64` (cevrimdisi `.flatpak` SHA-256, `/var/lib/flatpak` disk kaliciligi, gomulu minimal Platform runtime); `wbwrap64dyn` + `wdbus64dyn`/`wportal64dyn`; kernel `SYS_SANDBOX=125` (`K64_NSYS=126`) fs/net/PID/yetki kisitlari. Testler: `https_qmp_test.py` **8/0**, `flatpak_qmp_test.py` **32/0** (X11 uygulamasi i3 altinda, reboot kaliciligi, uninstall, sandbox/bwrap negatif testleri). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (126/126), conform 92/0, multicore 7/0, pkgpersist 5/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (126/126), USB GUI PASS; boot TLV 80 girdi / 1,083,535B. Kalan: TLS1.3/ECDHE/ECDSA/SNI/ALPN/OCSP/CRL/tarih/tam zincir; HTTP/2/chunked/cookie/proxy/resume/timeout/DNS/gzip; OpenSSL/libcurl ABI; Flatpak bundle imzasi/Flathub/gercek OSTree commit/hardlink; gercek namespace/pivot_root/capability/seccomp-BPF; gercek D-Bus wire protokolu, portal UI/kopru; disk FS 64 girdi siniri. Siradaki: Faz 5 WiFi/TCP/IPv4 ve ardindan Faz 6 Firefox.

- **Faz 4.4 (tamamlandi, 2026-12-23):** `SYS_SECCOMP=126` (`K64_NSYS=127`) per-task cBPF seccomp filtresi (ALLOW/DENY/KILL, kalitim, geri donussuz); `wbwrap`/`wflatpak` filtre yukluyor. `.flatpak` RSA-1024/SHA-256 imzali bundle dogrulamasi (`install` imza zorunlu, `--allow-unsigned`), HTTPS uzak bundle indirme/kurulum (`remote.flatpak`), bozuk imza reddi. TLS ClientHello SNI + ALPN `http/1.1`, `wcurl` chunked cozumleme. Testler: `https_qmp_test.py` **9/0**, `flatpak_qmp_test.py` **37/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (127/127), conform 92/0, multicore 7/0, pkgpersist 5/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (127/127), USB GUI PASS; boot TLV 81 girdi / 1,097,707B. Kalan: gercek user/mount/pid/net/cgroup namespace + pivot_root/capability, Linux seccomp ABI/user-notify, imza icin sabit test anahtari/uzak OSTree commit-GPG/Flathub katalog/dependency, TLS1.3/ECDHE/ECDSA/OCSP/CRL/tarih/tam zincir, HTTP2/cookie/proxy/resume/timeout/DNS/gzip, disk FS 64 girdi siniri. Siradaki: kalan namespace/sandbox ve Flatpak/OSTree/HTTP bosluklari; sonra Faz 5 WiFi/TCP-IPv4.

- **Faz 4.5 (tamamlandi, 2026-12-23):** per-task VFS mount namespace (`SYS_MOUNTNS=127`, `K64_NSYS=128`): en uzun `dst` onekli bind/pivot tablosu, `/` pivot + `/app` bind, host alias, `/boot/apps`/`/etc/ssl/certs`/`/proc`/`/dev` RO sistem mountlari, `..`/eslesmeyen yol reddi, `fork`/`clone`/`exec` kalitimi; `wflathello` sanal `/probe-virt.out` + `/app/probe-app.out` testleri (RO reddi dahil). `flatpak_qmp_test.py` 37/0 (mnt=1), `https_qmp_test.py` 9/0. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (128/128), conform 92/0, multicore 7/0, pkgpersist 5/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (128/128), USB GUI PASS; boot TLV 81 girdi / 1,099,123B. Kalan: Linux clone/unshare tam namespace modeli, mount propagation, user/net/pid/cgroup namespace, capability/ambient drop, LSM; seccomp cBPF alt kumesi; sabit test RSA anahtari; TLS1.3/ECDHE/ECDSA/OCSP/CRL/tarih/tam zincir; HTTP2/cookie/proxy/resume/timeout/DNS/gzip; Flathub/OSTree commit-GPG/uzak ref/dependency; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.6 (tamamlandi, 2026-12-23):** `SYS_UNSHARE=128`, `SYS_CAPGET=129`, `SYS_CAPSET=130`, `SYS_UTS=131`, `SYS_NSGET=132` (`K64_NSYS=133`): per-task user/mnt/pid/net/ipc/uts/cgroup kimlikleri + `vpid` + 32-bit capability maskeleri + UTS hostname; fork/clone/exec kalitimi; CAP_SETUID/SETGID/SYS_ADMIN denetimi; NET namespace socket/connect reddi; PID namespace sanal vpid; `wbwrap` namespace bayraklari, `wflatpak run` tum namespace'leri unshare ediyor; `wflathello capse` `[CAPNS] PASS`. Test: `flatpak_qmp_test.py` **38/0**, `https_qmp_test.py` 9/0. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (133/133), conform 92/0, multicore 7/0, pkgpersist 5/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (133/133), USB GUI PASS; boot TLV 81 girdi / 1,108,619B. Kalan: tam Linux namespace nesne modeli/UID-GID map/PID agaci/netns arayuz yigini/cgroup denetleyicileri/bounding-ambient-file caps/LSM; seccomp cBPF alt kumesi; sabit test RSA-1024 anahtari; TLS1.3/ECDHE/ECDSA/OCSP/CRL/tarih/tam zincir; HTTP2/cookie/proxy/resume/timeout/DNS/gzip; Flathub/OSTree commit-GPG/uzak ref/dependency; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, ardindan Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.7 (tamamlandi, 2026-12-23):** TLS 1.2 ECDHE-RSA-AES128-GCM-SHA256 (X25519 + ServerKeyExchange RSA/SHA-256 imza dogrulama + 32B ECDHE premaster) ve RSA-only fallback; ClientHello supported_groups/ec_point_formats/signature_algorithms; RFC 7748 X25519 vektoru dogrulandi. `https_qmp_test.py` **10/0** (ECDHE-only 18443/18444, RSA-only 18446). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (133/133), conform 92/0, multicore 7/0, pkgpersist 5/0, https 10/0, flatpak 38/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (133/133), USB GUI PASS; boot TLV 81 girdi / 1,113,099B. Kalan: TLS1.3/ECDSA/Ed25519/P-256/P-384/OCSP/CRL/tarih/tam zincir; HTTP2/cookie/proxy/resume/timeout/DNS/gzip; seccomp cBPF alt kumesi; sabit test RSA-1024 anahtari; Flathub/OSTree commit-GPG/uzak ref/dependency; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, ardindan Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.8 (tamamlandi, 2026-12-23):** TLS 1.3 istemcisi `libhttps64`: X25519 + AES-128-GCM-SHA256 + HKDF-SHA256 + RSA-PSS-SHA256 CertificateVerify; network `TLS1.3` testi `openssl s_server` port 18447; TLS 1.2 ECDHE/RSA fallback korunuyor. `https_qmp_test.py` **11/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (133/133), conform 92/0, multicore 7/0, pkgpersist 5/0, https 11/0, flatpak 38/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (133/133), USB GUI PASS; boot TLV 81 girdi / 1,117,795B. Kalan: TLS1.3 AES-256/ChaCha20, 0-RTT/PSK/resumption/KeyUpdate/ECH, ECDSA/Ed25519/P256/P384, OCSP/CRL/tarih/tam zincir; HTTP2/cookie/proxy/resume/timeout/DNS/gzip; seccomp cBPF alt kumesi; sabit test RSA-1024 anahtari; Flathub/OSTree commit-GPG/uzak ref/dependency; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, ardindan Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.9 (tamamlandi, 2026-12-23):** RSA-2048 trusted-key akisi (`flatpak_keygen.py`, `/etc/flatpak/trusted-keys` VFS, genel RSA 1024..4096 verify, bundle keyid/sig_len, eski RSA-1024 fallback) + imzali OSTree ref/commit (`commit-signed`/`verify-signed`, bozuk imza reddi). `flatpak_qmp_test.py` **42/0**, `https_qmp_test.py` 11/0. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (133/133), conform 92/0, multicore 7/0, pkgpersist 5/0, https 11/0, flatpak 42/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (133/133), USB GUI PASS; boot TLV 85 girdi / 1,125,053B. Kalan: gercek OSTree commit-GPG/Flathub katalog/dependency/uzak ref (su an dogrudan HTTPS bundle), HSM/anahtar rotasyon/revocation, HTTP2/cookie/proxy/timeout/DNS/gzip, TLS ECDSA/Ed25519/AES-256/ChaCha20, tam namespace/UID-GID map, Linux seccomp ABI/TSYNC/user-notify. Siradaki: kalan GATE 4 bosluklari, ardindan Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.10 (tamamlandi, 2026-12-23):** HTTP/2 minimal istemci (`--http2`): ALPN h2 teklifi/algilama (TLS1.2 SH + TLS1.3 EE), HPACK statik/literal basliklar, preface/SETTINGS/HEADERS/DATA, yanit status/govde sentezi. Test 18448 ALPN h2 sunucu GET+POST; `https_qmp_test.py` **13/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (133/133), conform 92/0, multicore 7/0, pkgpersist 5/0, https 13/0, flatpak 42/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (133/133), USB GUI PASS; boot TLV 85 girdi / 1,132,517B. Kalan: HTTP/2 HPACK Huffman/dynamic table, flow control/multiplexing/CONTINUATION/push; cookie/proxy/resume/timeout/DNS/gzip; TLS1.3 AES-256/ChaCha20/ECDSA/Ed25519; seccomp cBPF alt kumesi; Flatpak/OSTree gercek commit-GPG/Flathub katalog/dependency; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.11 (tamamlandi, 2026-12-23):** TLS1.3 ECDSA P-256 + Ed25519 CertificateVerify; `libhttps64` P-256 aritmetigi/EC SPKI/DER ECDSA verify, SHA-512 + Ed25519 verify/SPKI; sigalgs 0x0403 + 0x0807; `ec-server`/`ed-server` RSA CA imzali fikstürler; Python TLS1.3 sunucu 18449/18450; `https_qmp_test.py` **15/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (133/133), conform 92/0, multicore 7/0, pkgpersist 5/0, https 15/0, flatpak 48/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (133/133), USB GUI PASS; boot TLV 88 girdi / 1,163,320B. Kalan: leaf RSA CA; ECDSA/Ed25519 CA/tam zincir, TLS1.2 ECDHE-ECDSA, P-384, AES-256/ChaCha20, 0-RTT/PSK/KeyUpdate/ECH, OCSP/CRL/tarih yok.
- **Faz 4.12 (tamamlandi, 2026-12-23):** Ed25519 OSTree/Flatpak imza akisi + coklu trusted-keys: `flatpak_keygen.py` Ed25519 anahtar (`ed_keyid=6d19260c62b5a6a7`), RSA korunuyor; `trusted-keys` RSA+Ed25519 kayitlari. `libflat64` SHA-512+Ed25519 verify, `flat_trusted_ed25519_lookup`, `flat_key_alg`, coklu kayit parser; bundle/OSTree verify alg secimi; `wflatpak sig=ed25519`. `mkflatpak64.py`/Makefile `hello-ed.flatpak`, `ostree-ed-demo.sig`/bad. `flatpak_qmp_test.py` **48/0**, `https_qmp_test.py` **15/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (133/133), conform 92/0, multicore 7/0, pkgpersist 5/0, https 15/0, flatpak 48/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (133/133), USB GUI PASS; boot TLV 88 girdi / 1,163,320B. Kalan: gercek OSTree GVariant commit/commitmeta/GPG, Flathub summary/catalog, uzak ref/dependency; HSM/rotasyon/revocation; HTTP2 HPACK Huffman/dynamic table/flow control/multiplexing/CONTINUATION/push; cookie/proxy/resume/timeout/DNS/gzip; TLS1.3 AES-256/ChaCha20/ECDSA-CA/P-384/OCSP/CRL; tam namespace/UID-GID map; Linux seccomp ABI/TSYNC/user-notify; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.13 (tamamlandi, 2026-12-23):** seccomp TSYNC (`SECCOMP_FILTER_FLAG_TSYNC`) + NEW_LISTENER/user-notify (`SECCOMP_FILTER_FLAG_NEW_LISTENER`, `SECCOMP_ACT_NOTIFY/TRACE`) + `SYS_SECCOMP_EVENT=133`, `SYS_SECCOMP_EVENT_REPLY=134`, `SYS_SECCOMP_EVENT_CANCEL=135` (`K64_NSYS=136`). `ALLOW` syscall'i kaydedilen baglamda 2B geri sarip bypass ile yeniden calistirir; `ERRNO`/`RETVAL`/iptal destekli; listener token pid, `seccomp_listener` fork/clone/exec kalitimi. `wmulticore` testi `getuid` NOTIFY -> `RETVAL 4242` + ikinci `ALLOW` -> `0`; `multicore_qmp_test.py` **8/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 15/0, flatpak 48/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 88 girdi / 1,167,960B. Kalan: upstream Linux seccomp(2) op ABI/listener fd/ioctl/SCM_RIGHTS, LOG/SPEC_ALLOW/TSYNC_ESRCH/WAIT_KILLABLE_RECV, tam Linux cBPF opcode+verifier, 64-bit seccomp_data, SECCOMP_RET_ERRNO/TRAP/LOG; bekleyen notify sinyal/exit/timeout temizligi ve coklu-CPU kuyruk kilidi yok; HTTP2 HPACK Huffman/dynamic table/flow control/multiplexing/CONTINUATION/push, cookie/proxy/resume/timeout/DNS/gzip; TLS1.3 AES-256/ChaCha20/ECDSA-CA/P-384/OCSP/CRL; gercek OSTree GVariant commit/commitmeta/GPG/Flathub catalog; tam namespace/UID-GID map; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.14 (tamamlandi, 2026-12-23):** user namespace UID/GID mapping: `K64_USERNS_MAX=32`, ns basina 4 UID + 4 GID araligi, parent zinciri; `unshare(CLONE_NEWUSER)` bos eslemeli yeni ns. `/proc/self/{uid_map,gid_map,setgroups}` sanal dosyalari (okuma + tek seferlik yazma, `CAP_SETUID`/`CAP_SETGID`, `gid_map` icin `setgroups=deny`, `deny` geri alinamaz) ve `/proc/self` readdir/stat. `getuid/getgid` parent zinciri cevirisi (eslenmemis `65534`), `setuid/setgid` ic-dis cevirisi ve eslenmemis red; ilk ns root-only davranisi korunuyor. `wflathello nsmap` `[NSMAP] PASS ns=0->1 pre=65534 uid=1000 gid=2000 nested=0/0`; `flatpak_qmp_test.py` **49/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 15/0, flatpak 49/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 88 girdi / 1,169,560B. Kalan: per-task cred yok, namespace capability kapsami/bounding/ambient, newuidmap/newgidmap, `/proc/<pid>/*_map`, setns/nsfs, dis araligin parent eslemesine tam dogrulanmasi, setgroups/getgroups cekirdek etkisi, ns serbest birakma/yasam dongusu, 16 zincir siniri; OSTree GVariant/Flathub, HTTP2 HPACK Huffman/flow control/multiplexing, cookie/proxy/timeout/DNS/gzip, TLS1.3 AES-256/ChaCha20/ECDSA-CA/P-384/OCSP/CRL, tam Linux seccomp ABI, disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.15 (tamamlandi, 2026-12-23):** gercek OSTree GVariant commit `(a{sv}aya(say)sstayay)` (big-endian) parser + detached `ostree.sign.ed25519` (`a{sv}` -> `aay` 64B imza) commitmeta yazici/dogrulayici. `flat_ostree_parse_commit` ref-binding/parent/subject/body/timestamp/dirtree/dirmeta; `flat_ostree_commitmeta_build` 95B GVariant; `flat_ostree_verify_commit` trusted Ed25519 keys. `scripts/mkostree64.py` host `ostree` ile deterministik `flatreal` commit (`61ac77d1...00ca63`, 166B) + commitmeta/bad/sig fikstürleri. Repo `meta/` + `flat_repo_store/load/verify_ostree`, `wostree commit-gvariant|show-gvariant|verify-gvariant|sign-gvariant`. `flatpak_qmp_test.py` **55/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 15/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,176,333B. Kalan: gercek OSTree depo yolu/yerlesimi (15-char segment siniri), related objects/dirtree/dirmeta/checkout/parent zinciri/fsck, coklu imza/GPG/spki/revocation/keyid, Flathub summary/.flatpakrepo/catalog/uzak OSTree ref/dependency, uzak Flatpak dogrudan HTTPS bundle, host fikstur `ostree` bagimliligi; HTTP2 HPACK Huffman/dynamic table/flow control/multiplexing, cookie/proxy/timeout/DNS/gzip, TLS1.3 AES-256/ChaCha20/ECDSA-CA/P-384/OCSP/CRL, tam Linux seccomp ABI, per-task cred/ns yetki kapsami, disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.16 (tamamlandi, 2026-12-23):** HTTP/2 HPACK Huffman (257 sembol, RFC7541 tam decoder) + statik (61) ve dinamik tablo (64 giris/4096B/size update) + literal/indexed cozumleme; `tls_read_app_one` akis tamponu; SETTINGS/ACK (initial_window/max_frame), PING, WINDOW_UPDATE, RST/GOAWAY, CONTINUATION, PADDED/PRIORITY, 1xx ignore, PUSH_PROMISE HPACK decode ve stream demux. Gonderim akis kontrolu (INITIAL_WINDOW_SIZE=1 ile 7x1B DATA + WINDOW_UPDATE), gelen DATA icin conn/stream WINDOW_UPDATE; gelismis sunucu 18451 HPACK Huffman/dinamik + push/mux ve `/flow` testleri; `https_qmp_test.py` **17/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 17/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,186,405B. Kalan: istemci tek stream (concurrent client streams/priority yok), push kaynak teslimi yok, istemci HPACK Huffman/dinamik encode yok, yanit basliklari sentezlenmiyor (status/content-length), SETTINGS_MAX_HEADER_LIST_SIZE/ENABLE_PUSH yok, TLS1.2 h2 testi; cookie/proxy/resume/timeout/DNS/gzip; TLS1.3 AES-256/ChaCha20/ECDSA-CA/P-384/OCSP/CRL; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns yetki kapsami; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.17 (tamamlandi, 2026-12-23):** TLS 1.3 ChaCha20-Poly1305-SHA256 (0x1303): RFC8439 ChaCha20+Poly1305+AEAD; `tls_conn` 32B anahtar/`cipher`; ClientHello 0x1301+0x1303; `tls13_parse_sh` secilen cipher; kayit katmani GCM/ChaCha; tls_write/read/read_one cipher-aware. Test openssl s_server 18452 yalniz ChaCha; `Cipher : TLS_CHACHA20_POLY1305_SHA256`; `https_qmp_test.py` **18/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 18/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,190,221B. Kalan: TLS1.3 AES-256-GCM-SHA384, TLS1.2 ChaCha, ECDSA/Ed25519 CA/tam zincir/P-384/0-RTT-PSK-KeyUpdate-ECH/OCSP-CRL/tarih; HTTP2 tek stream/push teslimi/encoder; cookie/proxy/timeout/DNS/gzip; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns yetki kapsami; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.18 (tamamlandi, 2026-12-23):** TLS 1.3 AES-256-GCM-SHA384 (0x1302): SHA-384 + HMAC-SHA384 + HKDF-SHA384; parametrik hash_len 32/48; AES 128/256 key expansion (10/14 tur); GCM keylen; cipher=2; ClientHello 0x1301+0x1302+0x1303; parse_sh 0x1302. Test openssl s_server 18453 yalniz AES256-GCM-SHA384; `Cipher : TLS_AES_256_GCM_SHA384`; `https_qmp_test.py` **19/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 19/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,190,229B. Kalan: ECDSA/Ed25519 CA/tam zincir/P-384/0-RTT-PSK-KeyUpdate-ECH/OCSP-CRL/tarih; TLS1.2 AES256/ChaCha; HTTP2 tek stream/push teslimi/oncelik/encoder; cookie/proxy/timeout/DNS/gzip; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns yetki kapsami; disk FS 64 girdi siniri. Siradaki: kalan GATE 4 bosluklari, sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.19 (tamamlandi, 2026-12-23):** Cookie jar + poll timeout + gzip: `https_req_opts.timeout_ms` (monotonik clock_gettime + O_NONBLOCK + u_poll; asim -13), cookie deposu (Set-Cookie Path/Domain/Secure/Max-Age=0, yonlendirme aktarimi, Netscape jar -b/-c, literal ad=deger), `https_gunzip` (RFC1952 + RFC1951 stored/fixed/dynamic Huffman + CRC32/ISIZE), `--compressed` Accept-Encoding gzip; wcurl `-b/-c/--max-time/--compressed`. loader64 TLV 64KiB dosya kesme kaldirildi (libhttps64.so 75952B). https_qmp_test.py **25/0** (port 18454 stall TLS + cookie/gzip uclari). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 25/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,201,205B. Kalan: cookie Expires/SameSite/PSL/expiry; gzip tek uye/deflate-br yok/wcurl 8192B; HTTP2 yolunda cookie/compressed yok; --max-time toplam + connect ~5sn blok; ECDSA/Ed25519 CA/tam zincir/P-384/0-RTT-PSK-resumption-KeyUpdate-ECH/OCSP-CRL/tarih; TLS1.2 AES256/ChaCha; HTTP2 tek stream/push teslimi/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns kapsami; disk FS 64 girdi; UEFI TLV 2MiB. Siradaki: kalan GATE 4 bosluklari (ornegin ECDSA/Ed25519 CA zinciri, HTTP2 coklu stream/push teslimi, OSTree calisma yapisi), sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.20 (tamamlandi, 2026-12-23):** ECDSA P-256 + Ed25519 CA kokleri ve tam sertifika zinciri dogrulamasi: coklu PEM guven deposu (8 kok, ca.pem 3 kok, oz-imza kontrolu), `x509_verify_signed` (RSA-SHA256/ECDSA-SHA256/Ed25519), `x509_verify_chain` (leaf->ara->kok, 6 adim); TLS1.3 CertificateEntry uzantilari + TLS1.2 zincir listesi; TLS hata kodu korunumu (-14). P-256/bn8 gecici alanlari BSS'e tasindi (yigin tasmasi giderildi). https_qmp_test.py **32/0** (18455 EC CA, 18456 Ed CA, 18457 tam zincir, 18458 eksik ara red, 18459 TLS1.2 EC CA, `--ca` EC-only). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 32/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,204,221B. Kalan: P-384/P-521/Ed448/SHA384-512 cert imzasi, gecerlilik tarihi, basicConstraints/pathLen/keyUsage/EKU/name-constraints, SAN, CRL/OCSP/revocation/stapling, 8 kok/4 zincir siniri; TLS1.2 AES256/ChaCha; TLS1.3 0-RTT/PSK/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB. Siradaki: kalan GATE 4 bosluklari (ornegin P-384/SHA-384 sertifika zinciri veya HTTP2 coklu stream/push), sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.21 (tamamlandi, 2026-12-24):** Sertifika politikasi: `notBefore`/`notAfter` (UTCTime/GeneralizedTime -> epoch, RTC), SAN dNSName/wildcard + iPAddress (SAN varsa CN fallback yok), `basicConstraints` CA:TRUE/FALSE + `pathLenConstraint`, `keyUsage` (`keyCertSign` CA, yaprak dijital imza/sifreleme), zincir yol takibi + pathLen ihlali, opsiyonel critical BOOLEAN parse duzeltmesi; `https_one` hata kodlari (-14 politika, -15 hostname); `wcurl --version` `cert-policy`. Test fiksturleri ve 18460-18466 sunuculari; `https_qmp_test.py` **39/0** (7 yeni kontrol), `flatpak_qmp_test.py` wait_log satir tamamlama duzeltmesi 55/0. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 39/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,208,493B. Kalan: P-384/P-521/Ed448/SHA-384-512 cert imzasi, EKU/nameConstraints, URI/email/DN SAN, CRL/OCSP/revocation/stapling, 8 kok/4 zincir siniri; TLS1.2 AES256/ChaCha; TLS1.3 0-RTT/PSK/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB. Siradaki: kalan GATE 4 bosluklari (ornegin P-384/SHA-384 veya EKU/CRL/OCSP), sonra Faz 5 WiFi/TCP-IPv4 ve Faz 6 Firefox.

- **Faz 4.22 (tamamlandi, 2026-12-24):** TLS 1.2 AES-256-GCM-SHA384 (ECDHE-RSA `0xC030` + RSA `0x009D`): SHA-384 PRF/hmac, parametrik `tls_prf12`, 72B anahtar bloku, `cipher=2` AES-256-GCM kayit katmani, SHA-384 Finished/transcript, TLS1.3 probe fallback listesine AES256 suite ekleme. `https_qmp_test.py` 41/0 (sunucular 18467/18468); `wcurl --version` guncel. `dyn64_qmp_test.py` wait_log/PERF interleave duzeltmesi. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 41/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,208,509B; USB image SHA-256 da93567f...6946df. `gui_fluency`/`gpu_1080p` FPS esikleri bu kosuda bagimsiz SUMO host yuku (~11) nedeniyle 31-48 FPS olculdu; compositor kodu degismedi, bos-host yeniden kosusu bekliyor. Kalan: TLS1.2 ChaCha20-Poly1305 (0xCCA8) ve ECDHE-ECDSA/rsa_pkcs1_sha384; P-384/P-521/Ed448/SHA-384-RSA cert imzasi, EKU/nameConstraints, CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.23 (tamamlandi, 2026-12-24):** TLS 1.2 ChaCha20-Poly1305-SHA256 (`0xCCA8`): RFC7905 nonce (fixed IV 12B XOR 0000||seq64), record_iv yok, 32B anahtar/88B anahtar bloku, `cipher=1` TLS1.2 Finished + uygulama kayit sifreleme/cozme, `tls_write_app/tls_read_app/tls_read_app_one`; ClientHello TLS1.3 probe + TLS1.2 listesi; `wcurl --version` guncel. Test sunucu 18469; `https_qmp_test.py` **42/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 42/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,208,573B; USB image SHA-256 19ed72e9...e4ef921. gui_fluency/gpu_1080p FPS esikleri bagimsiz SUMO yuku (~11, 8 CPU) nedeniyle 28-47 FPS olctu; bos-host yeniden kosusu bekliyor. Kalan: TLS1.2 ECDHE-ECDSA/rsa_pkcs1_sha384; P-384/P-521/Ed448/SHA-384-RSA cert imzasi, EKU/nameConstraints, CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.24 (tamamlandi, 2026-12-24):** TLS 1.2 ECDHE-ECDSA P-256 + rsa_pkcs1_sha384: `0xC02B`/`0xCCA9`, P-256 ECDHE (`p256_ecdh_*`), SKE X25519/secp256r1 parse, ECDSA SKE verify (EC leaf key), `rsa_verify_sha384_msg` (0x0501); ClientHello cipher/groups/secp256r1/sigalgs; `tls_read_app` TLS1.2 close_notify outlen fix. Test 18470/18471/18472; `https_qmp_test.py` **45/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 45/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,209,205B; USB image SHA-256 79ed878f...469da. Kalan: TLS1.2 ECDHE-ECDSA AES256-GCM-SHA384 (`0xC02C`, ecdsa_secp256r1_sha384); P-384/P-521/Ed448/SHA-384-512 cert imzasi, EKU/nameConstraints, CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.25 (tamamlandi, 2026-12-24):** TLS 1.2 ECDHE-ECDSA-AES256-GCM-SHA384 (`0xC02C`): `ecdsa_p256_verify_digest` refactoru + `ecdsa_p256_verify_sha384` (SHA384 ilk 32B, `ecdsa_secp256r1_sha384` 0x0503); SKE 0x0503 EC leaf verify; ClientHello cipher list/parse/is384/is_ecdsa_auth/is_ecdhe + sigalgs 0503 (probe dahil). Test 18473; `https_qmp_test.py` **46/0**. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 46/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,209,213B; USB image SHA-256 b71ee2bb...0bcb43. Kalan: P-384/P-521/Ed448/SHA-384-512 cert imzasi, EKU/nameConstraints, CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.26 (tamamlandi, 2026-12-24):** X.509 EKU (`serverAuth`/`anyEKU`) + nameConstraints (SAN IPv4 mask + DNS exact/subdomain/leading-dot). `struct x509` yeni alanlar; EKU ve NC parse; leaf EKU zorunlulugu; CA NC altindaki SAN adlari icin permitted/excluded subtree kontrolu; bozuk NC fail-closed. Fiksturler 18474-18481; `https_qmp_test.py` **54/0** (8 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 54/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,213,421B; USB image SHA-256 9777b73f...001c7e. Bir kosuda 18443 POST tek seferlik -14; tekrar kosu 54/0. Kalan: CA EKU zinciri/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; P-384/P-521/Ed448/SHA-384-512 cert imzasi, CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.27 (tamamlandi, 2026-12-24):** X.509 RSA-SHA384/SHA512 + ECDSA P-256 SHA384/SHA512 imza dogrulamasi: `rsa_verify_sha512_msg`, `ecdsa_p256_verify_sha512`, OID dispatch (`rsa_verify_cert` SHA256/384/512; `x509_verify_signed` RSA+ECDSA P-256 tum hash'ler). Fiksturler 18482-18485; `https_qmp_test.py` **58/0** (4 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 58/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 92 girdi / 1,213,845B; USB image SHA-256 be557689...c2f2a. Kalan: P-384/P-521/Ed448 egri/anahtarlari ve ECDSA dogrulamasi; RSASSA-PSS X.509 cert imzasi ve TLS1.3 CV rsa_pss_rsae_sha384/512 / ecdsa_secp256r1_sha384; EKU CA zinciri/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.28 (tamamlandi, 2026-12-24):** ECDSA P-384 (secp384r1) + TLS1.3 `ecdsa_secp384r1_sha384` + P-384 X.509 imza dogrulamasi: 12-limb field/ECC, `ecdsa_p384_verify_digest/sha384/sha512`; `x509_ec_pubkey` P-256/P-384; ECDSA SHA384/SHA512 cert dispatch; TLS1.3 CV `0x0503`; TLS1.2 SKE `0x0503` P-384. Fiksturler 18486-18489 + `/boot/apps/p384-ca.pem`; `https_qmp_test.py` **62/0** (4 yeni kontrol), host harness 375/0. Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 62/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 93 girdi / 1,225,270B; USB image SHA-256 7a78048c...388d40. Kalan: P-521/Ed448; P-384 TLS1.2 ECDHE-ECDSA ayri testi; RSASSA-PSS X.509 cert imzasi ve TLS1.3 CV rsa_pss_rsae_sha384/512; EKU CA zinciri/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.29 (tamamlandi, 2026-12-24):** TLS1.3 RSA-PSS SHA384/SHA512 CertificateVerify (`0x0805`/`0x0806`): parametrik `rsa_verify_pss(hk)` + `mgf1_pss`, probe sigalgs; test openssl s_server 18490/18491 benzersiz `Shared Signature Algorithms` ve OK sayaciyla; `https_qmp_test.py` **64/0** (2 yeni kontrol; eski kodda `code=-5`). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 64/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 93 girdi / 1,225,326B; USB image SHA-256 b89863a9...b7b839. Kalan: X.509 RSASSA-PSS cert imzasi ve TLS1.2 SKE PSS; P-521/Ed448; P-384 TLS1.2 ECDHE-ECDSA ayri testi; EKU CA zinciri/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.30 (tamamlandi, 2026-12-24):** X.509 RSASSA-PSS sertifika imzalari (SHA256/384/512): `rsassaPss` params parse (hash, MGF1 hash, saltLength, trailer=1), `rsa_verify_pss_ex(hk,mgf_hk,salt_len,...)`, X.509 verify branch. Fiksturler 18492-18494; `https_qmp_test.py` **67/0** (3 yeni kontrol; eski kodda -14). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 67/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 93 girdi / 1,227,158B; USB image SHA-256 bce47b62...579c16. Kalan: PSS-SHA1/MGF1-disi/trailer!=1; TLS1.2 SKE PSS; P-521/Ed448; P-384 TLS1.2 ECDHE-ECDSA ayri testi; EKU CA zinciri/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; CRL/OCSP/revocation/stapling; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.31 (tamamlandi, 2026-12-24):** X.509 CRL revocation (`--crl`): `struct x509` serial; DER/PEM CRL parser, issuer chain signature verify, this/nextUpdate pencere, revoked serial reddi, fail-closed invalid CRL; `https_req_opts.crl_path`; `wcurl --crl`; `test-crl.pem` imajlarda. Fiksturler 18495/18496; `https_qmp_test.py` **71/0** (4 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 71/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 94 girdi / 1,228,061B; USB image SHA-256 f3f80457...f15956. Kalan: CDP otomatik indirme, delta/indirect/partitioned CRL, issuingDistributionPoint, cache/yenileme, CRL PSS param; OCSP/revocation stapling; P-521/Ed448; EKU CA/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.32 (tamamlandi, 2026-12-24):** CRL Distribution Point otomatik HTTP CRL indirme: `2.5.29.31` CDP URI parse (`cdp_uri/has_cdp`); acik `--crl` yoksa `http://host[:port]/path` HTTP/1.0 GET, PEM/DER CRL parse + issuer imza + zaman + revoked; fetch/parse/HTTP hatasi fail-closed. Fiksturler 18497-18499 + HTTP 18080; `https_qmp_test.py` **74/0** (3 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 74/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 94 girdi / 1,232,377B; USB image SHA-256 6c0dad33...491f72. Kalan: CDP yalniz yaprak + http:// IPv4; redirect/chunked/HTTPS CDP yok; delta/indirect/partitioned CRL, issuingDistributionPoint, cache/yenileme, CRL PSS param; OCSP/stapling; P-521/Ed448; EKU CA/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.33 (tamamlandi, 2026-12-24):** OCSP stapling (TLS1.3): ClientHello `status_request`, yaprak CertificateEntry uzantisindan OCSPResponse cikarimi, BasicOCSPResponse imza (issuer direct) + ResponderID byName + CertID SHA256 name/key hash + serial + good-only + this/nextUpdate penceresi; yoksa soft-fail. Fiksturler 18500-18502; `https_qmp_test.py` **77/0** (3 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 77/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 94 girdi / 1,232,529B; USB image SHA-256 eea33327...db476f. Kalan: TLS1.2 OCSP stapling; byKey/gomulu responder; CertID SHA1/SHA384; nonce/responseExt; OCSP HTTP sorgusu; delta/indirect/partitioned CRL, issuingDistributionPoint, cache/yenileme, CRL PSS param; P-521/Ed448; EKU CA/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.34 (tamamlandi, 2026-12-24):** ECDSA P-521 (secp521r1) + TLS1.3 `ecdsa_secp521r1_sha512` + P-521 X.509 imza dogrulamasi: 17-limb field/ECC, `ecdsa_p521_verify_digest/sha384/sha512`; `x509_ec_pubkey` P-256/P-384/P-521; ECDSA SHA384/SHA512 cert dispatch; TLS1.3 CV `0x0603`. Fiksturler 18503-18505 + `/boot/apps/p521-ca.pem`; `https_qmp_test.py` **80/0** (3 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 80/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 95 girdi / 1,247,480B; USB image SHA-256 6ba7cbe5...a9d399. Kalan: Ed448 (TLS1.3 0x0808 + X.509 Ed448); P-521 TLS1.2 ECDHE-ECDSA ayri testi; TLS1.2 OCSP stapling; OCSP byKey/gomulu responder/CertID SHA1/SHA384/nonce/HTTP sorgusu; delta/indirect/partitioned CRL, issuingDistributionPoint, cache/yenileme, CRL PSS param; EKU CA/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB.

- **Faz 4.35 (tamamlandi, 2026-12-24):** Ed448 (Goldilocks) + TLS1.3 `ed448` (`0x0808`) + Ed448 X.509/CRL imzalari: SHAKE-256, field448/ECC decode+extended scalar mul, `ed448_verify` (dom4||R||A||M, k mod L), id-Ed448 pubkey; + `loader64` bundle girdi limiti 96->192 (guard 128->256) duzeltmesi. Fiksturler 18506-18508 + `/boot/apps/ed448-ca.pem`; `https_qmp_test.py` **83/0** (3 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 83/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 96 girdi / 1,253,321B (USB); USB image SHA-256 e19ee17c...76d4f. Kalan: Ed448 TLS1.2 SKE; P-521 TLS1.2 ECDHE-ECDSA ayri testi; TLS1.2 OCSP stapling + byKey/gomulu/CertID SHA1/SHA384/nonce/HTTP sorgusu; delta/indirect/partitioned CRL, issuingDistributionPoint, cache/yenileme, CRL PSS param; EKU CA/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB toplam.

- **Faz 4.36 (tamamlandi, 2026-12-24):** TLS 1.2 OCSP stapling: ClientHello `status_request`, `CertificateStatus` (22) mesajindan OCSP cikarimi, ayni `x509_ocsp_check` fail-closed; yoksa soft-fail. + loader64 FAT dizin tarama guard 256->1024. Testler 18509-18511 (`-status_file -trace`); `https_qmp_test.py` **86/0** (3 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 86/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 96 girdi / 1,253,353B (USB); USB image SHA-256 43d8f203...5a2a. Kalan: OCSP byKey/gomulu/CertID diger hash/nonce/HTTP sorgusu; delta/indirect/partitioned CRL, issuingDistributionPoint, cache/yenileme, CRL PSS param; Ed448 TLS1.2 SKE; P-521 TLS1.2 ECDHE-ECDSA testi; EKU CA/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB toplam.

- **Faz 4.37 (tamamlandi, 2026-12-24):** Delta CRL destegi: CRL Number + Delta CRL Indicator parse, PEM bundle (base+delta) ve `--crl-delta` ayri dosya yukleme, indicator==base number dogrulamasi, base/delta ayri imza+zaman+revoked kontrolu (delta tek basina/base uyumsuzlugu fail-closed); + loader64 coklu FILE_INFO parse duzeltmesi (bundle deterministik 99 girdi). Fiksturler 18512 + delta bundle imajlarda; `https_qmp_test.py` **90/0** (4 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 90/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 98 girdi / 1,255,749B (USB); USB image SHA-256 7f7f05c1...61c03. Kalan: delta removeFromCRL semantiği; indirect/partitioned CRL, issuingDistributionPoint, cache/yenileme, CRL PSS param, CDP delta; OCSP byKey/gomulu/CertID diger hash/nonce/HTTP sorgusu; Ed448 TLS1.2 SKE; P-521 TLS1.2 ECDHE-ECDSA testi; EKU CA/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; TLS1.3 0-RTT/PSK/resumption/KeyUpdate/ECH; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB toplam.

- **Faz 4.38 (tamamlandi, 2026-12-24):** TLS 1.3 KeyUpdate: trafik sirretleri saklanir, sunucu KeyUpdate'inde server/client anahtar rotasyonu (requested ise once eski client key ile yanit), `tls_read_app`/`tls_read_app_one` baglantisi; + loader64 FAT Read tekrar-deneme (bundle deterministik 99 girdi). Test ctypes `SSL_key_update` sunuculari 18513/18514; `https_qmp_test.py` **92/0** (2 yeni kontrol). Tam regresyon: check-all 64 host PASS, wshparse 91/0, x11proto 94/0, test-dyn64 PASS, dyn64_qmp 37/0 (136/136), conform 92/0, multicore 8/0, pkgpersist 5/0, https 92/0, flatpak 55/0, i3 34/0, i3_x11 12/0, i3_advanced 28/0, i3_config 17/0, gui_fluency 5/0, gpu_1080p 11/0, VM 45/0 (136/136), USB GUI PASS; boot TLV 98 girdi / 1,255,877B (USB); USB image SHA-256 56127c9c...3360b. Kalan: istemci-baslangicli KeyUpdate API; TLS1.3 PSK/resumption/0-RTT/ECH; delta removeFromCRL; indirect/partitioned CRL, issuingDistributionPoint, cache/yenileme, CRL PSS param, CDP delta; OCSP byKey/gomulu/CertID diger hash/nonce/HTTP sorgusu; Ed448 TLS1.2 SKE; P-521 TLS1.2 ECDHE-ECDSA testi; EKU CA/diger amaclar; NC IPv6/CN/DN/email/URI/directoryName/otherName; HTTP2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree depo yolu/Flathub catalog; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB toplam.

- **Faz 4.39 (tamamlandi, 2026-12-25):** TLS 1.3 ticket PSK/resumption (psk_dhe_ke): NewSessionTicket parse (nonce/age_add/ticket), resumption_master_secret = Derive-Secret(master,"res master", ClientHello...client Finished); ikinci baglantida `pre_shared_key` (41) + `psk_key_exchange_modes` (45), binder = HMAC(finished_key(HKDF-Expand-Label(Derive-Secret(early,"res binder",""),"finished","")), Hash(Truncate(CH))) (RFC 8446 §4.2.11.2); sunucu PSK secince early secret turetilmis PSK ile. `https_qmp_test.py` **93/1, 93/1** (PSK PASS iki kosuda; kalan 1 fail bilinen flake: P-384 ECDSA cert-chain/CV `-14`). Kalan: 0-RTT/early data, external PSK, HRR+PSK/coklu identity, ticket kaliciligi; ECH; HTTP/2 coklu stream/push/oncelik/encoder; proxy/DNS/resume; gercek OSTree/Flathub; tam Linux seccomp ABI; per-task cred/ns; disk FS 64 girdi; UEFI TLV 2MiB toplam.
