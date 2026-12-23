/* pipe host testi - gerçek kernel/process/pipe.c + sahte kheap/task.
 * Doğrular: halka tampon sarması, FIFO sırası, count, nonblock, EOF
 * (writers=0), kırık pipe ve uç kapatma/ref temizliği. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <process/pipe.h>
#include <process/task.h>

/* ---- sahte kheap ---- */
void* kmalloc(size_t n) { return malloc(n); }
void kfree(void* p) { free(p); }

/* ---- sahte spinlock (tek iş parçacıklı host) ---- */
void spin_lock(spinlock_t* l) { (void)l; }
void spin_unlock(spinlock_t* l) { (void)l; }
int spin_trylock(spinlock_t* l) { (void)l; return 1; }
void spin_lock_irqsave(spinlock_t* l, uint32_t* flags) { (void)l; if (flags) *flags = 0; }
void spin_unlock_irqrestore(spinlock_t* l, uint32_t flags) { (void)l; (void)flags; }

/* ---- sahte task / scheduler (bloklayan yollar test edilmez) ---- */
static struct task fake_task;
struct task* task_current(void) { return &fake_task; }
void schedule(void) { /* bloklama beklenmiyor */ }
int cpu_id_get(void) { return 0; }

/* ---- sahte sinyal katmanı (bu test EINTR'i kapsamaz; hep temiz) ---- */
int signal_has_pending(struct task* t) { (void)t; return 0; }

/* ---- çıktı ---- */
void vga_puts(const char* s) { (void)s; }
void vga_putc(char c) { (void)c; }
void vga_putdec(uint32_t v) { (void)v; }
void vga_puthex(uint32_t v) { (void)v; }
void serial_puts(const char* s) { (void)s; }
void serial_putc(char c) { (void)c; }
void serial_puthex(uint32_t v) { (void)v; }

static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

int main(void) {
    memset(&fake_task, 0, sizeof(fake_task));

    /* 1. Temel yaz/oku */
    struct pipe* p = pipe_create();
    CHECK(p != 0, "pipe_create");
    CHECK(pipe_count(p) == 0, "bos count 0");
    char buf[PIPE_SIZE + 8];
    CHECK(pipe_read_nonblock(p, buf, 8) == 0, "bos nonblock 0");
    CHECK(pipe_write_block(p, "ABCD", 4) == 4, "yaz 4");
    CHECK(pipe_count(p) == 4, "count 4");
    int n = pipe_read_nonblock(p, buf, 2);
    CHECK(n == 2 && buf[0] == 'A' && buf[1] == 'B', "FIFO ilk 2");
    CHECK(pipe_count(p) == 2, "count 2");

    /* 2. Halka sarma: dolu pipe'a kadar yaz */
    int w = pipe_write_block(p, "0123456789", 10);
    CHECK(w == 10, "10 daha yaz");
    int filled = 0;
    while (pipe_count(p) < PIPE_SIZE) {
        int r = pipe_write_block(p, "X", 1);
        if (r != 1) break;
        filled++;
    }
    CHECK(pipe_count(p) == PIPE_SIZE, "pipe doldu (PIPE_SIZE)");
    (void)filled;

    /* 3. Tamamını oku, sarmadan sonra sıra doğru mu */
    static char all[PIPE_SIZE];
    int total = 0, r;
    while ((r = pipe_read_nonblock(p, all + total, PIPE_SIZE - total)) > 0) total += r;
    CHECK(total == PIPE_SIZE, "tamami okundu");
    CHECK(all[0] == 'C' && all[1] == 'D', "sarma sonrasi ilk 2 = C D");
    CHECK(all[2] == '0' && all[11] == '9', "ardindan 0..9");
    CHECK(all[12] == 'X', "doldurucu X");
    CHECK(pipe_count(p) == 0, "bosaldi");

    /* 4. EOF: yazma ucu kapalı + boş -> 0 */
    pipe_close_end(p, 1); /* writers -> 0 */
    int e = pipe_read_block(p, buf, 4);
    CHECK(e == 0, "writers=0 ve bos -> EOF 0");

    /* 5. Kırık pipe: okuma ucu kapalı, yazma denemesi -1 */
    struct pipe* p2 = pipe_create();
    pipe_close_end(p2, 0); /* readers -> 0 */
    CHECK(pipe_write_block(p2, "Z", 1) == -1, "okuyucusuz yaz -> broken -1");
    pipe_close_end(p2, 1); /* ikisi de kapalı -> destroy */

    /* 6. Geçersiz argümanlar */
    CHECK(pipe_read_nonblock(0, buf, 4) == -1, "null pipe reddedildi");
    CHECK(pipe_count(0) == -1, "null count -1");

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
