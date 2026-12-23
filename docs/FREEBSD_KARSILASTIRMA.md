# charOS — FreeBSD Tam Karşılaştırması

**Tarih:** 2026-12-22  
**charOS sürümü:** v0.1.1 (32-bit kararlı çekirdek + 64-bit erken çekirdek)  
**Referans:** FreeBSD 15.0-RELEASE (2 Aralık 2025) ve güncel FreeBSD ekosistemi  
**Kapsam:** çekirdek, bellek, süreçler, dosya sistemleri, ağ, sürücüler, güvenlik, kullanıcı alanı, sanallaştırma, araçlar, test/CI, lisans ve ekosistem.

> Kısa hüküm: charOS, sıfırdan yazılmış, öğretici/araştırma odaklı, küçük ve şeffaf bir x86 çekirdek prototipidir. FreeBSD ise 30+ yıllık, çok mimarili, üretim ortamında kullanılan, geniş donanım ve yazılım ekosistemine sahip bir işletim sistemidir. charOS'un birkaç alt sistemde özgün prototipleri vardır; ancak hiçbir ana kategoride FreeBSD ile üretim eşdeğerliği yoktur.

---

## 1. Yönetici Özeti

| Alan | charOS | FreeBSD 15.x | Fark |
|------|--------|--------------|------|
| Olgunluk | Hobi/araştırma prototipi, v0.1.1 | 30+ yıllık üretim OS'u | Çok büyük |
| Mimari | Yalnız x86 (32-bit ana + 64-bit erken) | amd64, arm64, armv7, powerpc64le, riscv64 | Çok büyük |
| Kod tabanı | ~412 çekirdek C dosyası; 64-bit çekirdeğe bağlanan 12 C dosyası | Milyonlarca satır çekirdek + base + ports | On binlerce kat |
| Sürücü kapsamı | Hedef laptop + QEMU cihazları | Çok geniş PCI/USB/SCSI/NVMe/ağ/grafik/Wi-Fi | Çok büyük |
| Dosya sistemleri | chFS (RAM), diskfs (mini), 64-bit C64FS (dinamik extent, 64KB/dosya, kalıcı mtime, link/symlink), `/tmp` 64×16KB tmpfs | UFS/FFS, OpenZFS 2.4, ext2/3/4, NFS, SMB, FUSE, tmpfs, devfs, GEOM | Çok büyük |
| Ağ | IPv4, e1000, UDP, sınırlı TCP/socket | Tam TCP/IP, IPv6, IPsec, pf, VLAN, lagg, netgraph, Wi-Fi, TLS offload | Çok büyük |
| POSIX/ABI | Özel libc, kısmi POSIX, 116 syscall (64-bit; link/symlink/lstat/openat/fstatat dahil) | Tam POSIX/BSD ABI, Linux compat, 32-bit compat | Çok büyük |
| Paket/ekosistem | Yok (birkaç gömülü kullanıcı programı) | pkgbase + pkg + on binlerce port, LLVM, OpenSSL, OpenSSH, bhyve, jail | Çok büyük |
| Sanallaştırma | Yok (yalnız konuk olarak çalışır) | bhyve, jail, vnet, OCI imajları, Linux compat | Çok büyük |
| Güvenlik | Özel prototipler: capability, sandbox, seccomp-benzeri, ptrace, LSM/MLS/TE/AppArmor, ACL, ASLR/KASLR, W^X | Capsicum, MAC/TrustedBSD, jail, audit, ASLR, W^X, OpenSSL/OpenSSH, güvenlik ekibi | Büyük |
| Test/CI | 64 host testi, `test-wshparse` 91, `test-x11proto` 94, `test-gpucomp64`, `test-dyn64`, QMP 34/17/28 + X11 12 + akıcılık 5 + 1080p GPU 11 + dyn64 35, OVMF VM 45 PASS/0 FAIL, USB GUI boot QMP, tek fiziksel laptop doğrulaması | Geniş test paketi, CI, release engineering, fuzzing, yılların saha verisi | Çok büyük |
| Lisans | GPL-3.0 | BSD-2-Clause | Farklı felsefe |

---

## 2. Mimari ve Önyükleme

