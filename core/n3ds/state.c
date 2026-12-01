/* Spark Play 3DS core: save states.
 *
 * A state is the whole console between two frames: the CPU, the kernel's objects and
 * threads, the services, memory, the game's saves, loaded code modules and the GPU. Each
 * part writes itself (mem.c, fs.c, ro.c, pica.c); this file puts them in one blob:
 *
 *   header (48 bytes, little-endian words)
 *     "S3ST", version, layout hash, 0, program id (2 words), raw size (2 words),
 *     packed size (2 words), payload hash (2 words)
 *   payload, compressed (see pack below)
 *
 * The layout hash covers the sizes of the structures copied as they are, so a state from
 * a build whose structures differ is refused instead of misread. Loading checks every
 * index and count before it is used: a damaged or hand-made state may stop the game, but
 * it can't make the core reach outside its own memory.
 *
 * The compression is our own small LZ77: sequences of (literals, match), each starting
 * with a token byte whose high nibble is the literal count and low nibble the match
 * length - 4; 15 in either means more length bytes follow (each adds up to 255, a byte
 * under 255 ends it). Then the literals, the match's distance back (16 bits, 1-65535) and
 * the match's extra length bytes. The last sequence has literals only. Most of a state is
 * zero pages or repeated memory, which this shrinks well and fast. */
#include "n3ds.h"
#include "aac.h"
#include "pica.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define STATE_MAGIC 0x54535333u    /* "S3ST" */
#define STATE_END 0x444E4533u      /* "3END" */
#define STATE_VERSION 1u
#define HEADER_BYTES 48

/* ───────────── writer and reader ───────────── */

void sw_put(n3ds_sw *w, const void *data, size_t n) {
    if (w->err || !n) return;
    if (n > w->cap - w->n) {
        size_t cap = w->cap ? w->cap : 1u << 20;
        while (n > cap - w->n) {
            if (cap > ((size_t)-1) / 2) {
                w->err = 1;
                return;
            }
            cap *= 2;
        }
        u8 *p = realloc(w->p, cap);
        if (!p) {
            w->err = 1;
            return;
        }
        w->p = p;
        w->cap = cap;
    }
    memcpy(w->p + w->n, data, n);
    w->n += n;
}

const u8 *sr_get(n3ds_sr *r, size_t n) {
    if (r->err || n > r->n - r->at) {
        r->err = 1;
        return NULL;
    }
    const u8 *p = r->p + r->at;
    r->at += n;
    return p;
}

void sr_take(n3ds_sr *r, void *out, size_t n) {
    const u8 *p = sr_get(r, n);
    if (p) memcpy(out, p, n);
    else memset(out, 0, n);
}

u32 sr_u32(n3ds_sr *r) {
    u32 v;
    sr_take(r, &v, 4);
    return v;
}

/* ───────────── hashes ───────────── */

static u32 fnv(u32 h, u32 v) {
    for (int i = 0; i < 4; i++) h = (h ^ (v >> (8 * i) & 0xFF)) * 16777619u;
    return h;
}

/* Changes whenever a structure saved byte for byte changes shape */
static u32 layout_hash(void) {
    u32 h = 2166136261u;
    const u32 v[] = {
        (u32)sizeof(n3ds_obj), (u32)sizeof(n3ds_thread), (u32)sizeof(n3ds_ctx),
        (u32)sizeof(n3ds_apt), (u32)sizeof(n3ds_gsp), (u32)sizeof(n3ds_hid),
        (u32)sizeof(n3ds_dsp), (u32)sizeof(n3ds_dsp_src), (u32)sizeof(n3ds_y2r),
        (u32)sizeof(n3ds_fs_node), (u32)sizeof(((n3ds_fs *)0)->arch),
        (u32)offsetof(n3ds_pica, batch), (u32)sizeof(pica_shader), (u32)sizeof(pica_sins),
        (u32)sizeof(pica_sdesc), (u32)aac_state_size(),
        N3DS_MAX_OBJS, N3DS_MAX_HANDLES, N3DS_MAX_THREADS, N3DS_MAX_WAIT, N3DS_RO_MAX,
        N3DS_DSP_SOURCES, N3DS_DSP_QUEUE, ARM_PAGE_BITS,
    };
    for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) h = fnv(h, v[i]);
    return h;
}

