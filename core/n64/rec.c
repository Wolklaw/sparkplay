/* The translation's runtime and the hook table. See tools/n64rec/README.md.
 *
 * A translation is a shared library (or linked-in code) that gives a table of blocks: guest
 * code at a kseg0 address, as native C. vr4300_run, with a translation switched on, becomes
 * rec_run: between blocks it takes Count/Compare and interrupts (vr4300_rec_boundary), then
 * looks at cpu.pc. If a block starts there and the RDRAM bytes under it are still the ones it
 * was made from, it runs; else the interpreter runs to the next block boundary. The
 * interpreter has a mode (mode 1) that stops at the same boundaries without a translation,
 * so a run with and without the native code can be compared bit for bit.
 *
 * Which RDRAM pages to trust (n->rec.pgs, one byte each):
 *   PS_UNK   no idea: the bytes are compared with the translation's hash before a block runs
 *   PS_OK    compared, equal
 *   PS_BAD   compared, different: the interpreter runs there
 *   PS_NONE  the translation has no code in this page
 * A store, or a DMA, into the part of a page that the translation covers sets it back to
 * PS_UNK. Stores into the rest of the page (data, stacks) cost a table lookup and nothing
 * else. The page bit PG_HOOK marks a page with a hook in it. */
#include "rec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

enum { PS_UNK = 0, PS_OK = 1, PS_BAD = 2, PS_NONE = 3, PS_MASK = 0x7F };

#define MAX_HOOKS 512
#define MAX_OVL 256
#define NPAGES (RDRAM_SIZE >> 12)
#define DC_ENTRIES 8192

typedef struct rec_hook {
    u32 addr;
    u32 expect[4]; int nexpect;
    rec_hook_fn fn;
    void *ctx;
    const char *name;
    u64 calls;
    u8 ovl;                     /* in overlay code: may not be loaded */
    int first;                  /* before the others at the same address */
} rec_hook;

typedef struct rec_priv {
    /* the translation */
    void *dl;
    const rec_info *info;
    u32 *tab; u32 tabmask, tabshift;
    u16 plo[NPAGES], phi[NPAGES];
    u64 phash[NPAGES];
    /* the hooks */
    rec_hook hk[MAX_HOOKS];
    int nhk;
    u64 filter;                 /* one bit per (addr >> 2) & 63 of every hook */
    u64 ofilter;                /* the same, for the hooks that may sit in overlay code */
    /* the overlays that are loaded (and match their images) */
    struct { const rec_ovl *o; u32 L; } reg[MAX_OVL];
    int nreg, last;
    u8 ovpg[NPAGES];            /* bit 0: part of a registered overlay; bit 1: looked, found none */
    /* a direct-mapped cache in front of the lookups below, keyed by pc. sb is the block the table
     * has for the address (whatever the page's state), ob the overlay block when there is none
     * (NULL also caches "none"); both are good while gen is the same. gen moves on whenever the
     * overlays that are registered, or what the lookup found of them, could have changed. */
    struct dc { u32 pc, gen; const rec_block *sb, *ob; u64 ovl_d; rec_fn fn; u32 ninsn; } dc[DC_ENTRIES];
    u32 gen;
    int ws;                     /* widescreen on: see rec_widescreen */
} rec_priv;

static rec_priv *priv(n64 *n, int create) {
    if (!n->rec.hk && create) n->rec.hk = calloc(1, sizeof(rec_priv));
    return (rec_priv *)n->rec.hk;
}

static u32 page_of(u32 vaddr) { return (vaddr & 0x1FFFFFFFu) >> 12; }

/* ── the translation's side of things ── */

static void rec_api_block(n64 *n) {
    n->rec.interp_insns += vr4300_rec_block(n);
}

const rec_api *rec_api_get(void) {
    static const rec_api api = { REC_VERSION, vr4300_rec_step, rec_dirty_range, rec_api_block };
    return &api;
}

static void ov_reset(rec_priv *P) {
    P->gen++;
    P->nreg = 0; P->last = 0;
    memset(P->ovpg, 0, sizeof P->ovpg);
}

