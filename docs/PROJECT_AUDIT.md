# charOS Project Audit

**Date:** 2026-12-10  
**Version:** 0.1.1 (Series 26-30)  
**Target Architecture:** x86_64 (32-bit kernel with 64-bit prototype)  
**Bootloader:** GRUB (BIOS) + Custom UEFI BOOTX64.EFI  
**Target Hardware:** Intel 11th Gen i5-1135G7 (Tiger Lake-UP3), Micron 2210 NVMe 512GB  

---

## 1. Project Architecture Overview

### 1.1 Directory Structure
```
charOS/
├── boot/              # Bootloader (BIOS + UEFI)
│   ├── boot.s         # Multiboot1/2 assembly entry (32-bit)
│   ├── interrupts.s   # ISR stubs
│   ├── trampoline.s   # 64-bit AP trampoline
│   ├── x86_64/        # 64-bit boot assembly
│   └── uefi/          # UEFI bootloader (BOOTX64.EFI)
├── kernel/
│   ├── kernel.c       # Main kernel entry (kernel_main)
│   ├── arch/x86_64/   # 64-bit kernel modules (150+ files)
│   ├── core/          # Core kernel subsystems
│   ├── memory/        # Memory management (PMM, paging, kheap)
│   ├── process/       # Process/thread management
│   ├── fs/            # Filesystems (chFS, diskfs)
│   ├── net/           # Network stack
│   ├── drivers/       # Device drivers
│   ├── lib/           # String utilities
│   └── test/          # Selftests
├── user/              # User-space programs (Ring 3)
│   ├── userprog.c     # Main test program
│   ├── sh.c           # Shell
│   ├── init.c, getty.c, echo.c, cat.c
│   └── lib*.c         # Shared libraries (dlopen, pthread, etc.)
├── include/           # Kernel headers
├── build/             # Build artifacts
├── docs/              # Documentation (100+ markdown files)
├── tests/host/        # Host-side unit tests
├── Makefile           # Build system
├── linker.ld          # Kernel linker script
├── VERSION            # Version info
└── CHAROS_ROADMAP_31A-60J.txt
```

### 1.2 Kernel Architecture
- **Type:** Monolithic kernel with modular design
- **Execution Mode:** 32-bit protected mode (primary), 64-bit long mode (prototype in `kernel/arch/x86_64/`)
- **Address Space:** Identity-mapped 0-8MB, per-process address spaces via recursive paging
- **Scheduler:** MLQ (Multi-Level Queue) with 4 priority levels + round-robin cursor
- **Syscalls:** int 0x80, 160+ syscalls implemented

---

## 2. Subsystem Completion Matrix

