#include <process/fork.h>
#include <process/task.h>
#include <process/cap.h>
#include <process/pipe.h>
#include <memory/paging.h>
#include <memory/mmap.h>
#include <memory/pae.h>
#include <memory/pmm.h>
#include <memory/kheap.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <string.h>
#include <core/isr.h>
#include <core/spinlock.h>

/* 13B: CoW Fork - parent PTE'leri RO+COW, child aynı frame'leri paylaşır, refcount++.
 * Demand paging için stack'in en üst sayfası dışındakiler lazy (fault'ta alloc). */

/* Bir VA aralığını (base, pages) CoW olarak çocuk address space'e kopyala.
 * Çocukta zaten eşlenmiş sayfalar atlanır: bölge/VMA/yığın pencereleri
 * çakışsa bile bir sayfa iki kez işlenmez (refcount şişmez). */
static void fork_cow_range(struct task* parent, uint32_t child_cr3,
                           uint32_t base, uint32_t pages) {
    uint32_t parent_cr3 = parent->cr3 ? parent->cr3 : paging_kernel_cr3();
    for (uint32_t i = 0; i < pages; i++) {
        uint32_t va = base + i * 0x1000u;
        uint32_t raw, frame, flags, new_flags;
        uint64_t raw64;
        if (paging_get_pte_raw_in_space(child_cr3, va) & PAGE_PRESENT) continue;
        raw64 = paging_get_pte64_in_space(parent_cr3, va);
        raw = pae_pte_low(raw64);
        if (!(raw & PAGE_PRESENT) || !(raw & PAGE_USER)) continue;
        frame = raw & 0xFFFFF000u;
        if (!frame) continue;
        flags = raw & 0xFFFu;
        if (!(flags & PAGE_RW) && !(flags & PAGE_COW)) {
            /* 3E W^X: salt-okunur (R+X) sayfa. CoW'e çevirme; aksi halde
             * çocuk metin sayfasına yazınca CoW kırılır ve W^X ihlal edilir.
             * Aynı frame'i RO olarak paylaş (pmm ref++). */
            new_flags = (flags | PAGE_PRESENT | PAGE_USER) & ~PAGE_RW;
            if (pae_pte_is_nx(raw64)) new_flags |= PAGE_NX;
            pmm_inc_ref(frame);
            paging_map_in_space(child_cr3, va, frame, new_flags);
            continue;
        }
        new_flags = ((flags | PAGE_COW) & ~PAGE_RW) | PAGE_PRESENT | PAGE_USER;
        if (pae_pte_is_nx(raw64)) new_flags |= PAGE_NX; /* 3E: NX koru */
        pmm_inc_ref(frame);
        paging_map_in_space(child_cr3, va, frame, new_flags);
        if (flags != (new_flags & 0xFFFu)) {
            paging_map_in_space(parent_cr3, va, frame, new_flags);
            paging_invalidate(va);
        }
    }
}

struct task* fork_task(struct registers* regs) {
    if (!regs) return 0;
    struct task* parent = task_current();
    if (!parent) return 0;
    if (!parent->cr3) {
        vga_puts("[12B] fork: parent has no cr3 (kernel task) - refused\n");
        serial_puts("[12B] fork: no cr3\n");
        return 0;
    }

    /* Boş child task (kernel stack + PID + listeye ekli) */
    struct task* child = task_prepare("fork_child");
    if (!child) return 0;

    /* Yeni address space */
    uint32_t child_cr3 = paging_create_space();
    if (!child_cr3) {
        task_discard(child); /* yarı kurulmuş çocuğu sızdırma */
        return 0;
    }
    child->cr3 = child_cr3;

    // 13B: CoW - parent ve child aynı frame'i paylaşır, PTE'ler RO+COW.
    // Bölgeleri (metadata) çocuğa kopyala, sonra tüm kullanıcı sayfalarını CoW
    // yap. Yalnızca user_regions taranmaz: talep üzerine büyüyen yığın sayfaları
    // ve mmap VMA'ları da taranır (aksi halde fork sonrası çocukta eksik
    // sayfalar kalıyordu; örn. demand yığın sayfası 0x13FF000).
    for (int r = 0; r < parent->user_region_count; r++) {
        uint32_t base  = parent->user_regions[r].base;
        uint32_t pages = parent->user_regions[r].pages;
        task_add_region(child, base, pages);
        fork_cow_range(parent, child_cr3, base, pages);
    }
    for (struct vm_area* v = parent->vmas; v; v = v->next) {
        if (v->end > v->start)
            fork_cow_range(parent, child_cr3, v->start,
                           (v->end - v->start + 0xFFFu) / 0x1000u);
    }
    if (parent->user_stack_addr >= 0x101000u) {
        /* Yığın aşağı büyür: kullanıcı yığın tepesinin altındaki 1MB pencere
         * (page_fault_handler'daki in_stack koşuluyla aynı). */
        uint32_t lo = parent->user_stack_addr - 0x100000u;
        if (lo < 0x100000u) lo = 0x100000u;
        lo &= ~0xFFFu;
        fork_cow_range(parent, child_cr3, lo,
                       (parent->user_stack_addr - lo + 0xFFFu) / 0x1000u);
    }

