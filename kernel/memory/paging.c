/* ============================================================
 * charOS 32-bit PAE sayfalama çekirdeği (3E)
 *  - PDPT (4 x 64-bit) -> PD (512 x 64-bit) -> PT (512 x 64-bit)
 *  - EFER.NXE + CR4.PAE; PTE bit 63 = NX (veri sayfaları çalıştırılamaz)
 *  - Sayfa tablosu çerçeveleri kernel .bss içindeki kimlik-eşlemeli
 *    statik PAE havuzundan ayrılır (adres == fiziksel, < 8MB), böylece
 *    tüm tablolara doğrudan erişilir (özyinelemeli haritaya gerek yok).
 *  - SCRATCH_VADDR (0xF8000000) tek paylaşımlı statik PT ile geçici
 *    fiziksel eşleme sağlar; her adres alanının PD_high'ı bu PT'yi
 *    paylaşır.
 * ============================================================ */
#include <memory/paging.h>
#include <memory/pmm.h>
#include <memory/pae.h>
#include <core/isr.h>
#include <core/apic.h>
#include <process/task.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <string.h>

extern uint8_t kernel_text_end[];   /* linker.ld: .text sonu (NX sınırı) */

/* ---- PAE sabitleri ---- */
#define PAE_PRESENT   1ULL
#define PAE_RW        2ULL
#define PAE_USER      4ULL
#define PAE_NX        (1ULL << 63)

#define PAE_POOL_FRAMES 768
/* 3MB havuz; kernel_end + 3MB < 8MB identity alanında kalmalı. */
static uint64_t pae_pool[PAE_POOL_FRAMES][512] __attribute__((aligned(4096)));
static uint8_t pae_pool_used[PAE_POOL_FRAMES];

static int pae_nx_active = 0;

#define PAGING_MAX_SPACES 128
static struct { uint32_t cr3; int refs; } paging_spaces[PAGING_MAX_SPACES];

/* Kernel varsayılan adres alanı (statik, kimlik-eşlemeli) */
static uint64_t kernel_pdpt[4] __attribute__((aligned(4096)));
/* Her PDPT girişi (0..3) için statik kernel PD'si (16KB). Böylece
 * 0x80000000 gibi 2GB/3GB MMIO/FB haritaları tüm adres alanlarına yayılır. */
static uint64_t kernel_pd[4][512] __attribute__((aligned(4096)));
/* 3I: 0-16MB identity (8 x 2MB PT) — KASLR kernel tabani + kheap bu alanda */
static uint64_t kernel_pt_low[8][512] __attribute__((aligned(4096)));
static uint64_t scratch_pt[512] __attribute__((aligned(4096)));

#define SCRATCH_PDPT_IDX ((SCRATCH_VADDR >> 30) & 0x3u)
#define SCRATCH_PD_IDX   ((SCRATCH_VADDR >> 21) & 0x1FFu)
#define SCRATCH_PT_IDX   ((SCRATCH_VADDR >> 12) & 0x1FFu)

/* ---- düşük seviye ---- */
static inline void load_cr3(uint32_t phys) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(phys) : "memory");
}
static inline uint32_t read_cr3(void) {
    uint32_t cr3; __asm__ volatile("mov %%cr3, %0" : "=r"(cr3)); return cr3;
}
static inline uint32_t read_cr2(void) {
    uint32_t cr2; __asm__ volatile("mov %%cr2, %0" : "=r"(cr2)); return cr2;
}
static inline void enable_paging(void) {
    uint32_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u;
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
}
static inline uint32_t rdmsr_lo(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return lo;
}
static inline void wrmsr_lo(uint32_t msr, uint32_t val) {
    __asm__ volatile("wrmsr" : : "a"(val), "d"(0), "c"(msr) : "memory");
}

void paging_invalidate(uint32_t virt) {
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}

