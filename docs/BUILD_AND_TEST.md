# charOS Build & Test Guide

**Version:** 0.1.1  
**Last Updated:** 2026-12-10

---

## 1. Prerequisites

### 1.1 Host System Requirements
- Linux x86_64 (tested on Arch Linux, Ubuntu 22.04+)
- GCC 11+ (host compiler used with `-m32`/`-m64`)
- GNU Make 4.3+
- Binutils (ld, as, objcopy, nm, objdump)
- GRUB 2.06+ (grub-mkrescue, grub-file)
- QEMU 7.0+ (qemu-system-i386, qemu-system-x86_64)
- OVMF/EDK2 (for UEFI testing)
- mtools (mcopy, mmd, mdir, mformat)
- parted, sfdisk (for disk image creation)
- xorriso (for ISO creation)
- git (for version embedding)

### 1.2 Arch Linux Package List
```bash
pacman -S base-devel qemu-edk2-ovmf grub mtools parted dosfstools xorriso
```

### 1.3 Ubuntu/Debian Package List
```bash
apt install build-essential qemu-system-x86 qemu-efi-aarch64 \
  ovmf grub-pc-bin grub-efi-amd64-bin mtools parted dosfstools xorriso
```

### 1.4 Cross-Compiler (Optional - for Production)
```bash
# Build i686-elf and x86_64-elf cross-compilers
# See: https://wiki.osdev.org/GCC_Cross-Compiler
# Current Makefile uses host GCC with -m32/-m64 (works but not ideal)
```

---

## 2. Building

### 2.1 Standard Build (32-bit Kernel + ISO)
```bash
cd /home/mitsune/github-projects/charOS
make all
```
**Outputs:**
- `build/kernel.elf` - ELF kernel with debug symbols
- `build/kernel.bin` - Raw binary (Multiboot compliant)
- `build/charos.iso` - BIOS-bootable ISO (GRUB + kernel.bin)
- `hd.img` - 32MB virtio-blk test disk (created once)
- `nvme.img` - 64MB NVMe test disk with GPT (created once)

### 2.2 UEFI Build
```bash
make uefi        # Creates build/uefi/BOOTX64.EFI + build/uefi.img
make uefi-cd     # Creates build/charos-uefi.iso (El Torito UEFI CD)
```

### 2.3 64-bit Compilation Check
```bash
make check64     # Compiles all 150+ 64-bit kernel files (no link)
```

### 2.4 Clean & Rebuild
```bash
make clean       # Removes build/ directory
make rebuild     # clean + all
```

### 2.5 Build Variables
```bash
# Verbose build
make all V=1

# Custom compiler
make CC=clang all

# Parallel build (supported)
make -j$(nproc) all
```

---

## 3. Running & Testing

### 3.1 BIOS Boot (Interactive)
```bash
make run-iso
```
- Opens QEMU window with VGA display
- Serial output to `serial.log`
- Boots to shell on VT2 (text console)
- Press `Alt+F1` for GUI desktop (VT1)

### 3.2 BIOS Boot (Headless/CI)
```bash
make run-iso-headless
```
- Runs 6 seconds headless
- Prints serial.log to stdout
- Exits automatically

### 3.3 UEFI Boot (OVMF)
```bash
make run-uefi
```
- Uses OVMF firmware + UEFI CD
- 120s timeout
- Reports PASS/FAIL counts from uefi.log

### 3.4 UEFI + NVMe + USB Test
```bash
make run-uefi-nvme
```
- 200s timeout
- Tests xHCI, USB-HID, NVMe, GPT, diskfs persistence
- Reports PASS/FAIL from uefi-nvme.log

### 3.5 Direct Kernel Boot (No GRUB)
```bash
make run-kernel
```
- Boots kernel.elf directly via QEMU `-kernel`
- 3s timeout, prints serial.log

### 3.6 GDB Debugging
```bash
make debug
```
- Starts QEMU with `-s -S` (GDB port 1234, paused at start)
- Connect: `gdb build/kernel.elf -ex "target remote :1234"`

---

## 4. Test Suite

### 4.1 Full Integration Test
```bash
make test-full
```
- 300s timeout QEMU run with BIOS ISO + hd.img
- Counts `[PASS]` / `[FAIL]` in serial log
- Expected: 64 PASS, 0 FAIL

### 4.2 Host Unit Tests (64-bit Subsystems)
Each test compiles a host executable with subsystem code + test file:
```bash
make test-mem64       # PMM, slab, demand, CoW, KASLR, etc.
make test-smp64       # SMP, AP trampoline, IPI, TLB shootdown
make test-uefi64      # UEFI, ACPI, GOP, NVRAM, shim
make test-swap64      # Swap, PMM, CoW, pressure, zones
make test-heap64      # KHeap, slab, cache coloring, KASAN
make test-sec64       # ASLR, NX, stack canary, seccomp
make test-auth64      # passwd, PAM, sudo, capabilities
make test-vfs64       # VFS ops, dentry, mountns, flock
make test-fs64        # ext2, journal, fsync, xattr, quota
make test-pkg64       # charpkg, repo, depsolve, sign, flatpak
make test-init64      # init, unit, sockact, journald, cgroup
make test-net64       # IP, ARP/NDP, CUBIC, UDP, DHCP, TLS
make test-wifi64      # RTL probe, fwload, MAC, WPA3, mesh
make test-usb64       # UAS, audio, UVC, hub power, MSI
make test-audio64     # HDA, ALSA, mixer, Pulse, JACK
make test-gpu64       # Gallium, KMS, VK, GLES, VRAM, compute
make test-gpucomp64   # GPU 2D/3D kompozit rasterizer host testi (klip/alfa/olcekleme/3D/1080p)
make test-dyn64       # dinamik ELF64 cekirdegi host testi (dogrulama/hash/RELA/guvenlik)
make test-power64     # ACPI, S3/S4, cpufreq, cpuidle, battery
make test-sensor64    # hwmon, cputemp, fan, batt, sysmon
make test-fsadv64     # btrfs, zfs, sshfs, nfs, smb, luks
make test-libc64      # musl, pthread, dns, stdio, locale
make test-elf64       # ELF parse, dynlink, dlopen, ASLR
make test-link64      # prelink, ldpath, rpath, plugin, crypto
make test-user64      # shell, coreutils, busybox, regex
make test-wserver64   # Wayland, X11 compat, input, output
make test-de64        # Full 64-bit desktop suite (150+ modules)
```

### 4.3 32-bit Kernel Host Tests
```bash
make test-chfs        # chfs.c (uzun yol adları, izinler, fd sınırı)
make test-diskfs      # diskfs.c + RAM disk (kalıcılık, fsck, bozulma)
make test-pipe        # pipe.c (halka sarma, FIFO, EPIPE, EOF)
make test-cap22       # cap.c + verify.c
make test-sandbox23   # sandbox.c + verify.c
make test-verify24    # verify.c + cap.c + sandbox.c
make test-trace25     # trace.c
make test-prof26      # prof.c + verify.c
make test-version27   # version.c
make test-selftest28  # selftest.c + verify.c
make test-doc29       # doc.c + verify.c
make test-abi30       # abi.c + doc.c + verify.c
make test-power31     # power.c + verify.c
make test-thermal32   # thermal.c + power.c + verify.c
make test-usbdesc33   # usbdesc.c + verify.c
make test-pcibar34    # pcibar.c + verify.c
make test-raster35    # raster.c + verify.c
make test-audio36     # pcm.c + hdaverb.c + verify.c
make test-auth37      # auth.c + cap.c + abi.c + doc.c + verify.c
make test-watchdog38  # watchdog64 (via test-de64)
```

### 4.4 Test Output Format
```
PASS: 64
FAIL: none
```
Or on failure:
```
PASS: 63
FAIL: [SUBSYSTEM] test description [FAIL]
```

---

## 5. Development Workflow

### 5.1 Typical Edit-Build-Test Cycle
```bash
# 1. Edit source
vim kernel/memory/pmm.c

# 2. Incremental build (only changed files recompiled)
make all

# 3. Quick test (headless, 6s)
make run-iso-headless

# 4. If kernel panic or hang, check serial.log
cat serial.log

# 5. For deeper debugging
make debug
# In another terminal:
gdb build/kernel.elf -ex "target remote :1234" -ex "continue"
```

### 5.2 Adding a New Subsystem
1. Create `.c`/`.h` in appropriate `kernel/` subdirectory
2. Add to `KERNEL_SRCS` in Makefile
3. Add header to `include/` if public API
4. Write host test in `tests/host/test_*.c`
5. Add test target to Makefile (see existing patterns)
6. Run `make check64` if 64-bit code added

### 5.3 Adding a New User Program
1. Create `.c` in `user/`
2. Add build rules to Makefile (see `userprog`, `sh`, `echo`, `cat`)
3. Link with `user/user.ld` (base 0x1000000)
4. Add embed rule (e.g., `embed_foo.s` with `incbin`)
5. Add to `KERNEL_ASM_SRCS` in Makefile
6. Write to chFS in `kernel_main()` (see exec_test, sh, init, getty)

---

## 6. Debugging Tips

### 6.1 Serial Log Analysis
```bash
# Live tail
tail -f serial.log

# Search for failures
grep -i "fail\|panic\|fault\|oops" serial.log

# Count passes
grep -c "\[PASS\]" serial.log
```

### 6.2 Common Failure Patterns
| Symptom | Likely Cause | Check |
|---------|--------------|-------|
| Triple fault / reset | Double fault, stack overflow | IDT, TSS, stack size |
| Page fault in kernel | NULL pointer, use-after-free | `paging_get_phys`, kheap integrity |
| Page fault in user | Unmapped buffer, stack overflow | `is_user_buf_valid`, mmap |
| Hang at `sti` | Interrupt storm, PIC not remapped | `pic_init`, IRQ handlers |
| Hang at `schedule()` | No ready tasks, idle task dead | `task_list`, `idle_task` |
| UEFI ExitBootServices fail | Memory map changed | `GetMemoryMap` retry loop |

### 6.3 QEMU Monitor Commands
```bash
# In QEMU monitor (Ctrl+Alt+2)
(qemu) info registers
(qemu) info mem
(qemu) info pic
(qemu) info irq
(qemu) xp /100i 0x100000  # Disassemble kernel code
(qemu) xp /100x 0x100000  # Examine memory
```

### 6.4 GDB Scripts
```gdb
# .gdbinit for kernel debugging
define hook-stop
  info registers
  x/10i $pc
end

# Break on page fault
break page_fault_handler

# Break on panic
break panic

# Print task list
define print_tasks
  set $t = task_list
  while $t
    printf "pid=%d name=%s state=%d\n", $t->pid, $t->name, $t->state
    set $t = $t->next
  end
end
```

---

## 7. Build System Details

### 7.1 Key Makefile Variables
| Variable | Value | Description |
|----------|-------|-------------|
| `CC` | gcc | Host C compiler |
| `CFLAGS` | `-std=gnu99 -ffreestanding -O2 -Wall -Wextra -nostdlib -m32 -march=i686` | Kernel C flags |
| `ASFLAGS` | `--32` | 32-bit assembly |
| `LDFLAGS` | `-T linker.ld -nostdlib -melf_i386` | Kernel linker |
| `UEFI_CFLAGS` | `-m64 -mabi=ms -fno-stack-protector -fno-pic -nostdlib` | UEFI loader |
| `K64_CFLAGS` | `-m64 -ffreestanding -O2 -Wall -Wextra` | 64-bit kernel |