/* A 64-bit hash of the payload, eight bytes at a time (states are tens of MB) */
static u64 payload_hash(const u8 *p, size_t n) {
    u64 h = 0x9E3779B97F4A7C15ull ^ n;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        u64 v;
        memcpy(&v, p + i, 8);
        h = (h ^ v) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 32;
    }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ull;
    return h ^ (h >> 29);
}

/* ───────────── compression ───────────── */

#define LZ_MIN 4
#define LZ_HASH_BITS 16

static u32 lz_hash(const u8 *p) {
    u32 v;
    memcpy(&v, p, 4);
    return (v * 2654435761u) >> (32 - LZ_HASH_BITS);
}

static u8 *lz_len(u8 *o, size_t n) {
    for (; n >= 255; n -= 255) *o++ = 255;
    *o++ = (u8)n;
    return o;
}

/* Worst case: every byte a literal, plus a length byte per 255 and a token */
static size_t lz_bound(size_t n) { return n + n / 255 + 16; }

static size_t lz_pack(const u8 *in, size_t n, u8 *out) {
    u32 *table = calloc((size_t)1 << LZ_HASH_BITS, sizeof *table);   /* position + 1 */
    if (!table) return 0;
    u8 *o = out;
    size_t lit = 0, i = 0;
    while (n >= LZ_MIN + 8 && i + LZ_MIN + 8 <= n) {   /* the tail stays literal */
        u32 hv = lz_hash(in + i);
        size_t cand = table[hv];
        table[hv] = (u32)(i + 1);
        if (!cand || i + 1 - cand > 65535 || memcmp(in + cand - 1, in + i, LZ_MIN)) {
            i++;
            continue;
        }
        size_t from = cand - 1, len = LZ_MIN;
        while (i + len < n && in[from + len] == in[i + len]) len++;
        size_t nlit = i - lit, mlen = len - LZ_MIN;
        u8 *tok = o++;
        *tok = (u8)((nlit < 15 ? nlit : 15) << 4 | (mlen < 15 ? mlen : 15));
        if (nlit >= 15) o = lz_len(o, nlit - 15);
        memcpy(o, in + lit, nlit);
        o += nlit;
        u32 dist = (u32)(i - from);
        *o++ = (u8)dist;
        *o++ = (u8)(dist >> 8);
        if (mlen >= 15) o = lz_len(o, mlen - 15);
        /* remember a few positions inside the match, so later data can refer to them */
        size_t end = i + len;
        for (size_t k = i + 1; k < end && k + LZ_MIN <= n; k += k < i + 16 ? 1 : 64)
            table[lz_hash(in + k)] = (u32)(k + 1);
        i = lit = end;
    }
    size_t nlit = n - lit;
    *o++ = (u8)((nlit < 15 ? nlit : 15) << 4);
    if (nlit >= 15) o = lz_len(o, nlit - 15);
    memcpy(o, in + lit, nlit);
    o += nlit;
    free(table);
    return (size_t)(o - out);
}

/* Reads a length's extra bytes; returns 0 if they run off the end */
static int lz_more(const u8 **pp, const u8 *end, size_t *n) {
    const u8 *p = *pp;
    for (;;) {
        if (p >= end) return 0;
        u8 b = *p++;
        if (*n > ((size_t)-1) - b) return 0;
        *n += b;
        if (b != 255) break;
    }
    *pp = p;
    return 1;
}

/* Returns 0, or -1 if the data isn't exactly out_n bytes packed */
static int lz_unpack(const u8 *in, size_t n, u8 *out, size_t out_n) {
    const u8 *p = in, *end = in + n;
    size_t o = 0;
    for (;;) {
        if (p >= end) return -1;
        u8 tok = *p++;
        size_t nlit = tok >> 4, mlen = tok & 15;
        if (nlit == 15 && !lz_more(&p, end, &nlit)) return -1;
        if (nlit > (size_t)(end - p) || nlit > out_n - o) return -1;
        memcpy(out + o, p, nlit);
        p += nlit;
        o += nlit;
        if (p == end) return o == out_n && !mlen ? 0 : -1;   /* the last sequence */
        if (end - p < 2) return -1;
        size_t dist = (size_t)p[0] | (size_t)p[1] << 8;
        p += 2;
        if (mlen == 15 && !lz_more(&p, end, &mlen)) return -1;
        mlen += LZ_MIN;
        if (!dist || dist > o || mlen > out_n - o) return -1;
        const u8 *src = out + o - dist;
        if (dist >= mlen) {
            memcpy(out + o, src, mlen);
        } else {
            for (size_t k = 0; k < mlen; k++) out[o + k] = src[k];   /* overlapping run */
        }
        o += mlen;
    }
}

