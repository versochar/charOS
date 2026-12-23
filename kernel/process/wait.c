#include <process/wait.h>
#include <process/task.h>
#include <process/signal.h>
#include <memory/kheap.h>
#include <drivers/serial.h>
#include <core/spinlock.h>

extern struct task* task_list;
extern spinlock_t task_lock;

/* Ölü eşleşen child'ı listeden çıkar ve kaynaklarını ver.
 * task_lock tutulurken çağrılır; kilit bırakıldıktan sonra kfree yapar.
 * Dönüş: 1 reap edildi (pid/status dolduruldu), 0 eşleşme yok. */
static int reap_locked(struct task* parent, int pid, int* out_pid, int* out_status) {
    struct task* t = task_list;
    struct task* prev = 0;
    while (t) {
        if (t->state == TASK_DEAD && t->parent_pid == parent->pid &&
            (pid == -1 || t->pid == pid)) {
            int rpid = t->pid;
            int rst = t->exit_status;
            struct task* next = t->next;
            if (prev) prev->next = next; else task_list = next;
            /* kfree kilitli iken güvenli (kheap kendi kilidini kullanır);
             * ama liste kilidini bırakmadan task struct'ını serbest bırak.
             * DEAD task çalışmıyor, başka referans yok. */
            task_free(t); /* VMA + adres alanı + stack + task */
            if (out_pid) *out_pid = rpid;
            if (out_status) *out_status = rst;
            return 1;
        }
        prev = t;
        t = t->next;
    }
    return 0;
}

static struct task* me(void) {
    int cpu = cpu_id_get();
    return current_per_cpu[cpu] ? current_per_cpu[cpu] : task_current();
}

/* 13E: wait_task(pid) - child'ın DEAD olmasını bekle, status + reaping.
 * Kayıp-uyandırma yarışı düzeltildi: BLOCKED durumu kilit altında kurulur. */
int wait_task(int pid, int* status) {
    struct task* cur = me();
    if (!cur) return -1;
    for (;;) {
        uint32_t flags;
        spin_lock_irqsave(&task_lock, &flags);
        int rpid = 0, rst = 0;
        if (reap_locked(cur, pid, &rpid, &rst)) {
            spin_unlock_irqrestore(&task_lock, flags);
            if (status) *status = rst;
            return rpid;
        }
        /* Canlı child var mı? */
        int has_child = 0;
        for (struct task* t = task_list; t; t = t->next) {
            if (t->parent_pid == cur->pid && (pid == -1 || t->pid == pid)) { has_child = 1; break; }
        }
        if (!has_child) {
            spin_unlock_irqrestore(&task_lock, flags);
            return -1;
        }
        /* EINTR: bloklamadan ÖNCE pending sinyal varsa hiç uykuya girme
         * (yoksa signal_send çoktan çalıştı ve bizi bir daha uyandırmayacak). */
        if (signal_has_pending(cur)) {
            spin_unlock_irqrestore(&task_lock, flags);
            return -1;
        }
        /* Kilit altında blokla: child exit'i uyandırmayı kaçırmaz */
        cur->state = TASK_BLOCKED;
        spin_unlock_irqrestore(&task_lock, flags);
        schedule();
        /* EINTR: sinyal uyandırdıysa syscall kesintiye uğradı (POSIX).
         * Pending, syscall çıkışında signal_deliver_regs ile teslim edilir. */
        if (signal_has_pending(cur)) return -1;
    }
}

int waitpid(int pid, int* status, int options) {
    (void)options;
    return wait_task(pid, status);
}

/* 19G: WNOHANG yoklaması - tek tur. Asla bloklanmaz. */
int wait_task_wnohang(int pid, int* status) {
    struct task* cur = me();
    if (!cur) return -1;
    uint32_t flags;
    spin_lock_irqsave(&task_lock, &flags);
    int rpid = 0, rst = 0;
    if (reap_locked(cur, pid, &rpid, &rst)) {
        spin_unlock_irqrestore(&task_lock, flags);
        if (status) *status = rst;
        return rpid;
    }
    for (struct task* t = task_list; t; t = t->next) {
        if (t->parent_pid == cur->pid && (pid == -1 || t->pid == pid)) {
            spin_unlock_irqrestore(&task_lock, flags);
            return 0; /* canlı child var */
        }
    }
    spin_unlock_irqrestore(&task_lock, flags);
    return -1;
}

/* 12H/13E: child öldüğünde parent'ı uyandır + SIGCHLD kuyruğa al
 * (yalnızca parent handler kurmuşsa; varsayılan yok say'dır).
 * Kilit kendi içinde alınır; çağıran task_lock tutmamalı. */
void wait_wakeup_parent_locked(struct task* child) {
    if (!child) return;
    for (struct task* t = task_list; t; t = t->next) {
        if (t == child || t->pid != child->parent_pid) continue;
        if (t->state == TASK_BLOCKED && t->sleep_until == 0)
            t->state = TASK_READY;
        if (t->sig_handlers[SIGCHLD])
            t->sig_pending |= (1u << SIGCHLD);
    }
}

void wait_wakeup_parent(struct task* child) {
    if (!child) return;
    uint32_t flags;
    spin_lock_irqsave(&task_lock, &flags);
    wait_wakeup_parent_locked(child);
    spin_unlock_irqrestore(&task_lock, flags);
}

/* Parent çıkarken:
 *  - ölü (zombie) çocuklarını biç (aksi halde sonsuza dek sızar),
 *  - canlı çocuklarını init'e (pid 1) yeniden ebeveynle.
 * task_lock içinde çağrılabilir (task_exit sırasında zaten alınmış). */
void task_reap_orphans(struct task* parent) {
    if (!parent) return;
    uint32_t flags;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_list;
    struct task* prev = 0;
    while (t) {
        struct task* next = t->next;
        if (t != parent && t->parent_pid == parent->pid) {
            if (t->state == TASK_DEAD) {
                if (prev) prev->next = next; else task_list = next;
                task_free(t);
                t = next;
                continue;
            }
            t->parent_pid = 1; /* init'e devret */
        }
        prev = t;
        t = next;
    }
    spin_unlock_irqrestore(&task_lock, flags);
}
