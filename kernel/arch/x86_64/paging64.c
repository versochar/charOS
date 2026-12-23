/* 31C: 4-level paging64 - PML4/PDP/PD, 2MiB huge pages
 * 512MB VRAM + 2GB RAM hedefi: ilk 4GB identity map (2MiB sayfalar).
 * Freestanding, -m64. Dinamik alloc yok; tablolar statik (çekirdek .bss).
 */
#include "arch/x86_64/longmode.h"

u64 p64_pml4[PML4_ENTRIES] __attribute__((aligned(4096)));
u64 p64_pdpt[PDP_ENTRIES] __attribute__((aligned(4096)));
u64 p64_pd_low[PD_ENTRIES] __attribute__((aligned(4096)));   /* 0..1GB   */
u64 p64_pd_high[PD_ENTRIES] __attribute__((aligned(4096)));  /* 3..4GB (LAPIC MMIO) */
u64 p64_pd_mmio[PD_ENTRIES] __attribute__((aligned(4096)));  /* 2..3GB (PCI MMIO or. e1000) */
/* 31AC: 4GB ustu PCI MMIO (or. qemu-xhci BAR0 0x7000000000) icin 2MB kimlik esleme */
#define P64_MMIO_HI_PML4_SLOTS 4
#define P64_MMIO_HI_PD_SLOTS   8
static u64 p64_mmio_hi_pdpt[P64_MMIO_HI_PML4_SLOTS][PDP_ENTRIES] __attribute__((aligned(4096)));
static u64 p64_mmio_hi_pd[P64_MMIO_HI_PD_SLOTS][PD_ENTRIES] __attribute__((aligned(4096)));
static int p64_mmio_hi_pml4[P64_MMIO_HI_PML4_SLOTS];
static int p64_mmio_hi_slot_n;
static int p64_mmio_hi_pd_n;
/* 31J: ring3 kullanici sayfasi icin 0x40000000 (1GB) bolgesi (4KB sayfalar) */
u64 p64_pdpt_user[PDP_ENTRIES] __attribute__((aligned(4096)));
u64 p64_pd_user[PD_ENTRIES] __attribute__((aligned(4096)));
u64 p64_pt_user[PT_ENTRIES] __attribute__((aligned(4096)));

void paging64_init(u64 *pml4) {
    for (int i = 0; i < PML4_ENTRIES; i++) pml4[i] = 0;
}

void paging64_map_2mb(u64 *pml4, u64 virt, u64 phys, u64 flags) {
    u64 pml4i = (virt >> 39) & 0x1FF;
    u64 pdpi  = (virt >> 30) & 0x1FF;
    u64 pdi   = (virt >> 21) & 0x1FF;
    /* Tablolar caller tarafindan hazirlanir; burada sadece entry yazilir.
     * PDP/PD pointerlari pml4 icinde sakli kabul edilir (identity). */
    u64 *pdp = (u64 *)(pml4[pml4i] & ~0xFFFULL);
    if (!pdp) return;
    u64 *pd = (u64 *)(pdp[pdpi] & ~0xFFFULL);
    if (!pd) return;
    pd[pdi] = (phys & ~0x1FFFFFULL) | (flags & ~PAGE_PS64) | PAGE_PS64 | PAGE_PRESENT64;
}

/* 1GB'lik 2MB-sayfa kimlik eşlemesi kur (0..mem_bytes). Veri sayfaları NX,
 * çekirdek kodu [kstart,kend) çalıştırılabilir. 0xFEE00000 LAPIC MMIO ayrı
 * PDPT girişiyle (3. GB) PCD+PWT+PS+NX olarak eşlenir.
 * Dönen: PML4'ün fiziksel adresi (statik .bss). */
