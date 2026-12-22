/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * bionic pthread / semaphore ABI on top of Vita kernel primitives, plus the
 * cooperative stop-the-world that lets Mono's Boehm GC run without signals.
 *
 * bionic (API < 21, 32 bit) mutexes and condition variables are ONE word. The
 * word holds a static initialiser (0 / 0x4000 / 0x8000) or, once used, a
 * pointer to our own object, so no side table is needed.
 *
 * Stop-the-world: Boehm calls tkill(thread, 30) for every registered thread,
 * waits for one sem_post per thread, marks, then tkill(thread, 24) and waits
 * again. The Vita has no signals, so:
 *   - a thread inside a blocking shim is "parked": its callee-saved registers
 *     are on its stack and its sp is published. The stopping thread fills in
 *     GC_thread.stop_info.stack_ptr and posts the ack on its behalf. If the
 *     wait ends meanwhile, the thread stays in gc_leave_blocking().
 *   - a running thread sees the pending request at its next shim call.
 * See docs/PATCHES.md P9.
 */
#include "reimpl/pthr.h"
#include "reimpl/sys.h"
#include "so_loader.h"
#include "utils/logger.h"

#include <errno.h>
#include <malloc.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#define GC_SIG_SUSPEND 30
#define GC_SIG_RESTART 24
#define DEFAULT_STACK (512 * 1024)
#define MIN_STACK     (128 * 1024)

/* bionic errno values that differ from newlib's. */
#define B_EBUSY     16
#define B_EINVAL    22
#define B_EDEADLK   35
#define B_ETIMEDOUT 110
#define B_ESRCH     3
#define B_EPERM     1

/* ---------------------------------------------------------------- threads */

typedef struct vthread {
    volatile SceUID tid;          /* 0 = free slot */
    pthread_t pt;
    volatile int parked;
    volatile int depth;
    volatile int pending;         /* suspend requested while running */
    volatile int stopped;         /* world is stopped, stay parked */
    void *sp;
    void *stack_base;
    size_t stack_size;
    SceUID cv_sema;
    int berrno;
    char name[16];
} vthread;

#define MAX_VTHREADS 128
static vthread g_threads[MAX_VTHREADS];
static volatile int g_threads_lock;
static volatile int g_world_lock;
static int *g_last_sem;
static int *g_gc_ack_sem;

static void spin_lock(volatile int *l) {
    int n = 0;
    while (__sync_lock_test_and_set(l, 1)) {
        /* Strict priority scheduling: a spinner could starve the holder. */
        if (++n > 64)
            sceKernelDelayThread(20);
    }
}
static void spin_unlock(volatile int *l) { __sync_lock_release(l); }

static vthread *find_tid(SceUID tid) {
    unsigned h = ((unsigned) tid >> 1) % MAX_VTHREADS;
    for (unsigned i = 0; i < MAX_VTHREADS; i++) {
        vthread *t = &g_threads[(h + i) % MAX_VTHREADS];
        if (t->tid == tid)
            return t;
    }
    return NULL;
}

static vthread *self(void) {
    SceUID tid = sceKernelGetThreadId();
    vthread *t = find_tid(tid);
    if (t)
        return t;
    spin_lock(&g_threads_lock);
    unsigned h = ((unsigned) tid >> 1) % MAX_VTHREADS;
    for (unsigned i = 0; i < MAX_VTHREADS; i++) {
        vthread *c = &g_threads[(h + i) % MAX_VTHREADS];
        if (c->tid == 0) {
            memset(c, 0, sizeof(*c));
            c->cv_sema = sceKernelCreateSema("nfh2_cv", 0, 0, 0x7fffffff, NULL);
            c->pt = pthread_self();
            SceKernelThreadInfo info;
            memset(&info, 0, sizeof(info));
            info.size = sizeof(info);
            if (sceKernelGetThreadInfo(tid, &info) >= 0) {
                c->stack_base = info.stack;
                c->stack_size = info.stackSize;
            }
            __sync_synchronize();
            c->tid = tid;
            t = c;
            break;
        }
    }
    spin_unlock(&g_threads_lock);
    if (!t) {
        l_fatal("pthr: more than %d threads", MAX_VTHREADS);
        abort();
    }
    return t;
}

