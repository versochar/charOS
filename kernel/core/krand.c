/* 3B: Çekirdek entropi karıştırıcı (ASLR / canary). Freestanding. */
#include <core/krand.h>

static uint32_t krand_state = 0x9E3779B9u;

void krand_stir(uint32_t extra) {
    krand_state ^= extra + 0x7F4A7C15u;
    krand_state = (krand_state << 13) | (krand_state >> 19);
    krand_state *= 0x5BD1E995u;
    if (!krand_state) krand_state = 0xA341316Cu;
}

uint32_t krand_next(void) {
    uint32_t lo, hi;
    /* rdtsc hem 32-bit hem 64-bit derlemede geçerlidir */
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    uint32_t x = lo ^ (hi * 0x85EBCA6Bu) ^ krand_state;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    krand_state = x ? x : 0x6D2B79F5u;
    return x;
}
