/* Spark Play 3DS core: the kernel, high-level.
 *
 * One process (the game) with up to N3DS_MAX_THREADS threads on one emulated core. The
 * scheduler is strict priority (0 is highest), first come first served within a
 * priority, no time slicing: the same rules a 3DS application core runs by. A thread runs
 * until it waits, sleeps, yields or a higher priority thread becomes ready.
 *
 * Threads are only switched outside arm11_run: when a system call changes who should run,
 * it sets cpu.stop and n3ds_run_frame picks the next thread.
 *
 * System call numbers, arguments and results as documented on 3dbrew and as the games'
 * own call sites use them. */
#include "n3ds.h"
#include <string.h>

#define NEVER (~0ull)
#define PSEUDO_THREAD 0xFFFF8000u
#define PSEUDO_PROCESS 0xFFFF8001u

/* ───────────── objects and handles ───────────── */

int kernel_new_obj(n3ds *s, int type) {
    for (int i = 1; i < N3DS_MAX_OBJS; i++)
        if (s->objs[i].type == KO_FREE) {
            memset(&s->objs[i], 0, sizeof s->objs[i]);
            s->objs[i].type = (u8)type;
            s->objs[i].refs = 1;
            return i;
        }
    return -1;
}

static void remove_timer(n3ds *s, int obj) {
    for (int i = 0; i < s->timer_count; i++)
        if (s->timers[i] == obj) {
            s->timers[i] = s->timers[--s->timer_count];
            return;
        }
}

/* Reads or writes len bytes at off in a shared memory block; 0 if out of range */
int kernel_shm_io(n3ds *s, n3ds_obj *o, u32 off, void *buf, u32 len, int write) {
    if (!o || off > o->u.shm.size || len > o->u.shm.size - off) return 0;
    if (o->u.shm.app_va) {
        u32 va = o->u.shm.app_va + off;
        return (write ? mem_copy_out(s, va, buf, len) : mem_copy_in(s, buf, va, len)) == len;
    }
    u8 *h = mem_phys(s, o->u.shm.paddr + off, len);
    if (!h) return 0;
    if (write) memcpy(h, buf, len);
    else memcpy(buf, h, len);
    return 1;
}

void kernel_obj_put(n3ds *s, int obj) {
    n3ds_obj *o = &s->objs[obj];
    if (!o->refs || --o->refs) return;
    if (o->type == KO_THREAD) {
        n3ds_thread *t = &s->threads[o->u.th.index];
        if (t->state == TH_DEAD) t->state = TH_FREE;
    }
    if (o->type == KO_TIMER) remove_timer(s, obj);
    o->type = KO_FREE;
}

u32 kernel_new_handle(n3ds *s, int obj) {
    for (int i = 0; i < N3DS_MAX_HANDLES; i++)
        if (!s->handles[i]) {
            s->handles[i] = (u16)(obj + 1);
            if (!s->handle_gen[i] || ++s->handle_gen[i] >= 0x10000) s->handle_gen[i] = 1;
            return s->handle_gen[i] << 15 | (u32)i;
        }
    return 0;
}

/* Object index for a handle, or -1 */
static int handle_obj(n3ds *s, u32 h) {
    if (h == PSEUDO_THREAD) return s->cur >= 0 ? s->threads[s->cur].obj : -1;
    if (h == PSEUDO_PROCESS) return s->process_obj;
    u32 slot = h & 0x7FFF, gen = h >> 15;
    if (slot >= N3DS_MAX_HANDLES || !s->handles[slot] || s->handle_gen[slot] != gen) return -1;
    return s->handles[slot] - 1;
}

n3ds_obj *kernel_obj(n3ds *s, u32 handle, int type) {
    int i = handle_obj(s, handle);
    if (i < 0) return NULL;
    n3ds_obj *o = &s->objs[i];
    return type < 0 || o->type == type ? o : NULL;
}

static int close_handle(n3ds *s, u32 h) {
    u32 slot = h & 0x7FFF, gen = h >> 15;
    if (slot >= N3DS_MAX_HANDLES || !s->handles[slot] || s->handle_gen[slot] != gen) return -1;
    int obj = s->handles[slot] - 1;
    s->handles[slot] = 0;
    kernel_obj_put(s, obj);
    return 0;
}

/* A new object with a handle to it: returns the handle, 0 if out of either */
static u32 new_obj_handle(n3ds *s, int type, int *obj_out) {
    int obj = kernel_new_obj(s, type);
    if (obj < 0) return 0;
    u32 h = kernel_new_handle(s, obj);
    if (!h) {
        s->objs[obj].type = KO_FREE;
        return 0;
    }
    if (obj_out) *obj_out = obj;
    return h;
}

u32 kernel_handle_to(n3ds *s, int obj) {
    u32 h = kernel_new_handle(s, obj);
    if (h) s->objs[obj].refs++;
    return h;
}

int kernel_new_event(n3ds *s, int reset) {
    int obj = kernel_new_obj(s, KO_EVENT);
    if (obj >= 0) s->objs[obj].u.ev.reset = (u8)reset;
    return obj;
}