static void reset_pages(n64 *n, rec_priv *P) {
    if (P) ov_reset(P);
    for (u32 p = 0; p < NPAGES; p++) {
        u8 hook = n->rec.pgs[p] & PG_HOOK;
        n->rec.pgs[p] = (u8)(hook | (P && P->info && P->phi[p] > P->plo[p] ? PS_UNK : PS_NONE));
    }
}

void rec_dirty_all(n64 *n) {
    rec_priv *P = priv(n, 0);
    if (n->rec.track) reset_pages(n, P);
}

/* take overlay i out, and recompute which pages have one */
static void ov_unreg(n64 *n, rec_priv *P, int i) {
    P->reg[i] = P->reg[--P->nreg];
    P->last = 0; P->gen++;
    n->rec.ovl_unregs++;
    for (u32 p = 0; p < NPAGES; p++) P->ovpg[p] &= 2;
    for (int k = 0; k < P->nreg; k++) {
        u32 a = P->reg[k].L & 0x1FFFFFFFu;
        for (u32 p = a >> 12; p <= (a + P->reg[k].o->size - 1) >> 12; p++) P->ovpg[p] |= 1;
    }
}

void rec_dirty_range(n64 *n, u32 pa, u32 len) {
    rec_priv *P = priv(n, 0);
    if (!P || !P->info || pa >= RDRAM_SIZE || !len) return;
    if (len > RDRAM_SIZE - pa) len = RDRAM_SIZE - pa;
    u32 end = pa + len;
    if (P->info->novl) {
        int any = 0;
        for (u32 p = pa >> 12; p <= (end - 1) >> 12; p++) {
            if (P->ovpg[p] & 2) { P->ovpg[p] &= 1; P->gen++; }
            any |= P->ovpg[p] & 1;
        }
        if (any)
            for (int i = 0; i < P->nreg; i++) {
                u32 a = P->reg[i].L & 0x1FFFFFFFu;
                if (pa < a + P->reg[i].o->size && end > a) { ov_unreg(n, P, i); i = -1; }
            }
    }
    for (u32 p = pa >> 12; p <= (end - 1) >> 12; p++) {
        u8 st = n->rec.pgs[p] & PS_MASK;
        if (st == PS_OK || st == PS_BAD) {
            u32 base = p << 12;
            u32 lo = pa > base ? pa - base : 0;
            u32 hi = end - base < 0x1000 ? end - base : 0x1000;
            if (lo < P->phi[p] && hi > P->plo[p])
                n->rec.pgs[p] = (u8)((n->rec.pgs[p] & PG_HOOK) | PS_UNK);
        }
    }
}

static int attach(n64 *n, rec_priv *P, const rec_info *info, char *msg, int msglen) {
#define FAIL(...) do { if (msg) snprintf(msg, (size_t)msglen, __VA_ARGS__); return -1; } while (0)
    if (info->magic != REC_MAGIC) FAIL("This isn't an n64rec translation.");
    if (info->version != REC_VERSION) FAIL("This translation is version %u; this core wants %u.", info->version, REC_VERSION);
    if (!n->rom || n->rom_size < 0x18) FAIL("There's no ROM loaded.");
    if (be32(n->rom + 0x10) != info->crc1 || be32(n->rom + 0x14) != info->crc2)
        FAIL("This translation was made from a different ROM.");
    free(P->tab); P->tab = NULL;
    memset(P->plo, 0, sizeof P->plo); memset(P->phi, 0, sizeof P->phi);
    for (u32 i = 0; i < info->npages; i++) {
        u32 p = page_of(info->pages[i].vaddr);
        if (p >= NPAGES) continue;
        P->plo[p] = info->pages[i].lo; P->phi[p] = info->pages[i].hi; P->phash[p] = info->pages[i].hash;
    }
    u32 sz = 16, shift = 28;
    while (sz < info->nblocks * 2) { sz <<= 1; shift--; }
    P->tab = calloc(sz, sizeof(u32));
    if (!P->tab) FAIL("Out of memory.");
    P->tabmask = sz - 1; P->tabshift = shift;
    for (u32 i = 0; i < info->nblocks; i++) {
        u32 h = ((info->blocks[i].vaddr >> 2) * 0x9E3779B1u) >> shift;
        while (P->tab[h & P->tabmask]) h++;
        P->tab[h & P->tabmask] = i + 1;
    }
    P->info = info;
    ov_reset(P);
    return 0;
#undef FAIL
}

