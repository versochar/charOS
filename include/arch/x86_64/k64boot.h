/* 64-bit kernel boot bilgisi — UEFI loader64 ile kernel64 arasında paylaşılır.
 * Freestanding; hem MS ABI UEFI yükleyicisi hem SysV ABI çekirdek derler. */
#ifndef CHAROS_K64BOOT_H
#define CHAROS_K64BOOT_H

#define K64_BOOT_MAGIC  0x434841524F533634ULL  /* "CHAROS64" */
#define K64_MMAP_MAX    128

/* type: 1 = kullanılabilir RAM (EfiConventionalMemory), 2 = ayrılmış */
struct k64_mmap_entry {
    unsigned long long base;
    unsigned long long length;
    unsigned int type;
    unsigned int pad;
};

struct k64_bootinfo {
    unsigned long long magic;
    unsigned long long kernel_load_base;
    unsigned long long kernel_size;
    unsigned long long stack_top;
    unsigned long long fb_base;
    unsigned int fb_width;
    unsigned int fb_height;
    unsigned int fb_pitch;
    unsigned int fb_bpp;
    unsigned int hw_mode;      /* boot/hwtest varsa 1: fiziksel dogrulama modu */
    unsigned int hw_reserved;
    unsigned int gui_mode;     /* boot/gui.mode varsa 1: etkilesimli GUI modu */
    unsigned int gui_reserved;
    unsigned long long i3conf_addr; /* loader64'un okudugu /boot/i3.conf fiziksel adresi */
    unsigned int i3conf_size;
    unsigned int i3conf_reserved;
    unsigned int mmap_count;
    unsigned long long rsdp;
    unsigned int bsp_apic_id;
    unsigned int lapic_count;
    unsigned int lapic_ids[8];
    struct k64_mmap_entry mmap[K64_MMAP_MAX];
};

#endif
