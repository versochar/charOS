#ifndef CHAROS_MEMORY_PAE_H
#define CHAROS_MEMORY_PAE_H

/* 3E: 32-bit PAE (Physical Address Extension) yardımcıları.
 * 3 seviyeli sayfalama: PDPT (4 x 64-bit) -> PD (512 x 64-bit) ->
 * PT (512 x 64-bit). Sayfa tablosu girişleri 64-bit; bit 63 = NX
 * (EFER.NXE etkinse). Fiziksel adresler 32-bit kernelde 4GB'a kadar
 * (bit 12..31) taşınır. */

#include <stdint.h>

#define PAE_PTE_PRESENT   0x001ULL
#define PAE_PTE_RW        0x002ULL
#define PAE_PTE_USER      0x004ULL
#define PAE_PTE_PWT       0x008ULL
#define PAE_PTE_PCD       0x010ULL
#define PAE_PTE_ACCESSED  0x020ULL
#define PAE_PTE_DIRTY     0x040ULL
#define PAE_PTE_PAT       0x080ULL
#define PAE_PTE_GLOBAL    0x100ULL
#define PAE_PTE_COW       0x200ULL   /* software: bit 9 */
#define PAE_PTE_SWAP      0x400ULL   /* software: bit 10 (P=0) */
#define PAE_PTE_NX        (1ULL << 63)

#define PAE_ADDR_MASK     0x00000000FFFFF000ULL

struct pae_index {
    uint32_t pdpt;
    uint32_t pd;
    uint32_t pt;
    uint32_t off;
};

void pae_split(uint32_t virt, struct pae_index* out);

/* PTE kur: phys 4KB hizalı; flags low 32-bit PAGE_* (bit 31 = PAGE_NX
 * yazılımsal işareti) + NX desteği. Upper-level girişlerde NX
 * kullanılmaz (PDE/PDPTE NX tüm alt ağacı NX yapar). */
uint64_t pae_make_pte(uint32_t phys, uint32_t flags, int nx_supported);
uint64_t pae_make_table_entry(uint32_t table_phys, uint32_t pde_flags);
/* PAE PDPTE: yalnız Present (bit 1..2 PAE'de rezerve, MBZ) */
uint64_t pae_make_pdpte(uint32_t table_phys);
uint32_t pae_pte_low(uint64_t pte);
uint32_t pae_pte_phys(uint64_t pte);
int pae_pte_is_nx(uint64_t pte);
/* W^X: prot (PROT_WRITE|PROT_EXEC) hem W hem X ise 0 (red), değilse 1. */
int pae_wx_ok(int prot);

#endif