int kernel_new_shmem(n3ds *s, u32 size, u32 other_perm) {
    size = (size + 0xFFF) & ~0xFFFu;
    u32 pa = mem_sys_alloc(s, size);
    if (!pa) return -1;
    int obj = kernel_new_obj(s, KO_SHMEM);
    if (obj < 0) return -1;
    n3ds_obj *o = &s->objs[obj];
    o->u.shm.paddr = pa;
    o->u.shm.app_va = 0;
    o->u.shm.size = size;
    o->u.shm.my_perm = MP_RW;
    o->u.shm.other_perm = other_perm;
    return obj;
}

u32 kernel_free_area(n3ds *s, u32 lo, u32 hi, u32 size) {
    size = (size + 0xFFF) & ~0xFFFu;
    if (!size || lo & 0xFFF || hi < lo || size > hi - lo) return 0;
    for (u32 a = lo; size <= hi - a; a += 0x1000) {
        u32 k = 0;
        while (k < size && s->page_state[(a + k) >> 12] == MS_FREE) k += 0x1000;
        if (k == size) return a;
        a += k;   /* past the used page */
    }
    return 0;
}

int kernel_obj_index(n3ds *s, u32 handle, int type) {
    n3ds_obj *o = kernel_obj(s, handle, type);
    return o ? (int)(o - s->objs) : -1;
}

/* ───────────── threads ───────────── */

n3ds_thread *kernel_current(n3ds *s) { return s->cur >= 0 ? &s->threads[s->cur] : NULL; }

static void save_ctx(n3ds *s, n3ds_thread *t) {
    arm11 *c = &s->cpu;
    memcpy(t->ctx.r, c->r, sizeof t->ctx.r);
    t->ctx.pc = c->pc;
    t->ctx.cpsr = c->cpsr;
    memcpy(t->ctx.vfp, c->vfp.s, sizeof t->ctx.vfp);
    t->ctx.fpscr = c->fpscr;
    t->ctx.fpexc = c->fpexc;
    t->ctx.tpidrurw = c->tpidrurw;
}

static void load_ctx(n3ds *s, n3ds_thread *t) {
    arm11 *c = &s->cpu;
    memcpy(c->r, t->ctx.r, sizeof t->ctx.r);
    c->pc = t->ctx.pc;
    c->cpsr = t->ctx.cpsr;
    memcpy(c->vfp.s, t->ctx.vfp, sizeof t->ctx.vfp);
    c->fpscr = t->ctx.fpscr;
    c->fpexc = t->ctx.fpexc;
    c->tpidrurw = t->ctx.tpidrurw;
    c->tls = t->tls;
    c->excl_valid = 0;
    c->branched = 0;
}

void kernel_switch(n3ds *s, int ti) {
    if (ti == s->cur) return;
    if (s->cur >= 0) {
        n3ds_thread *o = &s->threads[s->cur];
        if (o->state != TH_FREE) save_ctx(s, o);
    }
    s->cur = ti;
    if (ti >= 0) load_ctx(s, &s->threads[ti]);
}

/* A register of a thread, wherever its context is right now */
static void set_reg(n3ds *s, int ti, int r, u32 v) {
    if (ti == s->cur) s->cpu.r[r] = v;
    else s->threads[ti].ctx.r[r] = v;
}

int kernel_pick(n3ds *s) {
    int best = -1;
    for (int i = 0; i < N3DS_MAX_THREADS; i++) {
        n3ds_thread *t = &s->threads[i];
        if (t->state != TH_READY) continue;
        if (best < 0 || t->prio < s->threads[best].prio ||
            (t->prio == s->threads[best].prio && t->seq < s->threads[best].seq))
            best = i;
    }
    return best;
}

int kernel_alive(n3ds *s) {
    for (int i = 0; i < N3DS_MAX_THREADS; i++) {
        u8 st = s->threads[i].state;
        if (st != TH_FREE && st != TH_DEAD) return 1;
    }
    return 0;
}

static void make_ready(n3ds *s, int ti) {
    n3ds_thread *t = &s->threads[ti];
    t->state = TH_READY;
    t->seq = ++s->seq;
    t->wake = NEVER;
}

/* Drops what a thread waited on (the references its wait held) */
static void end_wait(n3ds *s, n3ds_thread *t) {
    for (int i = 0; i < t->nwait; i++) kernel_obj_put(s, t->wait[i]);
    t->nwait = 0;
    if (t->arb_obj) {
        kernel_obj_put(s, t->arb_obj);
        t->arb_obj = 0;
    }
}

static int new_thread(n3ds *s, s32 prio, u32 entry, u32 arg, u32 sp, s8 core) {
    int ti = -1;
    for (int i = 0; i < N3DS_MAX_THREADS; i++)
        if (s->threads[i].state == TH_FREE) { ti = i; break; }
    if (ti < 0) return -1;
    int obj = kernel_new_obj(s, KO_THREAD);
    if (obj < 0) return -1;
    s->objs[obj].u.th.index = (u16)ti;
    n3ds_thread *t = &s->threads[ti];
    memset(t, 0, sizeof *t);
    t->prio = prio;
    t->core = core;
    t->obj = (u16)obj;   /* the thread's own reference, dropped when it exits */
    t->id = s->next_thread_id++;
    t->tls = N3DS_TLS_VADDR + (u32)ti * N3DS_TLS_SIZE;
    memset(s->tls + (u32)ti * N3DS_TLS_SIZE, 0, N3DS_TLS_SIZE);
    t->ctx.r[0] = arg;
    t->ctx.r[13] = sp & ~7u;
    t->ctx.pc = entry & ~1u;
    t->ctx.cpsr = PSR_USR | (entry & 1 ? PSR_T : 0);
    t->ctx.fpscr = 0x03C00000u;   /* round to nearest, flush to zero, default NaN */
    t->ctx.fpexc = 0x40000000u;
    make_ready(s, ti);
    return ti;
}