u64 *paging64_setup_identity(u64 mem_bytes, u64 kstart, u64 kend) {
    const u64 mb2 = 2ULL * 1024 * 1024;
    if (mem_bytes > (1ULL << 30)) mem_bytes = (1ULL << 30);

    for (int i = 0; i < PML4_ENTRIES; i++) p64_pml4[i] = 0;
    for (int i = 0; i < PDP_ENTRIES; i++) p64_pdpt[i] = 0;
    for (int i = 0; i < PD_ENTRIES; i++) { p64_pd_low[i] = 0; p64_pd_high[i] = 0; p64_pd_mmio[i] = 0; }
    for (int i = 0; i < PDP_ENTRIES; i++) p64_pdpt_user[i] = 0;
    for (int i = 0; i < PD_ENTRIES; i++) p64_pd_user[i] = 0;
    for (int i = 0; i < PT_ENTRIES; i++) p64_pt_user[i] = 0;
    for (int i = 0; i < P64_MMIO_HI_PML4_SLOTS; i++) p64_mmio_hi_pml4[i] = -1;
    p64_mmio_hi_slot_n = 0;
    p64_mmio_hi_pd_n = 0;

    p64_pml4[0] = ((u64)p64_pdpt) | PAGE_PRESENT64 | PAGE_RW64 | PAGE_US64;
    p64_pdpt[0] = ((u64)p64_pd_low) | PAGE_PRESENT64 | PAGE_RW64;
    p64_pdpt[3] = ((u64)p64_pd_high) | PAGE_PRESENT64 | PAGE_RW64;

    for (u64 a = 0; a < mem_bytes; a += mb2) {
        u64 idx = a >> 21;
        u64 fl = PAGE_PRESENT64 | PAGE_RW64 | PAGE_PS64;
        int is_kernel = (a == 0) ? 1 : ((a + mb2 <= kstart) ? 0 : (a >= kend ? 0 : 1));
        if (!is_kernel) fl |= PAGE_NX64; /* veri/bos sayfa: çalıştırılamaz */
        p64_pd_low[idx] = a | fl;
    }
    /* LAPIC MMIO 0xFEE00000 (PD indeksi (0xFEE00000>>21)&0x1FF = 0x1F7) */
    p64_pd_high[(0xFEE00000ULL >> 21) & 0x1FF] =
        0xFEE00000ULL | PAGE_PRESENT64 | PAGE_RW64 | PAGE_PS64 |
        PAGE_PCD64 | PAGE_PWT64 | PAGE_NX64;
    return p64_pml4;
}

int paging64_is_longmode(void) {
    u64 efer;
    __asm__ volatile("mov $0xC0000080, %%ecx; rdmsr; salq $32, %%rdx; orq %%rdx, %%rax; movq %%rax, %0"
                     : "=r"(efer) :: "rax", "rcx", "rdx");
    return (efer & (1ULL << 8)) && (efer & (1ULL << 10)); /* LME+LMA */
}

/* 31J/M1A: 0x40000000..0x50000000 bolgesine 4KB kullanici sayfasi esle.
 * Ust seviyelerde U/S=1, cekirdek sayfalari U/S=0 kalir. W^X: flags
 * PAGE_RW64/PAGE_NX64. BSP icin coklu PT: pdi==0 sabit p64_pt_user,
 * digerleri PMM'den ayrilir. */
static u64 *paging64_bsp_user_pt(u64 pdi) {
    if (pdi == 0) {
        if (!(p64_pd_user[0] & PAGE_PRESENT64))
            p64_pd_user[0] = ((u64)p64_pt_user) | PAGE_PRESENT64 | PAGE_RW64 | PAGE_US64;
        return p64_pt_user;
    }
    if (!(p64_pd_user[pdi] & PAGE_PRESENT64)) {
        u64 f = pmm64_alloc_frame();
        if (!f) return 0;
        u64 *pt = (u64 *)f;
        for (int i = 0; i < PT_ENTRIES; i++) pt[i] = 0;
        p64_pd_user[pdi] = f | PAGE_PRESENT64 | PAGE_RW64 | PAGE_US64;
    }
    return (u64 *)(p64_pd_user[pdi] & ~0xFFFULL);
}

