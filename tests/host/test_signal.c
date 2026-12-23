/* Sinyal teslimi host testi - gerçek kernel/process/signal.c.
 * Doğrular: trap çerçevesi yaması, user-stack sigreturn trampolini,
 * sigreturn geri yükleme, ring0 reddi, map'siz yığın güvenliği. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
#include <process/signal.h>
#include <process/task.h>

/* ---- sahte kullanıcı belleği ----
 * 32-bit adres uzayını taklit etmek için 0x2000000'e sabit map et:
 * böylece uint32_t <-> pointer dönüşümü host'ta da geçerli olur. */
#define UMEM_ADDR 0x2000000u
#define UMEM_SIZE 4096u

uint32_t paging_get_phys(uint32_t virt) {
    if (virt >= UMEM_ADDR && virt < UMEM_ADDR + UMEM_SIZE)
        return virt - UMEM_ADDR + 0x100000; /* sıfır olmayan sahte fiziksel */
    return 0;
}

/* ---- sahte task ---- */
static struct task fake;
struct task* task_current(void) { return &fake; }
struct task* current_per_cpu[MAX_CPU];
struct task* task_list;
spinlock_t task_lock = SPINLOCK_INIT;
int cpu_id_get(void) { return 0; }
void task_exit(void) { for (;;) {} }
void wait_wakeup_parent(struct task* t) { (void)t; }
void wait_wakeup_parent_locked(struct task* t) { (void)t; }
struct fd_entry;
void fs_close_table(struct fd_entry* t) { (void)t; }
struct registers* syscall_get_regs(void) { return 0; }

/* ---- sahte spinlock (tek iş parçacıklı host) ---- */
void spin_lock(spinlock_t* l) { (void)l; }
void spin_unlock(spinlock_t* l) { (void)l; }
int spin_trylock(spinlock_t* l) { (void)l; return 1; }
void spin_lock_irqsave(spinlock_t* l, uint32_t* f) { (void)l; if (f) *f = 0; }
void spin_unlock_irqrestore(spinlock_t* l, uint32_t f) { (void)l; (void)f; }

/* ---- çıktı ---- */
void vga_puts(const char* s) { (void)s; }
void vga_putdec(uint32_t v) { (void)v; }
void serial_puts(const char* s) { (void)s; }
void serial_puthex(uint32_t v) { (void)v; }

static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

