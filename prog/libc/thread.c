/* thread.c — потоки для программ (Runix 2.8): pthread_* поверх SYS_THREAD (41) / SYS_JOIN (42) */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static inline int sys(int n, int a, int b, int c)
{
    int r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
/* Начало потока: на стеке лежат [функция][аргумент]. Вызвать, код — в SYS_EXIT (1) */
#ifdef __x86_64__
__asm__(".globl rx_thread_entry\nrx_thread_entry:\n"                /* (с 3.1) 64 бита */
        " pop %rax\n pop %rdi\n and $-16, %rsp\n call *%rax\n"
        " mov %eax, %ebx\n mov $1, %eax\n int $0x80\n");
#else
__asm__(".globl rx_thread_entry\nrx_thread_entry:\n"
        " pop %eax\n pop %ecx\n sub $12, %esp\n push %ecx\n call *%eax\n"
        " mov %eax, %ebx\n mov $1, %eax\n int $0x80\n");
#endif
void rx_thread_entry(void);

#define MAXT 8
static void *stacks[MAXT];
static void *rets[MAXT];
static unsigned st_lo[MAXT], st_hi[MAXT];

int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg)
{
    size_t sz = a && a->stack ? (size_t)a->stack : 256 * 1024;
    char *st = malloc(sz);
    if (!st) return EAGAIN;
    unsigned long *top = (unsigned long *)(((unsigned long)(st + sz) & ~15ul) - 32);
    top[0] = (unsigned long)fn; top[1] = (unsigned long)arg;
    int k = sys(41, (int)(long)rx_thread_entry, (int)(long)top, 0);
    if (k < 0) { free(st); return EAGAIN; }
    stacks[k] = st; st_lo[k] = (unsigned)(long)st; st_hi[k] = (unsigned)(long)(st + sz);
    *t = (pthread_t)k + 1;                             /* 0 — главный поток */
    return 0;
}
int pthread_join(pthread_t t, void **ret)
{
    if (!t || t > MAXT) return EINVAL;
    int k = (int)t - 1;
    int r = sys(42, k, 0, 0);
    if (ret) *ret = (void *)(long)r;
    free(stacks[k]); stacks[k] = 0; st_lo[k] = st_hi[k] = 0;
    return 0;
}
int pthread_detach(pthread_t t) { (void)t; return 0; }
void pthread_exit(void *ret) { sys(1, (int)(long)ret, 0, 0); for (;;) ; }
pthread_t pthread_self(void)
{
    unsigned long sp;
#ifdef __x86_64__
    __asm__ volatile("mov %%rsp, %0" : "=r"(sp));
#else
    __asm__ volatile("mov %%esp, %0" : "=r"(sp));
#endif
    for (int k = 0; k < MAXT; k++) if (sp >= st_lo[k] && sp < st_hi[k]) return k + 1;
    return 0;
}
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
int pthread_attr_init(pthread_attr_t *a) { memset(a, 0, sizeof(*a)); return 0; }
int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_setstacksize(pthread_attr_t *a, size_t s) { a->stack = s; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int d) { a->detached = d; return 0; }

int sched_yield(void) { sys(6, 0, 0, 0); return 0; }  /* SYS_SLEEP 0 — отдать процессор */
static int xchg(volatile int *p, int v) { __asm__ volatile("xchgl %0, %1" : "+r"(v), "+m"(*p) : : "memory"); return v; }

int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) { memset((void *)m, 0, sizeof(*m)); if (a) m->recursive = a->type == PTHREAD_MUTEX_RECURSIVE; return 0; }
int pthread_mutex_destroy(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_trylock(pthread_mutex_t *m)
{
    int me = (int)pthread_self() + 1;
    if (m->recursive && m->lock && m->owner == me) { m->count++; return 0; }
    if (xchg(&m->lock, 1)) return EBUSY;
    m->owner = me; m->count = 1;
    return 0;
}
int pthread_mutex_lock(pthread_mutex_t *m)
{
    for (int spin = 0; pthread_mutex_trylock(m); spin++) { if (spin > 100) sched_yield(); else __asm__ volatile("pause"); }
    return 0;
}
int pthread_mutex_unlock(pthread_mutex_t *m)
{
    if (m->recursive && --m->count > 0) return 0;
    m->owner = 0;
    __asm__ volatile("" ::: "memory");
    m->lock = 0;
    return 0;
}
int pthread_mutexattr_init(pthread_mutexattr_t *a) { a->type = 0; return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int t) { a->type = t; return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { (void)a; return 0; }
int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) { (void)a; c->seq = 0; return 0; }
int pthread_cond_destroy(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m)
{
    int s = c->seq;
    pthread_mutex_unlock(m);
    while (c->seq == s) sched_yield();
    pthread_mutex_lock(m);
    return 0;
}
unsigned rx_ms(void);
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t)
{
    (void)t;                                          /* (время — примерно: до 1 с) */
    int s = c->seq; unsigned start = rx_ms();
    pthread_mutex_unlock(m);
    while (c->seq == s && rx_ms() - start < 1000) sched_yield();
    pthread_mutex_lock(m);
    return c->seq == s ? ETIMEDOUT : 0;
}
int pthread_cond_signal(pthread_cond_t *c) { __sync_fetch_and_add(&c->seq, 1); return 0; }
int pthread_cond_broadcast(pthread_cond_t *c) { __sync_fetch_and_add(&c->seq, 1); return 0; }
int pthread_once(pthread_once_t *o, void (*fn)(void))
{
    if (*o == 2) return 0;
    if (xchg((volatile int *)o, 1) == 0) { fn(); *o = 2; return 0; }
    while (*o != 2) sched_yield();
    return 0;
}
static const void *keys[16][MAXT + 1];
static unsigned nkeys;
int pthread_key_create(pthread_key_t *k, void (*d)(void *)) { (void)d; if (nkeys >= 16) return EAGAIN; *k = nkeys++; return 0; }
int pthread_setspecific(pthread_key_t k, const void *v) { if (k >= 16) return EINVAL; keys[k][pthread_self()] = v; return 0; }
void *pthread_getspecific(pthread_key_t k) { return k < 16 ? (void *)keys[k][pthread_self()] : 0; }

/* замок для malloc/free (libc.c): два потока не должны делить кучу одновременно */
static volatile int heap_lock;
void rx_heap_lock(void) { for (int spin = 0; xchg(&heap_lock, 1); spin++) if (spin > 100) sched_yield(); }
void rx_heap_unlock(void) { __asm__ volatile("" ::: "memory"); heap_lock = 0; }
