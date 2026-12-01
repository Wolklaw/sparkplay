/* Spark Play 3DS core: memory.
 *
 * Physical memory is host buffers (FCRAM, VRAM, DSP RAM); the application's address space
 * is the CPU's page table pointing into them. FCRAM is split like the real console's:
 * the application's region first (its size set by the game's memory mode), then the
 * system's (where our services allocate shared memory). In the application region, the
 * linear heap is taken from the bottom so its pages are contiguous, and everything else
 * (code, stack, heap) from the top. */
#include "n3ds.h"
#include <stdlib.h>
#include <string.h>

#define PAGE 4096u
#define FCRAM_PAGES (N3DS_FCRAM_SIZE / PAGE)

/* The application's FCRAM region: 64 MB unless the game asks for a bigger memory mode */
static u32 app_mem_size(const n3ds_title *t) {
    if (t->new3ds_mode == 1) return 0x07C00000u;   /* 124 MB */
    if (t->new3ds_mode == 2) return 0x0B200000u;   /* 178 MB */
    switch (t->system_mode) {
    case 2: return 0x06000000u;
    case 3: return 0x05000000u;
    case 4: return 0x04800000u;
    case 5: return 0x02000000u;
    default: return 0x04000000u;
    }
}

static inline void w32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static inline void w64(u8 *p, u64 v) { memcpy(p, &v, 8); }

/* ───────────── page guards (see n3ds.h) ─────────────
 *
 * Physical pages are numbered FCRAM first, then VRAM. A page is guarded where the CPU
 * sees it at its canonical address: the linear heap (linear_base + page) for FCRAM, the
 * VRAM window for VRAM, and only while no other virtual page maps it. There rpt/wpt get a
 * hole, so the CPU's access falls through to hook_read/hook_write and mem_cpu_fault. */
#define GUARD_PAGES (FCRAM_PAGES + N3DS_VRAM_SIZE / PAGE)

static s32 phys_index(n3ds *s, const u8 *h) {
    if (h >= s->fcram && h < s->fcram + N3DS_FCRAM_SIZE) return (s32)((h - s->fcram) / PAGE);
    if (h >= s->vram && h < s->vram + N3DS_VRAM_SIZE)
        return (s32)(FCRAM_PAGES + (h - s->vram) / PAGE);
    return -1;
}

static u8 *phys_page(n3ds *s, u32 i) {
    return i < FCRAM_PAGES ? s->fcram + i * PAGE : s->vram + (i - FCRAM_PAGES) * PAGE;
}

/* The canonical virtual page of physical page i (0 if it has none) */
static u32 canon_vp(n3ds *s, u32 i) {
    if (i < FCRAM_PAGES) return i < s->app_pages ? (s->linear_base >> 12) + i : 0;
    return (N3DS_VRAM_VADDR >> 12) + (i - FCRAM_PAGES);
}

/* Whether the CPU reaches page i only through its canonical address */
static int canon_ok(n3ds *s, u32 i, u32 vp) {
    return vp && s->pt[vp] == phys_page(s, i) && s->phys_maps[i] == 1;
}

/* Recomputes what the CPU reads and writes through at a virtual page */
static void view_page(n3ds *s, u32 vp) {
    u8 *h = s->pt[vp], *r = h, *w = h;
    s32 i = h && s->guard_n ? phys_index(s, h) : -1;
    if (i >= 0 && s->guard[i] && canon_ok(s, (u32)i, vp) && canon_vp(s, (u32)i) == vp) {
        if (s->guard[i] & GUARD_W) r = NULL;
        w = NULL;
    }
    if (arm11_code_page(&s->cpu, vp)) w = NULL;   /* the JIT watches it for rewrites */
    s->rpt[vp] = r;
    s->wpt[vp] = w;
}