static void forget_self(void) {
    vthread *t = find_tid(sceKernelGetThreadId());
    if (!t)
        return;
    spin_lock(&g_threads_lock);
    sceKernelDeleteSema(t->cv_sema);
    t->tid = 0;
    spin_unlock(&g_threads_lock);
}

/* ---------------------------------------------------------- stop the world */

typedef struct {               /* libmono GC_Thread_Rep, checked in 0x2bb79c */
    void *next;
    pthread_t id;
    int kernel_id;
    int signal;
    unsigned last_stop_count;
    void *stack_ptr;
} gc_thread_rep;

static void gc_ack(void) {
    if (g_gc_ack_sem)
        sceKernelSignalSema(*g_gc_ack_sem, 1);
}

/* world lock held, t parked */
static void gc_mark_stopped(vthread *t) {
    static gc_thread_rep *(*lookup)(pthread_t);
    if (!lookup)
        lookup = (void *) so_symbol(&so_mod_mono, "GC_lookup_thread");
    gc_thread_rep *rep = lookup ? lookup(t->pt) : NULL;
    if (rep)
        rep->stack_ptr = t->sp;
    else
        l_error("gc: no GC record for thread 0x%x", t->tid);
    t->pending = 0;
    t->stopped = 1;
    gc_ack();
}

static void __attribute__((noinline)) park(vthread *t, void *sp) {
    spin_lock(&g_world_lock);
    t->sp = sp;
    t->parked = 1;
    if (t->pending)
        gc_mark_stopped(t);
    spin_unlock(&g_world_lock);
}

static void unpark(vthread *t) {
    for (;;) {
        spin_lock(&g_world_lock);
        if (!t->stopped) {
            t->parked = 0;
            spin_unlock(&g_world_lock);
            return;
        }
        spin_unlock(&g_world_lock);
        sceKernelDelayThread(100);
    }
}

/* r4-r11 may hold the only reference to an object, so GC_BLOCK_BEGIN stores
 * them in the shim's own (live) frame and that address becomes the scan start:
 * every caller frame lies above it. */
void gc_enter_blocking(void *regs) {
    vthread *t = self();
    if (t->depth++)
        return;
    park(t, (void *) ((uintptr_t) regs & ~7u));
}

void gc_leave_blocking(void) {
    vthread *t = self();
    if (--t->depth)
        return;
    unpark(t);
}

void gc_safepoint(void) {
    vthread *t = self();
    if (!t->pending || t->depth)
        return;
    GC_BLOCK_BEGIN();
    GC_BLOCK_END();
}

int *pthr_errno_slot(void) { return &self()->berrno; }

/* The GC initialises its ack semaphore immediately before it installs the
 * suspend handler (pthread_stop_init), which identifies it. */
void pthr_note_sigaction(int sig) {
    if (sig == GC_SIG_SUSPEND && g_last_sem) {
        g_gc_ack_sem = g_last_sem;
        l_info("gc: cooperative stop-the-world ready (ack sem %p)", g_gc_ack_sem);
    }
}

int tkill_soloader(int tid, int sig) {
    vthread *t = find_tid(tid);
    if (!t) {
        l_warn("tkill(0x%x, %d): no such thread", tid, sig);
        return -1;
    }
    if (sig == GC_SIG_SUSPEND) {
        spin_lock(&g_world_lock);
        if (t->parked)
            gc_mark_stopped(t);
        else
            t->pending = 1;
        spin_unlock(&g_world_lock);
        return 0;
    }
    if (sig == GC_SIG_RESTART) {
        spin_lock(&g_world_lock);
        t->stopped = 0;
        gc_ack();
        spin_unlock(&g_world_lock);
        return 0;
    }
    l_warn("tkill(0x%x, %d): signal ignored", tid, sig);
    return 0;
}

int pthread_kill_soloader(pthread_t thread, int sig) {
    if (sig == 0)
        return 0;
    for (int i = 0; i < MAX_VTHREADS; i++)
        if (g_threads[i].tid && g_threads[i].pt == thread)
            return tkill_soloader(g_threads[i].tid, sig) ? B_ESRCH : 0;
    return B_ESRCH;
}

/* ---------------------------------------------------------------- mutexes */

typedef struct {
    volatile int state;    /* 0 free, 1 locked, 2 locked + waiters */
    volatile SceUID owner;
    int count;
    int kind;              /* bionic: 0 normal, 1 recursive, 2 errorcheck */
    SceUID sema;
} vmutex;

