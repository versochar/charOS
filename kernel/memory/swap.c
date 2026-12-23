/* 32-bit Swap + sayfa geri kazanım (reclaim) yöneticisi.
 *
 * - Blok cihaz (virtio-blk / NVMe) üzerinde 4KB slot'lardan swap alanı.
 * - Geri kazanım (clock / ikinci şans): yalnızca ÇALIŞMAYAN görevlerin
 *   (BLOCKED/READY), ölü olmayan ve geçerli cr3'ü olan adres uzayları taranır.
 *   Aday: present + user + CoW değil + frame ref==1. ACCESSED biti set ise
 *   bit temizlenir (ikinci şans); değilse içerik swap'a yazılır, PTE
 *   PTE_SWAP_MAKE(slot) girişine dönüştürülür, frame serbest bırakılır.
 * - page_fault_handler swap girişini görünce swap_fault_in() ile geri yükler.
 * - swap_daemon_tick() timer kesmesinden çağrılır; serbest frame azalınca
 *   toplu geri kazanım yapar.
 *
 * Kilit notu: swap_bitmap swap_lock ile korunur. Reclaim taraması BSP timer
 * kesmesinde koşar; proje zamanlayıcısı yalnızca BSP'de görev çalıştırdığı
 * için (task.c schedule: CPU!=0 erken döner) liste yürüyüşü tek çekirdek
 * varsayımına dayanır (32-bit SMP kısıtı; bkz. KNOWN_ISSUES).
 */
#include <memory/swap.h>
#include <memory/pmm.h>
#include <memory/paging.h>
#include <memory/mmap.h>
#include <process/task.h>
#include <drivers/blk.h>
#include <core/spinlock.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <string.h>

#define SWAP_MAX_SLOTS       32768u  /* 128MB swap alanı (32768 * 4KB) */
#define SWAP_BITMAP_WORDS    (SWAP_MAX_SLOTS / 32u)
#define SWAP_SECTORS_PER_SLOT (PMM_PAGE_SIZE / 512u)  /* 4KB = 8 sektör */

#define SWAP_LOW_WATER_FRAMES 512u   /* serbest frame bunun altına inince kazan */
#define SWAP_RECLAIM_BATCH    8      /* bir daemon turunda en çok sayfa */
#define SWAP_DAEMON_PERIOD    100u   /* tick (100Hz PIT -> ~1 sn) */

static uint32_t swap_bitmap[SWAP_BITMAP_WORDS];
static uint32_t swap_total_slots = 0;
static uint32_t swap_used_slots = 0;
static uint32_t swap_start_lba = 0;
static int swap_enabled = 0;
static spinlock_t swap_lock = SPINLOCK_INIT;

static uint32_t daemon_ticks = 0;
static uint32_t swap_reclaimed_count = 0;
static uint32_t swap_faultin_count = 0;

/* ============================================================
 * Swap alanı yönetimi
 * ============================================================ */

void swap_init(uint32_t start_lba, uint32_t num_slots) {
    if (num_slots == 0 || num_slots > SWAP_MAX_SLOTS) {
        vga_puts("[SWAP] Invalid slot count\n");
        return;
    }
    if (!blk_present()) {
        vga_puts("[SWAP] No block device available\n");
        return;
    }
    {
        uint32_t capacity = blk_capacity();
        /* start_lba sektör, num_slots 4KB sayfa: cihaz sınırını sektörde denetle */
        uint64_t need_end = (uint64_t)start_lba +
                            (uint64_t)num_slots * SWAP_SECTORS_PER_SLOT;
        if (need_end > (uint64_t)capacity) {
            vga_puts("[SWAP] Swap area exceeds device capacity\n");
            return;
        }
    }
    memset(swap_bitmap, 0, sizeof(swap_bitmap));
    swap_start_lba = start_lba;
    swap_total_slots = num_slots;
    swap_used_slots = 0;
    swap_enabled = 1;

    vga_puts("[SWAP] Initialized: "); vga_putdec(num_slots); vga_puts(" slots (");
    vga_putdec(num_slots * 4); vga_puts(" KB) at LBA "); vga_puthex(start_lba); vga_puts("\n");
    serial_puts("[SWAP] Initialized: "); serial_puthex(num_slots); serial_puts(" slots\n");
}

int swap_alloc_slot(uint32_t *slot_out) {
    if (!swap_enabled) return -1;
    spin_lock(&swap_lock);
    for (uint32_t i = 0; i < swap_total_slots; i++) {
        uint32_t word = i >> 5;
        uint32_t bit = i & 31;
        if (!(swap_bitmap[word] & (1u << bit))) {
            swap_bitmap[word] |= (1u << bit);
            swap_used_slots++;
            if (slot_out) *slot_out = i;
            spin_unlock(&swap_lock);
            return 0;
        }
    }
    spin_unlock(&swap_lock);
    return -2;  /* dolu */
}