static void exit_thread(n3ds *s, int ti) {
    n3ds_thread *t = &s->threads[ti];
    end_wait(s, t);
    t->state = TH_DEAD;
    /* its mutexes are free again */
    for (int i = 1; i < N3DS_MAX_OBJS; i++) {
        n3ds_obj *o = &s->objs[i];
        if (o->type == KO_MUTEX && o->u.mtx.owner == ti) {
            o->u.mtx.owner = -1;
            o->u.mtx.count = 0;
        }
    }
    kernel_wake_waiters(s);   /* threads waiting for it to end */
    kernel_obj_put(s, t->obj);
}

/* ───────────── waiting ───────────── */

static int is_signaled(n3ds *s, int obj, int ti) {
    n3ds_obj *o = &s->objs[obj];
    switch (o->type) {
    case KO_EVENT: return o->u.ev.signaled;
    case KO_TIMER: return o->u.tm.signaled;
    case KO_MUTEX: return o->u.mtx.owner < 0 || o->u.mtx.owner == ti;
    case KO_SEMAPHORE: return o->u.sem.count > 0;
    case KO_THREAD: return s->threads[o->u.th.index].state == TH_DEAD;
    case KO_PROCESS: return 0;
    }
    return 0;
}

static void acquire(n3ds *s, int obj, int ti) {
    n3ds_obj *o = &s->objs[obj];
    switch (o->type) {
    case KO_EVENT:
        if (o->u.ev.reset == RESET_ONESHOT) o->u.ev.signaled = 0;
        break;
    case KO_TIMER:
        if (o->u.tm.reset == RESET_ONESHOT) o->u.tm.signaled = 0;
        break;
    case KO_MUTEX:
        o->u.mtx.owner = (s16)ti;
        o->u.mtx.count++;
        break;
    case KO_SEMAPHORE:
        o->u.sem.count--;
        break;
    }
}

/* Can a waiting thread go? Returns the index it gets (wait any), 0 (wait all), or -1 */
static int satisfied(n3ds *s, int ti) {
    n3ds_thread *t = &s->threads[ti];
    if (t->wait_all) {
        for (int i = 0; i < t->nwait; i++)
            if (!is_signaled(s, t->wait[i], ti)) return -1;
        return 0;
    }
    for (int i = 0; i < t->nwait; i++)
        if (is_signaled(s, t->wait[i], ti)) return i;
    return -1;
}

void kernel_wake_waiters(n3ds *s) {
    for (;;) {
        int best = -1, best_idx = -1;
        for (int i = 0; i < N3DS_MAX_THREADS; i++) {
            n3ds_thread *t = &s->threads[i];
            if (t->state != TH_WAIT_SYNC) continue;
            if (best >= 0 && (t->prio > s->threads[best].prio ||
                              (t->prio == s->threads[best].prio && t->seq > s->threads[best].seq)))
                continue;
            int idx = satisfied(s, i);
            if (idx < 0) continue;
            best = i;
            best_idx = idx;
        }
        if (best < 0) return;
        n3ds_thread *t = &s->threads[best];
        if (t->wait_all) {
            for (int i = 0; i < t->nwait; i++) acquire(s, t->wait[i], best);
        } else {
            acquire(s, t->wait[best_idx], best);
        }
        set_reg(s, best, 0, R_OK);
        if (t->wait_n) set_reg(s, best, 1, (u32)best_idx);
        end_wait(s, t);
        make_ready(s, best);
    }
}

void kernel_signal_event(n3ds *s, int obj) {
    n3ds_obj *o = &s->objs[obj];
    o->u.ev.signaled = 1;
    kernel_wake_waiters(s);
    if (o->u.ev.reset == RESET_PULSE) o->u.ev.signaled = 0;
}

static u64 deadline(n3ds *s, s64 ns) {
    if (ns < 0) return NEVER;
    return n3ds_now(s) + n3ds_ns_to_ticks(ns);
}

/* ───────────── time ───────────── */

u64 n3ds_ns_to_ticks(s64 ns) {
    if (ns <= 0) return 0;
    u64 n = (u64)ns;
    return n / 1000000000ull * N3DS_TICK_HZ + n % 1000000000ull * N3DS_TICK_HZ / 1000000000ull;
}

