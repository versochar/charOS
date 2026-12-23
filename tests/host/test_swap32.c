/* Swap + sayfa geri kazanım (reclaim) host testi - GERÇEK kernel/memory/swap.c.
 * Donanım (blk RAM-disk, pmm, paging PTE tablosu, task) sahtelenir.
 * Doğrular: swap_init sınır denetimi, ikinci-şans (ACCESSED), evict+swap-in
 * içerik bütünlüğü, CoW/paylaşımlı/running/kernel-task atlaması, VMA sayfası,
 * swap dolu davranışı ve daemon periyot/eşik mantığı. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <memory/swap.h>
#include <memory/pmm.h>
#include <memory/paging.h>
#include <memory/mmap.h>
#include <process/task.h>

/* ---- sahte fiziksel frame'ler ---- */
#define NFRAMES 16
#define FRAME_SZ 4096
static uint8_t frames[NFRAMES][FRAME_SZ];
static int f_used[NFRAMES];
static int f_ref[NFRAMES];

uint32_t pmm_alloc_frame(void) {
    for (int i = 1; i < NFRAMES; i++) {
        if (!f_used[i]) { f_used[i] = 1; f_ref[i] = 1; return (uint32_t)i * FRAME_SZ; }
    }
    return 0;
}
void pmm_free_frame(uint32_t phys) {
    int f = (int)(phys / FRAME_SZ);
    if (f <= 0 || f >= NFRAMES || !f_used[f]) return;
    if (f_ref[f] > 1) { f_ref[f]--; return; }
    f_ref[f] = 0; f_used[f] = 0;
}
int pmm_get_ref(uint32_t phys) {
    int f = (int)(phys / FRAME_SZ);
    if (f < 0 || f >= NFRAMES || !f_used[f]) return -1;
    return f_ref[f];
}
static int free_override = -1;
uint32_t pmm_get_free_count(void) {
    if (free_override >= 0) return (uint32_t)free_override;
    uint32_t c = 0;
    for (int i = 1; i < NFRAMES; i++) if (!f_used[i]) c++;
    return c;
}

/* ---- sahte sayfa tablosu: (cr3, va) -> ham PTE ---- */
#define NPTE 16
struct pte_ent { uint32_t cr3, va, raw; };
static struct pte_ent ptes[NPTE];
static int npte;
static struct pte_ent* pte_find(uint32_t cr3, uint32_t va) {
    for (int i = 0; i < npte; i++)
        if (ptes[i].cr3 == cr3 && ptes[i].va == va) return &ptes[i];
    return 0;
}
uint32_t paging_get_pte_raw_in_space(uint32_t cr3, uint32_t virt) {
    struct pte_ent* p = pte_find(cr3, virt);
    return p ? p->raw : 0;
}
int paging_set_pte_raw_in_space(uint32_t cr3, uint32_t virt, uint32_t raw) {
    struct pte_ent* p = pte_find(cr3, virt);
    if (!p) return -1;
    p->raw = raw;
    return 0;
}
void* paging_scratch_phys(uint32_t phys) {
    int f = (int)(phys / FRAME_SZ);
    if (f < 0 || f >= NFRAMES) return 0;
    return frames[f];
}

/* ---- sahte blok cihaz (RAM disk) ---- */
#define DISK_SECTORS 4096
static uint8_t disk[DISK_SECTORS * 512];
int blk_present(void) { return 1; }
uint32_t blk_capacity(void) { return DISK_SECTORS; }
int blk_read(uint32_t lba, void* buf) {
    if (lba >= DISK_SECTORS) return -1;
    memcpy(buf, disk + (size_t)lba * 512, 512);
    return 0;
}
int blk_write(uint32_t lba, const void* buf) {
    if (lba >= DISK_SECTORS) return -1;
    memcpy(disk + (size_t)lba * 512, buf, 512);
    return 0;
}

/* ---- sahte task listesi ---- */
static struct task the_task;
static struct vm_area the_vma;
struct task* task_list = 0;

/* ---- sahte spinlock (tek iş parçacıklı) ---- */
void spin_lock(spinlock_t* l) { (void)l; }
void spin_unlock(spinlock_t* l) { (void)l; }
int spin_trylock(spinlock_t* l) { (void)l; return 1; }
void spin_lock_irqsave(spinlock_t* l, uint32_t* f) { (void)l; if (f) *f = 0; }
void spin_unlock_irqrestore(spinlock_t* l, uint32_t f) { (void)l; (void)f; }

/* ---- çıktı ---- */
void vga_puts(const char* s) { (void)s; }
void vga_putdec(uint32_t v) { (void)v; }
void vga_puthex(uint32_t v) { (void)v; }
void serial_puts(const char* s) { (void)s; }
void serial_puthex(uint32_t v) { (void)v; }

/* ---- yardımcılar ---- */
static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

#define VA_BASE 0x400000u
#define VA_VMA  0x500000u

