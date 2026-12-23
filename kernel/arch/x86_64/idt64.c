/* 31F: IDT64 + gerçek syscall MSR kurulumu (STAR/LSTAR/SFMASK + EFER.SCE). */
#include "arch/x86_64/longmode.h"

struct idt64_entry { u64 low; u64 high; } __attribute__((packed));
static struct idt64_entry idt64[256];
static struct { u16 limit; u64 base; } __attribute__((packed)) idtr64;

extern u64 k64_vec_table[32];
extern void k64_vec_default(void);
extern void k64_syscall_stub(void);
extern void k64_irq0_stub(void);
extern void k64_irq1_stub(void);
extern void k64_irq12_stub(void);
extern void k64_ap_timer_stub(void);
extern void k64_tlb_stub(void);

#define MSR_EFER  0xC0000080u
#define MSR_STAR  0xC0000081u
#define MSR_LSTAR 0xC0000082u
#define MSR_FMASK 0xC0000084u
/* SYSRETQ: CS = STAR[63:48]+16 |3 = 0x33 (user code), SS = +8|3 = 0x2B
 * SYSCALL: CS = STAR[47:32] = 0x08 (kernel code), SS = 0x10 (kernel data) */
#define K64_STAR_VALUE ((0x23ULL << 48) | (0x08ULL << 32))
#define K64_FMASK_VALUE 0x47700ULL

static void msr_write(u32 msr, u64 val) {
    __asm__ volatile("wrmsr" :: "c"(msr), "a"((u32)val), "d"((u32)(val >> 32)) : "memory");
}
static u64 msr_read(u32 msr) {
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((u64)hi << 32) | (u64)lo;
}

static void idt64_set(int n, u64 handler) {
    idt64[n].low  = (handler & 0xFFFFULL) | (0x08ULL << 16) | (0x8E00ULL << 32) |
                    ((handler & 0xFFFF0000ULL) << 32);
    idt64[n].high = (handler >> 32);
}

void idt64_init(void) {
    for (int i = 0; i < 256; i++) idt64_set(i, (u64)k64_vec_default);
    for (int i = 0; i < 32; i++) idt64_set(i, k64_vec_table[i]);
    /* 31L: PIT timer IRQ0 -> vektor 0x20 (DPL0 interrupt gate) */
    idt64_set(0x20, (u64)k64_irq0_stub);
    /* M1D: PS/2 klavye IRQ1 -> 0x21, fare IRQ12 -> 0x2C */
    idt64_set(0x21, (u64)k64_irq1_stub);
    idt64_set(0x2C, (u64)k64_irq12_stub);
    /* 31X: AP LAPIC timer -> vektor 0x40 */
    idt64_set(0x40, (u64)k64_ap_timer_stub);
    /* Faz 3.9: TLB shootdown IPI -> vektor 0x50 */
    idt64_set(0x50, (u64)k64_tlb_stub);
    /* 0x80: kullanıcı yazılım kesmesi kapısı (DPL=3, trap gate 0xEE) */
    {
        u64 h = (u64)k64_vec_default;
        idt64[0x80].low  = (h & 0xFFFFULL) | (0x08ULL << 16) | (0xEE00ULL << 32) |
                           ((h & 0xFFFF0000ULL) << 32);
        idt64[0x80].high = (h >> 32);
    }
    idtr64.limit = sizeof(idt64) - 1;
    idtr64.base = (u64)idt64;
    __asm__ volatile("lidt %0" :: "m"(idtr64) : "memory");
}

void idt64_reload(void) {
    __asm__ volatile("lidt %0" :: "m"(idtr64) : "memory");
}

void syscall64_init(void) {
    u64 efer = msr_read(MSR_EFER);
    msr_write(MSR_EFER, efer | 1ULL);          /* SCE: syscall/sysret etkin */
    msr_write(MSR_STAR, K64_STAR_VALUE);
    msr_write(MSR_LSTAR, (u64)&k64_syscall_stub);
    msr_write(MSR_FMASK, K64_FMASK_VALUE);
}

int syscall64_selftest(void) {
    if (!(msr_read(MSR_EFER) & 1ULL)) return -1;
    if (msr_read(MSR_STAR) != K64_STAR_VALUE) return -2;
    if (msr_read(MSR_LSTAR) != (u64)&k64_syscall_stub) return -3;
    if (msr_read(MSR_FMASK) != K64_FMASK_VALUE) return -4;
    return 0;
}