int main(void) {
    void* m = mmap((void*)(uintptr_t)UMEM_ADDR, UMEM_SIZE,
                   PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (m == MAP_FAILED) { printf("FAIL umem mmap\n"); return 1; }
    memset(&fake, 0, sizeof(fake));
    fake.pid = 42;
    fake.sig_handlers[10] = 0x5000000u;

    struct registers regs;
    memset(&regs, 0, sizeof(regs));
    regs.cs = 0x08; /* ring0 */
    regs.useresp = UMEM_ADDR + 2048;
    regs.eip = 0x1234;
    fake.sig_pending = (1u << 10);
    CHECK(signal_deliver_regs(&regs) == 0, "ring0 cercevesine teslim yok");
    CHECK(fake.sig_pending == (1u << 10), "ring0'da pending korunur");

    /* map'siz yığın: alt sinir */
    memset(&regs, 0, sizeof(regs));
    regs.cs = 0x1B; /* ring3 */
    regs.useresp = 0x8000; /* < 0x100000 */
    regs.eflags = 0x202;
    CHECK(signal_deliver_regs(&regs) == 0, "alt bellek yigini reddedildi");
    CHECK(fake.sig_pending == (1u << 10), "basarisiz teslim pending'i korur");

    /* geçerli teslim */
    uint32_t old_eip = 0x1234567, old_esp = UMEM_ADDR + 2048, old_eflags = 0x246;
    memset(&regs, 0, sizeof(regs));
    regs.cs = 0x1B;
    regs.eip = old_eip;
    regs.useresp = old_esp;
    regs.eflags = old_eflags;
    CHECK(signal_deliver_regs(&regs) == 1, "gecerli sinyal teslim edildi");
    CHECK(regs.eip == 0x5000000u, "regs->eip = handler");
    CHECK(fake.sig_pending == 0, "pending temizlendi");

    uint32_t base = (old_esp - 96) & ~15u;
    uint32_t* f = (uint32_t*)base;
    /* Handler giriş: esp = base -> [esp]=ret, [esp+4]=arg */
    CHECK(regs.useresp == base, "handler esp = base");
    CHECK(f[0] == SIGTRAMP_VADDR, "ret adresi sabit trampolin (SIGTRAMP_VADDR)");
    CHECK(f[1] == 10, "handler argumani = sinyal");
    /* Kayitli baglam handler'in ustunde (yuksek adreste): push ezemez */
    CHECK(f[2] == old_eip, "eski eip saklandi (base+8)");
    CHECK(f[3] == (old_eflags & ~0x400u | 0x200u), "eski eflags saklandi (base+12)");
    CHECK(f[4] == old_esp, "eski esp saklandi (base+16)");
    CHECK(regs.eflags & 0x200, "handler sirasinda IF acik");

    /* Handler'in ilk push'lari (base-4, base-8...) baglam alanina DOKUNMAZ */
    CHECK((uint32_t)(base + 8) > regs.useresp, "baglam handler esp'sinin ustunde");

    /* 3E: trampolin artik yiginda degil, sabit RO+X sayfada (NX stack). */
    CHECK(f[5] == 0 && f[6] == 0 && f[7] == 0, "yiginda trampolin kodu yok (NX uyumlu)");
    CHECK((SIGTRAMP_VADDR & 0xFFF) == 0, "SIGTRAMP_VADDR sayfa hizali");

    /* sigreturn: trampolin int $0x80'i esp = base+4 iken yürütür */
    regs.useresp = base + 4;
    CHECK(signal_sigreturn(&regs) == 0, "sigreturn basarili");
    CHECK(regs.eip == old_eip && regs.useresp == old_esp && regs.eflags == old_eflags,
          "sigreturn eski baglami geri yukledi");
    CHECK(fake.user_eip == old_eip && fake.user_esp == old_esp, "task alanlari da guncel");

    /* bozuk sigreturn: map'siz */
    memset(&regs, 0, sizeof(regs));
    regs.cs = 0x1B;
    regs.useresp = 0x9000;
    CHECK(signal_sigreturn(&regs) == -1, "map'siz sigreturn reddedildi");

    /* ---- signal_send: kilitli liste yürüyüşü (SMP düzeltmesi) ---- */
    {
        static struct task victim, blocked;
        memset(&victim, 0, sizeof(victim));
        memset(&blocked, 0, sizeof(blocked));
        victim.pid = 43; victim.state = TASK_READY; /* handler yok -> terminate */
        blocked.pid = 44; blocked.state = TASK_BLOCKED;
        blocked.sleep_until = 999; blocked.sig_handlers[10] = 0x6000000u;
        fake.pid = 42; fake.sig_pending = 0; fake.sig_handlers[10] = 0x5000000u;
        fake.next = &victim; victim.next = &blocked; blocked.next = 0;
        task_list = &fake;

        signal_send(43, 1); /* handler'sız: varsayılan öldür */
        CHECK(victim.state == TASK_DEAD && victim.exit_status == 129,
              "signal_send: handlersiz hedef DEAD (128+sig)");
        CHECK(fake.state != TASK_DEAD, "signal_send: diger gorevler etkilenmez");

        signal_send(44, 10); /* handler'lı + bloklu: uyandır + pending */
        CHECK(blocked.sig_pending == (1u << 10) && blocked.state == TASK_READY,
              "signal_send: bloklu hedef uyandirildi + pending");
        CHECK(blocked.sleep_until == 0, "signal_send: bayat sleep_until temizlendi");

        signal_send(99, 1); /* olmayan pid: sessiz */
        CHECK(victim.state == TASK_DEAD, "signal_send: olmayan pid zararsiz");

        task_list = 0; fake.next = 0;
    }

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