void paging64_map_user_page(u64 virt, u64 phys, u64 flags) {
    if (virt < K64_USER_VA_BASE || virt >= K64_USER_VA_END) return;
    u64 pdi = (virt >> 21) & 0x1FF;
    if (pdi >= (K64_USER_VA_END - K64_USER_VA_BASE) / 0x200000ULL) return;
    p64_pml4[0] |= PAGE_US64;
    p64_pdpt[1] = ((u64)p64_pd_user) | PAGE_PRESENT64 | PAGE_RW64 | PAGE_US64;
    u64 *pt = paging64_bsp_user_pt(pdi);
    if (!pt) return;
    u64 pti = (virt >> 12) & 0x1FF;
    pt[pti] = (phys & ~0xFFFULL) | PAGE_PRESENT64 | PAGE_US64 |
              (flags & (PAGE_RW64 | PAGE_NX64 | PAGE_PWT64 | PAGE_PCD64));
    __asm__ volatile("invlpg (%0)" :: "r"(virt) : "memory");
    __asm__ volatile("movq %0, %%cr3" :: "r"(p64_pml4) : "memory");
}

/* 31N: 3-4GB MMIO bolgesi (or. e1000 BAR0 0xFEB8xxxx) icin 2MB kimlik esleme.
 * Supervisor-only, RW+NX, PCD/PWT. */
void paging64_map_mmio(u64 phys, u64 size) {
    if (!size || phys + size < phys) return;
    u64 start = phys & ~0x1FFFFFULL;
    u64 end = (phys + size + 0x1FFFFFULL) & ~0x1FFFFFULL;
    if (end == 0) end = ~0ULL;
    /* 31AC: 4GB ustu MMIO — PML4/PDPT/PD tablolarini dinamik havuzdan kur */
    if (phys >= 0x100000000ULL) {
        for (u64 a = start; a < end; a += 0x200000ULL) {
            u64 pml4i = (a >> 39) & 0x1FF;
            u64 pdpi  = (a >> 30) & 0x1FF;
            u64 pdi   = (a >> 21) & 0x1FF;
            u64 *pdpt;
            if (pml4i == 0) {
                /* 0..512GB: mevcut p64_pdpt kullanilir; PML4[0] asla ezilmez */
                pdpt = p64_pdpt;
            } else {
                int s = -1;
                for (int i = 0; i < p64_mmio_hi_slot_n; i++)
                    if (p64_mmio_hi_pml4[i] == (int)pml4i) { s = i; break; }
                if (s < 0) {
                    if (p64_mmio_hi_slot_n >= P64_MMIO_HI_PML4_SLOTS) return;
                    s = p64_mmio_hi_slot_n++;
                    p64_mmio_hi_pml4[s] = (int)pml4i;
                    for (int j = 0; j < PDP_ENTRIES; j++) p64_mmio_hi_pdpt[s][j] = 0;
                    p64_pml4[pml4i] = ((u64)p64_mmio_hi_pdpt[s]) | PAGE_PRESENT64 | PAGE_RW64;
                }
                pdpt = p64_mmio_hi_pdpt[s];
            }
            if (!(pdpt[pdpi] & PAGE_PRESENT64)) {
                if (p64_mmio_hi_pd_n >= P64_MMIO_HI_PD_SLOTS) return;
                int d = p64_mmio_hi_pd_n++;
                for (int j = 0; j < PD_ENTRIES; j++) p64_mmio_hi_pd[d][j] = 0;
                pdpt[pdpi] = ((u64)p64_mmio_hi_pd[d]) | PAGE_PRESENT64 | PAGE_RW64;
            }
            u64 *pd = (u64 *)(pdpt[pdpi] & ~0xFFFULL);
            if (!pd) return;
            pd[pdi] = a | PAGE_PRESENT64 | PAGE_RW64 | PAGE_PS64 |
                      PAGE_PCD64 | PAGE_PWT64 | PAGE_NX64;
            __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory");
        }
        __asm__ volatile("movq %0, %%cr3" :: "r"(p64_pml4) : "memory");
        return;
    }
    if (phys + size > 0x100000000ULL) return;
    /* 2-3GB: p64_pd_mmio (PDPT[2]); 3-4GB: p64_pd_high (PDPT[3] LAPIC) */
    if (phys >= 0x80000000ULL && phys < 0xC0000000ULL) {
        p64_pdpt[2] = ((u64)p64_pd_mmio) | PAGE_PRESENT64 | PAGE_RW64;
        for (u64 a = start; a < end && a < 0xC0000000ULL; a += 0x200000ULL) {
            u64 idx = (a >> 21) & 0x1FF;
            p64_pd_mmio[idx] = a | PAGE_PRESENT64 | PAGE_RW64 | PAGE_PS64 |
                               PAGE_PCD64 | PAGE_PWT64 | PAGE_NX64;
            __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory");
        }
    } else if (phys >= 0xC0000000ULL) {
        for (u64 a = start; a < end && a < 0x100000000ULL; a += 0x200000ULL) {
            u64 idx = (a >> 21) & 0x1FF;
            p64_pd_high[idx] = a | PAGE_PRESENT64 | PAGE_RW64 | PAGE_PS64 |
                               PAGE_PCD64 | PAGE_PWT64 | PAGE_NX64;
            __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory");
        }
    } else return;
    __asm__ volatile("movq %0, %%cr3" :: "r"(p64_pml4) : "memory");
}

