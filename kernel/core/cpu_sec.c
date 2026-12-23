/* 3C: CPU güvenlik özellikleri — SMEP/SMAP algılama ve CR4 etkinleştirme. */
#include <core/cpu_sec.h>

int cpu_sec_smep_on = 0;
int cpu_sec_smap_on = 0;

static int g_detect_smep = 0;
static int g_detect_smap = 0;

static void cpuid_raw(uint32_t leaf, uint32_t sub, uint32_t* a, uint32_t* b,
                      uint32_t* c, uint32_t* d) {
    uint32_t eax, ebx, ecx, edx;
    __asm__ volatile("cpuid"
                     : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                     : "a"(leaf), "c"(sub));
    if (a) *a = eax;
    if (b) *b = ebx;
    if (c) *c = ecx;
    if (d) *d = edx;
}

int cpu_sec_detect(void) {
    uint32_t maxleaf = 0, ebx = 0;
    g_detect_smep = 0;
    g_detect_smap = 0;
    cpuid_raw(0, 0, &maxleaf, 0, 0, 0);
    if (maxleaf >= 7) {
        cpuid_raw(7, 0, 0, &ebx, 0, 0);
        if (ebx & (1u << 7))  g_detect_smep = 1;
        if (ebx & (1u << 20)) g_detect_smap = 1;
    }
    return g_detect_smep | (g_detect_smap << 1);
}

uint32_t cpu_sec_cr4(void) {
    uint32_t v;
    __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    return v;
}

static void cpu_sec_write_cr4(uint32_t v) {
    __asm__ volatile("mov %0, %%cr4" :: "r"(v) : "memory");
}

void cpu_sec_init(void) {
    cpu_sec_detect();
    uint32_t cr4 = cpu_sec_cr4();
    if (g_detect_smep) cr4 |= (1u << 20);
    if (g_detect_smap) cr4 |= (1u << 21);
    cpu_sec_write_cr4(cr4);
    cr4 = cpu_sec_cr4();
    cpu_sec_smep_on = (g_detect_smep && (cr4 & (1u << 20))) ? 1 : 0;
    cpu_sec_smap_on = (g_detect_smap && (cr4 & (1u << 21))) ? 1 : 0;
}

int cpu_sec_selftest(void) {
    uint32_t cr4 = cpu_sec_cr4();
    if (cpu_sec_smep_on && !(cr4 & (1u << 20))) return -1;
    if (cpu_sec_smap_on && !(cr4 & (1u << 21))) return -2;
    if (!cpu_sec_smep_on && g_detect_smep) return -3;
    if (!cpu_sec_smap_on && g_detect_smap) return -4;
    return 0;
}