static vmutex *mutex_new(int kind) {
    vmutex *m = calloc(1, sizeof(*m));
    if (!m)
        return NULL;
    m->kind = kind;
    m->sema = sceKernelCreateSema("nfh2_mtx", 0, 0, 0x7fffffff, NULL);
    if (m->sema < 0)
        l_error("mutex: sceKernelCreateSema 0x%x", m->sema);
    return m;
}
static void mutex_free(vmutex *m) {
    sceKernelDeleteSema(m->sema);
    free(m);
}

static vmutex *mutex_get(pthread_mutex_t_bionic *b) {
    uintptr_t v = (uintptr_t) b->real_ptr;
    if (v > 0xffff)
        return (vmutex *) v;
    vmutex *m = mutex_new((v & 0xc000) >> 14);
    if (!__sync_bool_compare_and_swap(&b->real_ptr, (void *) v, m)) {
        mutex_free(m);
        return (vmutex *) b->real_ptr;
    }
    return m;
}

static int mutex_try(vmutex *m) {
    SceUID me = sceKernelGetThreadId();
    if (m->kind && m->owner == me) {
        if (m->kind == 2)
            return B_EDEADLK;
        m->count++;
        return 0;
    }
    if (__sync_bool_compare_and_swap(&m->state, 0, 1)) {
        m->owner = me;
        m->count = 1;
        return 0;
    }
    return B_EBUSY;
}

static int mutex_lock(vmutex *m) {
    int r = mutex_try(m);
    if (r != B_EBUSY)
        return r;
    GC_BLOCK_BEGIN();
    while (__atomic_exchange_n(&m->state, 2, __ATOMIC_ACQ_REL) != 0)
        sceKernelWaitSema(m->sema, 1, NULL);
    m->owner = sceKernelGetThreadId();
    m->count = 1;
    GC_BLOCK_END();
    return 0;
}

static int mutex_unlock(vmutex *m) {
    if (m->kind) {
        if (m->owner != sceKernelGetThreadId())
            return B_EPERM;
        if (--m->count > 0)
            return 0;
    }
    m->owner = 0;
    if (__atomic_exchange_n(&m->state, 0, __ATOMIC_ACQ_REL) == 2)
        sceKernelSignalSema(m->sema, 1);
    return 0;
}

int pthread_mutexattr_init_soloader(pthread_mutexattr_t *a) { if (!a) return B_EINVAL; *(int *) a = 0; return 0; }
int pthread_mutexattr_destroy_soloader(pthread_mutexattr_t *a) { if (!a) return B_EINVAL; *(int *) a = -1; return 0; }
int pthread_mutexattr_settype_soloader(pthread_mutexattr_t *a, int type) {
    if (!a || type < 0 || type > 2) return B_EINVAL;
    *(int *) a = type;
    return 0;
}
int pthread_mutex_init_soloader(pthread_mutex_t_bionic *b, const pthread_mutexattr_t *attr) {
    if (!b) return B_EINVAL;
    b->real_ptr = mutex_new(attr ? (*(const int *) attr & 3) : 0);
    return b->real_ptr ? 0 : ENOMEM;
}
int pthread_mutex_destroy_soloader(pthread_mutex_t_bionic *b) {
    if (!b) return B_EINVAL;
    void *p = b->real_ptr;
    b->real_ptr = NULL;
    if ((uintptr_t) p > 0xffff)
        mutex_free(p);
    return 0;
}
int pthread_mutex_lock_soloader(pthread_mutex_t_bionic *b) {
    if (!b) return B_EINVAL;
    gc_safepoint();
    return mutex_lock(mutex_get(b));
}
int pthread_mutex_trylock_soloader(pthread_mutex_t_bionic *b) {
    if (!b) return B_EINVAL;
    gc_safepoint();
    int r = mutex_try(mutex_get(b));
    return r == B_EDEADLK ? B_EBUSY : r;
}
int pthread_mutex_unlock_soloader(pthread_mutex_t_bionic *b) {
    if (!b) return B_EINVAL;
    return mutex_unlock(mutex_get(b));
}

/* ----------------------------------------------------- condition variables */

typedef struct cv_node {
    struct cv_node *next;
    SceUID sema;
    int queued;
} cv_node;