### 7.2 Dependency Tracking
```makefile
CFLAGS += -MMD -MP  # Generate .d files
-include $(KERNEL_OBJS:.o=.d)  # Auto-include
```

### 7.3 User Program Build (Special)
```makefile
# userprog.c MUST be built with -O0
# -O2 breaks syscall register allocation
$(USERPROG_BIN): $(USERPROG_C) ...
    $(CC) $(CFLAGS) -O0 -c $(USERPROG_C) -o $(BUILD_DIR)/userprog.o
    $(LD) -T user/user.ld -nostdlib -melf_i386 -o $(USERPROG_ELF) ...
    $(OBJCOPY) -O binary --strip-all $(USERPROG_ELF) $@
```

### 7.4 Shared Library Build
```makefile
SHLIB_FLAGS = -std=gnu99 -ffreestanding -Os -Wall -m32 -march=i686 \
              -Iinclude -fno-stack-protector -fno-asynchronous-unwind-tables \
              -nostdlib -shared -fPIC -Wl,--hash-style=sysv \
              -Wl,-z,now -Wl,-z,norelro -Wl,-z,noseparate-code \
              -Wl,--build-id=none
```

---

## 8. Continuous Integration

### 8.1 GitHub Actions Example (`.github/workflows/ci.yml`)
```yaml
name: CI
on: [push, pull_request]
jobs:
  build:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - name: Install deps
        run: sudo apt-get update && sudo apt-get install -y build-essential qemu-system-x86 qemu-efi-aarch64 ovmf grub-pc-bin grub-efi-amd64-bin mtools parted dosfstools xorriso
      - name: Build
        run: make rebuild
      - name: Test (headless)
        run: make run-iso-headless
      - name: Test (UEFI)
        run: make run-uefi
      - name: Check 64-bit
        run: make check64
```

### 8.2 Expected CI Times
| Job | Time (approx) |
|-----|---------------|
| Build | 30-60s |
| test-full (QEMU BIOS) | 60-120s |
| run-uefi (OVMF) | 30-60s |
| check64 (compile only) | 10-20s |
| All host tests | 60-120s |

---

## 9. Troubleshooting Build Issues

| Error | Solution |
|-------|----------|
| `grub-file: command not found` | Install `grub-common` or `grub2-tools` |
| `mformat: command not found` | Install `mtools` |
| `xorriso: command not found` | Install `xorriso` |
| `OVMF.4m.fd not found` | Install `ovmf` or `edk2-ovmf`; path may be `/usr/share/OVMF/OVMF_CODE.fd` |
| `ld: cannot find -lgcc` | Use `-nostdlib -nodefaultlibs` (already in CFLAGS) |
| `undefined reference to 'memcpy'` | Add `-nostdlib` but implement `memcpy`/`memset` in `kernel/lib/string.c` |
| `userprog: syscall number wrong` | Rebuild with `-O0` for userprog.c |
| `make: *** No rule to make target 'embed_foo.o'` | Add embed rule to Makefile for new user program |

---

## 10. Release Artifacts

### 10.1 Generated Files
```
build/
├── kernel.elf          # Debug kernel (with symbols)
├── kernel.bin          # Release kernel (raw binary)
├── charos.iso          # BIOS bootable ISO
├── charos-uefi.iso     # UEFI bootable ISO (El Torito)
├── uefi/
│   ├── BOOTX64.EFI     # UEFI application
│   └── efiboot.img     # FAT12 El Torito image
├── uefi.img            # 64MB FAT32 USB/disk image (MBR + ESP)
├── userprog.elf/bin    # Main user test program
├── sh.elf/bin          # Shell
├── init.elf/bin        # Init process
├── getty.elf/bin       # Login prompt
├── echo.elf/bin        # Echo utility
├── cat.elf/bin         # Cat utility
├── lib*.so             # Shared libraries
└── *.o                 # Object files
```

### 10.2 Release Checklist
- [ ] `make rebuild` passes
- [ ] `make test-full` → PASS 64 / FAIL 0
- [ ] `make run-uefi` → PASS 64 / FAIL 0
- [ ] `make check64` → OK
- [ ] All host tests (`make test-*64`) pass
- [ ] Serial logs clean (no unexpected FAIL)
- [ ] Version updated in `VERSION` file
- [ ] CHANGELOG.md updated

---

*Keep this guide updated as build system evolves.*

---

## 2026-12-18 — Güncel doğrulama komutları ve sonuçları

### Host testleri + derleme
```bash
make check          # kernel.bin + check64 + 54 host testi (hepsi PASS)
```

### 32-bit BIOS GRUB ISO (QEMU)
```bash
# QEMU/OVMF yoksa yerel çıkarımla (PATH/LD_LIBRARY_PATH qroot'a):
export PATH=$QROOT/usr/bin:$PATH LC_ALL=C
export LD_LIBRARY_PATH=$QROOT/usr/lib/x86_64-linux-gnu
make build/kernel.bin
grub-mkrescue -d $QROOT/usr/lib/grub/i386-pc -o build/charos-bios.iso build/iso
qemu-system-i386 -L $QROOT/usr/share/qemu -enable-kvm -cpu host \
  -cdrom build/charos-bios.iso -boot d -smp 2 -m 128M -device e1000 \
  -drive file=hd.img,format=raw,if=none,id=hd0 -device virtio-blk-pci,drive=hd0 \
  -serial file:serial_iso.log -display none -no-reboot
```
Sonuç: **146 PASS / 0 FAIL**, `Starting /bin/sh` görülür (shell). Yeni testler: `[SEC]` x3, `[3A]`, `[3D]`, `[1.2]`, `[5.2]`, `[4.0]`, `[4A] POSIX libc ABI`.

### 32-bit UEFI (OVMF)
```bash
make build/charos-uefi.iso
qemu-system-x86_64 -enable-kvm -cpu host -m 512M -smp 2 \
  -drive if=pflash,format=raw,readonly=on,file=OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=OVMF_VARS_4M.fd \
  -cdrom build/charos-uefi.iso -device e1000 \
  -drive file=hd.img,format=raw,if=none,id=hd0 -device virtio-blk-pci,drive=hd0 \
  -serial file:uefi_serial.log -display none -no-reboot
```
Sonuç: **146 PASS / 0 FAIL**, shell.

### 64-bit erken çekirdek (loader64 + kernel64.elf, OVMF)
```bash
make build/charos64-uefi.iso     # kernel64.elf + BOOTX64.EFI + efiboot.img
make run-uefi64 OVMF64_CODE=/path/OVMF_CODE_4M.fd OVMF64_VARS=/path/OVMF_VARS_4M.fd
```
Beklenen seri satırları:
```
[K64] long mode (EFER.LMA+LME) [PASS]
[K64] pmm64 alloc/free/pattern [PASS]
[K64] paging64 identity map (2MB pages) + NX [PASS]
[K64] gdt64/tss64 (ltr=0x18) [PASS]
[K64] idt64 exception (#BP) round-trip [PASS]
[K64] syscall64 MSRs (STAR/LSTAR/SFMASK/SCE) [PASS]
K[64] ALL TESTS PASS (halt)
```

### Fiziksel donanım
Bu ortamda fiziksel hedef donanım bulunmadığından gerçek makine boot'u doğrulanmamıştır; tüm kanıt QEMU 10.2.1 + OVMF 4M üzerindedir.


### Gerçek ağ üzerinden TCP listen/accept (QEMU hostfwd)
```bash
# QEMU: -netdev user,id=n0,hostfwd=tcp:127.0.0.1:18080-:8080 -device e1000,netdev=n0
# Host istemcisi (Python):
python3 - <<'PY'
import socket
s = socket.create_connection(("127.0.0.1", 18080), timeout=1)
s.sendall(b"GET / HTTP/1.0\r\nHost: charos\r\n\r\n")
print(s.recv(4096))   # b'HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\nPONG'
PY
```
Sonuç: guest kernel gelen SYN'i `SYN_RECEIVED` → SYN-ACK → ACK/veri → `ESTABLISHED` → `accept` akışıyla kabul eder ve HTTP yanıtını gönderir. Host istemci `PONG` alır; serial logda `[5.2] real network TCP accept [PASS]` ve shell görülür (host istemci yoksa normal regresyonda test `[SKIP]` basar, FAIL sayılmaz). pcap (`-object filter-dump`) çıktısında guest SYN-ACK ve `HTTP/1.1 200 OK ... PONG` segmenti checksum'ları doğru görülür.


### 64-bit KASLR (PIE) doğrulaması
```bash
make build/charos64-uefi.iso
# OVMF ile iki kez boot et; ardışık boot'larda farklı taban:
# RUN1: KASLR base=0x000000000ea00000  relocs=35  [K64] KASLR load base=0xEA000000 reloc=ok [PASS]
# RUN2: KASLR base=0x0000000009600000  relocs=35  [K64] KASLR load base=0x96000000 reloc=ok [PASS]
# Her iki boot: K[64] ALL TESTS PASS (halt)
```
`kernel64.elf` `file` çıktısı: `ELF 64-bit LSB pie executable, x86-64, static-pie linked`; `readelf -r` 35 `R_X86_64_RELATIVE`.


### 3E: 32-bit PAE + NX + W^X doğrulaması
```bash
make check    # check64 + 55 host testi (test_pae 19 kontrol dahil)
# BIOS/QEMU:
[3A] Paging enabled PAE+NX CR3=0x1A0000 pool=0x1A1000
[3E] PAE NX/W^X test...
[PAGE FAULT] fault=0x1403DF0 eip=0x1403DF0 err=0x15 pid=59 U ID
[3E] PAE NX/W^X [PASS]
BIOS PASS=147 FAIL=0 shell=1
# UEFI/OVMF 32-bit:
[3A] Paging enabled PAE+NX CR3=0x1A0000 pool=0x1A1000
[3E] PAE NX/W^X [PASS]
UEFI32 PASS=147 FAIL=0 shell=1
```
Not: `err=0x15` = P|U|I/D (NX talimat getirme ihlali); test çocuğu yığına yazılan `mov eax,42; ret` kodunu çalıştırmaya çalışınca öldürülür, parent waitpid status 0 görür.


### 3F/3D+ seccomp-BPF, LSM policy ve tam kullanıcı W^X doğrulaması
```bash
make check    # check64 + 56 host testi (test-seccomp + test-lsm + test-pae dahil)
# BIOS/QEMU:
[3E] PAE NX/W^X [PASS]
[PAGE FAULT] ... err=0x15 ... U ID    # NX stack
[PAGE FAULT] ... err=0x7 ... W U     # RO text yazma
[3F] seccomp-BPF filter test...
[SECCOMP] kill nr=3 pid=5F
[3F] seccomp-BPF filter [PASS]
[3D] LSM policy layer [PASS]
BIOS PASS=149 FAIL=0 shell=1
# UEFI/OVMF 32-bit:
[3F] seccomp-BPF filter [PASS]
[3D] LSM policy layer [PASS]
UEFI32 PASS=149 FAIL=0 shell=1
```