void kernel_run_due(n3ds *s, u64 now) {
    /* timers first, so a wait that times out on the same tick sees them */
    for (int i = 0; i < s->timer_count; i++) {
        n3ds_obj *o = &s->objs[s->timers[i]];
        if (!o->u.tm.active || o->u.tm.next > now) continue;
        if (o->u.tm.interval) {
            u64 late = now - o->u.tm.next;
            o->u.tm.next += (late / o->u.tm.interval + 1) * o->u.tm.interval;
        } else {
            o->u.tm.active = 0;
        }
        o->u.tm.signaled = 1;
        kernel_wake_waiters(s);
        if (o->u.tm.reset == RESET_PULSE) o->u.tm.signaled = 0;
    }
    for (int i = 0; i < N3DS_MAX_THREADS; i++) {
        n3ds_thread *t = &s->threads[i];
        if (t->wake > now) continue;
        if (t->state == TH_SLEEP) {
            make_ready(s, i);
        } else if (t->state == TH_WAIT_SYNC || t->state == TH_WAIT_ARB) {
            set_reg(s, i, 0, R_TIMEOUT);
            end_wait(s, t);
            make_ready(s, i);
        }
    }
    gsp_run_due(s, now);
    dsp_run_due(s, now);
}

u64 kernel_next_event(n3ds *s) {
    u64 next = gsp_next_event(s);
    u64 audio = dsp_next_event(s);
    if (audio < next) next = audio;
    for (int i = 0; i < s->timer_count; i++) {
        n3ds_obj *o = &s->objs[s->timers[i]];
        if (o->u.tm.active && o->u.tm.next < next) next = o->u.tm.next;
    }
    for (int i = 0; i < N3DS_MAX_THREADS; i++) {
        n3ds_thread *t = &s->threads[i];
        if ((t->state == TH_SLEEP || t->state == TH_WAIT_SYNC || t->state == TH_WAIT_ARB) &&
            t->wake < next)
            next = t->wake;
    }
    return next;
}

/* ───────────── system calls ───────────── */

static u32 rd32(n3ds *s, u32 a) { return arm11_read32(&s->cpu, a); }
static void wr32(n3ds *s, u32 a, u32 v) { arm11_write32(&s->cpu, a, v); }

static int read_cstr(n3ds *s, u32 a, char *out, int max) {
    for (int i = 0; i < max; i++) {
        out[i] = (char)arm11_read8(&s->cpu, a + (u32)i);
        if (!out[i]) return i;
    }
    out[max - 1] = 0;
    return max - 1;
}

/* The calling thread starts waiting on objs (references taken here) */
static u32 wait_on(n3ds *s, const int *objs, int n, int all, int report_index, s64 ns) {
    int ti = s->cur;
    n3ds_thread *t = &s->threads[ti];
    /* already satisfied? */
    if (all) {
        int ok = 1;
        for (int i = 0; i < n; i++) ok &= is_signaled(s, objs[i], ti);
        if (ok) {
            for (int i = 0; i < n; i++) acquire(s, objs[i], ti);
            if (report_index) s->cpu.r[1] = 0;
            return R_OK;
        }
    } else {
        for (int i = 0; i < n; i++)
            if (is_signaled(s, objs[i], ti)) {
                acquire(s, objs[i], ti);
                if (report_index) s->cpu.r[1] = (u32)i;
                return R_OK;
            }
    }
    if (ns == 0) return R_TIMEOUT;
    for (int i = 0; i < n; i++) {
        t->wait[i] = (u16)objs[i];
        s->objs[objs[i]].refs++;
    }
    t->nwait = (u16)n;
    t->wait_all = (u8)all;
    t->wait_n = (u8)report_index;
    t->wake = deadline(s, ns);
    t->state = TH_WAIT_SYNC;
    return R_TIMEOUT;   /* what r0 says if nothing changes it */
}

static void sleep_thread(n3ds *s, s64 ns) {
    n3ds_thread *t = &s->threads[s->cur];
    if (ns <= 0) {
        t->seq = ++s->seq;   /* yield: behind the others of its priority */
        return;
    }
    t->state = TH_SLEEP;
    t->wake = deadline(s, ns);
}

static u32 arbitrate(n3ds *s, u32 h, u32 addr, u32 type, s32 value, s64 ns) {
    n3ds_obj *ao = kernel_obj(s, h, KO_ARBITER);
    if (!ao) return R_INVALID_HANDLE;
    int aobj = (int)(ao - s->objs);
    if (type == 0) {   /* signal: wake value threads (all if negative), by priority */
        int woken = 0;
        while (value < 0 || woken < value) {
            int best = -1;
            for (int i = 0; i < N3DS_MAX_THREADS; i++) {
                n3ds_thread *t = &s->threads[i];
                if (t->state != TH_WAIT_ARB || t->arb_addr != addr || t->arb_obj != aobj)
                    continue;
                if (best < 0 || t->prio < s->threads[best].prio ||
                    (t->prio == s->threads[best].prio && t->seq < s->threads[best].seq))
                    best = i;
            }
            if (best < 0) break;
            set_reg(s, best, 0, R_OK);
            end_wait(s, &s->threads[best]);
            make_ready(s, best);
            woken++;
        }
        return R_OK;
    }
    if (type > 4) return R_INVALID_ENUM;
    if (!mem_host(s, addr, 4)) return R_INVALID_ADDRESS;
    s32 v = (s32)rd32(s, addr);
    if (v >= value) return R_OK;
    if (type == 2 || type == 4) wr32(s, addr, (u32)(v - 1));
    n3ds_thread *t = &s->threads[s->cur];
    t->state = TH_WAIT_ARB;
    t->arb_addr = addr;
    t->arb_obj = (u16)aobj;
    ao->refs++;
    t->wake = type >= 3 ? deadline(s, ns) : NEVER;
    return type >= 3 ? R_TIMEOUT : R_OK;
}