### charOS
- **32-bit kararlı yol:** BIOS GRUB + custom UEFI `BOOTX64.EFI`; 32-bit korumalı mod çekirdek, `int 0x80`, 32-bit kullanıcı alanı.
- **64-bit erken yol:** Ayrı `kernel64.elf` (PIE + KASLR), kendi UEFI loader'ı, long mode, 4 seviyeli sayfalama, SYSCALL/SYSRETQ, 112 syscall. Bu yol hâlâ "erken çekirdek + prototip" seviyesindedir; 64-bit çekirdeğe 12 C dosyası linklenir (`kernel64.c`, `paging64.c`, `gdt64.c`, `idt64.c`, `longmode.c`, `protect64.c`, `pmm64.c`, `apic64.c`, `gfx64.c`, `shm64.c`, `input64.c`, `ipcchan64.c`). 64-bit tarafta entegre i3 4.25-charOS compositor, PTY/termios, `/bin` alias tablosu, ELF64 applet'ler, kabuk ve VFS bulunur; `kernel/arch/x86_64/` altındaki 305 C dosyasının çoğu ayrı prototip/stub'dır ve ana 64-bit imaja girmez.
- Hedef donanım: Dell Inspiron 15 3511 / Tiger Lake i5-1135G7 + Micron NVMe; fiziksel doğrulama CPU/paging/SMP/xHCI/USB storage alt kümesiyle sınırlı.
- Önyükleme zinciri, imaj üretimi ve testler tamamen bu depoya özgü, küçük ve elle izlenebilir.

### FreeBSD 15
- **Çok mimarili:** amd64 ve arm64 Tier-1; armv7, powerpc64le, riscv64 Tier-2. 15.0'da 32-bit x86/powerpc çekirdekleri emekliye ayrıldı; 32-bit kullanıcı ikilileri amd64 üzerinde compat ile çalışır.
- **loader(8):** BIOS/UEFI, ZFS/BE destekli gelişmiş önyükleme, menü, ACPI/EFI değişkenleri, güvenli önyükleme entegrasyonları, kurtarma ortamı.
- **ACPI/power:** uyku/uyanma (S3/S0ix), CPU frekans/idle, termal, pil, PCI güç yönetimi, çok çekirdekli ölçekleme.
- **Kernel modülleri:** `kldload/kldunload`, sürücülerin çoğu modüler; `pkgbase` ile base sistem paketlenebilir; tekrarlanabilir derleme (15.0).

**Sonuç:** charOS önyükleme zinciri öğretici ve hafif; FreeBSD endüstriyel ölçekte taşınabilir ve yönetilebilir bir platformdur.

---

## 3. CPU, SMP ve Zamanlayıcı

| Özellik | charOS | FreeBSD |
|---------|--------|---------|
| Mimari | x86 32-bit + x86_64 erken | 5+ mimari, geniş platform desteği |
| SMP | 32-bit APIC/x2APIC, AP trampoline, IPI/TLB; 64-bit 8 CPU/3 AP testi | Ölçeklenebilir SMP, NUMA, CPU topolojisi, cpuset, cgroup benzeri kaynak denetimi |
| Zamanlayıcı | 32-bit MLQ + round-robin; 64-bit AP LAPIC timer, 32 slot, quantum | ULE zamanlayıcı, öncelik/sınıf/affinity, gerçek zamanlı politikalar, gelişmiş yük dengeleme |
| Preemption | 32-bit kesintili; 64-bit AP ring3 preemptive; BSP sınırlı | Tam preemptive çekirdek/kullanıcı, kritik bölge/kilitleme altyapısı |
| Zamanlayıcılar | PIT 100 Hz, HPET, LAPIC timer, TSC kalibrasyonu | HPET, LAPIC, TSC, ACPI PM timer, tickless/idle, timecounter |
| Kesintiler | PIC + LAPIC, temel IDT/ISR | Gelişmiş MSI/MSI-X, IOAPIC, interrupt threading, ithread |
| Sanal CPU | QEMU/KVM konuğu | bhyve konuğu, KVM/Hyper-V/Xen uyumu, çoklu misafir |

charOS'un 64-bit SMP scheduler'ı gerçek ring3 görevleri, fork/exec, sinyal handler'ı, SIGKILL ve waitpid ile etkileyici bir prototiptir; ancak FreeBSD'nin zamanlayıcı, kilitleme, NUMA ve ölçeklenebilirlik altyapısıyla karşılaştırılamaz.

---

