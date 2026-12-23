# charOS Architecture Document

**Version:** 0.1.1  
**Last Updated:** 2026-12-10

---

## 1. System Overview

charOS is a monolithic, modular operating system kernel for x86/x86_64 with:
- 32-bit protected mode primary kernel (production)
- 64-bit long mode prototype kernel (development)
- Preemptive multitasking with MLQ scheduler
- Virtual memory with per-process address spaces
- Capability-based security model
- User-space dynamic linking (dlopen, pthread, TLS)

---

## 2. Boot Process

### 2.1 BIOS Boot (GRUB Multiboot1/2)
```
GRUB (BIOS)
    │
    ▼
boot.s:_start (multiboot header at 0x1BADB002)
    │
    ├── Early serial 'K' to COM1
    │
    ├── Stack setup (16KB at stack_top)
    │
    ├── GDT load (kernel code/data, user code/data, TSS)
    │
    ├── Protected mode enable (CR0.PE=1)
    │
    ├── Far jump to protected_mode (CS=0x08)
    │
    ├── Segment registers setup (DS/ES/FS/GS/SS=0x10)
    │
    ├── Save multiboot magic/ptr on stack
    │
    └── call kernel_main(magic, mboot_ptr)
```

### 2.2 UEFI Boot (BOOTX64.EFI)
```
OVMF/UEFI Firmware
    │
    ▼
boot/uefi/loader.c:efi_main()
    │
    ├── ACPI RSDP from config tables
    │
    ├── GOP framebuffer (1024x768x32 preferred)
    │
    ├── Read \boot\kernel.bin (ELF32) from ESP
    │
    ├── Parse ELF32, allocate LOAD segments at p_paddr
    │
    ├── Allocate trampoline + MBI buffer <4GB
    │
    ├── Build Multiboot2 info block (tags 4,6,8,14,15)
    │
    ├── GetMemoryMap → ExitBootServices (retry loop)
    │
    └── Jump to trampoline (64-bit → 32-bit protected mode)
        │
        ▼
    boot/x86_64/tramp.S → boot.s:_start (EAX=0x36D76289, EBX=mbi)
```

### 2.3 Kernel Initialization Sequence (kernel_main)
```
kernel_main(magic, mboot_ptr)
    │
    ├── serial_init()                    [Early logging]
    │
    ├── boot_info()                      [Normalize MB1/MB2/UEFI]
    │
    ├── gdt_init()                       [Reload GDT from C]
    │
    ├── vga_init()                       [Text mode console]
    │
    ├── isr_init() + idt_init()          [IDT: 32 exceptions + 16 IRQs]
    │
    ├── pic_init()                       [PIC remap to 0x20-0x2F]
    │
    ├── paging_init()                    [Identity 0-8MB, recursive PD[1023]]
    │
    ├── pmm_init(mboot_ptr)              [Parse mmap, bitmap + refcount]
    │
    ├── kheap_init()                     [First-fit heap at kernel_end]
    │
    ├── fb_init() + gfx + comp + wm      [Framebuffer → Desktop stack]
    │
    ├── sti                              [Enable interrupts]
    │
    ├── timer_init(100)                  [PIT 100Hz → schedule()]
    │
    ├── keyboard_init()                  [PS/2 KBD IRQ1]
    │
    ├── input_init()                     [Input hub (keyboard+mouse+touch)]
    │
    ├── rtc_init()                       [CMOS time]
    │
    ├── syscall_init()                   [int 0x80 trap gate DPL=3]
    │
    ├── task_init()                      [Main task + idle task]
    │
    ├── apic_init() + smp_init()         [x2APIC, AP bringup]
    │
    ├── chfs_init()                      [Ramfs with embedded binaries]
    │
    ├── mouse_init()                     [PS/2 mouse IRQ12]
    │
    ├── [Verification: verify, prof, version, selftest, doc, abi]
    │
    ├── power_init() + thermal_init()    [Power/thermal management]
    │
    ├── usbdesc_selftest()               [USB descriptor parser]
    │
    ├── pcibar_selftest()                [PCI BAR reading]
    │
    ├── raster_selftest()                [Clipping rasterizer]
    │
    ├── audio_selftest()                 [PCM + HDA verb]
    │
    ├── acpi/hpet/rtc-alarm test         [Power management HW]
    │
    ├── pci_init() + virtio_blk_init()   [PCI enumeration + block]
    │
    ├── xhci_init() + usbhid_init()      [USB3 + HID]
    │
    ├── nvme_init() + gpt + diskfs       [NVMe + GPT + on-disk FS]
    │
    ├── diskfs_boot()                    [Persistent FS mount/format]
    │
    ├── hda_init()                       [HD Audio controller]
    │
    ├── clock_init() + timer_queue_init() [TSC + HPET precision timers]
    │
    ├── acpi_s3_sleep()                  [S3 suspend skeleton]
    │
    ├── cpu_selftest()                   [AVX2/SSE4.2 detection]
    │
    ├── desktop_v2_init()                [1920x1080 HiDPI desktop]
    │
    ├── dual_gpu_init()                  [Intel + NVIDIA skeleton]
    │
    ├── app_platform + pkg + sysmon      [App platform + pkg mgr + monitor]
    │
    ├── boot_flow_check() + hw_test      [Integration verification]
    │
    ├── watchdog_init() + panic system   [Fault tolerance]
    │
    ├── net_init() + tcp_server_start()  [Network stack + HTTP]
    │
    ├── signal_init() + proc_init()      [Advanced process features]
    │
    ├── user_launch()                    [Load Ring 3 userprog]
    │
    ├── timer_set_callback(schedule)     [Preemptive scheduling]
    │
    ├── vt_switch(2)                     [Switch to text console VT2]
    │
    └── schedule() → idle loop
```

---

## 3. Memory Management

### 3.1 Physical Memory Manager (PMM)
- **Range:** 0 - PMM_MAX_MEMORY (default 256MB, extensible)
- **Page Size:** 4KB
- **Algorithm:** Bitmap + 16-bit refcount per frame
- **Allocation:** First-fit from 1MB upward (below 1MB reserved)
- **SMP:** Spinlock protected
- **Key Structures:**
  - `pmm_bitmap[PMM_BITMAP_SIZE]` - 1 bit per frame
  - `pmm_refcount[PMM_MAX_FRAMES]` - reference counting for CoW
  - `pmm_free_frames`, `pmm_total_frames` - statistics

### 3.2 Virtual Memory (Paging)
- **Mode:** 2-level x86 paging (4KB pages)
- **Kernel Mapping:** Identity 0-8MB (PD[0]=0-4MB, PD[1]=4-8MB)
- **Recursive Mapping:** PD[1023] = PD physical address (for page table access)
- **Scratch Window:** SCRATCH_VADDR (temporary physical page mapping)
- **Per-Process Address Space:**
  - `paging_create_space()` - allocates new PD, copies kernel mappings (supervisor only)
  - `paging_switch_space(cr3)` - context switch CR3 load
  - `paging_map_in_space(cr3, virt, phys, flags)` - map in arbitrary space
- **Page Fault Handler:**
  - Copy-on-Write (COW): RO+COW pages → allocate new frame on write
  - Demand Paging: Non-present user pages → allocate on first access
  - Stack/Code Growth: Auto-allocate for known user regions
  - Kernel Faults: Panic with full register dump

### 3.3 Kernel Heap (KHeap)
- **Location:** Starts at `kernel_end` (4KB aligned), grows to 8MB (0x800000)
- **Algorithm:** First-fit with boundary tags, coalescing on free
- **Block Header:** magic(0x12345678), size, free, next, prev
- **Features:**
  - 8-byte alignment
  - Integrity checks on every alloc/free (debug)
  - `kmalloc_aligned()` for page-aligned allocations
  - `krealloc()` with copy semantics
- **Expansion:** Allocates new frames via PMM, maps at current heap_end
  (PMM meta verisi `pmm_metadata_end` sonrasından başlar; bkz. `pmm.h`)

### 3.4 Swap ve Sayfa Geri Kazanımı (32-bit)

- **Swap alanı:** `swap.c` blok cihaz (virtio-blk/NVMe) üzerinde 4KB slot'lar;
  bitmap + spinlock; boot'ta `diskfs_boot_limited()` diskfs'in ardındaki 1MB
  kuyruğu swap'a bırakır (yalnız ham virtio-blk; NVMe/GPT'de kapalı).
- **PTE swap girişi:** `P=0`, bit10 (`PTE_SWAP_MARK`), üst 20 bit slot
  (`PTE_SWAP_MAKE/SLOT`).
- **Geri kazanım (clock / ikinci şans):** yalnız `BLOCKED/READY` görevlerin
  `present+user`, CoW olmayan, `pmm_get_ref==1` sayfaları taranır; `ACCESSED`
  set ise temizlenir, değilse içerik swap'a yazılır, PTE swap girişi olur,
  frame serbest bırakılır.
- **Daemon:** `swap_daemon_tick()` timer IRQ'sundan (~1 sn periyot);
  `pmm_get_free_count() < 512` olunca `page_reclaim_scan(8)`.
- **Fault yolu:** `page_fault_handler` swap girişini görürse
  `swap_fault_in()` ile geri yükler; başarısızlıkta sıfır sayfa üretmez,
  süreci sonlandırır.
- **Test:** `test-swap32` (36 kontrol; sahte pmm/paging/blk/task).

---

## 4. Process & Thread Management

### 4.1 Task Structure
```c
struct task {
    uint32_t pid, pgid;
    char name[TASK_NAME_LEN];
    enum { TASK_READY, TASK_RUNNING, TASK_BLOCKED, TASK_DEAD } state;
    int priority;              // 0=idle, 1=high, 2=normal, 3=low
    int ticks_left;            // Time slice remaining
    
    // Stack
    uint32_t* stack;
    uint32_t stack_top;
    uint32_t esp, ebp, eip;    // Kernel context
    
    // User context (Ring 3)
    uint32_t user_eip, user_esp, user_cs, user_ss, user_eflags;
    uint32_t user_stack_addr;
    uint32_t user_tls;         // TLS base for __thread
    
    // Address space
    uint32_t cr3;              // 0 = kernel space
    
    // Memory regions
    struct user_region { uint32_t base, pages; } user_regions[TASK_MAX_REGIONS];
    int user_region_count;
    struct vm_area* vmas;      // mmap regions
    
    // Heap (brk)
    uint32_t brk_base, brk_cur;
    
    // File descriptors (16 per process)
    struct fd_entry fd_table[16];
    
    // Capabilities & Security
    uint32_t caps;
    uint32_t sb_mask[SB_MASK_WORDS];
    int sb_on;
    int uid, gid;
    int groups[TASK_NGROUPS];
    int ngroups;
    
    // Signals
    uint32_t sig_handlers[32];
    uint32_t sig_pending;
    uint32_t sig_mask;
    
    // Fork support
    uint32_t fork_edi, fork_esi, fork_ebp, fork_ebx, fork_edx, fork_ecx;
    int parent_pid;
    int exit_status;
    int is_thread;
    
    struct task* next;
};
```

### 4.2 Scheduler (MLQ)
- **Queues:** 4 priority levels (1=high, 2=normal, 3=low, 0=idle)
- **Time Slice:** `(priority + 1) * 5` ticks
- **Aging:** Priority increases (numerically) when slice expires
- **Round-Robin:** Per-priority cursor to prevent starvation
- **Per-CPU:** `current_per_cpu[MAX_CPU]`, `rq_lock[MAX_CPU]`
- **Context Switch:** `task_switch(&old_esp, &new_esp)` (assembly)
- **Address Space Switch:** CR3 load in scheduler before context switch
- **Signal Delivery:** Checked after CR3 switch, on user stack

