#ifndef CHAROS_CORE_ASLR_H
#define CHAROS_CORE_ASLR_H

/* 3G: Kullanıcı adres alanı ASLR aralıkları ve seçim yardımcıları.
 * Stack: [0x1300000, 0x1E00000] 4KB hizalı taban (16KB yığın; büyüme
 * penceresi 1MB aşağı -> kod sınırı 0x1200000'nin üstünde kalır).
 * Brk:   [0x5000000, 0x5800000] 4KB hizalı taban (BRK_MAX 0x6000000).
 * Mmap/kütüphane: [0x3000000, 0x4000000] rastgele sayfa yuvası.
 * Saf mantık; host testi vardır (deterministik girdi ile). */

#include <stdint.h>

#define ASLR_STACK_MIN   0x1300000u
#define ASLR_STACK_MAX   0x1E00000u
#define ASLR_STACK_SIZE  0x4000u
#define ASLR_CODE_LIMIT  0x1200000u
#define ASLR_BRK_MIN     0x5000000u
#define ASLR_BRK_MAX     0x5800000u
#define ASLR_MMAP_MIN    0x3000000u
#define ASLR_MMAP_MAX    0x4000000u
#define ASLR_PAGE        0x1000u

uint32_t aslr_pick(uint32_t entropy, uint32_t min, uint32_t max, uint32_t align);
uint32_t aslr_stack_base(uint32_t entropy);
uint32_t aslr_brk_base(uint32_t entropy);
uint32_t aslr_mmap_addr(uint32_t entropy, uint32_t len); /* 0: sığmaz */

#endif