int rec_attach(n64 *n, const rec_info *info) {
    rec_priv *P = priv(n, 1);
    if (!P) return -1;
    return attach(n, P, info, NULL, 0);
}

int rec_load(n64 *n, const char *path, char *msg, int msglen) {
    rec_priv *P = priv(n, 1);
    if (!P) { snprintf(msg, (size_t)msglen, "Out of memory."); return -1; }
    int (*init)(const rec_api *, const rec_info **) = NULL;
    void *dl;
#ifdef _WIN32
    wchar_t wide[1024];           /* path is UTF-8: a user's folder can have any name */
    dl = MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024) ? (void *)LoadLibraryW(wide) : NULL;
    if (dl) init = (int (*)(const rec_api *, const rec_info **))(void *)GetProcAddress((HMODULE)dl, "rec_module_init");
#else
    dl = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (dl) init = (int (*)(const rec_api *, const rec_info **))dlsym(dl, "rec_module_init");
#endif
    if (!dl) { snprintf(msg, (size_t)msglen, "Couldn't load %s.", path); return -1; }
    if (!init) {
        snprintf(msg, (size_t)msglen, "%s isn't a translation.", path);
        goto fail;
    }
    const rec_info *info = NULL;
    if (init(rec_api_get(), &info) != 0 || !info) {
        snprintf(msg, (size_t)msglen, "%s wouldn't start: it was made for another version of the core.", path);   /* its init checks only that */
        goto fail;
    }
    if (attach(n, P, info, msg, msglen) < 0) goto fail;
    if (P->dl) {
#ifdef _WIN32
        FreeLibrary((HMODULE)P->dl);
#else
        dlclose(P->dl);
#endif
    }
    P->dl = dl;
    n->rec.mod = dl;
    return 0;
fail:
#ifdef _WIN32
    FreeLibrary((HMODULE)dl);
#else
    dlclose(dl);
#endif
    return -1;
}

void rec_free(n64 *n) {
    rec_priv *P = priv(n, 0);
    n->rec.mode = 0; n->rec.track = 0; n->rec.hooks_on = 0;
    if (!P) return;
    if (P->dl) {
#ifdef _WIN32
        FreeLibrary((HMODULE)P->dl);
#else
        dlclose(P->dl);
#endif
    }
    free(P->tab);
    free(P);
    n->rec.hk = NULL; n->rec.mod = NULL;
    for (u32 p = 0; p < NPAGES; p++) n->rec.pgs[p] = 0;
}

void rec_set_mode(n64 *n, int mode) {
    rec_priv *P = priv(n, 0);
    if (mode < 0 || mode > 2) mode = 0;
    if (mode == 2 && !(P && P->info)) mode = 1;
    n->rec.mode = mode;
    n->rec.track = mode == 2;
    n->rec.hrem = 0;
    if (mode == 2) reset_pages(n, P);
}

void rec_stats(n64 *n, u64 *native_insns, u64 *interp_insns, u64 *hook_calls) {
    if (native_insns) *native_insns = n->rec.native_insns;
    if (interp_insns) *interp_insns = n->rec.interp_insns;
    if (hook_calls) *hook_calls = n->rec.hook_calls;
}
void rec_stats_cycles(n64 *n, u64 *native, u64 *interp) {
    if (native) *native = n->rec.native_cycles;
    if (interp) *interp = n->rec.interp_cycles;
}

/* ── lookup ── */

/* the table's block for a kseg0 address, if it has one; no page checks */
static const rec_block *tab_block(rec_priv *P, u32 v) {
    u32 h = (v >> 2) * 0x9E3779B1u >> P->tabshift;
    for (;; h++) {
        u32 e = P->tab[h & P->tabmask];
        if (!e) return NULL;
        if (P->info->blocks[e - 1].vaddr == v) return &P->info->blocks[e - 1];
    }
}