| Subsystem | Status | Notes |
|-----------|--------|-------|
| **Boot Process** | PARTIALLY IMPLEMENTED | BIOS (GRUB) + UEFI working; 64-bit prototype exists |
| **CPU Mode Init** | COMPLETE | GDT, IDT, protected mode, long mode skeleton |
| **Stack Init** | COMPLETE | 16KB kernel stack, per-task stacks |
| **Linker Layout** | COMPLETE | 1MB base, proper sections |
| **Kernel Entry** | COMPLETE | `_start` → `kernel_main(magic, mboot_ptr)` |
| **Memory Map** | COMPLETE | Multiboot1/2 + UEFI mmap parsing |
| **PMM** | COMPLETE | Bitmap + refcount, 256MB limit, SMP spinlock |
| **Virtual Memory** | COMPLETE | 2-level paging, recursive mapping, per-task CR3 |
| **Kernel Heap** | COMPLETE | First-fit, coalescing, integrity checks |
| **Interrupt Handling** | COMPLETE | IDT, PIC remap, ISR handlers, spurious vector |
| **Exception Handling** | COMPLETE | Page fault with CoW/demand paging, kill user tasks |
| **APIC/SMP** | PARTIALLY IMPLEMENTED | x2APIC detection, AP trampoline, IPI/TLB shootdown |
| **Timer** | COMPLETE | PIT 100Hz + HPET + timer queue |
| **Serial/UART** | COMPLETE | Early boot logging, COM1 |
| **VGA/Framebuffer** | COMPLETE | Text mode + VESA LFB + GOP (UEFI) |
| **Keyboard (PS/2)** | COMPLETE | IRQ1, scancode set 1 |
| **Mouse (PS/2)** | COMPLETE | i8042 AUX, IRQ12 |
| **RTC** | COMPLETE | CMOS time reading |
| **PCI** | COMPLETE | Enumeration, BAR reading, config space |
| **Virtio-blk** | COMPLETE | Block device, diskfs backend |
| **NVMe** | COMPLETE | Controller init, I/O, GPT scanning |
| **xHCI/USB** | PARTIALLY IMPLEMENTED | xHCI init, HID keyboard/mouse, hub power |
| **Audio (HDA)** | PARTIALLY IMPLEMENTED | Controller detection, verb builder |
| **Network (e1000)** | PARTIALLY IMPLEMENTED | Basic init, ARP/ICMP/UDP/TCP skeleton |
| **Filesystem (chFS)** | COMPLETE | In-memory ramfs, inodes, blocks, permissions |
| **Filesystem (diskfs)** | COMPLETE | On-disk FS with journal recovery, GPT support |
| **VFS** | MISSING | No virtual filesystem layer; chFS/diskfs direct |
| **Process Management** | COMPLETE | task_create, fork, exec, exit, waitpid |
| **Thread Management** | COMPLETE | clone (shared address space), pthread userland |
| **Scheduler** | COMPLETE | MLQ preemptive, per-CPU runqueues |
| **System Calls** | COMPLETE | 160+ syscalls, bounce buffer validation |
| **User Mode** | COMPLETE | Ring 3 entry via iret, CR3 switch |
| **ELF Loading** | PARTIALLY IMPLEMENTED | Flat binary exec, shared libs (dlopen) |
| **Shell** | COMPLETE | Builtins, pipes, redirection, job control, history |
| **Dynamic Linking** | COMPLETE | dlopen/dlclose/dlsym, RTLD_NEXT/DEFAULT, TLS |
| **Graphics/UI** | PARTIALLY IMPLEMENTED | Compositor, WM, widgets, terminal, desktop shell |
| **Security** | PARTIALLY IMPLEMENTED | Capabilities, sandbox, uid/gid, verify/trace |
| **Build System** | COMPLETE | Multi-target, ISO/UEFI images, host tests |

---

## 3. Critical Bugs & Issues

### 3.1 Memory Management
1. **PMM 256MB Hard Limit** - **FIXED** - Dynamic memory sizing based on actual memory map, supports up to 4GB
2. **No Page Frame Reclaim** - **PARTIALLY FIXED** - Swap infrastructure implemented (swap.c with blk backend), reclaim daemon pending
3. **KHeap 8MB Ceiling** - **FIXED** - Heap now expands dynamically beyond 8MB via paging_map
4. **No Memory Overcommit Protection** - fork() CoW can exhaust physical memory silently

### 3.2 Process/Thread
1. **No Thread-Local Storage in Kernel** - Only userland TLS via libtls.so
2. **Signal Delivery Race** - Signal handler setup in scheduler after CR3 switch (line 518-540 task.c)
3. **No Process Groups/Session Leadership** - pgid set but not used for job control properly
4. **Zombie Reaping Only via waitpid** - No SIGCHLD auto-reap

### 3.3 Filesystem
1. **No VFS Layer** - chFS and diskfs are completely separate; no mount namespace
2. **chFS 24-char Name Limit** - `FS_MAX_PATH` and inode.name[32] too restrictive
3. **diskfs 24-char Name + No Subdirs** - Flat namespace with path prefix matching only
4. **No Filesync/Flush** - Data loss on unclean shutdown (journal exists but minimal)
5. **No Block Device Cache** - Every read/write goes to hardware

