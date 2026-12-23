#ifndef CHAROS_CORE_KRAND_H
#define CHAROS_CORE_KRAND_H

/* 3B: Çekirdek içi hızlı entropi kaynağı (ASLR, stack canary tohumu).
 * rdtsc + karıştırıcı; bloklamaz, kriptografik iddiası yoktur. */
#include <stdint.h>

uint32_t krand_next(void);
void krand_stir(uint32_t extra);

#endif