/* b is the table's block at pc: is the RDRAM under it still what it was made from? */
static const rec_block *page_ok(n64 *n, rec_priv *P, const rec_block *b, u32 v) {
    u32 p = page_of(v);
    if (p >= NPAGES) return NULL;
    u8 st = n->rec.pgs[p] & PS_MASK;
    if (st == PS_OK) return b;
    if (st == PS_NONE || st == PS_BAD) return NULL;
    u64 hash = rec_fnv(n->rdram + (p << 12) + P->plo[p], (u32)(P->phi[p] - P->plo[p]));
    n->rec.pgs[p] = (u8)((n->rec.pgs[p] & PG_HOOK) | (hash == P->phash[p] ? PS_OK : PS_BAD));
    return hash == P->phash[p] ? b : NULL;
}

/* ── overlays ── */

static int ov_valid(n64 *n, const rec_ovl *o, u32 L) {
    u32 d32 = L - o->vram;
    const u8 *m = n->rdram + (L & 0x1FFFFFFFu);
    const rec_reloc *r = o->relocs, *re = r + o->nreloc;
    u32 nw = o->size / 4;
    for (u32 i = 0; i < nw; i++) {
        u32 w = o->text[i];
        if (r < re && r->off == i * 4) {
            if (r->kind == 0) w = (w & 0xFC000000u) | ((((w & 0x3FFFFFFu) << 2) + d32) & 0x0FFFFFFFu) >> 2;
            else if (r->kind == 1) w = (w & 0xFFFF0000u) | (((r->a0 + d32 + 0x8000u) >> 16) & 0xFFFFu);
            else w = (w & 0xFFFF0000u) | ((r->a0 + d32) & 0xFFFFu);
            r++;
        }
        if (be32(m + 4 * i) != w) return 0;
    }
    return 1;
}

/* The game says where it put each overlay (a word in its own data, per rec_slot); one is
 * taken only if the text in RDRAM is the overlay's, patched, from end to end. */
static int ov_discover(n64 *n, rec_priv *P, u32 v) {
    const rec_info *I = P->info;
    for (u32 s = 0; s < I->nslots; s++) {
        u32 sa = I->slots[s].addr & 0x1FFFFFFFu;
        if (sa + 4 > RDRAM_SIZE) continue;
        const rec_ovl *o = &I->ovls[I->slots[s].ovl];
        u32 w = be32(n->rdram + sa), L = 0;
        /* usually the load address; for the player it is how far the load moved the overlay */
        for (int t = 0; t < 2 && !L; t++) {
            u32 c = t ? w + o->vram : w;
            if ((c & 0xE0000000u) != 0x80000000u || (c & 3) || v < c || v - c >= o->size) continue;
            if ((c & 0x1FFFFFFFu) + o->size > RDRAM_SIZE) continue;
            if (ov_valid(n, o, c)) L = c;
        }
        if (!L) continue;
        /* anything it overlaps is stale */
        u32 a = L & 0x1FFFFFFFu;
        for (int i = 0; i < P->nreg; i++) {
            u32 b = P->reg[i].L & 0x1FFFFFFFu;
            if (a < b + P->reg[i].o->size && b < a + o->size) { ov_unreg(n, P, i); i--; }
        }
        if (P->nreg >= MAX_OVL) return 0;
        P->reg[P->nreg].o = o; P->reg[P->nreg].L = L; P->last = P->nreg++; P->gen++;
        for (u32 p = a >> 12; p <= (a + o->size - 1) >> 12; p++) P->ovpg[p] |= 1;
        n->rec.ovl_regs++;
        return 1;
    }
    return 0;
}

