/* Spark Play 3DS core: a small pool of helper threads (see workers.h).
 *
 * The helpers wait for a new job number, run their part, and count themselves done.
 * Windows uses its own threads and condition variables; everything else uses pthreads. */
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
int workers_cpus(void) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
}
#else
static void *helper_main(void *arg) { helper_loop(arg); return NULL; }
static int thread_start(thread_t *t, struct helper *h) { return pthread_create(t, NULL, helper_main, h) == 0; }
static void thread_join(thread_t t) { pthread_join(t, NULL); }
int workers_cpus(void) {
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
