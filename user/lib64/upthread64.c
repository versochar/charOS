/* Faz 3.6: gercek 1:1 kernel-thread pthread (dinamik libc.so).
 * Her thread ayri kernel gorevidir (SYS_CLONE=116), ayni CR3'u paylasir;
 * kendi kullanici yigini, FS/TLS tabani, FPU durumu ve cekirdek zamanlamasi
 * vardir. Mutex/cond/once kullanici atomikleriyle, bekleme SYS_YIELD ile. */
#include "user64/charos64.h"

#define UP_MAX_THREADS 32
#define UP_STACK_SIZE  65536
#define UP_KEYS        8

struct upthread {
    long tid;
    void *(*fn)(void *);
    void *arg;
    void *ret;
    volatile int done;
    int detached;
    int is_main;
    u64 fs_base;
    u8 *stack;
    usize stack_size;
    void *keyval[UP_KEYS];
};

static struct upthread g_main;
static struct upthread *g_list[UP_MAX_THREADS];
static int g_n;
static int g_inited;
static volatile int g_lock;
static unsigned g_keys_used;
static void (*g_key_dtor[UP_KEYS])(void *);

static __thread struct upthread *g_self;

extern u64 __ldso_tls_thread_create(void) __attribute__((weak));
extern void __ldso_tls_thread_free(u64 fs) __attribute__((weak));

extern void up_kthread_finish(volatile int *done) __attribute__((noreturn));
__asm__(
".text\n"
".global up_kthread_finish\n"
".type up_kthread_finish,@function\n"
"up_kthread_finish:\n"
"  movl $1, (%rdi)\n"
"  movq $78, %rax\n"
"  xorq %rdi, %rdi\n"
"  syscall\n"
"1: jmp 1b\n"
".size up_kthread_finish,.-up_kthread_finish\n");

static void up_lock(void) {
    while (__atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE)) u_yield();
}
static void up_unlock(void) {
    __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE);
}
static u64 up_get_fs(void) {
    u64 v = 0;
    if (u_arch_prctl(ARCH_GET_FS, &v) != 0) return 0;
    return v;
}
static void up_init(void) {
    if (g_inited) return;
    g_main.is_main = 1;
    g_main.tid = u_syscall3(SYS_THREAD_SELF, 0, 0, 0);
    g_main.fs_base = up_get_fs();
    g_self = &g_main;
    g_inited = 1;
}
static struct upthread *up_self(void) {
    if (!g_inited) up_init();
    return g_self ? g_self : &g_main;
}
static int up_list_add(struct upthread *t) {
    up_lock();
    if (g_n >= UP_MAX_THREADS) { up_unlock(); return -1; }
    g_list[g_n++] = t;
    up_unlock();
    return 0;
}
static int up_list_remove(struct upthread *t) {
    int found = 0;
    up_lock();
    for (int i = 0; i < g_n; i++) {
        if (g_list[i] != t) continue;
        for (int j = i; j + 1 < g_n; j++) g_list[j] = g_list[j + 1];
        g_n--;
        found = 1;
        break;
    }
    up_unlock();
    return found ? 0 : -1;
}
static int up_list_has(struct upthread *t) {
    int found = 0;
    up_lock();
    for (int i = 0; i < g_n; i++) if (g_list[i] == t) { found = 1; break; }
    up_unlock();
    return found;
}
static void up_free_thread(struct upthread *t) {
    if (!t || t->is_main) return;
    if (t->fs_base && t->fs_base != g_main.fs_base && __ldso_tls_thread_free)
        __ldso_tls_thread_free(t->fs_base);
    if (t->stack) free(t->stack);
    free(t);
}
static void up_reap(void) {
    struct upthread *victims[8];
    int nv = 0;
    up_lock();
    for (int i = 0; i < g_n && nv < 8; ) {
        struct upthread *t = g_list[i];
        if (t && t->detached && __atomic_load_n(&t->done, __ATOMIC_ACQUIRE) &&
            t != g_self) {
            for (int j = i; j + 1 < g_n; j++) g_list[j] = g_list[j + 1];
            g_n--;
            victims[nv++] = t;
            continue;
        }
        i++;
    }
    up_unlock();
    for (int i = 0; i < nv; i++) up_free_thread(victims[i]);
}
static void up_thread_trampoline(void *arg) {
    struct upthread *t = (struct upthread *)arg;
    g_self = t;
    void *r = t->fn ? t->fn(t->arg) : NULL;
    pthread_exit(r);
    for (;;) {}
}