### 3G/3F+ ASLR + genişletilmiş seccomp doğrulaması
```bash
make check    # check64 + 57 host testi (test_aslr 24, test_seccomp 35, test_lsm 43, test_pae 19)
# İki ardışık BIOS/QEMU boot:
# RUN1: [ASLR] stack=1966D20 brk=5045078 mmap1=3195000 mmap2=37B3000 lib=3C8A13D
#       [3G] user ASLR [PASS]   BIOS PASS=150 FAIL=0 shell=1
# RUN2: [ASLR] stack=1DA0D58 brk=522A078 mmap1=35E4000 mmap2=3B7C000 lib=31DA13D
#       [3G] user ASLR [PASS]   BIOS PASS=150 FAIL=0 shell=1
# UEFI/OVMF 32-bit:
# UEFI32 PASS=150 FAIL=0 shell=1 ([3G],[3F],[3D],[3E] hepsi PASS)
```


### 5.2c soket poll/select/FIN doğrulaması
```bash
make check    # 57 host testi; test-seccomp/test_aslr/test-pae/test-socket dahil
# test_socket: SONUC: TUMU PASS (70 pass, 0 fail)
# BIOS/QEMU:  [5.2c] socket poll/select/FIN [PASS]  -> BIOS PASS=151 FAIL=0 shell=1
# UEFI32:     [5.2c] socket poll/select/FIN [PASS]  -> UEFI32 PASS=151 FAIL=0 shell=1
```


### 3H/5.2d WP/RO + supervisor CoW + soket ref doğrulaması
```bash
make check    # 57 host testi; test_socket 74 kontrol PASS
# BIOS/QEMU (iki ardışık boot):
[3H] WP=1 kernel text RO [PASS]
[3H] sup CoW va=0x5501000 old=D87000 new=D8C000
[3H] supervisor CoW [PASS]
[5.2c] socket poll/select/FIN [PASS]
BIOS PASS=153 FAIL=0 shell=1
# UEFI/OVMF 32-bit:
UEFI32 PASS=153 FAIL=0 shell=1
```


### 3I 32-bit kernel KASLR doğrulaması
```bash
make check   # 57 host testi PASS
# BIOS/QEMU ardışık 3 boot:
#   [3I] 32-bit kernel KASLR base=0x4F6000 slide=0x3F6000 -> [3I] 32-bit kernel KASLR [PASS]
#   [3I] 32-bit kernel KASLR base=0x39D000 slide=0x29D000 -> [3I] 32-bit kernel KASLR [PASS]
#   [3I] 32-bit kernel KASLR base=0x4AB000 slide=0x3AB000 -> [3I] 32-bit kernel KASLR [PASS]
#   her boot: BIOS PASS=154 FAIL=0 shell=1
# UEFI/OVMF 32-bit:
#   [3I] 32-bit kernel KASLR base=0x2EF000 slide=0x1EF000 -> PASS
#   [3I] 32-bit kernel KASLR base=0x427000 slide=0x327000 -> PASS
#   UEFI32 PASS=154 FAIL=0 shell=1
```


### 5.2e nonblocking/UDP/EINTR/cwnd doğrulaması
```bash
make check    # 57 host testi; test_socket 94 kontrol PASS
# BIOS/QEMU:
[5.2e] socket nonblock/UDP/EINTR [PASS]   BIOS PASS=155 FAIL=0 shell=1
# UEFI/OVMF 32-bit:
[5.2e] socket nonblock/UDP/EINTR [PASS]   UEFI32 PASS=155 FAIL=0 shell=1
```


### 31J 64-bit ring3 + syscall doğrulaması (UEFI64/OVMF)
```bash
make build/kernel64.elf && make build/charos64-uefi.iso
# OVMF_CODE_4M.fd + OVMF_VARS_4M.fd ile qemu-system-x86_64 -cdrom build/charos64-uefi.iso
# 3 boot:
#   KASLR base=0x0F600000 -> K64 PASS: 8, K[64] ALL TESTS PASS
#   KASLR base=0x05200000 -> K64 PASS: 8, K[64] ALL TESTS PASS
#   KASLR base=0x06A00000 -> K64 PASS: 8, K[64] ALL TESTS PASS
# Her boot:
#   K64-RING3-SYSCALL-OK
#   [K64] ring3 user task + syscall entry/return [PASS]
#   K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 5.2f UDP sendto/recvfrom doğrulaması
```bash
make check    # 57 host testi; test_socket 103 kontrol PASS
# BIOS/QEMU:  [5.2f] UDP sendto/recvfrom [PASS] -> BIOS PASS=156 FAIL=0 shell=1
# UEFI32:     [5.2f] UDP sendto/recvfrom [PASS] -> UEFI32 PASS=156 FAIL=0 shell=1
```


### 31K 64-bit timer + syscall tablosu doğrulaması
```bash
make build/kernel64.elf && make build/charos64-uefi.iso
# OVMF/UEFI64 3 boot:
#   [K64] timer PIT-TSC tsc/ms=2421910 [PASS]
#   K64-RING3-SYSCALL-OK
#   [K64] ring3 user task + syscall entry/return [PASS]
#   K[64] ALL TESTS PASS  (K64 PASS: 9, KASLR base 0x0E000000)
#   ... base 0x07400000, base 0x08400000 (3/3 PASS)
make check   # 57 host testi PASS
```


### 31L 64-bit kesinti tabanlı timer doğrulaması
```bash
make build/kernel64.elf && make build/charos64-uefi.iso
# OVMF/UEFI64 3 boot:

#   [K64] timer PIC-PIT IRQ0 100Hz [PASS]
#   K64-RING3-SYSCALL-OK
#   [K64] ring3 user task + syscall entry/return [PASS]
#   K[64] ALL TESTS PASS   (K64 PASS: 9, KASLR base 0x07E00000)
#   ... 0x0EC00000, 0x03E00000 (3/3 PASS)
make check   # 57 host testi PASS
```


### 31M 64-bit ATA PIO blok sürücüsü doğrulaması
```bash
# 1MB test diski: ilk sektör başı "BLK\n"
python3 -c "b=bytearray(1024*1024); b[0:4]=b'BLK\\n'; open('/tmp/ata_test.img','wb').write(b)"
# QEMU: -drive file=/tmp/ata_test.img,format=raw,if=ide,index=0
# OVMF/UEFI64 3 boot:
#   [K64] block ATA PIO sector0 magic [PASS] sectors=2048
#   K64 PASS: 10, K64-RING3-SYSCALL-OK, [K64] ALL TESTS PASS
# Disk olmadan: [K64] block ATA PIO [SKIP] (disk yok) + ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31N 64-bit e1000 ağ sürücüsü doğrulaması
```bash
# QEMU: -netdev user,id=n0 -device e1000,netdev=n0 + ATA test diski
# OVMF/UEFI64 3 boot:
#   [K64] net e1000 PCI/MMIO/MAC/TX [PASS] mac=525400123456
#   [K64] block ATA PIO sector0 magic [PASS] sectors=2048
#   K64-RING3-SYSCALL-OK
#   [K64] ring3 user task + syscall entry/return [PASS]
#   K[64] ALL TESTS PASS  (K64 PASS: 11, KASLR base 0x09A00000)
#   ... 0x0AC00000, 0x0C200000 (3/3 PASS)
make check   # 57 host testi PASS
```


### 31O 64-bit e1000 RX + ARP/ICMP doğrulaması
```bash
# QEMU: -netdev user,id=n0 -device e1000,netdev=n0 + ATA test diski
# OVMF/UEFI64 3 boot:
#   [K64] net e1000 PCI/MMIO/MAC/TX [PASS] mac=525400123456
#   [K64] net e1000 RX/ARP reply [PASS] gw=52550A000202
#   [K64] net ICMP echo reply [PASS]
#   [K64] block ATA PIO sector0 magic [PASS] sectors=2048
#   K64 PASS: 13, K64-RING3-SYSCALL-OK, [K64] ALL TESTS PASS
#   KASLR base 0x0A600000 / 0x07600000 / 0x09800000
make check   # 57 host testi PASS
```


### 31P 64-bit kullanıcı bellek yönetimi doğrulaması
```bash
make build/kernel64.elf && make build/charos64-uefi.iso
# OVMF/UEFI64 3 boot (e1000 + ATA test diski):
#   K64 PASS: 13, K64-RING3-SYSCALL-OK,
#   [K64] ring3 user task + syscall entry/return [PASS], K[64] ALL TESTS PASS
#   ring3: brk(0x40012000) yaz/oku, mmap(8192) yaz/oku, munmap, getrandom(16)
#   KASLR base 0x02600000 / 0x0AC00000 / 0x07000000
make check   # 57 host testi PASS
```


### 31Q 64-bit kalıcı ATA FS doğrulaması
```bash
# Taze 1MB disk: ilk sektör "BLK\n"; aynı imajla ardışık boot
# Boot1: [K64] fs64 persistent ATA FS [PASS] persisted=0  (K64 PASS: 14)
# Boot2: [K64] fs64 persistent ATA FS [PASS] persisted=1  (K64 PASS: 14)
# Boot3: [K64] fs64 persistent ATA FS [PASS] persisted=1  (K64 PASS: 14)
# Ring3: fs_write("k64f","TEST",4) + fs_read -> 4 bayt "TEST" [PASS]
# Diskte: LBA4 = "C64FS001" tablosu (boot, k64f); LBA8 = "persist64"
make check   # 57 host testi PASS
```


### 5.2g poll/select non-socket doğrulaması
```bash
make check    # 57 host testi PASS
# BIOS/QEMU: [5.2g] poll/select non-socket fd [PASS] -> BIOS PASS=157 FAIL=0 shell=1
# UEFI32:    [5.2g] poll/select non-socket fd [PASS] -> UEFI32 PASS=157 FAIL=0 shell=1
```


### 31R 64-bit UDP katmanı doğrulaması
```bash
# OVMF/UEFI64 + -netdev user,id=n0 -device e1000,netdev=n0 + FS/ATA diski
# 3 boot:
#   [K64] net UDP loopback TX/RX/checksum [PASS]
#   [K64] net UDP DHCP DISCOVER/OFFER [PASS] ip=0x000000000A00020F
#   K64 PASS: 16, K[64] ALL TESTS PASS
#   KASLR base 0x10200000 / 0x10E00000 / 0x07A00000
make check   # 57 host testi PASS
```


### 31S 64-bit TCP handshake + veri doğrulaması
```bash
# Host: python3 127.0.0.1:18081 dinleyen sunucu (accept -> recv PING -> send PONG)
# QEMU: -netdev user,id=n0 -device e1000,netdev=n0 + ATA/FS diski
# 3 boot:
#   [K64] net TCP 3-way+data [PASS] port=18081 ack=0x506F0005
#   K64 PASS: 17, K[64] ALL TESTS PASS
#   Host: ACCEPT, GOT b'PING', SENT PONG
#   KASLR base 0x04400000 / 0x05800000 / 0x10200000
make check   # 57 host testi PASS
```


### 5.2h VFS fd poll/select64 doğrulaması
```bash
make check   # 57 host testi PASS
# BIOS/QEMU:  [5.2h] VFS fd poll/select64 [PASS] -> BIOS PASS=158 FAIL=0 shell=1
# UEFI32:     [5.2h] VFS fd poll/select64 [PASS] -> UEFI32 PASS=158 FAIL=0 shell=1
```


