/* The software rasterizer: clip, set up and fill triangles; the texture unit, TEV and the pixel
 * engine (alpha test, depth, blend, logic ops) run per pixel. See gx.h. */
#include "gc/gc.h"
#include <math.h>
#include <stdlib.h>
#include "n3ds/workers.h"

#define KEY_ZERO 72                                     /* key[KEY_ZERO] is always 0 */
#define NA 32                                           /* attributes: 8 colour channels, 8 x (s, t, q)/w */
#define AC 0                                            /* colour 0 RGBA, colour 1 RGBA (affine) */
#define AT 8

struct sv { float x, y, z, iw; float a[NA]; };

struct tevst {
    u8 ci[4], ai[4];
    u8 cbias, cscale, cclamp, cdest, csub;
    u8 abias, ascale, aclamp, adest, asub;
    u8 map, coord, texen, chan;
    u8 kc, ka, rsw, tsw;
    u8 cx[4][3], ax[4];                                 /* where each input lives in the flat input array */
    int kcol[3], kalpha;
    u8 kidx;                                            /* which texture sample (map, coord pair) this stage reads */
    u8 tin[4], rin[4];                                  /* where in the key the stage's texture and rasterized colour channels are */
};

struct rctx {
    gc *g;
    struct gx_state *x;
    int ox, oy;                                         /* EFB origin in the viewport's coordinates */
    int sx0, sy0, sx1, sy1;                             /* scissor, inclusive */
    int zen, zfunc, zupd, zearly;
    int ztop, zttype, zkey;                             /* Z texture: 0 off, 1 add, 2 replace; its format; where its sample is in the key */
    u32 ztbias;
    int blend, logic, cupd, aupd, dfac, sfac, bsub, lop, ca_en, ca;
    int acomp0, acomp1, aop, aref0, aref1;
    int ntev, nchan, ntex;
    int cull;
    int nat;                                            /* attributes in use: planes are computed up to here */
    u32 mapmask;
    u32 texmask;                                        /* texcoords some stage reads */
    int ssz[8], tsz[8];
    int swap[4][4];                                     /* swap tables: out channel <- in channel */
    struct tevst st[16];
    struct gx_tmap tm[8];
    int pf_alpha;
    int reg[16];                                        /* the TEV colour registers at setup */
    int w0[32];                                         /* the TEV's starting inputs: the registers, then 255, 128, 0 */
    int usecol, aterm;
    int nk; u8 kmap[16], kcoord[16];                    /* the distinct (map, coord) samples taken per pixel */
    int keyn;                                           /* ints in a pixel's TEV input key */
    int nal; u8 alist[NA];                              /* the attribute planes the TEV reads */
};

/* ── textures ── */

static inline int ext5(int v) { return (v << 3) | (v >> 2); }
static inline int ext6(int v) { return (v << 2) | (v >> 4); }
static inline int ext4(int v) { return v * 17; }
static inline int ext3(int v) { return (v << 5) | (v << 2) | (v >> 1); }

static void pal_entry(const struct rctx *c, const struct gx_tmap *t, u32 idx, int out[4]) {
    u32 e = c->g->tlut_mem[(t->tlut_off * 256 + idx) & 0x3FFFF];
    switch (t->tlut_fmt) {
    case 0: out[0] = out[1] = out[2] = e & 255; out[3] = e >> 8; break;
    case 1: out[0] = ext5(e >> 11); out[1] = ext6((e >> 5) & 63); out[2] = ext5(e & 31); out[3] = 255; break;
    default:
        if (e & 0x8000) { out[0] = ext5((e >> 10) & 31); out[1] = ext5((e >> 5) & 31); out[2] = ext5(e & 31); out[3] = 255; }
        else { out[3] = ext3((e >> 12) & 7); out[0] = ext4((e >> 8) & 15); out[1] = ext4((e >> 4) & 15); out[2] = ext4(e & 15); }
        break;
    }
}

static void fmt_block(u32 fmt, int *bw, int *bh, int *bytes) {
    switch (fmt) {
    case 0: case 8: case 0xE: *bw = 8; *bh = 8; *bytes = 32; break;                   /* I4, CI4, CMPR */
    case 1: case 2: case 9: *bw = 8; *bh = 4; *bytes = 32; break;                      /* I8, IA4, CI8 */
    case 6: *bw = 4; *bh = 4; *bytes = 64; break;
    default: *bw = 4; *bh = 4; *bytes = 32; break;
    }
}

static u32 level_off(u32 w, u32 h, u32 fmt, int lvl) {
    int bw, bh, by;
    fmt_block(fmt, &bw, &bh, &by);
    u32 off = 0;
    for (int l = 0; l < lvl; l++) {
        u32 lw = w >> l, lh = h >> l;
        if (!lw) lw = 1;
        if (!lh) lh = 1;
        off += ((lw + (u32)bw - 1) / (u32)bw) * ((lh + (u32)bh - 1) / (u32)bh) * (u32)by;
    }
    return off;
}

/* One texel as RGBA (0..255), from the level starting at base with dimensions lw x lh */
static void texel(const struct rctx *c, const struct gx_tmap *t, u32 base, u32 lw, u32 lh, int x, int y, int out[4]) {
    int bw, bh, by;
    fmt_block(t->fmt, &bw, &bh, &by);
    u32 bx = (u32)x / (u32)bw, byy = (u32)y / (u32)bh;
    u32 bpr = (lw + (u32)bw - 1) / (u32)bw;
    u32 a = base + (byy * bpr + bx) * (u32)by;
    int ix = x % bw, iy = y % bh;
    (void)lh;
    if (a + 64 > MEM1_SIZE) { out[0] = out[1] = out[2] = out[3] = 0; return; }
    const u8 *p = c->g->mem1 + a;
    switch (t->fmt) {
    case 0: { int n = (p[(iy * 8 + ix) >> 1] >> ((ix & 1) ? 0 : 4)) & 15; out[0] = out[1] = out[2] = out[3] = ext4(n); break; }
    case 1: out[0] = out[1] = out[2] = out[3] = p[iy * 8 + ix]; break;
    case 2: { int v = p[iy * 8 + ix]; out[0] = out[1] = out[2] = ext4(v & 15); out[3] = ext4(v >> 4); break; }
    case 3: { const u8 *q = p + (iy * 4 + ix) * 2; out[3] = q[0]; out[0] = out[1] = out[2] = q[1]; break; }
    case 4: { u32 v = be16(p + (iy * 4 + ix) * 2); out[0] = ext5(v >> 11); out[1] = ext6((v >> 5) & 63); out[2] = ext5(v & 31); out[3] = 255; break; }
    case 5: {
        u32 v = be16(p + (iy * 4 + ix) * 2);
        if (v & 0x8000) { out[0] = ext5((v >> 10) & 31); out[1] = ext5((v >> 5) & 31); out[2] = ext5(v & 31); out[3] = 255; }
        else { out[3] = ext3((v >> 12) & 7); out[0] = ext4((v >> 8) & 15); out[1] = ext4((v >> 4) & 15); out[2] = ext4(v & 15); }
        break;
    }
    case 6: { int o = (iy * 4 + ix) * 2; out[3] = p[o]; out[0] = p[o + 1]; out[1] = p[32 + o]; out[2] = p[32 + o + 1]; break; }
    case 8: pal_entry(c, t, (u32)((p[(iy * 8 + ix) >> 1] >> ((ix & 1) ? 0 : 4)) & 15), out); break;
    case 9: pal_entry(c, t, p[iy * 8 + ix], out); break;
    case 0xA: pal_entry(c, t, be16(p + (iy * 4 + ix) * 2) & 0x3FFF, out); break;
    case 0xE: {
        const u8 *sb = p + ((iy >> 2) * 2 + (ix >> 2)) * 8;
        u32 c0 = be16(sb), c1 = be16(sb + 2);
        int px = ix & 3, py = iy & 3;
        int sel = (sb[4 + py] >> (6 - px * 2)) & 3;
        int r0 = ext5(c0 >> 11), g0 = ext6((c0 >> 5) & 63), b0 = ext5(c0 & 31);
        int r1 = ext5(c1 >> 11), g1 = ext6((c1 >> 5) & 63), b1 = ext5(c1 & 31);
        out[3] = 255;
        if (sel == 0) { out[0] = r0; out[1] = g0; out[2] = b0; }
        else if (sel == 1) { out[0] = r1; out[1] = g1; out[2] = b1; }
        else if (c0 > c1) {
            int k = sel == 2 ? 5 : 3;                       /* (not the PC's thirds) */
            out[0] = (k * r0 + (8 - k) * r1) >> 3; out[1] = (k * g0 + (8 - k) * g1) >> 3; out[2] = (k * b0 + (8 - k) * b1) >> 3;
        } else {                                            /* (see-through keeps its colour, so cut-out edges don't go dark) */
            out[0] = (r0 + r1) / 2; out[1] = (g0 + g1) / 2; out[2] = (b0 + b1) / 2;
            if (sel == 3) out[3] = 0;
        }
        break;
    }
    default: out[0] = out[1] = out[2] = 255; out[3] = 255; break;
    }
}


