#include <process/signal.h>
#include <core/cpu_sec.h>
#include <process/task.h>
#include <process/wait.h>
#include <core/syscall.h>
#include <core/spinlock.h>
#include <memory/paging.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <string.h>

static int pending_sig = 0;

void signal_init(void) {
    pending_sig = 0;
    // Tüm task'ların sig handler'larını sıfırla (task_init sonrası çağrılır, task_list henüz boş olabilir)
    vga_puts("[9A] Signal init\n");
    serial_puts("[9A] Signal init\n");
}

/* 12G: Sinyal gönder. task_list ve görev durumları task_lock altında
 * değiştirilir (SMP güvenli). Görev listesi üzerinde yürürken kilit alınır;
 * task_exit() ve wait_wakeup_parent_locked() kilitli bağlam için uygun
 * biçimde çağrılır (task_exit kilit DIŞINDA, yoksa kendisi task_lock ister). */
void signal_send(int pid, int sig) {
    if (sig < 0 || sig >= SIG_MAX) return;
    extern void fs_close_table(struct fd_entry* tbl);
    int cpu = cpu_id_get();
    struct task* cur = current_per_cpu[cpu] ? current_per_cpu[cpu] : task_current();
    int self_kill = 0;
    int sent = 0;
    uint32_t flags;

    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_list;
    while (t) {
        if (t->pid == pid || pid == -1) { // -1: broadcast
            if (t->sig_handlers[sig]) {
                t->sig_pending |= (1u << sig);
                if (t->state == TASK_BLOCKED) {
                    /* Uyandırırken sleep_until'i temizle: aksi halde bayat
                     * değer timer_handler'ı sonraki bloklamalarda sahte
                     * uyandırır (eski wake-up yarışı). */
                    t->sleep_until = 0;
                    t->state = TASK_READY;
                }
            } else {
                // 12H: default action (handler yok) = terminate.
                // Shell gibi handler kurmayan task'lar kill ile ölür,
                // yoksa parent waitpid'de sonsuz bekler.
                if (t == cur) {
                    self_kill = 1; // task_exit kilit DIŞINDA çağrılacak
                } else if (t->state != TASK_DEAD) {
                    /* 19G: ölü task'in fd'leri kapatılmazsa pipe yazma uçları
                     * açık kalır, okuyucular EOF yerine sonsuz bloklanır.
                     * Kilitliyken kapatıp DEAD işaretle: aşılamaz. */
                    fs_close_table(t->fd_table);
                    t->state = TASK_DEAD;
                    t->exit_status = 128 + sig;
                    t->sig_pending &= ~(1u << sig);
                    wait_wakeup_parent_locked(t);
                }
            }
            sent = 1;
            if (pid != -1) break;
        }
        t = t->next;
    }
    if (pid == -1) {
        pending_sig = sig; // legacy
    }
    spin_unlock_irqrestore(&task_lock, flags);

    if (sent) {
        vga_puts("[12G] Signal sent "); vga_putdec(sig); vga_puts(" to pid "); vga_putdec(pid); vga_puts("\n");
        serial_puts("[12G] Signal "); serial_puthex(sig); serial_puts(" -> pid "); serial_puthex(pid); serial_puts("\n");
    }
    if (self_kill) task_exit(); // dönmez
}

int signal_check(void) {
    int s = pending_sig;
    pending_sig = 0;
    return s;
}

int sys_signal_handler(int sig, uint32_t handler) {
    if (sig < 0 || sig >= SIG_MAX) return -1;
    struct task* cur = task_current();
    if (!cur) return -1;
    /* task_lock: signal_send/signal_deliver_regs aynı alanları okur (SMP) */
    uint32_t flags;
    spin_lock_irqsave(&task_lock, &flags);
    cur->sig_handlers[sig] = handler;
    spin_unlock_irqrestore(&task_lock, flags);
    return 0;
}

int sys_kill_handler(int pid, int sig) {
    signal_send(pid, sig);
    return 0;
}

/* User stack'e kurulan signal çerçevesi + sabit sigreturn trampolini.
 *
 * 3E: Yığın artık NX (PAE). Eski trampolin yığın üzerinde çalışıyordu
 * (güvenlik ihlali). Artık SIGTRAMP_VADDR (0x0F00000) adresinde görev
 * başına RO+X bir sayfa eşlenir; içinde `mov $18,%eax; int $0x80` vardır.
 *
 * ÇERÇEVE (base, 16-hizalı), handler girişinde esp = base:
 *   base+0   ret adresi (= SIGTRAMP_VADDR)       <- [esp]
 *   base+4   handler argümanı (sinyal no)        <- [esp+4]
 *   base+8   eski eip
 *   base+12  eski eflags
 *   base+16  eski esp
 */