void swap_free_slot(uint32_t slot) {
    if (!swap_enabled || slot >= swap_total_slots) return;
    spin_lock(&swap_lock);
    {
        uint32_t word = slot >> 5;
        uint32_t bit = slot & 31;
        if (swap_bitmap[word] & (1u << bit)) {
            swap_bitmap[word] &= ~(1u << bit);
            if (swap_used_slots > 0) swap_used_slots--;
        }
    }
    spin_unlock(&swap_lock);
}

int swap_write_page(uint32_t slot, const void *frame_buf) {
    uint32_t lba;
    if (!swap_enabled || slot >= swap_total_slots || !frame_buf) return -1;
    lba = swap_start_lba + slot * SWAP_SECTORS_PER_SLOT;
    for (uint32_t i = 0; i < SWAP_SECTORS_PER_SLOT; i++) {
        if (blk_write(lba + i, (const uint8_t*)frame_buf + i * 512) != 0) {
            serial_puts("[SWAP] Write failed at LBA "); serial_puthex(lba + i); serial_puts("\n");
            return -1;
        }
    }
    return 0;
}

int swap_read_page(uint32_t slot, void *frame_buf) {
    uint32_t lba;
    if (!swap_enabled || slot >= swap_total_slots || !frame_buf) return -1;
    lba = swap_start_lba + slot * SWAP_SECTORS_PER_SLOT;
    for (uint32_t i = 0; i < SWAP_SECTORS_PER_SLOT; i++) {
        if (blk_read(lba + i, (uint8_t*)frame_buf + i * 512) != 0) {
            serial_puts("[SWAP] Read failed at LBA "); serial_puthex(lba + i); serial_puts("\n");
            return -1;
        }
    }
    return 0;
}

int swap_page_out(uint32_t phys_frame) {
    uint32_t slot;
    void *virt;
    int ret;
    if (!swap_enabled) return -1;
    ret = swap_alloc_slot(&slot);
    if (ret != 0) return ret;
    virt = paging_scratch_phys(phys_frame);
    if (!virt) { swap_free_slot(slot); return -1; }
    ret = swap_write_page(slot, virt);
    if (ret != 0) { swap_free_slot(slot); return ret; }
    /* Slot numarası döner; çağıran PTE'yi/üst veriyi kendisi yönetir. */
    return (int)slot;
}

int swap_page_in(uint32_t slot, uint32_t phys_frame) {
    void *virt;
    int ret;
    if (!swap_enabled || slot >= swap_total_slots) return -1;
    virt = paging_scratch_phys(phys_frame);
    if (!virt) return -1;
    ret = swap_read_page(slot, virt);
    if (ret == 0) swap_free_slot(slot);
    return ret;
}

/* Page-fault yolundan swap girişini geri yükle (gerçek kullanılan yol). */
int swap_fault_in(uint32_t slot, uint32_t *frame_out) {
    uint32_t frame;
    if (!swap_enabled || slot >= swap_total_slots || !frame_out) return -1;
    frame = pmm_alloc_frame();
    if (!frame) return -1;
    if (swap_page_in(slot, frame) != 0) {
        pmm_free_frame(frame);
        return -1;
    }
    swap_faultin_count++;
    *frame_out = frame;
    return 0;
}

uint32_t swap_get_free_slots(void) {
    return swap_enabled ? (swap_total_slots - swap_used_slots) : 0;
}

uint32_t swap_get_used_slots(void) {
    return swap_used_slots;
}

uint32_t swap_get_reclaimed(void) { return swap_reclaimed_count; }
uint32_t swap_get_faultins(void) { return swap_faultin_count; }

void swap_dump_stats(void) {
    vga_puts("[SWAP] Total: "); vga_putdec(swap_total_slots);
    vga_puts(" Used: "); vga_putdec(swap_used_slots);
    vga_puts(" Free: "); vga_putdec(swap_get_free_slots()); vga_puts("\n");
}

/* ============================================================
 * Sayfa geri kazanımı (clock / ikinci şans)
 * ============================================================ */

/* Tek VA'yı değerlendir.
 * Dönüş: 1 evict edildi, 0 aday değil / ikinci şans, -1 swap dolu/hata. */