/* ───────────── the CPU ───────────── */

typedef struct {
    u32 r[16], pc, cpsr;
    s32 branched;
    u32 vfp[32], fpscr, fpexc, tls, tpidrurw, excl_addr;
    s32 excl_valid;
    u64 ticks;
} cpu_rec;

static void cpu_save(const arm11 *c, n3ds_sw *w) {
    cpu_rec k;
    memset(&k, 0, sizeof k);
    memcpy(k.r, c->r, sizeof k.r);
    k.pc = c->pc;
    k.cpsr = c->cpsr;
    k.branched = c->branched;
    memcpy(k.vfp, c->vfp.s, sizeof k.vfp);
    k.fpscr = c->fpscr;
    k.fpexc = c->fpexc;
    k.tls = c->tls;
    k.tpidrurw = c->tpidrurw;
    k.excl_addr = c->excl_addr;
    k.excl_valid = c->excl_valid;
    k.ticks = c->ticks;
    sw_put(w, &k, sizeof k);
}

static void cpu_load(arm11 *c, const cpu_rec *k) {
    memcpy(c->r, k->r, sizeof k->r);
    c->pc = k->pc;
    c->cpsr = (k->cpsr & ~0x1Fu) | 0x10u;   /* user mode, always */
    c->branched = k->branched != 0;
    memcpy(c->vfp.s, k->vfp, sizeof k->vfp);
    c->fpscr = k->fpscr;
    c->fpexc = k->fpexc;
    c->tls = k->tls;
    c->tpidrurw = k->tpidrurw;
    c->excl_addr = k->excl_addr;
    c->excl_valid = k->excl_valid != 0;
    c->ticks = k->ticks;
    c->stop = 0;
}

/* ───────────── the kernel and services ───────────── */

typedef struct {
    u16 process_obj, reslimit_obj;
    s32 cur, timer_count;
    u32 next_thread_id, insn_ticks;
    u64 seq, idle, frame_end, frames;
    s64 local_ms_base;
    s32 halted;
    char halt_reason[256];
} kern_rec;

/* Everything below is copied as it is; the checks after reading make sure every index
 * in it points inside its array. */
typedef struct {
    kern_rec k;
    n3ds_obj objs[N3DS_MAX_OBJS];
    u16 handles[N3DS_MAX_HANDLES];
    u32 handle_gen[N3DS_MAX_HANDLES];
    n3ds_thread threads[N3DS_MAX_THREADS];
    u16 timers[64];
    n3ds_apt apt;
    n3ds_gsp gsp;
    n3ds_hid hid;
    n3ds_dsp audio;
    n3ds_y2r y2r;
    char service_names[64][12];
    s32 service_count;
} kern_state;

static int obj_ok(u32 o) { return o < N3DS_MAX_OBJS; }