void mem_guard(n3ds *s, const u8 *lo, const u8 *hi, int bits, u32 mark) {
    if (hi <= lo) return;
    s32 a = phys_index(s, lo), b = phys_index(s, hi - 1);
    if (a < 0 || b < a || (a < (s32)FCRAM_PAGES) != (b < (s32)FCRAM_PAGES)) {
        s->guard_unsafe = 1;   /* not FCRAM or VRAM: nothing to put a hole in */
        s->guard_unsafe_mark = mark;
        return;
    }
    for (u32 i = (u32)a; i <= (u32)b; i++) {
        int had = s->guard[i];
        if ((had & bits) == bits && !(had & GUARD_LOST)) {   /* the common case: a later job */
            s->guard_mark[i] = mark;
            continue;
        }
        if (!had) s->guard_list[s->guard_n++] = i;
        s->guard[i] |= (u8)bits;
        s->guard_mark[i] = mark;
        u32 vp = canon_vp(s, i);
        if (canon_ok(s, i, vp)) {
            if (s->guard[i] != had) view_page(s, vp);
        } else {
            s->guard[i] |= GUARD_LOST;
            s->guard_unsafe = 1;
            s->guard_unsafe_mark = mark;
        }
    }
}

void mem_guard_release(n3ds *s) {
    if (!s->guard_n && !s->guard_unsafe) return;
    u32 done = pica_jobs_done(s), k = 0;
    for (u32 j = 0; j < s->guard_n; j++) {
        u32 i = s->guard_list[j];
        if ((s32)(done - s->guard_mark[i]) >= 0) {
            s->guard[i] = 0;
            u32 vp = canon_vp(s, i);
            if (vp) view_page(s, vp);
        } else {
            s->guard_list[k++] = i;
        }
    }
    s->guard_n = k;
    if (s->guard_unsafe && (s32)(done - s->guard_unsafe_mark) >= 0) s->guard_unsafe = 0;
}

void mem_guard_drain(n3ds *s) {
    if (!s->guard_n && !s->guard_unsafe) return;
    pica_sync(s);
    mem_guard_release(s);
}

/* Waits for the jobs using physical page i the way an access would clash with */
static inline void guard_wait(n3ds *s, s32 i, int write) {
    if (i >= 0 && s->guard[i] & (write ? GUARD_R | GUARD_W : GUARD_W)) {
        pica_sync_to(s, s->guard_mark[i]);
        mem_guard_release(s);
    }
}

/* Our own reads and writes of the game's memory (len >= 1, va + len within 4 GB) */
static void guard_check(n3ds *s, u32 va, u32 len, int write) {
    if (!s->guard_n) return;
    for (u32 p = va >> 12, last = (va + len - 1) >> 12; p <= last; p++) {
        u8 *h = s->pt[p];
        if (h) guard_wait(s, phys_index(s, h), write);
        if (!s->guard_n) return;
    }
}

u8 *mem_cpu_fault(n3ds *s, u32 va, int write) {
    u32 vp = va >> 12;
    u8 *h = s->pt[vp];
    if (!h) return NULL;
    guard_check(s, va, 1, write);
    view_page(s, vp);
    return h + (va & 0xFFF);
}

/* Physical pages a..b about to be reused by an allocation */
static void guard_phys(n3ds *s, u32 a, u32 n) {
    if (!s->guard_n && !s->guard_unsafe) return;
    for (u32 i = a; i < a + n; i++)
        if (s->guard[i]) {
            mem_guard_drain(s);
            return;
        }
    if (s->guard_unsafe) mem_guard_drain(s);
}

void mem_set_page(n3ds *s, u32 vp, u8 *host) {
    u8 *old = s->pt[vp];
    if (old != host) {
        s32 oi = old ? phys_index(s, old) : -1, ni = host ? phys_index(s, host) : -1;
        /* a guarded page that moves, or gains a second address, waits for the GPU first */
        if ((oi >= 0 && s->guard[oi]) || (ni >= 0 && s->guard[ni])) mem_guard_drain(s);
        if (oi >= 0) s->phys_maps[oi]--;
        if (ni >= 0) s->phys_maps[ni]++;
        s->pt[vp] = host;
    }
    view_page(s, vp);
}

void mem_map(n3ds *s, u32 va, u8 *host, u32 size, u8 state, u8 perm) {
    for (u32 i = 0; i < size / PAGE; i++) {
        u32 p = (va >> 12) + i;
        mem_set_page(s, p, host ? host + i * PAGE : NULL);
        s->page_state[p] = state;
        s->page_perm[p] = perm;
    }
}

void mem_unmap(n3ds *s, u32 va, u32 size) { mem_map(s, va, NULL, size, MS_FREE, 0); }