## 4. Bellek Yönetimi

| Özellik | charOS | FreeBSD |
|---------|--------|---------|
| Fiziksel bellek | 32-bit bitmap PMM + refcount, 4GB sınırı; 64-bit PMM | vm_page tabanlı gelişmiş VM, büyük RAM, NUMA |
| Sanal bellek | 32-bit PAE/NX + recursive paging; 64-bit 4 seviyeli, 2MB huge page, ilk 1GB kimlik | Tam VM haritası, demand paging, superpage, KVA, kernel map |
| CoW/fork | 32-bit CoW; 64-bit fork sayfa kopyası (CoW yok) | Tam CoW, map entry, pmap, ölçeklenebilir fork |
| Swap/reclaim | 32-bit swap altyapısı kısmi; 64-bit yok | Tam swap, page daemon, page cache, reclaim, compression |
| Heap/allocator | Sabit pencere + first-fit; 64-bit brk tabanlı malloc | Kernel malloc tipleri, uma(9), jemalloc kullanıcı alanı |
| Bellek koruma | NX/W^X, SMEP/SMAP (32-bit), KASLR/ASLR | NX, SMEP/SMAP, KASLR, W^X, stack guard, MAP_GUARD, gelişmiş sertleştirme |
| Hata yönetimi | Sınırlı OOM/panic davranışı | Gelişmiş OOM, page fault recovery, core dump, panic/ddb |

**Sonuç:** charOS'un bellek yönetimi küçük hedef donanım ve öğretim için yeterli; FreeBSD'nin VM alt sistemi onlarca yıllık üretim optimizasyonuna sahiptir.

---

## 5. Süreçler, İş Parçacıkları, Sinyaller

### charOS
- **32-bit:** `task_create`, fork, exec, exit, waitpid, clone/threads, kullanıcı alanı pthread, kabuk, job control kısmi; sinyal teslimi, EINTR, seccomp supervisor/PTRACE, DR0-3 donanım breakpoint prototipleri.
- **64-bit:** 32 slot task tablosu, per-task CR3, AP preemptive ring3 scheduler; `fork` (3 sayfa + CR3 kopyası), `execve` (düz ikili), `sigaction/sigreturn` trampolini, SIGKILL (exit 137 + waitpid), waitpid WUNTRACED/WCONTINUED/ECHILD, orphan reparent, görev başına kernel cwd; `setpgid/getpgrp/setsid`, `spawn_pty/spawn_child` seçili FD'ler, PTY slave/master refcount, iş kontrolü (`jobs/fg/bg/wait/kill`, Ctrl-C/Ctrl-Z), SIGTTIN/SIGTTOU; pthread kullanıcı alanında işbirlikçi fiber (gerçek SMP preemption yok).
- Eksikler: tam POSIX sinyal kümesi/maske/kuyruk/alt-stack, gerçek thread group/CLONE paylaşımı, rlimit, priority/affinity, ptrace tam kapsam, 64-bit ELF dinamik yükleyici.

### FreeBSD
- Tam POSIX süreç/thread modeli: `fork/vfork/execve/posix_spawn`, 1:1 kernel thread, `pthread`/`libthr`, sinyaller, job control, process group/session, rlimit, priority, cpuset, ktrace.
- Gelişmiş özellikler: Capsicum capability sandbox, jail, MAC, DTrace, ptrace, core dump, `procstat`, `rctl`, `cpuset`, gerçek zamanlı zamanlama politikaları, Linux ABI uyumu.
- Güvenilirlik: on binlerce uygulama ve yıllardır çalışan sunucu iş yükleriyle test edilmiş davranış.

**Sonuç:** charOS'un süreç/sinyal/fork-exec prototipleri öğretici ve bazı özgün güvenlik testleri açısından değerli; POSIX uyumluluğu ve üretim dayanıklılığı FreeBSD seviyesinde değildir.

---

## 6. VFS, Dosya Sistemleri ve Depolama