/* 0 when every index in it is in range */
static int kern_check(const kern_state *t) {
    const kern_rec *k = &t->k;
    if (k->cur < -1 || k->cur >= N3DS_MAX_THREADS) return -1;
    if (k->timer_count < 0 || k->timer_count > 64) return -1;
    if (!k->insn_ticks || k->insn_ticks > 64) return -1;
    if (!obj_ok(k->process_obj) || !obj_ok(k->reslimit_obj)) return -1;
    if (t->service_count < 0 || t->service_count > 64) return -1;
    for (int i = 0; i < 64; i++)
        if (memchr(t->service_names[i], 0, sizeof t->service_names[i]) == NULL) return -1;
    for (int i = 0; i < k->timer_count; i++)
        if (!obj_ok(t->timers[i]) || t->objs[t->timers[i]].type != KO_TIMER) return -1;
    for (int i = 0; i < N3DS_MAX_HANDLES; i++)
        if (t->handles[i] > N3DS_MAX_OBJS) return -1;
    for (int i = 0; i < N3DS_MAX_OBJS; i++) {
        const n3ds_obj *o = &t->objs[i];
        if (o->type > KO_RESLIMIT) return -1;
        if (o->type == KO_THREAD && o->u.th.index >= N3DS_MAX_THREADS) return -1;
        if (o->type == KO_MUTEX && (o->u.mtx.owner < -1 || o->u.mtx.owner >= N3DS_MAX_THREADS))
            return -1;
        if (o->type == KO_SESSION && o->u.ses.service >= t->service_count) return -1;
    }
    for (int i = 0; i < N3DS_MAX_THREADS; i++) {
        const n3ds_thread *th = &t->threads[i];
        if (th->state > TH_DEAD || th->nwait > N3DS_MAX_WAIT) return -1;
        if (th->state == TH_FREE) continue;
        if (!obj_ok(th->obj) || !obj_ok(th->arb_obj)) return -1;
        for (int j = 0; j < th->nwait; j++)
            if (!obj_ok(th->wait[j])) return -1;
    }
    if (k->cur >= 0 && t->threads[k->cur].state == TH_FREE) return -1;

    const n3ds_apt *a = &t->apt;
    if (!obj_ok(a->lock_obj) || !obj_ok(a->notify_obj) || !obj_ok(a->param_obj) ||
        !obj_ok(a->param_handle_obj) || !obj_ok(a->capture_obj) || !obj_ok(a->font_obj) ||
        a->param_size > sizeof a->param)
        return -1;
    const n3ds_gsp *g = &t->gsp;
    if (!obj_ok(g->shm_obj) || !obj_ok(g->event_obj) || g->nregs < 0 || g->nregs > 256 ||
        g->npend < 0 || g->npend > 32)
        return -1;
    const n3ds_hid *h = &t->hid;
    if (!obj_ok(h->shm_obj) || !obj_ok(h->cpp.shm) || !obj_ok(h->rst_shm) ||
        !obj_ok(h->rst_event))
        return -1;
    for (int i = 0; i < 5; i++)
        if (!obj_ok(h->events[i])) return -1;
    for (int i = 0; i < 3; i++)
        if (!obj_ok(h->ir_events[i])) return -1;
    const n3ds_dsp *d = &t->audio;
    if (!obj_ok(d->sem_obj)) return -1;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
            if (!obj_ok(d->irq_obj[i][j])) return -1;
    for (int i = 0; i < 4; i++)
        if (d->pipe_len[i] > sizeof d->pipe[i]) return -1;
    for (int i = 0; i < N3DS_DSP_SOURCES; i++)
        if (d->src[i].queued < 0 || d->src[i].queued > N3DS_DSP_QUEUE) return -1;
    if (!obj_ok(t->y2r.end_event)) return -1;
    return 0;
}

static void kern_save(n3ds *s, n3ds_sw *w) {
    kern_rec k;
    memset(&k, 0, sizeof k);
    k.process_obj = s->process_obj;
    k.reslimit_obj = s->reslimit_obj;
    k.cur = s->cur;
    k.timer_count = s->timer_count;
    k.next_thread_id = s->next_thread_id;
    k.insn_ticks = s->insn_ticks;
    k.seq = s->seq;
    k.idle = s->idle;
    k.frame_end = s->frame_end;
    k.frames = s->frames;
    k.local_ms_base = s->local_ms_base;
    k.halted = s->halted;
    memcpy(k.halt_reason, s->halt_reason, sizeof k.halt_reason);
    sw_put(w, &k, sizeof k);
    sw_put(w, s->objs, sizeof s->objs);
    sw_put(w, s->handles, sizeof s->handles);
    sw_put(w, s->handle_gen, sizeof s->handle_gen);
    sw_put(w, s->threads, sizeof s->threads);
    sw_put(w, s->timers, sizeof s->timers);
    sw_put(w, &s->apt, sizeof s->apt);
    /* Host-side bookkeeping is written the same way however the host got there: the GPU
     * has finished every job (so no marks), and the frontend has played all the sound */
    n3ds_gsp gsp = s->gsp;
    memset(gsp.pend_job, 0, sizeof gsp.pend_job);
    sw_put(w, &gsp, sizeof gsp);
    sw_put(w, &s->hid, sizeof s->hid);
    n3ds_dsp *audio = malloc(sizeof *audio);   /* 72 KB: not on the stack */
    if (!audio) {
        w->err = 1;
        return;
    }
    *audio = s->audio;
    audio->aac = NULL;
    audio->out_r = audio->out_w;
    sw_put(w, audio, sizeof *audio);
    free(audio);
    sw_put(w, &s->y2r, sizeof s->y2r);
    sw_put(w, s->service_names, sizeof s->service_names);
    sw_u32(w, (u32)s->service_count);
}