static int try_reclaim_va(struct task* t, uint32_t va) {
    uint32_t raw = paging_get_pte_raw_in_space(t->cr3, va);
    uint32_t phys, slot;
    static uint8_t pagebuf[PMM_PAGE_SIZE];
    void* src;

    if (!(raw & PAGE_PRESENT) || !(raw & PAGE_USER)) return 0;
    if (raw & PAGE_COW) return 0;                 /* CoW paylaşımı: dokunma */
    phys = raw & 0xFFFFF000u;
    if (!phys) return 0;
    if (pmm_get_ref(phys) != 1) return 0;         /* paylaşımlı frame */

    if (raw & PAGE_ACCESSED) {
        /* İkinci şans: A bitini temizle; bu turda atla. */
        paging_set_pte_raw_in_space(t->cr3, va, raw & ~PAGE_ACCESSED);
        return 0;
    }

    if (swap_alloc_slot(&slot) != 0) return -1;   /* swap dolu */

    src = paging_scratch_phys(phys);
    if (!src) { swap_free_slot(slot); return -1; }
    memcpy(pagebuf, src, PMM_PAGE_SIZE);
    if (swap_write_page(slot, pagebuf) != 0) { swap_free_slot(slot); return -1; }

    if (paging_set_pte_raw_in_space(t->cr3, va, PTE_SWAP_MAKE(slot)) != 0) {
        swap_free_slot(slot);
        return -1;
    }
    pmm_free_frame(phys);
    swap_reclaimed_count++;
    return 1;
}

static int try_reclaim_task(struct task* t, int budget, int* evicted) {
    for (int r = 0; r < t->user_region_count && *evicted < budget; r++) {
        uint32_t base = t->user_regions[r].base;
        uint32_t pages = t->user_regions[r].pages;
        for (uint32_t i = 0; i < pages && *evicted < budget; i++) {
            int v = try_reclaim_va(t, base + i * 0x1000u);
            if (v < 0) return v;
            if (v > 0) (*evicted)++;
        }
    }
    for (struct vm_area* v = t->vmas; v && *evicted < budget; v = v->next) {
        for (uint32_t va = v->start; va < v->end && *evicted < budget; va += 0x1000u) {
            int r = try_reclaim_va(t, va);
            if (r < 0) return r;
            if (r > 0) (*evicted)++;
        }
    }
    return 0;
}

int page_reclaim_scan(int target_pages) {
    int evicted = 0;
    if (!swap_enabled || target_pages <= 0) return 0;
    for (struct task* t = task_list; t && evicted < target_pages; t = t->next) {
        if (!t->cr3) continue;                              /* kernel görevi */
        if (t->state == TASK_DEAD || t->state == TASK_RUNNING) continue;
        if (try_reclaim_task(t, target_pages, &evicted) < 0) break;
    }
    return evicted;
}

int page_reclaim_one(void) {
    return page_reclaim_scan(1) > 0 ? 1 : 0;
}

/* ============================================================
 * Swap daemon (timer kesmesinden çağrılır)
 * ============================================================ */

void swap_daemon_tick(void) {
    if (!swap_enabled) return;
    if (++daemon_ticks < SWAP_DAEMON_PERIOD) return;
    daemon_ticks = 0;
    if (pmm_get_free_count() > SWAP_LOW_WATER_FRAMES) return;
    {
        int n = page_reclaim_scan(SWAP_RECLAIM_BATCH);
        if (n > 0) {
            serial_puts("[SWAP] reclaim "); serial_puthex((uint32_t)n);
            serial_puts(" pages\n");
        }
    }
}

/* ============================================================
 * Boot selftesti
 * ============================================================ */

void swap_test(void) {
    int ok = 1;
    uint32_t slot1 = 0, slot2 = 0;
    static uint8_t tb[PMM_PAGE_SIZE] __attribute__((aligned(4096)));

    vga_puts("[SWAP] Test...\n");
    serial_puts("[SWAP] Test\n");
    if (!swap_enabled) {
        vga_puts("[SWAP] Not enabled, skipping\n");
        return;
    }
    if (swap_alloc_slot(&slot1) != 0) {
        ok = 0;
    } else if (swap_alloc_slot(&slot2) != 0) {
        ok = 0;
        swap_free_slot(slot1);
    }
    if (ok) {
        for (uint32_t i = 0; i < PMM_PAGE_SIZE; i++) tb[i] = (uint8_t)(i ^ 0xA5);
        if (swap_write_page(slot1, tb) != 0) ok = 0;
        memset(tb, 0, sizeof(tb));
        if (ok && swap_read_page(slot1, tb) != 0) ok = 0;
        for (uint32_t i = 0; ok && i < PMM_PAGE_SIZE; i++)
            if (tb[i] != (uint8_t)(i ^ 0xA5)) ok = 0;
        swap_free_slot(slot1);
        swap_free_slot(slot2);
    }
    vga_puts(ok ? "[SWAP] selftest [PASS]\n" : "[SWAP] selftest [FAIL]\n");
    serial_puts(ok ? "[SWAP] selftest [PASS]\n" : "[SWAP] selftest [FAIL]\n");
}
