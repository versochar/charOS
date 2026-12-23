#ifndef CHAROS_MEMORY_PMM_H
#define CHAROS_MEMORY_PMM_H

#include <stdint.h>

#define PMM_PAGE_SIZE    4096
/* 32-bit fiziksel adres sınırı. 64-bit sabit: 32-bit derlemede 4UL taşar! */
#define PMM_MAX_MEMORY_32BIT  (0x100000000ULL)  // 4GB limit for 32-bit phys

// Dynamic limits - set at runtime by pmm_init
extern uint64_t pmm_max_memory;
extern uint32_t pmm_max_frames;
extern uint32_t pmm_bitmap_size;
extern uint8_t* pmm_bitmap;
extern uint16_t* pmm_refcount;
/* Bitmap/refcount bölgesinin sonu - kheap bundan SONRA başlamalı */
extern uint32_t pmm_metadata_end;

/* Multiboot info (Multiboot1) */
struct multiboot_info {
    uint32_t flags;
    uint32_t mem_lower;
    uint32_t mem_upper;
    uint32_t boot_device;
    uint32_t cmdline;
    uint32_t mods_count;
    uint32_t mods_addr;
    uint32_t syms[4];
    uint32_t mmap_length;
    uint32_t mmap_addr;
    uint32_t drives_length;
    uint32_t drives_addr;
    uint32_t config_table;
    uint32_t boot_loader_name;
    uint32_t apm_table;
    uint32_t vbe_control_info;
    uint32_t vbe_mode_info;
    uint16_t vbe_mode;
    uint16_t vbe_interface_seg;
    uint16_t vbe_interface_off;
    uint16_t vbe_interface_len;
} __attribute__((packed));

struct multiboot_mmap_entry {
    uint32_t size;
    uint64_t base_addr;
    uint64_t length;
    uint32_t type;
} __attribute__((packed));

void pmm_init(uint32_t mboot_ptr);
uint32_t pmm_alloc_frame(void);
void pmm_free_frame(uint32_t phys);
void pmm_reserve(uint32_t base, uint32_t length); /* 14G: havuzdan düş */
void pmm_inc_ref(uint32_t phys);
void pmm_dec_ref(uint32_t phys);
int pmm_get_ref(uint32_t phys);
uint32_t pmm_get_free_count(void);
uint32_t pmm_get_total_count(void);
void pmm_test(void);

#endif