static void kern_read(kern_state *t, n3ds_sr *r) {
    sr_take(r, &t->k, sizeof t->k);
    sr_take(r, t->objs, sizeof t->objs);
    sr_take(r, t->handles, sizeof t->handles);
    sr_take(r, t->handle_gen, sizeof t->handle_gen);
    sr_take(r, t->threads, sizeof t->threads);
    sr_take(r, t->timers, sizeof t->timers);
    sr_take(r, &t->apt, sizeof t->apt);
    sr_take(r, &t->gsp, sizeof t->gsp);
    sr_take(r, &t->hid, sizeof t->hid);
    sr_take(r, &t->audio, sizeof t->audio);
    sr_take(r, &t->y2r, sizeof t->y2r);
    sr_take(r, t->service_names, sizeof t->service_names);
    t->service_count = (s32)sr_u32(r);
}

static void kern_apply(n3ds *s, const kern_state *t) {
    const kern_rec *k = &t->k;
    s->process_obj = k->process_obj;
    s->reslimit_obj = k->reslimit_obj;
    s->cur = k->cur;
    s->timer_count = k->timer_count;
    s->next_thread_id = k->next_thread_id;
    s->insn_ticks = k->insn_ticks;
    s->seq = k->seq;
    s->idle = k->idle;
    s->frame_end = k->frame_end;
    s->frames = k->frames;
    s->local_ms_base = k->local_ms_base;
    s->halted = k->halted != 0;
    memcpy(s->halt_reason, k->halt_reason, sizeof s->halt_reason);
    s->halt_reason[sizeof s->halt_reason - 1] = 0;
    memcpy(s->objs, t->objs, sizeof s->objs);
    memcpy(s->handles, t->handles, sizeof s->handles);
    memcpy(s->handle_gen, t->handle_gen, sizeof s->handle_gen);
    memcpy(s->threads, t->threads, sizeof s->threads);
    memcpy(s->timers, t->timers, sizeof s->timers);
    s->apt = t->apt;
    s->gsp = t->gsp;
    s->hid = t->hid;
    struct aac_dec *aac = s->audio.aac;   /* the decoder object stays; its state follows */
    s->audio = t->audio;
    s->audio.aac = aac;
    s->audio.out_r = s->audio.out_w;   /* sound from before the load isn't played */
    s->y2r = t->y2r;
    memcpy(s->service_names, t->service_names, sizeof s->service_names);
    s->service_count = t->service_count;
}

/* ───────────── the state ───────────── */

static void put32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static void put64(u8 *p, u64 v) { memcpy(p, &v, 8); }
static u32 get32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u64 get64(const u8 *p) { u64 v; memcpy(&v, p, 8); return v; }

void *n3ds_state_get(n3ds *s, size_t *size) {
    if (!s) return NULL;
    pica_sync(s);
    mem_guard_drain(s);
    n3ds_sw w = {0};
    cpu_save(&s->cpu, &w);
    kern_save(s, &w);
    sw_u32(&w, s->audio.aac ? 1 : 0);
    if (s->audio.aac) {
        size_t n = aac_state_size();
        u8 *a = malloc(n);
        if (!a) w.err = 1;
        else {
            aac_state_save(s->audio.aac, a);
            sw_put(&w, a, n);
            free(a);
        }
    }
    mem_state_save(s, &w);
    fs_state_save(s, &w);
    ro_state_save(s, &w);
    pica_state_save(s, &w);
    sw_u32(&w, STATE_END);
    if (w.err) {
        free(w.p);
        return NULL;
    }
    u8 *out = malloc(HEADER_BYTES + lz_bound(w.n));
    size_t packed = out ? lz_pack(w.p, w.n, out + HEADER_BYTES) : 0;
    if (!packed) {
        free(out);
        free(w.p);
        return NULL;
    }
    put32(out, STATE_MAGIC);
    put32(out + 4, STATE_VERSION);
    put32(out + 8, layout_hash());
    put32(out + 12, 0);
    put64(out + 16, s->title.program_id);
    put64(out + 24, (u64)w.n);
    put64(out + 32, (u64)packed);
    put64(out + 40, payload_hash(w.p, w.n));
    free(w.p);
    u8 *fit = realloc(out, HEADER_BYTES + packed);   /* give back what packing saved */
    if (fit) out = fit;
    if (size) *size = HEADER_BYTES + packed;
    return out;
}

