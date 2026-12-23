#ifndef CHAROS_CORE_CPU_SEC_H
#define CHAROS_CORE_CPU_SEC_H

/* 3C: SMEP/SMAP (CR4 bit 20/21) + kullanıcı bellek erişimi için STAC/CLAC.
 * SMEP: çekirdek modunda kullanıcı sayfalarından kod çalıştırmayı engeller.
 * SMAP: çekirdek modunda kullanıcı sayfalarına veri erişimini engeller;
 *       yalnız STAC ile AC=1 yapılmış kritik bölgelerde izin verilir.
 * Host testleri __CHAROS_KERNEL__ tanımsız derler: stac/clac no-op olur. */
#include <stdint.h>

extern int cpu_sec_smep_on;
extern int cpu_sec_smap_on;

int  cpu_sec_detect(void);   /* bit0=SMEP, bit1=SMAP (CPUID) */
void cpu_sec_init(void);     /* desteklenenleri CR4'te açar */
int  cpu_sec_selftest(void); /* 0 = CR4 durumu askıdaki bayraklarla tutarlı */
uint32_t cpu_sec_cr4(void);

static inline void cpu_sec_stac(void) {
#ifdef __CHAROS_KERNEL__
    if (cpu_sec_smap_on) __asm__ volatile("stac" ::: "memory");
#endif
}

static inline void cpu_sec_clac(void) {
#ifdef __CHAROS_KERNEL__
    if (cpu_sec_smap_on) __asm__ volatile("clac" ::: "memory");
#endif
}

#endif