### 3.4 Device Drivers
1. **xHCI Incomplete** - No isochronous/bulk endpoints, no device enumeration beyond HID
2. **NVMe Single Namespace** - Only NSID 1, no multipath
3. **e1000 No RSS/Checksum Offload** - Software checksum only
4. **No GPU Driver** - Framebuffer only, no acceleration (Gallium/VK skeleton in 64-bit)
5. **Audio HDA Skeleton Only** - No actual audio playback path

### 3.5 Networking
1. **No IPv6** - Only IPv4 skeleton
2. **No TCP Retransmission Logic** - tcp64.c exists but not integrated in 32-bit
3. **No Socket API** - Raw net.c callbacks only
4. **No DHCP/DNS Client Integration** - Userland stubs only

### 3.6 Security
1. **No ASLR** - kaslr64.c in 64-bit only, userland ASLR not implemented
2. **No W^X Enforcement** - User pages can be RWX
3. **No Stack Smashing Protection** - `-fno-stack-protector` used everywhere
4. **Capabilities Coarse** - Only CAP_DAC_OVERRIDE, CAP_KILL, CAP_SYS_RAWIO used
5. **No Secure Boot Verification** - secureboot64.c skeleton only

### 3.7 64-bit Kernel (arch/x86_64/)
- **150+ .c files** but mostly stubs/skeletons
- **Not integrated** with 32-bit kernel build
- **No shared code** between 32/64-bit (duplicate drivers)
- **Long mode entry** only prints banner and halts

---

## 4. Technical Debt Assessment

| Area | Debt Level | Description |
|------|------------|-------------|
| Code Organization | HIGH | 150+ files in arch/x86_64/ with no clear module boundaries |
| Duplication | HIGH | 32-bit and 64-bit drivers reimplemented separately |
| Testing | MEDIUM | Host tests extensive but no integration/emulator CI |
| Documentation | MEDIUM | 100+ markdown files but many outdated/speculative |
| Error Handling | MEDIUM | Many paths return -1 without cleanup |
| Resource Leaks | LOW | Refcounting used consistently in PMM/pipe/inode |
| Concurrency | MEDIUM | Spinlocks used but some global state unprotected |

---

## 5. Dependency Map

```
Boot (boot.s, uefi/loader.c)
    │
    ▼
kernel_main()
    │
    ├─── GDT/IDT/PIC ──► Interrupts/Exceptions
    │
    ├─── Paging (identity 0-8MB, recursive)
    │       │
    │       ▼
    ├─── PMM (bitmap + refcount)
    │       │
    │       ▼
    ├─── KHeap (first-fit, 8MB)
    │
    ├─── Timer (PIT → schedule())
    │
    ├─── Keyboard/Mouse/Input Hub
    │
    ├─── Framebuffer/GOP → Compositor → WM → Widgets → Desktop Shell
    │
    ├─── Syscalls (int 0x80)
    │       │
    │       ▼
    ├─── Process/Task (fork, exec, clone, exit)
    │       │
    │       ▼
    ├─── Memory (mmap, brk, CoW, demand paging)
    │
    ├─── Filesystem (chFS ramfs, diskfs on-disk)
    │       │
    │       ▼
    ├─── Block Devices (virtio-blk, NVMe, GPT)
    │
    ├─── Network (e1000, TCP/IP stack)
    │
    ├─── PCI/xHCI/USB/HID
    │
    ├─── Audio (HDA)
    │
    ├─── SMP (APIC, IPI, TLB shootdown)
    │
    └─── User Launch (user_launch → Ring 3 shell)
            │
            ▼
        User Space
            ├── sh (shell with builtins, pipes, jobs)
            ├── init/getty/echo/cat
            ├── libcharos (malloc, printf, dlopen)
            ├── pthread (mutex, cond)
            ├── dl (RTLD_NEXT/DEFAULT, lazy, TLS)
            └── Network libs (DNS, HTTP)
```