typedef struct {
    volatile int lock;
    cv_node *head, *tail;
} vcond;

static vcond *cond_get(pthread_cond_t_bionic *b) {
    uintptr_t v = (uintptr_t) b->real_ptr;
    if (v > 0xffff)
        return (vcond *) v;
    vcond *c = calloc(1, sizeof(*c));
    if (!__sync_bool_compare_and_swap(&b->real_ptr, (void *) v, c)) {
        free(c);
        return (vcond *) b->real_ptr;
    }
    return c;
}

int pthread_condattr_init_soloader(pthread_condattr_t *a) { if (a) *(int *) a = 0; return 0; }
int pthread_condattr_destroy_soloader(pthread_condattr_t *a) { (void) a; return 0; }
int pthread_cond_init_soloader(pthread_cond_t_bionic *b, const pthread_condattr_t *attr) {
    (void) attr;
    if (!b) return B_EINVAL;
    b->real_ptr = calloc(1, sizeof(vcond));
    return b->real_ptr ? 0 : ENOMEM;
}
int pthread_cond_destroy_soloader(pthread_cond_t_bionic *b) {
    if (!b) return B_EINVAL;
    void *p = b->real_ptr;
    b->real_ptr = NULL;
    if ((uintptr_t) p > 0xffff)
        free(p);
    return 0;
}

static int cond_wake(vcond *c, int all) {
    spin_lock(&c->lock);
    while (c->head) {
        cv_node *n = c->head;
        c->head = n->next;
        if (!c->head)
            c->tail = NULL;
        SceUID s = n->sema;      /* n may vanish once queued is cleared */
        n->queued = 0;
        sceKernelSignalSema(s, 1);
        if (!all)
            break;
    }
    spin_unlock(&c->lock);
    return 0;
}

static int cond_wait_us(vcond *c, vmutex *m, int64_t us) {
    vthread *t = self();
    cv_node n = { NULL, t->cv_sema, 1 };
    int ret = 0;

    spin_lock(&c->lock);
    if (c->tail) c->tail->next = &n; else c->head = &n;
    c->tail = &n;
    spin_unlock(&c->lock);

    int saved = m->count;
    m->count = 1;
    mutex_unlock(m);

    GC_BLOCK_BEGIN();
    int r;
    if (us < 0) {
        r = sceKernelWaitSema(n.sema, 1, NULL);
    } else {
        SceUInt to = us > 0x7fffffff ? 0x7fffffff : (SceUInt) us;
        r = to ? sceKernelWaitSema(n.sema, 1, &to) : -1;
    }
    if (r < 0) {
        spin_lock(&c->lock);
        if (n.queued) {
            cv_node *prev = NULL, *i = c->head;
            while (i && i != &n) { prev = i; i = i->next; }
            if (i) {
                if (prev) prev->next = n.next; else c->head = n.next;
                if (c->tail == &n) c->tail = prev;
            }
            spin_unlock(&c->lock);
            ret = B_ETIMEDOUT;
        } else {                 /* signalled while timing out: take it */
            spin_unlock(&c->lock);
            sceKernelWaitSema(n.sema, 1, NULL);
        }
    }
    GC_BLOCK_END();
    mutex_lock(m);
    m->count = saved;
    return ret;
}

int pthread_cond_wait_soloader(pthread_cond_t_bionic *c, pthread_mutex_t_bionic *m) {
    if (!c || !m) return B_EINVAL;
    return cond_wait_us(cond_get(c), mutex_get(m), -1);
}

static int64_t until_us(const struct timespec *abst) {
    struct timespec now;
    clock_gettime_soloader(0 /* CLOCK_REALTIME */, &now);
    int64_t d = ((int64_t) abst->tv_sec - now.tv_sec) * 1000000 +
                (abst->tv_nsec - now.tv_nsec) / 1000;
    return d < 0 ? 0 : d;
}

int pthread_cond_timedwait_soloader(pthread_cond_t_bionic *c, pthread_mutex_t_bionic *m, struct timespec *t) {
    if (!c || !m || !t) return B_EINVAL;
    return cond_wait_us(cond_get(c), mutex_get(m), until_us(t));
}
int pthread_cond_signal_soloader(pthread_cond_t_bionic *c) { return c ? cond_wake(cond_get(c), 0) : B_EINVAL; }
int pthread_cond_broadcast_soloader(pthread_cond_t_bionic *c) { return c ? cond_wake(cond_get(c), 1) : B_EINVAL; }

