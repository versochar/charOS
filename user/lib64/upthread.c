/* 31AV: charOS-64 pthread — isbirlikci fiber TCB, gercek baglam degistirme
 * (callee-saved kayitlar), 32 thread, mutex (özyinelemeli), cond, once,
 * TLS anahtarlari ve detached thread temizligi. */
#include "user64/charos64.h"

struct upthread {
    void *sp;
    void *(*fn)(void *);
    void *arg;
    void *ret;
    int state;      /* 0 free, 1 runnable, 2 exited */
    int detached;
    int is_main;
    u8 *stack;
    void *keyval[8];
    u64 fs_base;
};

static struct upthread g_main;
static struct upthread *g_cur;
static struct upthread *g_list[32];
static int g_n;
static int g_inited;
static unsigned g_keys_used;
static void (*g_key_dtor[8])(void *);

extern void up_ctx_switch(void **old_sp, void *new_sp);
extern u64 __ldso_tls_thread_create(void) __attribute__((weak));
extern void __ldso_tls_thread_free(u64 fs) __attribute__((weak));

static u64 up_get_fs(void) {
    u64 v = 0;
    if (u_arch_prctl(ARCH_GET_FS, &v) != 0) return 0;
    return v;
}
static void up_set_fs(u64 fs) {
    if (fs) (void)u_arch_prctl(ARCH_SET_FS, (void *)(unsigned long)fs);
}
static void up_free_tls(struct upthread *t) {
    if (!t || t->is_main) return;
    if (t->fs_base && t->fs_base != g_main.fs_base && __ldso_tls_thread_free)
        __ldso_tls_thread_free(t->fs_base);
    t->fs_base = 0;
}
__asm__(
".text\n"
".global up_ctx_switch\n"
".type up_ctx_switch,@function\n"
"up_ctx_switch:\n"
"  push %rbp\n"
"  push %rbx\n"
"  push %r12\n"
"  push %r13\n"
"  push %r14\n"
"  push %r15\n"
"  mov %rsp,(%rdi)\n"
"  mov %rsi,%rsp\n"
"  pop %r15\n"
"  pop %r14\n"
"  pop %r13\n"
"  pop %r12\n"
"  pop %rbx\n"
"  pop %rbp\n"
"  ret\n"
".size up_ctx_switch,.-up_ctx_switch\n");