/* ── the texture cache: every texture is decoded once to RGBA and sampled from there ── */

static inline int ifloor(float f) { int i = (int)f; return i - (f < (float)i); }

static inline int wrapc(int v, int n, u32 mode) {
    if (n <= 1) return 0;
    if (mode == 0) return v < 0 ? 0 : v >= n ? n - 1 : v;
    if (mode == 1) {
        if (!(n & (n - 1))) return v & (n - 1);
        v %= n; return v < 0 ? v + n : v;
    }
    int period = 2 * n;
    if (!(n & (n - 1))) v &= period - 1;               /* the same remainder, for a power of two */
    else {
        v %= period;
        if (v < 0) v += period;
    }
    return v >= n ? period - 1 - v : v;
}

static int ent_valid(const gc *g, const struct gx_texent *e) {
    if (!e->live) return 0;
    for (u32 p = e->pages_lo; p <= e->pages_hi; p++) if (g->pgstamp[p] >= e->built) return 0;
    return 1;
}

/* Decoded textures kept at most: enough for a frame's whole set, bounded so a game that
 * streams many large textures can't grow the cache without limit */
#define TEX_BUDGET ((size_t)192 << 20)

static void ent_free(gc *g, struct gx_texent *e) {
    for (int l = 0; l < 12; l++) {
        if (e->lv[l]) g->tex_bytes -= (size_t)e->lw[l] * e->lh[l] * 4;
        free(e->lv[l]); e->lv[l] = NULL;
    }
    e->live = 0;
}

static void ent_build(gc *g, struct gx_texent *e, const struct gx_tmap *t) {
    ent_free(g, e);
    e->addr = t->addr; e->w = t->w; e->h = t->h; e->fmt = t->fmt;
    e->tlut_fmt = t->tlut_fmt; e->tlut_hash = t->tlut_hash;
    e->nlev = (u32)t->nlev;
    struct rctx tmp;                                    /* texel() wants a context for the palette */
    tmp.g = g;
    u32 total = t->nlev > 1 ? level_off(t->w, t->h, t->fmt, t->nlev) : 0;
    int bw, bh, by;
    fmt_block(t->fmt, &bw, &bh, &by);
    {
        u32 lw = t->w, lh = t->h;
        u32 last = ((lw + (u32)bw - 1) / (u32)bw) * ((lh + (u32)bh - 1) / (u32)bh) * (u32)by;
        if (t->nlev <= 1) total = last;
        else {
            u32 w1 = t->w >> (t->nlev - 1), h1 = t->h >> (t->nlev - 1);
            if (!w1) w1 = 1;
            if (!h1) h1 = 1;
            total += ((w1 + (u32)bw - 1) / (u32)bw) * ((h1 + (u32)bh - 1) / (u32)bh) * (u32)by;
        }
    }
    u32 lo = t->addr, hi = t->addr + total + 64;
    if (hi > MEM1_SIZE) hi = MEM1_SIZE;
    e->pages_lo = lo >> 12;
    e->pages_hi = hi ? (hi - 1) >> 12 : 0;
    if (e->pages_hi < e->pages_lo) e->pages_hi = e->pages_lo;
    if (e->pages_hi >= (MEM1_SIZE >> 12)) e->pages_hi = (MEM1_SIZE >> 12) - 1;
    if (e->pages_lo > e->pages_hi) e->pages_lo = e->pages_hi;
    e->built = ++g->epoch;
    for (int l = 0; l < t->nlev && l < 12; l++) {
        u32 lw = t->w >> l, lh = t->h >> l;
        if (!lw) lw = 1;
        if (!lh) lh = 1;
        e->lw[l] = lw; e->lh[l] = lh;
        u32 *px = malloc((size_t)lw * lh * 4);
        e->lv[l] = px;
        if (!px) { e->nlev = (u32)l; break; }
        g->tex_bytes += (size_t)lw * lh * 4;
        u32 base = t->addr + t->lvoff[l];
        for (u32 y = 0; y < lh; y++)
            for (u32 x = 0; x < lw; x++) {
                int o[4];
                texel(&tmp, t, base, lw, lh, (int)x, (int)y, o);
                px[y * lw + x] = (u32)o[0] | (u32)o[1] << 8 | (u32)o[2] << 16 | (u32)o[3] << 24;
            }
    }
    if (e->nlev < 1) { ent_free(g, e); return; }
    e->live = 1;
}

static inline int ent_match(const struct gx_texent *e, const struct gx_tmap *t) {
    return e->live && e->addr == t->addr && e->w == t->w && e->h == t->h && e->fmt == t->fmt &&
           e->nlev == (u32)t->nlev && e->tlut_fmt == t->tlut_fmt && e->tlut_hash == t->tlut_hash;
}

struct gx_texent *gx_tex_get(gc *g, const struct gx_tmap *t) {
    u32 hk = ((t->addr >> 5) * 0x9E3779B1u ^ (t->w | t->h << 10 | t->fmt << 20) * 0x85EBCA77u ^ t->tlut_hash * 0xC2B2AE3Du) >> 20;
    struct gx_texent *e = &g->texc[g->texhint[hk]];
    if (ent_match(e, t)) {
        e->used = ++g->tex_clock;
        if (!ent_valid(g, e)) ent_build(g, e, t);
        return e->live ? e : NULL;
    }
    struct gx_texent *victim = &g->texc[0];
    for (int i = 0; i < GX_TEXC; i++) {
        e = &g->texc[i];
        if (ent_match(e, t)) {
            g->texhint[hk] = (u16)i;
            e->used = ++g->tex_clock;
            if (!ent_valid(g, e)) ent_build(g, e, t);
            return e->live ? e : NULL;
        }
        if (!e->live) { if (victim->live) victim = e; }
        else if (victim->live && e->used < victim->used) victim = e;
    }
    g->texhint[hk] = (u16)(victim - g->texc);
    ent_build(g, victim, t);
    victim->used = ++g->tex_clock;
    while (g->tex_bytes > TEX_BUDGET) {                  /* over budget: drop the least recently used */
        struct gx_texent *old = NULL;
        for (int i = 0; i < GX_TEXC; i++) {
            struct gx_texent *e = &g->texc[i];
            if (e->live && e != victim && (!old || e->used < old->used)) old = e;
        }
        if (!old) break;
        ent_free(g, old);
    }
    return victim->live ? victim : NULL;
}

void gx_cache_reset(gc *g) {
    for (int i = 0; i < GX_TEXC; i++) ent_free(g, &g->texc[i]);
    g->rc_ok = 0;
    g->xf_dirty = 1;
}

void gx_cache_free(gc *g) {
    if (g->rpool) { workers_free(g->rpool); g->rpool = NULL; }
    g->rpool_tried = 0;
    for (int i = 0; i < GX_TEXC; i++) ent_free(g, &g->texc[i]);
}

static inline void unpack(u32 p, int out[4]) {
    out[0] = (int)(p & 255); out[1] = (int)((p >> 8) & 255); out[2] = (int)((p >> 16) & 255); out[3] = (int)(p >> 24);
}

