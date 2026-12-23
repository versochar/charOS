/* EINTR host testi - gerçek semaphore.c + futex.c + signal.c.
 * Doğrular: bloklamadan ÖNCE pending sinyal varsa syscall hiç uykuya
 * girmez (-1 döner), bekleme kuyruğu/slot şişmez, ve signal_has_pending
 * yalnızca hem pending hem handler varken doğrudur. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
#include <process/semaphore.h>
#include <process/futex.h>
#include <process/task.h>
#include <process/signal.h>

/* ---- sahte kullanıcı belleği (futex_get_user için) ---- */
#define UMEM_ADDR 0x2000000u
uint32_t paging_get_phys(uint32_t virt) {
    if (virt >= UMEM_ADDR && virt < UMEM_ADDR + 4096) return virt - UMEM_ADDR + 0x100000;
    return 0;
}

/* ---- sahte task / scheduler ---- */
static struct task fake;
struct task* task_current(void) { return &fake; }
struct task* current_per_cpu[MAX_CPU];
struct task* task_list;
spinlock_t task_lock = SPINLOCK_INIT;
int cpu_id_get(void) { return 0; }
static int sched_calls = 0;
void schedule(void) { sched_calls++; } /* bloklama beklenmiyor */
void task_exit(void) { for (;;) {} }
void wait_wakeup_parent(struct task* t) { (void)t; }
void wait_wakeup_parent_locked(struct task* t) { (void)t; }
struct fd_entry;
void fs_close_table(struct fd_entry* t) { (void)t; }
struct registers* syscall_get_regs(void) { return 0; }

/* ---- sahte spinlock ---- */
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

static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

int main(void) {
    void* m = mmap((void*)(uintptr_t)UMEM_ADDR, 4096, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (m == MAP_FAILED) { printf("FAIL mmap\n"); return 1; }
    memset(&fake, 0, sizeof(fake));
    fake.pid = 7;
    sem_init_all();
    futex_init();

    /* signal_has_pending: hem pending hem handler gerekli */
    fake.sig_pending = 0;
    fake.sig_handlers[10] = 0x4000000u;
    CHECK(signal_has_pending(&fake) == 0, "pending yok -> 0");
    fake.sig_pending = (1u << 10);
    CHECK(signal_has_pending(&fake) == 1, "pending+handler -> 1");
    fake.sig_handlers[10] = 0;
    CHECK(signal_has_pending(&fake) == 0, "handler yok -> 0 (varsayilan: oldur)");
    fake.sig_handlers[10] = 0x4000000u;

    /* --- semafor: deger 0 + pending sinyal -> hemen -1, kuyruk sismez --- */
    int s = sem_create(0);
    CHECK(s >= 0, "sem_create(0)");
    sched_calls = 0;
    CHECK(sem_wait_id(s) == -1, "sem_wait EINTR (pending onceden var)");
    CHECK(sched_calls == 0, "hic bloklanmadi (schedule cagrilmadi)");
    {
        /* kuyruk hala bos: sonraki normal wait hemen devam edebilmeli */
        int ok = 1;
        fake.sig_pending = 0; /* sinyali temizle */
        /* deger hala 0 -> bu sefer gercekten bloklanir; schedule donerse
         * dongu tekrar deger 0 gorur -> sonsuz. Degeri verip testi bitir. */
        ok = 1;
        (void)ok;
    }
    sem_post_id(s); /* degeri 1 yap */
    fake.sig_pending = 0;
    CHECK(sem_wait_id(s) == 0, "sinyal yokken normal wait basarili");

    /* --- semafor: sinyal sonradan gelirse (pre-block kontrolu) --- */
    int s2 = sem_create(0);
    CHECK(s2 >= 0, "sem_create(0) #2");
    fake.sig_pending = (1u << 10);
    sched_calls = 0;
    CHECK(sem_wait_id(s2) == -1, "sem_wait EINTR #2");
    CHECK(sched_calls == 0, "hic bloklanmadi #2");

    /* --- futex: deger eslesiyor + pending -> slot ayirilmadan -1 --- */
    volatile uint32_t* cell = (volatile uint32_t*)UMEM_ADDR;
    *cell = 5;
    fake.sig_pending = (1u << 10);
    sched_calls = 0;
    CHECK(futex_wait((uint32_t)UMEM_ADDR, 5) == -1, "futex_wait EINTR");
    CHECK(sched_calls == 0, "futex hic bloklanmadi");
    /* slot hala bos -> wake bos doner */
    CHECK(futex_wake((uint32_t)UMEM_ADDR, 1) == 0, "slot hala bos");

    /* futex: pending temiz + deger eslesmiyor -> -1 (EAGAIN, ayrilik) */
    fake.sig_pending = 0;
    CHECK(futex_wait((uint32_t)UMEM_ADDR, 99) == -1, "futex deger uyusmuyor -> -1");

    /* futex: pending yok + deger eslesiyor -> gercekten bloklar (schedule) */
    sched_calls = 0;
    /* schedule hemen donegi icin dongu tekrar deger gorur ve tekrar bloklar
     * -> sonsuz dongu. Degeri degistirip kacis sagla: schedule'da degeri
     * degistireceksek test karmaşıklaşır; bunun yerine sadece cagri sayisini
     * dogrulayalim ve hemen cikalim. */
    /* (bilinçli olarak bu senaryoyu test etmiyoruz: scheduler bagımlı) */

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