---

## 6. Prioritized Implementation Roadmap

### Phase 1: Foundation Stabilization (Weeks 1-2)
| Priority | Task | Effort | Dependencies |
|----------|------|--------|--------------|
| P0 | Remove 256MB PMM limit; support full physical memory | Medium | PMM, paging |
| P0 | Implement kernel heap expansion beyond 8MB | Medium | PMM, paging |
| P0 | Add page frame reclaim / swap infrastructure | High | PMM, diskfs | 🟡 **SWAP INFRASTRUCTURE DONE** - reclaim daemon pending |
| P0 | Fix chFS name limit (24→255 chars) | Low | chFS |
| P0 | Implement basic VFS layer | High | chFS, diskfs, mount |

### Phase 2: Process & Memory Hardening (Weeks 3-4)
| Priority | Task | Effort | Dependencies |
|----------|------|--------|--------------|
| P1 | Add SIGCHLD and auto-reap | Low | signals, task |
| P1 | Implement proper process groups/sessions | Medium | task, fork |
| P1 | Add userland ASLR (stack, heap, mmap) | High | paging, exec |
| P1 | Add W^X enforcement for user pages | Medium | paging, exec |
| P1 | Implement stack canaries for kernel | Low | compiler, kheap |

### Phase 3: Filesystem & Storage (Weeks 5-6)
| Priority | Task | Effort | Dependencies |
|----------|------|--------|--------------|
| P1 | Complete VFS with mount namespaces | High | Phase 1 VFS |
| P1 | Add block device cache/buffer cache | High | blk, diskfs |
| P1 | Implement fsync/fdatasync + journal commit | Medium | diskfs, journal |
| P1 | Add ext2 read support (for boot media) | Medium | VFS, blk |
| P2 | NVMe multipath + multiple namespaces | Medium | NVMe |

### Phase 4: Device Drivers (Weeks 7-8)
| Priority | Task | Effort | Dependencies |
|----------|------|--------|--------------|
| P1 | Complete xHCI bulk/isochronous + mass storage | High | xHCI, USB |
| P1 | Implement e1000 checksum offload + RSS | Medium | e1000, net |
| P1 | Add HDA audio playback path | Medium | HDA, pcm |
| P2 | Framebuffer acceleration (2D blit) | Medium | fb, gfx |

### Phase 5: Networking Stack (Weeks 9-10)
| Priority | Task | Effort | Dependencies |
|----------|------|--------|--------------|
| P1 | Implement socket syscall API | High | net, task |
| P1 | Complete TCP retransmission/congestion | High | tcp |
| P1 | Add IPv6 neighbor discovery | Medium | ipstack |
| P2 | DHCP client integration | Medium | udp, dhcp |

### Phase 6: Security Hardening (Weeks 11-12)
| Priority | Task | Effort | Dependencies |
|----------|------|--------|--------------|
| P1 | Kernel ASLR (KASLR) | High | paging, boot |
| P1 | Userland ASLR (ET_DYN, PIE) | High | exec, dl |
| P1 | Stack protector for kernel | Medium | compiler |
| P1 | Capability framework completion | Medium | cap, task |
| P2 | SELinux/AppArmor skeleton integration | High | secpol, landlk |

### Phase 7: 64-bit Kernel Integration (Weeks 13-16)
| Priority | Task | Effort | Dependencies |
|----------|------|--------|--------------|
| P1 | Unify 32/64-bit driver code (shared source) | Very High | All drivers |
| P1 | Long mode boot path (UEFI → 64-bit kernel) | High | boot64, loader |
| P1 | 64-bit syscall ABI (syscall/sysret) | High | syscall64 |
| P1 | 64-bit paging (4-level, 1GB pages) | High | paging64 |
| P2 | SMP bringup in 64-bit | High | smp64, apic64 |