/* One level, nearest or bilinear, as a packed RGBA word (the 8.8 weights are exact, see below) */
static inline u32 sample_level(const struct gx_tmap *t, int lvl, float u, float v, int linear) {
    const struct gx_texent *e = t->e;
    int lw = (int)e->lw[lvl], lh = (int)e->lh[lvl];
    const u32 *px = e->lv[lvl];
    float k = 1.0f / (float)(1 << lvl);
    float su = u * k, sv = v * k;
    if (!linear) {
        int x = ifloor(su), y = ifloor(sv);
        if ((unsigned)x >= (unsigned)lw) x = wrapc(x, lw, t->wrap_s);
        if ((unsigned)y >= (unsigned)lh) y = wrapc(y, lh, t->wrap_t);
        return px[y * lw + x];
    }
    su -= 0.5f; sv -= 0.5f;
    int x0 = ifloor(su), y0 = ifloor(sv);
    int wx = (int)((su - (float)x0) * 256.0f), wy = (int)((sv - (float)y0) * 256.0f);
    int xa, xb, ya, yb;
    if ((unsigned)x0 < (unsigned)(lw - 1)) { xa = x0; xb = x0 + 1; }       /* inside: wrapping changes nothing */
    else { xa = wrapc(x0, lw, t->wrap_s); xb = wrapc(x0 + 1, lw, t->wrap_s); }
    if ((unsigned)y0 < (unsigned)(lh - 1)) { ya = y0; yb = y0 + 1; }
    else { ya = wrapc(y0, lh, t->wrap_t); yb = wrapc(y0 + 1, lh, t->wrap_t); }
    u32 p00 = px[ya * lw + xa], p10 = px[ya * lw + xb], p01 = px[yb * lw + xa], p11 = px[yb * lw + xb];
    /* Two channels at a time in one word: a lane holds at most 255 * 256, so none carries into the next */
    const u32 m = 0x00FF00FFu;
    u32 ix = (u32)(256 - wx), jx = (u32)wx, iy = (u32)(256 - wy), jy = (u32)wy;
    u32 te = (p00 & m) * ix + (p10 & m) * jx, be = (p01 & m) * ix + (p11 & m) * jx;
    u32 to = ((p00 >> 8) & m) * ix + ((p10 >> 8) & m) * jx, bo = ((p01 >> 8) & m) * ix + ((p11 >> 8) & m) * jx;
    u32 c0 = ((te & 0xFFFF) * iy + (be & 0xFFFF) * jy + 0x8000) >> 16;
    u32 c2 = ((te >> 16) * iy + (be >> 16) * jy + 0x8000) >> 16;
    u32 c1 = ((to & 0xFFFF) * iy + (bo & 0xFFFF) * jy + 0x8000) >> 16;
    u32 c3 = ((to >> 16) * iy + (bo >> 16) * jy + 0x8000) >> 16;
    return c0 | c1 << 8 | c2 << 16 | c3 << 24;
}

/* How a texture is sampled at one level of detail: one level, or two blended */
struct lodp { int l0, l1, w, lin, two; };

/* rho: the texel footprint per pixel, for the level of detail */
static inline void lod_plan(const struct gx_tmap *t, float rho, struct lodp *lp) {
    lp->l0 = 0; lp->l1 = 0; lp->w = 0; lp->two = 0;
    if (t->nlev <= 1 || !(t->minf == 1 || t->minf == 2 || t->minf == 5 || t->minf == 6)) {
        float lod = (t->nlev <= 1) ? 0.0f : (rho > 0 ? log2f(rho) : -16.0f) + (float)t->bias / 32.0f;
        if (lod <= 0 || t->nlev <= 1) lp->lin = (int)t->maglin;
        else lp->lin = t->minf >= 4;
        return;
    }
    float lod = (rho > 0 ? log2f(rho) : -16.0f) + (float)t->bias / 32.0f;
    int minlin = t->minf >= 4;
    if (lod <= 0) { lp->lin = (int)t->maglin; return; }
    lp->lin = minlin;
    float maxl = (float)(t->nlev - 1);
    if (lod > maxl) lod = maxl;
    int l0 = (int)lod;
    lp->l0 = l0;
    if (t->minf == 1 || t->minf == 5) return;
    int l1 = l0 + 1 < t->nlev ? l0 + 1 : l0;
    int w = (int)((lod - (float)l0) * 256.0f);
    if (w == 0) return;                                 /* (a * 256 + b * 0) >> 8 is a */
    lp->l1 = l1; lp->w = w; lp->two = 1;
}

static inline void sample_lp(const struct gx_tmap *t, const struct lodp *lp, float u, float v, int out[4]) {
    u32 a = sample_level(t, lp->l0, u, v, lp->lin);
    if (!lp->two) {
        out[0] = (int)(a & 255); out[1] = (int)((a >> 8) & 255); out[2] = (int)((a >> 16) & 255); out[3] = (int)(a >> 24);
        return;
    }
    u32 b = sample_level(t, lp->l1, u, v, lp->lin);
    int w = lp->w;
    for (int i = 0; i < 4; i++) out[i] = (int)((((a >> (8 * i)) & 255) * (u32)(256 - w) + ((b >> (8 * i)) & 255) * (u32)w) >> 8);
}

/* The palette entries a texture can use, boiled down to a number: a game can load the same
 * palettes over and over, and many textures share the palette memory */
static void pal_hash(const gc *g, struct gx_tmap *t) {
    t->tlut_hash = 0;
    if (t->fmt < 8 || t->fmt > 10) return;
    u32 n = t->fmt == 8 ? 16 : t->fmt == 9 ? 256 : 16384, h = 0x811C9DC5u;
    for (u32 i = 0; i < n; i++) h = (h ^ g->tlut_mem[(t->tlut_off * 256 + i) & 0x3FFFF]) * 0x01000193u;
    t->tlut_hash = h | 1;
}

void gx_tmap_get(gc *g, int m, struct gx_tmap *t) {
    const struct gx_state *x = &g->gx;
    u32 m0, m1, i0, i3, tl2;
    if (m < 4) { m0 = x->bp[0x80 + m]; m1 = x->bp[0x84 + m]; i0 = x->bp[0x88 + m]; i3 = x->bp[0x94 + m]; tl2 = x->bp[0x98 + m]; }
    else { m0 = x->bp[0xA0 + m - 4]; m1 = x->bp[0xA4 + m - 4]; i0 = x->bp[0xA8 + m - 4]; i3 = x->bp[0xB4 + m - 4]; tl2 = x->bp[0xB8 + m - 4]; }
    t->addr = (i3 & 0x1FFFFF) << 5;
    t->w = (i0 & 0x3FF) + 1; t->h = ((i0 >> 10) & 0x3FF) + 1; t->fmt = (i0 >> 20) & 15;
    t->wrap_s = m0 & 3; t->wrap_t = (m0 >> 2) & 3; t->maglin = (m0 >> 4) & 1; t->minf = (m0 >> 5) & 7;
    t->bias = (s8)((m0 >> 9) & 255);
    t->minlod = (int)(m1 & 255); t->maxlod = (int)((m1 >> 8) & 255);
    t->tlut_off = tl2 & 0x3FF; t->tlut_fmt = (tl2 >> 10) & 3;
    int full = 1;
    for (u32 d = t->w > t->h ? t->w : t->h; d > 1; d >>= 1) full++;
    int lim = t->maxlod / 16 + 1;
    t->nlev = lim < full ? lim : full;
    if (t->nlev < 1) t->nlev = 1;
    for (int l = 0; l < t->nlev && l < 12; l++) t->lvoff[l] = level_off(t->w, t->h, t->fmt, l);
    pal_hash(g, t);
}

/* Brings the texture maps this draw reads up to date: re-decodes what was written to since */
static void ctx_textures(gc *g, struct gx_tmap *tm, u32 mapmask) {
    for (int m = 0; m < 8; m++) {
        if (!(mapmask & (1u << m))) continue;
        struct gx_tmap *t = &tm[m];
        pal_hash(g, t);
        struct gx_texent *e = t->e;
        if (e && ent_match(e, t) && ent_valid(g, e)) e->used = ++g->tex_clock;
        else t->e = gx_tex_get(g, t);
    }
}

/* ── per-draw setup ── */

static void kcolor(const struct rctx *c, int sel, int out[3]);
static int kalpha(const struct rctx *c, int sel);

