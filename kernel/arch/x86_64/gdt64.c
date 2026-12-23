/* 31G: GDT64 + TSS64 (gerçek TSS: rsp0 + ltr). */
#include "arch/x86_64/longmode.h"

extern u64 gdt64_table[]; /* boot64.s: 5 yuva (null, code64, data64, tss low/high) */
extern struct { u16 limit; u64 base; } gdt64_ptr;

struct tss64 {
    u32 reserved0;
    u64 rsp0, rsp1, rsp2;
    u64 reserved1;
    u64 ist[7];
    u64 reserved2;
    u16 reserved3;
    u16 iomap;
} __attribute__((packed));

static struct tss64 tss64_entry;
static u64 tss64_rsp0 = 0;

void tss64_set_rsp0(u64 rsp0) {
    tss64_rsp0 = rsp0;
    tss64_entry.rsp0 = rsp0;
}

void gdt64_load(void) {
    __asm__ volatile("lgdt %0" :: "m"(gdt64_ptr) : "memory");
    /* long mode'da data segment seçicileri 0x10'a çekilir (CS zaten 0x08) */
    __asm__ volatile(
        "mov $0x10, %%ax; mov %%ax, %%ds; mov %%ax, %%es; mov %%ax, %%ss; "
        "mov %%ax, %%gs; mov %%ax, %%fs"
        ::: "rax", "memory");
}

void tss64_init(void) {
    u64 base = (u64)&tss64_entry;
    u64 limit = sizeof(tss64_entry) - 1;
    for (unsigned i = 0; i < sizeof(tss64_entry); i++)
        ((unsigned char *)&tss64_entry)[i] = 0;
    tss64_entry.rsp0 = tss64_rsp0;
    tss64_entry.iomap = sizeof(tss64_entry); /* I/O bitmap yok: 3. halka I/O'su #GP */

    /* 16 baytlık 64-bit TSS system descriptor'ı (yuva 3 ve 4 -> seçici 0x18) */
    gdt64_table[3] = (limit & 0xFFFFULL) |
                     ((base & 0xFFFFFFULL) << 16) |
                     (0x89ULL << 40) |
                     (((limit >> 16) & 0xFULL) << 48) |
                     (((base >> 24) & 0xFFULL) << 56);
    gdt64_table[4] = (base >> 32) & 0xFFFFFFFFULL;

    /* GDT'yi taze limit (39) ile yeniden yükle, sonra LTR */
    __asm__ volatile("lgdt %0" :: "m"(gdt64_ptr) : "memory");
    __asm__ volatile(
        "mov $0x10, %%ax; mov %%ax, %%ds; mov %%ax, %%es; mov %%ax, %%ss;"
        ::: "rax", "memory");
    {
        u16 sel = 0x18;
        __asm__ volatile("ltr %0" :: "r"(sel) : "memory");
    }
}
