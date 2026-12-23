/* 3E: PAE adres bölme + 64-bit PTE/NX/W^X yardımcıları host testi. */
#include <stdio.h>
#include <stdint.h>
#include <memory/pae.h>
#include <memory/paging.h>
#include <memory/mmap.h>

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) { printf("PASS %s\n", m); pass++; } \
                         else { printf("FAIL %s\n", m); fail++; } } while (0)

int main(void) {
    struct pae_index ix;
    pae_split(0x12345678u, &ix);
    CHECK(ix.pdpt == 0 && ix.pd == ((0x12345678u >> 21) & 0x1FF) &&
          ix.pt == ((0x12345678u >> 12) & 0x1FF) && ix.off == 0x678,
          "pae_split 0x12345678");
    pae_split(0xFEE00020u, &ix);
    CHECK(ix.pdpt == 3 && ix.off == 0x20, "pae_split LAPIC 4GB ust bolge");
    pae_split(0xF8000000u, &ix);
    CHECK(ix.pdpt == 3 && ix.pd == 448 && ix.pt == 0, "pae_split SCRATCH_VADDR");

    /* 64-bit PTE: fiziksel adres + bayraklar + NX bit 63 */
    uint64_t pte = pae_make_pte(0x12345000u, PAGE_PRESENT | PAGE_RW | PAGE_USER, 1);
    CHECK(pae_pte_phys(pte) == 0x12345000u, "pte fiziksel adres 32-bit");
    CHECK(pae_pte_low(pte) & PAGE_PRESENT, "pte P biti");
    CHECK(!pae_pte_is_nx(pte), "NX yok (veri/code)");
    uint64_t nx = pae_make_pte(0x200000u, PAGE_PRESENT | PAGE_USER | PAGE_NX, 1);
    CHECK(pae_pte_is_nx(nx), "PAGE_NX -> bit63");
    CHECK(pae_pte_low(nx) == (0x200000u | PAGE_PRESENT | PAGE_USER), "NX low 32'ye sizmaz");
    uint64_t nonx = pae_make_pte(0x200000u, PAGE_PRESENT | PAGE_USER | PAGE_NX, 0);
    CHECK(!pae_pte_is_nx(nonx), "NX desteklenmezse bit63 kapali");

    /* PDE / PDPTE: upper-level NX olmaz; PDPTE'de bit1..2 MBZ */
    uint64_t pde = pae_make_table_entry(0x300000u, PAGE_PRESENT | PAGE_RW | PAGE_USER);
    CHECK(pae_pte_phys(pde) == 0x300000u, "PDE adres");
    CHECK((pae_pte_low(pde) & 0x7) == 0x7, "PDE P|RW|US");
    CHECK(!pae_pte_is_nx(pde), "PDE NX yok");
    uint64_t pdpte = pae_make_pdpte(0x400000u);
    CHECK(pae_pte_phys(pdpte) == 0x400000u, "PDPTE adres");
    CHECK((pae_pte_low(pdpte) & 0x7) == 1, "PDPTE yalniz P (bit1..2 rezerve=0)");

    /* W^X policy */
    CHECK(pae_wx_ok(PROT_READ) == 1, "W^X R ok");
    CHECK(pae_wx_ok(PROT_READ | PROT_WRITE) == 1, "W^X RW ok");
    CHECK(pae_wx_ok(PROT_READ | PROT_EXEC) == 1, "W^X RX ok");
    CHECK(pae_wx_ok(PROT_WRITE | PROT_EXEC) == 0, "W^X RWX red");
    CHECK(pae_wx_ok(PROT_READ | PROT_WRITE | PROT_EXEC) == 0, "W^X RWX+red red");

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