/* ------------------------------------------------------------- semaphores */

int sem_init_soloader(int *s, int pshared, unsigned int value) {
    (void) pshared;
    *s = sceKernelCreateSema("nfh2_sem", 0, (int) value, 0x7fffffff, NULL);
    g_last_sem = s;
    return *s < 0 ? -1 : 0;
}
int sem_destroy_soloader(int *s) { return sceKernelDeleteSema(*s) < 0 ? -1 : 0; }
int sem_post_soloader(int *s) { return sceKernelSignalSema(*s, 1) < 0 ? -1 : 0; }
int sem_getvalue_soloader(int *s, int *v) {
    SceKernelSemaInfo i;
    memset(&i, 0, sizeof(i));
    i.size = sizeof(i);
    if (sceKernelGetSemaInfo(*s, &i) < 0) return -1;
    if (v) *v = i.currentCount;
    return 0;
}
int sem_trywait_soloader(int *s) {
    gc_safepoint();
    if (sceKernelPollSema(*s, 1) < 0) { errno = EAGAIN; return -1; }
    return 0;
}

static void report_gc_stall(void) {
    for (int i = 0; i < MAX_VTHREADS; i++)
        if (g_threads[i].tid && g_threads[i].pending)
            l_warn("gc: waiting for running thread 0x%x (%s)", g_threads[i].tid, g_threads[i].name);
}

int sem_wait_soloader(int *s) {
    GC_BLOCK_BEGIN();
    int r;
    if (s == g_gc_ack_sem) {
        SceUInt to = 2000000;
        while ((r = sceKernelWaitSema(*s, 1, &to)) < 0) {
            report_gc_stall();
            to = 2000000;
        }
    } else {
        r = sceKernelWaitSema(*s, 1, NULL);
    }
    GC_BLOCK_END();
    return r < 0 ? -1 : 0;
}
int sem_timedwait_soloader(int *s, const struct timespec *t) {
    int64_t us = until_us(t);
    SceUInt to = us > 0x7fffffff ? 0x7fffffff : (SceUInt) us;
    GC_BLOCK_BEGIN();
    int r = to ? sceKernelWaitSema(*s, 1, &to) : sceKernelPollSema(*s, 1);
    GC_BLOCK_END();
    if (r < 0) { errno = ETIMEDOUT; return -1; }
    return 0;
}

/* ---------------------------------------------------------------- threads */

typedef struct { void *(*start)(void *); void *param; } thread_start;

static void *trampoline(void *arg) {
    thread_start s = *(thread_start *) arg;
    free(arg);
    (void) self();
    void *r = s.start(s.param);
    forget_self();
    return r;
}

int pthread_create_soloader(pthread_t *thread, const pthread_attr_t_bionic *attr,
                            void *(*start)(void *), void *param) {
    size_t stack = attr && attr->stack_size ? attr->stack_size : DEFAULT_STACK;
    if (stack < MIN_STACK) stack = MIN_STACK;
    stack = (stack + 0xfff) & ~(size_t) 0xfff;

    thread_start *s = malloc(sizeof(*s));
    if (!s) return ENOMEM;
    s->start = start;
    s->param = param;

    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, stack);
    if (attr && (attr->flags & 1))
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t local;
    int r = pthread_create(&local, &a, trampoline, s);
    pthread_attr_destroy(&a);
    if (r) {
        l_error("pthread_create(stack %u KB) failed: %d", (unsigned) (stack / 1024), r);
        free(s);
        return r;
    }
    if (thread) *thread = local;
    l_debug("pthread_create: start=%p stack=%u KB", start, (unsigned) (stack / 1024));
    return 0;
}

void pthread_exit_soloader(void *ret) {
    forget_self();
    pthread_exit(ret);
    __builtin_unreachable();
}
int pthread_join_soloader(pthread_t t, void **v) {
    GC_BLOCK_BEGIN();
    int r = pthread_join(t, v);
    GC_BLOCK_END();
    return r;
}
int pthread_detach_soloader(pthread_t t) { return pthread_detach(t); }
int pthread_equal_soloader(const pthread_t a, const pthread_t b) { return a == b; }
pthread_t pthread_self_soloader() { return pthread_self(); }
int pthread_setschedparam_soloader(pthread_t t, int policy, const struct sched_param *p) {
    (void) t; (void) policy; (void) p;
    return 0;                  /* Linux priorities have no meaning here */
}
int pthread_getschedparam_soloader(pthread_t t, int *policy, struct sched_param *p) {
    (void) t;
    if (policy) *policy = 0;
    if (p) memset(p, 0, 4);
    return 0;
}