static void reset_env(void) {
    memset(frames, 0, sizeof(frames));
    memset(f_used, 0, sizeof(f_used));
    memset(f_ref, 0, sizeof(f_ref));
    f_used[0] = 1; f_ref[0] = 1; /* null frame ayrılmış */
    npte = 0;
    memset(&the_task, 0, sizeof(the_task));
    the_task.pid = 7;
    the_task.cr3 = 0x1000;
    the_task.state = TASK_BLOCKED;
    the_task.user_region_count = 1;
    the_task.user_regions[0].base = VA_BASE;
    the_task.user_regions[0].pages = 4;
    memset(&the_vma, 0, sizeof(the_vma));
    the_vma.start = VA_VMA; the_vma.end = VA_VMA + 0x2000;
    the_task.vmas = &the_vma;
    task_list = &the_task;
    free_override = -1;
}

/* Frame'e desen yaz, kullanımda işaretle, VA'ya PTE ekle. */
static uint32_t map_page(uint32_t va, int frame_idx, uint8_t seed, uint32_t extra_flags) {
    for (int i = 0; i < FRAME_SZ; i++) frames[frame_idx][i] = (uint8_t)(i * 7 + seed);
    f_used[frame_idx] = 1; f_ref[frame_idx] = 1;
    ptes[npte].cr3 = the_task.cr3;
    ptes[npte].va = va;
    ptes[npte].raw = ((uint32_t)frame_idx * FRAME_SZ) | PAGE_PRESENT | PAGE_USER | PAGE_RW | extra_flags;
    npte++;
    return ((uint32_t)frame_idx * FRAME_SZ);
}

static int frame_matches(int frame_idx, uint8_t seed) {
    for (int i = 0; i < FRAME_SZ; i++)
        if (frames[frame_idx][i] != (uint8_t)(i * 7 + seed)) return 0;
    return 1;
}