static void setup_ctx(gc *g, struct rctx *c) {
    struct gx_state *x = &g->gx;
    memset(c, 0, sizeof *c);
    c->g = g; c->x = x;
    u32 off = x->bp[0x59];
    c->ox = off ? (int)(off & 0x3FF) * 2 : 342;
    c->oy = off ? (int)((off >> 10) & 0x3FF) * 2 : 342;
    u32 tl = x->bp[0x20], br = x->bp[0x21];
    c->sx0 = (int)((tl >> 12) & 0x7FF) - c->ox; c->sy0 = (int)(tl & 0x7FF) - c->oy;
    c->sx1 = (int)((br >> 12) & 0x7FF) - c->ox; c->sy1 = (int)(br & 0x7FF) - c->oy;
    if (c->sx0 < 0) c->sx0 = 0;
    if (c->sy0 < 0) c->sy0 = 0;
    if (c->sx1 >= GX_EFB_W) c->sx1 = GX_EFB_W - 1;
    if (c->sy1 >= GX_EFB_H) c->sy1 = GX_EFB_H - 1;
    u32 zm = x->bp[0x40];
    c->zen = zm & 1; c->zfunc = (zm >> 1) & 7; c->zupd = (zm >> 4) & 1;
    c->zearly = (x->bp[0x43] >> 6) & 1;
    c->pf_alpha = (x->bp[0x43] & 7) == 1 || (x->bp[0x43] & 7) == 4;
    u32 cm = x->bp[0x41];
    c->blend = cm & 1; c->logic = (cm >> 1) & 1; c->cupd = (cm >> 3) & 1; c->aupd = (cm >> 4) & 1;
    c->dfac = (cm >> 5) & 7; c->sfac = (cm >> 8) & 7; c->bsub = (cm >> 11) & 1; c->lop = (cm >> 12) & 15;
    c->ca_en = (x->bp[0x42] >> 8) & 1; c->ca = x->bp[0x42] & 255;
    u32 ac = x->bp[0xF3];
    c->aref0 = ac & 255; c->aref1 = (ac >> 8) & 255; c->acomp0 = (ac >> 16) & 7; c->acomp1 = (ac >> 19) & 7; c->aop = (ac >> 22) & 3;
    u32 gm = x->bp[0x00];
    c->ntex = gm & 15; c->nchan = (gm >> 4) & 7; c->ntev = (int)((gm >> 10) & 15) + 1; c->cull = (gm >> 14) & 3;
    for (int i = 0; i < 8; i++) {
        c->ssz[i] = (int)(x->bp[0x30 + 2 * i] & 0xFFFF) + 1;
        c->tsz[i] = (int)(x->bp[0x31 + 2 * i] & 0xFFFF) + 1;
    }
    for (int s = 0; s < 4; s++) {
        u32 r0 = x->bp[0xF6 + 2 * s], r1 = x->bp[0xF7 + 2 * s];
        c->swap[s][0] = r0 & 3; c->swap[s][1] = (r0 >> 2) & 3; c->swap[s][2] = r1 & 3; c->swap[s][3] = (r1 >> 2) & 3;
    }
    for (int i = 0; i < c->ntev; i++) {
        struct tevst *s = &c->st[i];
        u32 ce = x->bp[0xC0 + 2 * i], ae = x->bp[0xC1 + 2 * i];
        s->ci[3] = ce & 15; s->ci[2] = (ce >> 4) & 15; s->ci[1] = (ce >> 8) & 15; s->ci[0] = (ce >> 12) & 15;   /* a b c d */
        s->cbias = (ce >> 16) & 3; s->csub = (ce >> 18) & 1; s->cclamp = (ce >> 19) & 1; s->cscale = (ce >> 20) & 3; s->cdest = (ce >> 22) & 3;
        s->ai[3] = (ae >> 4) & 7; s->ai[2] = (ae >> 7) & 7; s->ai[1] = (ae >> 10) & 7; s->ai[0] = (ae >> 13) & 7;
        s->abias = (ae >> 16) & 3; s->asub = (ae >> 18) & 1; s->aclamp = (ae >> 19) & 1; s->ascale = (ae >> 20) & 3; s->adest = (ae >> 22) & 3;
        s->rsw = ae & 3; s->tsw = (ae >> 2) & 3;
        u32 ro = x->bp[0x28 + (i >> 1)], ks = x->bp[0xF6 + (i >> 1)];
        if (i & 1) {
            s->map = (ro >> 12) & 7; s->coord = (ro >> 15) & 7; s->texen = (ro >> 18) & 1; s->chan = (ro >> 19) & 7;
            s->kc = (ks >> 14) & 31; s->ka = (ks >> 19) & 31;
        } else {
            s->map = ro & 7; s->coord = (ro >> 3) & 7; s->texen = (ro >> 6) & 1; s->chan = (ro >> 7) & 7;
            s->kc = (ks >> 4) & 31; s->ka = (ks >> 9) & 31;
        }
        if (s->texen) { c->texmask |= 1u << s->coord; c->mapmask |= 1u << s->map; }
    }
    for (int m = 0; m < 8; m++) {
        if (!(c->mapmask & (1u << m))) continue;
        gx_tmap_get(g, m, &c->tm[m]);
    }
    c->nat = AT + 3 * c->ntex;
    if (c->nat > NA) c->nat = NA;
    for (int r = 0; r < 4; r++) for (int i = 0; i < 4; i++) c->reg[r * 4 + i] = x->tevreg[r][i];
    for (int i = 0; i < c->ntev; i++) {
        struct tevst *s = &c->st[i];
        for (int k = 0; k < 4; k++) {
            static const u8 cmap[16][2] = {{0,0},{3,1},{4,0},{7,1},{8,0},{11,1},{12,0},{15,1},{16,0},{19,1},{20,0},{23,1},{24,1},{25,1},{27,0},{26,1}};
            for (int ch = 0; ch < 3; ch++) s->cx[k][ch] = (u8)(cmap[s->ci[k]][1] ? cmap[s->ci[k]][0] : cmap[s->ci[k]][0] + ch);
            static const u8 amap[8] = {3, 7, 11, 15, 19, 23, 30, 26};
            s->ax[k] = amap[s->ai[k]];
        }
        kcolor(c, s->kc, s->kcol);
        s->kalpha = kalpha(c, s->ka);
        if (s->texen) {
            int k = 0;
            for (; k < c->nk; k++) if (c->kmap[k] == s->map && c->kcoord[k] == s->coord) break;
            if (k == c->nk) { c->kmap[k] = s->map; c->kcoord[k] = s->coord; c->nk++; }
            s->kidx = (u8)k;
        }
        if (s->chan == 0) c->usecol |= 1;
        if (s->chan == 1) c->usecol |= 2;
    }
    for (int i = 0; i < c->ntev; i++) {
        struct tevst *s = &c->st[i];
        for (int k = 0; k < 4; k++) {
            s->tin[k] = s->texen ? (u8)(8 + 4 * s->kidx + c->swap[s->tsw][k]) : KEY_ZERO;
            s->rin[k] = s->chan < 2 ? (u8)(4 * s->chan + c->swap[s->rsw][k]) : KEY_ZERO;
        }
    }
    memset(c->w0, 0, sizeof c->w0);
    memcpy(c->w0, c->reg, sizeof c->reg);
    c->w0[24] = 255; c->w0[25] = 128;
    c->keyn = 8 + 4 * c->nk;
    /* A Z texture: the last texture sample the TEV takes gives the pixel's depth */
    c->ztop = (x->bp[0xF5] >> 2) & 3; c->zttype = x->bp[0xF5] & 3; c->ztbias = x->bp[0xF4] & 0xFFFFFF;
    if (c->ztop == 3 || !c->nk) c->ztop = 0;
    if (c->ztop) {
        for (int i = 0; i < c->ntev; i++) if (c->st[i].texen) c->zkey = 8 + 4 * c->st[i].kidx;
        c->zearly = 0;                                  /* the depth isn't known any sooner */
    }
    c->nal = 0;
    for (int k = 0; k < 4; k++) if (c->usecol & 1) c->alist[c->nal++] = (u8)(AC + k);
    for (int k = 4; k < 8; k++) if (c->usecol & 2) c->alist[c->nal++] = (u8)(AC + k);
    for (int co = 0; co < 8; co++) if (c->texmask & (1u << co) && AT + co * 3 + 2 < NA)
        for (int j = 0; j < 3; j++) c->alist[c->nal++] = (u8)(AT + co * 3 + j);
    c->aterm = !((c->aop == 0 && c->acomp0 == 7 && c->acomp1 == 7) || (c->aop == 1 && (c->acomp0 == 7 || c->acomp1 == 7)));
}

/* ── the pixel pipeline ── */

static const int kfrac[8] = {255, 224, 192, 160, 128, 96, 64, 32};

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void kcolor(const struct rctx *c, int sel, int out[3]) {
    if (sel < 8) { out[0] = out[1] = out[2] = kfrac[sel]; return; }
    if (sel >= 12 && sel < 16) { const s16 *k = c->x->tevk[sel - 12]; out[0] = k[0]; out[1] = k[1]; out[2] = k[2]; return; }
    if (sel >= 16) {
        int k = (sel - 16) & 3, ch = ((sel - 16) >> 2) & 3;
        out[0] = out[1] = out[2] = c->x->tevk[k][ch];
        return;
    }
    out[0] = out[1] = out[2] = 255;
}
static int kalpha(const struct rctx *c, int sel) {
    if (sel < 8) return kfrac[sel];
    if (sel >= 16) return c->x->tevk[(sel - 16) & 3][((sel - 16) >> 2) & 3];
    return 255;
}

static inline int tev_lerp(int a, int b, int cc) { return ((a << 8) + (b - a) * (cc + (cc >> 7)) + 0x80) >> 8; }

static inline int apply_scale(int v, int sc) {
    switch (sc) { case 0: return v; case 1: return v * 2; case 2: return v * 4; default: return v >> 1; }
}