void n3ds_state_free(void *blob) { free(blob); }

int n3ds_state_load(n3ds *s, const void *data, size_t size, int keep_clock) {
    const u8 *in = data;
    if (!s || !data || size < HEADER_BYTES) return -1;
    if (get32(in) != STATE_MAGIC || get32(in + 4) != STATE_VERSION ||
        get32(in + 8) != layout_hash() || get64(in + 16) != s->title.program_id)
        return -1;
    u64 raw_n = get64(in + 24), packed = get64(in + 32);
    if (packed != size - HEADER_BYTES || raw_n < 4 || raw_n > ((u64)1 << 34) ||
        raw_n != (size_t)raw_n)
        return -1;
    u8 *raw = malloc((size_t)raw_n);
    if (!raw) return -1;
    if (lz_unpack(in + HEADER_BYTES, (size_t)packed, raw, (size_t)raw_n) ||
        payload_hash(raw, (size_t)raw_n) != get64(in + 40)) {
        free(raw);
        return -1;
    }

    /* The parts copied as they are go to the side first and get checked there, so a
     * state that fails those checks changes nothing. */
    n3ds_sr r = {raw, (size_t)raw_n, 0, 0};
    cpu_rec cpu;
    sr_take(&r, &cpu, sizeof cpu);
    kern_state *t = malloc(sizeof *t);
    u8 *aac = NULL;
    if (!t) {
        free(raw);
        return -1;
    }
    kern_read(t, &r);
    u32 has_aac = sr_u32(&r);
    if (has_aac > 1) r.err = 1;
    if (has_aac && !r.err) {
        aac = malloc(aac_state_size());
        if (aac) sr_take(&r, aac, aac_state_size());
        else r.err = 1;
    }
    if (r.err || kern_check(t)) {
        free(aac);
        free(t);
        free(raw);
        return -1;
    }
    aac_dec *dec = NULL;
    if (aac) {
        dec = s->audio.aac ? s->audio.aac : aac_new();
        if (!dec || aac_state_load(dec, aac)) {
            if (dec != s->audio.aac) aac_free(dec);
            free(aac);
            free(t);
            free(raw);
            return -1;
        }
    }
    free(aac);

    /* From here on the console changes. Live time so the clock can go on from it. */
    s64 live_ms = s->local_ms_base + (s64)(n3ds_now(s) / (N3DS_TICK_HZ / 1000));
    pica_sync(s);
    mem_guard_drain(s);
    /* Compiled code belongs to the memory being replaced: drop it, and the write
     * protection on the pages it came from, before memory is remapped */
    arm11_jit_flush(&s->cpu);
    if (s->cpu.code_pages) memset(s->cpu.code_pages, 0, ARM_PAGES);
    s->cpu.jit_link = NULL;

    cpu_load(&s->cpu, &cpu);
    kern_apply(s, t);
    int was_halted = t->k.halted != 0;
    free(t);
    if (dec) s->audio.aac = dec;
    else if (s->audio.aac) {
        aac_free(s->audio.aac);
        s->audio.aac = NULL;
    }
    s->halted = 0;   /* the state's own halt comes back below, once loading worked */
    mem_state_load(s, &r);
    if (!r.err) fs_state_load(s, &r);
    if (!r.err) ro_state_load(s, &r);
    if (!r.err) pica_state_load(s, &r);
    if (!r.err && sr_u32(&r) != STATE_END) r.err = 1;
    if (!r.err && r.at != r.n) r.err = 1;
    free(raw);
    if (r.err) {
        n3ds_halt(s, "the save state is damaged; load another one or restart the game");
        return -2;
    }
    s->halted = was_halted;
    s->cpu.stop = 0;
    for (int i = 0; i < s->gsp.npend; i++) s->gsp.pend_job[i] = pica_job_mark(s);
    if (!keep_clock) {   /* else the shared page already shows the state's own time */
        s64 saved_ms = (s64)(n3ds_now(s) / (N3DS_TICK_HZ / 1000));
        s->local_ms_base = live_ms - saved_ms;
        mem_update_shared(s);
    }
    return 0;
}