/* Host memory behind va..va+len when it's one run, without looking at the guards */
static u8 *host_run(n3ds *s, u32 va, u32 len) {
    if ((u64)va + len > 0x100000000ull) return NULL;
    u32 p = va >> 12, last = (va + len - 1) >> 12;
    u8 *base = s->pt[p];
    if (!base) return NULL;
    for (u32 q = p + 1; q <= last; q++)
        if (s->pt[q] != base + (q - p) * PAGE) return NULL;
    return base + (va & 0xFFF);
}

u8 *mem_host(n3ds *s, u32 va, u32 len) {
    if (!len) len = 1;
    u8 *h = host_run(s, va, len);
    if (h) guard_check(s, va, len, 1);
    return h;
}

const u8 *mem_host_ro(n3ds *s, u32 va, u32 len) {
    if (!len) len = 1;
    u8 *h = host_run(s, va, len);
    if (h) guard_check(s, va, len, 0);
    return h;
}

u8 *mem_host_gpu(n3ds *s, u32 va, u32 len) { return host_run(s, va, len ? len : 1); }

u32 mem_copy_out(n3ds *s, u32 va, const void *src, u32 len) {
    const u8 *p = src;
    u32 done = 0;
    while (done < len) {
        u32 chunk = PAGE - ((va + done) & (PAGE - 1));
        if (chunk > len - done) chunk = len - done;
        u8 *h = mem_host(s, va + done, chunk);
        if (!h) break;
        memcpy(h, p + done, chunk);
        done += chunk;
    }
    return done;
}

u32 mem_copy_in(n3ds *s, void *dst, u32 va, u32 len) {
    u8 *p = dst;
    u32 done = 0;
    while (done < len) {
        u32 chunk = PAGE - ((va + done) & (PAGE - 1));
        if (chunk > len - done) chunk = len - done;
        const u8 *h = mem_host_ro(s, va + done, chunk);
        if (!h) break;
        memcpy(p + done, h, chunk);
        done += chunk;
    }
    return done;
}

u32 mem_move(n3ds *s, u32 dst, u32 src, u32 len) {
    u32 done = 0;
    while (done < len) {
        u32 a = PAGE - ((src + done) & (PAGE - 1)), b = PAGE - ((dst + done) & (PAGE - 1));
        u32 chunk = a < b ? a : b;
        if (chunk > len - done) chunk = len - done;
        const u8 *from = mem_host_ro(s, src + done, chunk);
        u8 *to = mem_host(s, dst + done, chunk);
        if (!from || !to) break;
        memmove(to, from, chunk);
        done += chunk;
    }
    return done;
}

u8 *mem_phys(n3ds *s, u32 pa, u32 len) {
    u64 end = (u64)pa + len;
    if (pa >= N3DS_FCRAM_PADDR && end <= (u64)N3DS_FCRAM_PADDR + N3DS_FCRAM_SIZE)
        return s->fcram + (pa - N3DS_FCRAM_PADDR);
    if (pa >= N3DS_VRAM_PADDR && end <= (u64)N3DS_VRAM_PADDR + N3DS_VRAM_SIZE)
        return s->vram + (pa - N3DS_VRAM_PADDR);
    if (pa >= N3DS_DSP_PADDR && end <= (u64)N3DS_DSP_PADDR + N3DS_DSP_SIZE)
        return s->dsp + (pa - N3DS_DSP_PADDR);
    return NULL;
}

const u8 *mem_phys_ro(n3ds *s, u32 pa, u32 len) {
    u8 *h = mem_phys(s, pa, len);
    if (h && s->guard_n) {
        s32 a = phys_index(s, h), b = phys_index(s, h + (len ? len - 1 : 0));
        if (a >= 0 && b >= a)
            for (s32 i = a; i <= b && s->guard_n; i++) guard_wait(s, i, 0);
    }
    return h;
}

/* FCRAM page backing a virtual page, or -1 */
static s32 fcram_page_of(n3ds *s, u32 vpage) {
    u8 *h = s->pt[vpage];
    if (!h || h < s->fcram || h >= s->fcram + N3DS_FCRAM_SIZE) return -1;
    return (s32)((h - s->fcram) / PAGE);
}