/* PAT MSR 0x277: girdi 4'u WC (0x01) yap; diger girdiler korunur.
 * 2MB huge sayfada PAT biti bit12'dir. */
#define PAGE_PAT64_HUGE (1ULL << 12)
void paging64_enable_wc(void) {
    u32 lo, hi;
    __asm__ volatile("mov $0x277, %%ecx; rdmsr" : "=a"(lo), "=d"(hi) :: "rcx");
    hi = (hi & ~0xFFu) | 0x01u;
    __asm__ volatile("mov $0x277, %%ecx; wrmsr" :: "a"(lo), "d"(hi) : "rcx", "memory");
}

/* Framebuffer icin write-combining MMIO eslemesi (PAT4=WC, PWT/PCD=0). */
void paging64_map_mmio_wc(u64 phys, u64 size) {
    if (!size || phys + size < phys) return;
    u64 start = phys & ~0x1FFFFFULL;
    u64 end = (phys + size + 0x1FFFFFULL) & ~0x1FFFFFULL;
    if (end == 0) end = ~0ULL;
    u64 wc = PAGE_PAT64_HUGE;
    if (phys >= 0x100000000ULL) {
        for (u64 a = start; a < end; a += 0x200000ULL) {
            u64 pml4i = (a >> 39) & 0x1FF;
            u64 pdpi  = (a >> 30) & 0x1FF;
            u64 pdi   = (a >> 21) & 0x1FF;
            u64 *pdpt;
            if (pml4i == 0) pdpt = p64_pdpt;
            else {
                int s = -1;
                for (int i = 0; i < p64_mmio_hi_slot_n; i++)
                    if (p64_mmio_hi_pml4[i] == (int)pml4i) { s = i; break; }
                if (s < 0) {
                    if (p64_mmio_hi_slot_n >= P64_MMIO_HI_PML4_SLOTS) return;
                    s = p64_mmio_hi_slot_n++;
                    p64_mmio_hi_pml4[s] = (int)pml4i;
                    for (int j = 0; j < PDP_ENTRIES; j++) p64_mmio_hi_pdpt[s][j] = 0;
                    p64_pml4[pml4i] = ((u64)p64_mmio_hi_pdpt[s]) | PAGE_PRESENT64 | PAGE_RW64;
                }
                pdpt = p64_mmio_hi_pdpt[s];
            }
            if (!(pdpt[pdpi] & PAGE_PRESENT64)) {
                if (p64_mmio_hi_pd_n >= P64_MMIO_HI_PD_SLOTS) return;
                int d = p64_mmio_hi_pd_n++;
                for (int j = 0; j < PD_ENTRIES; j++) p64_mmio_hi_pd[d][j] = 0;
                pdpt[pdpi] = ((u64)p64_mmio_hi_pd[d]) | PAGE_PRESENT64 | PAGE_RW64;
            }
            u64 *pd = (u64 *)(pdpt[pdpi] & ~0xFFFULL);
            if (!pd) return;
            pd[pdi] = a | PAGE_PRESENT64 | PAGE_RW64 | PAGE_PS64 | wc | PAGE_NX64;
            __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory");
        }
        __asm__ volatile("movq %0, %%cr3" :: "r"(p64_pml4) : "memory");
        return;
    }
    if (phys + size > 0x100000000ULL) return;
    if (phys >= 0x80000000ULL && phys < 0xC0000000ULL) {
        p64_pdpt[2] = ((u64)p64_pd_mmio) | PAGE_PRESENT64 | PAGE_RW64;
        for (u64 a = start; a < end && a < 0xC0000000ULL; a += 0x200000ULL) {
            u64 idx = (a >> 21) & 0x1FF;
            p64_pd_mmio[idx] = a | PAGE_PRESENT64 | PAGE_RW64 | PAGE_PS64 | wc | PAGE_NX64;
            __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory");
        }
    } else if (phys >= 0xC0000000ULL) {
        for (u64 a = start; a < end && a < 0x100000000ULL; a += 0x200000ULL) {
            u64 idx = (a >> 21) & 0x1FF;
            p64_pd_high[idx] = a | PAGE_PRESENT64 | PAGE_RW64 | PAGE_PS64 | wc | PAGE_NX64;
            __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory");
        }
    } else return;
    __asm__ volatile("movq %0, %%cr3" :: "r"(p64_pml4) : "memory");
}