#define SIGTRAMP_PAGE 0x1F00000u
#define SIG_FRAME_WORDS 8

#ifdef __CHAROS_KERNEL__
extern uint32_t pmm_alloc_frame(void);

static int signal_tramp_map(struct task* t) {
    if (!t || !t->cr3) return -1;
    uint32_t raw = paging_get_pte_raw_in_space(t->cr3, SIGTRAMP_PAGE);
    if (raw & PAGE_PRESENT) return 0;
    uint32_t f = pmm_alloc_frame();
    if (!f) return -1;
    uint8_t* d = (uint8_t*)paging_scratch_phys(f);
    if (!d) return -1;
    memset(d, 0, 4096);
    d[0] = 0xB8; d[1] = 18; d[2] = 0; d[3] = 0; d[4] = 0; /* mov $18,%eax */
    d[5] = 0xCD; d[6] = 0x80;                               /* int $0x80 */
    /* RO+X (W^X): PAGE_USER var, PAGE_RW yok, PAGE_NX yok */
    paging_map_in_space(t->cr3, SIGTRAMP_PAGE, f, PAGE_USER);
    return 0;
}
#else
static int signal_tramp_map(struct task* t) { (void)t; return 0; }
#endif

int signal_deliver_regs(struct registers* regs) {
    struct task* cur;
    if (!regs) return 0;
    if ((regs->cs & 3) != 3) return 0; /* yalnız kullanıcı moduna dönerken */
    cur = task_current();
    if (!cur) return 0;
    for (int s = 1; s < SIG_MAX; s++) {
        uint32_t handler = cur->sig_handlers[s];
        uint32_t esp, base, off, *f;
        if (!(cur->sig_pending & (1u << s)) || !handler) continue;
        esp = regs->useresp;
        if (esp < 0x100000) return 0; /* alt bellek asla kullanıcı yığını değil */
        /* Çerçeve için 96 byte aşağı in; 16-hizalı. */
        base = (esp - 96) & ~15u;
        for (off = 0; off < SIG_FRAME_WORDS * 4; off += 4)
            if (!paging_get_phys(base + off)) return 0; /* yığın map'li değil */
        if (signal_tramp_map(cur) != 0) return 0;
        f = (uint32_t*)base;
        cpu_sec_stac();              /* 3C: SMAP altında kullanıcı yığınına yaz */
        f[0] = SIGTRAMP_VADDR;       /* ret -> sabit trampolin (RO+X) */
        f[1] = (uint32_t)s;          /* handler argümanı */
        f[2] = regs->eip;            /* eski bağlam (handler push'larından uzak) */
        f[3] = regs->eflags;
        f[4] = esp;
        f[5] = 0;
        f[6] = regs->eax;            /* 5.2e: syscall donus degerini koru */
        f[7] = 0;
        cpu_sec_clac();
        regs->useresp = base;        /* handler esp = [ret][arg] */
        regs->eip = handler;
        /* Handler sırasında DF temiz, IF açık; özgün eflags çerçevede saklı. */
        regs->eflags = (regs->eflags & ~0x400u) | 0x200u;
        cur->sig_pending &= ~(1u << s);
        serial_puts("[12G] deliver sig "); serial_puthex(s);
        serial_puts(" -> pid "); serial_puthex(cur->pid); serial_puts("\n");
        return 1;
    }
    return 0;
}

int signal_sigreturn(struct registers* regs) {
    struct task* cur = task_current();
    uint32_t base, off, *f;
    if (!regs || !cur) return -1;
    if ((regs->cs & 3) != 3) return -1;
    /* Trampolin int $0x80'i esp = base+4 iken yürütür. */
    if (regs->useresp < 4) return -1;
    base = regs->useresp - 4;
    for (off = 0; off < 20; off += 4)
        if (!paging_get_phys(base + off)) return -1;
    f = (uint32_t*)base;
    cpu_sec_stac();
    uint32_t neip = f[2], neflags = f[3], nesp = f[4], neax = f[6];
    cpu_sec_clac();
    regs->eip = neip;
    regs->eflags = neflags;
    regs->useresp = nesp;
    cur->user_eip = regs->eip;
    cur->user_esp = regs->useresp;
    /* 5.2e: sigreturn syscall'inin donusu olarak saklanan eax'i dondur;
     * syscall_handler regs->eax'e bu degeri yazar (kesilen syscall'in
     * sonucu handler sonrasi kaybolmaz). */
    return (int)neax;
}

int sys_sigreturn_handler(void) {
    struct registers* regs = syscall_get_regs();
    return signal_sigreturn(regs);
}

int signal_has_pending(struct task* t) {
    if (!t) return 0;
    for (int i = 0; i < SIG_MAX; i++) {
        if ((t->sig_pending & (1u << i)) && t->sig_handlers[i]) return 1;
    }
    return 0;
}