/* PAE havuzu: çerçeve ayır/serbest bırak (adres = fiziksel, identity) */
static uint32_t pae_pool_base(void) {
    return (uint32_t)(uintptr_t)&pae_pool[0][0];
}
static uint32_t pool_alloc(void) {
    for (int i = 0; i < PAE_POOL_FRAMES; i++) {
        if (!pae_pool_used[i]) {
            pae_pool_used[i] = 1;
            uint64_t* f = pae_pool[i];
            memset(f, 0, 4096);
            return (uint32_t)(uintptr_t)f;
        }
    }
    return 0;
}
static void pool_free(uint32_t phys) {
    uint32_t base = pae_pool_base();
    if (phys < base || phys >= base + PAE_POOL_FRAMES * 4096u) return;
    uint32_t idx = (phys - base) / 4096u;
    if (idx < PAE_POOL_FRAMES) pae_pool_used[idx] = 0;
}

/* PDPT fiziksel adresinden (cr3) ilgili PD/PT tablolarına doğrudan erişim */
static uint64_t* cr3_pdpt(uint32_t cr3) {
    if (!cr3) return 0;
    return (uint64_t*)(uintptr_t)cr3;
}

/* Yeni (boş, kernel map'li) adres alanı: PDPT + PD_low + PD_high */
uint32_t paging_create_space(void) {
    uint32_t pdpt_phys = pool_alloc();
    uint32_t pds[4] = {0, 0, 0, 0};
    if (!pdpt_phys) return 0;
    for (int i = 0; i < 4; i++) {
        pds[i] = pool_alloc();
        if (!pds[i]) {
            for (int j = 0; j < i; j++) pool_free(pds[j]);
            pool_free(pdpt_phys);
            return 0;
        }
    }
    uint64_t* pdpt = (uint64_t*)(uintptr_t)pdpt_phys;
    for (int i = 0; i < 4; i++) {
        pdpt[i] = pae_make_pdpte(pds[i]);
        uint64_t* pd = (uint64_t*)(uintptr_t)pds[i];
        uint64_t* kpd = kernel_pd[i];
        /* Kernel supervisor PDE'lerini paylaş (kernel PT'leri ortak) */
        for (int j = 0; j < 512; j++) {
            uint64_t e = kpd[j];
            if ((e & PAE_PRESENT) && !(e & PAE_USER)) pd[j] = e;
        }
    }
    paging_space_ref(pdpt_phys);
    vga_puts("[12A] Address space created CR3=0x"); vga_puthex(pdpt_phys); vga_puts("\n");
    serial_puts("[12A] AS create cr3=0x"); serial_puthex(pdpt_phys); serial_puts("\n");
    return pdpt_phys;
}

void paging_map_in_space(uint32_t cr3, uint32_t virt, uint32_t phys, uint32_t flags) {
    if (!cr3) return;
    struct pae_index ix;
    pae_split(virt, &ix);
    uint64_t* pdpt = cr3_pdpt(cr3);
    uint64_t pe = pdpt[ix.pdpt];
    int want_user = (flags & PAGE_USER) ? 1 : 0;
    int new_struct = 0;
    if (!(pe & PAE_PRESENT)) {
        uint32_t pd_phys = pool_alloc();
        if (!pd_phys) return;
        pdpt[ix.pdpt] = pae_make_pdpte(pd_phys);
        pe = pdpt[ix.pdpt];
        new_struct = 1;
    }
    uint64_t* pd = (uint64_t*)(uintptr_t)pae_pte_phys(pe);
    uint64_t de = pd[ix.pd];
    if (!(de & PAE_PRESENT)) {
        uint32_t pt_phys = pool_alloc();
        if (!pt_phys) return;
        uint32_t fl = PAGE_PRESENT | PAGE_RW | (want_user ? PAGE_USER : 0);
        pd[ix.pd] = pae_make_table_entry(pt_phys, fl);
        de = pd[ix.pd];
        new_struct = 1;
    } else if (want_user && !(de & PAE_USER)) {
        pd[ix.pd] |= PAE_USER;
        new_struct = 1;
    }
    uint64_t* pt = (uint64_t*)(uintptr_t)pae_pte_phys(de);
    uint32_t low = (phys & 0xFFFFF000u) | (flags & 0xFFFu) | PAGE_PRESENT;
    uint64_t pte = (uint64_t)low;
    if (pae_nx_active && (flags & PAGE_NX)) pte |= PAE_NX;
    pt[ix.pt] = pte;
    if (cr3 == read_cr3()) {
        /* Yeni PDPTE/PDE kurulduysa invlpg yeterli değil: sayfa-yapısı
         * önbellekleri (UEFI'den kalma) bayat kalabilir; CR3'ü yenile. */
        if (new_struct) load_cr3(cr3);
        else paging_invalidate(virt);
    }
}