/* 31AI/M1A: per-task adres alani — PML4/PDPT/PD ayrilir; PT'ler ilk
 * kullanici eslemesinde ihtiyac kadar PMM'den alinir. Cekirdek kimlik
 * eslemesi (PDPT[0], [2], [3] ve ust PML4 girisleri) ortak tablolara
 * isaret eder; 0x40000000..0x50000000 bolgesi goreve ozeldir. */
u64 paging64_create_cr3(void) {
    u64 f_pml4 = pmm64_alloc_frame();
    if (!f_pml4) return 0;
    u64 f_pdpt = pmm64_alloc_frame();
    if (!f_pdpt) { pmm64_free_frame(f_pml4); return 0; }
    u64 f_pd = pmm64_alloc_frame();
    if (!f_pd) { pmm64_free_frame(f_pml4); pmm64_free_frame(f_pdpt); return 0; }
    u64 *pml4 = (u64 *)f_pml4;
    u64 *pdpt = (u64 *)f_pdpt;
    u64 *pd = (u64 *)f_pd;
    for (int i = 0; i < 512; i++) { pml4[i] = p64_pml4[i]; pdpt[i] = p64_pdpt[i]; pd[i] = 0; }
    pml4[0] = f_pdpt | (p64_pml4[0] & 0xFFFULL);
    pdpt[1] = f_pd | PAGE_PRESENT64 | PAGE_RW64 | PAGE_US64;
    __asm__ volatile("mfence" ::: "memory");
    return f_pml4;
}

