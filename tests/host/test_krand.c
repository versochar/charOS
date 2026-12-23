/* 3B: krand entropi karistirici host testi (gerçek krand.c). */
#include <stdio.h>
#include <stdint.h>
#include <core/krand.h>
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) { printf("PASS %s\n", m); pass++; } \
                         else { printf("FAIL %s\n", m); fail++; } } while (0)
int main(void) {
    uint32_t a = krand_next(), b = krand_next(), c = krand_next();
    CHECK(a != 0, "krand sifir degil");
    CHECK(a != b && b != c && a != c, "ardisik degerler farkli");
    krand_stir(0x12345678u);
    uint32_t d = krand_next();
    CHECK(d != c, "stir sonrasi degisim");
    int diff = 0; uint32_t prev = krand_next();
    for (int i = 0; i < 32; i++) { uint32_t v = krand_next(); if (v != prev) diff++; prev = v; }
    CHECK(diff >= 30, "32 ornekte yuksek cesitlilik");
    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