void paging_unmap_in_space(uint32_t cr3, uint32_t virt) {
    if (!cr3) return;
    struct pae_index ix;
    pae_split(virt, &ix);
    uint64_t* pdpt = cr3_pdpt(cr3);
    if (!(pdpt[ix.pdpt] & PAE_PRESENT)) return;
    uint64_t* pd = (uint64_t*)(uintptr_t)pae_pte_phys(pdpt[ix.pdpt]);
    if (!(pd[ix.pd] & PAE_PRESENT)) return;
    uint64_t* pt = (uint64_t*)(uintptr_t)pae_pte_phys(pd[ix.pd]);
    pt[ix.pt] = 0;
    if (cr3 == read_cr3()) paging_invalidate(virt);
}

/* Kernel varsayılan alanına harita ekle; yeni PDE'leri mevcut tüm
 * kullanıcı adres alanlarına yay (shared kernel PT/PDE). */
static void propagate_kernel_pde(uint32_t virt) {
    struct pae_index ix;
    pae_split(virt, &ix);
    uint64_t* kpd = kernel_pd[ix.pdpt];
    uint64_t kpde = kpd[ix.pd];
    for (int i = 0; i < PAGING_MAX_SPACES; i++) {
        uint32_t cr3 = paging_spaces[i].cr3;
        if (!cr3 || cr3 == paging_kernel_cr3()) continue;
        uint64_t* pdpt = cr3_pdpt(cr3);
        if (!pdpt || !(pdpt[ix.pdpt] & PAE_PRESENT)) continue;
        uint64_t* pd = (uint64_t*)(uintptr_t)pae_pte_phys(pdpt[ix.pdpt]);
        if (pd && !(pd[ix.pd] & PAE_PRESENT)) pd[ix.pd] = kpde;
    }
}

void paging_map(uint32_t virt, uint32_t phys, uint32_t flags) {
    /* Kernel haritaları (heap, MMIO, ACPI, FB): veri, NX (W^X). */
    uint32_t kflags = (flags | PAGE_NX) & ~PAGE_USER;
    paging_map_in_space(paging_kernel_cr3(), virt, phys, kflags);
    propagate_kernel_pde(virt);
    paging_invalidate(virt);
    tlb_shootdown(virt);
}

void paging_unmap(uint32_t virt) {
    paging_unmap_in_space(paging_kernel_cr3(), virt);
    tlb_shootdown(virt);
}

/* ---- PTE okuma/yazma ---- */
uint64_t paging_get_pte64_in_space(uint32_t cr3, uint32_t virt) {
    if (!cr3) return 0;
    struct pae_index ix;
    pae_split(virt, &ix);
    uint64_t* pdpt = cr3_pdpt(cr3);
    if (!pdpt || !(pdpt[ix.pdpt] & PAE_PRESENT)) return 0;
    uint64_t* pd = (uint64_t*)(uintptr_t)pae_pte_phys(pdpt[ix.pdpt]);
    if (!pd || !(pd[ix.pd] & PAE_PRESENT)) return 0;
    uint64_t* pt = (uint64_t*)(uintptr_t)pae_pte_phys(pd[ix.pd]);
    if (!pt) return 0;
    return pt[ix.pt];
}

int paging_set_pte64_in_space(uint32_t cr3, uint32_t virt, uint64_t raw) {
    if (!cr3) return -1;
    struct pae_index ix;
    pae_split(virt, &ix);
    uint64_t* pdpt = cr3_pdpt(cr3);
    if (!pdpt || !(pdpt[ix.pdpt] & PAE_PRESENT)) return -1;
    uint64_t* pd = (uint64_t*)(uintptr_t)pae_pte_phys(pdpt[ix.pdpt]);
    if (!pd || !(pd[ix.pd] & PAE_PRESENT)) return -1;
    uint64_t* pt = (uint64_t*)(uintptr_t)pae_pte_phys(pd[ix.pd]);
    if (!pt) return -1;
    pt[ix.pt] = raw;
    if (cr3 == read_cr3()) paging_invalidate(virt);
    return 0;
}