static const rec_block *find_oblock(n64 *n, rec_priv *P, u64 pc) {
    u32 v = (u32)pc;
    if (v < P->info->ovl_min || (v & 0xE0000000u) != 0x80000000u || (u64)(s64)(s32)v != pc) return NULL;
    u32 pa = v & 0x1FFFFFFFu;
    if (pa >= RDRAM_SIZE) return NULL;
    u32 p = pa >> 12;
    int hit = -1;
    if (P->ovpg[p] & 1) {
        int l = P->last;
        if (l < P->nreg && v - P->reg[l].L < P->reg[l].o->size) hit = l;
        else for (int i = 0; i < P->nreg; i++)
            if (v - P->reg[i].L < P->reg[i].o->size) { hit = i; break; }
    }
    if (hit < 0) {
        if (P->ovpg[p] & 2) return NULL;
        if (!ov_discover(n, P, v)) { P->ovpg[p] |= 2; n->rec.ovl_fails++; return NULL; }
        hit = P->last;
    }
    P->last = hit;
    const rec_ovl *o = P->reg[hit].o;
    u32 L = P->reg[hit].L, lv = v - L + o->vram;
    const rec_block *B = P->info->oblocks + o->first;
    u32 lo = 0, hi = o->nblocks;
    while (lo < hi) {
        u32 m = (lo + hi) >> 1;
        if (B[m].vaddr < lv) lo = m + 1; else hi = m;
    }
    if (lo >= o->nblocks || B[lo].vaddr != lv) return NULL;
    if ((v & 0xFFF) + B[lo].len > 0x1000) return NULL;     /* the interpreter stops at the page edge */
    n->rec.ovl_d = (u64)(s64)(s32)(L - o->vram);
    return &B[lo];
}

/* ── the dispatcher ── */

void (*rec_trace)(n64 *n);

void rec_run(n64 *n, u64 until) {
    vr4300 *c = &n->cpu;
    rec_priv *P = priv(n, 0);
    int native = n->rec.mode == 2 && P && P->info;
    vr4300_rec_begin(n);
    while (n->cycles < until && !n->halt[0]) {
        /* the boundary does something only for a Compare match or a pending, enabled interrupt */
        if (__builtin_expect(n->cycles >= c->cmp_cycle || (c->cop0[C0_CAUSE] & c->cop0[C0_STATUS] & 0xFF00), 0))
            vr4300_rec_boundary(n);
        if (__builtin_expect(rec_trace != NULL, 0)) rec_trace(n);
        if (native && !c->in_delay && c->mode == 0) {
            rec_fn fn = NULL;
            u32 ninsn = 0;
            int ob = 0;
            u32 v = (u32)c->pc;
            if (__builtin_expect((v & 0xE0000000u) == 0x80000000u && (u64)(s64)(s32)v == c->pc, 1)) {
                struct dc *e = &P->dc[(v >> 2) & (DC_ENTRIES - 1)];
                if (__builtin_expect(e->pc != v || e->gen != P->gen, 0)) {
                    e->pc = v; e->gen = P->gen;
                    e->sb = tab_block(P, v);
                    e->ob = NULL; e->ovl_d = 0;
                    if (!e->sb && P->info->novl) {
                        e->ob = find_oblock(n, P, c->pc);
                        e->ovl_d = n->rec.ovl_d;
                        e->gen = P->gen;            /* the lookup may have registered an overlay */
                    }
                    const rec_block *k = e->sb ? e->sb : e->ob;
                    e->fn = k ? k->fn : NULL; e->ninsn = k ? k->ninsn : 0;
                }
                if (e->sb) {
                    if (__builtin_expect(page_ok(n, P, e->sb, v) != NULL, 1)) { fn = e->fn; ninsn = e->ninsn; }
                    else if (P->info->novl) {
                        const rec_block *b = find_oblock(n, P, c->pc);
                        if (b) { fn = b->fn; ninsn = b->ninsn; ob = 1; }
                    }
                } else if (e->ob) {
                    fn = e->fn; ninsn = e->ninsn; ob = 1;
                    n->rec.ovl_d = e->ovl_d;
                }
            }
            if (fn) {
                if (n->rec.hooks_on && (((ob ? P->ofilter : P->filter) >> ((v >> 2) & 63)) & 1) && rec_hook_call(n, c->pc)) continue;
                u64 t0 = n->cycles * 2 + n->rec.hrem;
                fn(n);
                n->rec.native_insns += ninsn;
                if (ob) n->rec.ovl_insns += ninsn;
                u64 t1 = n->cycles * 2 + n->rec.hrem;
                n->rec.native_cycles += (t1 - t0) >> 1;
                /* the OS's idle loop, a branch to itself: go straight to where it would be when
                   something has to be looked at again, as if it had been run round and round */
                if (ninsn == 2 && (u32)c->pc == v && t1 > t0 && !(c->cop0[C0_CAUSE] & c->cop0[C0_STATUS] & 0xFF00) &&
                    (v & 0x1FFFFFFFu) < RDRAM_SIZE - 8 && be64(n->rdram + (v & 0x1FFFFFFFu)) == 0x1000FFFF00000000ull) {
                    u64 lim = until < c->cmp_cycle ? until : c->cmp_cycle, d = t1 - t0;
                    if (lim * 2 > t1) {
                        u64 k = (lim * 2 - t1 + d - 1) / d;
                        t1 += k * d;
                        n->cycles = t1 >> 1; n->rec.hrem = (u32)(t1 & 1);
                        n->rec.native_insns += 2 * k; n->rec.native_cycles += k * d >> 1;
                    }
                }
                continue;
            }
        }
        n->rec.interp_insns += vr4300_rec_block(n);
    }
    vr4300_rec_end(n);
}