int pthread_create(pthread_t *th, const pthread_attr_t *attr,
                   void *(*fn)(void *), void *arg) {
    up_init();
    up_reap();
    if (!th || !fn) return -1;
    struct upthread *t = (struct upthread *)calloc(1, sizeof(*t));
    if (!t) return -1;
    u8 *stack = (u8 *)malloc(UP_STACK_SIZE);
    if (!stack) { free(t); return -1; }
    u64 fs = g_main.fs_base;
    if (__ldso_tls_thread_create) {
        fs = __ldso_tls_thread_create();
        if (!fs) { free(stack); free(t); return -1; }
    }
    t->fn = fn; t->arg = arg; t->stack = stack; t->stack_size = UP_STACK_SIZE;
    t->fs_base = fs;
    t->detached = (attr && attr->detachstate == PTHREAD_CREATE_DETACHED) ? 1 : 0;
    t->done = 0;
    if (up_list_add(t) != 0) { up_free_thread(t); return -1; }
    u64 top = ((u64)stack + UP_STACK_SIZE) & ~15ULL;
    u64 sp = top - 8ULL;
    *(u64 *)sp = 0;
    long tid = u_clone_thread((unsigned long)&up_thread_trampoline, sp,
                              (unsigned long)t, fs);
    if (tid < 0) {
        (void)up_list_remove(t);
        up_free_thread(t);
        return -1;
    }
    t->tid = tid;
    *th = t;
    return 0;
}

int pthread_join(pthread_t th, void **retval) {
    up_init();
    if (!th || th == up_self() || th->is_main) return -1;
    if (!up_list_has(th)) return -1;
    while (!__atomic_load_n(&th->done, __ATOMIC_ACQUIRE)) {
        up_reap();
        u_yield();
    }
    void *r = th->ret;
    if (retval) *retval = r;
    if (up_list_remove(th) != 0) return -1;
    up_free_thread(th);
    return 0;
}

int pthread_detach(pthread_t th) {
    up_init();
    if (!th || th == up_self() || th->is_main) return -1;
    if (!up_list_has(th)) return -1;
    up_lock();
    th->detached = 1;
    up_unlock();
    if (__atomic_load_n(&th->done, __ATOMIC_ACQUIRE)) up_reap();
    return 0;
}

void pthread_exit(void *retval) {
    struct upthread *t = g_self ? g_self : &g_main;
    if (t->is_main) u_exit(0);
    t->ret = retval;
    for (int k = 0; k < UP_KEYS; k++) {
        if ((g_keys_used & (1u << k)) && t->keyval[k] && g_key_dtor[k]) {
            void *v = t->keyval[k];
            t->keyval[k] = NULL;
            g_key_dtor[k](v);
        }
    }
    up_kthread_finish(&t->done);
    for (;;) {}
}

int pthread_yield(void) {
    up_init();
    u_yield();
    up_reap();
    return 0;
}
int sched_yield(void) { return pthread_yield(); }
pthread_t pthread_self(void) { return up_self(); }
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
int pthread_kill(pthread_t th, int sig) {
    up_init();
    if (!th || !th->tid) return -1;
    if (__atomic_load_n(&th->done, __ATOMIC_ACQUIRE)) return -1;
    return (int)u_kill(th->tid, sig);
}