/* Resource limits: priority, commit, threads, events, mutexes, semaphores, timers,
 * shared memory, arbiters, CPU time */
static s64 limit_value(n3ds *s, u32 name) {
    static const s64 lim[10] = {0x18, 0, 32, 32, 32, 8, 8, 16, 2, 0};
    if (name == 1) return (s64)s->app_pages * 4096;
    return name < 10 ? lim[name] : 0;
}

static s64 current_value(n3ds *s, u32 name) {
    static const u8 type_of[10] = {0, 0, KO_THREAD, KO_EVENT, KO_MUTEX, KO_SEMAPHORE,
                                   KO_TIMER, KO_SHMEM, KO_ARBITER, 0};
    if (name == 1) return s->app_used;
    if (name >= 10 || !type_of[name]) return 0;
    s64 n = 0;
    for (int i = 1; i < N3DS_MAX_OBJS; i++) n += s->objs[i].type == type_of[name];
    return n;
}

static const char *svc_name(u32 n) {
    static const char *names[0x80] = {
        [0x01] = "ControlMemory", [0x02] = "QueryMemory", [0x03] = "ExitProcess",
        [0x08] = "CreateThread", [0x09] = "ExitThread", [0x0A] = "SleepThread",
        [0x0B] = "GetThreadPriority", [0x0C] = "SetThreadPriority", [0x13] = "CreateMutex",
        [0x14] = "ReleaseMutex", [0x15] = "CreateSemaphore", [0x16] = "ReleaseSemaphore",
        [0x17] = "CreateEvent", [0x18] = "SignalEvent", [0x19] = "ClearEvent",
        [0x1A] = "CreateTimer", [0x1B] = "SetTimer", [0x1C] = "CancelTimer",
        [0x1D] = "ClearTimer", [0x1E] = "CreateMemoryBlock", [0x1F] = "MapMemoryBlock",
        [0x20] = "UnmapMemoryBlock", [0x21] = "CreateAddressArbiter",
        [0x22] = "ArbitrateAddress", [0x23] = "CloseHandle", [0x24] = "WaitSynchronization1",
        [0x25] = "WaitSynchronizationN", [0x27] = "DuplicateHandle", [0x28] = "GetSystemTick",
        [0x29] = "GetHandleInfo", [0x2A] = "GetSystemInfo", [0x2B] = "GetProcessInfo",
        [0x2C] = "GetThreadInfo", [0x2D] = "ConnectToPort", [0x32] = "SendSyncRequest",
        [0x35] = "GetProcessId", [0x37] = "GetThreadId", [0x38] = "GetResourceLimit",
        [0x39] = "GetResourceLimitLimitValues", [0x3A] = "GetResourceLimitCurrentValues",
        [0x3C] = "Break", [0x3D] = "OutputDebugString", [0x52] = "InvalidateProcessDataCache",
        [0x53] = "StoreProcessDataCache", [0x54] = "FlushProcessDataCache",
        [0x65] = "GetProcessList",
    };
    return n < 0x80 && names[n] ? names[n] : "?";
}

/* Maps a shared memory block into the application */
static u32 map_block(n3ds *s, n3ds_obj *o, u32 addr, u32 perm) {
    u32 size = (o->u.shm.size + 0xFFF) & ~0xFFFu;
    if (!o->u.shm.paddr) {
        /* a block the application made from its own memory: it already sees it */
        o->u.shm.mapped_at = o->u.shm.app_va;
        return R_OK;
    }
    if (o->u.shm.mapped_at) return R_INVALID_COMBINATION;
    if (addr & 0xFFF) return R_MISALIGNED_ADDRESS;
    if (!addr) addr = o->u.shm.fixed_va;
    if (!addr) {   /* find room in the shared memory area */
        addr = kernel_free_area(s, N3DS_SHMEM_VADDR, N3DS_SHMEM_END, size);
        if (!addr) return R_OUT_OF_MEMORY;
    }
    for (u32 k = 0; k < size; k += 0x1000)
        if (s->page_state[(addr + k) >> 12] != MS_FREE) return R_INVALID_ADDRESS;
    u8 *host = mem_phys(s, o->u.shm.paddr, size);
    if (!host) return R_INVALID_ADDRESS;
    if (perm == MP_DONTCARE || !(perm & MP_RW)) perm = o->u.shm.other_perm;
    mem_map(s, addr, host, size, MS_SHARED, (u8)(perm & MP_RW));
    o->u.shm.mapped_at = addr;
    return R_OK;
}