static void up_init(void) {
    if (g_inited) return;
    g_inited = 1; g_n = 0;
    for (int i = 0; i < 32; i++) g_list[i] = NULL;
    g_main.state = 1; g_main.detached = 0; g_main.is_main = 1;
    g_main.fn = NULL; g_main.arg = NULL; g_main.ret = NULL;
    g_main.sp = NULL; g_main.stack = NULL;
    g_main.fs_base = up_get_fs();
    for (int i = 0; i < 8; i++) g_main.keyval[i] = NULL;
    g_list[g_n++] = &g_main; g_cur = &g_main;
}
static void up_remove(struct upthread *t) {
    for (int i = 0; i < g_n; i++) if (g_list[i] == t) {
        for (int j = i; j + 1 < g_n; j++) g_list[j] = g_list[j + 1];
        g_n--; return;
    }
}
static void up_reap(void) {
    for (int i = 0; i < g_n; ) {
        struct upthread *t = g_list[i];
        if (t != g_cur && t->state == 2 && t->detached) {
            u8 *st = t->stack;
            up_free_tls(t);
            up_remove(t);
            if (st) free(st);
            if (!t->is_main) free(t);
            continue;
        }
        i++;
    }
}
static void up_thread_entry(void) {
    struct upthread *t = g_cur;
    void *r = t->fn ? t->fn(t->arg) : NULL;
    pthread_exit(r);
    for (;;) {}
}
int pthread_create(pthread_t *th, const pthread_attr_t *attr,
                   void *(*fn)(void *), void *arg) {
    up_init();
    if (!th || !fn || g_n >= 32) return -1;
    struct upthread *t = (struct upthread *)calloc(1, sizeof(struct upthread));
    if (!t) return -1;
    u8 *stack = (u8 *)malloc(16384);
    if (!stack) { free(t); return -1; }
    t->fn = fn; t->arg = arg; t->ret = NULL; t->state = 1;
    t->detached = (attr && attr->detachstate == PTHREAD_CREATE_DETACHED) ? 1 : 0;
    t->is_main = 0; t->stack = stack;
    if (__ldso_tls_thread_create) {
        t->fs_base = __ldso_tls_thread_create();
        if (!t->fs_base) { free(stack); free(t); return -1; }
    } else {
        t->fs_base = g_main.fs_base ? g_main.fs_base : up_get_fs();
    }
    for (int i = 0; i < 8; i++) t->keyval[i] = NULL;
    u64 top = ((u64)stack + 16384ULL) & ~15ULL;
    u64 sp = top - 64ULL;
    u64 *q = (u64 *)sp;
    for (int i = 0; i < 8; i++) q[i] = 0;
    q[6] = (u64)(usize)&up_thread_entry; /* ret hedefi */
    t->sp = (void *)sp;
    g_list[g_n++] = t;
    *th = t;
    return 0;
}
int pthread_yield(void) {
    up_init();
    up_reap();
    if (g_n <= 1 || !g_cur) return 0;
    int ci = 0;
    for (int i = 0; i < g_n; i++) if (g_list[i] == g_cur) { ci = i; break; }
    struct upthread *next = NULL;
    for (int k = 1; k <= g_n; k++) {
        struct upthread *t = g_list[(ci + k) % g_n];
        if (t != g_cur && t->state == 1) { next = t; break; }
    }
    if (!next) return 0;
    struct upthread *old = g_cur;
    g_cur = next;
    if (next->fs_base && next->fs_base != old->fs_base) up_set_fs(next->fs_base);
    up_ctx_switch(&old->sp, next->sp);
    return 0;
}
int sched_yield(void) { return pthread_yield(); }
pthread_t pthread_self(void) { up_init(); return g_cur; }
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
void pthread_exit(void *retval) {
    up_init();
    if (!g_cur) u_exit(0);
    struct upthread *t = g_cur;
    t->ret = retval; t->state = 2;
    for (int k = 0; k < 8; k++) {
        if ((g_keys_used & (1u << k)) && t->keyval[k] && g_key_dtor[k]) {
            void *v = t->keyval[k]; t->keyval[k] = NULL; g_key_dtor[k](v);
        }
    }
    if (t->is_main) u_exit(0);
    for (;;) pthread_yield();
}
int pthread_join(pthread_t th, void **retval) {
    up_init();
    if (!th || th == g_cur || th->is_main) return -1;
    int found = 0;
    for (int i = 0; i < g_n; i++) if (g_list[i] == th) { found = 1; break; }
    if (!found) return -1;
    while (th->state != 2) pthread_yield();
    if (retval) *retval = th->ret;
    u8 *st = th->stack;
    up_free_tls(th);
    up_remove(th);
    if (st) free(st);
    free(th);
    return 0;
}
int pthread_detach(pthread_t th) {
    up_init();
    if (!th || th == g_cur || th->is_main) return -1;
    th->detached = 1;
    return 0;
}
/* ---- mutex ---- */
int pthread_mutex_init(pthread_mutex_t *m, const void *attr) {
    (void)attr;
    if (!m) return -1;
    m->lock = 0; m->owner = NULL; m->count = 0; return 0;
}
int pthread_mutex_destroy(pthread_mutex_t *m) {
    if (!m) return -1;
    m->lock = 0; m->owner = NULL; m->count = 0; return 0;
}
int pthread_mutex_trylock(pthread_mutex_t *m) {
    up_init();
    if (!m) return -1;
    if (m->owner == g_cur) { m->count++; return 0; }
    if (__atomic_load_n(&m->lock, __ATOMIC_ACQUIRE) != 0) return 16;
    if (__atomic_exchange_n(&m->lock, 1, __ATOMIC_ACQ_REL) == 0) {
        m->owner = g_cur; m->count = 1; return 0;
    }
    return 16;
}
int pthread_mutex_lock(pthread_mutex_t *m) {
    up_init();
    if (!m) return -1;
    if (m->owner == g_cur) { m->count++; return 0; }
    for (;;) {
        if (__atomic_load_n(&m->lock, __ATOMIC_ACQUIRE) == 0 &&
            __atomic_exchange_n(&m->lock, 1, __ATOMIC_ACQ_REL) == 0) {
            m->owner = g_cur; m->count = 1; return 0;
        }
        pthread_yield();
    }
}
int pthread_mutex_unlock(pthread_mutex_t *m) {
    up_init();
    if (!m || m->owner != g_cur) return -1;
    if (--m->count > 0) return 0;
    m->count = 0; m->owner = NULL;
    __atomic_store_n(&m->lock, 0, __ATOMIC_RELEASE);
    up_reap();
    return 0;
}
/* ---- cond ---- */
int pthread_cond_init(pthread_cond_t *c, const void *attr) {
    (void)attr; if (!c) return -1; c->seq = 0; return 0;
}
int pthread_cond_destroy(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    if (!c || !m) return -1;
    unsigned seq = __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE);
    pthread_mutex_unlock(m);
    while (__atomic_load_n(&c->seq, __ATOMIC_ACQUIRE) == seq) pthread_yield();
    pthread_mutex_lock(m);
    return 0;
}
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                           const struct timespec *abstime) {
    (void)abstime; return pthread_cond_wait(c, m);
}
int pthread_cond_signal(pthread_cond_t *c) {
    if (!c) return -1;
    __atomic_fetch_add(&c->seq, 1u, __ATOMIC_RELEASE); return 0;
}
int pthread_cond_broadcast(pthread_cond_t *c) {
    if (!c) return -1;
    __atomic_fetch_add(&c->seq, 1u, __ATOMIC_RELEASE); return 0;
}
/* ---- once / TLS / attr ---- */
int pthread_once(volatile int *once, void (*init)(void)) {
    if (!once || !init) return -1;
    up_init();
    int v = __atomic_load_n(once, __ATOMIC_ACQUIRE);
    if (v == 2) return 0;
    if (__atomic_exchange_n(once, 1, __ATOMIC_ACQ_REL) == 0) {
        init();
        __atomic_store_n(once, 2, __ATOMIC_RELEASE);
        return 0;
    }
    while (__atomic_load_n(once, __ATOMIC_ACQUIRE) != 2) pthread_yield();
    return 0;
}
int pthread_key_create(unsigned *key, void (*destructor)(void *)) {
    if (!key) return -1;
    for (unsigned i = 0; i < 8; i++) {
        if (!(g_keys_used & (1u << i))) {
            g_keys_used |= (1u << i);
            g_key_dtor[i] = destructor;
            *key = i;
            return 0;
        }
    }
    return -1;
}
int pthread_key_delete(unsigned key) {
    if (key >= 8) return -1;
    g_keys_used &= ~(1u << key); g_key_dtor[key] = NULL; return 0;
}
int pthread_setspecific(unsigned key, const void *value) {
    up_init();
    if (key >= 8 || !(g_keys_used & (1u << key)) || !g_cur) return -1;
    g_cur->keyval[key] = (void *)value; return 0;
}
void *pthread_getspecific(unsigned key) {
    up_init();
    if (key >= 8 || !g_cur) return NULL;
    return g_cur->keyval[key];
}
int pthread_attr_init(pthread_attr_t *a) { if (!a) return -1; a->detachstate = 0; return 0; }
int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int s) { if (!a) return -1; a->detachstate = s; return 0; }