/* The TEV works in two steps so that a run of identical pixels is shaded once: the inputs
 * (the interpolated colours, rounded, and the texture samples, built in fill_rows) go into a
 * key, tev_eval turns that into the colour. Inputs live in one flat array: 0..15 the four colour
 * registers, 16..19 the texture, 20..23 the rasterized colour, 24 255, 25 128, 26 0,
 * 27..29 the stage's konstant colour, 30 its konstant alpha. */

/* the texel footprint per pixel, from the plane slopes */
static inline float footprint(const struct rctx *c, const float *gx_, const float *gy_, unsigned co,
                              float as, float bt, float aq, float iq) {
    const float *gxp = gx_ + AT + co * 3, *gyp = gy_ + AT + co * 3;
    float inv = iq * iq;
    float dudx = ((gxp[0] * aq - as * gxp[2]) * inv) * (float)c->ssz[co];
    float dvdx = ((gxp[1] * aq - bt * gxp[2]) * inv) * (float)c->tsz[co];
    float dudy = ((gyp[0] * aq - as * gyp[2]) * inv) * (float)c->ssz[co];
    float dvdy = ((gyp[1] * aq - bt * gyp[2]) * inv) * (float)c->tsz[co];
    float rx = dudx * dudx + dvdx * dvdx, ry = dudy * dudy + dvdy * dvdy;
    return sqrtf(rx > ry ? rx : ry);
}

/* How one texture sample of a triangle is found. Whatever doesn't change across the triangle is
 * worked out once, with the very same operations the per-pixel path would use. */
struct tplan {
    const struct gx_tmap *t;
    int mode;                                           /* 0 fixed in the key, 1 q is constant, 2 the general case */
    unsigned co;
    int si, ti, qi;                                     /* the s, t and q planes */
    float ssz, tsz, iq;
    struct lodp lp;
};

static inline void tev_eval(const struct rctx *c, const int *key, int res[4]) {
    int w[32];
    memcpy(w, c->w0, sizeof w);
    for (int si = 0; si < c->ntev; si++) {
        const struct tevst *s = &c->st[si];
        w[16] = key[s->tin[0]]; w[17] = key[s->tin[1]]; w[18] = key[s->tin[2]]; w[19] = key[s->tin[3]];
        w[20] = key[s->rin[0]]; w[21] = key[s->rin[1]]; w[22] = key[s->rin[2]]; w[23] = key[s->rin[3]];
        w[27] = s->kcol[0]; w[28] = s->kcol[1]; w[29] = s->kcol[2]; w[30] = s->kalpha;

        int in[4][3];
        for (int k = 0; k < 4; k++) { in[k][0] = w[s->cx[k][0]]; in[k][1] = w[s->cx[k][1]]; in[k][2] = w[s->cx[k][2]]; }
        int out[3];
        if (s->cbias == 3) {
            int op = (s->cscale << 1) | s->csub;
            for (int i = 0; i < 3; i++) {
                int a = in[0][i] & 255, b = in[1][i] & 255, cmp;
                if (op < 6) {
                    u32 av, bv;
                    int gt = op & 1 ? 0 : 1;
                    if (op < 2) { av = (u32)(in[0][0] & 255); bv = (u32)(in[1][0] & 255); }
                    else if (op < 4) { av = (u32)((in[0][1] & 255) << 8 | (in[0][0] & 255)); bv = (u32)((in[1][1] & 255) << 8 | (in[1][0] & 255)); }
                    else { av = (u32)((in[0][2] & 255) << 16 | (in[0][1] & 255) << 8 | (in[0][0] & 255)); bv = (u32)((in[1][2] & 255) << 16 | (in[1][1] & 255) << 8 | (in[1][0] & 255)); }
                    cmp = gt ? av > bv : av == bv;
                } else cmp = (op & 1) ? a == b : a > b;
                out[i] = in[3][i] + (cmp ? (in[2][i] & 255) : 0);
            }
        } else {
            static const int bias[4] = {0, 128, -128, 0};
            int bi = bias[s->cbias];
            for (int i = 0; i < 3; i++) {
                int l = tev_lerp(in[0][i] & 255, in[1][i] & 255, in[2][i] & 255);
                int d = clampi(in[3][i], -1024, 1023);
                int v = (s->csub ? d - l : d + l) + bi;
                out[i] = apply_scale(v, s->cscale);
            }
        }
        for (int i = 0; i < 3; i++) out[i] = s->cclamp ? clampi(out[i], 0, 255) : clampi(out[i], -1024, 1023);

        int ain[4];
        for (int k = 0; k < 4; k++) ain[k] = w[s->ax[k]];
        int ao;
        if (s->abias == 3) {
            int op = (s->ascale << 1) | s->asub;
            int cmp = (op & 1) ? (ain[0] & 255) == (ain[1] & 255) : (ain[0] & 255) > (ain[1] & 255);
            ao = ain[3] + (cmp ? (ain[2] & 255) : 0);
        } else {
            static const int bias[4] = {0, 128, -128, 0};
            int l = tev_lerp(ain[0] & 255, ain[1] & 255, ain[2] & 255);
            int d = clampi(ain[3], -1024, 1023);
            int v = (s->asub ? d - l : d + l) + bias[s->abias];
            ao = apply_scale(v, s->ascale);
        }
        ao = s->aclamp ? clampi(ao, 0, 255) : clampi(ao, -1024, 1023);
        w[s->cdest * 4] = out[0]; w[s->cdest * 4 + 1] = out[1]; w[s->cdest * 4 + 2] = out[2];
        w[s->adest * 4 + 3] = ao;
    }
    /* what the last stage made, whichever register it went to; unclamped, it wraps */
    const struct tevst *s = &c->st[c->ntev - 1];
    for (int i = 0; i < 4; i++) res[i] = w[(i < 3 ? s->cdest : s->adest) * 4 + i] & 255;
}

static inline int cmp_op(int op, int a, int b) {
    switch (op) {
    case 0: return 0;
    case 1: return a < b;
    case 2: return a == b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a != b;
    case 6: return a >= b;
    default: return 1;
    }
}

static inline int zcmp(int f, u32 z, u32 old) {
    switch (f) {
    case 0: return 0;
    case 1: return z < old;
    case 2: return z == old;
    case 3: return z <= old;
    case 4: return z > old;
    case 5: return z != old;
    case 6: return z >= old;
    default: return 1;
    }
}

static inline int bfactor(int f, int sc, int sa, int dc, int da, int is_dst) {
    switch (f) {
    case 0: return 0;
    case 1: return 255;
    case 2: return is_dst ? sc : dc;
    case 3: return 255 - (is_dst ? sc : dc);
    case 4: return sa;
    case 5: return 255 - sa;
    case 6: return da;
    default: return 255 - da;
    }
}

static u32 logic_op(int op, u32 s, u32 d) {
    switch (op) {
    case 0: return 0;
    case 1: return s & d;
    case 2: return s & ~d;
    case 3: return s;
    case 4: return ~s & d;
    case 5: return d;
    case 6: return s ^ d;
    case 7: return s | d;
    case 8: return ~(s | d);
    case 9: return ~(s ^ d);
    case 10: return ~d;
    case 11: return s | ~d;
    case 12: return ~s;
    case 13: return ~s | d;
    case 14: return ~(s & d);
    default: return 0xFFFFFFFFu;
    }
}


/* ── triangle fill ── */

struct rows {
    const struct rctx *c;
    gc *g;
    int x0, x1;
    float ax, ay, zg0, zgx, zgy;
    float pl[NA], pgx[NA], pgy[NA];
    s64 ex[3], ey[3], e0[3], thr[3];                    /* e0: at row y0 */
    int y0;
};

/* The pixels of rows ya..yb. Rows are independent (each pixel only touches its own EFB slot),
 * so any split into bands gives the same picture. */