/* ── hooks ── */

int rec_hook_add(n64 *n, u32 addr, const u32 *expect, int nexpect, rec_hook_fn fn, void *ctx, const char *name) {
    rec_priv *P = priv(n, 1);
    if (!P || P->nhk >= MAX_HOOKS || nexpect < 0 || nexpect > 4 || (addr & 3) || (addr & 0xE0000000u) != 0x80000000u) return -1;
    rec_hook *h = &P->hk[P->nhk++];
    memset(h, 0, sizeof *h);
    h->addr = addr; h->fn = fn; h->ctx = ctx; h->name = name; h->nexpect = nexpect;
    for (int i = 0; i < nexpect; i++) h->expect[i] = expect[i];
    P->filter |= 1ull << ((addr >> 2) & 63);
    u32 p = page_of(addr);
    if (p < NPAGES) n->rec.pgs[p] |= PG_HOOK;
    return 0;
}

int rec_hook_add_ovl(n64 *n, u32 addr, const u32 *expect, int nexpect, rec_hook_fn fn, void *ctx, const char *name) {
    if (rec_hook_add(n, addr, expect, nexpect, fn, ctx, name)) return -1;
    rec_priv *P = priv(n, 0);
    P->ofilter |= 1ull << ((addr >> 2) & 63);
    P->hk[P->nhk - 1].ovl = 1;
    return 0;
}

void rec_hook_first(n64 *n) {
    rec_priv *P = priv(n, 0);
    if (P && P->nhk) P->hk[P->nhk - 1].first = 1;
}

void rec_hooks_enable(n64 *n, int on) {
    rec_priv *P = priv(n, 0);
    n->rec.hooks_on = on && P && P->nhk;
}

u64 rec_hook_calls(n64 *n, u32 addr) {
    rec_priv *P = priv(n, 0);
    if (P) for (int i = 0; i < P->nhk; i++) if (P->hk[i].addr == addr) return P->hk[i].calls;
    return 0;
}

int rec_hooks_mismatched(n64 *n, const char **first) {
    rec_priv *P = priv(n, 0);
    int bad = 0;
    if (P) for (int i = 0; i < P->nhk; i++) {
        const rec_hook *h = &P->hk[i];
        u32 pa = h->addr & 0x1FFFFFFFu;
        if (h->ovl || pa + 16 > RDRAM_SIZE) continue;
        for (int k = 0; k < h->nexpect; k++)
            if (be32(n->rdram + pa + 4 * (u32)k) != h->expect[k]) {
                if (!bad++ && first) *first = h->name;
                break;
            }
    }
    return bad;
}

int rec_hook_call(n64 *n, u64 pc) {
    rec_priv *P = priv(n, 0);
    u32 a = (u32)pc;
    if (!P || !((P->filter >> ((a >> 2) & 63)) & 1) || (u64)(s64)(s32)a != pc) return 0;
    u32 pa = a & 0x1FFFFFFFu;
    if (pa + 16 > RDRAM_SIZE) return 0;
    for (int pass = 0; pass < 2; pass++)            /* the ones that go first, then the rest */
        for (int i = 0; i < P->nhk; i++) {
            rec_hook *h = &P->hk[i];
            if (h->addr != a || h->first == pass) continue;
            int k = 0;
            while (k < h->nexpect && be32(n->rdram + pa + 4 * (u32)k) == h->expect[k]) k++;
            if (k < h->nexpect) continue;
            h->calls++;
            n->rec.hook_calls++;
            n->cpu.pc = pc; n->cpu.next_pc = pc + 4; n->cpu.in_delay = 0;
            if (h->fn(n, h->ctx)) return 1;
        }
    return 0;
}