static u32 app_free_pages(n3ds *s) {
    u32 used = s->app_used / PAGE;
    return used < s->app_pages ? s->app_pages - used : 0;
}

/* One page from the top of the application region */
static s32 alloc_top(n3ds *s) {
    for (s32 i = (s32)s->app_pages - 1; i >= 0; i--)
        if (!s->fcram_used[i]) {
            guard_phys(s, (u32)i, 1);
            s->fcram_used[i] = 1;
            memset(s->fcram + (u32)i * PAGE, 0, PAGE);
            return i;
        }
    return -1;
}

/* n contiguous pages from the bottom of the application region (or exactly at first) */
static s32 alloc_contig(n3ds *s, u32 n, s32 first) {
    if (!n || n > s->app_pages) return -1;
    u32 lo = first >= 0 ? (u32)first : 0, hi = first >= 0 ? (u32)first : s->app_pages - n;
    for (u32 i = lo; i <= hi && i + n <= s->app_pages; i++) {
        u32 k = 0;
        while (k < n && !s->fcram_used[i + k]) k++;
        if (k == n) {
            guard_phys(s, i, n);
            memset(s->fcram_used + i, 1, n);
            memset(s->fcram + i * PAGE, 0, (size_t)n * PAGE);
            return (s32)i;
        }
        i += k;   /* skip past the used page */
    }
    return -1;
}

u32 mem_sys_alloc(n3ds *s, u32 size) {
    u32 n = (size + PAGE - 1) / PAGE;
    if (!n || s->sys_next + n > FCRAM_PAGES) return 0;
    u32 first = s->sys_next;
    guard_phys(s, first, n);
    memset(s->fcram_used + first, 1, n);
    memset(s->fcram + first * PAGE, 0, (size_t)n * PAGE);
    s->sys_next += n;
    return N3DS_FCRAM_PADDR + first * PAGE;
}

static int in_heap(u32 a, u32 size) {
    return a >= N3DS_HEAP_VADDR && size <= N3DS_HEAP_END - a;
}

static int in_linear(n3ds *s, u32 a, u32 size) {
    return a >= s->linear_base && size <= s->app_pages * PAGE &&
           a - s->linear_base <= s->app_pages * PAGE - size;
}

static int range_state(n3ds *s, u32 a, u32 size, int state) {
    for (u32 p = a >> 12; p < (a >> 12) + size / PAGE; p++)
        if (s->page_state[p] != state) return 0;
    return 1;
}