int paging64_map_user_page_cr3(u64 cr3, u64 virt, u64 phys, u64 flags) {
    if (!cr3 || virt < K64_USER_VA_BASE || virt >= K64_USER_VA_END) return -1;
    u64 pdi = (virt >> 21) & 0x1FF;
    if (pdi >= (K64_USER_VA_END - K64_USER_VA_BASE) / 0x200000ULL) return -1;
    u64 *pml4 = (u64 *)cr3;
    if (!(pml4[0] & PAGE_PRESENT64)) return -1;
    u64 *pdpt = (u64 *)(pml4[0] & ~0xFFFULL);
    if (!(pdpt[1] & PAGE_PRESENT64)) return -1;
    u64 *pd = (u64 *)(pdpt[1] & ~0xFFFULL);
    if (!(pd[pdi] & PAGE_PRESENT64)) {
        u64 f_pt = pmm64_alloc_frame();
        if (!f_pt) return -1;
        u64 *npt = (u64 *)f_pt;
        for (int i = 0; i < PT_ENTRIES; i++) npt[i] = 0;
        pd[pdi] = f_pt | PAGE_PRESENT64 | PAGE_RW64 | PAGE_US64;
    }
    u64 *pt = (u64 *)(pd[pdi] & ~0xFFFULL);
    u64 pti = (virt >> 12) & 0x1FF;
    pt[pti] = (phys & ~0xFFFULL) | PAGE_PRESENT64 | PAGE_US64 |
              (flags & (PAGE_RW64 | PAGE_NX64 | PAGE_PWT64 | PAGE_PCD64));
    __asm__ volatile("invlpg (%0)" :: "r"(virt) : "memory");
    __asm__ volatile("mfence" ::: "memory");
    return 0;
}

u64 paging64_virt_to_phys_cr3(u64 cr3, u64 virt) {
    if (!cr3) return 0;
    u64 *pml4 = (u64 *)cr3;
    u64 i = (virt >> 39) & 0x1FF;
    u64 e = pml4[i];
    if (!(e & PAGE_PRESENT64)) return 0;
    if (e & PAGE_PS64)
        return (e & 0x000FFFFFC0000000ULL) | (virt & 0x3FFFFFFFULL);
    u64 *pdpt = (u64 *)(e & ~0xFFFULL);
    i = (virt >> 30) & 0x1FF;
    e = pdpt[i];
    if (!(e & PAGE_PRESENT64)) return 0;
    if (e & PAGE_PS64)
        return (e & 0x000FFFFFC0000000ULL) | (virt & 0x3FFFFFFFULL);
    u64 *pd = (u64 *)(e & ~0xFFFULL);
    i = (virt >> 21) & 0x1FF;
    e = pd[i];
    if (!(e & PAGE_PRESENT64)) return 0;
    if (e & PAGE_PS64)
        return (e & 0x000FFFFFFFE00000ULL) | (virt & 0x1FFFFFULL);
    u64 *pt = (u64 *)(e & ~0xFFFULL);
    i = (virt >> 12) & 0x1FF;
    e = pt[i];
    if (!(e & PAGE_PRESENT64)) return 0;
    return (e & 0x000FFFFFFFFFF000ULL) | (virt & 0xFFFULL);
}

/* 31AI/Faz3.5: 4KB kullanici PTE'sinin tamamini (izin bayraklari dahil) dondur. */
u64 paging64_pte_cr3(u64 cr3, u64 virt) {
    if (!cr3) return 0;
    u64 *pml4 = (u64 *)cr3;
    u64 i = (virt >> 39) & 0x1FF;
    u64 e = pml4[i];
    if (!(e & PAGE_PRESENT64) || (e & PAGE_PS64)) return 0;
    u64 *pdpt = (u64 *)(e & ~0xFFFULL);
    i = (virt >> 30) & 0x1FF;
    e = pdpt[i];
    if (!(e & PAGE_PRESENT64) || (e & PAGE_PS64)) return 0;
    u64 *pd = (u64 *)(e & ~0xFFFULL);
    i = (virt >> 21) & 0x1FF;
    e = pd[i];
    if (!(e & PAGE_PRESENT64) || (e & PAGE_PS64)) return 0;
    u64 *pt = (u64 *)(e & ~0xFFFULL);
    i = (virt >> 12) & 0x1FF;
    e = pt[i];
    return (e & PAGE_PRESENT64) ? e : 0;
}