### 31T 64-bit TCP listen/accept + cwnd + RTO doğrulaması
```bash
# Host 18081: python TCP sunucu (accept -> recv PING -> send PONG)
# Host 18082: QEMU hostfwd=tcp::18082-:18082; python istemci connect -> send HELLO -> recv WORLD
# QEMU: -netdev user,id=n0,hostfwd=tcp::18082-:18082 -device e1000,netdev=n0 + ATA/FS diski
# 3 boot (RUN1/RUN3/RUN4):
#   [K64] net TCP 3-way+data [PASS] port=18081 ack=0x506F0005
#   [K64] net TCP listen/accept+cwnd [PASS] cwnd=5846 retx=0
#   [K64] net TCP RTO retransmit [PASS] retx>=1
#   K64 PASS: 19, K[64] ALL TESTS PASS
#   host: ACCEPT/GOT PING/SENT PONG + CLIENT_GOT b'WORLD'
make check   # 57 host testi PASS
```


### 3F++/3D++ seccomp + LSM domain doğrulaması
```bash
make check   # 57 host testi; test_seccomp 47, test_lsm 52 kontrol PASS
# BIOS/QEMU:
[3F] seccomp-BPF filter [PASS]
[3D] LSM policy layer [PASS]
[3D] LSM task domain [PASS]
BIOS PASS=159 FAIL=0 shell=1
# UEFI/OVMF 32-bit:
UEFI32 PASS=159 FAIL=0 shell=1
```


### 5.2i TCP CUBIC/ECN/SACK doğrulaması
```bash
make check    # 57 host testi; test_socket 119 kontrol PASS
# BIOS/QEMU:  [14I] tcp rto/window/cksum [PASS], 159 PASS / 0 FAIL, shell=1
# UEFI32:     159 PASS / 0 FAIL, shell=1
```


### 3F+++/3D+++ seccomp + LSM rol:tip doğrulaması
```bash
make check   # 57 host testi; test_seccomp 55, test_lsm 63 kontrol PASS
# BIOS/QEMU:  [3D] LSM task domain [PASS], [3D] LSM role/type context [PASS]
#             BIOS PASS=160 FAIL=0 shell=1
# UEFI32:     160 PASS / 0 FAIL, shell=1
```


### 31U 64-bit VFS işlemleri doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski; host 18081 server, 18082 client
# 3 boot:
#   [K64] fs64 mkdir/stat/list/unlink [PASS]
#   [K64] net TCP 3-way+data [PASS], listen/accept+cwnd [PASS], RTO retransmit [PASS]
#   K64 PASS: 20, K64-RING3-SYSCALL-OK, K[64] ALL TESTS PASS
#   host: ACCEPT/GOT PING/SENT PONG + CLIENT_GOT b'WORLD'
make check   # 57 host testi PASS
```


### 31V 64-bit SMP AP boot doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski + host 18081 server/18082 client
# -smp 2 (3 boot):
#   SMP MADT lapic_count=2
#   [K64] SMP MADT cpu_ids=2 AP online=1 [PASS]
#   K64 PASS: 21, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   SMP MADT lapic_count=4
#   [K64] SMP MADT cpu_ids=4 AP online=3 [PASS]
#   K64 PASS: 21, K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31W 64-bit AP GDT/TSS + iş döngüsü doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski + host server/client
# -smp 2 (3 boot):
#   [K64] SMP MADT cpu_ids=2 AP online=1 jobs=2 [PASS]
#   [K64] SMP per-CPU GDT/TSS+AP jobs [PASS]
#   K64 PASS: 22, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   SMP MADT lapic_count=4
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   [K64] SMP per-CPU GDT/TSS+AP jobs [PASS]
#   K64 PASS: 22, K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31X 64-bit AP LAPIC timer doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski + host server/client
# -smp 2 (3 boot):
#   [K64] SMP MADT cpu_ids=2 AP online=1 jobs=2 [PASS]
#   [K64] SMP per-CPU GDT/TSS+AP jobs [PASS]
#   [K64] SMP AP LAPIC timer ticks [PASS]
#   K64 PASS: 23, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   [K64] SMP AP LAPIC timer ticks [PASS]
#   K64 PASS: 23, K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31Y/31Z AP preemptive ctx switch + ring3 kullanıcı görevi
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski + host server/client
# -smp 2 (3 boot):
#   [K64] SMP AP preemptive ctx switch [PASS]
#   [K64] SMP AP ring3 user task [PASS]
#   K64 PASS: 25, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   [K64] SMP AP preemptive ctx switch [PASS]
#   [K64] SMP AP ring3 user task [PASS]
#   K64 PASS: 25, K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31AA 64-bit dosya izin zorlaması doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski + host server/client
# -smp 2 (3 boot):
#   [K64] fs64 permission enforcement [PASS]
#   K64-RING3-SYSCALL-OK
#   K64 PASS: 26, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   [K64] fs64 permission enforcement [PASS]
#   K64-RING3-SYSCALL-OK
#   K64 PASS: 26, K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31AB 64-bit ağaç VFS doğrulaması
```bash
# Taze 1MB ATA imajı (sector0 "BLK\n") + OVMF/UEFI64 + e1000 + hostfwd 18082
# + host server/client ile -smp 2 ardışık 3 boot:
#   [K64] fs64 persistent ATA FS [PASS] persisted=0 / 1 / 1
#   [K64] fs64 tree/owner/group/rename/rmdir [PASS]
#   K64-RING3-SYSCALL-OK  (ring3 agac/rename/chown/group erisim testi)
#   K64 PASS: 27, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4 ayni imaj:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   [K64] fs64 tree/owner/group/rename/rmdir [PASS]
#   K64 PASS: 27, K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31AC 64-bit USB xHCI doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski + host server/client
# QEMU ek aygitlari: -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
# -smp 2 (3 temiz boot, taze imaj):
#   [K64] USB xHCI PCI/MMIO/reset/port/slot/address/descriptor [PASS]
#       ports=8 port=5 speed=3 vid=0x0627 pid=0x0001 class=0
#   [K64] fs64 persistent ATA FS [PASS] persisted=0 / 1 / 1
#   K64 PASS: 28, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   [K64] USB xHCI ... [PASS] ports=8 port=5 speed=3 vid=0x0627 pid=0x0001
#   K64 PASS: 28, K[64] ALL TESTS PASS
# xHCI aygiti olmadan:
#   [K64] USB xHCI [SKIP] (denetleyici yok), K64 PASS: 27, ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31AD 64-bit kullanıcı kütüphanesi (lib64) doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski + qemu-xhci + usb-kbd
# + host server/client, taze imajla -smp 2 (3 boot):
#   userlib64 blob: 3830 bytes
#   ULIB64-OK
#   [K64] userlib64 C API + fs/blk/net syscall wrappers [PASS]
#   [K64] USB xHCI ... [PASS], persisted=0 / 1 / 1
#   K64 PASS: 29, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   ULIB64-OK, userlib64 C API ... [PASS], K64 PASS: 29, ALL TESTS PASS
# Test sonrasi disk: C64FS002 count=5 -> /, boot, kt, k64f, d (/ulib temiz)
make check   # 57 host testi PASS
```


### 31AE USB HID boot klavye doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski
# + -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0,id=kbd
# + -qmp unix:/tmp/qmp.sock,server,nowait
# Kernel "USB HID keyboard ready" yazinca: python3 tests/host/qmp_sendkey.py /tmp/qmp.sock a
# -smp 2 (3 temiz boot):
#   [K64] USB xHCI ... [PASS] ports=8 port=5 speed=3 vid=0x0627 pid=0x0001
#   [K64] USB HID keyboard config/control/config-endpoint [PASS] if=0 dci=3 maxp=8 report=63
#   [K64] USB HID keyboard interrupt IN EP [PASS] key=0x04 dci=3 ep=0x81 maxp=8 report_desc=63
#   ULIB64-OK, persisted=0/1/1, K64 PASS: 31, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   USB xHCI + HID PASS key=0x04, K64 PASS: 31, ALL TESTS PASS
make check   # 57 host testi PASS
```


### 3F+++ stateful seccomp map doğrulaması
```bash
make test-seccomp
# SONUC: TUMU PASS (118 pass, 0 fail)  # map create/array/hash/stateful/per-nr/del/erase
make check                                # 57 host testi + 32-bit kernel/64-bit derleme
# BIOS ve UEFI32 QEMU boot:
#   [30] abi [PASS]
#   [3F] seccomp-BPF filter [PASS]
#   [3F+] seccomp maps/stateful [PASS]   # fork cocukta 2 ALLOW + 2 DENY, map[0]==4
#   FAIL=0
```


### 3D++++ / 3F++++ testleri
```bash
make test-lsm       # SONUC: TUMU PASS (99 pass, 0 fail)
make test-seccomp   # SONUC: TUMU PASS (150 pass, 0 fail)
make check          # 57 host testi + 32-bit kernel + 64-bit derleme
# BIOS QEMU:  PASS=159 FAIL=0 (marker [3G]'ye kadar)
#   [30] abi [PASS]
#   [3F++] seccomp user-notify/trace [PASS]
#   [3D++++] LSM transition/MLS [PASS]
# UEFI32 QEMU: PASS=159 FAIL=0, ayni uc marker PASS
```


### 31AF USB storage (xHCI BOT/SCSI) + EHCI doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski
# + -device qemu-xhci,id=xhci
# + -driver file=usb_disk.img,if=none,id=usbdisk
#   -device usb-storage,drive=usbdisk,bus=xhci.0
# + -device usb-ehci,id=ehci -device usb-kbd,bus=ehci.0
# usb_disk.img: 1MB, sektor0 "USBDISK"
# -smp 2 (3 temiz boot):
#   [K64] USB mass storage BOT/SCSI config/config-endpoint [PASS] if=0 dci_out=4 dci_in=3 maxp_out=1024 maxp_in=1024
#   [K64] USB storage BOT/SCSI INQUIRY/READ-CAP/READ10/WRITE10 [PASS] vendor=QEMU product=QEMU HARDDISK lba=2047 block=512 lba0=USBDISK lba1=write-readback
#   [K64] USB EHCI PCI/MMIO/HCRESET/port [PASS] ports=6 port=1 speed=2 portsc=0x1005
#   32× [PASS], K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
#   host: usb_disk.img offset 512 pattern (i*3+1) ok
# -smp 4: ayni PASS=32, host LBA1 pattern ok
# HID regresyon: qemu-xhci+usb-kbd+QMP key a -> K64 PASS: 31, key=0x04
make check   # 57 host testi PASS
```


### 5.2j 32-bit TCP SACK/ECN/RTO host + QEMU regresyonu
```bash
make test-socket
# SONUC: TUMU PASS (189 pass, 0 fail)
#   - 2 bloklu SACK option (kind8 len18, optlen20) + 8 OOO segment reassembly
#   - peer SACK 2 blok parse/skor tahtasi, SEG0/SEG2 kaybinda SACK'li SEG1/SEG3 atlanir
#   - RTO exponential backoff (rex_count 1/2, 2*RTO/4*RTO)
#   - ECN ECT(0), CE/ECE, CWR, ayni pencerede tek azaltma, ECN'siz baglanti reddi
make check   # 57 host testi + 32-bit/64-bit derleme
# BIOS + UEFI32 QEMU: PASS=159 FAIL=0 (3G'ye kadar; 5.2c/e/f/g/h PASS)
```


### 31AG EHCI QH/qTD enumerasyon doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski
# + qemu-xhci + usb-storage (xhci) + usb-ehci + usb-kbd (ehci)
# -smp 2 (3 temiz boot):
#   [K64] USB xHCI ... [PASS] / xHCI storage BOT/SCSI PASS
#   [K64] USB EHCI PCI/MMIO/HCRESET/port [PASS] ports=6 port=1 speed=2
#   [K64] USB EHCI QH/qTD enum GET_DESCRIPTOR+SET_ADDRESS+CONFIG [PASS]
#         vid=0x0627 pid=0x0001 cfg_total=34
#   K64 PASS: 33, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   xHCI storage PASS, EHCI QH/qTD enum PASS, K64 PASS: 33
```