static void fill_rows(const struct rows *r, int ya, int yb) {
    const struct rctx *c = r->c;
    gc *g = r->g;
    const int x0 = r->x0, x1 = r->x1;
    const float ax = r->ax, ay = r->ay, zg0 = r->zg0, zgx = r->zgx, zgy = r->zgy;
    const float *pl = r->pl, *pgx = r->pgx, *pgy = r->pgy;
    const s64 *ex = r->ex, *ey = r->ey, *thr = r->thr;
    s64 e0[3];
    for (int i = 0; i < 3; i++) e0[i] = r->e0[i] + (s64)(ya - r->y0) * ey[i];

    const int zen = c->zen, zearly = c->zen && c->zearly, zlate = c->zen && !c->zearly, zupd = c->zupd, zfunc = c->zfunc;
    const int blend = c->blend, logic = c->logic, bsub = c->bsub, sfac = c->sfac, dfac = c->dfac;
    const int aterm = c->aterm;                         /* the alpha test can reject something */
    u32 keep = 0;
    if (!c->cupd) keep |= 0x00FFFFFFu;
    if (!c->aupd) keep |= 0xFF000000u;
    const u32 caf = c->ca_en ? (u32)c->ca << 24 : 0;

    /* What a pixel's attributes need, per triangle: a plane with no slope is the same everywhere
     * (the plane's constant, up to the sign of a zero), so it is evaluated once; the others are
     * stepped per pixel in the same order as the plane equation, with the row's part hoisted. */
    float at[NA];
    int key[KEY_ZERO + 1], pkey[KEY_ZERO + 1], res[4], pres[4] = {0, 0, 0, 0};
    const int keyn = c->keyn;
    memset(key, 0, sizeof key);
    unsigned need = 0, flat = 0;                        /* bit k: plane k is read / has no slope */
    for (int j = 0; j < c->nal; j++) {
        int k = c->alist[j];
        need |= 1u << k;
        if (pgx[k] == 0 && pgy[k] == 0) { flat |= 1u << k; at[k] = pl[k]; }
    }
    unsigned vary = 0;                                  /* planes stepped per pixel */
    int cvar[8], ncv = 0;                               /* colour channels that vary */
    for (int i = 0; i < 8; i++) {
        if (!(c->usecol & (1 << (i >> 2)))) continue;
        if (flat >> (AC + i) & 1) key[i] = clampi((int)(at[AC + i] + 0.5f), 0, 255);
        else { cvar[ncv++] = i; vary |= 1u << (AC + i); }
    }
    struct tplan tp[16];
    int tvar[16], ntv = 0;                              /* samples that change per pixel */
    for (int k = 0; k < c->nk; k++) {
        struct tplan *p = &tp[k];
        const struct gx_tmap *t = &c->tm[c->kmap[k]];
        unsigned co = c->kcoord[k];
        int *sm = key + 8 + 4 * k;
        p->t = t; p->co = co; p->mode = 0;
        p->si = AT + co * 3; p->ti = p->si + 1; p->qi = p->si + 2;
        p->ssz = (float)c->ssz[co]; p->tsz = (float)c->tsz[co];
        if (!t->e) continue;
        int sflat = flat >> p->si & 1, tflat = flat >> p->ti & 1;
        if (flat >> p->qi & 1) {
            float aq = pl[p->qi];
            if (aq == 0) continue;
            float iq = 1.0f / aq;
            p->iq = iq;
            if (sflat && tflat) {                       /* the same texel everywhere */
                float as = pl[p->si], bt = pl[p->ti];
                float u = as * iq * p->ssz, v = bt * iq * p->tsz;
                float rho = t->nlev > 1 ? footprint(c, pgx, pgy, co, as, bt, aq, iq) : 0;
                lod_plan(t, rho, &p->lp);
                sample_lp(t, &p->lp, u, v, sm);
                continue;
            }
            /* The footprint only reads s and t through a product with the slope of q, which is zero:
             * it doesn't depend on the pixel while s and t stay finite. */
            double bs = fabs((double)pl[p->si]) + fabs((double)pgx[p->si]) * 1e5 + fabs((double)pgy[p->si]) * 1e5;
            double bt2 = fabs((double)pl[p->ti]) + fabs((double)pgx[p->ti]) * 1e5 + fabs((double)pgy[p->ti]) * 1e5;
            if (bs < 1e30 && bt2 < 1e30) {              /* (a NaN fails both) */
                float rho = t->nlev > 1 ? footprint(c, pgx, pgy, co, 0.0f, 0.0f, aq, iq) : 0;
                lod_plan(t, rho, &p->lp);
                p->mode = 1;
                if (!sflat) vary |= 1u << p->si;
                if (!tflat) vary |= 1u << p->ti;
                tvar[ntv++] = k;
                continue;
            }
        }
        p->mode = 2;
        vary |= need & ~flat & (7u << p->si);
        tvar[ntv++] = k;
    }
    int vl[NA], nv = 0;
    for (int k = 0; k < NA; k++) if (vary >> k & 1) vl[nv++] = k;
    const int tevconst = !ncv && !ntv;                  /* every pixel gets the same TEV inputs */
    int cres[4] = {0, 0, 0, 0};
    if (tevconst) {
        tev_eval(c, key, cres);
        if (aterm && !zearly) {
            int r0 = cmp_op(c->acomp0, cres[3], c->aref0), r1 = cmp_op(c->acomp1, cres[3], c->aref1), ok;
            switch (c->aop) { case 0: ok = r0 && r1; break; case 1: ok = r0 || r1; break; case 2: ok = r0 != r1; break; default: ok = r0 == r1; break; }
            if (!ok) return;                            /* nothing of this triangle can pass */
        }
    }
    memset(pkey, 0x7F, sizeof pkey);                    /* matches nothing */
    float rowy[NA];
    for (int y = ya; y <= yb; y++) {
        s64 lo = 0, hi = x1 - x0;
        for (int i = 0; i < 3 && lo <= hi; i++) {       /* the span inside all three edges, exactly */
            s64 num = e0[i] - thr[i];
            if (ex[i] == 0) { if (num < 0) lo = hi + 1; }
            else if (ex[i] > 0) { if (num < 0) { s64 need_ = (-num + ex[i] - 1) / ex[i]; if (need_ > lo) lo = need_; } }
            else { if (num < 0) lo = hi + 1; else { s64 m = num / -ex[i]; if (m < hi) hi = m; } }
        }
        const float py = (float)y + 0.5f - ay;
        const float zrow = zgy * py;
        for (int j = 0; j < nv; j++) rowy[j] = pgy[vl[j]] * py;
        for (s64 xi = lo; xi <= hi; xi++) {
            int x = x0 + (int)xi;
            float px = (float)x + 0.5f - ax;
            int idx = y * GX_EFB_W + x;
            u32 z = 0;
            if (zen) {
                float zf = zg0 + zgx * px + zrow;
                z = zf <= 0 ? 0 : zf >= 16777215.0f ? 0xFFFFFFu : (u32)zf;
                if (zearly) {
                    if (!zcmp(zfunc, z, g->efb_z[idx] & 0xFFFFFF)) continue;
                    if (zupd) g->efb_z[idx] = z;
                }
            }
            if (tevconst) { res[0] = cres[0]; res[1] = cres[1]; res[2] = cres[2]; res[3] = cres[3]; }
            else {
                for (int j = 0; j < nv; j++) { int k = vl[j]; at[k] = pl[k] + pgx[k] * px + rowy[j]; }
                for (int j = 0; j < ncv; j++) { int i = cvar[j]; key[i] = clampi((int)(at[AC + i] + 0.5f), 0, 255); }
                for (int j = 0; j < ntv; j++) {
                    int k = tvar[j];
                    const struct tplan *p = &tp[k];
                    int *sm = key + 8 + 4 * k;
                    if (p->mode == 1) {
                        float u = at[p->si] * p->iq * p->ssz, v = at[p->ti] * p->iq * p->tsz;
                        sample_lp(p->t, &p->lp, u, v, sm);
                    } else {
                        sm[0] = sm[1] = sm[2] = sm[3] = 0;
                        float aq = at[p->qi];
                        if (aq != 0) {
                            float as = at[p->si], bt = at[p->ti];
                            float iq = 1.0f / aq;
                            float u = as * iq * p->ssz, v = bt * iq * p->tsz;
                            float rho = p->t->nlev > 1 ? footprint(c, pgx, pgy, p->co, as, bt, aq, iq) : 0;
                            struct lodp lp;
                            lod_plan(p->t, rho, &lp);
                            sample_lp(p->t, &lp, u, v, sm);
                        }
                    }
                }
                int same = 1;
                for (int ki = 0; ki < keyn; ki++) if (key[ki] != pkey[ki]) { same = 0; break; }
                if (!same) {
                    tev_eval(c, key, res);
                    for (int ki = 0; ki < keyn; ki++) pkey[ki] = key[ki];
                    pres[0] = res[0]; pres[1] = res[1]; pres[2] = res[2]; pres[3] = res[3];
                } else { res[0] = pres[0]; res[1] = pres[1]; res[2] = pres[2]; res[3] = pres[3]; }
            }
            if (aterm) {
                int r0 = cmp_op(c->acomp0, res[3], c->aref0), r1 = cmp_op(c->acomp1, res[3], c->aref1), ok;
                switch (c->aop) { case 0: ok = r0 && r1; break; case 1: ok = r0 || r1; break; case 2: ok = r0 != r1; break; default: ok = r0 == r1; break; }
                if (!ok) continue;
            }
            if (zlate) {
                if (c->ztop) {
                    const int *zs = key + c->zkey;
                    u32 tz = c->zttype == 0 ? (u32)zs[3] : c->zttype == 1 ? (u32)(zs[3] << 8 | zs[0]) : (u32)(zs[0] << 16 | zs[1] << 8 | zs[2]);
                    z = (tz + c->ztbias + (c->ztop == 1 ? z : 0)) & 0xFFFFFF;
                }
                if (!zcmp(zfunc, z, g->efb_z[idx] & 0xFFFFFF)) continue;
                if (zupd) g->efb_z[idx] = z;
            }
            u32 old = g->efb_c[idx];
            int sr = res[0], sg = res[1], sb = res[2], sa = res[3];
            u32 nc;
            if (logic) {
                u32 s = (u32)sa << 24 | (u32)sr << 16 | (u32)sg << 8 | (u32)sb;
                nc = logic_op(c->lop, s, old);
            } else {
                if (blend) {
                    int dr = (old >> 16) & 255, dg = (old >> 8) & 255, db = old & 255, da = old >> 24;
                    if (bsub) {
                        sr = clampi(dr - sr, 0, 255); sg = clampi(dg - sg, 0, 255); sb = clampi(db - sb, 0, 255);
                    } else if (sfac == 4 && dfac == 5) {            /* the usual alpha blend */
                        u32 ia = (u32)(255 - sa), ua = (u32)sa;
                        sr = (int)(((u32)sr * ua + (u32)dr * ia + 127) / 255u); sg = (int)(((u32)sg * ua + (u32)dg * ia + 127) / 255u);
                        sb = (int)(((u32)sb * ua + (u32)db * ia + 127) / 255u);
                    } else {
                        int fr = bfactor(sfac, sr, sa, dr, da, 0), fg = fr, fb = fr;
                        if (sfac == 2 || sfac == 3) {
                            fr = sfac == 2 ? dr : 255 - dr; fg = sfac == 2 ? dg : 255 - dg; fb = sfac == 2 ? db : 255 - db;
                        }
                        int gr = bfactor(dfac, sr, sa, dr, da, 1), gg = gr, gb = gr;
                        if (dfac == 2 || dfac == 3) {
                            gr = dfac == 2 ? sr : 255 - sr; gg = dfac == 2 ? sg : 255 - sg; gb = dfac == 2 ? sb : 255 - sb;
                        }
                        int rr = (sr * fr + dr * gr + 127) / 255, rg = (sg * fg + dg * gg + 127) / 255, rb = (sb * fb + db * gb + 127) / 255;
                        sr = clampi(rr, 0, 255); sg = clampi(rg, 0, 255); sb = clampi(rb, 0, 255);
                    }
                }
                nc = (u32)sa << 24 | (u32)sr << 16 | (u32)sg << 8 | (u32)sb;
            }
            if (caf) nc = (nc & 0x00FFFFFFu) | caf;
            g->efb_c[idx] = keep ? (old & keep) | (nc & ~keep) : nc;
        }
        e0[0] += ey[0]; e0[1] += ey[1]; e0[2] += ey[2];
    }
}

