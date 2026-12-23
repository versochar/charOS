/* 3G: Kullanıcı ASLR aralık/hizalama/dağılım host testi. */
#include <stdio.h>
#include <stdint.h>
#include <core/aslr.h>

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) { printf("PASS %s\n", m); pass++; } \
                         else { printf("FAIL %s\n", m); fail++; } } while (0)

int main(void) {
    CHECK((ASLR_STACK_MIN & 0xFFF) == 0 && (ASLR_STACK_MAX & 0xFFF) == 0, "stack sinirlari sayfa hizali");
    CHECK((ASLR_BRK_MIN & 0xFFF) == 0 && (ASLR_BRK_MAX & 0xFFF) == 0, "brk sinirlari sayfa hizali");
    CHECK((ASLR_MMAP_MIN & 0xFFF) == 0 && (ASLR_MMAP_MAX & 0xFFF) == 0, "mmap sinirlari sayfa hizali");
    CHECK(ASLR_CODE_LIMIT < ASLR_STACK_MIN, "kod siniri stack tabaninin altinda");
    CHECK(ASLR_STACK_MAX + ASLR_STACK_SIZE <= ASLR_MMAP_MIN, "stack ustu mmap ile cakismaz");
    CHECK(ASLR_BRK_MAX < 0x6000000u, "brk max BRK_MAX altinda");

    uint32_t s0 = aslr_stack_base(0);
    uint32_t s1 = aslr_stack_base(12345);
    CHECK(s0 == ASLR_STACK_MIN, "entropy=0 -> min stack");
    CHECK((s0 & 0xFFF) == 0 && (s1 & 0xFFF) == 0, "stack tabanlari 4KB hizali");
    CHECK(s0 >= ASLR_STACK_MIN && s1 >= ASLR_STACK_MIN, "stack alt sinir");
    CHECK(s0 + ASLR_STACK_SIZE <= ASLR_STACK_MAX && s1 + ASLR_STACK_SIZE <= ASLR_STACK_MAX,
          "stack ust sinir");
    CHECK(aslr_stack_base(12345) == s1, "stack deterministik");

    uint32_t b0 = aslr_brk_base(0);
    uint32_t b1 = aslr_brk_base(0xFFFF);
    CHECK(b0 == ASLR_BRK_MIN, "entropy=0 -> min brk");
    CHECK((b1 & 0xFFF) == 0, "brk 4KB hizali");
    CHECK(b1 >= ASLR_BRK_MIN && b1 <= ASLR_BRK_MAX, "brk aralikta");
    CHECK(aslr_stack_base(0) != aslr_stack_base(1000), "farkli entropy farkli stack");
    CHECK(aslr_brk_base(1) != aslr_brk_base(2), "farkli entropy farkli brk");

    /* Mmap: len sigar, sayfa hizali, aralikta */
    uint32_t m0 = aslr_mmap_addr(0, 4096);
    uint32_t m1 = aslr_mmap_addr(777, 0x10000);
    CHECK(m0 == ASLR_MMAP_MIN, "entropy=0 -> mmap min");
    CHECK((m1 & 0xFFF) == 0, "mmap 4KB hizali");
    CHECK(m1 >= ASLR_MMAP_MIN, "mmap alt sinir");
    CHECK(m1 + 0x10000 <= ASLR_MMAP_MAX, "mmap ust sinir (len ile)");
    CHECK(aslr_mmap_addr(0, 0) == 0, "len=0 -> 0");
    CHECK(aslr_mmap_addr(0, ASLR_MMAP_MAX - ASLR_MMAP_MIN + 1) == 0, "asiri len -> 0");
    CHECK(aslr_mmap_addr(1, ASLR_MMAP_MAX - ASLR_MMAP_MIN) == ASLR_MMAP_MIN, "tam boy len tek yuva");
    /* 100 örnekte farklı konumlar */
    int diff = 0; uint32_t prev = aslr_mmap_addr(1, 4096);
    for (uint32_t i = 2; i < 102; i++) {
        uint32_t v = aslr_mmap_addr(i * 7919u, 4096);
        if (v != prev) diff++;
        prev = v;
        if ((v & 0xFFF) || v < ASLR_MMAP_MIN || v + 4096 > ASLR_MMAP_MAX) fail++;
    }
    CHECK(diff > 90, "mmap 100 ornekte cesitli konumlar");
    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