/* svcControlMemory */
u32 mem_control(n3ds *s, u32 op, u32 a0, u32 a1, u32 size, u32 perm, u32 *out) {
    u32 kind = op & 0xFF;
    int linear = (op & 0x10000) != 0;
    if ((a0 | a1) & 0xFFF) return R_MISALIGNED_ADDRESS;
    if (size & 0xFFF) return R_MISALIGNED_SIZE;
    u32 n = size / PAGE;
    perm &= MP_RW | MP_X;
    *out = 0;

    switch (kind) {
    case 3:   /* COMMIT */
        if (!n) return R_INVALID_COMBINATION;
        if (linear) {
            s32 first = -1;
            if (a0) {
                if (!in_linear(s, a0, size)) return R_INVALID_ADDRESS;
                first = (s32)((a0 - s->linear_base) / PAGE);
            }
            if (n > app_free_pages(s)) return R_OUT_OF_MEMORY;
            s32 at = alloc_contig(s, n, first);
            if (at < 0) return R_OUT_OF_MEMORY;
            u32 va = s->linear_base + (u32)at * PAGE;
            mem_map(s, va, s->fcram + (u32)at * PAGE, size, MS_CONTINUOUS, (u8)perm);
            s->app_used += size;
            *out = va;
            return R_OK;
        }
        if (!in_heap(a0, size)) return R_INVALID_ADDRESS;
        if (!range_state(s, a0, size, MS_FREE)) return R_INVALID_COMBINATION;
        if (n > app_free_pages(s)) return R_OUT_OF_MEMORY;
        for (u32 i = 0; i < n; i++) {
            s32 at = alloc_top(s);
            if (at < 0) return R_OUT_OF_MEMORY;   /* can't happen: counted above */
            mem_map(s, a0 + i * PAGE, s->fcram + (u32)at * PAGE, PAGE, MS_PRIVATE, (u8)perm);
        }
        s->app_used += size;
        *out = a0;
        return R_OK;

    case 1:   /* FREE */
        if (!in_heap(a0, size) && !in_linear(s, a0, size)) return R_INVALID_ADDRESS;
        for (u32 p = a0 >> 12; p < (a0 >> 12) + n; p++) {
            u8 st = s->page_state[p];
            if (st == MS_FREE) continue;
            if (st != MS_PRIVATE && st != MS_CONTINUOUS) return R_INVALID_COMBINATION;
        }
        for (u32 p = a0 >> 12; p < (a0 >> 12) + n; p++) {
            if (s->page_state[p] == MS_FREE) continue;
            s32 fp = fcram_page_of(s, p);
            if (fp >= 0) s->fcram_used[fp] = 0;
            s->app_used -= PAGE;
            mem_unmap(s, p << 12, PAGE);
        }
        *out = a0;
        return R_OK;

    case 4:   /* MAP: a0 becomes an alias of a1 */
        if (!n || !in_heap(a0, size)) return R_INVALID_ADDRESS;
        if (!range_state(s, a0, size, MS_FREE)) return R_INVALID_COMBINATION;
        for (u32 i = 0; i < n; i++) {
            u8 st = s->page_state[(a1 >> 12) + i];
            if (st != MS_PRIVATE && st != MS_CONTINUOUS) return R_INVALID_COMBINATION;
        }
        for (u32 i = 0; i < n; i++) {
            u32 sp = (a1 >> 12) + i, dp = (a0 >> 12) + i;
            mem_set_page(s, dp, s->pt[sp]);
            s->page_state[dp] = MS_ALIAS;
            s->page_perm[dp] = (u8)perm;
            s->page_state[sp] = MS_ALIASED;
        }
        *out = a0;
        return R_OK;

    case 5:   /* UNMAP the alias at a0 of a1 */
        if (!n || !range_state(s, a0, size, MS_ALIAS) || !range_state(s, a1, size, MS_ALIASED))
            return R_INVALID_COMBINATION;
        for (u32 i = 0; i < n; i++) {
            u32 sp = (a1 >> 12) + i;
            s->page_state[sp] = in_linear(s, sp << 12, PAGE) ? MS_CONTINUOUS : MS_PRIVATE;
        }
        mem_unmap(s, a0, size);
        *out = a0;
        return R_OK;

    case 6:   /* PROTECT */
        for (u32 p = a0 >> 12; p < (a0 >> 12) + n; p++) {
            if (s->page_state[p] == MS_FREE) return R_INVALID_ADDRESS;
        }
        for (u32 p = a0 >> 12; p < (a0 >> 12) + n; p++) s->page_perm[p] = (u8)perm;
        *out = a0;
        return R_OK;
    }
    return R_INVALID_COMBINATION;
}

/* svcQueryMemory: base, size, permission, state, page flags */
void mem_query(n3ds *s, u32 addr, u32 out[5]) {
    u32 p = addr >> 12;
    u8 st = s->page_state[p], pm = s->page_perm[p];
    u32 lo = p, hi = p;
    while (lo > 0 && s->page_state[lo - 1] == st && s->page_perm[lo - 1] == pm) lo--;
    while (hi + 1 < ARM_PAGES && s->page_state[hi + 1] == st && s->page_perm[hi + 1] == pm) hi++;
    out[0] = lo << 12;
    out[1] = (hi - lo + 1) << 12;
    out[2] = pm;
    out[3] = st;
    out[4] = 0;
}

/* Shared page clock: milliseconds since 1900-01-01, from the host clock at start plus the
 * console's own time since. Two 0x20-byte copies at 0x20 and 0x40; the counter at 0 says
 * which one is current. */
void mem_update_shared(n3ds *s) {
    const s64 unix_to_1900_ms = 2208988800ll * 1000;
    u64 now = n3ds_now(s);
    u64 ms = (u64)(s->local_ms_base + unix_to_1900_ms) + now / (N3DS_TICK_HZ / 1000);
    u32 counter;
    memcpy(&counter, s->shared, 4);
    counter++;
    u8 *dt = s->shared + ((counter & 1) ? 0x40 : 0x20);
    w64(dt + 0x00, ms);
    w64(dt + 0x08, now);
    w64(dt + 0x10, N3DS_TICK_HZ);    /* ticks per second */
    w64(dt + 0x18, 0);
    w32(s->shared, counter);
}