### 4.3 Process Creation
| Function | Description |
|----------|-------------|
| `task_create(entry, name)` | Kernel thread (Ring 0) |
| `task_create_user(entry, name)` | User process (Ring 3) with new CR3 |
| `fork_task(regs)` | Copy-on-write fork with new CR3 |
| `task_clone_thread(entry, stack)` | Thread sharing parent CR3 |
| `exec_flat(path, args)` | Replace current process image |

### 4.4 Fork Implementation (CoW)
1. Allocate child task + kernel stack
2. Create new address space (`paging_create_space()`)
3. For each user page in parent:
   - Get physical frame
   - Increment refcount
   - Map in both parent/child as RO+COW+USER+PRESENT
4. Copy FD table (increment refcounts)
5. Copy capabilities, sandbox, uid/gid, TLS, brk, VMA list
6. Save parent register state (from syscall trap frame)
7. Setup child kernel stack for `fork_child_finalize` → iret to user
8. Child returns 0, parent returns child PID

---

## 5. Interrupt & Exception Handling

### 5.1 IDT Layout
| Vector | Type | Handler | DPL |
|--------|------|---------|-----|
| 0-31 | Exception | isr0-isr31 | 0 |
| 32-47 | IRQ (PIC) | irq0-irq15 | 0 |
| 48-254 | Spurious | isr_spurious | 0 |
| 255 (0xFF) | APIC Spurious | isr_spurious_apic | 0 |
| 0x80 | Syscall | syscall_stub | 3 (Trap Gate) |

### 5.2 ISR Flow (interrupts.s)
```
ISR/IRQ Entry:
    push error_code (or dummy)
    push vector_number
    pusha
    push ds, es, fs, gs
    mov $0x10, ax; mov ax, ds/es/fs/gs
    call isr_handler(vector, regs_ptr)
    pop gs, fs, es, ds
    popa
    add esp, 8  (error_code + vector)
    iret
```