/* ── the hooks that come with a game ──
 * Keyed on the ROM header's game code and revision; every one lists the first words of the
 * function it expects, so a different build of the same game can't trip it. */

typedef struct builtin {
    const char *game; u8 rev;
    u32 addr;
    u32 expect[4]; int nexpect;
    const char *name;
} builtin;

/* A function the game calls often, just counted; it changes nothing. tools/n64rec/README.md says
 * how the address was found. */
static int count_only(n64 *n, void *ctx) { (void)n; (void)ctx; return 0; }

static const builtin BUILTINS[] = {
#include "rec_hooks.inc"
};

int rec_hooks_install_builtin(n64 *n) {
    if (!n->rom || n->rom_size < 0x40) return 0;
    char game[5] = { (char)n->rom[0x3B], (char)n->rom[0x3C], (char)n->rom[0x3D], (char)n->rom[0x3E], 0 };
    u8 rev = n->rom[0x3F];
    int cnt = 0;
    for (size_t i = 0; i < sizeof BUILTINS / sizeof BUILTINS[0]; i++) {
        const builtin *b = &BUILTINS[i];
        if (strcmp(b->game, game) || b->rev != rev) continue;
        if (rec_hook_add(n, b->addr, b->expect, b->nexpect, count_only, NULL, b->name) == 0) cnt++;
    }
    rec_hooks_enable(n, cnt > 0);
    return cnt;
}

/* ── widescreen ──
 * Ocarina of Time (GameCube US, CZLE revision 15, and N64 1.0, revision 0) and Majora's Mask
 * (N64 US, NZSE revision 0): the library's guPerspectiveF(mf, norm, fovy, aspect, near, far,
 * scale), at the addresses in WS below. With two integer arguments first, fovy and aspect come
 * in a2 and a3 as float bits. Every 3D view builds its projection through it with aspect
 * width / height, and the game's own visibility tests multiply by the matrix that results, so
 * widening the aspect here widens what is drawn and what is kept. The picture is still 320 wide;
 * the host stretches it to 16:9. */
static int ws_aspect(n64 *n, void *ctx) {
    if (!*(int *)ctx) return 0;
    u32 bits = (u32)n->cpu.gpr[7];
    float a; memcpy(&a, &bits, 4);
    if (a > 1.30f && a < 1.37f) {      /* a 4:3 view; anything else is not the world camera */
        a *= (16.0f / 9.0f) / (4.0f / 3.0f);
        memcpy(&bits, &a, 4);
        n->cpu.gpr[7] = (u64)(s64)(s32)bits;
    }
    return 0;
}

static const struct { char code[5]; u8 rev; u32 at; const char *name; } WS[] = {
    { "CZLE", 15, 0x800D0FD0u, "oot_gc_us_guPerspectiveF" },
    { "CZLE", 0, 0x800D0340u, "oot_n64_10_guPerspectiveF" },
    { "NZSE", 0, 0x8008AA50u, "mm_us_guPerspectiveF" },
};

int rec_widescreen(n64 *n, int on) {
    if (!n->rom || n->rom_size < 0x40) return 0;
    rec_priv *P = priv(n, 1);
    if (!P) return 0;
    int w = -1;
    for (int i = 0; i < (int)(sizeof WS / sizeof *WS); i++)
        if (memcmp(n->rom + 0x3B, WS[i].code, 4) == 0 && n->rom[0x3F] == WS[i].rev) w = i;
    if (on && w >= 0) {
        int have = 0;
        for (int i = 0; i < P->nhk; i++) if (P->hk[i].fn == ws_aspect) have = 1;
        if (!have) {
            static const u32 exp[4] = { 0x27BDFFD0u, 0x44867000u, 0xAFBF0014u, 0xAFA7003Cu };
            if (rec_hook_add(n, WS[w].at, exp, 4, ws_aspect, &P->ws, WS[w].name) != 0) return 0;
        }
        P->ws = 1;
        n->rec.hooks_on = 1;
        return 1;
    }
    P->ws = 0;
    return 0;
}