int mem_init(n3ds *s) {
    s->pt = calloc(ARM_PAGES, sizeof *s->pt);
    s->rpt = calloc(ARM_PAGES, sizeof *s->rpt);
    s->wpt = calloc(ARM_PAGES, sizeof *s->wpt);
    s->guard = calloc(GUARD_PAGES, 1);
    s->guard_mark = calloc(GUARD_PAGES, sizeof *s->guard_mark);
    s->guard_list = calloc(GUARD_PAGES, sizeof *s->guard_list);
    s->phys_maps = calloc(GUARD_PAGES, sizeof *s->phys_maps);
    s->page_state = calloc(ARM_PAGES, 1);
    s->page_perm = calloc(ARM_PAGES, 1);
    s->fcram = calloc(1, N3DS_FCRAM_SIZE);     /* the host gives zero pages lazily */
    s->fcram_used = calloc(FCRAM_PAGES, 1);
    s->vram = calloc(1, N3DS_VRAM_SIZE);
    s->dsp = calloc(1, N3DS_DSP_SIZE);
    s->config = calloc(1, PAGE);
    s->shared = calloc(1, PAGE);
    s->tls = calloc(N3DS_MAX_THREADS, N3DS_TLS_SIZE);
    if (!s->pt || !s->rpt || !s->wpt || !s->guard || !s->guard_mark || !s->guard_list ||
        !s->phys_maps || !s->page_state || !s->page_perm || !s->fcram || !s->fcram_used || !s->vram ||
        !s->dsp || !s->config || !s->shared || !s->tls)
        return -1;

    const n3ds_title *t = &s->title;
    u32 app = app_mem_size(t);
    s->app_pages = app / PAGE;
    s->sys_next = s->app_pages;
    s->kernel_version = 0;
    for (int i = 0; i < N3DS_KERNEL_CAPS; i++)
        if ((t->kernel_caps[i] & 0xFE000000u) == 0xFC000000u)
            s->kernel_version = t->kernel_caps[i] & 0xFFFF;
    s->linear_base = s->kernel_version >= 0x022C ? N3DS_LINEAR_NEW : N3DS_LINEAR_OLD;

    mem_map(s, N3DS_VRAM_VADDR, s->vram, N3DS_VRAM_SIZE, MS_IO, MP_RW);
    mem_map(s, N3DS_DSP_VADDR, s->dsp, N3DS_DSP_SIZE, MS_IO, MP_RW);
    mem_map(s, N3DS_CONFIG_VADDR, s->config, PAGE, MS_STATIC, MP_R);
    mem_map(s, N3DS_SHARED_VADDR, s->shared, PAGE, MS_SHARED, MP_R);
    mem_map(s, N3DS_TLS_VADDR, s->tls, N3DS_MAX_THREADS * N3DS_TLS_SIZE, MS_LOCKED, MP_RW);

    /* Config memory: what the kernel and firmware report about themselves */
    u8 *c = s->config;
    w32(c + 0x00, 0x02380000u);           /* kernel 2.56.0 */
    w32(c + 0x10, 2);                     /* SYSCOREVER */
    c[0x14] = 1;                          /* ENVINFO: retail unit */
    c[0x15] = 0;                          /* UNITINFO */
    w32(c + 0x30, t->new3ds_mode ? 5u + t->new3ds_mode : t->system_mode); /* APPMEMTYPE */
    w32(c + 0x40, app);                   /* APPMEMALLOC */
    w32(c + 0x44, 0x02C00000u);           /* SYSMEMALLOC */
    w32(c + 0x48, N3DS_FCRAM_SIZE - app - 0x02C00000u);   /* BASEMEMALLOC */
    w32(c + 0x60, 0x02380000u);           /* FIRM version */
    w32(c + 0x64, 2);

    /* Shared page */
    s->shared[0x04] = 1;                  /* RUNNING_HW: retail */
    mem_update_shared(s);
    return 0;
}