uint32_t paging_get_pte_raw_in_space(uint32_t cr3, uint32_t virt) {
    return pae_pte_low(paging_get_pte64_in_space(cr3, virt));
}

int paging_set_pte_raw_in_space(uint32_t cr3, uint32_t virt, uint32_t raw) {
    uint64_t old = paging_get_pte64_in_space(cr3, virt);
    uint64_t nw;
    if (raw & PAGE_PRESENT) {
        nw = (old & ~0xFFFFFFFFULL) | raw;       /* NX korunur */
    } else if (raw & PTE_SWAP_MARK) {
        nw = (old & PAE_NX) | raw;               /* swap PTE: NX hatırla */
    } else {
        nw = raw;
    }
    return paging_set_pte64_in_space(cr3, virt, nw);
}

uint32_t paging_get_phys_current(uint32_t virt) {
    uint64_t pte = paging_get_pte64_in_space(read_cr3(), virt);
    if (!(pte & PAE_PRESENT)) return 0;
    return pae_pte_phys(pte) | (virt & 0xFFFu);
}
uint32_t paging_get_phys(uint32_t virt) {
    return paging_get_phys_current(virt);
}
uint32_t paging_get_pte_flags(uint32_t virt) {
    uint64_t pte = paging_get_pte64_in_space(read_cr3(), virt);
    return pae_pte_low(pte) & 0xFFFu;
}
/* NX biti dahil tam flag (0x80000000 = NX) — CoW/swap koruması için. */
uint32_t paging_get_pte_flags_nx(uint32_t virt) {
    uint64_t pte = paging_get_pte64_in_space(read_cr3(), virt);
    uint32_t f = pae_pte_low(pte) & 0xFFFu;
    if (pae_pte_is_nx(pte)) f |= PAGE_NX;
    return f;
}
uint64_t paging_get_pte64_current(uint32_t virt) {
    return paging_get_pte64_in_space(read_cr3(), virt);
}

/* Geçici fiziksel pencere: paylaşımlı statik scratch_pt */
void* paging_scratch_phys(uint32_t phys) {
    uint64_t pte = (uint64_t)(phys & 0xFFFFF000u) | PAE_PRESENT | PAE_RW;
    if (pae_nx_active) pte |= PAE_NX;
    scratch_pt[SCRATCH_PT_IDX] = pte;
    paging_invalidate(SCRATCH_VADDR);
    return (void*)SCRATCH_VADDR;
}

/* ---- adres alanı ref sayımı ---- */

static void space_track(uint32_t cr3, int add) {
    if (!cr3) return;
    for (int i = 0; i < PAGING_MAX_SPACES; i++) {
        if (paging_spaces[i].cr3 == cr3) { paging_spaces[i].refs += add; return; }
    }
    if (add > 0) {
        for (int i = 0; i < PAGING_MAX_SPACES; i++) {
            if (paging_spaces[i].cr3 == 0) {
                paging_spaces[i].cr3 = cr3;
                paging_spaces[i].refs = add;
                return;
            }
        }
    }
}

void paging_space_ref(uint32_t cr3) { space_track(cr3, 1); }

