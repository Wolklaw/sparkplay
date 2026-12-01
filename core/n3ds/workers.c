/* Spark Play 3DS core: a small pool of helper threads (see workers.h).
 *
 * The helpers wait for a new job number, run their part, and count themselves done.
 * Windows uses its own threads and condition variables; everything else uses pthreads. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE   /* sched_getaffinity */
#endif
#include "workers.h"
#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>
typedef HANDLE thread_t;
typedef SRWLOCK lock_t;
typedef CONDITION_VARIABLE cond_t;
#define lock_init(l) InitializeSRWLock(l)
#define lock_free(l) ((void)0)
#define lock(l) AcquireSRWLockExclusive(l)
#define unlock(l) ReleaseSRWLockExclusive(l)
#define cond_init(c) InitializeConditionVariable(c)
#define cond_free(c) ((void)0)
#define cond_wait(c, l) SleepConditionVariableSRW(c, l, INFINITE, 0)
#define cond_wake_all(c) WakeAllConditionVariable(c)
#define cond_wake(c) WakeConditionVariable(c)
#else
#include <pthread.h>
#include <unistd.h>
#ifdef __linux__
#include <sched.h>
#endif
typedef pthread_t thread_t;
typedef pthread_mutex_t lock_t;
typedef pthread_cond_t cond_t;
#define lock_init(l) pthread_mutex_init(l, NULL)
#define lock_free(l) pthread_mutex_destroy(l)
#define lock(l) pthread_mutex_lock(l)
#define unlock(l) pthread_mutex_unlock(l)
#define cond_init(c) pthread_cond_init(c, NULL)
#define cond_free(c) pthread_cond_destroy(c)
#define cond_wait(c, l) pthread_cond_wait(c, l)
#define cond_wake_all(c) pthread_cond_broadcast(c)
#define cond_wake(c) pthread_cond_signal(c)
#endif

struct n3ds_workers {
    lock_t lock;
    cond_t start, done;
    unsigned job;                 /* bumped for each new job */
    int pending;                  /* helpers still working on it */
    int quit;
    workers_fn fn;
    void *ctx;
    int helpers, started;
    struct helper { n3ds_workers *w; int part; thread_t thread; } *h;
};

static void helper_loop(struct helper *me) {
    n3ds_workers *w = me->w;
    unsigned seen = 0;
    for (;;) {
        lock(&w->lock);
        while (w->job == seen && !w->quit) cond_wait(&w->start, &w->lock);
        if (w->quit) {
            unlock(&w->lock);
            return;
        }
        seen = w->job;
        workers_fn fn = w->fn;
        void *ctx = w->ctx;
        unlock(&w->lock);
        fn(ctx, me->part, w->helpers + 1);
        lock(&w->lock);
        if (--w->pending == 0) cond_wake(&w->done);
        unlock(&w->lock);
    }
}