int main(void) {
    /* 1. swap_init sınır denetimi (sektör/slot birimi) */
    swap_init(4000, 64); /* 4000 + 64*8 = 4512 > 4096 sektör -> red */
    CHECK(swap_get_free_slots() == 0, "swap_init: kapasite asimi reddedildi");
    swap_init(2048, 64);
    CHECK(swap_get_free_slots() == 64 && swap_get_used_slots() == 0,
          "swap_init: 64 slot hazir");

    /* 2. Temel evict + swap-in içerik bütünlüğü */
    reset_env();
    map_page(VA_BASE, 1, 0x11, 0);
    {
        int r = page_reclaim_scan(1);
        uint32_t raw = paging_get_pte_raw_in_space(the_task.cr3, VA_BASE);
        CHECK(r == 1, "reclaim: sayfa evict edildi");
        CHECK(!(raw & PAGE_PRESENT) && (raw & PTE_SWAP_MARK), "PTE swap girisi oldu");
        CHECK(swap_get_used_slots() == 1, "swap slot tahsis edildi");
        CHECK(pmm_get_ref(1 * FRAME_SZ) == -1, "fiziksel frame serbest birakildi");
        uint32_t slot = PTE_SWAP_SLOT(raw), nf = 0;
        CHECK(swap_fault_in(slot, &nf) == 0, "swap_fault_in basarili");
        CHECK(nf != 0 && frame_matches((int)(nf / FRAME_SZ), 0x11),
              "swap-in icerik birebir ayni");
        CHECK(swap_get_used_slots() == 0, "swap-in slotu serbest birakti");
        CHECK(swap_get_reclaimed() >= 1 && swap_get_faultins() >= 1, "istatistik arttı");
        pmm_free_frame(nf);
    }

    /* 3. İkinci şans: ACCESSED biti set sayfa ilk turda atlanır */
    reset_env();
    map_page(VA_BASE, 2, 0x22, PAGE_ACCESSED);
    {
        uint32_t raw0 = paging_get_pte_raw_in_space(the_task.cr3, VA_BASE);
        CHECK((raw0 & PAGE_ACCESSED) != 0, "baslangic: ACCESSED set");
        CHECK(page_reclaim_scan(1) == 0, "ikinci sans: ilk turda evict yok");
        raw0 = paging_get_pte_raw_in_space(the_task.cr3, VA_BASE);
        CHECK((raw0 & PAGE_PRESENT) && !(raw0 & PAGE_ACCESSED), "ACCESSED temizlendi, sayfa present");
        CHECK(f_used[2] == 1, "frame hala kullanimda");
        CHECK(page_reclaim_scan(1) == 1, "ikinci turda evict edildi");
        {
            uint32_t raw = paging_get_pte_raw_in_space(the_task.cr3, VA_BASE);
            uint32_t slot = PTE_SWAP_SLOT(raw), nf = 0;
            CHECK((raw & PTE_SWAP_MARK) && !(raw & PAGE_PRESENT), "PTE swap girisi");
            CHECK(swap_fault_in(slot, &nf) == 0 && frame_matches((int)(nf / FRAME_SZ), 0x22),
                  "ikinci sans sonrasi swap-in icerik dogru");
            pmm_free_frame(nf);
        }
    }

    /* 4. CoW sayfası atlanır */
    reset_env();
    map_page(VA_BASE, 3, 0x33, PAGE_COW);
    CHECK(page_reclaim_scan(1) == 0, "CoW sayfa atlandi");
    CHECK(paging_get_pte_raw_in_space(the_task.cr3, VA_BASE) & PAGE_PRESENT, "CoW PTE degismedi");
    CHECK(f_used[3] == 1, "CoW frame korundu");

    /* 5. Paylaşımlı (ref>1) frame atlanır */
    reset_env();
    map_page(VA_BASE, 4, 0x44, 0);
    f_ref[4] = 2;
    CHECK(page_reclaim_scan(1) == 0, "ref>1 sayfa atlandi");
    CHECK(f_used[4] == 1 && f_ref[4] == 2, "paylasimli frame korundu");
    CHECK(paging_get_pte_raw_in_space(the_task.cr3, VA_BASE) & PAGE_PRESENT, "paylasimli PTE degismedi");

    /* 6. Çalışan görev taranmaz */
    reset_env();
    map_page(VA_BASE, 5, 0x55, 0);
    the_task.state = TASK_RUNNING;
    CHECK(page_reclaim_scan(1) == 0, "RUNNING gorev taranmadi");
    CHECK(paging_get_pte_raw_in_space(the_task.cr3, VA_BASE) & PAGE_PRESENT, "RUNNING PTE korundu");
    the_task.state = TASK_BLOCKED;

    /* 7. Kernel görevi (cr3==0) taranmaz */
    reset_env();
    map_page(VA_BASE, 6, 0x66, 0);
    the_task.cr3 = 0;
    CHECK(page_reclaim_scan(1) == 0, "kernel gorevi (cr3=0) atlandi");
    the_task.cr3 = 0x1000;

    /* 8. VMA sayfası (user_regions dışı) taranır */
    reset_env();
    the_task.user_region_count = 0;
    map_page(VA_VMA, 7, 0x77, 0);
    {
        int r = page_reclaim_scan(1);
        uint32_t raw = paging_get_pte_raw_in_space(the_task.cr3, VA_VMA);
        CHECK(r == 1 && (raw & PTE_SWAP_MARK) && !(raw & PAGE_PRESENT), "VMA sayfasi evict edildi");
        if (raw & PTE_SWAP_MARK) {
            uint32_t nf = 0;
            CHECK(swap_fault_in(PTE_SWAP_SLOT(raw), &nf) == 0 && frame_matches((int)(nf / FRAME_SZ), 0x77),
                  "VMA swap-in icerik dogru");
            pmm_free_frame(nf);
        }
    }

    /* 9. Swap dolu: PTE/frame'e dokunulmaz, hata sessizce yutulmaz */
    reset_env();
    map_page(VA_BASE, 8, 0x88, 0);
    {
        uint32_t slots[64]; int ns = 0;
        for (int i = 0; i < 64; i++) { if (swap_alloc_slot(&slots[i]) != 0) break; ns++; }
        CHECK(ns == 64 && swap_get_free_slots() == 0, "swap tamamen dolduruldu");
        CHECK(page_reclaim_scan(1) == 0, "swap dolu: evict yapilmadi");
        CHECK(paging_get_pte_raw_in_space(the_task.cr3, VA_BASE) & PAGE_PRESENT, "swap dolu: PTE present kaldi");
        CHECK(f_used[8] == 1, "swap dolu: frame korundu");
        for (int i = 0; i < ns; i++) swap_free_slot(slots[i]);
        CHECK(swap_get_free_slots() == 64, "slotlar iade edildi");
    }

    /* 10. Daemon: periyot + düşük-su eşiği */
    reset_env();
    map_page(VA_BASE, 9, 0x99, 0);
    free_override = 600; /* eşiğin (512) üstünde */
    for (int i = 0; i < 100; i++) swap_daemon_tick();
    CHECK(paging_get_pte_raw_in_space(the_task.cr3, VA_BASE) & PAGE_PRESENT,
          "daemon: yeterli bos frame varken dokunmaz");
    free_override = 100; /* eşiğin altında */
    for (int i = 0; i < 100; i++) swap_daemon_tick();
    {
        uint32_t raw = paging_get_pte_raw_in_space(the_task.cr3, VA_BASE);
        CHECK((raw & PTE_SWAP_MARK) && !(raw & PAGE_PRESENT),
              "daemon: bos frame azalinca sayfayi swap'a tasidi");
        if (raw & PTE_SWAP_MARK) {
            uint32_t nf = 0;
            CHECK(swap_fault_in(PTE_SWAP_SLOT(raw), &nf) == 0 && frame_matches((int)(nf / FRAME_SZ), 0x99),
                  "daemon sonrasi swap-in icerik dogru");
            pmm_free_frame(nf);
        }
    }

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