### 31AH AP preemptive scheduler + AP syscall doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd 18082 + ATA/FS diski
# + qemu-xhci + usb-storage + usb-ehci + usb-kbd
# -smp 2 (3 temiz boot):
#   [K64] SMP AP ring3 user task [PASS]
#   [K64] SMP task table + AP preemptive ring3 scheduler [PASS] tasks=2 switches=4
#   K64 PASS: 34, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   [K64] SMP task table + AP preemptive ring3 scheduler [PASS] tasks=6 switches=12
#   K64 PASS: 34, K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31AI per-task CR3 izolasyonu doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd + ATA/FS + qemu-xhci/usb-storage + usb-ehci/usb-kbd
# -smp 2 (3 temiz boot):
#   [K64] SMP task table + AP preemptive ring3 scheduler [PASS] tasks=2 switches=4
#   K64 PASS: 34, K[64] ALL TESTS PASS, CLIENT_GOT b'WORLD'
# -smp 4:
#   [K64] SMP MADT cpu_ids=4 AP online=3 jobs=7 [PASS]
#   [K64] SMP task table + AP preemptive ring3 scheduler [PASS] tasks=6 switches=12
#   K64 PASS: 34, K[64] ALL TESTS PASS
make check   # 57 host testi PASS
```


### 31AJ EHCI bulk qTD BOT/SCSI doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd + ATA/FS + usb-ehci + usb-storage (xhci yok)
# -smp 2 (3 temiz boot) ve -smp 4:
#   [K64] USB EHCI bulk qTD BOT/SCSI INQUIRY/READ-CAP/READ10/WRITE10 [PASS]
#     ep_out=0x02 ep_in=0x81 maxp=512
#   EHCI_LBA1_OK: True (host usb_disk.img LBA1 pattern i*5+7)
#   32× [PASS], K[64] ALL TESTS PASS (halt), CLIENT_GOT b'WORLD'
```

### 31AK EHCI interrupt IN qTD HID klavye doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd + ATA/FS + qemu-xhci/usb-storage + usb-ehci/usb-kbd
# -qmp unix:/tmp/opencode/qmp.sock,server=on,wait=off
# "USB EHCI HID keyboard ready" logunu görünce QMP input-send-event ile 'a' gönder:
# -smp 2 (3 temiz boot) ve -smp 4:
#   [K64] USB EHCI HID keyboard interrupt IN qTD [PASS] key=0x04
#     ep=0x81 maxp=8 interval=7
#   35× [PASS], tasks=2 switches=4 (-smp2) / tasks=6 switches=12 (-smp4)
#   K[64] ALL TESTS PASS (halt), CLIENT_GOT b'WORLD'
# EHCI klavye-only (xHCI yok, -smp 2): 32× [PASS], EHCI HID PASS key=0x04
# xHCI HID-only regresyon (EHCI yok, -smp 2): 32× [PASS], xHCI HID PASS key=0x04
make check   # 57 host testi PASS
```


### 31AL AP scheduler exit/zombie + bloklayan waitpid doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd + ATA/FS + qemu-xhci/usb-storage
#   + usb-ehci/usb-kbd + QMP (a -> key=0x04)
# -smp 2 (3 temiz boot):
#   [K64] SMP task table + AP preemptive ring3 scheduler [PASS]
#     tasks=2 switches=4 zombies=1 blocks=1
#   35× [PASS], K[64] ALL TESTS PASS (halt), CLIENT_GOT b'WORLD'
# -smp 4:
#   tasks=6 switches=12 zombies=3 blocks=3
#   35× [PASS], K[64] ALL TESTS PASS (halt), CLIENT_GOT b'WORLD'
make check   # 57 host testi PASS
```


### 31AM WNOHANG + çoklu çocuk + zombie reap doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd + ATA/FS + qemu-xhci/usb-storage
#   + usb-ehci/usb-kbd + QMP (a -> key=0x04)
# -smp 2 (3 temiz boot):
#   [K64] SMP task table + AP preemptive ring3 scheduler [PASS]
#     tasks=3 switches=4 zombies=0 zcreated=2 reaped=2 blocks=1
#   35× [PASS], K[64] ALL TESTS PASS (halt), CLIENT_GOT b'WORLD'
# -smp 4:
#   tasks=9 switches=12 zombies=0 zcreated=6 reaped=6 blocks=3
#   35× [PASS], K[64] ALL TESTS PASS (halt), CLIENT_GOT b'WORLD'
make check   # 57 host testi PASS
```


### 1.4 VFS ACL doğrulaması
```bash
make test-vfscore
# SONUC: TUMU PASS (86 pass, 0 fail)
#   ACL set/count, named user/group/other, MASK, owner muafiyeti,
#   hatali ACL redleri, get/kucuk tampon, vfs_open R/RW/W, clear+mode