void paging_free_space(uint32_t cr3) {
    if (!cr3 || cr3 == paging_kernel_cr3() || cr3 == read_cr3()) return;
    uint64_t* pdpt = cr3_pdpt(cr3);
    for (int i = 0; i < 4; i++) {
        if (!(pdpt[i] & PAE_PRESENT)) continue;
        uint32_t pd_phys = pae_pte_phys(pdpt[i]);
        uint64_t* pd = (uint64_t*)(uintptr_t)pd_phys;
        if (!pd) continue;
        for (int j = 0; j < 512; j++) {
            uint64_t pde = pd[j];
            if (!(pde & PAE_PRESENT) || !(pde & PAE_USER)) continue;
            uint32_t pt_phys = pae_pte_phys(pde);
            uint64_t* pt = (uint64_t*)(uintptr_t)pt_phys;
            if (pt) {
                for (int k = 0; k < 512; k++) {
                    uint64_t pte = pt[k];
                    if (pte & PAE_PRESENT) {
                        uint32_t frame = pae_pte_phys(pte);
                        if (frame) pmm_free_frame(frame);
                    } else if (pae_pte_low(pte) & PTE_SWAP_MARK) {
                        extern void swap_free_slot(uint32_t slot);
                        swap_free_slot(pae_pte_low(pte) >> 12);
                    }
                }
            }
            pool_free(pt_phys);
        }
        pool_free(pd_phys);
    }
    pool_free(cr3);
}

void paging_space_unref(uint32_t cr3) {
    if (!cr3) return;
    for (int i = 0; i < PAGING_MAX_SPACES; i++) {
        if (paging_spaces[i].cr3 == cr3) {
            paging_spaces[i].refs--;
            if (paging_spaces[i].refs > 0) return;
            paging_spaces[i].cr3 = 0;
            paging_spaces[i].refs = 0;
            paging_free_space(cr3);
            return;
        }
    }
    paging_free_space(cr3);
}

void paging_switch_space(uint32_t cr3) {
    load_cr3(cr3 ? cr3 : paging_kernel_cr3());
}

uint32_t paging_kernel_cr3(void) {
    return (uint32_t)(uintptr_t)kernel_pdpt;
}