/* Puts the code segments in place (text and ro read-only, data + BSS writable) and the
 * main thread's stack under 0x10000000. */
int mem_load_code(n3ds *s) {
    const n3ds_title *t = &s->title;
    const n3ds_segment *seg[3] = {&t->text, &t->ro, &t->data};
    const u8 perms[3] = {MP_RX, MP_R, MP_RW};
    u32 src = 0;
    for (int k = 0; k < 3; k++) {
        u32 pages = seg[k]->pages;
        if (k == 2) {   /* BSS follows the data in the same region */
            u32 need = (t->data.size + t->bss_size + PAGE - 1) / PAGE;
            if (need > pages) pages = need;
        }
        if (seg[k]->addr & 0xFFF) return -1;
        for (u32 i = 0; i < pages; i++) {
            s32 at = alloc_top(s);
            if (at < 0) return -1;
            u8 *h = s->fcram + (u32)at * PAGE;
            if (i < seg[k]->pages && src + PAGE <= t->code_size) memcpy(h, t->code + src, PAGE);
            if (i < seg[k]->pages) src += PAGE;
            mem_map(s, seg[k]->addr + i * PAGE, h, PAGE, k == 2 ? MS_PRIVATE : MS_CODE, perms[k]);
            s->app_used += PAGE;
        }
    }
    u32 stack = (t->stack_size + PAGE - 1) & ~(PAGE - 1);
    if (!stack) stack = 0x4000;
    for (u32 va = N3DS_HEAP_END - stack; va < N3DS_HEAP_END; va += PAGE) {
        s32 at = alloc_top(s);
        if (at < 0) return -1;
        mem_map(s, va, s->fcram + (u32)at * PAGE, PAGE, MS_PRIVATE, MP_RW);
        s->app_used += PAGE;
    }
    return 0;
}

void mem_free(n3ds *s) {
    free(s->pt);
    free(s->rpt);
    free(s->wpt);
    free(s->guard);
    free(s->guard_mark);
    free(s->guard_list);
    free(s->phys_maps);
    free(s->page_state);
    free(s->page_perm);
    free(s->fcram);
    free(s->fcram_used);
    free(s->vram);
    free(s->dsp);
    free(s->config);
    free(s->shared);
    free(s->tls);
}

/* ───────────── save states ─────────────
 *
 * Every page table entry points into one of the host buffers below, so it is saved as
 * (buffer, offset). The buffers themselves go page by page, all-zero pages left out. */
#define STATE_REGIONS 6

static u8 *region_base(n3ds *s, int r, u32 *size) {
    switch (r) {
    case 1: *size = N3DS_FCRAM_SIZE; return s->fcram;
    case 2: *size = N3DS_VRAM_SIZE; return s->vram;
    case 3: *size = N3DS_DSP_SIZE; return s->dsp;
    case 4: *size = PAGE; return s->config;
    case 5: *size = PAGE; return s->shared;
    case 6: *size = N3DS_MAX_THREADS * N3DS_TLS_SIZE; return s->tls;
    default: *size = 0; return NULL;
    }
}

/* The buffer host points into (1..STATE_REGIONS) and the offset; 0 = none of them */
static int region_of(n3ds *s, const u8 *h, u32 *off) {
    for (int r = 1; r <= STATE_REGIONS; r++) {
        u32 size;
        const u8 *b = region_base(s, r, &size);
        if (h >= b && h < b + size) {
            *off = (u32)(h - b);
            return r;
        }
    }
    return 0;
}

static int page_zero(const u8 *p) {
    u64 acc = 0, v;
    for (u32 i = 0; i < PAGE; i += 8) {
        memcpy(&v, p + i, 8);
        acc |= v;
    }
    return acc == 0;
}

typedef struct { u32 vp, count; u8 state, perm, region, pad; u32 off; } pt_run;