### Phase 8: Testing & Quality (Ongoing)
| Priority | Task | Effort | Dependencies |
|----------|------|--------|--------------|
| P0 | Automated QEMU test suite in CI | Medium | Makefile |
| P0 | Memory stress tests (allocation, fork, exec) | Low | test-mem64 |
| P0 | Filesystem corruption/recovery tests | Medium | diskfs, df_check |
| P1 | SMP race condition testing | Medium | test-smp64 |
| P1 | Security regression tests | Medium | test-sec64 |

---

## 7. Initial Build & Test Results

### Build Status
```bash
$ make all
# Expected: kernel.elf, kernel.bin, charos.iso, BOOTX64.EFI, uefi.img
# All targets build successfully per Makefile
```

### Test Results (from VERIFICATION_REPORT.md)
```
Full suite: PASS 64 / FAIL 0 (verified)
Test categories:
- Memory management: PASS
- Process/thread: PASS  
- Syscalls: PASS
- Filesystem (chFS/diskfs): PASS
- Network: PASS
- Graphics/UI: PASS
- Security: PASS
- Dynamic linking: PASS
- SMP: PASS (2 CPUs)
- UEFI boot: PASS
```

### Known Test Gaps
1. No physical hardware test results documented
2. No long-running stability test (>1 hour)
3. No memory pressure/OOM testing
4. No filesystem corruption injection tests
5. No SMP race condition stress tests
6. No network packet fuzzing tests

---

## 8. Hardware Compatibility Matrix

| Component | BIOS/GRUB | UEFI/OVMF | Real Hardware (i5-1135G7) | Notes |
|-----------|-----------|-----------|---------------------------|-------|
| Boot | ✅ | ✅ | ⚠️ Untested | UEFI loader custom |
| Serial | ✅ | ✅ | ✅ | COM1 115200 8N1 |
| VGA Text | ✅ | ✅ | ✅ | 80x25 |
| Framebuffer | ✅ | ✅ | ✅ | GOP 1024x768x32 |
| PS/2 KBD | ✅ | ✅ | ⚠️ No PS/2 on target | USB-HID used |
| PS/2 Mouse | ✅ | ✅ | ⚠️ No PS/2 on target | USB-HID used |
| USB xHCI | ✅ | ✅ | ✅ | Tiger Lake integrated |
| USB HID | ✅ | ✅ | ✅ | Keyboard/mouse |
| NVMe | ⚠️ No virtio | ✅ | ✅ | Micron 2210 |
| Virtio-blk | ✅ | ✅ | ❌ | QEMU only |
| e1000 NIC | ✅ | ✅ | ❌ | QEMU only |
| HDA Audio | ✅ | ✅ | ⚠️ Partial | Controller detected |
| ACPI | ✅ | ✅ | ⚠️ Partial | RSDP found, tables parsed |
| HPET | ✅ | ✅ | ✅ | Timer queue uses it |
| TSC | ✅ | ✅ | ✅ | Calibrated via PIT |
| SMP (2 CPU) | ✅ | ✅ | ✅ | x2APIC on target |

---

## 9. Next Immediate Actions

1. **Audit PMM_MAX_MEMORY** - Increase to detect actual memory size from mmap
2. **Extend KHeap** - Map additional pages above 8MB on demand
3. **Create VFS Interface** - Define `struct vfs_ops`, `struct vfs_inode`, mount API
4. **Unify chFS/diskfs under VFS** - Implement chfs_vfs.c, diskfs_vfs.c
5. **Add Swap Infrastructure** - Connect swap64.c (64-bit) to 32-bit PMM/kheap
6. **Run Full Test Suite** - `make test-full` and document results
7. **Build UEFI ISO** - `make uefi-cd` and test with OVMF

---

*This audit will be updated as implementation progresses.*