/* ---- sayfa hatası ---- */
void page_fault_handler(struct registers* regs) {
    uint32_t faulting_address = read_cr2();
    int present   = !(regs->err_code & 0x1);
    int rw        = regs->err_code & 0x2;
    int us        = regs->err_code & 0x4;
    int reserved  = regs->err_code & 0x8;
    int id        = regs->err_code & 0x10;

    extern struct task* current_task;
    extern struct task* current_per_cpu[];
    extern int cpu_id_get(void);
    struct task* fault_task = 0;
    {
        int _cpu = cpu_id_get();
        fault_task = current_per_cpu[_cpu] ? current_per_cpu[_cpu] : current_task;
    }
    /* 3H: supervisor (ring0) yazim hatasi — CR0.WP=1 nedeniyle kernel'in
     * CoW kullanici sayfasina yazmasi (copy_to_user) veya RO kernel metnine
     * yazma buraya duser. Kullanici CoW sayfasi ise CoW'u coz ve don. */
    if (!us && rw && fault_task && fault_task->cr3) {
        uint32_t sva = faulting_address & ~0xFFF;
        uint32_t sflags = paging_get_pte_flags_nx(sva);
        int scow = (sflags & PAGE_COW) && (sflags & PAGE_PRESENT);
        if (scow) {
            uint32_t old_phys = paging_get_phys(sva);
            uint32_t old_frame = old_phys & ~0xFFF;
            uint32_t new_flags = (sflags & ~PAGE_COW) | PAGE_RW;
            if (pmm_get_ref(old_frame) > 1) {
                uint32_t new_frame = pmm_alloc_frame();
                if (new_frame) {
                    void* src = paging_scratch_phys(old_frame);
                    static uint8_t sup_cow_tmp[4096];
                    memcpy(sup_cow_tmp, src, 4096);
                    void* dst = paging_scratch_phys(new_frame);
                    memcpy(dst, sup_cow_tmp, 4096);
                    pmm_dec_ref(old_frame);
                    paging_map_in_space(fault_task->cr3, sva, new_frame, new_flags);
                    serial_puts("[3H] sup CoW va=0x"); serial_puthex(sva);
                    serial_puts(" old="); serial_puthex(old_frame);
                    serial_puts(" new="); serial_puthex(new_frame); serial_puts("\n");
                    return;
                }
            } else {
                paging_map_in_space(fault_task->cr3, sva, old_frame, new_flags);
                serial_puts("[3H] sup CoW single va=0x"); serial_puthex(sva); serial_puts("\n");
                return;
            }
        }
    }
    if (us) {
        uint32_t va = faulting_address & ~0xFFF;
        uint32_t pte_flags = paging_get_pte_flags_nx(va);
        int is_cow = (pte_flags & PAGE_COW) && (pte_flags & PAGE_PRESENT);
        if (present && !is_cow) {
            if (fault_task && fault_task->cr3) {
                uint64_t raw64 = paging_get_pte64_in_space(fault_task->cr3, va);
                uint32_t raw = pae_pte_low(raw64);
                if (!(raw & PAGE_PRESENT) && (raw & PTE_SWAP_MARK)) {
                    uint32_t slot = PTE_SWAP_SLOT(raw);
                    uint32_t frame = 0;
                    extern int swap_fault_in(uint32_t slot, uint32_t* frame_out);
                    if (swap_fault_in(slot, &frame) == 0) {
                        uint32_t fl = PAGE_USER | PAGE_RW;
                        if (pae_pte_is_nx(raw64)) fl |= PAGE_NX;
                        paging_map_in_space(fault_task->cr3, va, frame, fl);
                        serial_puts("[32J] swap-in va=0x"); serial_puthex(va);
                        serial_puts(" slot="); serial_puthex(slot); serial_puts("\n");
                        return;
                    }
                    serial_puts("[32J] swap-in FAILED va=0x"); serial_puthex(va);
                    serial_puts(" slot="); serial_puthex(slot); serial_puts("\n");
                    goto kill;
                }
            }
            extern int mmap_handle_fault(uint32_t va, int write);
            if (fault_task && mmap_handle_fault(va, rw)) {
                serial_puts("[13C] mmap demand va=0x"); serial_puthex(va); serial_puts("\n");
                return;
            }
            if (fault_task && fault_task->cr3) {
                int in_stack = 0;
                if (fault_task->user_stack_addr && va < fault_task->user_stack_addr &&
                    fault_task->user_stack_addr - va <= 0x100000 && va >= 0x100000)
                    in_stack = 1;
                int in_code = 0;
                for (int r = 0; r < fault_task->user_region_count; r++) {
                    uint32_t b = fault_task->user_regions[r].base;
                    uint32_t pages = fault_task->user_regions[r].pages;
                    if (va >= b && va < b + pages*0x1000) { in_code = 1; break; }
                }
                if (in_stack || in_code) {
                    uint32_t frame = pmm_alloc_frame();
                    if (frame) {
                        void* dst = paging_scratch_phys(frame);
                        memset(dst, 0, 0x1000);
                        uint32_t fl = PAGE_USER | PAGE_RW;
                        if (in_stack) fl |= PAGE_NX; /* yığın çalıştırılamaz */
                        paging_map_in_space(fault_task->cr3, va, frame, fl);
                        serial_puts("[13B] demand alloc va=0x"); serial_puthex(va);
                        serial_puts(" frame=0x"); serial_puthex(frame); serial_puts("\n");
                        return;
                    }
                }
            }
        }
        if (is_cow && rw) {
            uint32_t old_phys = paging_get_phys(va);
            uint32_t old_frame = old_phys & ~0xFFF;
            uint32_t new_flags = (pte_flags & ~PAGE_COW) | PAGE_RW; /* NX korunur */
            if (pmm_get_ref(old_frame) > 1) {
                uint32_t new_frame = pmm_alloc_frame();
                if (!new_frame) { serial_puts("[13B] CoW OOM\n"); goto kill; }
                void* src = paging_scratch_phys(old_frame);
                static uint8_t cow_tmp[4096];
                memcpy(cow_tmp, src, 4096);
                void* dst = paging_scratch_phys(new_frame);
                memcpy(dst, cow_tmp, 4096);
                pmm_dec_ref(old_frame);
                uint32_t cr3 = fault_task ? fault_task->cr3 : read_cr3();
                paging_map_in_space(cr3, va, new_frame, new_flags);
                serial_puts("[13B] CoW va=0x"); serial_puthex(va);
                serial_puts(" old="); serial_puthex(old_frame);
                serial_puts(" new="); serial_puthex(new_frame); serial_puts("\n");
                return;
            } else {
                uint32_t cr3 = fault_task ? fault_task->cr3 : read_cr3();
                paging_map_in_space(cr3, va, old_frame, new_flags);
                serial_puts("[13B] CoW single va=0x"); serial_puthex(va); serial_puts("\n");
                return;
            }
        }
    }

    vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
    vga_puts("\n[PAGE FAULT] ");
    if (present) vga_puts("non-present page ");
    if (rw) vga_puts("write ");
    if (us) vga_puts("user-mode ");
    if (reserved) vga_puts("reserved-write ");
    if (id) vga_puts("instruction-fetch ");
    vga_puts("\nFault addr=0x"); vga_puthex(faulting_address);
    vga_puts(" EIP=0x"); vga_puthex(regs->eip);
    vga_puts(" Err=0x"); vga_puthex(regs->err_code);
    vga_puts("\n");

    serial_puts("\n[PAGE FAULT] fault=0x"); serial_puthex(faulting_address);
    serial_puts(" eip=0x"); serial_puthex(regs->eip);
    serial_puts(" err=0x"); serial_puthex(regs->err_code);
    serial_puts(" pid="); serial_puthex(fault_task ? (uint32_t)fault_task->pid : 0xFFFFFFFFu);
    if (present) serial_puts(" NP");
    if (rw) serial_puts(" W");
    if (us) serial_puts(" U");
    if (id) serial_puts(" ID");
    serial_puts("\n");

kill:
    extern void task_exit_and_switch(void);
    if (us && fault_task) {
        serial_puts("[12A] killing pid="); serial_puthex(fault_task->pid); serial_puts("\n");
        vga_puts("[12A] killing pid "); vga_putdec(fault_task->pid); vga_puts("\n");
        task_exit_and_switch();
    }
    extern void panic_regs(struct registers* regs, const char* msg);
    panic_regs(regs, "cozulemeyen sayfa hatasi");
}