void mem_state_save(n3ds *s, n3ds_sw *w) {
    u32 v[5] = {s->app_pages, s->sys_next, s->app_used, s->linear_base, s->kernel_version};
    sw_put(w, v, sizeof v);
    pt_run run = {0, 0, 0, 0, 0, 0, 0};
    for (u32 vp = 0; vp <= ARM_PAGES; vp++) {
        pt_run cur = {vp, 1, 0, 0, 0, 0, 0};
        if (vp < ARM_PAGES) {
            cur.state = s->page_state[vp], cur.perm = s->page_perm[vp];
            if (s->pt[vp] && !(cur.region = (u8)region_of(s, s->pt[vp], &cur.off))) w->err = 1;
        }
        if (run.count && vp < ARM_PAGES && cur.state == run.state && cur.perm == run.perm &&
            cur.region == run.region && (!cur.region || cur.off == run.off + run.count * PAGE)) {
            run.count++;
            continue;
        }
        if (run.count && (run.region || run.state || run.perm)) sw_put(w, &run, sizeof run);
        run = cur;
    }
    run.count = 0;
    sw_put(w, &run, sizeof run);
    sw_put(w, s->fcram_used, FCRAM_PAGES);
    for (int r = 1; r <= STATE_REGIONS; r++) {
        u32 size;
        const u8 *b = region_base(s, r, &size);
        u32 pages = size / PAGE;
        for (u32 i = 0; i < pages;) {
            if (page_zero(b + i * PAGE)) {
                i++;
                continue;
            }
            u32 n = 1;
            while (i + n < pages && !page_zero(b + (i + n) * PAGE)) n++;
            u32 hdr[2] = {i, n};
            sw_put(w, hdr, sizeof hdr);
            sw_put(w, b + i * PAGE, (size_t)n * PAGE);
            i += n;
        }
        u32 end[2] = {0, 0};
        sw_put(w, end, sizeof end);
    }
}

/* The guards must be lifted (mem_guard_drain) and the JIT's code pages cleared first */
void mem_state_load(n3ds *s, n3ds_sr *r) {
    u32 v[5];
    sr_take(r, v, sizeof v);
    if (v[0] > FCRAM_PAGES || v[1] > FCRAM_PAGES || (v[3] != N3DS_LINEAR_OLD && v[3] != N3DS_LINEAR_NEW))
        r->err = 1;
    if (r->err) return;
    s->app_pages = v[0], s->sys_next = v[1], s->app_used = v[2], s->linear_base = v[3];
    s->kernel_version = v[4];
    for (u32 vp = 0; vp < ARM_PAGES; vp++)
        if (s->pt[vp]) mem_set_page(s, vp, NULL);
    memset(s->page_state, 0, ARM_PAGES);
    memset(s->page_perm, 0, ARM_PAGES);
    for (u32 next = 0;;) {
        pt_run run;
        sr_take(r, &run, sizeof run);
        if (r->err || !run.count) break;
        u32 size = 0;
        u8 *b = region_base(s, run.region, &size);
        if (run.vp < next || run.count > ARM_PAGES - run.vp || run.region > STATE_REGIONS ||
            run.state > MS_LOCKED || (b && (run.off > size || run.count > (size - run.off) / PAGE))) {
            r->err = 1;
            break;
        }
        for (u32 i = 0; i < run.count; i++) {
            u32 vp = run.vp + i;
            mem_set_page(s, vp, b ? b + run.off + i * PAGE : NULL);
            s->page_state[vp] = run.state;
            s->page_perm[vp] = run.perm;
        }
        next = run.vp + run.count;
    }
    sr_take(r, s->fcram_used, FCRAM_PAGES);
    for (int k = 1; k <= STATE_REGIONS && !r->err; k++) {
        u32 size;
        u8 *b = region_base(s, k, &size);
        u32 pages = size / PAGE, next = 0, hdr[2];
        for (;;) {
            sr_take(r, hdr, sizeof hdr);
            u32 end = hdr[1] ? hdr[0] : pages;
            if (r->err || end < next || end > pages || hdr[1] > pages - end) {
                r->err = 1;
                break;
            }
            for (u32 i = next; i < end; i++)   /* pages the state has as zeros */
                if (!page_zero(b + i * PAGE)) memset(b + i * PAGE, 0, PAGE);
            if (!hdr[1]) break;
            sr_take(r, b + end * PAGE, (size_t)hdr[1] * PAGE);
            next = end + hdr[1];
        }
    }
    for (u32 vp = 0; vp < ARM_PAGES; vp++) view_page(s, vp);
}
