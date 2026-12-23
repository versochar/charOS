#include "arch/x86_64/longmode.h"
#include "arch/x86_64/sched.h"

#define SCHED_MAX 64

typedef struct {
    u64 pid;
    int prio;
    u64 seq;
    int active;
} sched_slot_t;

static int sched_inited = 0;
static sched_slot_t tasks[SCHED_MAX];
static u64 seq_ctr = 0;

static sched_slot_t *find_task(u64 pid) {
    for (int i = 0; i < SCHED_MAX; i++) {
        if (tasks[i].active && tasks[i].pid == pid) return &tasks[i];
    }
    return 0;
}

static sched_slot_t *pick_next(void) {
    sched_slot_t *best = 0;
    for (int i = 0; i < SCHED_MAX; i++) {
        if (!tasks[i].active) continue;
        if (!best) { best = &tasks[i]; continue; }
        if (tasks[i].prio < best->prio) best = &tasks[i];
        else if (tasks[i].prio == best->prio && tasks[i].seq < best->seq) best = &tasks[i];
    }
    return best;
}

int sched64_init(void) {
    sched_inited = 1;
    seq_ctr = 0;
    for (int i = 0; i < SCHED_MAX; i++) {
        tasks[i].pid = 0;
        tasks[i].prio = 31;
        tasks[i].seq = 0;
        tasks[i].active = 0;
    }
    return 0;
}

int sched64_add(u64 pid, int prio) {
    if (!sched_inited || pid == 0 || prio < 0 || prio > 31) return -1;
    if (find_task(pid)) return -1;
    for (int i = 0; i < SCHED_MAX; i++) {
        if (!tasks[i].active) {
            tasks[i].pid = pid;
            tasks[i].prio = prio;
            tasks[i].seq = seq_ctr++;
            tasks[i].active = 1;
            return 0;
        }
    }
    return -1;
}

int sched64_remove(u64 pid) {
    sched_slot_t *s = find_task(pid);
    if (!s) return -1;
    s->active = 0;
    s->pid = 0;
    return 0;
}

int sched64_set_prio(u64 pid, int prio) {
    sched_slot_t *s = find_task(pid);
    if (!s || prio < 0 || prio > 31) return -1;
    s->prio = prio;
    return 0;
}

int sched64_current(u64 *out_pid) {
    sched_slot_t *b = pick_next();
    if (!b || !out_pid) return -1;
    *out_pid = b->pid;
    return 0;
}

static int rotate_best_class(void) {
    sched_slot_t *b = pick_next();
    if (!b) return -1;
    int p = b->prio;
    u64 min_seq = (u64)-1;
    for (int i = 0; i < SCHED_MAX; i++) {
        if (tasks[i].active && tasks[i].prio == p && tasks[i].seq < min_seq) min_seq = tasks[i].seq;
    }
    for (int i = 0; i < SCHED_MAX; i++) {
        if (tasks[i].active && tasks[i].prio == p && tasks[i].seq == min_seq) {
            tasks[i].seq = seq_ctr++;
            return 0;
        }
    }
    return -1;
}

int sched64_yield(void) {
    if (!sched_inited) return -1;
    return rotate_best_class();
}

int sched64_tick(void) {
    if (!sched_inited) return -1;
    return rotate_best_class();
}

/* ============================================================
 * 47G: Bağlam/iş kuyruğu zamanlayıcısı (ctx API)
 * GPU/compute iş kuyruklarını önceliğe göre boşaltır.
 * ============================================================ */
#define SCHED64_CTX_MAX 16

struct sched64_ctx {
    int used;
    int prio;
    u64 quantum_us;
    u64 pending;
    int preempted;
};
static struct sched64_ctx s_ctx[SCHED64_CTX_MAX];

int sched64_ctx_add(int prio, u64 quantum_us) {
    for (int i = 0; i < SCHED64_CTX_MAX; i++) {
        if (!s_ctx[i].used) {
            s_ctx[i].used = 1;
            s_ctx[i].prio = prio;
            s_ctx[i].quantum_us = quantum_us;
            s_ctx[i].pending = 0;
            s_ctx[i].preempted = 0;
            return i;
        }
    }
    return -1;
}

int sched64_submit(int ctx, u64 jobs) {
    if (ctx < 0 || ctx >= SCHED64_CTX_MAX || !s_ctx[ctx].used) return -1;
    if (jobs == 0) return -1;
    if (s_ctx[ctx].preempted) return -1;
    s_ctx[ctx].pending += jobs;
    return 0;
}

/* Bekleyen tüm işleri öncelik sırasıyla (küçük prio önce) çalıştır.
 * Dönüş: tamamlanan toplam iş. Kesilmiş (preempted) bağlam çalışmaz. */
u64 sched64_run(void) {
    u64 done = 0;
    for (;;) {
        int best = -1;
        for (int i = 0; i < SCHED64_CTX_MAX; i++) {
            if (!s_ctx[i].used || s_ctx[i].preempted || s_ctx[i].pending == 0) continue;
            if (best < 0 || s_ctx[i].prio < s_ctx[best].prio) best = i;
        }
        if (best < 0) break;
        done += s_ctx[best].pending;
        s_ctx[best].pending = 0;
    }
    return done;
}

int sched64_preempt(int ctx) {
    if (ctx < 0 || ctx >= SCHED64_CTX_MAX || !s_ctx[ctx].used) return -1;
    s_ctx[ctx].preempted = 1;
    return 0;
}