#ifdef _WIN32
static DWORD WINAPI helper_main(LPVOID arg) { helper_loop(arg); return 0; }
static int thread_start(thread_t *t, struct helper *h) {
    *t = CreateThread(NULL, 0, helper_main, h, 0, NULL);
    return *t != NULL;
}
static void thread_join(thread_t t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
/* The CPUs this process may run on, which can be fewer than the machine has */
int workers_cpus(void) {
    DWORD_PTR mine, all;
    if (GetProcessAffinityMask(GetCurrentProcess(), &mine, &all) && mine) {
        int n = 0;
        for (; mine; mine &= mine - 1) n++;
        return n;
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
}
#else
static void *helper_main(void *arg) { helper_loop(arg); return NULL; }
static int thread_start(thread_t *t, struct helper *h) { return pthread_create(t, NULL, helper_main, h) == 0; }
static void thread_join(thread_t t) { pthread_join(t, NULL); }
/* The CPUs this process may run on (taskset, containers), which can be fewer than the machine has */
int workers_cpus(void) {
#ifdef __linux__
    cpu_set_t set;
    if (sched_getaffinity(0, sizeof set, &set) == 0 && CPU_COUNT(&set) > 0) return CPU_COUNT(&set);
#endif
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}
#endif

n3ds_workers *workers_new(int helpers) {
    if (helpers < 1) return NULL;
    n3ds_workers *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->h = calloc((size_t)helpers, sizeof *w->h);
    if (!w->h) {
        free(w);
        return NULL;
    }
    lock_init(&w->lock);
    cond_init(&w->start);
    cond_init(&w->done);
    w->helpers = helpers;
    for (int i = 0; i < helpers; i++) {
        w->h[i].w = w;
        w->h[i].part = i + 1;
        if (!thread_start(&w->h[i].thread, &w->h[i])) break;
        w->started++;
    }
    if (w->started < helpers) {   /* run with the ones that did start */
        if (!w->started) {
            workers_free(w);
            return NULL;
        }
        w->helpers = w->started;
    }
    return w;
}

int workers_parts(const n3ds_workers *w) { return w ? w->helpers + 1 : 1; }

void workers_run(n3ds_workers *w, workers_fn fn, void *ctx) {
    if (!w) {
        fn(ctx, 0, 1);
        return;
    }
    lock(&w->lock);
    w->fn = fn, w->ctx = ctx;
    w->pending = w->helpers;
    w->job++;
    cond_wake_all(&w->start);
    unlock(&w->lock);
    fn(ctx, 0, w->helpers + 1);
    lock(&w->lock);
    while (w->pending) cond_wait(&w->done, &w->lock);
    unlock(&w->lock);
}

void workers_free(n3ds_workers *w) {
    if (!w) return;
    lock(&w->lock);
    w->quit = 1;
    cond_wake_all(&w->start);
    unlock(&w->lock);
    for (int i = 0; i < w->started; i++) thread_join(w->h[i].thread);
    cond_free(&w->start);
    cond_free(&w->done);
    lock_free(&w->lock);
    free(w->h);
    free(w);
}

/* ---- the stream ----
 *
 * tail counts the jobs pushed, completed the jobs every thread has finished. Each thread
 * keeps its own next job number and walks the ring in order. done[slot] counts the threads
 * through a job; the one that makes it whole moves completed on (never back: a later job
 * can be counted whole first). The counters are seq_cst atomics, so a sleeper that checks
 * after counting itself in can't miss a wake (it holds the lock between the check and the
 * wait, and the waker takes the lock to wake). Threads spin a little before sleeping:
 * jobs come in bursts, a frame's draws a few microseconds apart. */

#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_SEQ_CST)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_SEQ_CST)
#define ADD(x, v) __atomic_add_fetch(&(x), (v), __ATOMIC_SEQ_CST)
#define SPINS 2000

#if defined(__x86_64__) || defined(__i386__)
#define relax() __builtin_ia32_pause()
#elif defined(__aarch64__)
#define relax() __asm__ __volatile__("yield")
#else
#define relax() ((void)0)
#endif

struct n3ds_stream {
    lock_t lock;
    cond_t work, idle;
    stream_fn fn;
    void *ctx;
    unsigned ring;
    int parts, started;
    unsigned tail, completed;
    int sleepers, waiters, quit;
    unsigned char *wait;   /* per slot: the job waits for the first after[slot] jobs */
    unsigned *after;
    int *done;
    struct sthread { n3ds_stream *st; int part; thread_t thread; } *t;
};

static int reached(unsigned have, unsigned want) { return (int)(have - want) >= 0; }

/* Waits until completed reaches want. */
static void stream_wait(n3ds_stream *st, unsigned want) {
    for (int i = 0; i < SPINS; i++) {
        if (reached(LOAD(st->completed), want)) return;
        relax();
    }
    lock(&st->lock);
    ADD(st->waiters, 1);
    while (!reached(LOAD(st->completed), want)) cond_wait(&st->idle, &st->lock);
    ADD(st->waiters, -1);
    unlock(&st->lock);
}

static void stream_finish(n3ds_stream *st, unsigned job) {
    if (ADD(st->done[job % st->ring], 1) != st->parts) return;
    unsigned want = job + 1, have = LOAD(st->completed);
    while (!reached(have, want) &&
           !__atomic_compare_exchange_n(&st->completed, &have, want, 0, __ATOMIC_SEQ_CST,
                                        __ATOMIC_SEQ_CST)) {
    }
    if (LOAD(st->waiters)) {
        lock(&st->lock);
        cond_wake_all(&st->idle);
        unlock(&st->lock);
    }
}

static void stream_loop(struct sthread *me) {
    n3ds_stream *st = me->st;
    unsigned next = 0;
    for (;;) {
        int spins = 0;
        while (LOAD(st->tail) == next) {
            if (LOAD(st->quit)) return;
            if (++spins < SPINS) {
                relax();
                continue;
            }
            lock(&st->lock);
            ADD(st->sleepers, 1);
            while (LOAD(st->tail) == next && !LOAD(st->quit)) cond_wait(&st->work, &st->lock);
            ADD(st->sleepers, -1);
            unlock(&st->lock);
        }
        unsigned slot = next % st->ring;
        if (st->wait[slot]) stream_wait(st, st->after[slot]);
        st->fn(st->ctx, slot, me->part, st->parts);
        stream_finish(st, next);
        next++;
    }
}

#ifdef _WIN32
static DWORD WINAPI stream_main(LPVOID arg) { stream_loop(arg); return 0; }
static int stream_start(thread_t *t, struct sthread *h) {
    *t = CreateThread(NULL, 0, stream_main, h, 0, NULL);
    return *t != NULL;
}
#else
static void *stream_main(void *arg) { stream_loop(arg); return NULL; }
static int stream_start(thread_t *t, struct sthread *h) { return pthread_create(t, NULL, stream_main, h) == 0; }
#endif

n3ds_stream *stream_new(int threads, unsigned ring, stream_fn fn, void *ctx) {
    if (threads < 1 || ring < 2) return NULL;
    n3ds_stream *st = calloc(1, sizeof *st);
    if (!st) return NULL;
    st->t = calloc((size_t)threads, sizeof *st->t);
    st->wait = calloc(ring, 1);
    st->after = calloc(ring, sizeof *st->after);
    st->done = calloc(ring, sizeof *st->done);
    if (!st->t || !st->wait || !st->after || !st->done) {
        free(st->t), free(st->wait), free(st->after), free(st->done), free(st);
        return NULL;
    }
    lock_init(&st->lock);
    cond_init(&st->work);
    cond_init(&st->idle);
    st->fn = fn, st->ctx = ctx, st->ring = ring;
    st->parts = threads;   /* fixed before any thread starts: parts must not change under them */
    for (int i = 0; i < threads; i++) {
        st->t[i].st = st;
        st->t[i].part = i;
        if (!stream_start(&st->t[i].thread, &st->t[i])) break;
        st->started++;
    }
    if (st->started < threads) {   /* a part would never run: stop the ones that did start */
        stream_free(st);
        return NULL;
    }
    return st;
}

int stream_parts(const n3ds_stream *st) { return st ? st->parts : 1; }

unsigned stream_slot(n3ds_stream *st) {
    unsigned tail = LOAD(st->tail);
    stream_wait(st, tail - st->ring + 1);
    return tail % st->ring;
}

void stream_push(n3ds_stream *st, int wait, unsigned after) {
    unsigned tail = LOAD(st->tail), slot = tail % st->ring;
    st->wait[slot] = (unsigned char)(wait != 0);
    st->after[slot] = after;
    STORE(st->done[slot], 0);
    STORE(st->tail, tail + 1);
    if (LOAD(st->sleepers)) {
        lock(&st->lock);
        cond_wake_all(&st->work);
        unlock(&st->lock);
    }
}

void stream_sync(n3ds_stream *st) {
    if (st) stream_wait(st, LOAD(st->tail));
}

unsigned stream_pushed(const n3ds_stream *st) { return st ? LOAD(st->tail) : 0; }

unsigned stream_completed(const n3ds_stream *st) { return st ? LOAD(st->completed) : 0; }

void stream_sync_to(n3ds_stream *st, unsigned jobs) {
    if (st && reached(LOAD(st->tail), jobs)) stream_wait(st, jobs);
}

void stream_free(n3ds_stream *st) {
    if (!st) return;
    if (st->started == st->parts) stream_sync(st);
    lock(&st->lock);
    STORE(st->quit, 1);
    cond_wake_all(&st->work);
    unlock(&st->lock);
    for (int i = 0; i < st->started; i++) thread_join(st->t[i].thread);
    cond_free(&st->work);
    cond_free(&st->idle);
    lock_free(&st->lock);
    free(st->t), free(st->wait), free(st->after), free(st->done);
    free(st);
}