bash /tmp/opencode/build_iso.sh
# BIOS QEMU (e1000 + virtio-blk):
#   [1.4] VFS ACL [PASS]
#   [30] abi [PASS]
#   PASS=160 FAIL=0 (ACL dahil)
make check   # tum host testleri PASS (test-vfscore 86 dahil)
```


### 1.4b diskfs kalıcı ACL doğrulaması
```bash
make test-diskfsvfs    # SONUC: TUMU PASS (59 pass, 0 fail)
#   ACL diskfs set callback -> df_acl_get diskten
#   df_check + diskfs_recover (journal commit sonrasi temiz)
#   5 ek dosya -> 2 sektörlük ACL zinciri
#   diskfs_mount_at + vfs_init + diskfs_vfs_init remount sonrasi
#   acl_count=5, user(1000) R serbest / W red, kalici clear
make test-diskfs       # 25 pass
make test-vfscore      # 86 pass
bash /tmp/opencode/build_iso.sh
# BIOS QEMU: [1.4] VFS ACL [PASS] (chFS + /disk), FAIL=0
# UEFI32 QEMU: [1.4] VFS ACL [PASS], FAIL=0
make check             # tum host testleri PASS
```


### 3F+++++ bloklayan seccomp supervisor doğrulaması
```bash
make test-seccomp    # SONUC: TUMU PASS (189 pass, 0 fail)
#   kuyruk FIFO/id, ERRNO/RETVAL/ALLOW yanıt-sonuç, consume,
#   geçersiz id/action, 17. olay taşması, reset
bash /tmp/opencode/build_iso.sh
# BIOS QEMU: [3F] / [3F+] / [3F++] / [3F+++]
#   [3F+++] seccomp blocking supervisor [PASS]
#   [30] abi [PASS], PASS=161 FAIL=0
make build/charos-uefi.iso   # UEFI32 QEMU: [3F+++] PASS, PASS=161 FAIL=0
make check                   # tum host testleri PASS
```


### 3F+++++ genişletme doğrulaması (listener/cancel/ptrace/single-step)
```bash
make test-seccomp    # SONUC: TUMU PASS (200 pass, 0 fail)
#   listener filtreli next_for, listener_of, pending/delivered abort
bash /tmp/opencode/build_iso.sh
# BIOS QEMU: [3F] / [3F+] / [3F++] / [3F+++] / [3F++++]
#   [3F++++] seccomp listener/ptrace/ss [PASS]
#   [30] abi [PASS], PASS=162 FAIL=0
make build/charos-uefi.iso   # UEFI32 QEMU: [3F++++] PASS, PASS=162 FAIL=0
make check                   # tum host testleri PASS
```


### 31AN AP scheduler bloklayan sleep + sinyal/reparenting doğrulaması
```bash
# OVMF/UEFI64 + e1000 + hostfwd + ATA/FS + qemu-xhci/usb-storage
#   + usb-ehci/usb-kbd + QMP (a -> key=0x04)
# -smp 2 (Rol: 0 ebeveyn, 1 cocuk1 exit42, 2 cocuk2 exit43, 3 orphan/signal exit44):
#   tasks=4 switches=65 zombies=0 zcreated=3 reaped=3 blocks=1
#   reparents=1 orphan_reaps=1 sigs=1 sleeps=61 wakes=60
#   35× [PASS], K[64] ALL TESTS PASS (halt), CLIENT_GOT b'WORLD'
# -smp 4:
#   tasks=12 switches=195 zombies=0 zcreated=9 reaped=9 blocks=3
#   reparents=3 orphan_reaps=3 sigs=3 sleeps=184 wakes=181
#   35× [PASS], K[64] ALL TESTS PASS (halt), CLIENT_GOT b'WORLD'
make check   # tum host testleri PASS
```

---

## 2026-12-20 — 64-bit fiziksel doğrulama VM'i ve yazılım denetleyici taklidi

### Fiziksel doğrulama imajı (USB)
```bash
cd /home/mitsune/github-projects/charOS
sudo umount /dev/sda1 2>/dev/null || true
sudo dd if=build/charos64-usb-phys.img of=/dev/sda bs=4M conv=fsync status=progress
sync
# yeniden başlat -> F12 -> "UEFI: TransMemory / USB Storage"
```

### VM ile aynı testi donanım olmadan çalıştırma (önerilen yöntem)
```bash
./scripts/build_and_vm64.sh --usb     # derle + USB imajı + VM'de çalıştır (fiziksel doğrulama modu)
./scripts/vm_charos64_phys.sh --usb   # hazır imajı VM'de çalıştır
./scripts/vm_charos64_phys.sh --full  # tam 64-bit regresyon (ATA diski + USB bellek ile)
```
VM parametreleri: OVMF (Secure Boot kapalı), `qemu-xhci` + `usb-storage`, 8 vCPU / 4GB (`--usb` modu, q35), ATA test diski `build/vm64-hd.img` ("BLK\n" imzası, otomatik üretilir). Seri çıktı: `build/vm64-serial.log`.

Beklenen çıktı (fiziksel doğrulama modu):
```
[HW] xHCI mock (Intel event modeli) [PASS] vid=0x0930 pid=0x6544
[HW] xHCI mock (QEMU event modeli) [PASS]
[HW] xHCI mock (stall hata yolu) [PASS]
[HW] xHCI mock (timeout yolu) [PASS]
[HW] xHCI PCI/MMIO/reset/port/slot/address/descriptor [PASS] ...
[HW] xHCI mass-storage setup [PASS] ...
[HW] xHCI storage BOT/SCSI IO [PASS] ...
K[64] PHYSICAL VALIDATION PASS (halt)
```

### Yazılım denetleyici taklidi (31AR)
Çekirdek, MMIO okuma/yazma ve event-poll kancaları üzerinden çalışan bir **sahte xHCI denetleyicisi** içerir. Intel'in ürettiği "Data Stage kısa paket olayı + Status Stage olayı" sırasını, Stall ve timeout yollarını taklit eder; böylece sürücü hataları donanım olmadan yakalanır. Denetleyici kodunu devre dışı bırakmak için `K64L_CFLAGS`'a `-DK64_XHCI_MOCK=0` eklenebilir (A/B karşılaştırması).

### 31AS-31AV: NVMe, VFS/POSIX, TCP/socket, libc/pthread dogrulamasi
```bash
# Tam 64-bit regresyon (ATA + USB + xHCI): 33 PASS / 0 FAIL
rm -f build/vm64-hd.img; printf 'BLK\n' > build/vm64-hd.img; truncate -s 32M build/vm64-hd.img
./scripts/vm_charos64_phys.sh --full
# NVMe (ATA yok, yalniz NVMe disk): 25 PASS / 0 FAIL
rm -f build/vm64-nvme.img; printf 'BLK\n' > build/vm64-nvme.img; truncate -s 32M build/vm64-nvme.img
./scripts/vm_charos64_phys.sh --nvme
# Gercek ag TCP (hostfwd 18082, host sunucu 18081): NET64: PASS
python3 scripts/net64_harness.py
# Fiziksel dogrulama modu + USB imaji: PHYSICAL VALIDATION PASS
./scripts/build_and_vm64.sh --usb
make check && make check64
```
Yeni log satirlari: `syscall table 84/84 [PASS]`, `NVMe admin/identify/io/read+write [PASS]` (sn=charOS64, sectors=65536), `VFS/POSIX open/read/write/seek/stat/readdir/pipe/dup/proc/dev [PASS]`, `net TCP loopback multi-conn/OOO/SACK [PASS]`, `userlib64 C API + fs/blk/net syscall wrappers [PASS]`, gercek ag `net TCP 3-way+data [PASS]` ve `net TCP listen/accept+cwnd [PASS]`.

### 32AQ-32AR: EHCI + scheduler sinyal/fork/exec + seccomp DR dogrulamasi
```bash
# EHCI coklu qTD + hotplug (QMP) + scheduler sinyal/fork/exec: EHCI64: PASS
python3 scripts/ehci64_harness.py
# 32-bit seccomp PEEKUSER/DR breakpoint (BIOS QEMU)
make test-seccomp          # 210 pass / 0 fail
grub-mkrescue -d $GROOT/usr/lib/grub/i386-pc -o build/charos-bios.iso build/iso
# serial: [3F+++++] seccomp ptrace peekuser/drbreak [PASS]
```
Beklenen loglar: `USB EHCI isochronous iTD descriptor + 8 uframe [PASS]`, `USB EHCI hub/TT split QH encoding [PASS]`, `USB EHCI hotplug remove+add [PASS] events=2`, `SMP task table + AP preemptive ring3 scheduler [PASS] tasks=4 ... zcreated=5 reaped=5 ... sigs=3`.

### 1.4c + 3D+++++: xattr/default ACL/inheritance + MLS range/TE/AppArmor
```bash
make test-vfscore      # 118 pass / 0 fail
make test-diskfsvfs    # 78 pass / 0 fail (xattr + default ACL remount)
make test-lsm          # 133 pass / 0 fail (MLS range + TE + complain)
make check             # exit 0
# BIOS QEMU:
#   [1.4c] VFS xattr/default ACL/inheritance [PASS]
#   [3D+++++] MLS range/TE/AppArmor [PASS]
```
Syscall'lar: `228 VXATTR_SET`, `229 VXATTR_GET`, `230 VXATTR_LIST`, `231 VXATTR_REMOVE`, `232 VACL_DEF_SET`, `233 VACL_DEF_GET`, `234 LSM_MLS_RANGE_PATH`, `235 LSM_MLS_RANGE_SET`, `236 LSM_MLS_RANGE_GET`, `237 LSM_TE_RULE`, `238 LSM_PATH_TYPE`, `239 LSM_PROFILE_MODE`.

### M1A (1. aşama): 64-bit çok sayfalı kullanıcı VM + GUI görev yükleyici
```bash
make check             # exit 0 (tüm host testleri)
make check64           # OK (229 C + boot64.s + aptramp64.s + elf64.c + elf64load.c + cleanup64.c)
make build/charos64-uefi.iso
VM_TIMEOUT=120 ./scripts/vm_charos64_phys.sh --full
# Beklenen yeni satirlar:
#   [K64] paging64 multi-PT user map [PASS]
#   [K64] GUI blob spawn/multi-page CR3 [PASS]
# Tam regresyon: 35 PASS / 0 FAIL, K[64] ALL TESTS PASS (halt)
```
Not: `--iso` modunda ATA diski olmadığı için `fs64`/VFS/ring3 kullanıcı testleri doğal olarak FAIL verir; tam doğrulama `--full` (ATA + USB imajı) ile yapılır.

### M1B (2. aşama): gfx64 arka tampon + DISPLAY syscall'ları
```bash
make check             # exit 0
make check64           # OK (229 C)
make build/charos64-uefi.iso
VM_TIMEOUT=150 ./scripts/vm_charos64_phys.sh --full
# Beklenen yeni satirlar:
#   [K64] gfx64 backbuffer 1280x800 pages=1000 [PASS]
#   [K64] syscall table 87/87 [PASS]
#   [K64] gfx64 display info/map/flush [PASS]
# Tam regresyon: 37 PASS / 0 FAIL, K[64] ALL TESTS PASS (halt)
```
Syscall'lar: `84 DISPLAY_INFO`, `85 DISPLAY_MAP`, `86 DISPLAY_FLUSH` (`x, y, (w<<32)|h`).

### M1C (3. aşama): shm64 paylaşımlı yüzeyler
```bash
make check             # exit 0
make check64           # OK (229 C)
make build/charos64-uefi.iso
VM_TIMEOUT=150 ./scripts/vm_charos64_phys.sh --full
# Beklenen yeni satirlar:
#   [K64] syscall table 92/92 [PASS]
#   [K64] shm64 shared surface create/map/unmap/destroy [PASS]
# Tam regresyon: 38 PASS / 0 FAIL, K[64] ALL TESTS PASS (halt)
```
Syscall'lar: `87 SHM_CREATE`, `88 SHM_MAP`, `89 SHM_UNMAP`, `90 SHM_INFO`, `91 SHM_DESTROY`.

### M1D (4. aşama): input64 girdi kuyruğu + PS/2 + USB HID poll
```bash
make check             # exit 0
make check64           # OK (229 C)
make build/charos64-uefi.iso
VM_TIMEOUT=160 ./scripts/vm_charos64_phys.sh --full
# Beklenen yeni satirlar:
#   [K64] syscall table 93/93 [PASS]
#   [K64] input64 init ps2 mouse=1 keyboard=1
#   [K64] input64 queue/ps2/hid/input_read [PASS]
# Tam regresyon: 39 PASS / 0 FAIL, K[64] ALL TESTS PASS (halt)
```
Syscall: `92 INPUT_READ` (nonblocking; 16B `struct u_input_event` dizisi).

### M1E (5. aşama): ipcchan64 mesaj kanalı
```bash
make check             # exit 0
make check64           # OK (229 C)
make build/charos64-uefi.iso
VM_TIMEOUT=160 ./scripts/vm_charos64_phys.sh --full
# Beklenen yeni satirlar:
#   [K64] syscall table 98/98 [PASS]
#   [K64] ipc64 listen/connect/send/recv/close [PASS]
# Tam regresyon: 40 PASS / 0 FAIL, K[64] ALL TESTS PASS (halt)
```
Syscall'lar: `93 IPC_LISTEN`, `94 IPC_CONNECT`, `95 IPC_SEND`, `96 IPC_RECV`, `97 IPC_CLOSE` (64B mesaj; `source` offset 56).

### M2A (6. aşama): wl64 protokolü + wm_core host testi
```bash
make test-wlcomp64     # 52 PASS / 0 FAIL
make check             # exit 0 (tüm host testleri)
make check64           # OK (229 C)
```
Dosyalar: `include/user64/wl64.h`, `user/gui/wl64_proto.c`, `user/gui/libwl64.c`, `user/gui/wm_core.c/.h`, `tests/host/test_wlcomp64.c`.

### M2B/M2C (7. aşama): ring-3 compositor + istemci + boot testi
```bash
make build/gui64/wlcomp64.blob build/gui64/wldemo64.blob
make build/charos64-uefi.iso
VM_TIMEOUT=200 ./scripts/vm_charos64_phys.sh --full
# Beklenen yeni satirlar:
#   [WL64] compositor ready
#   [WL64] demo client up
#   [WL64] comp window mapped
#   [K64] user-space wl compositor window/drag/focus/close [PASS]
# Tam regresyon: 41 PASS / 0 FAIL, K[64] ALL TESTS PASS (halt)
make check             # exit 0 (test-wlcomp64 52 PASS dahil)
make check64           # OK (229 C)
```
GUI blob'ları: `build/gui64/wlcomp64.blob` (9365B), `build/gui64/wldemo64.blob` (5840B); `scripts/mkblob64.py` ile ELF64'ten üretilir.

### M3 (8. aşama): panel/taskbar + tiling/workspace + resize/configure + QMP görsel doğrulama
```bash
make test-wlcomp64     # 66 PASS / 0 FAIL
make check             # exit 0
make check64           # OK (229 C)
make build/charos64-uefi.iso
VM_TIMEOUT=220 ./scripts/vm_charos64_phys.sh --full
# Beklenen:
#   [K64] user-space wl compositor window/drag/focus/tiling/workspace/resize/close [PASS]
#   Tam regresyon: 41 PASS / 0 FAIL, K[64] ALL TESTS PASS (halt)
python3 scripts/gui64_harness.py
# Beklenen: PASS masaustu bg / A istemci / A resize alani / A odak baslik / panel bg / panel ws1 aktif
#           SONUC: GUI64 QMP SCREENSHOT PASS (build/gui64-screenshot.ppm)
```
Kısayollar: `Alt+T` tiling, `Alt+1..4` çalışma alanı, `Alt+Q` kapat, `Alt+Tab` odak döngüsü.

### M3 takip (8b. aşama): etkileşimli `\boot\gui.mode` + gelişmiş tiling + gerçek PS/2 QMP testi
```bash
make test-wlcomp64     # 80 PASS / 0 FAIL
make check             # exit 0
make check64           # OK (229 C)
make build/charos64-uefi.iso build/charos64-gui.iso
VM_TIMEOUT=240 ./scripts/vm_charos64_phys.sh --full
# Beklenen: 41 PASS / 0 FAIL, [K64] user-space wl compositor ... [PASS]
python3 scripts/gui64_harness.py       # GUI64 QMP SCREENSHOT PASS
python3 scripts/gui64_interactive.py   # 58 kontrol, GUI64 INTERACTIVE PASS
# Masaustunde etkilesimli pencere (PS/2 klavye/fare; kapatmak icin QEMU penceresini kapat):
make run-uefi64-gui QEMU64_DISPLAY=gtk \
  OVMF64_CODE=/home/mitsune/lfs-distro/build/iso-tools/root/usr/share/OVMF/OVMF_CODE_4M.fd \
  OVMF64_VARS=/home/mitsune/lfs-distro/build/iso-tools/root/usr/share/OVMF/OVMF_VARS_4M.fd