### 5.3 Exception Handling
- **Page Fault (#PF, vector 14):** CoW, demand paging, stack growth, or kill user task
- **General Protection (#GP, vector 13):** Invalid segment, kernel panic
- **Double Fault (#DF, vector 8):** Separate TSS stack, panic
- **Invalid Opcode (#UD, vector 6):** FPU/SSE detection, panic
- **Breakpoint (#BP, vector 3):** Debug, continue

### 5.4 APIC & SMP
- **Local APIC:** Timer, IPI, spurious vector (0xFF)
- **I/O APIC:** IRQ routing (not fully implemented)
- **IPI:** TLB shootdown (paging.c), scheduler wakeup
- **AP Bringup:** `aptramp64.s` → `apic64.c` → C init

---

## 6. System Call Interface

### 6.1 ABI
- **Mechanism:** `int 0x80` (trap gate, DPL=3)
- **Registers:** EAX=syscall_num, EBX=arg1, ECX=arg2, EDX=arg3
- **Return:** EAX = return value (or -1 on error)
- **Stack:** Kernel stack (IST not used; 32-bit)

### 6.2 Syscall Categories
| Range | Category | Examples |
|-------|----------|----------|
| 0-9 | Process | exit, write, read, getpid, yield, getticks |
| 10-19 | File/FS | open, close, fork, pipe, exec, nanosleep |
| 20-29 | IPC | sem_init/wait/post/destroy |
| 30-39 | Signals | signal, kill, sigreturn, waitpid |
| 40-49 | Memory | mmap, munmap, brk |
| 50-59 | Threads | clone, nice |
| 130-139 | Block/Storage | blkread/write, dfsave/load, df* |
| 140-149 | Auth/Perm | getuid/setuid, getgid/setgid, chmod, capget/set |
| 150-159 | Diskfs v2 | dfmkdir, dfremove, dfstat, dflist |
| 160+ | Extended | syslog, uptime, tls, vtswitch, tasklist |

### 6.3 User Buffer Validation
```c
// Bounce buffer (32KB) for safe user↔kernel copies
static uint8_t bounce_buf[BOUNCE_SIZE];

// Validation: every page in range must be mapped in current CR3
is_user_buf_valid(addr, len) → checks each 4KB page via paging_get_phys()
copy_from_user(user_ptr, kernel_dst, len) → memcpy via bounce buffer
copy_to_user(user_ptr, kernel_src, len) → memcpy via bounce buffer
```

---

## 7. Filesystem Architecture

### 7.1 chFS (In-Memory RAMFS)
- **Structure:** Flat inode table (64 entries), fixed block pool (512B blocks)
- **Inode:** id, type(file/dir), size, blocks[8], permissions, uid/gid, mode, ref_count
- **Directory:** Special file with `struct dirent { char name[24]; int inode_id; }` entries
- **Limits:** 24-char names, 8 blocks/file (4KB max), no subdirectories (flat)
- **Permissions:** Unix-style rwx + uid/gid + supplementary groups

### 7.2 diskfs (On-Disk FS)
- **Layout:** Superblock(LBA0) → Bitmap → Inode Table → Data Blocks → Journal(LBA -2)
- **Inode:** 224B, 48 direct blocks (24KB/file), type(file/dir), name[24]
- **Features:** Journal (write-ahead), fsck recovery, GPT partition support
- **NVMe Backend:** `diskfs_use_nvme(1)` + `diskfs_mount_at(base, size)`

### 7.3 VFS Çekirdeği ve chFS Adaptörü (uygulandı)

`include/fs/vfs_core.h` + `kernel/fs/vfs_core.c`:
- Mount tablosu (`vfs_mount`/`vfs_umount`), en-uzun-önek çözümleme
- Yol normalizasyonu (`//`, `.`, `..`, kök üstü kök), `VFS_PATH_MAX`/`VFS_NAME_MAX`
- Inode ref sayımı (`vfs_inode_get/put`, `vfs_super_ops.inode_get/destroy_inode`)
- Dosya tablosu + `vfs_open/close/read/write/seek/mkdir/unlink/rmdir/readdir`
- İzin denetimi `vfs_can` (sahip/grup/diğer, root muaf)
- Sürücü arayüzü `struct vfs_inode_ops` (lookup/create/mkdir/unlink/rmdir/read/write/truncate/readdir)

`kernel/fs/chfs_vfs.c` adaptörü chFS'yi (`chfs.c`) VFS'e bağlar:
- chFS düz yol adlı olduğundan lookup, dizin yolu + ad birleştirilip chFS tablosunda aranır
- VFS ref 0↔1 geçişleri chFS `ref_count`'una eşlenir: açıkken unlink ertelenir, son close'ta bloklar serbest bırakılır
- `chfs_ino_read/write/truncate` fd'siz ofset tabanlı inode G/Ç sağlar
- Boot'ta `chfs_vfs_init()` kök `/` yoluna mount eder (mevcut syscall'lar hâlâ doğrudan chFS API'sini çağırır; kademeli geçiş için temel)

Testler: `test-vfscore` (38), `test-chfsvfs` (42). Henüz yapılmayan: diskfs adaptörü, mount namespace.

---

## 8. Device Driver Framework

### 8.1 Driver Categories
| Category | Drivers | Status |
|----------|---------|--------|
| Timer | PIT, HPET, Timer Queue | ✅ Complete |
| Interrupt | PIC, IOAPIC, Local APIC | ✅ Complete |
| Storage | Virtio-blk, NVMe, GPT, Block layer | ✅ Complete |
| USB | xHCI, HID (kbd/mouse), Hub, Descriptor parser | 🟡 Partial |
| Network | e1000, TCP/IP stack (ARP/ICMP/UDP/TCP) | 🟡 Partial |
| Audio | HDA controller, PCM, Verb builder | 🟡 Skeleton |
| Graphics | VGA text, Framebuffer (VESA/GOP), Compositor, WM | 🟡 Desktop shell |
| Input | PS/2 kbd/mouse, Input hub, USB HID | ✅ Complete |
| PCI | Enumeration, BAR reading, Config space | ✅ Complete |
| Power | ACPI, Thermal, CPU freq, Battery | 🟡 Skeleton |

### 8.2 Driver Model (Planned)
```
struct device {
    const char* name;
    struct bus_type* bus;
    struct device_driver* driver;
    void* private_data;
    struct device* parent;
    int (*probe)(struct device* dev);
    int (*remove)(struct device* dev);
    int (*suspend)(struct device* dev);
    int (*resume)(struct device* dev);
};
```

---

## 9. User Space Environment

### 9.1 User Programs (Embedded in Kernel)
| Program | Purpose | Size |
|---------|---------|------|
| userprog | Main test suite (fork, exec, pipes, mmap, etc.) | ~40KB |
| sh | Interactive shell (builtins, pipes, jobs, history) | ~32KB |
| init | Process #1, spawns getty | ~8KB |
| getty | Login prompt, authentication | ~8KB |
| echo | Echo arguments | ~4KB |
| cat | Concatenate files | ~4KB |

### 9.2 Shared Libraries (dlopen)
| Library | Purpose | Exports |
|---------|---------|---------|
| libcharos.so | Core libc (malloc, printf, syscall wrappers) | lib_malloc, lib_free, lib_printf, sys_* |
| libmath.so | Math functions | lib_add, lib_mul, lib_fact |
| libtls.so | Thread-local storage | tls_set, tls_get |
| liba/b/e/g/pie/n1/n2/la/k/j/g1/g2/g3.so | dlopen test libs | Various |

### 9.3 Dynamic Linker Features
- **RTLD_NEXT / RTLD_DEFAULT** symbol resolution
- **Lazy PLT** binding (on first call)
- **DT_NEEDED** recursive loading
- **dl_iterate_phdr** callback enumeration
- **TLS** per-thread via `__thread` / `tls_set/get`
- **PIE** (ET_DYN) entry point execution
- **Init/Fini** arrays (constructor/destructor ordering)

### 9.4 Shell Features
- **Builtins:** echo, help, exit, sleep, jobs, wait, kill, fg, export, cd, pwd, ls, mkdir, rmdir, touch, rm, cp, mv, clear, ps, uname, desktop, console
- **Operators:** `;`, `&&`, `||`, `|`, `>`, `>>`, `<`, `&`
- **Variables:** `export NAME=val`, `$VAR`, `$?`
- **History:** Up/Down arrows, 8-entry buffer
- **Tab Completion:** Builtins + filesystem entries
- **Job Control:** Background (&), jobs, fg, kill %n

---

## 10. Security Architecture

### 10.1 Privilege Levels
- **Ring 0:** Kernel (all kernel code)
- **Ring 3:** User processes (syscalls via int 0x80)

### 10.2 Capabilities
```c
#define CAP_DAC_OVERRIDE   (1u << 1)  // Bypass file perm checks
#define CAP_KILL           (1u << 5)  // Kill any process
#define CAP_SYS_RAWIO      (1u << 10) // Raw block device access
#define CAP_SETUID         (1u << 12) // Change uid
#define CAP_SETGID         (1u << 13) // Change gid
#define CAP_FOWNER         (1u << 14) // chmod owned files
#define CAP_VALID_MASK     0xFFFF     // All valid bits
```
- Root (uid=0) starts with CAP_ALL
- Fork inherits capabilities
- `capset` can only drop capabilities (non-root)
- `capget` reads own/other process capabilities
- Audit log: `sys_capaudit` reads grant/deny history

### 10.3 Sandbox
- Per-task syscall filter mask (`sb_mask[SB_MASK_WORDS]`)
- `sb_allow(nr)` / `sb_deny(nr)` / `sb_on` (irreversible enable)
- Checked in `syscall_handler()` before dispatch

### 10.4 Memory Protection
- **Kernel/User Separation:** PAGE_USER bit in PTE
- **Kernel Read-Only:** .text, .rodata mapped RO
- **NX Bit:** Not yet enforced (PAGE_NX not used)
- **ASLR:** Not yet implemented (kaslr64.c in 64-bit only)
- **Stack Canaries:** Not yet enabled (-fno-stack-protector)

### 10.5 Verification & Tracing
- **Contracts:** `verify_precondition()`, `verify_postcondition()` with hooks
- **Trace:** `trace_event(level, tag, msg)` with syslog backend
- **Profiler:** `prof_begin/end(slot)` with RDTSC tick source
- **Documentation:** `doc_register(syscall_nr, name, desc)` + `sys_docname/desc` syscalls
- **ABI Stability:** `syscall_abi_check()` counts undocumented syscalls

---

## 11. 64-bit Kernel Prototype (arch/x86_64/)

### 11.1 Status
- **Entry:** `kernel64_main(void* mbi)` from `boot64.s`
- **Current:** GDT64, IDT64, syscall64, TSS, stack protector init → halt
- **Files:** 150+ .c files covering all subsystems
- **Integration:** Not linked in main build; `make check64` compiles only

### 11.2 Key Differences from 32-bit
| Feature | 32-bit | 64-bit |
|---------|--------|--------|
| Paging | 2-level (4KB) | 4-level (4KB/2MB/1GB) |
| Syscall | int 0x80 | syscall/sysret |
| Registers | 8 GP | 16 GP + 8 SSE |
| Address Space | 4GB | 256TB (canonical) |
| Kernel Base | 1MB | 2MB (KERNEL_BASE_64) |
| Per-CPU | current_per_cpu[] | percpu_pt.c (per-CPU page tables) |
| SMP | Basic AP bringup | Full x2APIC, IPI, TLB shootdown |

### 11.3 Migration Path
1. Unify driver source (shared .c with `#ifdef __x86_64__`)
2. Implement 64-bit paging + per-CPU page tables
3. Port syscall ABI to syscall/sysret
4. Enable long mode boot via UEFI loader
5. Run 32-bit userland in compatibility mode (or port to 64-bit)

---

## 12. Build System

### 12.1 Targets
| Target | Output | Description |
|--------|--------|-------------|
| `all` | kernel.bin, charos.iso, hd.img | Default build |
| `uefi` | BOOTX64.EFI, uefi.img | UEFI bootloader + FAT image |
| `uefi-cd` | charos-uefi.iso | El Torito UEFI CD |
| `check64` | (compile only) | 64-bit kernel syntax check |
| `test-*64` | host tests | Unit tests for 64-bit subsystems |
| `test-full` | QEMU run | Full integration test |
| `run-iso` | QEMU GUI | Interactive BIOS boot |
| `run-uefi` | QEMU UEFI | UEFI boot test |

### 12.2 Compiler Flags
- **Kernel:** `-m32 -ffreestanding -O2 -Wall -Wextra -nostdlib -fno-stack-protector -fno-pic -fno-pie`
- **User:** `-m32 -ffreestanding -O0` (syscall-heavy code breaks at -O2)
- **Shared Libs:** `-m32 -shared -fPIC -Os -Wl,--hash-style=sysv -Wl,-z,now`
- **UEFI:** `-m64 -mabi=ms -fno-stack-protector -fno-pic -nostdlib`

### 12.3 Linker Scripts
- **kernel (32-bit):** `linker.ld` - 1MB base, standard sections
- **user:** `user/user.ld` - 16MB base (0x1000000)
- **UEFI:** `boot/uefi/link-pe.ld` - PE32+ format, subsystem=10 (EFI_APPLICATION)

---

## 13. Testing Strategy

### 13.1 Host Unit Tests (tests/host/)
- Each subsystem has `test_*64.c` compiled with host GCC
- Run via `make test-mem64`, `test-smp64`, `test-vfs64`, etc.
- 60+ test targets covering all major subsystems

### 13.2 Integration Tests
- `test-de64`: Full 64-bit subsystem compilation + test
- `test-full`: QEMU BIOS boot + serial log PASS/FAIL count
- `run-uefi`: QEMU OVMF UEFI boot test

### 13.3 Test Results Format
```
[SUBSYSTEM] test description [PASS|FAIL]
PASS: 64
FAIL: 0
```

---

## 14. Known Limitations

1. **32-bit Only in Production** - 64-bit kernel not bootable
2. **256MB RAM Limit** - PMM hardcoded maximum
3. **No VFS** - Filesystems not abstracted
4. **No Swap** - Memory pressure = OOM kill
5. **No ASLR** - Predictable addresses
6. **No Stack Protector** - Buffer overflows exploitable
7. **Single NVMe Namespace** - No multi-NS support
8. **No IPv6** - IPv4 only
9. **No Socket API** - Raw net callbacks only
10. **Limited USB** - HID only, no mass storage/audio/video

---

*This document describes the as-implemented architecture. See ROADMAP.md for planned evolution.*

---

## 8. 2026-12-18 Eklentileri: Güvenlik, VFS/Soket ve 64-bit Boot

### 8.1 Güvenlik sertleştirmesi (32-bit çekirdek)
- **`kernel/core/stackprot.c`** — `-fstack-protector-strong -mstack-protector-guard=global`: `__stack_chk_guard` (`krand_next()`) ve `__stack_chk_fail{,_local}`. Userprog/libcharos aynı mekanizma ile kullanıcı alanı canary'si taşır.
- **`kernel/core/cpu_sec.c`** — CPUID leaf 7 ile SMEP/SMAP algılama, CR4 bit 20/21 açma + geri okuma; `stac`/`clac` yalnız SMAP destekli CPU'da ve `__CHAROS_KERNEL__` derlemesinde etkindir. Kullanıcı bellek kopyaları, sinyal çerçevesi, futex, brk ve exec argv erişimleri AC=1 bölgelerindedir; kullanıcıya iret çerçevesi kernel yığınında kurulur.
- **ASLR/W^X** — `krand_next()` mmap tabanını rastgeleleştirir; `sys_mmap` RWX'i, ELF32 yükleyici PF_W|PF_X segmentlerini reddeder. 64-bit `paging64.c` 2MB sayfalarla NX uygular (`EFER.NXE`).
- **`kernel/security/lsm.c`** — hook zinciri (`file_open`, `task_kill`, `syscall`), yol öneki deny listesi; `syscall_handler`, `sys_open`, `sys_kill` entegrasyonu. Per-task `sandbox.c` bitmask filtresi seccomp-benzeri syscall filtresi olarak çalışır.
- **`kernel/process/task.c` + `kernel/core/switch.s`** — kullanıcı giriş/ fork iret çerçevesi kernel yığınında (`fork_enter_user_full`); SMAP altında kullanıcı yığınına CPL0 erişimi yok.

### 8.2 VFS, diskfs adaptörü ve mount namespace
- `vfs_core.c` içinde 8 namespace havuzu (`ns_pool`); mount tabloları namespace başına `VFS_MAX_MOUNTS`. `vfs_ns_current/switch/clone`, `task.mnt_ns`, `SYS_MNTNS_UNSHARE`.
- `diskfs_vfs.c` — diskfs yol API'sini (`df_stat/dfile_read/dfile_write/df_mkdir/df_remove/df_readdir/df_truncate`) VFS inode ops'a çevirir; 64 vnode havuzu, 24KB tampon; boot'ta `/disk` mount.
- VFS syscall arayüzü (`SYS_VOPEN..VSTAT`, 172-180) `kernel/core/syscall.c` içinde bounce buffer + `copy_user_str/copy_to/from_user` ile kullanıcıyla güvenli çalışır; fd'ler 32+ aralığındadır.

### 8.3 Soket katmanı (5.2)
- `kernel/net/socket.c`: `AF_INET/SOCK_STREAM`; `sock_socket/bind/listen/accept/connect/send/recv/close`.
- `127.0.0.1` için çekirdek-içi loopback: listen kuyruğu (backlog 4), connect'te çift soket eşleşmesi, send/recv çekirdek tamponu (4KB). Diğer IP'ler `tcp_connect` ile pcb oluşturur; `send` `tcp_send_data`, `recv` yeni `tcp_recv_data` (tüketen) kullanır. Görev fd tablosunda `FD_SOCKET` + `sock_id`; `SYS_SOCKET..RECV` (184-190).
- `user/libcharos.c`: POSIX benzeri `lib_open/pipe/fork/waitpid/...`, VFS (`lib_v*`) ve soket (`lib_socket/...`) sarmalayıcıları; `lib_syscall` sabit register kısıtları.

### 8.4 64-bit erken çekirdek boot
- `boot/uefi/loader64.c` + `loader64_entry.S` (PE32+ `BOOTX64.EFI`) UEFI'de `\boot\kernel64.elf` (ELF64 ET_DYN/PIE) PT_LOAD segmentlerini rastgele 2MB hizalı tabana yükler, 35 `R_X86_64_RELATIVE` relokasyonunu uygular, `k64_bootinfo` (mmap, load_base) hazırlar, ExitBootServices sonrası SysV ABI `_start64`'e atlar (KASLR).
- `linker64.ld` PIE bölümleri (`.dynamic`, `.rela.dyn`), `kernel64.elf` `-fPIE` + `ld -pie --no-dynamic-linker -Bsymbolic -z notext`; kernel64 `kernel_load_base == kernel64_start` ve `reloc=ok` doğrular.
- `boot/x86_64/boot64.s` GDT64 (null/code64/data64/TSS64 16B) yükler, CS'yi 0x08'e `lretq` ile çeker; `k64vec.S` + `idt64.c` 32 vektör + 0x80; `gdt64.c` gerçek TSS64 (`ltr 0x18`); `paging64.c` 0..1GB identity 2MB huge pages + NX + LAPIC MMIO; `longmode.c` `EFER.NXE`; `kernel64.c` bunları seri logla doğrular.


### 8.5 32-bit PAE + NX/W^X (3E)
- `kernel/memory/paging.c` 3 seviyeli PAE: `kernel_pdpt[4]` (PDPTE yalnız P; bit 1..2/5 MBZ), her PDPT girişi için statik `kernel_pd[4][512]`, 4×2MB düşük kimlik PT'leri (0-8MB; `kernel_text_end` sonrası NX), paylaşımlı `scratch_pt` (0xF8000000), 3MB statik `pae_pool` (768×4KB sayfa tablosu çerçevesi, identity <8MB).
- `EFER.NXE` + `CR4.PAE`; `PAGE_NX` → PTE bit63. Yeni PDPTE/PDE kurulumunda `load_cr3` ile sayfa-yapısı önbelleği tazelenir; kernel haritaları 4 PDPT bölgesinde `kernel_pd[4]` üzerinden tüm uzaylara yayılır.
- `sys_mprotect` (191) VMA böler, mevcut PTE'leri yeniden yazar; W|X reddedilir. `sys_mmap` W|X reddi; NX yığın/brk/mmap/veri; fork/clone/swap NX korur; kullanıcı sigreturn trampolini `SIGTRAMP_VADDR` RO+X sayfada; `dl.c` PT_LOAD segmentlerini `mprotect` ile R+X / R+W yapar.
- AP trampoline (`boot/trampoline.s`) PAE/NXE/PDPT CR3 yükler; `boot/uefi/tramp.S` UEFI yolunda PAE'yi kapatıp kernel `paging_init`'e devreder.


### 8.6 seccomp-BPF benzeri filtre + genişletilmiş LSM (3F/3D+)
- `kernel/process/seccomp.c`: 64 talimatlık, ileri-dallı (jt/jf) program yorumlayıcısı; `LD_NR`, `LD_ARG0..2`, `JMP_EQ/NE/GT/GE/SET`, `RET ALLOW/DENY/KILL`. `seccomp_validate` sınır/opcode/aksiyon/son-RET denetimi yapar. `task` içinde `seccomp_prog/len/on`; fork/clone kopyalar; `SYS_SECCOMP_SET` (192) + `SYS_SECCOMP_ON` (193); `syscall_handler` DENY'de -1, KILL'de `task_exit` (exit_status=137) uygular.
- `kernel/security/lsm.c`: önek + ops maskeli (`LSM_OP_READ/WRITE/EXEC/CREATE/DELETE/MOUNT`) allow/deny kural tablosu; en uzun önek, eşitlikte deny; `default_deny`; `path_op` hook'u; audit deny sayacı. `syscall.c` open/VFS open/exec/mkdir/unlink/rmdir/truncate/remove/chmod/mount yollarında `lsm_check_path()` çağırır; root için `SYS_LSM_RULE` (195) / `SYS_LSM_CLEAR` (196).
- Kullanıcı W^X: `user/user.ld` PHDRS ile R+X (`.entry/.text/.rodata/.eh_frame`) ve R+W (`.data/.bss/...`) segmentleri; kullanıcı ikilileri ELF olarak gömülür; `exec.c`/`userprog.c` segment izinlerine göre eşler ve RWX reddeder; `fork_cow_range` RO sayfaları CoW'e çevirmeden paylaşır.


### 8.7 Kullanıcı ASLR (3G) ve genişletilmiş seccomp (3F+)
- `include/core/aslr.h` + `kernel/core/aslr.c`: `aslr_stack_base` [0x1300000, 0x1DFC000], `aslr_brk_base` [0x5000000, 0x5800000], `aslr_mmap_addr` [0x3000000, 0x4000000], hepsi 4KB hizalı; host `test_aslr` (24 kontrol).
- `task.user_stack_base`; `exec.c` her exec'te eski VMA/bölge/yığın penceresini temizler, yeni rastgele yığın VMA'sı kurar, `brk_base=0` sıfırlar; `userprog.c` ilk kullanıcı yığınını ASLR'lı yular; `mmap.c` her `SYS_MMAP`'ta rastgele yuva seçer (kütüphaneler dahil), çakışmada 32 deneme + sıralı fallback.
- `seccomp.c`: `struct seccomp_data` + `seccomp_run_data()`; `LD_ABS`, `LDX_IMM`, `LD_IND`, scratch bellek, `AND/OR/ADD`, mevcut dallar ve `RET ALLOW/DENY/KILL`. `syscall_handler` `arch=SECCOMP_AUDIT_ARCH_I386`, `nr`, `instruction_pointer=regs->eip`, `args[0..2]` doldurur.
- `power_selftest` timer IRQ yarışına karşı kernelde IRQ kısa süre kapatılır.


### 8.8 Soket poll/select ve FIN (5.2c)
- `socket.c`: `sock_poll()`/`sock_pending_accept()`; dinleyici (loopback kuyruğu + `tcp_listener_pending`), ESTABLISHED (veri→POLLIN, POLLOUT), CLOSE_WAIT (POLLIN + veri yoksa POLLHUP), CLOSED (POLLHUP|POLLERR). `refresh_state` serbest pcb'yi CLOSED'a çevirir.
- `syscall.c`: `SYS_POLL=197` (`pollfd[16]`, 10ms/tick timeout, `task_yield`), `SYS_SELECT=198` (`{rmask,wmask}` 32-bit); geçersiz soket fd `POLLNVAL`.
- `tcp.c`: `TCP_STATE_FIN_WAIT_1`, `tcp_close_pcb` FIN|ACK gönderir; ACK'te pcb serbest, retransmit tükenince `tcp_tick` serbest bırakır; `tcp_listener_pending` kuyruk durumunu bildirir.
- `user/libcharos`: `lib_poll`, `lib_select`, `lib_pollfd`, `lib_fdset`.


### 8.9 CR0.WP=1, kernel metni RO ve supervisor CoW (3H) + soket ref (5.2d)
- `paging.c`: `[0x100000, kernel_text_end)` PTE RO+X, veri/bss RW+NX, 0–1MB RW; `paging_init` sonunda CR0.WP=1. `page_fault_handler`: ring0 yazma + `PAGE_COW && PAGE_PRESENT` ise CoW çözülür (`[3H] sup CoW`), aksi halde panic. `paging_wp_selftest()` CR0.WP/PTE izinlerini doğrular.
- `socket.c`/`chfs.c`/`task.c`: soket `refs` sayımı; `sock_ref`, `sock_close` son referansta kapanır; `fd_table_copy` fork'ta `sock_ref`; `fs_close`/`fs_close_table` `FD_SOCKET` kapatır (weak `sock_close`).


### 8.10 32-bit kernel KASLR (3I)
- `boot/boot.s` protected-mode erken aşama: RTC+rdtsc ile 4KB hizalı taban seçer (`base = 0x200000 + ((entropy & 0x3FF) << 12)`); `[1MB, __kaslr_image_end)` imajını yeni tabana kopyalar, `.bss`'i (`__bss_start..kernel_end`) sıfırlar, `__kaslr_relocs_start` tablosundaki `R_386_32` site ofsetlerine `slide = base - 0x100000` ekler; eski stack'ten magic/mboot'u alıp yeni stack'e geçer ve `kernel_main`'e relokasyonlu adresle atlar.
- `tools/gen_kaslr_relocs.py`: `ld --emit-relocs` çıktısındaki `.rel.text/.rel.data` `R_386_32` kayıtlarını (7781 site) `.kaslr_relocs` bölümüne `vaddr - 0x100000` ofsetleri + `0xFFFFFFFF` sonu olarak yazar. Tablo `.data` sonrasında yer aldığı için iki aşamalı linkte `.text/.data` site ofsetleri sabit kalır.
- `paging.c`: `kernel_pt_low[8]` = 0–16MB identity; kernel metni RO+X, veri RW+NX; `paging_wp_selftest()` gerçek `kernel_image_start`'ı denetler. `pmm.c` kheap/identity rezervini 16MB'a kadar genişletir. `SIGTRAMP_VADDR=0x1F00000`.


### 8.11 64-bit ring3 kullanıcı görevi + syscall (31J)
- GDT64: null / kernel code 0x08 / kernel data 0x10 / TSS 0x18-0x20 / user data 0x28 (0x2B) / user code 0x30 (0x33). `STAR=(0x23<<48)|(0x08<<32)`; SYSCALL kernel 0x08/0x10, SYSRETQ user 0x33/0x2B.
- `paging64_map_user_page`: PML4[0] U=1 → PDPT[1] → PD[0] → PT; 0x40000000 kod RO+X, 0x40001000 stack RW+NX; TLB/CR3 flush. Global sayfa tablosu dizileri (static değil) GCC dead-store'a karşı korunur.
- `k64_syscall_stub` (LSTAR): kullanıcı RSP'sini `k64_user_rsp_save`e alır, 16KB `k64_syscall_stack`e geçer, 15 GPR'yi `k64_ureg_*` alanlarına kaydeder, `k64_syscall_handler(nr,a1,a2,a3)` çağırır; `exit` değilse `sysretq`, exit ise `k64_enter_user` tarafından kaydedilen çekirdek RSP/RIP'e döner.
- `k64_enter_user`: `iretq` ile ring3 (CS 0x33, SS 0x2B, RSP 0x40002000, RIP 0x40000000); kullanıcı programı `k64_user_code_start` rodata64 blob'undan kopyalanır. Temel syscall: 0 exit, 1 write (0x40000000..0x40002000 doğrulama → serial), 2 getpid=0x64.


### 8.12 64-bit zamanlayıcı + syscall tablosu (31K)
- `kernel64.c`: `k64_timer_init` PIT kanal 2 one-shot (port 0x43=0xB0, count 11932, port 0x61 gate/OUT bit5) ile 10ms ölçüp `k64_tsc_per_ms` hesaplar; `k64_timer_ms()` boot TSC'den ms döndürür; `sleep_ms` TSC hedefli busy-wait (≤1000ms).
- `K64_NSYS=16` syscall tablosu: 0 exit, 1 write, 2 getpid, 3 getticks, 4 sleep_ms, 5 yield, 6 getuid, 7 getgid, 8 read(serial nonblock). `k64_syscall_handler(nr,a1,a2,a3)` tablo çağırır.
- Ring3 blob (`k64vec.S`): getticks/sleep(5)/getticks artışı, uid/gid/pid, write, exit doğrulaması yapar; kernel exit status ve 21 baytlık write sayısını doğrular.


### 8.13 64-bit kesinti tabanlı zamanlayıcı (31L)
- `k64_pic_init`: PIC master 0x20 / slave 0x28 remap, IRQ0 haric maskeli. `k64_timer_init`: PIT kanal0 mode3, 11932 sayım = 100Hz.
- `k64_irq0_stub` (IDT 0x20): 15 GPR'yi yığına alır, `%rbx`'te çerçeve tutup `%rsp` 16-hizaya getirir, `k64_irq0_handler` (tick++ + master EOI 0x20) çağırır, kayıtları geri yükleyip `iretq`.
- Ring3 öncesi `tss64_set_rsp0(&k64_irq_stack[sizeof])`; kullanıcı `RFLAGS=0x202` (IF=1). `getticks` tick*10 ms; `sleep_ms` `sti`+`pause` ile tick bekler, `cli` ile döner.


### 8.14 64-bit ATA PIO blok sürücüsü (31M)
- `kernel64.c`: `k64_ata_init` primary master IDENTIFY (0x1F6/0x1F2-0x1F5/0x1F7=0xEC), `insw` 256 kelime, toplam sektör `id[60]|id[61]<<16`. `k64_ata_read` (0x20) / `k64_ata_write` (0x30 + 0xE7 flush), BSY/DRQ polling, LBA28. Hata/zaman aşımı -1; disk yoksa init 0.
- Syscall tablosu 12 giriş: `9 blk_info`, `10 blk_read(lba,up,count)`, `11 blk_write(...)`; kullanıcı aralığı `0x40000000..0x40002000` ve `count≤8`.
- Ring3 testi disk varsa sector0 magic `BLK\n` (0x0A4B4C42) doğrular; yoksa atlar.


### 8.15 64-bit e1000 ağ sürücüsü (31N)
- PCI config 0xCF8/0xCFC ile bus0 slot0..31 func0..7 taraması; 0x8086:0x100E/0x100F; command 0x7; BAR0 MMIO 32-bit. `paging64_map_mmio`: 2-3GB için yeni `p64_pdpt[2]`→`p64_pd_mmio`, 3-4GB için `p64_pd_high`; 2MB supervisor RW+NX+PCD/PWT; CR3 yenileme.
- DMA: `k64_txq[16]`/`k64_rxq[16]` + 2048B buffer'lar `.bss` identity; reset/SLU; RAL/RAH MAC; RX ring RDBAL/RDLEN/RDH/RDT/RCTL; TX ring TDBAL/TDLEN/TDH/TDT/TIPG/TCTL; `k64_e1000_send` EOP|IFCS|RS desc + DD polling (1M deneme). ARP request (10.0.2.15 → 10.0.2.2) TX testi.
- Syscall 12 `net_mac(up)` (6 bayt), 13 `net_tx(up,len)` (14..1518, kullanıcı aralık doğrulama).


### 8.16 64-bit e1000 RX + ARP/ICMP (31O)
- `k64_e1000_poll_pkt`: `rxq[rx_cur].status & 0x01 (DD)` ve `EOP`; uzunluk `length`, descriptor status/errors temizle, `RDT=(idx+15)%16`, `rx_cur=(idx+1)%16`; paket `k64_rxbuf[idx]`.
- RX init: MTA 128 kayıt sıfırı, RDTR=0, RXDCTL=0, RCTL `EN|SBP|UPE|MPE|BAM|SECRC`; halka enable sonrası QEMU settle için 110 tick (~1.1s) bekleme (`sti`+`pause`).
- ARP: gateway `10.0.2.2` ARP request (42B) TX; yanıt `ethertype 0x0806, op=2, tpa=10.0.2.15`; `sha` → `k64_e_gw_mac`.
- IPv4/ICMP: 66B Ethernet+IPv4 (proto 1, IP checksum) + ICMP echo (type 8, id 0xBEEF, data 24B, checksum); RX'te type 0 + id 0xBEEF doğrulaması.


### 8.17 64-bit kullanıcı bellek yönetimi (31P)
- VA: kod 0x40000000 (RX), stack 0x40001000 (RW+NX), brk 0x40010000..0x40100000, mmap 0x40100000..0x40200000 (tek PT, 4KB user sayfalar).
- `paging64_unmap_user_page`: PTE=0 + invlpg, eski fiziksel adres döner. `k64_user_map_zero`: pmm64_alloc_frame + sıfırlama + `paging64_map_user_page(RW|NX)`.
- Syscall 14 brk (büyütme/küçültme), 15 mmap (bump allocator), 16 munmap (aralık unmap/free), 17 getrandom (rdtsc tohum + xorshift64). `K64_NSYS=24`.


### 8.18 64-bit kalıcı ATA dosya sistemi (31Q)
- Disk düzeni: LBA 4 superblock (offset 0 magic "C64FS001", offset 8 u32 count, offset 16'da 12×32B girdi: name[20], len u32, start u32). Veri: LBA 8 + idx*4 (4 sektör = 2KB/dosya). Toplam 12 dosya.
- `k64_fs_init` magic yoksa formatlar; `k64_fs_write`/`k64_fs_read` ATA PIO ile tablo/veri sektörlerini okur/yazar; 512B `k64_fs_tbl`/`k64_fs_buf` + 2KB `k64_fs_io`.
- Syscall 18 fs_write(name,data,len), 19 fs_read(name,buf,max); kullanıcı pointer doğrulama + kopyalama. Ring3 `k64f=TEST` testi; boot dosyası `persist64` ile kalıcılık kanıtı.


### 8.19 poll/select soket dışı fd desteği (5.2g)
- `syscall.c poll_one_fd`: `fd_table` üzerinden FD_SOCKET → `sock_poll`; FD_PIPE → kilit altında `count/readers/writers` (okuma: data→POLLIN, writers=0→POLLIN|POLLHUP; yazma: readers=0→POLLERR, count<PIPE_SIZE→POLLOUT); FD_CONSOLE/FD_FILE/FD_PSEUDO → POLLIN|POLLOUT; diğer/geçersiz → POLLNVAL. `sys_poll`/`sys_select` aynı hazırlık fonksiyonunu kullanır.


### 8.20 64-bit temel UDP katmanı (31R)
- `k64_udp_checksum`: IPv4 pseudo-header (src,dst,0,17,ulen) + UDP header/payload ones-complement. `k64_udp_send`: 14B Ethernet + 20B IPv4 (checksum) + 8B UDP (checksum, 0 ise 0xFFFF) + payload; dst MAC broadcast / gateway / loopback MAC; loopback çerçevesi `k64_net_input_frame`e doğrudan verilir, gerçek ağ `k64_e1000_send` ile TX.
- `k64_net_input_frame`: ARP reply (gateway MAC güncelleme), IPv4 checksum (`ones_sum==0xFFFF`), proto 17 UDP: port/len/checksum doğrulama, 4 girişli `k64_udp_dgram` kuyruğu (`k64_udp_recv` port eşleşmeli tüketim).
- DHCP testi: BOOTP 300B DISCOVER (xid 0x64000001, broadcast, chaddr MAC, cookie+53/55/255) → UDP 0.0.0.0:68 → 255.255.255.255:67 → slirp yanıtı (dport 68, op=2, option 53 OFFER/ACK, yiaddr 10.0.2.15).


### 8.21 64-bit temel TCP istemcisi (31S)
- `k64_tcp_cksum`: pseudo-header (src,dst,0,6,tlen) + TCP header/payload ones-complement. `k64_tcp_send_raw`: Ethernet+IPv4(proto=6)+TCP(20B, doff=0x50, win=4096, checksum) → e1000 TX. `k64_tcp_send_seg`: `snd_nxt`'i SYN/FIN için 1, veri için len artırır.
- `k64_tcp_input`: port/IP eşleşmesi + checksum; SYN_SENT → SYN|ACK/ack kontrolü → ESTABLISHED + ACK; ESTABLISHED/CLOSE_WAIT → sıra içi veri `rxbuf`'a + ACK, FIN → CLOSE_WAIT + ACK, RST → CLOSED, ACK ile `snd_una` güncelleme.
- Test: `10.0.2.2:18081` (QEMU slirp → host 127.0.0.1:18081) SYN/SYN-ACK/ACK + `PING` → `PONG`; host sunucu accept/recv/send logları; sunucu yoksa SKIP.


### 8.20 VFS fd poll/select64 (5.2h)
- `poll_one_fd`: `fd>=VFS_SFD_BASE(32)` → `vfs_sfd_tab[fd-32]`; flags bit0 okuma→POLLIN, bit1 yazma→POLLOUT, yoksa ikisi; yoksa POLLNVAL.
- `sys_select64` (202): kullanıcıdan 4×u32 `{rlo,rhi,wlo,whi}` (16B) okur; nfds≤64; her fd için r/w bitini `poll_one_fd` ile test eder; hazır sayısını döner, maskeleri geri yazar; timeout ve sinyal EINTR davranışı `sys_select` ile aynı.
- `libcharos`: `struct lib_fdset64`, `lib_select64`.


### 8.22 64-bit TCP listen/accept + cwnd + RTO (31T)
- `k64_tcp_conn` durumları: 0 closed,1 syn_sent,2 established,3 close_wait,4 listen,5 syn_rcvd; `accepted`, `cwnd/ssthresh`, RTO rex alanları (`rex_seq/len/flags/data[1460]/deadline/count/active/retransmits`).
- LISTEN'da SYN → `iss` seçilir, `rcv_nxt=seq+1`, SYN|ACK gönderilir, RTO yuvası kurulur; ACK `snd_nxt` → ESTABLISHED + accepted + cwnd slow start.
- `k64_tcp_send_data` cwnd-inflight sınırı; `k64_tcp_tick` 30 tick (300ms) RTO dolunca `k64_tcp_send_raw` ile tekrar gönderir (max 5 → closed); ACK `snd_nxt`'e ulaşınca rex temizlenir.
- Testler: hostfwd 18082 istemci `HELLO`→`WORLD`; `k64_net_tcp_retx_test` ACK'siz RTO tetikleme.


### 8.21 seccomp cBPF genişletmesi + LSM görev-domeni (3F++/3D++)
- seccomp: `JA` ileri atlama (pc+1+k), `END` sonlandırıcı, `JMP_LT/LE`, `LD_IMM`, `ALU_SUB/XOR/MUL/LSH/RSH/NEG`; shift>=32 güvenli 0; validator sınır/aksiyon/son-RET-veya-END denetimi.
- LSM: kural `{label[32], prefix[64], ops, allow}`; etiketli kural yalnız `lsm_get_domain()` eşleşince, skor = prefix_len*2 + (label?1:0), eşitlikte deny. `task.lsm_label[32]` fork/clone mirası; `syscall_handler` her syscall'da `lsm_set_domain(task->lsm_label)`. Syscalls 203/204 (root).


### 8.22 32-bit TCP CUBIC/ECN/SACK (5.2i)
- `frame_build_ex` opsiyon + `ip_ecn`; SYN/SYN-ACK `[MSS 1460][SACK permitted][NOP,NOP]`; `tcp_parse_opts` MSS/SACK-permitted/SACK bloklarını işler.
- SACK: sıra dışı veri `ooo_left/right` + ACK'te kind8 len10 SACK bloğu; sıra içi veri OOO bloğunu kapatır.
- ECN: SYN `ECE|CWR`, SYN-ACK `ECE`; gelen CE → `ecn_ce_count++` + `ece_pending` → ACK `ECE`; peer ECE → `tcp_cong_event` + `CWR`; peer CWR → `ece_pending=0`.
- CUBIC: `tcp_cbrt`, `tcp_cong_event` (beta=0.7, K), `tcp_cubic_grow` (W(t)); slow start cwnd<ssthresh altında korunur; 3 dupACK → cong_event + fast retransmit.


### 8.23 seccomp son opcode'lar + LSM rol:tip (3F+++/3D+++)
- seccomp: `ALU_DIV/MOD` (k=0 reddi), `ALU_ARSH`; `JA` k işaretli 32-bit göreli ofset (ileri/geri), `SECCOMP_MAX_STEPS=1024` ile döngü güvenliği; validator hedef sınırı.
- LSM: `lsm_domain_spec(rule_label, current_domain)`: düz etiket tam eşleşme (spec 4), `role:type` için rol/tip parçaları, `*` joker; spec tam 4 / tek joker 2 / çift joker 1; kural skoru `prefix_len*8 + spec`, eşitlikte deny. `SYS_LSM_CONTEXT(role,type)` task lsm_label'a `"role:type"` yazar; fork/clone miras.


### 8.24 64-bit VFS-benzeri FS işlemleri (31U)
- Girdi düzeni: name[20], len u32, start u32, mode u32 (offset 28). `k64_fs_write` mode=0x81A4; `k64_fs_mkdir` adı `/` ile normalize edip mode=0x41ED; eski mode=0 girdiler 0644 kabul edilir.
- `k64_fs_stat(name, {size,mode,type})`; `k64_fs_unlink` tablo girdisini kaydırır; `k64_fs_list(prefix, buf, max)` doğrudan çocukları `ad\n` listeler.
- Syscall 20 fs_unlink, 21 fs_stat, 22 fs_mkdir, 23 fs_list; kullanıcı pointer doğrulamaları; kernel ve ring3 testleri.


### 8.25 64-bit SMP AP boot (31V)
- loader64: UEFI ConfigurationTable ACPI GUID → RSDP → XSDT/RSDT → MADT; enabled LAPIC (type0, flags bit0) `k64_bootinfo.lapic_ids[8]`.
- `aptramp64.s`: EFER LME+NYE (0x900), long-mode DS/ES/SS=0x10; blob 0x9000'e kopyalanır, slotlar `paging64_pml4_phys()` ve `&k64_ap_entry` ile yamanır; 0-2MB huge page executable (NX kaldırıldı).
- `k64_ap_entry`: LAPIC ID (0xFEE00020) → `k64_ap_stacks[id&3]` 16KB stack → `k64_ap_main` (online[id]=1, ap_seen++, cli;hlt).
- BSP: LAPIC SVR=0x1FF; her AP için INIT assert (0xC500), 10ms, INIT deassert (0x8500), SIPI 0x09, SIPI 0x09; timer tick ile 500ms bekleme; online==hedef doğrulaması.


### 8.26 64-bit AP per-CPU GDT/TSS + iş döngüsü (31W)
- `k64_ap_gdt_tab[4][7]` / `k64_ap_tss_tab[4]`: her AP için ayrı GDT (0x08/0x10/0x18-0x20 TSS/0x28/0x30 user) ve TSS (rsp0 = `k64_ap_stacks[slot]` 16KB tepe, iomap=104). AP `lgdt`, segment reload, `ltr 0x18`, `sgdt`/`str` doğrulaması → `k64_ap_cpu_ok`.
- AP döngüsü: `k64_ap_jobs[slot] > k64_ap_done[slot]` iken atomik `k64_ap_job_total++` + `done++`; sürekli `k64_ap_work[slot]++` + `pause`.
- BSP: online sonrası her AP'ye `2+(i&1)` iş atar, 500ms içinde done/cpu_ok/work ve toplam atomik sayacı doğrular.


### 8.27 AP LAPIC timer + kesintili iş döngüsü (31X)
- `idt64.c`: vektör 0x40 → `k64_ap_timer_stub`; `idt64_reload()` AP'de IDTR yükler.
- `k64_ap_timer_stub`: 15 GPR + 16-hizalı çağrı; `k64_ap_timer_handler` LAPIC ID ile `k64_ap_ticks[slot]++`, LAPIC EOI 0xB0.
- AP `k64_ap_main`: `idt64_reload()`, SVR=0x1FF, divide 16, LVT Timer periodic `0x20040`, initial count 500000, `sti`; iş döngüsü timer kesintisiyle preempt edilebilir.
- BSP `k64_ap_ticks[slot]>0` doğrulaması; `-smp2` ve `-smp4` PASS.


### 8.28 AP context switch + ring3 kullanıcı görevi (31Y/31Z)
- `k64_ctx_switch`: push rbx/rbp/r12-r15; *old_rsp=rsp; rsp=new_rsp; pop; ret. `k64_ap_worker_entry`: stack 16-hizalama + LAPIC ID→`k64_ap_worker(slot)`.
- Her AP `k64_ap_worker_stacks[slot]` 16KB başlangıç context'i; timer tick >=2 oldukça AP main ve worker ctx_switch ile döner; sayaçlar `k64_ap_main_switches`, `k64_ap_worker_runs`.
- `k64_ap_user_code_start`: `movl $0x40002000,%eax; addl $1,(%rax); jmp`; BSP ayrı frame'lere kopyalayıp `0x40003000` RO+X, `0x40002000` RW+NX eşler. `k64_ap_launch_user` AP'yi `k64_enter_user(0x40003000,0x40002000)` ile ring3'e sokar; AP TSS.rsp0 AP IRQ stack'i olarak kullanılır, timer IRQ `iretq` ile CPL3'e döner.


### 8.29 64-bit dosya izin zorlaması (31AA)
- `k64_uid`/`k64_gid` (varsayılan 0) `getuid/getgid` tarafından döndürülür; `setuid(24)`/`setgid(25)` yalnız uid=0 iken çalışır. `fs_chmod(26)` yalnız root, 0777 dışı bitleri reddeder, tür bitlerini (S_IFREG 0x8000 / S_IFDIR 0x4000) korur ve süperbloğu ATA'ya yazar.
- `k64_fs_perm(mode, need)`: uid=0 → izin; dizin → okuma+exec (5); dosya → `mode & 7` other bitleri (read=4, write=2). `fs_write` mevcut mode'u korur, dizine yazmayı reddeder; `fs_read` dizini reddeder, read bitini denetler; `fs_unlink`/`fs_mkdir` root-only.
- Ring3 testi: root `/kperm` 0644 oluşturur, `setuid(1000)` sonrası read başarılı; write/unlink/mkdir/chmod `-1`. Test başarısında `K64-RING3-SYSCALL-OK` yazılır; başarısızlıkta 1f dalı tetiklenir.


### 8.30 64-bit ağaç yapılı VFS (31AB)
- Disk: LBA4 superblock (`C64FS002`, count@8); LBA5-7 metadata 3 sektör (1536B) = 32 giriş × 40B: `name[16]`, `len@16`, `start@20`, `mode@24`, `parent@28`, `owner@32`, `group@36`. Veri LBA8+idx*4 (2KB). Giriş 0 kök `/`.
- Yol: `k64_fs_lookup` bileşenleri çözer ve her ara dizinde exec (1) denetler; `k64_fs_split` parent + son bileşen; `.`/`..` reddi; `k64_fs_list` yalnız parent==dizin çocuklarını listeler.
- İzinler: `k64_fs_access(e,want)` root bypass; uid==owner → `(mode>>6)&7`, gid==group → `(mode>>3)&7`, aksi `mode&7`. Yeni dosya/dizin parent wx (3); unlink/rename parent wx; mkdir/unlink/rmdir/rename parent write+exec; chmod owner veya root; chown root.
- Ağaç işlemleri: `k64_fs_rename` parent/name günceller, dizin döngüsünü engeller; `k64_fs_rmdir` boş dizini kaldırır; `remove_raw` indeks kaydırırken tüm parent referanslarını düzeltir. `fs_stat` out[5]={len,mode,type,owner,group}.


### 8.31 64-bit USB xHCI temel sürücüsü (31AC)
- **4GB üstü MMIO** (`paging64.c`): `paging64_map_mmio` `phys>=4GB` için `p64_mmio_hi_pdpt[4]` / `p64_mmio_hi_pd[8]` havuzu; `pml4i==0` → mevcut `p64_pdpt` (PML4[0] korunur), diğer PML4 indeksleri için ayrı PDPT/PD; 2MB huge PCD+PWT+NX; CR3 reload.
- **xHCI** (`kernel64.c`): PCI class `0x0C0330`, BAR0 32/64-bit, `paging64_map_mmio(base,0x10000)`; `CAPLENGTH/HCSPARAMS1/HCCPARAMS1/DBOFF/RTSOFF`; USBCMD stop+HCHalted, HCRST+CNR, CONFIG MaxSlotsEn, DCBAAP/CRCR/ERSTSZ/ERSTBA/ERDP, RUN. Statik 4K hizalı DCBAA, input/output context, komut ringi (256 TRB), event ringi (256 TRB)+ERST, EP0 ringi (256 TRB), 256B descriptor buffer; opsiyonel scratchpad frame'leri.
- **Akış**: port PP/CCS/change-clear/PR reset/speed; Enable Slot (type 9) → slot ID; input context slot (speed<<20, port<<16, Context Entries=1) + EP0 (`(maxp<<16)|(4<<3)|(3<<1)`, deq=`ep0_ring|1`); Address Device (type 11); Setup/Data/Status TRB ile GET_DESCRIPTOR(Device,18B); transfer event (type 32) tamamlanma kodu ve VID/PID/class.
- **Test**: `qemu-xhci` + `usb-kbd` ile `ports=8 port=5 speed=3 vid=0x0627 pid=0x0001`; xHCI yokken `[SKIP]`.


### 8.32 64-bit C kullanıcı kütüphanesi (31AD)
- Kaynak: `include/user64/charos64.h`, `user/lib64/ulib64.c`, `user/lib64/ulibtest.c`, `user/lib64/user64.ld`. Derleme: `-ffreestanding -fno-pie -O2 -mno-sse -mno-red-zone -nostdlib`; `build/user64/lib64test.bin` (3830B) → `kernel/arch/x86_64/userlib64_blob.S` `.incbin` → `k64_ulib_blob_start/end` (kernel `.rodata64`).
- ABI: `u_syscall3(nr,a,b,c)` inline asm (`rax/rdi/rsi/rdx`, `syscall`, clobber rcx/r11). Paket: tüm 0..29 syscall sarmalayıcıları, `struct u_stat64 {len,mode,type,owner,group}`, string/bellek/utoa/basit seri çıktı; `memcpy/memset/memcmp/strlen/strcmp` freestanding sembolleri.
- Yükleme: kernel blob sayfalarını pmm64 frame'lere kopyalayıp `0x40004000`'dan itibaren RO+X eşler, stack `0x40001000` sayfası, `k64_enter_user(0x40004000, 0x40002000)`; `k64_user_wrote==10` (`ULIB64-OK\n`) ve exit status 0 doğrulanır; `/ulib` test dizini temizlenir. Kullanıcı pointer doğrulaması write/read/blk/net için `0x40000000..0x40200000`.


### 8.33 USB HID boot klavye sınıf sürücüsü (31AE)
- EP0 kontrol yardımcısı `k64_xhci_ctrl`: setup (IDT=1, TRT 0/2/3, CH=1), opsiyonel data (DIR_IN), status (IOC; no-data IN'de DIR_IN, veri IN'de OUT) TRB'leri; EP0 producer `ep0_idx/ep0_cycle` ring üzerinde ilerler.
- Enumeration: Device (18B) → Config (9B + wTotalLength) → HID interface (class 0x03/sub 1/proto 1) + HID descriptor (0x21, report tip 0x22 len 63) + interrupt IN EP 0x81 maxp 8; SET_CONFIGURATION(1); GET_DESCRIPTOR(Report,0x2200) (usage page 0x05); SET_PROTOCOL(boot=0).
- Configure Endpoint input context: ICC (add=slot|DCI3), Slot Context (speed/port, Context Entries=3), EP context at `32*(dci+1)` = 128: interval, `ep_info2=(maxp<<16)|(7<<3)|(3<<1)`, deq=`int_ring|1`, tx_info avg 8. Interrupt ring 32 TRB; Normal TRB type1 IOC cycle1 length=maxp, doorbell DB[slot]=3; transfer event type32 code1 slot1 ep3; HID report byte2..7 keycode.
- QMP/`tests/host/qmp_sendkey.py` ile 'a' tuşu keycode 0x04 olarak okunur.


### 8.34 Stateful seccomp BPF map'leri (3F+++)
- `seccomp_maps[8]`: `{used, kind ARRAY|HASH, max_entries<=16, count, entries[16]{used,key,value}}`; API `seccomp_map_create/lookup/update/delete/erase/count/kind/max_entries`, `seccomp_maps_reset`.
- Bytecode: `MAP_LOOKUP(0x70)` X=key/k=map id → A=value (hash yoksa 0), `MAP_UPDATE(0x71)` map[k][X]=A, `MAP_DELETE(0x72)`, `MAP_ERASE(0x73)`; static validate `k<8`; runtime geçersiz map/anahtar/dolu hash → çalışma hatası (syscall KILL).
- Syscalls 206 `SECCOMP_MAP_CREATE`, 207 `SECCOMP_MAP_SET`, 208 `SECCOMP_MAP_GET` (kullanıcı u32 çıkış); `syscall_init` deposunu sıfırlar; `doc.c` ABI tablosu 206-208.
- Stateful test: per-syscall hash sayacı (`LD_NR; ST; LDX_MEM; MAP_LOOKUP; ALU_ADD; MAP_UPDATE; JMP_GE`) ile GETTICKS ilk 2 çağrı ALLOW, sonraki 2 DENY; map[0] == 4 fork sonrası parent tarafından doğrulanır.


### 8.35 LSM bağlam geçişi + MLS ve seccomp notify/trace (3D++++/3F++++)
- Geçiş tablosu: `transitions[16] {from, prefix, to, ops}`; `lsm_add_transition` (from jokerli rol:tip destekler), `lsm_transition` en uzun önek + en özel bağlamı seçer, `current_domain`'i `to` yapar; `sys_sys_exec` başarılı exec'te `LSM_OP_EXEC` geçişini uygular ve `task->lsm_label`'ı günceller; `SYS_LSM_TRANS_APPLY` açık uygulama sağlar.
- MLS: `mls_labels[16] {prefix, level(0..15), cats(16-bit)}`; `mls_allows`: READ/EXEC için `cur_level >= obj_level && (cur_cats & obj_cats)==obj_cats`; WRITE/CREATE/DELETE/MOUNT için `cur_level <= obj_level && (cur_cats & ~obj_cats)==0`; en uzun önek etiketi; etiketsiz yolda kısıt yok; `mls_denies` audit; task `mls_level/mls_cats` fork/clone mirası ve syscall girişinde yüklenir.
- Seccomp olay kuyruğu: `seccomp_evq[16] {kind(0 notify/1 trace), nr, args[3], pid}`; `SECCOMP_ACT_NOTIFY/TRACE` kaydeder ve `-ENOSYS(-38)` döner; `SYS_SECCOMP_EVENT_GET(213)` uout=0'da sayı, değilse FIFO'dan bir olay kopyalar (1/0/-1).


### 8.36 USB mass storage BOT/SCSI + EHCI temel (31AF)
- xHCI storage: config parse interface 0x08/0x06/0x50; bulk OUT/IN endpoint DCI'leri; `k64_ms_fill_ep` EP type 2/6 + maxp + deq ring|1; Configure Endpoint; 32 TRB bulk ringleri; `k64_xhci_ms_bulk` Normal TRB+IOC + DB[slot]=DCI, endpoint transfer event; CBW `0x43425355` + tag + data len + flags + CDB; CSW `0x53425355` + tag + status; INQUIRY/READ CAPACITY/READ10/WRITE10/SYNC CACHE; QEMU disk LBA0/LBA1 testi.
- EHCI: PCI class 0x0C0320, BAR0 32-bit MMIO; CAPLENGTH/HCSPARAMS ports; USBCMD stop/HCRESET/RUN (RUN|PSE|ASE), periodic terminate list + dummy async QH, USBINTR=0, CONFIGFLAG=1; PORTSC power/change temizleme/PR reset (QEMU'da PR yazımla temizleme fallback), PE=1 HS speed=2; `k64_ehci_probe` + `k64_ehci_scan_ports`.


### 8.37 32-bit TCP SACK/ECN/RTO genişletmesi (5.2j)
- RX OOO: `struct tcp_ooo_seg ooo[8] {used,seq,len,data[TCP_MSS]}`; `tcp_ooo_add` kapsama/örtüşme temizliği; `tcp_ooo_drain` in-order boşluk sonrası rbuf'a sıralı teslim; `tcp_build_sack` sıralama+birleştirme+4 blok sınırı; SACK option `kind=8,len=2+8n` + NOP padding.
- TX skor tahtası: `struct tcp_txseg txsegs[8] {used,flags,sacked,rex_count,len,seq,deadline,data[MSS]}`; `tcp_parse_opts` kind 8 tüm blokları `sack_peer_left/right[4]`'e yazar ve `tcp_txseg_mark_sacked` çağırır; `tcp_txseg_ack` kümülatif/kısmi ACK temizler; 3. dupack'ta `tcp_cong_event` + `tcp_txseg_first_unsacked(only_fresh)` retransmit; sonraki dupack/partial ACK sıradaki kayıp segmenti Retransmit eder; RTO en eski ACK'siz segment için `tcp_txseg_retransmit` + `rto << min(rex_count,4)`.
- ECN: `tcp_send_seg_at` yeni paketlerde `ip_ecn=2` (ECT(0)), retransmisyonlarda 0; CE→ECE yankısı CWR data gelene kadar; ECE→tek `tcp_cong_event` + `cwr_pending`, CWR data gönderilince `ecn_reacted=0`.


### 8.38 EHCI async QH/qTD kontrol transferi + enumerasyon (31AG)
- `k64_ehci_qh` (48B) ve `k64_ehci_qtd` (32B) 32B hizalı; QH ep_char: devaddr, speed=2 (HS), DTC/H, maxp=64, Control flag; ep_cap=0; qTD token: PID (SETUP=2, IN=1, OUT=0), err count=3, length<<16, DATA toggle, Active 0x80, IOC.
- `k64_ehci_ctrl_xfer(devaddr,bm,req,val,idx,len,data_in,data)`: setup qTD → opsiyonel data qTD → status qTD (IN veri için OUT, diğer IN); `ASYNCLISTADDR` QH'a yazılır; status qTD Active temizlenmesi/0x7e hata maskesi beklenir.
- `k64_ehci_enum_test`: addr0 GET_DESCRIPTOR(Device,18B) → VID/PID; SET_ADDRESS(1); addr1 GET_DESCRIPTOR(Config,9B) → bLength/bDescriptorType/wTotalLength=34.


### 8.39 64-bit task tablosu + AP preemptive scheduler + AP syscall (31AH)
- `struct k64_irq_frame` (15 GPR + rip/cs/rflags/rsp/ss) AP timer stub'ı tarafından `k64_ap_timer_irq`'e geçirilir; `struct k64_task64 k64_tasks[8]` (state, cpu_slot, pid, code/data/stack tabanları, ctx, switches/ticks/syscalls). Online AP başına 2 görev; her göreve ayrı kod/veri/yığın sayfaları `0x40040000+idx*0x4000` eşlenir.
- `k64_ap_timer_irq`: LAPIC ID slotu; ring3 kesmede aktif görev ctx kaydedilir, `K64_TASK_QUANTUM=3` sonrası aynı slotta ready sıradaki görev frame'i yüklenir; ilk kesmede eski AP ring3 kodu bırakılır.
- `k64_pcpu_sys[4]` 256B per-CPU syscall alanı (RAX..R15, user_rsp, kernel_rsp/rip, syscall_rsp_top, exit/wrote); `k64_syscall_stub` LAPIC ID ile alan seçer, 3 geçici push sonrası orijinal user RSP'yi saklar, per-CPU stack'e geçer; sysretq tüm GPR/RCX/R11/RSP'yi geri yükler. AP'lerde `syscall64_init` çağrılır.
- `k64_task_ptr_ok`: AP görevinde syscall buffer'ı yalnız görevin kod/veri/yığın aralığında olabilir; `k64_sched_user_code` getpid/getrandom(+izolasyon çağrısı)/yield döngüsü çalıştırır.


### 8.40 Per-task CR3 adres alanı izolasyonu (31AI)
- `paging64_create_cr3`: 4 frame (PML4/PDPT/PD/PT); PML4 ve PDPT çekirdek girişleri kopyalanır (PDPT[0]=low RAM, [2]=MMIO, [3]=high/LAPIC; üst PML4 MMIO girişleri); PDPT[1] göreve özel PD'ye, PD[0] göreve özel boş PT'ye işaret eder. `paging64_map_user_page_cr3` görev PT'sine 4KB kullanıcı sayfası yazar; `paging64_cr3_maps` 4 seviyeyi yürüyerek VA eşlemesini doğrular.
- `struct k64_task64` `cr3` + fiziksel sayfa adresleri; scheduler görev sayfalarını yalnız kendi CR3'üne eşler; `k64_ap_timer_irq` frame yükledikten sonra `mov cr3, next->cr3`; BSP ortak PML4'ünde görev sayfaları bulunmaz.
- Test: her CR3 yalnız kendi code/data/stack VA'larını eşler; diğer görevlerin ve BSP 0x40000000 sayfası yoktur; CR3'ler benzersiz; yabancı adres getrandom denemesi -1 döner.


### 8.41 EHCI bulk qTD + BOT/SCSI mass storage (31AJ)
- Config descriptor ayrıştırması (class 8/subclass 6/protocol 0x50) bulk OUT/IN endpoint ve maxp'yi çıkarır; `k64_ehci_bulk_xfer` async QH (`ep_char` addr/endpoint/EPS/DTC/H/maxp, `C=0`) ve qTD (`PID IN/OUT`, DATA toggle, IOC, active, hata bits) ile 512B'a kadar transfer yapar.
- `k64_ehci_bot_cbw/csw` alanlarıyla CBW(31B)-veri-CSW(13B) BOT akışı; CBW/CSW magic (`USBC`/`USBS`), tag ve status kontrolü; INQUIRY, READ CAPACITY(10), READ10, WRITE10, SYNC CACHE komutları; LBA1 pattern yazılıp geri okunarak kalıcılık doğrulanır.

### 8.42 EHCI periyodik QH + interrupt IN qTD HID boot klavye (31AK)
- HID arayüzü (class 3/subclass 1/protocol 1) ve interrupt IN endpoint (`0x81`, maxp 8, bInterval) config descriptor'dan alınır; `SET_CONFIGURATION` + `SET_PROTOCOL(boot)` yapılır.
- `k64_ehci_periodic[1024]` frame listesi interval aralığında QH'e (`|2` QH tipi) bağlanır; QH `H=0`, `DTC=1`, `EPS` PORTSC PSPD'den, `S-mask=1`; qTD `PID=IN`, DATA toggle, IOC, active. `k64_ehci_int_wait_key` tamamlanan raporu byte 2..maxp-1 arasında tarar, boş raporda toggle çevirip qTD'yi yeniden kurar.
- QMP `input-send-event` ile `a` gönderilince HID boot report keycode `0x04` okunur; tek QH/tek qTD, hub/TT ve isochronous yoktur.


### 8.43 AP scheduler exit/zombie + bloklayan waitpid (31AL)
- `struct k64_task64` durumlari: `READY(1)`, `RUNNING(2)`, `ZOMBIE(3)`, `BLOCKED(4)`. Her CPU'da gorev ciftleri: cift indeks ebeveyn (`data[5]=0`, `data[6]=hedef cocuk PID`), tek indeks cocuk (`data[5]=1`, `data[6]=exit kodu`). Cocuk `data[6]` degeriyle `exit(42)` yapar; ebeveyn `waitpid(child_pid, &data[10], 0)` cagirir.
- `k64_sys_waitpid_fn`: cocuk yoksa ebeveyni `BLOCKED` yapar, `k64_sched_save_sys_ctx` ile `ctx.rip = PCPU_RCX` (SYSCALL sonrasi RIP), GPR'ler ve `user_rsp` kaydedilir; `PCPU_RESCHED_FLAG` set edilir. Syscall stub `k64_sched_syscall_switch` cagirir; bu fonksiyon hazir gorevi secer, CR3'u degistirir ve `k64_sched_sys_frame[slot]` iret frame'ini dondurur; stub `iretq` ile yeni goreve girer.
- Cocuk `exit` cagirinca `k64_sys_exit_fn` gorevi `ZOMBIE` + `exit_code=42` yapar, `parent` gorevi `READY` durumuna alir, `parent->ctx.rax = child_pid` ve `wait_status_ptr` gorev fiziksel veri sayfasina (`k64_task_write_u32`) status yazar. Ebeveyn syscall sonrasi kaldigi yerden devam eder; `blocks/wakes` sayaclari ve zombie durumu BSP tarafindan dogrulanir.
- `lib64`: `SYS_WAITPID=30`, `u_waitpid(pid, status, options)`. Sinirlar: zombie reap/yeniden kullanim yok, WNOHANG yok, sinyal/exit grubu yok, AP sleep blocking degil.


### 8.44 WNOHANG + çoklu çocuk + zombie reap (31AM)
- `K64_MAX_TASKS=16`, her AP'de 3 görev: ebeveyn (`idx%3==0`), çocuk1 (rol 1, 20 tur -> `exit(42)`), çocuk2 (rol 2, 10 tur -> `exit(43)`). Ebeveyn `data[6]`/`data[7]` çocuk PID'leri; çocuklar `data[6]` exit kodu. `-smp2` 3, `-smp4` 9 görev.
- `k64_sys_waitpid_fn`: `options & ~1` reddedilir; `WNOHANG`: eşleşen çocuk yoksa `-1`, varsa ama zombie değilse `0`, zombie varsa status yazılıp reap edilip PID döner. `pid==0 || pid==-1` tüm çocuklar; aksi halde PID eşleşmesi. Eşleşen çocuk yoksa bloklamadan `-1` (ECHILD).
- `k64_task_reap`: `state=FREE`, `used=0`, `cr3=0`, `code/data/stack_phys=0`; `paging64_free_cr3` göreve özel 4 sayfa tablosu frame'ini, reap kullanıcı sayfalarını `pmm64_free_frame` ile geri verir (atomik bit temizleme/sayaç). Bloklayan waitpid uyanışında `reap_pending` çocuğu `k64_sched_syscall_switch` içinde yeni ebeveyn CR3'ü yüklendikten sonra reap edilir.
- Kullanıcı testi: `WNOHANG(c1)=0`; bloklayan `waitpid(c1)=PID+42`; `WNOHANG(c2)=PID+43` (çocuk2 daha önce exit etmiş zombie); reap sonrası `waitpid(c1)=-1`; `waitpid(-1,WNOHANG)=-1`. BSP `zombies=0`, `zcreated`, `reaped`, `blocks`, CR3 izolasyonu ve boşaltılmış frame alanlarını doğrular.


### 8.45 VFS POSIX ACL + syscall 214/215 (1.4)
- `struct vfs_inode` içinde `acl_count` + `acl[VFS_ACL_MAX=8]` (`struct vfs_acl_entry { tag, id, perm }`); `vfs_acl_set/get/clear` doğrulaması: USER_OBJ/GROUP_OBJ/OTHER zorunlu, named USER/GROUP varsa MASK zorunlu, duplicate/geçersiz tag/perm bit/count reddi.
- `vfs_can`: root muaf; ACL yoksa mode bitleri; ACL varsa owner (USER_OBJ, MASK'siz) -> named USER (MASK'li) -> owning/named GROUP (GROUP_OBJ + eşleşen GROUP birleşimi, MASK'li) -> OTHER. `vfs_acl_clear` sonrası mode davranışı geri döner.
- `SYS_VACL_SET=214(path, entries, count)` owner/root + LSM write, `SYS_VACL_GET=215(path, out, max_entries)` read/owner/root; 12B girişler user bellek doğrulamalı kopya ile taşınır. `doc.c` 214/215 belgeleri.
- chfs_vfs/diskfs_vfs yeni inode'da ACL'i sıfırlar, unlink/rmdir sonrası o yolun ACL'ini temizler. ACL RAM'de inode başına tutulur; kalıcı disk depolama/default ACL/xattr yoktur.
- Doğrulama: `test-vfscore` 86 pass (ACL set/get/mask/owner/group/other/hatali girdi/open/clear), BIOS QEMU userprog `[1.4] VFS ACL [PASS]` + PASS=160 FAIL=0, `make check` tüm host testleri PASS.


### 8.46 Diskfs kalıcı ACL zinciri + journal callback (1.4b)
- `struct dfs_super` sonuna `acl_lba` (ve `reserved2`) eklendi; eski formatlarda sıfır olduğu için geriye uyumlu. ACL sektörü 512B: 16B başlık (`magic=ACL1`, `next`, `used`, reserved) + 4×92B kayıt (`path[24]`, `count`, `pad[3]`, 8×8B kompakt entry `{tag u8, perm u8, pad u16, id u32}`). Zincir dolunca `balloc` + yeni sektör başı `next=old acl_lba`, `sb.acl_lba=new`.
- `df_acl_set/get/clear`: path/entry doğrulaması; `count=0` kaydı siler; güncelleme/ekleme `journal_start(4,lba,1,0)` -> `dwrite` -> `journal_commit`; süper blok güncellemesi de aynı akışta. `df_check` zinciri gezer (magic, bitmap, döngü, kayıt tag/perm/path) ve ACL sektörlerini `refcount`'a ekleyerek `marked == refcount` denetimi yapar.
- `vfs_inode_ops` sonuna `acl_set` callback eklendi; `vfs_acl_set/clear` doğrulama sonrası callback'i çağırır, diskfs adaptörü `df_acl_set`'e yazar. `dfs_vnode_for` her lookup/create'ta `df_acl_get` ile ACL'i yükler; create/mkdir/unlink/rmdir disk+vnode ACL'ini temizler. chFS ramfs olduğu için callback yoktur (ACL RAM'de).
- Doğrulama: `test-diskfsvfs` 59 pass (kalıcı set/get, remount, 2 sektörlü zincir, `df_check`/`diskfs_recover`), `test-vfscore` 86 pass, QEMU userprog `[1.4] VFS ACL [PASS]` (chFS + /disk).


### 8.47 Bloklayan seccomp supervisor (3F+++++)
- `kernel/process/seccomp.c`: 16 slotluk `seccomp_super_slot` kuyruğu (`id` artan, durum `1=pending/2=delivered/3=replied`), `struct seccomp_super_event {id,kind,nr,args[3],pid}` (28B); `seccomp_super_next` en eski pending olayı teslim eder, `reply` action/value yazar, `result` tracee tarafından sorgulanır, `consume` slotu boşaltır. Eski `seccomp_event_*` FIFO'su ayrı kalır.
- `struct task` yeni alanlar: `seccomp_wait_id` (tracee bloklu olay id'si), `seccomp_evwait` (supervisor WAIT bloklu). `SYS_SECCOMP_SUPERVISOR=216` root modu açar/kapatır; `SYS_SECCOMP_EVENT_WAIT=217` supervisor'ı `task_lock` altında `TASK_BLOCKED` yapıp `schedule()` eder, olay kaydında `seccomp_wake_supervisors_locked` uyandırır; `SYS_SECCOMP_EVENT_REPLY=218` root yanıtı yazar ve `seccomp_wait_id` eşleşen tracee'yi `TASK_READY` yapar.
- `syscall_handler` NOTIFY/TRACE: supervisor modu açıkken `seccomp_blocking_tracee` olay kaydeder, `task_lock` altında sonuç hazır değilse `TASK_BLOCKED` + `seccomp_wait_id=id`, `schedule()`; uyanınca `seccomp_super_result/consume`. `ALLOW` normal syscall'a devam, `ERRNO` `-value`, `RETVAL` ham `value` döner. Mod kapalıyken eski FIFO + `-ENOSYS` davranışı korunur.
- Sınır: mod global/root, listener fd yok, tracee blokluyken sinyal iptali yok, ptrace register/memory/single-step erişimi yok.


### 8.48 Per-task listener, olay iptali ve ptrace register/memory/single-step (3F+++++ genişletme)
- `struct task` yeni alanlar: `seccomp_listener` (supervisor pid; 0=global), `ptrace_ss` (TF tek adım), `seccomp_regs` (bloklu tracee'nin `struct registers*` çerçevesi). `seccomp_super_slot` içine `listener` eklendi; `seccomp_super_record_for`/`next_for`/`listener_of`/`abort`. `SYS_SECCOMP_ATTACH=219(tracee_pid)` root hedefin listener'ını ayarlar; `EVENT_WAIT` yalnız listener=0 veya kendi pid'ine ait olayları teslim eder, `EVENT_REPLY`/`EVENT_CANCEL` listener eşleşmesini denetler.
- `SYS_SECCOMP_EVENT_CANCEL=220(id)` pending/delivered slotu `seccomp_super_abort` ile kaldırır, `seccomp_wait_id` eşleşen tracee'yi `TASK_READY` yapar; tracee blocking döngüsü `result<0` veya sinyal pending durumunda `SECCOMP_SUPER_ERRNO/EINTR(4)` döner (`-4`).
- Ptrace syscall'ları (221-225): `GETREGS/SETREGS` `t->seccomp_regs` üzerinde 64B çerçeve; `PEEKDATA/POKEDATA` `paging_get_pte64_in_space(t->cr3, ...)` + `paging_scratch_phys`; yazma sırasında COW/RO sayfa için `pmm_get_ref`, yeni frame kopyası, `pmm_dec_ref`, `paging_map_in_space` ile CoW kırılır. `SINGLESTEP` EFLAGS.TF set eder; reply sonrası ilk kullanıcı talimatından sonra `#DB` `isr_handler` içinde `seccomp_ptrace_dbg`'e girer, TF temizlenir, `kind=1 nr=SECCOMP_EVENT_SINGLESTEP args[0]=eip` olayı kaydedilip tracee tekrar bloklanır; supervisor ALLOW/ERRNO/RETVAL ile devam ettirir.
- Sınır: yalnız bloklu tracee üzerinde root/supervisor; 4B hizalı bellek erişimi; PTRACE_PEEKUSER/FPU/debug register/DR breakpoint yok; tek adımda TF bir kez temizlenir, otomatik çoklu adım yok; pending olayın tracee exit'inde otomatik temizliği yok.


### 8.49 AP scheduler bloklayan sleep + sinyal/EINTR + reparenting (31AN)
- `struct k64_task64`: `state=K64_TASK_SLEEPING(5)`, `sleeps/sleep_wakes/slept_ticks/sleep_start/sleep_until/sleep_ret`, `orphaned`, `signals_sent/signals_recv/sig_pending`. `K64_PARENT_INIT=-2`.
- `k64_sys_sleep_fn`: AP scheduler görevinde süre `k64_ap_ticks[slot]` tick'lerine çevrilir; `sleep_until`, `sleeps++`, `K64_TASK_SLEEPING`, `k64_sched_save_sys_ctx` (ctx.rax=0), `resched_flag=1`. `k64_ap_timer_irq` her tick'te `k64_sched_wake_sleepers(slot)` çağırır; süre dolan `READY`, `sleep_wakes++`, `slept_ticks += now - sleep_start`, `sleep_ret=0`, `ctx.rax=0`. Hazır görev yoksa `k64_sched_syscall_switch` `sti; hlt; cli` döngüsünde LAPIC tick bekler, uyanan görevi iretq ile başlatır.
- `k64_sys_kill_fn` (`SYS_KILL=31`): hedef `SLEEPING` ise `sleep_ret=-4`, `ctx.rax=-4 (-EINTR)`, `sleep_wakes++`, `READY`; `BLOCKED` ise `ctx.rax=-4`, `wakes++`, `READY`. Pending bit `sig_pending` görevde tutulur; handler/forced SIGKILL yok.
- `k64_sys_exit_fn`: çıkan ebeveynin yaşayan çocukları `parent=K64_PARENT_INIT`, `orphaned=1`, `k64_sched_reparents++`. `k64_sched_syscall_switch` yeni görev CR3'ünü yükledikten sonra eski gorev `ZOMBIE && orphaned` ise `k64_task_reap` + `k64_sched_orphan_reaps++` yapar. Test: 4 rol/AP (rol3 rol1'in çocuğu; rol1 exit(42) sonrası reparent; rol3 1000ms sleep sırasında ebeveyn SIGUSR1 -> -EINTR -> exit(44) -> auto-reap).