/* ---- mutex ---- */
int pthread_mutex_init(pthread_mutex_t *m, const void *attr) {
    (void)attr;
    if (!m) return -1;
    m->lock = 0; m->owner = NULL; m->count = 0;
    return 0;
}
int pthread_mutex_destroy(pthread_mutex_t *m) {
    if (!m) return -1;
    m->lock = 0; m->owner = NULL; m->count = 0;
    return 0;
}
int pthread_mutex_trylock(pthread_mutex_t *m) {
    up_init();
    if (!m) return -1;
    struct upthread *me = up_self();
    if (m->owner == me) { m->count++; return 0; }
    if (__atomic_load_n(&m->lock, __ATOMIC_ACQUIRE) != 0) return 16;
    if (__atomic_exchange_n(&m->lock, 1, __ATOMIC_ACQ_REL) == 0) {
        m->owner = me; m->count = 1; return 0;
    }
    return 16;
}
int pthread_mutex_lock(pthread_mutex_t *m) {
    up_init();
    if (!m) return -1;
    struct upthread *me = up_self();
    if (m->owner == me) { m->count++; return 0; }
    for (;;) {
        if (__atomic_load_n(&m->lock, __ATOMIC_ACQUIRE) == 0 &&
            __atomic_exchange_n(&m->lock, 1, __ATOMIC_ACQ_REL) == 0) {
            m->owner = me; m->count = 1; return 0;
        }
        u_yield();
    }
}
int pthread_mutex_unlock(pthread_mutex_t *m) {
    up_init();
    if (!m || m->owner != up_self()) return -1;
    if (--m->count > 0) return 0;
    m->count = 0; m->owner = NULL;
    __atomic_store_n(&m->lock, 0, __ATOMIC_RELEASE);
    return 0;
}

/* ---- cond ---- */
int pthread_cond_init(pthread_cond_t *c, const void *attr) {
    (void)attr;
    if (!c) return -1;
    c->seq = 0;
    return 0;
}
int pthread_cond_destroy(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    if (!c || !m) return -1;
    unsigned seq = __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE);
    pthread_mutex_unlock(m);
    while (__atomic_load_n(&c->seq, __ATOMIC_ACQUIRE) == seq) u_yield();
    pthread_mutex_lock(m);
    return 0;
}
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                           const struct timespec *abstime) {
    (void)abstime;
    return pthread_cond_wait(c, m);
}
int pthread_cond_signal(pthread_cond_t *c) {
    if (!c) return -1;
    __atomic_fetch_add(&c->seq, 1u, __ATOMIC_RELEASE);
    return 0;
}
int pthread_cond_broadcast(pthread_cond_t *c) {
    if (!c) return -1;
    __atomic_fetch_add(&c->seq, 1u, __ATOMIC_RELEASE);
    return 0;
}

/* ---- once / keys / attr ---- */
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
    while (__atomic_load_n(once, __ATOMIC_ACQUIRE) != 2) u_yield();
    return 0;
}
int pthread_key_create(unsigned *key, void (*destructor)(void *)) {
    if (!key) return -1;
    for (unsigned i = 0; i < UP_KEYS; i++) {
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
    if (key >= UP_KEYS) return -1;
    g_keys_used &= ~(1u << key);
    g_key_dtor[key] = NULL;
    return 0;
}
int pthread_setspecific(unsigned key, const void *value) {
    up_init();
    if (key >= UP_KEYS || !(g_keys_used & (1u << key))) return -1;
    up_self()->keyval[key] = (void *)value;
    return 0;
}
void *pthread_getspecific(unsigned key) {
    up_init();
    if (key >= UP_KEYS) return NULL;
    return up_self()->keyval[key];
}
int pthread_attr_init(pthread_attr_t *a) {
    if (!a) return -1;
    a->detachstate = 0;
    return 0;
}
int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int s) {
    if (!a) return -1;
    a->detachstate = s;
    return 0;
}