### charOS
- **VFS çekirdeği:** mount tablosu, mount namespace (8), yol çözümleme, inode refcount, 128 fd; ACL (8 giriş), default ACL + kalıtım, xattr (4/inode, 96B), ACL xattr binary formatı, `user/security/trusted` isim alanları, sentetik `/proc` ve `/dev` (64-bit taraf). 64-bit VFS'te ayrıca `stat/lstat/fstatat` (`AT_SYMLINK_NOFOLLOW`), `openat`, `readlink/link/symlink`, `utime`/mtime, `chmod/chown`, görev başına FD tablosu ve refcount'lu pipe/PTY vardır.
- **Dosya sistemleri:**
  - chFS: RAM içi mini FS.
  - diskfs: 64 inode, 24KB/dosya, bitmap + blok tahsisi, 24 karakter yol, basit journal + fsck/recovery, kalıcı ACL/xattr zinciri.
  - 64-bit C64FS: 64 giriş, dinamik çok sektörlü/uzatılabilir veri tahsisi (bump allocator, tek dosya 64KB'a kadar), eski sabit 8-sektör bölgesiyle uyumlu, LBA3'te kalıcı mtime, `CLINK1` başlıklı `S_IFLNK`/`S_IFHARD` girişleri, ATA/NVMe arka uç; boş alan geri kazanımı/journal yok.
  - 64-bit `/tmp`: 64 düğüm × 16KB hiyerarşik RAM tmpfs; dizin/rename/long-ad (`@<8hex>` + `CTMP1`/`.ctmpname`), sembolik/sabit bağ, mtime; FS bağlıyken `/tmp` ağacı FS'e yansıtılıp boot'ta özyinelemeli geri yüklenir (16KB dosyalar dahil).
- **Depolama sürücüleri:** ATA PIO, virtio-blk, NVMe (32-bit ve 64-bit temel admin/IO), GPT tarama, USB BOT/SCSI (xHCI/EHCI).
- Eksikler: UFS/ZFS/ext4/NFS/SMB/FUSE/devfs, sayfa önbelleği, güçlü journal/atomic transaction, snapshot, quota, gelişmiş ACL/NFSv4 ACL, rename'te xattr/ACL yolu taşıma, GEOM/RAID, SATA AHCI, NVMe-oF; C64FS'te serbest blok geri kazanımı ve çoklu metadata kopyası yoktur.

### FreeBSD 15
- **UFS/FFS** (soft updates, snapshots, quotas, ACL), **OpenZFS 2.4** (CoW, snapshot, send/recv, RAIDZ, şifreleme, compression, ARC), ext2/3/4, NFSv3/v4, SMB, FUSE, tmpfs, devfs, procfs, unionfs, nullfs, GEOM katmanları, gelişmiş kilitler, page cache, sendfile/splice.
- **Depolama:** CAM/SCSI, ATA/AHCI, NVMe, NVMe-oF, USB storage, iSCSI, ctl/ctld, RAID, zvol, gelişmiş hata kurtarma, hotplug, TRIM/discard.
- **Yeni 15.0:** UFS host controller desteği, NVMe-oF TCP, inotify, pkgbase, reproducible build.

**Sonuç:** charOS'ta VFS artık gerçek bir katman ve ACL/xattr/default ACL öğretici bir prototip olarak çalışıyor; ancak FreeBSD'nin dosya sistemi ve depolama yığını endüstri standardındadır.

---

## 7. Ağ Yığını

### charOS
- **32-bit:** e1000 sürücüsü, ARP, IPv4, ICMP echo, UDP (DHCP DISCOVER/OFFER testi), TCP istemci/sunucu, Reno + CUBIC-benzeri cwnd, SACK blokları, ECN bayrakları, RTO backoff, hızlı retransmit; socket API (`socket/bind/listen/accept/connect/send/recv/poll/select/fcntl`), loopback.
- **64-bit:** e1000, ARP/ICMP/UDP, 16 PCB TCP, 8KB RX ring, 4 OOO segment, SACK/ECN/cwnd, loopback + slirp gerçek ağ testi, 112 syscall içinde socket API.
- Eksikler: IPv6, yönlendirme, çoklu arayüz/VLAN/bridge/lagg, pf/ALTQ, NAT, IPsec/TLS, SCTP, multicast, gelişmiş TCP (window scale, timestamp, keepalive, zero-window probe, RFC6675 tam skor tahtası), Wi-Fi, çoklu NIC sürücüleri, netgraph.

### FreeBSD 15
- Tam TCP/IP yığını: IPv4/IPv6, RACK/CUBIC, SACK/ECN, IPsec, TLS offload, iflib, VLAN, bridge, lagg, pf, ALTQ, netgraph, ng, routing socket, UNIX domain socket, sendfile/splice, `SO_SPLICE`, gelişmiş soket buffer/otomatik ayar.
- Geniş NIC desteği: Intel ice/ix/ixgbe/iwlwifi/iwx, Broadcom bnxt, Mellanox mlx5 (IPsec offload), Realtek, Wi-Fi 6, 100G/400G, USB NIC.
- 15.0 yenilikleri: NVIDIA IPsec inline offload, UNIX socket refactor, iwx, 802.11ac, bhyve libslirp.

**Sonuç:** charOS ağ yığını eğitim ve küçük QEMU testleri için etkileyici bir minimal TCP/IP'dir; FreeBSD'nin ağ performansı, protokol kapsamı ve sürücü desteğiyle karşılaştırılamaz.

---

## 8. Sürücüler ve Donanım Desteği

| Alan | charOS | FreeBSD |
|------|--------|---------|
| PCI/PCIe | Enumeration, BAR, MSI yok/deneysel | Tam PCI/PCIe, MSI/MSI-X, IOMMU, SR-IOV, hotplug |
| Depolama | ATA PIO, virtio-blk, NVMe (temel), USB BOT | AHCI, SCSI/CAM, NVMe, NVMe-oF, USB, UFS, iSCSI, RAID |
| USB | xHCI/EHCI: HID klavye, storage, hub/TT, iTD isochronous prototipi, hotplug | Çok sınıflı USB, hub/TT, isochronous, ses/video/network, hotplug |
| Ağ | e1000 | Çok geniş Ethernet/Wi-Fi/400G/akıllı NIC |
| Görüntü | VGA/VESA/GOP framebuffer; grafik hızlandırma yok | DRM/KMS, Intel/AMD/NVIDIA (drm-kmod), Wayland/X11 |
| Ses | HDA tespiti/verb prototipi | Tam ses yığını, USB audio, HDMI, PulseAudio uyumu |
| Girdi | PS/2, USB HID | PS/2, USB, I2C HID, dokunmatik, çoklu giriş |
| Güç/termal | ACPI parse, S3/reboot/termal/batarya prototipleri | Tam ACPI, S3/S0ix, CPU freq/idle, termal, pil, suspend/resume |
| Sanallaştırma | Konuk sürücüleri sınırlı | VirtIO, Hyper-V, Xen, bhyve, PCI passthrough |

charOS'un donanım hedefi tek laptop ve QEMU cihazlarıdır. FreeBSD'nin sürücü matrisi binlerce cihazı kapsar; 15.0'da Tiger Lake/Meteor Lake, Wi-Fi 6, ARM64/RISC-V bhyve gibi güncel donanımlar da desteklenir.

---

## 9. Güvenlik

### charOS
- **Uygulanmış prototipler:** uid/gid + mode, capability bitmask, sandbox bitmask, seccomp-benzeri BPF (64 talimat, stateful map, NOTIFY/TRACE, bloklayan supervisor, per-task listener, iptal), ptrace (GET/SETREGS, PEEKDATA/POKEDATA, SINGLESTEP, PEEKUSER/POKEUSER, DR0-3/DR6/DR7 donanım breakpoint + `SECCOMP_EVENT_DRBREAK`), LSM yol kuralları/domain/rol:tip/geçişler/MLS/MLS range/SELinux TE/AppArmor complain, VFS ACL/default ACL/xattr, ASLR/KASLR, W^X, SMEP/SMAP, stack canary, NX.
- **Eksikler:** tam SELinux/AppArmor politikası, kalıcı MLS etiket deposu, secure boot imza zinciri, measured boot/TPM entegrasyonu, audit altyapısı, Capsicum eşdeğeri, jail/container, güvenlik ekibi/danışma süreci, kapsamlı fuzzing, sertifikasyon (Common Criteria vb.).

### FreeBSD
- **Üretim güvenliği:** Capsicum, MAC/TrustedBSD çerçevesi (MLS/Biba/LOMAC/partition), jail, vnet, ASLR, W^X, stack guard, SMEP/SMAP, gelişmiş entropy, OpenSSL 3.5 LTS (QUIC + kuantum dirençli ML-KEM/ML-DSA/SLH-DSA), OpenSSH 10 (kuantum dirençli anahtar değişimi), güvenlik ekibi, Security Advisories, Errata, reproducible build.
- **Güvenlik geliştirme:** fuzzing, syzkaller/CI, kernel hardening, `capsicum`, `audit`, `security.jail`, `mac_*`, `bhyve` izolasyonu.

**Sonuç:** charOS güvenlik özellikleri özgün ve eğitim açısından çok değerli; ancak üretim güvenliği, denetim, sertifikasyon ve olgunluk açısından FreeBSD ile aynı ligde değildir. charOS'taki LSM/seccomp/MLS kodu kendi testleriyle doğrulanmış prototiplerdir; bağımsız güvenlik denetiminden geçmemiştir.

---

## 10. Kullanıcı Alanı, POSIX ve Ekosistem

| Alan | charOS | FreeBSD |
|------|--------|---------|
| libc | 32-bit özel `libcharos`, 64-bit freestanding libc/stdio/malloc/pthread (alt küme) | Tam FreeBSD libc, libthr, libm, libc++, rtld |
| Dinamik yükleme | 32-bit `dlopen`/TLS prototipleri; 64-bit flat blob | Tam ELF64 dinamik yükleyici, `dlopen`, versiyonlama |
| Kabuk/araçlar | `wsh64` (pipe/redirection/zincir/`$VAR`/komut ikamesi/subshell/`**` glob/IFS), `/boot/apps` ELF coreutils, `wbox64` applet'leri (`ls/cat/echo/sleep/ps/kill/grep/wc` dışındaki `mkdir/rmdir/rm/touch/head/tail/cp/mv/find/ln/readlink` vb.), `/bin` sanal alias | Tam POSIX/BSD userland: sh, tcsh, utilities, mandoc, LLVM/clang, binutils, awk, sed, grep, tar, vb. |
| Paket yönetimi | Yok (gömülü test programları) | `pkg` + `pkgbase`, ports (on binlerce yazılım), FreeBSD-kmods |
| POSIX uyumu | Kısmi; testlerle sınırlı | Yüksek POSIX uyumu, uzun yıllar uygulama uyumluluğu |
| Linux uyumu | Yok | Linux ABI katmanı, Linux konteyner/OCI desteği |
| Masaüstü | 32-bit framebuffer + pencere yöneticisi; 64-bit i3 4.25-charOS compositor (TSC 60Hz pacing, damage rect, frame callback, `[PERF]`, GOP 1920x1080, `gpucomp64` 2D/3D yazılım rasterizer: ölçekli/alfa blit, 3D dokulu üçgen/dörtgen, launcher 3D küp), X11 wire sunucusu (`x11_proto`, i3comp X11 map/PutImage/KeyPress), `x11test64`, `wbench64`, `wlterm64`, `wlpad64`, `wltray64`, sanal çoklu çıkış; gerçek KMS/DRM/virgl donanım hızlandırma ve tam Xlib/XCB/upstream i3 ikilisi yok | X11/Wayland, KDE/GNOME/Xfce, Firefox, grafik sürücüleri |

charOS'un 64-bit libc'si (printf/stdio/malloc/qsort/opendir/socket/pthread), 112 syscall'ı, `wsh64` kabuğu, `/boot/apps` ELF64 coreutils'i ve `wbox64` applet'leri etkileyici bir öğrenme projesidir; ancak FreeBSD'nin kullanıcı alanı ve yazılım ekosistemiyle karşılaştırılamaz.

---

## 11. Sanallaştırma, Konteyner ve Bulut

| Özellik | charOS | FreeBSD |
|---------|--------|---------|
| Hipervizör | Yok | bhyve (amd64/arm64/riscv64), VMM, PCI passthrough, VirtIO, VNC |
| Konteyner | Yok | jail, vnet, OCI imajları, Bastille/iocage gibi araçlar |
| Bulut | Yok | AWS/GCP/Azure imajları, EC2 small/base imajları, cloud-init |
| Uyumluluk | QEMU/KVM konuğu | Linux compat, 32-bit compat, Windows/Linux konuk desteği (bhyve) |

FreeBSD 15.0'da bhyve arm64/riscv64 desteği, libslirp ağ arka ucu, OCI imajları ve pkgbase tabanlı bulut imajları öne çıkar. charOS yalnızca bir konuk olarak QEMU/VirtualBox içinde çalışabilir.

---

## 12. Araçlar, Gözlemlenebilirlik ve Geliştirici Deneyimi

### charOS
- Seri port + GOP framebuffer logları, `make check` (64 host testi), `test-wshparse` 91, `test-x11proto` 94, `test-gpucomp64`, `test-dyn64`, QMP (`i3_qmp_test` 34, `i3_config_qmp_test` 17, `i3_advanced_qmp_test` 28, `i3_x11_qmp_test` 12, `gui_fluency_qmp_test` 5, `gpu_1080p_qmp_test` 11, `dyn64_qmp_test` 16), taze diskli `vm_charos64_phys.sh --full` 45 PASS/0 FAIL, USB GUI boot QMP, yazılım xHCI mock'u, ~500 markdown dokümanı.
- Eksikler: kgdb/ddb, DTrace, ktrace, sysctl, kldload, core dump, perf/hwpmc, kapsamlı CI, paketleme, sürüm mühendisliği, geriye dönük ABI garantisi.

### FreeBSD
- `dtrace`, `kgdb`, `ddb`, `ktrace`, `truss`, `procstat`, `hwpmc`, `sysctl`, `devctl`, `kldload`, `crashinfo`, `savecore`, `pkg`, `ports`, `bsdinstall`, `bhyve`, `jail`, `mandoc`, `clang/llvm`, `make` (bmake), `freebsd-update`, `pkgbase`, reproducible builds, geniş CI ve release engineering.

---

## 13. Test, Kararlılık, Performans ve Sürdürülebilirlik

- **charOS:** 64 host testi, `test-wshparse` 91, `test-x11proto` 94, `test-gpucomp64`, `test-dyn64`, QMP 34/17/28 + X11 12 + akıcılık 5 + 1080p GPU 11 + dyn64 35, 64-bit OVMF VM 45 PASS/0 FAIL, USB GUI boot QMP, yazılım xHCI mock, NVMe/PCI/USB loopback ve tek fiziksel laptop doğrulaması. Kapsam dar; uzun süreli stres, fuzzing, güvenlik denetimi, çoklu donanım matrisi, performans kıyaslaması ve ABI kararlılığı yok. Proje tek geliştirici/hobi ölçeğinde, sürüm 0.1.1.
- **FreeBSD:** 30+ yıllık üretim geçmişi, milyonlarca kurulum, sunucu/storage/ağ/gömülü kullanım, geniş test altyapısı, CI, fuzzing, güvenlik ekibi, LTS dalları, release engineering, on binlerce uygulama ve donanım kombinasyonu.

**Performans:** charOS'un küçük çekirdeği düşük gecikmeli önyükleme ve basit iş yüklerinde öğretici olabilir; ancak ölçülmüş, tekrarlanabilir bir performans kıyaslaması yoktur. FreeBSD'nin ULE, ZFS, ağ yığını, sendfile/splice, NUMA ve sürücü optimizasyonları üretim yükleri için ayarlanmıştır.

---

## 14. Lisans, Topluluk ve Uzun Ömür

| Konu | charOS | FreeBSD |
|------|--------|---------|
| Lisans | GPL-3.0 | BSD-2-Clause (izin verici) |
| Topluluk | Küçük, tek geliştirici odaklı | Küresel, binlerce geliştirici, vakıf, ticari destek |
| Dokümantasyon | ~500 md dosyası; bir kısmı tarihsel/prototip | Kapsamlı el kitabı, man sayfaları, resmi dokümantasyon |
| Ticari destek | Yok | Birçok tedarikçi (FreeBSD Foundation, Klara, iXsystems vb.) |
| Sürüm politikası | 0.1.1, hobi/prototip | Release/STABLE/CURRENT, LTS, güvenlik yamaları |

---

## 15. charOS'un Öne Çıkan Yönleri

1. **Sıfırdan şeffaflık:** Önyükleyiciden VFS/socket/LSM'e kadar tüm kod küçük ve okunabilir; öğrenme ve deneysel araştırma için eşsiz bir laboratuvar.
2. **Özgün prototipler:** Yazılım xHCI mock'u (Intel olay modeli + Stall/timeout), 64-bit AP scheduler'da gerçek fork/exec/sigaction/SIGKILL testleri, seccomp-benzeri BPF + bloklayan supervisor + DR donanım breakpoint, kendi MLS range/TE/AppArmor complain katmanı.
3. **Hızlı ve bağımsız derleme:** QEMU/OVMF scriptleri ve host testleriyle tek komutta tekrarlanabilir doğrulama; dış bağımlılık az.
4. **Güvenlik araştırması için uygun:** Küçük yüzeyde W^X, SMEP/SMAP, KASLR/ASLR, ACL/xattr, LSM/MLS, seccomp/ptrace gibi mekanizmaların uçtan uca denenmesi kolay.
5. **64-bit kabuk/VFS deney laboratuvarı:** 112 syscall, PTY/termios, iş kontrolü, link/symlink/lstat/openat/fstatat, dinamik uzatılabilir C64FS, kalıcı `/tmp` tmpfs yansıması ve `/boot/apps` ELF64 araçları küçük ölçekte uçtan uca çalışır.

Ancak bunlar FreeBSD'nin üretim olgunluğunun alternatifi değildir; charOS bir "mini eğitim/araştırma OS'u", FreeBSD ise "genel amaçlı üretim OS'u"dur.

---

## 16. FreeBSD ile Aradaki Başlıca Boşluklar (Öncelik Sırası)

1. **Mimari ve donanım kapsamı:** x86 dışı mimariler, geniş PCI/USB/ağ/grafik/Wi-Fi sürücü matrisi, ACPI güç yönetimi.
2. **Dosya sistemleri ve depolama:** ZFS/UFS/NFS/SMB/FUSE, sayfa önbelleği, güçlü journal/atomicity, GEOM/RAID, AHCI/SCSI/NVMe-oF.
3. **Ağ yığını:** IPv6, yönlendirme, pf/NAT, IPsec/TLS, gelişmiş TCP ve çoklu NIC.
4. **POSIX/ABI ve kullanıcı alanı:** tam libc/POSIX, ELF64 dinamik yükleyici, thread group, sinyal/process group, paket yöneticisi ve uygulama ekosistemi.
5. **Sanallaştırma/konteyner:** bhyve benzeri hipervizör, jail/vnet/OCI, Linux uyumu.
6. **Güvenlik olgunluğu:** Capsicum/MAC/audit, secure/measured boot, güvenlik ekibi, fuzzing, sertifikasyon.
7. **Araçlar ve gözlemlenebilirlik:** DTrace/kgdb/ktrace/sysctl/kldload/core dump/perf.
8. **Test/CI/sürüm mühendisliği:** geniş donanım matrisi, uzun süreli stres, fuzzing, reproducible build, LTS/ABI politikası.
9. **Topluluk/ekosistem:** geliştirici sayısı, ticari destek, dokümantasyon ve uzun ömür.

---

## 17. Nihai Değerlendirme

| Senaryo | charOS | FreeBSD |
|---------|--------|---------|
| Eğitim / işletim sistemi araştırması | ✅ Çok uygun | 🟡 Ağır ama öğretici |
| Hobi / retro / deney | ✅ Uygun | ✅ Uygun |
| Masaüstü günlük kullanım | ❌ | ✅ (uygun donanım/sürücülerle) |
| Sunucu / ağ / depolama | ❌ | ✅ |
| Konteyner / bulut / sanallaştırma | ❌ | ✅ |
| Gömülü / tek hedef cihaz | 🟡 Sınırlı | ✅ (mimari desteğine göre) |
| Üretim güvenliği / sertifikasyon | ❌ | ✅ |
| Kaynak kodu öğrenme / hackleme | ✅ Çok uygun | 🟡 Büyük ölçekli |

**Sonuç:** charOS, FreeBSD'nin "küçük bir alt kümesi" bile sayılmaz; farklı amaçlar için yazılmış, öğretici ve deneysel bir çekirdek projesidir. FreeBSD ile karşılaştırıldığında charOS'un güçlü yanı şeffaflığı ve özgün güvenlik/sürücü prototipleri; zayıf yanı ise neredeyse tüm üretim kategorilerinde (donanım, dosya sistemi, ağ, POSIX, ekosistem, sanallaştırma, güvenlik olgunluğu, test/CI) çok büyük mesafe bulunmasıdır. charOS'u FreeBSD'ye rakip yapmak için yukarıdaki 9 başlıkta yıllar sürecek sistem mühendisliği, geniş donanım erişimi, topluluk ve sürekli güvenlik/test altyapısı gerekir.