int paging64_cr3_maps(u64 cr3, u64 virt) {
    return paging64_virt_to_phys_cr3(cr3, virt) != 0;
}

u64 paging64_unmap_user_page_cr3(u64 cr3, u64 virt) {
    if (!cr3 || virt < K64_USER_VA_BASE || virt >= K64_USER_VA_END) return 0;
    u64 *pml4 = (u64 *)cr3;
    if (!(pml4[0] & PAGE_PRESENT64)) return 0;
    u64 *pdpt = (u64 *)(pml4[0] & ~0xFFFULL);
    if (!(pdpt[1] & PAGE_PRESENT64)) return 0;
    u64 *pd = (u64 *)(pdpt[1] & ~0xFFFULL);
    u64 pdi = (virt >> 21) & 0x1FF;
    if (!(pd[pdi] & PAGE_PRESENT64)) return 0;
    u64 *pt = (u64 *)(pd[pdi] & ~0xFFFULL);
    u64 pti = (virt >> 12) & 0x1FF;
    u64 old = pt[pti];
    pt[pti] = 0;
    __asm__ volatile("invlpg (%0)" :: "r"(virt) : "memory");
    __asm__ volatile("mfence" ::: "memory");
    if (!(old & PAGE_PRESENT64)) return 0;
    return old & 0x000FFFFFFFFFF000ULL;
}

/* 31AM/M1A: reaped gorevin PML4/PDPT/PD ve tum PT frame'lerini geri ver.
 * Cekirdek kimlik tablolari ortaktir; yalniz goreve ozel tablolar serbest
 * birakilir. */
void paging64_free_cr3(u64 cr3) {
    if (!cr3) return;
    u64 *pml4 = (u64 *)cr3;
    if (!(pml4[0] & PAGE_PRESENT64)) { pmm64_free_frame(cr3); return; }
    u64 f_pdpt = pml4[0] & ~0xFFFULL;
    u64 *pdpt = (u64 *)f_pdpt;
    if (pdpt[1] & PAGE_PRESENT64) {
        u64 f_pd = pdpt[1] & ~0xFFFULL;
        u64 *pd = (u64 *)f_pd;
        for (int i = 0; i < 512; i++) {
            if ((pd[i] & PAGE_PRESENT64) && !(pd[i] & PAGE_PS64)) {
                u64 f_pt = pd[i] & ~0xFFFULL;
                if (f_pt) pmm64_free_frame(f_pt);
            }
        }
        if (f_pd) pmm64_free_frame(f_pd);
    }
    if (f_pdpt) pmm64_free_frame(f_pdpt);
    pmm64_free_frame(cr3);
    __asm__ volatile("mfence" ::: "memory");
}

/* 31P/M1A: BSP kullanici sayfasini kaldir; fiziksel adresi dondur (0=yok) */
u64 paging64_unmap_user_page(u64 virt) {
    if (virt < K64_USER_VA_BASE || virt >= K64_USER_VA_END) return 0;
    u64 pdi = (virt >> 21) & 0x1FF;
    if (pdi >= (K64_USER_VA_END - K64_USER_VA_BASE) / 0x200000ULL) return 0;
    u64 *pt = 0;
    if (pdi == 0) {
        if (!(p64_pd_user[0] & PAGE_PRESENT64)) return 0;
        pt = p64_pt_user;
    } else {
        if (!(p64_pd_user[pdi] & PAGE_PRESENT64)) return 0;
        pt = (u64 *)(p64_pd_user[pdi] & ~0xFFFULL);
    }
    u64 pti = (virt >> 12) & 0x1FF;
    u64 old = pt[pti];
    pt[pti] = 0;
    __asm__ volatile("invlpg (%0)" :: "r"(virt) : "memory");
    if (!(old & PAGE_PRESENT64)) return 0;
    return old & 0x000FFFFFFFFFF000ULL;
}

u64 paging64_pml4_phys(void) { return (u64)p64_pml4; }