int pthread_once_soloader(volatile int *once, void (*init)(void)) {
    if (!once || !init) return B_EINVAL;
    if (*once == 2) return 0;
    if (__sync_bool_compare_and_swap(once, 0, 1)) {
        init();
        __sync_synchronize();
        *once = 2;
        return 0;
    }
    GC_BLOCK_BEGIN();
    while (*once != 2)
        sceKernelDelayThread(100);
    GC_BLOCK_END();
    return 0;
}

int pthread_setname_np_soloader(pthread_t t, const char *name) {
    for (int i = 0; name && i < MAX_VTHREADS; i++)
        if (g_threads[i].tid && g_threads[i].pt == t)
            sceClibSnprintf(g_threads[i].name, sizeof(g_threads[i].name), "%s", name);
    return 0;
}

/* ------------------------------------------------- attributes (24 bytes) */

int pthread_attr_init_soloader(pthread_attr_t_bionic *a) {
    if (!a) return B_EINVAL;
    memset(a, 0, sizeof(*a));
    a->stack_size = DEFAULT_STACK;
    a->guard_size = 4096;
    return 0;
}
int pthread_attr_destroy_soloader(pthread_attr_t_bionic *a) { (void) a; return 0; }
int pthread_attr_setdetachstate_soloader(pthread_attr_t_bionic *a, int state) {
    if (!a) return B_EINVAL;       /* bionic: JOINABLE 0, DETACHED 1 */
    if (state) a->flags |= 1; else a->flags &= ~1u;
    return 0;
}
int pthread_attr_getdetachstate_bionic(void *attr, int *state) {
    *state = ((pthread_attr_t_bionic *) attr)->flags & 1;
    return 0;
}
int pthread_attr_setstacksize_soloader(pthread_attr_t_bionic *a, size_t s) { if (!a) return B_EINVAL; a->stack_size = s; return 0; }
int pthread_attr_getstacksize_soloader(const pthread_attr_t_bionic *a, size_t *s) { *s = a->stack_size; return 0; }
int pthread_attr_setschedpolicy_soloader(pthread_attr_t_bionic *a, int p) { a->sched_policy = p; return 0; }

int pthread_getattr_np_bionic(pthread_t thread, void *attr) {
    pthread_attr_t_bionic *a = attr;
    vthread *t = self();
    if (thread != t->pt) {
        t = NULL;
        for (int i = 0; i < MAX_VTHREADS; i++)
            if (g_threads[i].tid && g_threads[i].pt == thread) t = &g_threads[i];
        if (!t) return B_ESRCH;
    }
    memset(a, 0, sizeof(*a));
    a->stack_base = t->stack_base;
    a->stack_size = t->stack_size;
    l_debug("pthread_getattr_np: thread 0x%x stack %p+0x%x", t->tid, t->stack_base, (unsigned) t->stack_size);
    return 0;
}
int pthread_attr_getstack_bionic(void *attr, void **base, size_t *size) {
    pthread_attr_t_bionic *a = attr;
    *base = a->stack_base;
    *size = a->stack_size;
    return 0;
}

/* --------------------------------------------------------------- sleeping */

int usleep_soloader(unsigned us) {
    GC_BLOCK_BEGIN();
    sceKernelDelayThread(us ? us : 1);
    GC_BLOCK_END();
    return 0;
}
unsigned sleep_soloader(unsigned s) {
    while (s--) usleep_soloader(1000000);
    return 0;
}
int nanosleep_soloader(const struct timespec *req, struct timespec *rem) {
    if (rem) memset(rem, 0, 8);
    int64_t us = (int64_t) req->tv_sec * 1000000 + (req->tv_nsec + 999) / 1000;
    while (us > 1000000) { usleep_soloader(1000000); us -= 1000000; }
    return usleep_soloader((unsigned) us);
}
int sched_yield_soloader(void) { return usleep_soloader(1); }