void kernel_svc(void *user, arm11 *cpu, u32 imm) {
    n3ds *s = user;
    u32 *r = cpu->r;
    u32 n = imm & 0xFF;
    int me = s->cur;
    if (s->trace)
        n3ds_log(s, "svc %02x %s (%08x %08x %08x %08x) pc %08x lr %08x thread %u", n, svc_name(n), r[0],
                 r[1], r[2], r[3], cpu->pc, r[14], s->threads[me].id);

    switch (n) {
    case 0x01: {   /* ControlMemory */
        u32 out;
        r[0] = mem_control(s, r[0], r[1], r[2], r[3], r[4], &out);
        r[1] = out;
        break;
    }
    case 0x02: {   /* QueryMemory */
        u32 q[5];
        mem_query(s, r[2], q);
        r[0] = R_OK;
        r[1] = q[0]; r[2] = q[1]; r[3] = q[2]; r[4] = q[3]; r[5] = q[4];
        break;
    }
    case 0x03:   /* ExitProcess */
        n3ds_halt(s, "the game exited");
        break;
    case 0x08: {   /* CreateThread */
        s32 prio = (s32)r[0];
        if (prio < 0 || prio > 0x3F) { r[0] = R_OUT_OF_RANGE; break; }
        int ti = new_thread(s, prio, r[1], r[2], r[3], (s8)r[4]);
        if (ti < 0) { r[0] = R_OUT_OF_HANDLES; break; }
        u32 h = kernel_new_handle(s, s->threads[ti].obj);
        if (!h) { r[0] = R_OUT_OF_HANDLES; break; }   /* it runs, just without a handle */
        s->objs[s->threads[ti].obj].refs++;
        r[0] = R_OK;
        r[1] = h;
        break;
    }
    case 0x09:   /* ExitThread */
        exit_thread(s, me);
        if (!kernel_alive(s)) n3ds_halt(s, "every thread ended");
        break;
    case 0x0A:   /* SleepThread */
        sleep_thread(s, (s64)((u64)r[1] << 32 | r[0]));
        break;
    case 0x0B: {   /* GetThreadPriority */
        n3ds_obj *o = kernel_obj(s, r[1], KO_THREAD);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        r[0] = R_OK;
        r[1] = (u32)s->threads[o->u.th.index].prio;
        break;
    }
    case 0x0C: {   /* SetThreadPriority */
        n3ds_obj *o = kernel_obj(s, r[0], KO_THREAD);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        if (r[1] > 0x3F) { r[0] = R_OUT_OF_RANGE; break; }
        s->threads[o->u.th.index].prio = (s32)r[1];
        r[0] = R_OK;
        break;
    }
    case 0x13: {   /* CreateMutex */
        int obj;
        u32 h = new_obj_handle(s, KO_MUTEX, &obj);
        if (!h) { r[0] = R_OUT_OF_HANDLES; break; }
        s->objs[obj].u.mtx.owner = r[1] ? (s16)me : -1;
        s->objs[obj].u.mtx.count = r[1] ? 1 : 0;
        r[0] = R_OK;
        r[1] = h;
        break;
    }
    case 0x14: {   /* ReleaseMutex */
        n3ds_obj *o = kernel_obj(s, r[0], KO_MUTEX);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        if (o->u.mtx.owner != me) { r[0] = R_NOT_OWNER; break; }
        r[0] = R_OK;
        if (--o->u.mtx.count == 0) {
            o->u.mtx.owner = -1;
            kernel_wake_waiters(s);
        }
        break;
    }
    case 0x15: {   /* CreateSemaphore */
        s32 init = (s32)r[1], max = (s32)r[2];
        if (init < 0 || max < 1 || init > max) { r[0] = R_OUT_OF_RANGE; break; }
        int obj;
        u32 h = new_obj_handle(s, KO_SEMAPHORE, &obj);
        if (!h) { r[0] = R_OUT_OF_HANDLES; break; }
        s->objs[obj].u.sem.count = init;
        s->objs[obj].u.sem.max = max;
        r[0] = R_OK;
        r[1] = h;
        break;
    }
    case 0x16: {   /* ReleaseSemaphore */
        n3ds_obj *o = kernel_obj(s, r[1], KO_SEMAPHORE);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        s32 add = (s32)r[2];
        if (add < 0 || (s64)o->u.sem.count + add > o->u.sem.max) { r[0] = R_OUT_OF_RANGE; break; }
        r[1] = (u32)o->u.sem.count;
        o->u.sem.count += add;
        r[0] = R_OK;
        kernel_wake_waiters(s);
        break;
    }
    case 0x17:     /* CreateEvent */
    case 0x1A: {   /* CreateTimer */
        if (r[1] > RESET_PULSE) { r[0] = R_INVALID_ENUM; break; }
        int obj;
        u32 h = new_obj_handle(s, n == 0x17 ? KO_EVENT : KO_TIMER, &obj);
        if (!h) { r[0] = R_OUT_OF_HANDLES; break; }
        if (n == 0x17) {
            s->objs[obj].u.ev.reset = (u8)r[1];
        } else {
            if (s->timer_count >= 64) {
                close_handle(s, h);
                r[0] = R_OUT_OF_HANDLES;
                break;
            }
            s->objs[obj].u.tm.reset = (u8)r[1];
            s->timers[s->timer_count++] = (u16)obj;
        }
        r[0] = R_OK;
        r[1] = h;
        break;
    }
    case 0x18: {   /* SignalEvent */
        n3ds_obj *o = kernel_obj(s, r[0], KO_EVENT);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        r[0] = R_OK;
        kernel_signal_event(s, (int)(o - s->objs));
        break;
    }
    case 0x19: {   /* ClearEvent */
        n3ds_obj *o = kernel_obj(s, r[0], KO_EVENT);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        o->u.ev.signaled = 0;
        r[0] = R_OK;
        break;
    }
    case 0x1B: {   /* SetTimer: r2:r3 first, r1 (low) r4 (high) interval, in ns */
        n3ds_obj *o = kernel_obj(s, r[0], KO_TIMER);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        s64 first = (s64)((u64)r[3] << 32 | r[2]), every = (s64)((u64)r[4] << 32 | r[1]);
        if (first < 0 || every < 0) { r[0] = R_OUT_OF_RANGE; break; }
        o->u.tm.active = 1;
        o->u.tm.next = n3ds_now(s) + n3ds_ns_to_ticks(first);
        o->u.tm.interval = n3ds_ns_to_ticks(every);
        r[0] = R_OK;
        break;
    }
    case 0x1C:     /* CancelTimer */
    case 0x1D: {   /* ClearTimer */
        n3ds_obj *o = kernel_obj(s, r[0], KO_TIMER);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        if (n == 0x1C) o->u.tm.active = 0;
        else o->u.tm.signaled = 0;
        r[0] = R_OK;
        break;
    }
    case 0x1E: {   /* CreateMemoryBlock: r1 address (0 = system memory), r2 size */
        u32 addr = r[1], size = r[2];
        if ((addr | size) & 0xFFF || !size) { r[0] = R_MISALIGNED_SIZE; break; }
        u32 pa = 0;
        if (!addr) {
            pa = mem_sys_alloc(s, size);
            if (!pa) { r[0] = R_OUT_OF_MEMORY; break; }
        } else if (!mem_host(s, addr, 1)) {
            r[0] = R_INVALID_ADDRESS;
            break;
        }
        int obj;
        u32 h = new_obj_handle(s, KO_SHMEM, &obj);
        if (!h) { r[0] = R_OUT_OF_HANDLES; break; }
        n3ds_obj *o = &s->objs[obj];
        o->u.shm.paddr = pa;
        o->u.shm.app_va = addr;
        o->u.shm.size = size;
        o->u.shm.my_perm = r[3];
        o->u.shm.other_perm = r[0];
        r[0] = R_OK;
        r[1] = h;
        break;
    }
    case 0x1F: {   /* MapMemoryBlock */
        n3ds_obj *o = kernel_obj(s, r[0], KO_SHMEM);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        r[0] = map_block(s, o, r[1], r[2]);
        break;
    }
    case 0x20: {   /* UnmapMemoryBlock */
        n3ds_obj *o = kernel_obj(s, r[0], KO_SHMEM);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        if (o->u.shm.mapped_at != r[1]) { r[0] = R_INVALID_ADDRESS; break; }
        if (o->u.shm.paddr) mem_unmap(s, r[1], (o->u.shm.size + 0xFFF) & ~0xFFFu);
        o->u.shm.mapped_at = 0;
        r[0] = R_OK;
        break;
    }
    case 0x21: {   /* CreateAddressArbiter */
        u32 h = new_obj_handle(s, KO_ARBITER, NULL);
        if (!h) { r[0] = R_OUT_OF_HANDLES; break; }
        r[0] = R_OK;
        r[1] = h;
        break;
    }
    case 0x22:     /* ArbitrateAddress */
        r[0] = arbitrate(s, r[0], r[1], r[2], (s32)r[3], (s64)((u64)r[5] << 32 | r[4]));
        break;
    case 0x23:     /* CloseHandle */
        r[0] = close_handle(s, r[0]) ? R_INVALID_HANDLE : R_OK;
        break;
    case 0x24: {   /* WaitSynchronization1 */
        int obj = handle_obj(s, r[0]);
        if (obj < 0) { r[0] = R_INVALID_HANDLE; break; }
        r[0] = wait_on(s, &obj, 1, 0, 0, (s64)((u64)r[3] << 32 | r[2]));
        break;
    }
    case 0x25: {   /* WaitSynchronizationN */
        s64 ns = (s64)((u64)r[4] << 32 | r[0]);
        u32 cnt = r[2];
        if (cnt > N3DS_MAX_WAIT) { r[0] = R_OUT_OF_RANGE; break; }
        int objs[N3DS_MAX_WAIT];
        int bad = 0;
        for (u32 i = 0; i < cnt; i++) {
            objs[i] = handle_obj(s, rd32(s, r[1] + i * 4));
            if (objs[i] < 0) bad = 1;
        }
        if (bad) { r[0] = R_INVALID_HANDLE; break; }
        if (!cnt) {   /* nothing to wait for: it just sleeps */
            r[0] = R_TIMEOUT;
            if (ns) sleep_thread(s, ns);
            break;
        }
        r[0] = wait_on(s, objs, (int)cnt, r[3] != 0, 1, ns);
        break;
    }
    case 0x27: {   /* DuplicateHandle */
        int obj = handle_obj(s, r[1]);
        if (obj < 0) { r[0] = R_INVALID_HANDLE; break; }
        u32 h = kernel_new_handle(s, obj);
        if (!h) { r[0] = R_OUT_OF_HANDLES; break; }
        s->objs[obj].refs++;
        r[0] = R_OK;
        r[1] = h;
        break;
    }
    case 0x28: {   /* GetSystemTick */
        u64 t = n3ds_now(s);
        r[0] = (u32)t;
        r[1] = (u32)(t >> 32);
        break;
    }
    case 0x29:     /* GetHandleInfo */
        if (handle_obj(s, r[1]) < 0) { r[0] = R_INVALID_HANDLE; break; }
        r[0] = R_OK;
        r[1] = r[2] = 0;
        break;
    case 0x2B: {   /* GetProcessInfo */
        if (handle_obj(s, r[1]) != s->process_obj) { r[0] = R_INVALID_HANDLE; break; }
        s64 v = 0;
        switch (r[2]) {
        case 0: case 2: v = s->app_used; break;
        case 20: v = (s64)N3DS_FCRAM_PADDR - s->linear_base; break;
        default: v = 0; n3ds_log(s, "GetProcessInfo type %u", r[2]); break;
        }
        r[0] = R_OK;
        r[1] = (u32)v;
        r[2] = (u32)((u64)v >> 32);
        break;
    }
    case 0x2D: {   /* ConnectToPort */
        char name[12];
        read_cstr(s, r[1], name, sizeof name);
        u32 h = 0;
        r[0] = ipc_connect_port(s, name, &h);
        r[1] = h;
        break;
    }
    case 0x32: {   /* SendSyncRequest */
        n3ds_obj *o = kernel_obj(s, r[0], KO_SESSION);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        s->ipc_busy_ns = 0;
        r[0] = ipc_request(s, o);
        if (s->ipc_busy_ns > 0) sleep_thread(s, s->ipc_busy_ns);
        s->ipc_busy_ns = 0;
        break;
    }
    case 0x35:     /* GetProcessId */
        if (handle_obj(s, r[1]) != s->process_obj) { r[0] = R_INVALID_HANDLE; break; }
        r[0] = R_OK;
        r[1] = 0x28;
        break;
    case 0x37: {   /* GetThreadId */
        n3ds_obj *o = kernel_obj(s, r[1], KO_THREAD);
        if (!o) { r[0] = R_INVALID_HANDLE; break; }
        r[0] = R_OK;
        r[1] = s->threads[o->u.th.index].id;
        break;
    }
    case 0x38: {   /* GetResourceLimit */
        if (handle_obj(s, r[1]) != s->process_obj) { r[0] = R_INVALID_HANDLE; break; }
        u32 h = kernel_new_handle(s, s->reslimit_obj);
        if (!h) { r[0] = R_OUT_OF_HANDLES; break; }
        s->objs[s->reslimit_obj].refs++;
        r[0] = R_OK;
        r[1] = h;
        break;
    }
    case 0x39:     /* GetResourceLimitLimitValues */
    case 0x3A: {   /* GetResourceLimitCurrentValues */
        if (!kernel_obj(s, r[1], KO_RESLIMIT)) { r[0] = R_INVALID_HANDLE; break; }
        u32 out = r[0], names = r[2];
        for (u32 i = 0; i < r[3] && i < 32; i++) {
            u32 nm = rd32(s, names + i * 4);
            s64 v = n == 0x39 ? limit_value(s, nm) : current_value(s, nm);
            wr32(s, out + i * 8, (u32)v);
            wr32(s, out + i * 8 + 4, (u32)((u64)v >> 32));
        }
        r[0] = R_OK;
        break;
    }
    case 0x3C:     /* Break */
        n3ds_halt(s, "the game stopped itself (Break %u) at %08x", r[0], cpu->r[14]);
        break;
    case 0x3D: {   /* OutputDebugString */
        char buf[256];
        u32 len = r[1] < sizeof buf - 1 ? r[1] : sizeof buf - 1;
        for (u32 i = 0; i < len; i++) buf[i] = (char)arm11_read8(cpu, r[0] + i);
        buf[len] = 0;
        n3ds_log(s, "game: %s", buf);
        r[0] = R_OK;
        break;
    }
    case 0x52: case 0x53: case 0x54:   /* cache maintenance: nothing to do */
        r[0] = R_OK;
        break;
    case 0x65:     /* GetProcessList: not for applications */
        n3ds_log(s, "svc 65 GetProcessList refused");
        r[0] = R_NOT_IMPLEMENTED;
        break;
    default:
        n3ds_halt(s, "system call %02x (%s) isn't supported yet, at %08x", n, svc_name(n),
                  cpu->pc - ((cpu->cpsr & PSR_T) ? 2 : 4));
        break;
    }

    /* switch threads if the caller waits or someone more urgent became ready */
    if (s->halted || kernel_pick(s) != s->cur) cpu->stop = 1;
}

/* Sets up the process and its main thread (from the ExHeader) */
int kernel_init(n3ds *s) {
    s->cur = -1;
    s->next_thread_id = 1;
    s->process_obj = (u16)kernel_new_obj(s, KO_PROCESS);
    s->reslimit_obj = (u16)kernel_new_obj(s, KO_RESLIMIT);
    u32 prio = s->title.priority;
    if (prio < 0x18 || prio > 0x3F) prio = 0x30;
    int ti = new_thread(s, (s32)prio, s->title.text.addr, 0, N3DS_HEAP_END,
                        (s8)s->title.ideal_cpu);
    if (ti < 0) return -1;
    return 0;
}