    fd_table_copy(child, parent);
    child->parent_pid = parent->pid;
    child->uid = parent->uid; /* 14E: kimlik miras */
    child->gid = parent->gid;
    child->caps = parent->caps; /* 22.4: yetki mirası (önceden memset ile sıfırlanıyordu) */
    for (int i = 0; i < SB_MASK_WORDS; i++) /* 23.4: sandbox mirası */
        child->sb_mask[i] = parent->sb_mask[i];
    child->sb_on = parent->sb_on;
    child->seccomp_on = parent->seccomp_on;
    child->seccomp_len = parent->seccomp_len;
    for (int i = 0; i < parent->seccomp_len && i < SECCOMP_MAX_INSNS; i++)
        child->seccomp_prog[i] = parent->seccomp_prog[i];
    for (int i = 0; i < 32; i++) child->lsm_label[i] = parent->lsm_label[i];
    child->mls_level = parent->mls_level;
    child->mls_cats = parent->mls_cats;
    child->user_stack_base = parent->user_stack_base; /* 3G: ASLR yigin tabani */
    child->brk_base = parent->brk_base; /* 14A: heap miras (sayfalar CoW) */
    child->brk_cur = parent->brk_cur;
    child->user_tls = parent->user_tls; /* 15C: TLS tabanı miras */
    child->mnt_ns = parent->mnt_ns;     /* 1.2: mount namespace miras */
    // 13C: VMA listesini kopyala (shared/private için CoW)
    child->vmas = 0;
    struct vm_area* cur_vma = parent->vmas;
    struct vm_area** child_tail = &child->vmas;
    while (cur_vma) {
        struct vm_area* n = (struct vm_area*)kmalloc(sizeof(struct vm_area));
        if (!n) break;
        *n = *cur_vma;
        n->next = 0;
        // MAP_SHARED ise aynı VMA'yı paylaş, Private ise CoW (zaten PTE CoW)
        *child_tail = n;
        child_tail = &n->next;
        cur_vma = cur_vma->next;
    }
    child->priority = parent->priority;
    child->ticks_left = parent->ticks_left;

    /* User register state: int 0x80 trap frame'den */
    child->user_eip    = regs->eip;
    child->user_esp    = regs->useresp;
    /* H1 FIX: trap eflags'ı ham kopyalama! TF (single-step), DF, IOPL, NT
     * gibi sistem bitleri çocuğa sızarsa ilk user komutunda #DB (int 1,
     * loglarda efl=0x3FD2) atar. Durum bitlerini koru (CF/PF/AF/ZF/SF/OF),
     * TF/DF/IOPL/NT'yi temizle, IF'yi zorla aç. (exec/clone zaten 0x202.) */
    child->user_eflags = (regs->eflags & 0x8D7u) | 0x202u;
    child->user_cs     = regs->cs;
    child->user_ss     = regs->ss;
    child->user_stack_addr = regs->useresp;
    /* General regs for full restore (iret sonrası eax=0 hariç) */
    child->fork_edi = regs->edi;
    child->fork_esi = regs->esi;
    child->fork_ebp = regs->ebp;
    child->fork_ebx = regs->ebx;
    child->fork_edx = regs->edx;
    child->fork_ecx = regs->ecx;

    /* Child kernel stack: task_bootstrap -> fork_child_finalize -> iret.
     * task_prepare child->esp'i 0 verdi; burada bootstrap layout'u kur. */
    extern void task_bootstrap(void);
    uint32_t* sp = (uint32_t*)child->stack_top;
    *--sp = (uint32_t)fork_child_finalize;
    *--sp = (uint32_t)task_bootstrap;
    *--sp = 0; /* ebp */
    *--sp = 0; /* ebx */
    *--sp = 0; /* esi */
    *--sp = 0; /* edi */
    child->esp = (uint32_t)sp;
    child->ebp = 0;
    child->eip = (uint32_t)task_bootstrap;

    /* Tüm alanlar hazır - artık zamanlayıcı çocuğu çalıştırabilir */
    child->state = TASK_READY;

    vga_puts("[12B] Fork created pid "); vga_putdec(child->pid);
    vga_puts(" from pid "); vga_putdec(parent->pid);
    vga_puts(" cr3=0x"); vga_puthex(child_cr3); vga_puts("\n");
    serial_puts("[12B] Fork pid="); serial_puthex(child->pid);
    serial_puts(" child_cr3=0x"); serial_puthex(child_cr3);
    serial_puts(" parent="); serial_puthex(parent->pid); serial_puts("\n");

    return child;
}
