#ifndef CHAROS_MEMORY_SWAP_H
#define CHAROS_MEMORY_SWAP_H

#include <stdint.h>

/* 32-bit swap + sayfa geri kazanım (reclaim) arayüzü. */

/* Swap alanını blok cihaz üzerinde başlat (start_lba = 512B sektör,
 * num_slots = 4KB sayfa slotu). */
void swap_init(uint32_t start_lba, uint32_t num_slots);

int swap_alloc_slot(uint32_t *slot_out);
void swap_free_slot(uint32_t slot);

int swap_write_page(uint32_t slot, const void *frame_buf);
int swap_read_page(uint32_t slot, void *frame_buf);

int swap_page_out(uint32_t phys_frame);
int swap_page_in(uint32_t slot, uint32_t phys_frame);

uint32_t swap_get_free_slots(void);
uint32_t swap_get_used_slots(void);
void swap_dump_stats(void);

/* ---- Sayfa geri kazanımı (clock / ikinci şans) ---- */

/* Kurallara uyan (çalışmayan görev, present+user, CoW olmayan, ref==1)
 * sayfalardan en fazla target_pages kadarını swap'a yazıp serbest bırakır.
 * Dönüş: geri kazanılan sayfa sayısı (>=0). */
int page_reclaim_scan(int target_pages);
/* Tek sayfa geri kazan: 1 evict edildi / 0 aday yok. */
int page_reclaim_one(void);

/* Page-fault yolundan swap girişini geri yükle. Başarıda 0 ve *frame_out'a
 * yeni fiziksel frame; slot tüketilir. Başarısızlıkta -1, frame iade edilir. */
int swap_fault_in(uint32_t slot, uint32_t *frame_out);

/* İstatistikler */
uint32_t swap_get_reclaimed(void);
uint32_t swap_get_faultins(void);

/* Timer kesmesinden her tick çağrılır; kendi içinde periyodik çalışır. */
void swap_daemon_tick(void);

/* Boot selftesti (slot tahsisi + yaz/oku bütünlüğü). */
void swap_test(void);

#endif
