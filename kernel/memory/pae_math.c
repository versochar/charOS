/* 3E: PAE adres bölme + PTE kurma yardımcıları (host testli, saf mantık). */
#include <memory/pae.h>
#include <memory/paging.h>
#include <memory/mmap.h>

void pae_split(uint32_t virt, struct pae_index* out) {
    if (!out) return;
    out->pdpt = (virt >> 30) & 0x3u;
    out->pd   = (virt >> 21) & 0x1FFu;
    out->pt   = (virt >> 12) & 0x1FFu;
    out->off  = virt & 0xFFFu;
}

uint64_t pae_make_pte(uint32_t phys, uint32_t flags, int nx_supported) {
    uint64_t pte = (uint64_t)(phys & 0xFFFFF000u) | (uint64_t)(flags & 0xFFFu);
    if (flags & PAGE_PRESENT) pte |= PAE_PTE_PRESENT;
    if (nx_supported && (flags & PAGE_NX)) pte |= PAE_PTE_NX;
    return pte;
}

uint64_t pae_make_table_entry(uint32_t table_phys, uint32_t flags) {
    /* PDE / PDPTE: NX yok; alt seviye PTE'ler NX'i belirler. */
    return (uint64_t)(table_phys & 0xFFFFF000u) |
           (uint64_t)((flags | PAGE_PRESENT) & 0xFFFu);
}

uint64_t pae_make_pdpte(uint32_t table_phys) {
    return (uint64_t)(table_phys & 0xFFFFF000u) | PAE_PTE_PRESENT;
}

uint32_t pae_pte_low(uint64_t pte) {
    return (uint32_t)(pte & 0xFFFFFFFFULL);
}

uint32_t pae_pte_phys(uint64_t pte) {
    return (uint32_t)(pte & PAE_ADDR_MASK);
}

int pae_pte_is_nx(uint64_t pte) {
    return (pte & PAE_PTE_NX) ? 1 : 0;
}

int pae_wx_ok(int prot) {
    return ((prot & PROT_WRITE) && (prot & PROT_EXEC)) ? 0 : 1;
}