/* Big triangles are split into interleaved bands of rows across a few helper threads. The bands
 * never share a pixel, so the picture is the same for any thread count. */
#define BAND_ROWS 2
#define PAR_MIN_PIXELS 512

struct rjob { const struct rows *r; int y0, y1; };

static void rows_part(void *ctx, int part, int parts) {
    const struct rjob *j = ctx;
    for (int y = j->y0 + part * BAND_ROWS; y <= j->y1; y += parts * BAND_ROWS) {
        int ye = y + BAND_ROWS - 1;
        fill_rows(j->r, y, ye > j->y1 ? j->y1 : ye);
    }
}

static void run_rows(const struct rows *r, int y0, int y1, s64 npix) {
    gc *g = r->g;
    if (npix >= PAR_MIN_PIXELS && y1 - y0 + 1 >= 2 * BAND_ROWS) {
        if (!g->rpool_tried) {
            g->rpool_tried = 1;
            int n = workers_cpus() - 1;
            const char *e = getenv("GC_RASTER_THREADS");
            if (e) n = atoi(e);
            if (n > 5) n = 5;
            if (n >= 1) g->rpool = workers_new(n);
        }
        if (g->rpool) {
            struct rjob j = {r, y0, y1};
            workers_run(g->rpool, rows_part, &j);
            return;
        }
    }
    fill_rows(r, y0, y1);
}

static void fill_tri(struct rctx *c, const struct sv *v0, const struct sv *v1, const struct sv *v2) {
    gc *g = c->g;
    float fx[3] = {v0->x, v1->x, v2->x}, fy[3] = {v0->y, v1->y, v2->y};
    s64 X[3], Y[3];
    for (int i = 0; i < 3; i++) {
        float xx = fx[i], yy = fy[i];
        if (!(xx > -30000.0f)) xx = -30000.0f;
        if (!(xx < 30000.0f)) xx = 30000.0f;
        if (!(yy > -30000.0f)) yy = -30000.0f;
        if (!(yy < 30000.0f)) yy = 30000.0f;
        X[i] = (s64)ifloor(xx * 16.0f + 0.5f);
        Y[i] = (s64)ifloor(yy * 16.0f + 0.5f);
    }
    s64 area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    if (area == 0) return;
    int back = 0;
    const struct sv *vv[3] = {v0, v1, v2};
    if (area < 0) {
        back = 1;                                       /* visually counter-clockwise on a y-down screen */
        s64 t = X[1]; X[1] = X[2]; X[2] = t;
        t = Y[1]; Y[1] = Y[2]; Y[2] = t;
        vv[1] = v2; vv[2] = v1;
        area = -area;
    }
    if (c->cull == 3) return;
    if (c->cull == 1 && back) return;                  /* hardware value 1 = cull back (clockwise) */
    if (c->cull == 2 && !back) return;

    s64 minx = X[0], maxx = X[0], miny = Y[0], maxy = Y[0];
    for (int i = 1; i < 3; i++) {
        if (X[i] < minx) minx = X[i];
        if (X[i] > maxx) maxx = X[i];
        if (Y[i] < miny) miny = Y[i];
        if (Y[i] > maxy) maxy = Y[i];
    }
    int x0 = (int)((minx - 8) >> 4), x1 = (int)((maxx + 7) >> 4), y0 = (int)((miny - 8) >> 4), y1 = (int)((maxy + 7) >> 4);
    if (x0 < c->sx0) x0 = c->sx0;
    if (y0 < c->sy0) y0 = c->sy0;
    if (x1 > c->sx1) x1 = c->sx1;
    if (y1 > c->sy1) y1 = c->sy1;
    if (x0 > x1 || y0 > y1) return;

    /* attribute planes, relative to vertex 0 (only the ones the TEV reads) */
    float ax = (float)X[0] / 16.0f, ay = (float)Y[0] / 16.0f;
    float dx1 = (float)(X[1] - X[0]) / 16.0f, dy1 = (float)(Y[1] - Y[0]) / 16.0f;
    float dx2 = (float)(X[2] - X[0]) / 16.0f, dy2 = (float)(Y[2] - Y[0]) / 16.0f;
    float det = dx1 * dy2 - dx2 * dy1;
    if (det == 0) return;
    float idet = 1.0f / det;
    float pl[NA], pgx[NA], pgy[NA];
    for (int j = 0; j < c->nal; j++) {
        int k = c->alist[j];
        float f0 = vv[0]->a[k], f1 = vv[1]->a[k] - f0, f2 = vv[2]->a[k] - f0;
        pgx[k] = (f1 * dy2 - f2 * dy1) * idet;
        pgy[k] = (f2 * dx1 - f1 * dx2) * idet;
        pl[k] = f0;
    }
    float zg0 = vv[0]->z, zf1 = vv[1]->z - zg0, zf2 = vv[2]->z - zg0;
    float zgx = (zf1 * dy2 - zf2 * dy1) * idet, zgy = (zf2 * dx1 - zf1 * dx2) * idet;

    s64 ex[3], ey[3], e0[3], thr[3];                    /* the edge function steps; thr: what counts as inside */
    for (int i = 0; i < 3; i++) {
        int a = i, b = (i + 1) % 3;
        s64 ddx = X[b] - X[a], ddy = Y[b] - Y[a];
        ex[i] = -ddy * 16;                              /* per pixel in x */
        ey[i] = ddx * 16;                               /* per pixel in y */
        s64 px = (s64)x0 * 16 + 8, py = (s64)y0 * 16 + 8;
        e0[i] = ddx * (py - Y[a]) - ddy * (px - X[a]);
        thr[i] = (ddy > 0 || (ddy == 0 && ddx < 0)) ? 0 : 1;
    }

    struct rows r = {.c = c, .g = g, .x0 = x0, .x1 = x1, .ax = ax, .ay = ay, .zg0 = zg0, .zgx = zgx, .zgy = zgy, .y0 = y0};
    for (int j = 0; j < c->nal; j++) { int k = c->alist[j]; r.pl[k] = pl[k]; r.pgx[k] = pgx[k]; r.pgy[k] = pgy[k]; }
    for (int i = 0; i < 3; i++) { r.ex[i] = ex[i]; r.ey[i] = ey[i]; r.e0[i] = e0[i]; r.thr[i] = thr[i]; }
    run_rows(&r, y0, y1, (s64)(x1 - x0 + 1) * (y1 - y0 + 1));
}