/* ---- CPU yetenek + PAE/NXE açma ---- */
static void cpuid(uint32_t leaf, uint32_t* a, uint32_t* b, uint32_t* c, uint32_t* d) {
    uint32_t eax, ebx, ecx, edx;
    __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                     : "a"(leaf), "c"(0));
    if (a) *a = eax; if (b) *b = ebx; if (c) *c = ecx; if (d) *d = edx;
}

void paging_init(void) {
    /* CPUID: PAE ve NX destegi */
    uint32_t a, b, c, d;
    cpuid(1, &a, &b, &c, &d);
    int has_pae = (d & (1u << 6)) ? 1 : 0;
    uint32_t ext = 0;
    cpuid(0x80000000u, &ext, 0, 0, 0);
    int has_nx = 0;
    if (ext >= 0x80000001u) {
        cpuid(0x80000001u, &a, &b, &c, &d);
        has_nx = (d & (1u << 20)) ? 1 : 0;
    }
    if (!has_pae) {
        vga_puts("[3A] FATAL: CPU PAE desteklemiyor\n");
        serial_puts("[3A] FATAL: CPU PAE yok\n");
        for (;;) __asm__ volatile("hlt");
    }
    pae_nx_active = has_nx;

    memset(pae_pool_used, 0, sizeof(pae_pool_used));
    memset(kernel_pdpt, 0, sizeof(kernel_pdpt));
    memset(kernel_pd, 0, sizeof(kernel_pd));
    memset(kernel_pt_low, 0, sizeof(kernel_pt_low));
    memset(scratch_pt, 0, sizeof(scratch_pt));

    /* 0-16MB renkli kimlik eşleme: 8 x 2MB PT (4KB sayfalar).
     * 3I: KASLR kernel tabani [2MB,6MB) + bss/heap 16MB altinda.
     * 0-1MB (VGA/AP trampoline) + kernel metni çalıştırılabilir;
     * kernel_text_end sonrası (veri/bss/heap/PAE havuzu) NX. */
    uint32_t text_end = (uint32_t)(uintptr_t)kernel_text_end;
    for (int r = 0; r < 8; r++) {
        for (int i = 0; i < 512; i++) {
            uint32_t phys = (uint32_t)r * 0x200000u + (uint32_t)i * 0x1000u;
            uint32_t fl = PAGE_PRESENT;
            /* 3H: kernel metni (.text/.rodata/.eh_frame) salt-okunur (RO);
             * 0-1MB (VGA/AP trampoline) ve kernel_text_end sonrasi veri RW. */
            if (phys < 0x100000u || phys >= text_end) fl |= PAGE_RW;
            if (phys >= text_end) fl |= PAGE_NX;
            uint64_t pte = (uint64_t)phys | (uint64_t)(fl & 0xFFFu);
            if (pae_nx_active && (fl & PAGE_NX)) pte |= PAE_NX;
            kernel_pt_low[r][i] = pte;
        }
        kernel_pd[0][r] = pae_make_table_entry(
            (uint32_t)(uintptr_t)&kernel_pt_low[r][0], PAGE_PRESENT | PAGE_RW);
    }
    /* Yüksek 3-4GB: scratch penceresi (paylaşımlı statik PT) */
    kernel_pd[3][SCRATCH_PD_IDX] = pae_make_table_entry(
        (uint32_t)(uintptr_t)&scratch_pt[0], PAGE_PRESENT | PAGE_RW);
    for (int i = 0; i < 4; i++)
        kernel_pdpt[i] = pae_make_pdpte((uint32_t)(uintptr_t)&kernel_pd[i][0]);

    isr_register_handler(14, page_fault_handler);

    /* CR4.PAE + EFER.NXE (paging'i açmadan önce) */
    uint32_t cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1u << 5); /* PAE */
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");
    if (has_nx) {
        uint32_t efer = rdmsr_lo(0xC0000080u);
        efer |= (1u << 11); /* NXE */
        wrmsr_lo(0xC0000080u, efer);
    }

    load_cr3(paging_kernel_cr3());
    enable_paging();
    /* 3H: CR0.WP=1 — supervisor (ring0) yazimlari da PTE.RW=0'a uyar.
     * Kernel metni RO; CoW sayfalarina supervisor yazimlari sayfa hatasi
     * uretir ve page_fault_handler supervisor CoW yolunu calistirir. */
    {
        uint32_t cr0;
        __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
        cr0 |= (1u << 16);
        __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    }

    vga_puts("[3A] Paging enabled (PAE");
    if (pae_nx_active) vga_puts("+NX");
    vga_puts(", CR3=0x");
    vga_puthex(paging_kernel_cr3());
    vga_puts(")\n");
    serial_puts("[3A] Paging enabled PAE");
    serial_puts(pae_nx_active ? "+NX" : "");
    serial_puts(" CR3=0x"); serial_puthex(paging_kernel_cr3());
    serial_puts(" pool="); serial_puthex((uint32_t)(uintptr_t)&pae_pool[0][0]);
    serial_puts(" WP=1 textRO=1K@"); serial_puthex(text_end);
    serial_puts("\n");
}

void paging_enable(void) {
    load_cr3(paging_kernel_cr3());
    enable_paging();
}

/* 3H: WP/RO selftest — CR0.WP=1, kernel metni (.text @1MB) RO+NX=0,
 * kernel verisi (.bss) RW. CR0.WP 0 ise veya PTE izinleri beklenmiyorsa -1. */
int paging_wp_selftest(void) {
    uint32_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    if (!(cr0 & (1u << 16))) return -1;
    extern uint8_t kernel_image_start[];
    uint32_t tf = paging_get_pte_flags_nx((uint32_t)(uintptr_t)kernel_image_start);
    if (!(tf & PAGE_PRESENT)) return -2;
    if (tf & PAGE_RW) return -3;              /* metin RO olmali */
    if (tf & PAGE_NX) return -4;              /* metin calistirilabilir olmali */
    uint32_t df = paging_get_pte_flags_nx((uint32_t)(uintptr_t)&pae_nx_active);
    if (!(df & PAGE_PRESENT) || !(df & PAGE_RW)) return -5; /* veri RW */
    return 0;
}