```
Kısayollar: `Alt+T` tiling, `Alt+O` düzen (master/dwindle/accordion), `Alt+M` master swap, `Alt+1..4` çalışma alanı, `Alt+Q` kapat, `Alt+Tab` odak döngüsü, `Alt+H/J/K/L` (floating) taşı, `Alt+Shift+H/J/K/L` boyutlandır (tiling'de H/L sıra değiştir).

### M3 takip 2 (8c. aşama): animasyon + fullscreen/snap + başlatıcı/terminal + USB HID fare + USB GUI boot
```bash
make test-wlcomp64     # 89 PASS / 0 FAIL
make check             # exit 0
make check64           # OK (229 C)
make build/charos64-uefi.iso build/charos64-gui.iso
VM_TIMEOUT=260 ./scripts/vm_charos64_phys.sh --full
# Beklenen: 41 PASS / 0 FAIL; syscall table 112/112; input64 ... [PASS]
python3 scripts/gui64_harness.py                 # GUI64 QMP SCREENSHOT PASS
python3 scripts/gui64_interactive.py             # 105 kontrol, GUI64 INTERACTIVE PASS (PS/2)
python3 scripts/gui64_interactive.py --usb-mouse # 105 kontrol, GUI64 INTERACTIVE PASS (USB HID fare)
./scripts/build_and_vm64.sh --gui                # build/charos64-usb-gui.img + GUI64 USB BOOT PASS
make run-usb-gui                                 # ayni USB GUI imaj + QMP USB boot dogrulamasi
```
Kısayollar: `Alt+T` tiling, `Alt+O` düzen, `Alt+M` master swap, `Alt+F` fullscreen, `Alt+S` snap (sol/sağ/max/geri), `Alt+Space` başlatıcı menüsü (`1` TERMINAL, `2` DEMO, `Esc` kapat), `Alt+1..4` çalışma alanı, `Alt+Q` kapat, `Alt+Tab` odak, `Alt+H/J/K/L` taşı, `Alt+Shift+H/J/K/L` boyutlandır.
Fiziksel USB imajı: `build/charos64-usb-gui.img` (GUI) veya `build/charos64-usb-phys.img` (hwtest). USB'ye yazma ve gerçek donanım boot'u kullanıcı tarafından yapılmalıdır (ör. `sudo dd if=build/charos64-usb-gui.img of=/dev/sdX bs=4M conv=fsync status=progress`; doğru aygıtı seçin).

### i3 4.25-charOS masaüstü (özel wlcomp64 iptal)
```bash
make test-i3core       # i3_core agac/duzen + marks/scratchpad/swap + floating + sanal coklu cikis (85 PASS)
make test-i3config     # i3 config (AST regex criteria/include/renk/font/exec/output) + i3-msg ayristirici (99 PASS)
make test-wlcomp64     # wl64 protokol (parcali IPC + subscribe/event) + eski wm_core (94 PASS)
make test-wshparse     # wsh64 kabuk lexer/parser: tirnak/kacis/boru/yonlendirme/zincir/$VAR/glob + $(...)/backtick/$(( ))/${...}/subshell/** (91 PASS)
make check             # exit 0 (61 host testi)
make check64           # OK (229 C)
make build/charos64-gui.iso build/charos64-uefi.iso
VM_TIMEOUT=260 ./scripts/vm_charos64_phys.sh --full
# Beklenen: 45 PASS / 0 FAIL; [K64] i3 4.25-charOS compositor ... [PASS]; tmpfs persistent mirror / box fs / /bin alias table / disk ELF malformed/overflow rejection [PASS]
python3 scripts/vbox_i3_test.py        # VirtualBox UEFI + klavye + PNG dogrulama (85 kontrol)
#   ekran goruntuleri: build/vbox_i3/01_boot.png .. 29c_altgr_at.png
python3 scripts/i3_qmp_test.py         # QEMU/QMP fare drag/resize/click + Super+sol swap + Super+sag resize (34 kontrol)
python3 scripts/i3_advanced_qmp_test.py # PTY/harici surec/is kontrolu + shell/coreutils/$(...)/subshell/**/bin/wbox64 + tam termios + tray + coklu sanal cikis (28 kontrol)
python3 scripts/i3_x11_qmp_test.py     # Faz 1: X11 wire sunucusu + i3comp X11 map/PutImage/KeyPress (12 kontrol)
python3 scripts/gui_fluency_qmp_test.py  # Faz 2: wbench64 + [PERF] 60Hz akicilik olcumu (5 kontrol)
python3 scripts/gpu_1080p_qmp_test.py    # 1920x1080 GOP + GPU 2D/3D kompozit + 3D kup (11 kontrol)
python3 scripts/dyn64_qmp_test.py        # Faz 3: ABI + ldso64 + libc + TLS + kernel-thread pthread + genis libm + coreutils + uygulama matrisi + conformance + SDK (35 kontrol; 117 syscall)
python3 scripts/conform_qmp_test.py      # Faz 3.5-3.13: hedefte POSIX conformance + kernel-thread preemption + paylasimli fd/mmap + pthread_kill/sigaction/sa_mask/ic ice handler/SA_RESTART/SA_RESETHAND/RT sigqueue/sigpending/worker exit (wconformdyn, 92 kontrol)
python3 scripts/multicore_qmp_test.py    # Faz 3.9-4.13: 4 vCPU kernel-thread dagitimi + CPU'lar arasi kilitler + cross-CPU pthread_kill/worker _exit + VFS/multithread execve + seccomp TSYNC/NEW_LISTENER/user-notify ALLOW/RETVAL (8 kontrol)
python3 scripts/pkgpersist_qmp_test.py  # Faz 3.14: disk VFS uzerinde imzali .char kurulumu + reboot sonrasi kalicilik (5 kontrol)
python3 scripts/https_qmp_test.py       # Faz 4.1-4.38: TLS1.3 AES128/AES256-GCM/ChaCha20-Poly1305 + TLS1.2 ECDHE/RSA/ECDHE-ECDSA AES128/AES256-GCM/ChaCha20-Poly1305 + ECDSA-P256/P-384/P-521/Ed25519/Ed448 + RSA-SHA256/384/512 + ECDSA-P256-SHA256/384/512 + ECDSA-P384-SHA384/512 + ECDSA-P521-SHA512 + Ed25519/Ed448 CA + TLS1.3 RSA-PSS-SHA256/384/512 CV + X.509 RSA-PSS SHA256/384/512 + CRL+delta revocation (--crl/--crl-delta) + CDP otomatik HTTP CRL + TLS1.3/TLS1.2 OCSP stapling + TLS1.3 KeyUpdate + tam zincir + tarih/SAN/BC/KU/pathLen + EKU serverAuth + nameConstraints IP/DNS + SNI/ALPN + chunked + HTTP/2 HPACK Huffman/dinamik tablo/flow-control/push-mux GET+POST + cookie jar + --max-time poll + gzip (92 kontrol)
python3 scripts/flatpak_qmp_test.py     # Faz 4.3-4.15: OSTree + gercek GVariant commit/commitmeta + RSA-2048/Ed25519 trusted-key imzali/uzak Flatpak + imzali OSTree ref + seccomp/sandbox + mount namespace + namespace/capability + userns UID/GID map + X11 + bwrap + portal + reboot (55 kontrol)
python3 scripts/sdk64.py verify --package build/sdk/wsdkhello-1.0.char  # SDK .char paket dogrulama
make test-x11proto                    # X11 protokol cekirdegi host testi (94 kontrol)
python3 scripts/multihid_qmp_test.py   # ayni xHCI ve EHCI denetleyicisinde klavye+fare (8 kontrol)
python3 scripts/i3_config_qmp_test.py  # ozel 9841B config + include + renk/font/startup exec + disk ELF + harici status sureci (17 kontrol)
./scripts/build_and_vm64.sh --gui      # USB imaji + i3 USB boot dogrulamasi
make vbox-i3-test                      # kisa yol: VirtualBox testi
make qmp-i3-test                       # kisa yol: QMP testi
```
Not: VirtualBox (VT-x) ile QEMU/KVM aynı anda çalıştırılamaz; testleri sırayla çalıştırın. VirtualBox headless'ta fare enjeksiyonu yoktur; fare testi QMP ile yapılır. i3 kaynağını yeniden aktarmak için `scripts/import_i3.sh`.

**i3 config:** Varsayılan `user/gui/i3.conf` ve `user/gui/i3.d/10-charos.conf` GUI ISO/USB imajında `/boot/i3.conf` + `/boot/i3.d/` olarak paketlenir; `/boot/apps/` altına `wlpad64`, `wsh64`, `wecho64`, `wcat64`, `wls64`, `wsleep64`, `wps64`, `wkill64`, `wgrep64`, `wwc64`, `wbox64` ELF64 dosyaları girer. `loader64` bunları 1MB'a kadar (en çok 96 girdi) tek TLV paketine alır; çekirdek `/etc/i3/config`, `/etc/i3/conf.d/*` ve `/boot/apps/*` sanal dosyaları olarak sunar; `i3comp64` başlangıçta ve `i3-msg reload/restart` sırasında okur (dosya yoksa gömülü varsayılan). Desteklenen: `set $var`, `bindsym`, `mode`, `bar { position/font/status_command/colors }`, `gaps`, `workspace_layout`, `virtual_outputs 1..4`, `include`, `for_window` + criteria (AST regex: `^ $ . * + ? [] [^] | \d \w \s`, alt gruplama, `\1..\9` geri referans, lookahead/lookbehind, `{m,n}`), `assign`, `mark/unmark`, `scratchpad`, `client.*` renkleri, `font` (14+ → 2x bitmap), `keyboard_layout tr|us`, başlangıç `exec`; `i3-msg create_output <ad>`, `focus output <ad>`, `move workspace to output <ad>`. `status_command` harici ring3 süreç (`wsh64 -c ...`) olarak PTY üzerinden çalışır; tray için charOS yerel protokolü (`wltray64`) vardır. Terminalde `cat /etc/i3/config`, `ls /etc/i3/conf.d`, `ls /`, `cat /etc/motd` çalışır. Özel config testi `scripts/i3_config_qmp_test.py` 9841B config + 2 include + renk/font/startup exec + disk ELF (`wlpad64`) + harici status sürecini doğrular; `wls64/wgrep64/wwc64` gibi `/boot/apps` ELF araçları ve 1MB paket ileri QMP testiyle doğrulanır.

**i3-msg IPC / JSON / event:** `wlterm64` içinde `i3-msg <komut>`, ayrı süreç `i3msg64` (`Super+m`) ve `i3event64` (`Super+Shift+m`) compositor'a bağlanır. `WL_OP_I3_MSG` komutu 32B parçalarla 2047 bayta kadar taşır; yanıt 32B parçalı `WL_EV_I3_REPLY`'dir. `WL_OP_I3_SUBSCRIBE`/`WL_EV_I3_EVENT` ile workspace/window/mode/binding/output/shutdown olayları alınır; `i3-msg subscribe workspace window` terminalde olayları yazdırır. Örnekler: `i3-msg get_version`, `i3-msg -t get_tree`, `i3-msg -t get_marks`, `i3-msg workspace 2`, `i3-msg split v`, `i3-msg layout tabbed`, `i3-msg floating toggle`, `i3-msg move container to workspace 3`, `i3-msg resize grow width 8 px`, `i3-msg focus left`, `i3-msg mark alpha`, `i3-msg scratchpad show`, `i3-msg kill`, `i3-msg reload`, `i3-msg exec wldemo64 --title ChunkedDemo`, `i3-msg exec echo merhaba`.

Kısayollar (varsayılan config): `Super+Return` terminal, `Super+d` launcher, `Super+m` i3msg64, `Super+Shift+m` i3event64, `Super+minus` scratchpad show, `Super+Shift+minus` move scratchpad, `Super+Shift+q` kapat, `Super+f` fullscreen, `Super+Shift+space` floating, `Super+space` focus mode, `Super+h/v` split, `Super+e` layout toggle, `Super+s/w` stacked/tabbed, `Super+r` resize modu, `Super+j/k/l/;` veya oklar odak, `Super+Shift+...` taşıma, `Super+1..9,0` çalışma alanı, `Super+Shift+1..9,0` alana taşı. `Super` basılıyken sol fare ile tiling pencere başka pencereye sürüklenirse yer değiştirir (swap); sağ fare ile sürüklenirse tiling resize yapar.

**Terminal / VFS / dil / disk ELF / PTY / çoklu çıkış:** Etkileşimli modda FS yoksa sanal VFS kökü (`etc`, `proc`, `dev`, `boot`, `bin`, `tmp`; `/etc/motd`, `/boot/i3.conf`, `/boot/apps`) çalışır; `/tmp` 64 düğüm (dosya/dizin) × 16KB hiyerarşik RAM tmpfs'tir, charOS FS bağlıyken `/tmp` ağacı özyinelemeli yansıtılır ve boot'ta FS `/tmp` dizininden geri yüklenir (FS yoksa RAM-only); `/tmp` içi rename dosya/dizin ağacını taşır ve FS aynasını eski/yeni adla tutarlı tutar, alt dizinlerde `mkdir/rmdir/rm -r/cp -r` çalışır; 15+ karakterli bileşenler her seviyede `@<8hex>` eşlemesiyle kalıcıdır (dosya `CTMP1`, dizin `.ctmpname` işareti); mevcut charOS ATA FS varsa `k64_fs_mount_existing` ile biçimlendirilmeden bağlanır. `wlterm64` komutları: `help/echo/clear/ls/cat/pwd/uname/pid/ticks/demo/term/i3-msg/exec/sh/run/fg/bg/jobs/kill/history`; `|` pipe, Up/Down geçmiş, Tab komut/dosya tamamlama. `sh`/`run` (komutsuz) etkileşimli PTY oturumunda `wsh64` başlatır; `sh <cmd>`/`run <cmd>` `wsh64 -c` çalıştırır. `wsh64` kabuk sözdizimi: tırnak/kaçış, `|`, `>`, `>>`, `<`, `;`, `&&`, `||`, `&`, `$NAME`/`$?`, komut ikamesi `$(...)` ve backtick `` `...` `` (iç içe/tırnaklı, 128B çıktı, tırnaksızda `IFS` değişkenine göre alan bölme (boş IFS bölmez; boşluk trim/kollaps; boşluk-dışı ayırıcılar boş alan üretebilir), ikame çıktısından glob yok; literal 0x01/0x02/0x03 kaçışlı), aritmetik `$(( ))` (`+ - * / %`, parantez, değişken, `$?`), parametre genişletme `${...}` (`#`, `:-`, `-`, `:=`, `:+`, `+`, `:?`), subshell `( ... )` (izole cwd/env/boru/redir; subshell sonrası fazla kelime/ikinci subshell parse hatası), `**` özyinelemeli glob (derinlik 8/sonuç 32), `*`/`?` segment glob (glob maskesi yalnız kaynak karakterlerini kapsar; ikame/`$NAME` çıktısındaki `*`/`?` literal), `export`/`NAME=value`; builtin'ler `echo/printf/clock/date/i3status/cat/ls/pwd/uname/pid/sleep/ext/run/export/cd/true/false/help/exit` ve iş kontrolü `jobs/wait/fg/bg/kill`. Harici komutlar önce gömülü blob, sonra `/bin` sanal alias tablosu ve `/boot/apps` ELF64 olarak çözülür; varsayılan `PATH=/bin`. `/bin` alias tablosu `/boot/apps` ELF'lerine yönlendirir (`ls/cat/echo/box/wbox64` vb.) ve FS dosyasını gölgeler. `/boot/apps` ELF64 araçları: `wlpad64`, `wsh64`, `wecho64`, `wcat64`, `wls64`, `wsleep64`, `wps64`, `wkill64`, `wgrep64`, `wwc64`, `wbox64`; `wbox64` çok çağrılı applet'leri `mkdir/rmdir/rm/touch/head/tail/cp/mv/find/pwd/uname/basename/dirname/true/false` (applet seçimi `argv[0]` basename'i veya `wbox64 <applet>`/`box <applet>`; `/tmp` hiyerarşik dizinleri + charOS FS yolları; `mkdir -p`, `rm -r/-f/-i`, `cp -r/-R/-i/-f/-p/-a/-n/-u` çoklu kaynak, `mv -i/-f` çoklu kaynak, `head/tail -n/-c/-q/-v/-f/--follow` çoklu dosya başlıkları, `find -name/-regex/-type/-maxdepth/-print/-print0/-delete/-exec/-L` çoklu kök, başlangıç yolunu bir kez yazar ve derinlik sınırında uyarı verir; `mv` iki `/tmp` yolu arasında RAM/FS aynasını günceller; `cp -u` gerçek mtime karşılaştırması yapar, `cp -p/-a` mod+mtime korur, `cp -l/-s` sabit/sembolik bağ oluşturur, `ln -s/-f` ve `readlink` applet'leri vardır, `SYS_UTIME` 105, `SYS_SYMLINK/LINK/READLINK` 106-108; FS mtime'ı LBA3'te kalıcıdır; FS dinamik çok sektörlü veri alanı 16KB `/tmp` dosyalarını yansıtır; FS'te doğrudan sabit bağ hedefi silinince terfi eder; `cp -b`/`--preserve`, `find -printf/-fprint/-print/-exec ... +`, `head/tail -z/+N/-N/-s` desteklenir; `SYS_LSTAT` 109, `SYS_OPENAT` 110, `SYS_FSTATAT` 111, `AT_SYMLINK_NOFOLLOW`). `posix_openpt/grantpt/unlockpt/ptsname/TIOCGPTPEER`, 64B `termios_min` ABI + `TCGETS/TCSETS/TCSETSW/TCSETSF/TCFLSH`, `ICANON/ECHO/ECHOE/ECHOK/ECHOCTL/ECHOPRT/ECHOKE/ISIG/NOFLSH/FLUSHO/PENDIN/VLNEXT/VREPRINT/IXON/IXOFF/IXANY/TOSTOP/OPOST/ONLCR/OCRNL/OFILL/OFDEL` line discipline (`ECHOPRT` VERASE/WERASE/VKILL ters `\c` hardcopy, `ECHOKE`/`ECHO` yankı kuralları; `OFILL`/`OFDEL` NUL veya DEL dolgu baytı; ECHO açıkken ECHOE olmadan silinen karakter tekrarlanmaz; `wlterm64` etkileşimli PTY'si ECHOE/ECHOK açar), Ctrl-D EOF, Ctrl-S/Q, `VMIN`/`VTIME` (VMIN>0,VTIME>0 interbyte zamanlayıcılı), bloklayan PTY yazımı, `SIGTTIN/SIGTTOU` ve `waitpid(WNOHANG|WUNTRACED|WCONTINUED)` desteklenir. `scripts/i3_advanced_qmp_test.py` shell boru/yönlendirme/`$VAR`/glob/zincir, `/boot/apps` ELF coreutils, etkileşimli iş kontrolü (jobs/fg/bg/kill/Ctrl-Z/Ctrl-C), SIGTTIN/SIGTTOU, Ctrl-D/IXON ve WCONTINUED akışlarını `wshtest64`/`wjobtest64` ile doğrular; `wshtest64` ayrıca `[SHELL5]` (komut ikamesi/backtick/`IFS` alan bölme/`$(( ))`/${...}/subshell/`**` glob/glob maskesi/`/bin/wbox64` alias/bin/PATH/harici cwd) ve `[SHELL6]` (`wbox64` applet'leri, `/tmp` alt dizin/mkdir -p/cp -r/-p/-a/-n/-u/rm -r/-i, mv zinciri/-i/-f, find -name/-regex/-type/-maxdepth/-print0/-delete/-exec/-L/çoklu kök) kontrol gruplarını, `wjobtest64` `[TERM]` (termios varsayılanları/girdi/çıktı/ONLRET/TCSETSF/TCFLSH/canonical düzenleme/ECHOE'siz silme yankısı/echoctl/VEOF/ISIG kapalı/IXOFF/VMIN/VTIME/VMIN>0+VTIME>0/bloklayan yazma) ve noninteractive `-c` PTY redir/boru, durdurulup devam ettirilen bloklu okuyucu ve kısmi satır Ctrl-D akışlarını kapsar. Kernel self-testleri `[K64] tmpfs persistent mirror [PASS]`, `[K64] box fs mkdir/list/rmdir [PASS]` ve `[K64] /bin alias table [PASS]` eklenmiştir. Disk ELF güvenlik testi malformed/overflow `p_vaddr+p_memsz` ve geçersiz `entry` durumlarının reddini doğrular. Türkçe Q + AltGr: `i3-msg keyboard_layout tr`, `AltGr+Q=@`; glifler 0x80..0x8B. Disk ELF64: `exec wlpad64 --title DiskApp` (`/boot/apps/wlpad64`, `k64_spawn_gui_task_elf`). i3bar `status_command echo "<span foreground='#ff0000'>charOS</span>"` harici `wsh64` sürecinin stdout'undan gelir ve markup çizilir. Tray: `i3-msg exec wltray64` i3bar'da ikon kaydeder, tıklama `[TRAY] click` olarak istemciye döner. Çoklu çıkış: `i3-msg create_output charOS-1`, `focus output`, `move workspace to output` sanal ekranı yan yana böler; `get_outputs` tüm çıkışları döndürür. Kalan sınırlar için `docs/KNOWN_ISSUES.md` 2026-12-21 kabuk/termios bölümüne bakın.

**Derleme/paketleme notları (2026-12-21):** `Makefile` içinde `-MMD -MP` 32-bit `CFLAGS`, 64-bit çekirdek (`K64L_CFLAGS`), lib64/GUI (`ULIB64_CFLAGS`/`GUI_CFLAGS`) ve UEFI64 (`UEFI64_CFLAGS`) bayraklarında etkindir; üretilen `.d` dosyaları include edilir (`.h` değişince ilgili 32-bit ve 64-bit `.o` nesneleri yeniden derlenir; GUI ayrıca `$(GUI_DIR)/*.h` wildcard'ını açık ön koşul olarak listeler). GUI nesneleri `$(GUI_BUILD)/%.o` kuralıyla, 64-bit çekirdek `$(K64L_C_OBJS)` kuralıyla, UEFI64 `loader64.o` kuralıyla derlenir; her biri `.d` üretir. `.DELETE_ON_ERROR` başarısız tarif hedeflerini bırakmaz; UEFI/BIOS `efiboot` imaj tarifleri `set -e` ile çalışır (kısmi/stale imaj oluşmaz). `GUI_BOOT_APPS` listesine `wbox64` eklendi ve `/boot/apps/wbox64` olarak FAT efiboot imajına yazılır; `/boot` TLV paketi 256KB sınırı korunur. `make check` 61 host testini (aralarında `test-wshparse` 91 PASS) ve `check64` (229 C) çalıştırır.