/* ── from clip space to the screen ── */

static void to_screen(const struct rctx *c, const struct gx_vert *v, struct sv *o) {
    const struct gx_state *x = c->x;
    union { u32 u; float f; } w0, w1, w2, w3, w4;
    w0.u = x->xfreg[0x1A]; w1.u = x->xfreg[0x1B]; w2.u = x->xfreg[0x1C]; w3.u = x->xfreg[0x1D]; w4.u = x->xfreg[0x1E];
    union { u32 u; float f; } wz;
    wz.u = x->xfreg[0x1F];
    float iw = 1.0f / v->w;
    o->x = v->x * iw * w0.f + w3.f - (float)c->ox;
    o->y = v->y * iw * w1.f + w4.f - (float)c->oy;
    o->z = v->z * iw * w2.f + wz.f;
    o->iw = iw;
    for (int i = 0; i < 8; i++) o->a[i] = v->c[i >> 2][i & 3];
    for (int t = 0; t < c->ntex; t++) {
        o->a[AT + t * 3] = v->t[t][0] * iw;
        o->a[AT + t * 3 + 1] = v->t[t][1] * iw;
        o->a[AT + t * 3 + 2] = v->t[t][2] * iw;
    }
}

static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

static void vlerp(struct gx_vert *o, const struct gx_vert *a, const struct gx_vert *b, float t) {
    const float *pa = &a->x, *pb = &b->x;
    float *po = &o->x;
    for (size_t i = 0; i < sizeof(struct gx_vert) / sizeof(float); i++) po[i] = lerpf(pa[i], pb[i], t);
}

/* Clips a polygon against one plane: keep where d >= 0 */
static int clip_plane(const struct gx_vert *in, int n, struct gx_vert *out, int plane) {
    int m = 0;
    for (int i = 0; i < n; i++) {
        const struct gx_vert *a = &in[i], *b = &in[(i + 1) % n];
        float da = plane == 0 ? a->z + a->w : -a->z, db = plane == 0 ? b->z + b->w : -b->z;
        if (da >= 0) out[m++] = *a;
        if ((da >= 0) != (db >= 0)) vlerp(&out[m++], a, b, da / (da - db));
    }
    return m;
}

/* Clips against a screen-space guard band (+-4096 pixels in x and y), so the vertices that the
 * near plane leaves very far out don't get squashed into a wrong shape. Needs w > 0. */
static int clip_guard(const struct rctx *c, const struct gx_vert *in, int n, struct gx_vert *out, int plane) {
    const struct gx_state *x = c->x;
    union { u32 u; float f; } sc, off;
    int ax = plane < 2;
    sc.u = x->xfreg[ax ? 0x1A : 0x1B];
    off.u = x->xfreg[ax ? 0x1D : 0x1E];
    float o = off.f - (float)(ax ? c->ox : c->oy), lim = (plane & 1) ? 4096.0f : -4096.0f;
    int m = 0;
    for (int i = 0; i < n; i++) {
        const struct gx_vert *a = &in[i], *b = &in[(i + 1) % n];
        float va = ax ? a->x : a->y, vb = ax ? b->x : b->y;
        float da = va * sc.f + (o - lim) * a->w, db = vb * sc.f + (o - lim) * b->w;
        if (plane & 1) { da = -da; db = -db; }
        if (da >= 0) out[m++] = *a;
        if ((da >= 0) != (db >= 0)) vlerp(&out[m++], a, b, da / (da - db));
    }
    return m;
}

static void emit_poly(struct rctx *c, struct gx_vert *p, int n) {
    struct sv s[12];
    for (int i = 0; i < n; i++) to_screen(c, &p[i], &s[i]);
    for (int i = 1; i + 1 < n; i++) fill_tri(c, &s[0], &s[i], &s[i + 1]);
}

static void draw_line(struct rctx *c, struct gx_vert a, struct gx_vert b) {
    /* clip to the near and far planes by trimming the segment */
    for (int plane = 0; plane < 2; plane++) {
        float da = plane == 0 ? a.z + a.w : -a.z, db = plane == 0 ? b.z + b.w : -b.z;
        if (da < 0 && db < 0) return;
        if (da < 0) { struct gx_vert t; vlerp(&t, &a, &b, da / (da - db)); a = t; }
        else if (db < 0) { struct gx_vert t; vlerp(&t, &a, &b, da / (da - db)); b = t; }
    }
    struct sv sa, sb;
    to_screen(c, &a, &sa);
    to_screen(c, &b, &sb);
    float ddx = sb.x - sa.x, ddy = sb.y - sa.y, len = sqrtf(ddx * ddx + ddy * ddy);
    float hw = (float)(c->x->bp[0x22] & 255) / 12.0f;
    if (hw < 0.5f) hw = 0.5f;
    if (len < 1e-4f) return;
    float nx = -ddy / len * hw, ny = ddx / len * hw;
    struct sv q[4] = {sa, sa, sb, sb};
    q[0].x += nx; q[0].y += ny; q[1].x -= nx; q[1].y -= ny;
    q[2].x += nx; q[2].y += ny; q[3].x -= nx; q[3].y -= ny;
    int cull = c->cull;
    c->cull = 0;
    fill_tri(c, &q[0], &q[1], &q[2]);
    fill_tri(c, &q[1], &q[3], &q[2]);
    c->cull = cull;
}

static void draw_point(struct rctx *c, const struct gx_vert *v) {
    if (v->z + v->w < 0 || v->z > 0) return;
    struct sv s;
    to_screen(c, v, &s);
    float hw = (float)((c->x->bp[0x22] >> 8) & 255) / 12.0f;
    if (hw < 0.5f) hw = 0.5f;
    struct sv q[4] = {s, s, s, s};
    q[0].x -= hw; q[0].y -= hw; q[1].x += hw; q[1].y -= hw; q[2].x -= hw; q[2].y += hw; q[3].x += hw; q[3].y += hw;
    int cull = c->cull;
    c->cull = 0;
    fill_tri(c, &q[0], &q[1], &q[2]);
    fill_tri(c, &q[1], &q[3], &q[2]);
    c->cull = cull;
}

_Static_assert(sizeof(struct rctx) <= sizeof(((gc *)0)->rcbuf), "rcbuf too small");

void gx_draw_prim(gc *g, int prim, const struct gx_vert *v, int n) {
    struct rctx *cp = (struct rctx *)g->rcbuf;
    if (!g->rc_ok || g->rc_gen != g->gx_gen) {
        setup_ctx(g, cp);
        g->rc_gen = g->gx_gen;
        g->rc_ok = 1;
    }
    if (g->tex_vgen != g->tex_seen || g->rc_gen_tex != g->gx_gen) {
        ctx_textures(g, cp->tm, cp->mapmask);
        g->tex_seen = g->tex_vgen;
        g->rc_gen_tex = g->gx_gen;
    }
    struct rctx *c = cp;
    if (prim == 0x90 && n == 3) {
        struct gx_vert a[12], b[12];
        memcpy(a, v, 3 * sizeof *v);
        int m = clip_plane(a, 3, b, 0);
        if (m >= 3) m = clip_plane(b, m, a, 1); else return;
        for (int pl = 0; pl < 4 && m >= 3; pl++) {
            struct gx_vert *src = (pl & 1) ? b : a, *dst = (pl & 1) ? a : b;
            m = clip_guard(c, src, m, dst, pl);
        }
        if (m >= 3) emit_poly(c, a, m);
    } else if (prim == 0xA8 && n == 2) {
        draw_line(c, v[0], v[1]);
    } else if (prim == 0xB8 && n == 1) {
        draw_point(c, v);
    }
}
