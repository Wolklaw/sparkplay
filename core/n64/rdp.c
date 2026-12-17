/* The Reality Display Processor: the DP command registers, the command decoder and a
 * software rasterizer that draws into RDRAM. Written from the public hardware descriptions
 * (N64 programming manual, n64brew); it is not derived from any other emulator.
 *
 * Fixed-point conventions follow the hardware: triangle edges are s15.16 in x and s11.2 in y,
 * attributes are s15.16 per pixel, evaluated at the top of the scanline. Each scanline is
 * walked as four sub-scanlines; horizontal coverage is sampled at quarter pixels, giving a
 * 0..8 coverage per pixel.
 *
 * Approximations (see the report): the 9th RDRAM bit is not emulated (coverage of a 16-bit
 * pixel is its alpha bit), YUV and sharpen/detail are rough, the chroma key is simplified,
 * the blender is exact only for the usual modes. */
#include <stdlib.h>
#include "n64/n64.h"

#define RMASK (RDRAM_SIZE - 1u)

enum { ST_XBUS = 1 << 0, ST_FREEZE = 1 << 1, ST_FLUSH = 1 << 2, ST_GCLK = 1 << 3,
       ST_TMEM_BUSY = 1 << 4, ST_PIPE_BUSY = 1 << 5, ST_CMD_BUSY = 1 << 6,
       ST_CBUF_READY = 1 << 7, ST_DMA_BUSY = 1 << 8, ST_END_VALID = 1 << 9,
       ST_START_VALID = 1 << 10 };

enum { CY_1, CY_2, CY_COPY, CY_FILL };

/* cc_v layout */
enum { CV_COMB = 0, CV_T0 = 4, CV_T1 = 8, CV_PRIM = 12, CV_SHADE = 16, CV_ENV = 20,
       CV_LODF = 24, CV_PLODF = 25, CV_K4 = 26, CV_K5 = 27, CV_KC = 28, CV_KS = 31,
       CV_NOISE = 34, CV_ZERO = 35, CV_ONE = 36 };

/* ───────────────────────── memory helpers ───────────────────────── */

static inline u16 rd16(const n64 *n, u32 a) { return be16(n->rdram + (a & RMASK & ~1u)); }
static inline void wr16(n64 *n, u32 a, u16 v) { wbe16(n->rdram + (a & RMASK & ~1u), v); }
static inline u32 rd32(const n64 *n, u32 a) { return be32(n->rdram + (a & RMASK & ~3u)); }
static inline void wr32(n64 *n, u32 a, u32 v) { wbe32(n->rdram + (a & RMASK & ~3u), v); }
static inline u8 rd8(const n64 *n, u32 a) { return n->rdram[a & RMASK]; }

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int sx(u32 v, int bits) { return (int)(v << (32 - bits)) >> (32 - bits); }
static inline int e5(int v) { return (v << 3) | (v >> 2); }

static inline u32 noise_next(rdp *d) {
    u32 x = d->noise;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    d->noise = x;
    return x;
}

/* ───────────────────────── mode decoding ───────────────────────── */

static int cc_src_rgb(int sel, int abcd, int ch) {
    switch (abcd) {
    case 0: /* A */
        if (sel <= 5) break;
        return sel == 6 ? CV_ONE : sel == 7 ? CV_NOISE : CV_ZERO;
    case 1: /* B */
        if (sel <= 5) break;
        return sel == 6 ? CV_KC + ch : sel == 7 ? CV_K4 : CV_ZERO;
    case 2: /* C */
        if (sel <= 5) break;
        switch (sel) {
        case 6: return CV_KS + ch;
        case 7: return CV_COMB + 3;
        case 8: return CV_T0 + 3;
        case 9: return CV_T1 + 3;
        case 10: return CV_PRIM + 3;
        case 11: return CV_SHADE + 3;
        case 12: return CV_ENV + 3;
        case 13: return CV_LODF;
        case 14: return CV_PLODF;
        case 15: return CV_K5;
        default: return CV_ZERO;
        }
    default: /* D */
        if (sel <= 5) break;
        return sel == 6 ? CV_ONE : CV_ZERO;
    }
    static const u8 base[6] = { CV_COMB, CV_T0, CV_T1, CV_PRIM, CV_SHADE, CV_ENV };
    return base[sel] + ch;
}

static int cc_src_alpha(int sel, int abcd) {
    if (abcd == 2) {
        switch (sel) {
        case 0: return CV_LODF;
        case 1: return CV_T0 + 3;
        case 2: return CV_T1 + 3;
        case 3: return CV_PRIM + 3;
        case 4: return CV_SHADE + 3;
        case 5: return CV_ENV + 3;
        case 6: return CV_PLODF;
        default: return CV_ZERO;
        }
    }
    switch (sel) {
    case 0: return CV_COMB + 3;
    case 1: return CV_T0 + 3;
    case 2: return CV_T1 + 3;
    case 3: return CV_PRIM + 3;
    case 4: return CV_SHADE + 3;
    case 5: return CV_ENV + 3;
    case 6: return CV_ONE;
    default: return CV_ZERO;
    }
}

static void rdp_derive(rdp *d) {
    rdp_modes *m = &d->m;
    u32 w0 = d->om0, w1 = d->om1;
    m->cycle = (w0 >> 20) & 3;
    m->persp = (w0 >> 19) & 1;
    m->detail = (w0 >> 18) & 1;
    m->sharpen = (w0 >> 17) & 1;
    m->lod_en = (w0 >> 16) & 1;
    m->tlut_en = (w0 >> 15) & 1;
    m->tlut_ia = (w0 >> 14) & 1;
    m->bilerp = (w0 >> 13) & 1;
    m->key_en = (w0 >> 8) & 1;
    m->rgb_dither = (w0 >> 6) & 3;
    m->alpha_dither = (w0 >> 4) & 3;
    for (int c = 0; c < 2; c++) {
        m->bm[c][0] = (w1 >> (30 - 2 * c)) & 3;
        m->bm[c][1] = (w1 >> (26 - 2 * c)) & 3;
        m->bm[c][2] = (w1 >> (22 - 2 * c)) & 3;
        m->bm[c][3] = (w1 >> (18 - 2 * c)) & 3;
    }
    m->force_blend = (w1 >> 14) & 1;
    m->alpha_cvg_sel = (w1 >> 13) & 1;
    m->cvg_x_alpha = (w1 >> 12) & 1;
    m->z_mode = (w1 >> 10) & 3;
    m->cvg_dest = (w1 >> 8) & 3;
    m->color_on_cvg = (w1 >> 7) & 1;
    m->image_read = (w1 >> 6) & 1;
    m->z_upd = (w1 >> 5) & 1;
    m->z_cmp = (w1 >> 4) & 1;
    m->aa_en = (w1 >> 3) & 1;
    m->z_src = (w1 >> 2) & 1;
    m->dither_alpha = (w1 >> 1) & 1;
    m->alpha_cmp = w1 & 1;

    /* combiner decode */
    u32 c0 = d->cc0, c1 = d->cc1;
    int rgb[2][4] = {
        { (c0 >> 20) & 15, (c1 >> 28) & 15, (c0 >> 15) & 31, (c1 >> 15) & 7 },
        { (c0 >> 5) & 15, (c1 >> 24) & 15, c0 & 31, (c1 >> 6) & 7 } };
    int al[2][4] = {
        { (c0 >> 12) & 7, (c1 >> 12) & 7, (c0 >> 9) & 7, (c1 >> 9) & 7 },
        { (c1 >> 21) & 7, (c1 >> 3) & 7, (c1 >> 18) & 7, c1 & 7 } };
    for (int cy = 0; cy < 2; cy++)
        for (int k = 0; k < 4; k++) {
            for (int ch = 0; ch < 3; ch++) {
                d->cc_ix[cy][0][k][ch] = (u8)cc_src_rgb(rgb[cy][k], k, ch);
                d->cc_ix[cy][1][k][ch] = (u8)cc_src_alpha(al[cy][k], k);
            }
        }

    /* one-cycle mode uses the second slot; if a list only filled the first, use that */
    m->stage = 1;
    if (m->cycle == CY_1) {
        if ((c0 & 0x00FFFFFF) == 0 && (c1 & ~0u) == 0) m->stage = 1;
    }
    if (m->cycle == CY_1 && !(m->bm[1][0] | m->bm[1][1] | m->bm[1][2] | m->bm[1][3]) &&
        (m->bm[0][0] | m->bm[0][1] | m->bm[0][2] | m->bm[0][3]))
        m->stage = 0;

    /* which texels the combiner reads */
    int n0 = 0, n1 = 0;
    int first = m->cycle == CY_1 ? 1 : 0;
    int last = 1;
    for (int cy = first; cy <= last; cy++)
        for (int t = 0; t < 2; t++)
            for (int k = 0; k < 4; k++)
                for (int ch = 0; ch < (t ? 1 : 3); ch++) {
                    int ix = d->cc_ix[cy][t][k][ch];
                    int is0 = ix >= CV_T0 && ix < CV_T0 + 4;
                    int is1 = ix >= CV_T1 && ix < CV_T1 + 4;
                    if (m->cycle == CY_1 || cy == 0) { n0 |= is0; n1 |= is1; }
                    else { n0 |= is1; n1 |= is0; }   /* second cycle sees the texels swapped */
                }
    m->need_t0 = (u8)n0;
    m->need_t1 = (u8)n1;
    int lodf = 0;
    for (int cy = first; cy <= last; cy++)
        for (int t = 0; t < 2; t++)
            for (int k = 0; k < 4; k++) {
                int ix = d->cc_ix[cy][t][k][0];
                if (ix == CV_LODF) lodf = 1;
            }
    m->need_lod = (u8)(m->lod_en && (n0 || n1 || lodf));
}

static void rdp_set_prim_env(rdp *d) {
    for (int c = 0; c < 4; c++) {
        d->cc_v[CV_PRIM + c] = d->prim[c];
        d->cc_v[CV_ENV + c] = d->env[c];
    }
    d->cc_v[CV_PLODF] = d->prim_lod_frac;
}

static void rdp_set_const(rdp *d) {
    d->cc_v[CV_ZERO] = 0;
    d->cc_v[CV_ONE] = 255;
    d->cc_v[CV_K4] = d->convert[4];
    d->cc_v[CV_K5] = d->convert[5];
    for (int c = 0; c < 3; c++) {
        d->cc_v[CV_KC + c] = d->key_center[c];
        d->cc_v[CV_KS + c] = d->key_scale[c];
    }
    rdp_set_prim_env(d);
}

void rdp_reset(n64 *n) {
    rdp *d = &n->dp;
    memset(d, 0, sizeof *d);
    d->sc_xl = 320 << 2; d->sc_yl = 240 << 2;
    d->noise = 0x12345678;
    d->om0 = 0x2F000000; d->om1 = 0;
    rdp_derive(d);
    rdp_set_const(d);
}

/* ───────────────────────── textures ───────────────────────── */

static inline u32 pack(int r, int g, int b, int a) {
    return (u32)r << 24 | (u32)g << 16 | (u32)b << 8 | (u32)a;
}

static inline u32 rgba16(u16 v) {
    return pack(e5(v >> 11), e5((v >> 6) & 31), e5((v >> 1) & 31), (v & 1) ? 255 : 0);
}

static inline u32 tlut_lookup(const rdp *d, int idx) {
    u16 v = be16(d->tmem + ((0x800 + idx * 8) & 0xFFF));
    if (d->m.tlut_ia) return pack(v >> 8, v >> 8, v >> 8, v & 0xFF);
    return rgba16(v);
}

static inline int ex4(int v) { return (v << 4) | v; }

/* One texel at integer coordinates, after clamp/mirror/mask. */
static u32 tex_texel(const rdp *d, const rdp_tile *tl, int si, int ti) {
    u32 base = (u32)tl->tmem * 8 + (u32)ti * tl->line * 8;
    u32 odd = (ti & 1) ? 4 : 0;
    const u8 *tm = d->tmem;
    switch (tl->fmt) {
    case 0: /* RGBA */
        if (tl->siz == 3) {
            u32 o = ((base + (u32)si * 2) ^ odd) & 0x7FF;
            return pack(tm[o], tm[o + 1], tm[o + 0x800], tm[o + 0x801]);
        }
        if (tl->siz == 2) return rgba16(be16(tm + (((base + (u32)si * 2) ^ odd) & 0xFFE)));
        /* odd combinations: treat as intensity */
        /* fallthrough */
    case 4: { /* I */
        int v;
        if (tl->siz == 0) {
            int b = tm[((base + (u32)(si >> 1)) ^ odd) & 0xFFF];
            v = ex4((si & 1) ? b & 15 : b >> 4);
        } else {
            v = tm[((base + (u32)si * (tl->siz == 1 ? 1 : 2)) ^ odd) & 0xFFF];
        }
        return pack(v, v, v, v);
    }
    case 1: { /* YUV16, approximate */
        u32 e = (u32)(si & ~1);
        u32 o0 = ((base + e * 2) ^ odd) & 0xFFE, o1 = ((base + e * 2 + 2) ^ odd) & 0xFFE;
        int u = tm[o0] - 128, v = tm[o1] - 128;
        int y = tm[(((base + (u32)si * 2) ^ odd) & 0xFFE) + 1];
        int r = y + ((v * 359) >> 8), g = y - ((u * 88 + v * 183) >> 8), b = y + ((u * 454) >> 8);
        return pack(clampi(r, 0, 255), clampi(g, 0, 255), clampi(b, 0, 255), 255);
    }
    case 2: { /* CI */
        int idx;
        if (tl->siz == 0) {
            int b = tm[((base + (u32)(si >> 1)) ^ odd) & 0xFFF];
            idx = ((si & 1) ? b & 15 : b >> 4) | (tl->pal << 4);
        } else {
            idx = tm[((base + (u32)si) ^ odd) & 0xFFF];
        }
        if (d->m.tlut_en) return tlut_lookup(d, idx);
        return pack(idx, idx, idx, idx);
    }
    default: { /* IA */
        if (tl->siz == 0) {
            int b = tm[((base + (u32)(si >> 1)) ^ odd) & 0xFFF];
            int n4 = (si & 1) ? b & 15 : b >> 4;
            int i = n4 >> 1;
            i = (i << 5) | (i << 2) | (i >> 1);
            return pack(i, i, i, (n4 & 1) ? 255 : 0);
        }
        if (tl->siz == 1) {
            int b = tm[((base + (u32)si) ^ odd) & 0xFFF];
            int i = ex4(b >> 4);
            return pack(i, i, i, ex4(b & 15));
        }
        u16 v = be16(tm + (((base + (u32)si * 2) ^ odd) & 0xFFE));
        return pack(v >> 8, v >> 8, v >> 8, v & 0xFF);
    }
    }
}

static inline int tc_wrap(int v, int maxv, int clamp, int mirror, int mask) {
    if (clamp) v = clampi(v, 0, maxv);
    if (mask) {
        if (mirror && (v & (1 << mask))) v = ~v;
        v &= (1 << mask) - 1;
    }
    return v;
}

static inline u32 tex_at(const rdp *d, const rdp_tile *tl, int si, int ti) {
    int smax = ((int)tl->sh - (int)tl->sl) >> 2, tmax = ((int)tl->th - (int)tl->tl) >> 2;
    /* the RDP clamps whenever the mask is 0, whatever the clamp bit says: games draw big
     * images in strips and sample a hair outside each strip's loaded rows */
    si = tc_wrap(si, smax, tl->cs || !tl->mask_s, tl->ms, tl->mask_s);
    ti = tc_wrap(ti, tmax, tl->ct || !tl->mask_t, tl->mt, tl->mask_t);
    return tex_texel(d, tl, si, ti);
}

static inline int shift_tc(int v, int sh) {
    if (sh == 0) return v;
    if (sh <= 10) return v >> sh;
    return v * (1 << (16 - sh));
}

static inline int lerp_ch(u32 a, u32 b, u32 c, int wb, int wc, int sh) {
    int va = (a >> sh) & 255;
    return va + ((wb * (int)((b >> sh) & 255) - wb * va + wc * (int)((c >> sh) & 255) - wc * va + 16) >> 5);
}

/* s, t in 1/32 texel units (s10.5) */
static u32 tex_sample(const rdp *d, const rdp_tile *tl, int s, int t, int bilerp) {
    s = shift_tc(s, tl->shift_s) - ((int)tl->sl << 3);
    t = shift_tc(t, tl->shift_t) - ((int)tl->tl << 3);
    if (!bilerp) return tex_at(d, tl, s >> 5, t >> 5);
    s -= 16; t -= 16;
    int si = s >> 5, ti = t >> 5, sf = s & 31, tf = t & 31;
    u32 c00 = tex_at(d, tl, si, ti);
    if (sf + tf < 32) {
        u32 c10 = tex_at(d, tl, si + 1, ti), c01 = tex_at(d, tl, si, ti + 1);
        return pack(lerp_ch(c00, c10, c01, sf, tf, 24), lerp_ch(c00, c10, c01, sf, tf, 16),
                    lerp_ch(c00, c10, c01, sf, tf, 8), lerp_ch(c00, c10, c01, sf, tf, 0));
    } else {
        u32 c11 = tex_at(d, tl, si + 1, ti + 1);
        u32 c10 = tex_at(d, tl, si + 1, ti), c01 = tex_at(d, tl, si, ti + 1);
        int ws = 32 - sf, wt = 32 - tf;
        return pack(lerp_ch(c11, c01, c10, ws, wt, 24), lerp_ch(c11, c01, c10, ws, wt, 16),
                    lerp_ch(c11, c01, c10, ws, wt, 8), lerp_ch(c11, c01, c10, ws, wt, 0));
    }
}

/* ───────────────────────── Z buffer format ───────────────────────── */

static const u32 z_base[8] = { 0x00000, 0x20000, 0x30000, 0x38000, 0x3C000, 0x3E000, 0x3F000, 0x3F800 };
static const u8 z_shift[8] = { 6, 5, 4, 3, 2, 1, 0, 0 };

static inline u32 z_decode(u32 v14) {
    int e = v14 >> 11;
    return z_base[e] + ((v14 & 0x7FF) << z_shift[e]);
}

static inline u32 z_encode(u32 z) {
    int e;
    if (z < 0x20000) e = 0;
    else if (z < 0x30000) e = 1;
    else if (z < 0x38000) e = 2;
    else if (z < 0x3C000) e = 3;
    else if (z < 0x3E000) e = 4;
    else if (z < 0x3F000) e = 5;
    else if (z < 0x3F800) e = 6;
    else e = 7;
    return ((u32)e << 11) | (((z - z_base[e]) >> z_shift[e]) & 0x7FF);
}

static inline int dz_log2(u32 dz) {
    int e = 0;
    while (e < 15 && (1u << e) < dz) e++;
    return e;
}

/* ───────────────────────── the pixel pipeline ───────────────────────── */

typedef struct pixin {
    int r, g, b, a;               /* shade, 0..255 */
    s32 s, t, w;                  /* 16.16 (s and t: 1/32 texel in the integer part) */
    s32 dsdx, dtdx, dwdx, dsdy, dtdy, dwdy;
    int z;                        /* 18 bit */
    int dzm;                      /* z margin, in z units */
    int tile, maxlevel;
    int persp;                    /* divide by w */
    int direct;                   /* s, t already in 1/32 units (rectangles) */
    int no_lod;
} pixin;

static inline int persp_div(s32 S, s32 W) {
    if (W <= 0) return S < 0 ? -0x8000 : 0x7FFF;
    s64 v = ((s64)S * 0x8000) / W;
    return (int)(v > 0x7FFF ? 0x7FFF : v < -0x8000 ? -0x8000 : v);
}

static inline int cc_one(const s32 *v, const u8 (*ix)[3], int ch) {
    int A = v[ix[0][ch]], B = v[ix[1][ch]], C = v[ix[2][ch]], D = v[ix[3][ch]];
    int r = ((A - B) * C + (D << 8) + 128) >> 8;
    return r < 0 ? 0 : r > 255 ? 255 : r;
}

static const u8 dither_magic[16] = { 0, 6, 1, 7, 4, 2, 5, 3, 3, 5, 2, 4, 7, 1, 6, 0 };
static const u8 dither_bayer[16] = { 0, 4, 1, 5, 6, 2, 7, 3, 1, 5, 0, 4, 7, 3, 6, 2 };

static void blend_stage(const rdp *d, int st, int *pix, int a_in, int shade_a, const int *mem, int mem_a) {
    const rdp_modes *m = &d->m;
    int bl[3] = { d->blend[0], d->blend[1], d->blend[2] };
    int fg[3] = { d->fog[0], d->fog[1], d->fog[2] };
    const int *tbl[4] = { pix, mem, bl, fg };
    const int *c1 = tbl[m->bm[st][0]], *c2 = tbl[m->bm[st][2]];
    int b1;
    switch (m->bm[st][1]) {
    case 0: b1 = a_in; break;
    case 1: b1 = d->fog[3]; break;
    case 2: b1 = shade_a; break;
    default: b1 = 0; break;
    }
    int b2;
    switch (m->bm[st][3]) {
    case 0: b2 = 255 - b1; break;
    case 1: b2 = mem_a; break;
    case 2: b2 = 255; break;
    default: b2 = 0; break;
    }
    int sum = b1 + b2;
    int out[3];
    if (sum == 0) {
        out[0] = c1[0]; out[1] = c1[1]; out[2] = c1[2];
    } else {
        for (int i = 0; i < 3; i++) {
            int v = (c1[i] * b1 + c2[i] * b2 + (sum >> 1)) / sum;
            out[i] = v > 255 ? 255 : v;
        }
    }
    pix[0] = out[0]; pix[1] = out[1]; pix[2] = out[2];
}

/* LOD: the per-pixel texel step, in 1/32 texel units */
static int calc_lod(const pixin *p) {
    int s0, t0, s1, t1, s2, t2;
    if (p->persp) {
        s0 = persp_div(p->s, p->w); t0 = persp_div(p->t, p->w);
        s1 = persp_div(p->s + p->dsdx, p->w + p->dwdx); t1 = persp_div(p->t + p->dtdx, p->w + p->dwdx);
        s2 = persp_div(p->s + p->dsdy, p->w + p->dwdy); t2 = persp_div(p->t + p->dtdy, p->w + p->dwdy);
    } else {
        s0 = p->s >> 16; t0 = p->t >> 16;
        s1 = (p->s + p->dsdx) >> 16; t1 = (p->t + p->dtdx) >> 16;
        s2 = (p->s + p->dsdy) >> 16; t2 = (p->t + p->dtdy) >> 16;
    }
    int l = abs(s1 - s0);
    int v;
    if ((v = abs(t1 - t0)) > l) l = v;
    if ((v = abs(s2 - s0)) > l) l = v;
    if ((v = abs(t2 - t0)) > l) l = v;
    return l;
}

static void draw_pixel(n64 *n, int x, int y, int cvg, const pixin *p) {
    rdp *d = &n->dp;
    const rdp_modes *m = &d->m;
    u32 bpp = d->ci_siz == 3 ? 4 : d->ci_siz == 2 ? 2 : 1;
    u32 poff = d->ci_addr + ((u32)y * d->ci_w + (u32)x) * bpp;

    if (m->cycle == CY_FILL) {
        if (bpp == 4) wr32(n, poff, d->fill);
        else if (bpp == 2) wr16(n, poff, (x & 1) ? d->fill & 0xFFFF : d->fill >> 16);
        else n->rdram[poff & RMASK] = (u8)(d->fill >> (24 - 8 * (x & 3)));
        return;
    }

    /* depth test */
    int zpass = 1, z = p->z, dzm = p->dzm, farther = 1;
    u32 zoff = 0;
    if (m->z_cmp || m->z_upd) {
        if (m->z_src) { z = d->prim_z << 3; dzm = d->prim_dz; }
        zoff = d->z_addr + ((u32)y * d->ci_w + (u32)x) * 2;
        if (m->z_cmp) {
            u16 zv = rd16(n, zoff);
            int mz = (int)z_decode(zv >> 2);
            int mdz = 1 << ((zv & 3) << 2);
            int diff = z - mz;
            farther = diff + (dzm > mdz ? dzm : mdz) >= 0;
            if (m->z_mode == 3) {
                int mg = dzm > mdz ? dzm : mdz;
                zpass = diff <= mg && diff >= -mg;
            } else {
                zpass = diff <= 0;
            }
            if (!zpass) return;
        }
    }

    s32 *v = d->cc_v;
    int mode2 = m->cycle == CY_1 ? 0 : 1;

    /* textures */
    if (m->need_t0 || m->need_t1 || m->need_lod) {
        int s, t;
        if (p->direct) { s = p->s; t = p->t; }
        else if (p->persp) { s = persp_div(p->s, p->w); t = persp_div(p->t, p->w); }
        else { s = (int)(p->s >> 16); t = (int)(p->t >> 16); }
        int tile0 = p->tile, tile1;
        int lodf = 0;
        if (m->need_lod && !p->no_lod) {
            int l = calc_lod(p);
            int level = 0;
            if (l < 32) {
                if (m->sharpen || m->detail) {
                    lodf = 255 - clampi(l * 8, 0, 255);
                    level = 0;
                    tile1 = (tile0 + 1) & 7; (void)tile1;
                }
            } else {
                int k = 0;
                while (k < 14 && (l >> (k + 1)) >= 32) k++;
                k++; /* l >> k in 16..31 */
                (void)k;
                int kk = 0;
                while ((l >> (kk + 1)) >= 32) kk++;
                level = kk;
                lodf = (((l >> kk) - 32) << 3) & 255;
                if (level >= p->maxlevel) { level = p->maxlevel; lodf = 0; }
            }
            tile0 = (tile0 + level) & 7;
        }
        tile1 = (tile0 + 1) & 7;
        const rdp_tile *t0 = &d->tiles[tile0], *t1 = &d->tiles[tile1];
        u32 c0 = 0, c1 = 0;
        int bil = m->bilerp;
        if (m->need_t0) c0 = tex_sample(d, t0, s, t, bil);
        if (m->need_t1) c1 = tex_sample(d, t1, s, t, bil);
        if (mode2) {
            /* two-cycle: the first cycle sees (texel0, texel1); the second sees them swapped */
            if (m->need_t0 | m->need_t1) {
                /* need_t* are the union over both cycles; fetch both so each cycle can pick */
                c0 = tex_sample(d, t0, s, t, bil);
                c1 = tex_sample(d, t1, s, t, bil);
            }
        }
        v[CV_T0] = c0 >> 24; v[CV_T0 + 1] = (c0 >> 16) & 255; v[CV_T0 + 2] = (c0 >> 8) & 255; v[CV_T0 + 3] = c0 & 255;
        v[CV_T1] = c1 >> 24; v[CV_T1 + 1] = (c1 >> 16) & 255; v[CV_T1 + 2] = (c1 >> 8) & 255; v[CV_T1 + 3] = c1 & 255;
        v[CV_LODF] = lodf;
    }
    v[CV_SHADE] = p->r; v[CV_SHADE + 1] = p->g; v[CV_SHADE + 2] = p->b; v[CV_SHADE + 3] = p->a;
    v[CV_NOISE] = (int)(noise_next(d) >> 24);

    int col[3], a;
    if (mode2) {
        for (int ch = 0; ch < 3; ch++) col[ch] = cc_one(v, d->cc_ix[0][0], ch);
        a = cc_one(v, d->cc_ix[0][1], 0);
        /* the combined value feeds the second cycle, whose texel inputs are swapped */
        s32 t0[4] = { v[CV_T0], v[CV_T0 + 1], v[CV_T0 + 2], v[CV_T0 + 3] };
        for (int i = 0; i < 4; i++) { v[CV_T0 + i] = v[CV_T1 + i]; v[CV_T1 + i] = t0[i]; }
        v[CV_COMB] = col[0]; v[CV_COMB + 1] = col[1]; v[CV_COMB + 2] = col[2]; v[CV_COMB + 3] = a;
        for (int ch = 0; ch < 3; ch++) col[ch] = cc_one(v, d->cc_ix[1][0], ch);
        a = cc_one(v, d->cc_ix[1][1], 0);
    } else {
        int st = m->stage;
        for (int ch = 0; ch < 3; ch++) col[ch] = cc_one(v, d->cc_ix[st][0], ch);
        a = cc_one(v, d->cc_ix[st][1], 0);
    }

    if (m->key_en) {
        int keyed = 1;
        for (int ch = 0; ch < 3; ch++) {
            int dd = abs(col[ch] - d->key_center[ch]);
            if (dd > (d->key_width[ch] >> 3)) keyed = 0;
        }
        if (keyed) return;
    }

    if (m->alpha_cmp) {
        int thr = m->dither_alpha ? (int)(noise_next(d) >> 24) : d->blend[3];
        if (a < thr) return;
    }

    if (m->cvg_x_alpha) {
        cvg = (a * cvg + 127) / 255;
        if (cvg == 0) return;
    }

    /* memory */
    int mem[3] = { 0, 0, 0 }, mem_cvg = 0, mem_a = 0;
    if (m->image_read) {
        if (bpp == 2) {
            u16 q = rd16(n, poff);
            mem[0] = e5(q >> 11); mem[1] = e5((q >> 6) & 31); mem[2] = e5((q >> 1) & 31);
            mem_cvg = (q & 1) ? 8 : 0;
        } else if (bpp == 4) {
            u32 q = rd32(n, poff);
            mem[0] = q >> 24; mem[1] = (q >> 16) & 255; mem[2] = (q >> 8) & 255;
            int c = q & 7;
            mem_cvg = c == 7 ? 8 : c;
        }
        mem_a = mem_cvg * 32; if (mem_a > 255) mem_a = 255;
    }

    if (!m->aa_en) cvg = 8;
    int a_in = m->alpha_cvg_sel ? clampi(cvg * 32, 0, 255) : a;
    /* Antialiasing blends an edge only into a pixel it doesn't finish covering, on the same
     * surface or in front of it. Where two triangles share an edge, the second one completes
     * the coverage and its colour goes in as it is, so no seam shows. */
    int blend_en = m->force_blend || (m->aa_en && cvg + mem_cvg < 8 && farther);

    int pix[3] = { col[0], col[1], col[2] };
    if (mode2) {
        blend_stage(d, 0, pix, a_in, p->a, mem, mem_a);
        if (blend_en) blend_stage(d, 1, pix, a_in, p->a, mem, mem_a);
    } else {
        int st = m->stage;
        if (blend_en) blend_stage(d, st, pix, a_in, p->a, mem, mem_a);
        else {
            /* no blending: the first blender input goes through */
            const int *c = NULL;
            int bl[3] = { d->blend[0], d->blend[1], d->blend[2] };
            int fg[3] = { d->fog[0], d->fog[1], d->fog[2] };
            switch (m->bm[st][0]) { case 0: c = pix; break; case 1: c = mem; break;
                                    case 2: c = bl; break; default: c = fg; break; }
            int o0 = c[0], o1 = c[1], o2 = c[2];
            pix[0] = o0; pix[1] = o1; pix[2] = o2;
        }
    }

    /* coverage */
    int ncvg;
    switch (m->cvg_dest) {
    case 0: ncvg = cvg + mem_cvg; if (ncvg > 8) ncvg = 8; break;
    case 1: ncvg = cvg + mem_cvg; if (ncvg > 8) ncvg -= 8; break;
    case 2: ncvg = 8; break;
    default: ncvg = mem_cvg; break;
    }
    if (m->color_on_cvg && cvg + mem_cvg < 8) return;

    if (bpp == 2) {
        int r = pix[0], g = pix[1], b = pix[2];
        int r5, g5, b5;
        if (m->rgb_dither == 3) { r5 = r >> 3; g5 = g >> 3; b5 = b >> 3; }
        else {
            int dv;
            if (m->rgb_dither == 2) dv = (int)(noise_next(d) >> 29);
            else dv = (m->rgb_dither == 1 ? dither_bayer : dither_magic)[((y & 3) << 2) | (x & 3)];
            r5 = (r + dv) >> 3; g5 = (g + dv) >> 3; b5 = (b + dv) >> 3;
            if (r5 > 31) r5 = 31;
            if (g5 > 31) g5 = 31;
            if (b5 > 31) b5 = 31;
        }
        wr16(n, poff, (u16)(r5 << 11 | g5 << 6 | b5 << 1 | (ncvg >= 5 ? 1 : 0)));
    } else if (bpp == 4) {
        int sc = ncvg >= 8 ? 7 : ncvg;
        wr32(n, poff, (u32)pix[0] << 24 | (u32)pix[1] << 16 | (u32)pix[2] << 8 | (u32)((a & 0xF8) | sc));
    } else {
        n->rdram[poff & RMASK] = (u8)pix[0];
    }
    if (m->z_upd && m->z_cmp + 1) {
        if (m->z_src) { z = d->prim_z << 3; dzm = d->prim_dz; }
        wr16(n, zoff, (u16)(z_encode((u32)clampi(z, 0, 0x3FFFF)) << 2 | (dz_log2((u32)dzm) >> 2)));
    }
}

/* ───────────────────────── triangles ───────────────────────── */

static void unpack_attr(const u32 *w, s32 out[4][4]) {
    /* out[0] base, [1] d/dx, [2] d/de, [3] d/dy; four channels each */
    static const int ioff[4] = { 0, 2, 8, 10 }, foff[4] = { 4, 6, 12, 14 };
    for (int k = 0; k < 4; k++)
        for (int ch = 0; ch < 4; ch++) {
            u32 iw = w[ioff[k] + (ch >> 1)], fw = w[foff[k] + (ch >> 1)];
            u32 hi = (ch & 1) ? (iw & 0xFFFF) : (iw >> 16);
            u32 lo = (ch & 1) ? (fw & 0xFFFF) : (fw >> 16);
            out[k][ch] = (s32)(hi << 16 | lo);
        }
}

static inline int clamp8(s32 v) {
    int i = v >> 16;
    return i < 0 ? 0 : i > 255 ? 255 : i;
}

static void rdp_triangle(n64 *n, const u32 *w, int cmd) {
    rdp *d = &n->dp;
    int has_shade = cmd & 4, has_tex = cmd & 2, has_z = cmd & 1;
    int lft = (w[0] >> 23) & 1, maxlevel = (w[0] >> 19) & 7, tile = (w[0] >> 16) & 7;
    int yl = sx(w[0], 14), ym = sx(w[1] >> 16, 14), yh = sx(w[1], 14);
    s32 xl = (s32)w[2], dxl = (s32)w[3], xh = (s32)w[4], dxh = (s32)w[5];
    s32 xm = (s32)w[6], dxm = (s32)w[7];
    const u32 *p = w + 8;
    s32 sh[4][4] = { { 0 } }, tx[4][4] = { { 0 } };
    s32 zz[4] = { 0 };
    if (has_shade) { unpack_attr(p, sh); p += 16; }
    else { for (int c = 0; c < 4; c++) sh[0][c] = 255 << 16; }
    if (has_tex) { unpack_attr(p, tx); p += 16; }
    if (has_z) { zz[0] = (s32)p[0]; zz[1] = (s32)p[1]; zz[2] = (s32)p[2]; zz[3] = (s32)p[3]; }

    if (yl <= yh) return;
    int ytop = yh >> 2, ybot = (yl - 1) >> 2;
    int sy0 = d->sc_yh >> 2, sy1 = (d->sc_yl + 3) >> 2;      /* [sy0, sy1) */
    int sx0 = d->sc_xh >> 2, sx1 = (d->sc_xl + 3) >> 2;
    if (sx0 < 0) sx0 = 0;
    int y0 = ytop > sy0 ? ytop : sy0, y1 = ybot < sy1 - 1 ? ybot : sy1 - 1;
    if (y0 < 0) y0 = 0;
    int dzm = (int)(((u32)abs(zz[1]) + (u32)abs(zz[3])) >> 13);
    if (dzm < 1) dzm = 1;
    int fill = d->m.cycle == CY_FILL;

    for (int y = y0; y <= y1; y++) {
        if (d->sc_f && (y & 1) != d->sc_o) continue;
        int nl[4], nr[4], nv = 0;
        int pmin = 0x7FFFFFFF, pmax = -0x7FFFFFFF;
        int fullL = -0x7FFFFFFF, fullR = 0x7FFFFFFF;
        int s0l = 0, s0r = 0;       /* the first subscanline's span, for the one-sample rule below */
        for (int k = 0; k < 4; k++) {
            int sy = y * 4 + k;
            if (sy < yh || sy >= yl) continue;
            s64 xmaj = (s64)xh + (((s64)dxh * (sy - ytop * 4)) >> 2);
            s64 xmin = sy < ym ? (s64)xm + (((s64)dxm * (sy - ytop * 4)) >> 2)
                               : (s64)xl + (((s64)dxl * (sy - ym)) >> 2);
            s64 L = lft ? xmaj : xmin, R = lft ? xmin : xmaj;
            s64 a = (L + 8191) >> 14, b = (R + 8191) >> 14;
            if (a < -0x100000) a = -0x100000;
            if (b > 0x100000) b = 0x100000;
            if (b <= a) continue;
            if (k == 0) { s0l = (int)a; s0r = (int)b; }
            nl[nv] = (int)a; nr[nv] = (int)b; nv++;
            if (a < pmin) pmin = (int)a;
            if (b > pmax) pmax = (int)b;
            int fl = (int)((a + 3) >> 2), fr = (int)(b >> 2);
            if (fl > fullL) fullL = fl;
            if (fr < fullR) fullR = fr;
        }
        if (!nv) continue;
        int px0 = pmin >> 2, px1 = (pmax - 1) >> 2;
        if (px0 < sx0) px0 = sx0;
        if (px1 > sx1 - 1) px1 = sx1 - 1;
        if (px0 > px1) continue;

        s64 dy = y - ytop;
        s64 xline = (s64)xh + (s64)dxh * dy;
        s64 off = ((s64)px0 << 16) - xline;
        s32 sc[4], tc[4], zc = 0;
        s32 sdx[4], tdx[4];
        for (int c = 0; c < 4; c++) {
            s64 e = (s64)sh[0][c] + (s64)sh[2][c] * dy;
            sc[c] = (s32)(e + (((s64)sh[1][c] * off) >> 16));
            sdx[c] = sh[1][c];
        }
        if (has_tex) {
            for (int c = 0; c < 4; c++) {
                s64 e = (s64)tx[0][c] + (s64)tx[2][c] * dy;
                tc[c] = (s32)(e + (((s64)tx[1][c] * off) >> 16));
                tdx[c] = tx[1][c];
            }
        } else { for (int c = 0; c < 4; c++) { tc[c] = 0; tdx[c] = 0; } }
        if (has_z) {
            s64 e = (s64)zz[0] + (s64)zz[2] * dy;
            zc = (s32)(e + (((s64)zz[1] * off) >> 16));
        }

        pixin pi;
        memset(&pi, 0, sizeof pi);
        pi.tile = tile; pi.maxlevel = maxlevel; pi.persp = d->m.persp;
        pi.dsdx = tdx[0]; pi.dtdx = tdx[1]; pi.dwdx = tdx[2];
        pi.dsdy = tx[3][0]; pi.dtdy = tx[3][1]; pi.dwdy = tx[3][2];
        pi.dzm = dzm;

        for (int px = px0; px <= px1; px++) {
            int cvg;
            if (px >= fullL && px < fullR) cvg = nv * 2;
            else {
                int sum = 0, q0 = px * 4, q1 = q0 + 4;
                for (int i = 0; i < nv; i++) {
                    int lo = nl[i] > q0 ? nl[i] : q0, hi = nr[i] < q1 ? nr[i] : q1;
                    if (hi > lo) sum += hi - lo;
                }
                cvg = (sum + 1) >> 1;
            }
            /* Without antialiasing a pixel belongs to the triangle that covers one fixed sample in
               it: the first quarter of its first subscanline. Triangles that share an edge split
               those samples exactly, so a pixel under a seam or a corner where several meet is
               drawn once. (Drawing only pixels at least half covered left holes where four
               triangles each covered less than half, e.g. at the corners of OoT's backdrop tiles.) */
            int own = s0l <= px * 4 && px * 4 < s0r;
            if (cvg && (fill || d->m.aa_en || own)) {
                pi.r = clamp8(sc[0]); pi.g = clamp8(sc[1]); pi.b = clamp8(sc[2]); pi.a = clamp8(sc[3]);
                pi.s = tc[0]; pi.t = tc[1]; pi.w = tc[2];
                int z = zc < 0 ? 0 : zc >> 13;
                pi.z = z > 0x3FFFF ? 0x3FFFF : z;
                draw_pixel(n, px, y, cvg, &pi);
            }
            for (int c = 0; c < 4; c++) { sc[c] += sdx[c]; tc[c] += tdx[c]; }
            zc += zz[1];
        }
        d->pipebusy += (u32)(px1 - px0 + 1);
    }
}

/* ───────────────────────── rectangles ───────────────────────── */

static void rdp_fill_rect(n64 *n, const u32 *w) {
    rdp *d = &n->dp;
    int xl = (w[0] >> 12) & 0xFFF, yl = w[0] & 0xFFF, xh = (w[1] >> 12) & 0xFFF, yh = w[1] & 0xFFF;
    int cy = d->m.cycle;
    int x0 = xh >> 2, y0 = yh >> 2, x1, y1;
    if (cy >= CY_COPY) { x1 = (xl >> 2) + 1; y1 = (yl >> 2) + 1; }
    else { x1 = (xl + 3) >> 2; y1 = (yl + 3) >> 2; }
    int sx0 = d->sc_xh >> 2, sx1 = (d->sc_xl + 3) >> 2, sy0 = d->sc_yh >> 2, sy1 = (d->sc_yl + 3) >> 2;
    if (x0 < sx0) x0 = sx0;
    if (y0 < sy0) y0 = sy0;
    if (x1 > sx1) x1 = sx1;
    if (y1 > sy1) y1 = sy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 >= x1 || y0 >= y1) return;

    if (cy == CY_FILL) {
        u32 bpp = d->ci_siz == 3 ? 4 : d->ci_siz == 2 ? 2 : 1;
        for (int y = y0; y < y1; y++) {
            if (d->sc_f && (y & 1) != d->sc_o) continue;
            u32 row = d->ci_addr + (u32)y * d->ci_w * bpp;
            if (bpp == 2) {
                u16 ev = (u16)(d->fill >> 16), od = (u16)d->fill;
                for (int x = x0; x < x1; x++) wr16(n, row + (u32)x * 2, (x & 1) ? od : ev);
            } else if (bpp == 4) {
                for (int x = x0; x < x1; x++) wr32(n, row + (u32)x * 4, d->fill);
            } else {
                for (int x = x0; x < x1; x++)
                    n->rdram[(row + (u32)x) & RMASK] = (u8)(d->fill >> (24 - 8 * (x & 3)));
            }
        }
        d->pipebusy += (u32)((x1 - x0) * (y1 - y0));
        return;
    }
    /* a plain rectangle in 1/2-cycle mode: no texture, and its shade colour is 0 (the command has
       no shade). Majora's Mask draws the letterbox edges this way with colour = shade, blended by
       shade alpha, to set coverage only: with a white shade they came out as white lines. */
    pixin pi;
    memset(&pi, 0, sizeof pi);
    pi.direct = 1; pi.no_lod = 1;
    for (int y = y0; y < y1; y++) {
        if (d->sc_f && (y & 1) != d->sc_o) continue;
        for (int x = x0; x < x1; x++) draw_pixel(n, x, y, 8, &pi);
    }
}

static void rdp_tex_rect(n64 *n, const u32 *w, int flip) {
    rdp *d = &n->dp;
    int xl = (w[0] >> 12) & 0xFFF, yl = w[0] & 0xFFF, xh = (w[1] >> 12) & 0xFFF, yh = w[1] & 0xFFF;
    int tile = (w[1] >> 24) & 7;
    int S = sx(w[2] >> 16, 16), T = sx(w[2], 16), DsDx = sx(w[3] >> 16, 16), DtDy = sx(w[3], 16);
    int cy = d->m.cycle;
    int x0 = xh >> 2, y0 = yh >> 2, x1, y1;
    if (cy >= CY_COPY) { x1 = (xl >> 2) + 1; y1 = (yl >> 2) + 1; }
    else { x1 = (xl + 3) >> 2; y1 = (yl + 3) >> 2; }
    int bx = x0, by = y0;
    int sx0 = d->sc_xh >> 2, sx1 = (d->sc_xl + 3) >> 2, sy0 = d->sc_yh >> 2, sy1 = (d->sc_yl + 3) >> 2;
    if (x0 < sx0) x0 = sx0;
    if (y0 < sy0) y0 = sy0;
    if (x1 > sx1) x1 = sx1;
    if (y1 > sy1) y1 = sy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 >= x1 || y0 >= y1) return;

    if (cy == CY_COPY) {
        u32 bpp = d->ci_siz == 3 ? 4 : 2;
        const rdp_tile *tl = &d->tiles[tile];
        for (int y = y0; y < y1; y++) {
            if (d->sc_f && (y & 1) != d->sc_o) continue;
            for (int x = x0; x < x1; x++) {
                int s, t;
                int ox = x - bx, oy = y - by;
                if (!flip) { s = S + ((ox * DsDx) >> 7); t = T + ((oy * DtDy) >> 5); }
                else { s = S + ((oy * DsDx) >> 5); t = T + ((ox * DtDy) >> 7); }
                u32 c = tex_sample(d, tl, s, t, 0);
                u32 off = d->ci_addr + ((u32)y * d->ci_w + (u32)x) * bpp;
                if (d->m.alpha_cmp && (c & 255) == 0) continue;
                if (bpp == 2) {
                    /* a 16-bit texel is copied as it is; others are repacked from RGBA */
                    u16 v;
                    if (tl->siz == 2 && tl->fmt == 0 && !d->m.tlut_en)
                        v = be16(d->tmem + 0); /* replaced below */
                    v = (u16)(((c >> 27) & 31) << 11 | ((c >> 19) & 31) << 6 | ((c >> 11) & 31) << 1 |
                              ((c & 255) ? 1 : 0));
                    wr16(n, off, v);
                } else wr32(n, off, c);
            }
        }
        d->pipebusy += (u32)((x1 - x0) * (y1 - y0));
        return;
    }
    pixin pi;
    memset(&pi, 0, sizeof pi);
    pi.r = pi.g = pi.b = pi.a = 255; pi.direct = 1; pi.no_lod = 1; pi.tile = tile;
    for (int y = y0; y < y1; y++) {
        if (d->sc_f && (y & 1) != d->sc_o) continue;
        for (int x = x0; x < x1; x++) {
            int ox = x - bx, oy = y - by;
            if (!flip) { pi.s = S + ((ox * DsDx) >> 5); pi.t = T + ((oy * DtDy) >> 5); }
            else { pi.s = S + ((oy * DsDx) >> 5); pi.t = T + ((ox * DtDy) >> 5); }
            draw_pixel(n, x, y, 8, &pi);
        }
    }
    d->pipebusy += (u32)((x1 - x0) * (y1 - y0));
}

/* ───────────────────────── texture loading ───────────────────────── */

static inline u32 siz_bytes_x2(int siz) { return siz == 0 ? 1 : siz == 1 ? 2 : siz == 2 ? 4 : 8; } /* twice bytes */

static void rdp_load_block(n64 *n, u32 w0, u32 w1) {
    rdp *d = &n->dp;
    int sl = (w0 >> 12) & 0xFFF, tl_ = w0 & 0xFFF, tile = (w1 >> 24) & 7;
    int sh = (w1 >> 12) & 0xFFF, dxt = w1 & 0xFFF;
    const rdp_tile *t = &d->tiles[tile];
    int count = sh - sl + 1;
    if (count <= 0) return;
    u32 src = d->ti_addr + ((u32)tl_ * d->ti_w + (u32)sl) * (siz_bytes_x2(d->ti_siz) / 2 ? siz_bytes_x2(d->ti_siz) / 2 : 1);
    if (d->ti_siz == 0) src = d->ti_addr + (((u32)tl_ * d->ti_w + (u32)sl) >> 1);
    u32 tm = (u32)t->tmem;
    if (d->ti_siz == 3) {
        int words = (count + 3) / 4;
        for (int i = 0; i < words; i++) {
            u32 row = ((u32)i * 2 * (u32)dxt) >> 11;     /* dxt counts 8 bytes of RAM; these are 16 */
            u32 odd = (row & 1) ? 4 : 0;
            for (int k = 0; k < 4; k++) {
                u32 s = src + (u32)(i * 4 + k) * 4;
                u32 o = ((tm * 8 + (u32)i * 8 + (u32)k * 2) ^ odd) & 0x7FF;
                d->tmem[o] = rd8(n, s); d->tmem[o + 1] = rd8(n, s + 1);
                d->tmem[o + 0x800] = rd8(n, s + 2); d->tmem[o + 0x801] = rd8(n, s + 3);
            }
        }
    } else {
        u32 bytes = d->ti_siz == 0 ? (u32)(count + 1) / 2 : (u32)count * (siz_bytes_x2(d->ti_siz) / 2);
        u32 words = (bytes + 7) / 8;
        for (u32 i = 0; i < words; i++) {
            u32 row = (i * (u32)dxt) >> 11;
            u32 odd = (row & 1) ? 4 : 0;
            for (int k = 0; k < 8; k++)
                d->tmem[((tm * 8 + i * 8 + (u32)k) ^ odd) & 0xFFF] = rd8(n, src + i * 8 + (u32)k);
        }
    }
    d->tmem_cnt += (u32)count;
}

static void rdp_load_tile(n64 *n, u32 w0, u32 w1) {
    rdp *d = &n->dp;
    int sl = ((w0 >> 12) & 0xFFF) >> 2, tl_ = (w0 & 0xFFF) >> 2, tile = (w1 >> 24) & 7;
    int sh = ((w1 >> 12) & 0xFFF) >> 2, th = (w1 & 0xFFF) >> 2;
    const rdp_tile *t = &d->tiles[tile];
    int cnt = sh - sl + 1;
    if (cnt <= 0 || th < tl_) return;
    for (int row = tl_; row <= th; row++) {
        int r = row - tl_;
        u32 odd = (r & 1) ? 4 : 0;
        u32 dbase = (u32)t->tmem * 8 + (u32)r * t->line * 8;
        u32 sidx = (u32)row * d->ti_w + (u32)sl;
        if (d->ti_siz == 3) {
            for (int i = 0; i < cnt; i++) {
                u32 s = d->ti_addr + (sidx + (u32)i) * 4;
                u32 o = ((dbase + (u32)i * 2) ^ odd) & 0x7FF;
                d->tmem[o] = rd8(n, s); d->tmem[o + 1] = rd8(n, s + 1);
                d->tmem[o + 0x800] = rd8(n, s + 2); d->tmem[o + 0x801] = rd8(n, s + 3);
            }
        } else if (d->ti_siz == 0) {
            u32 s = d->ti_addr + (sidx >> 1);
            for (int i = 0; i < (cnt + 1) / 2; i++)
                d->tmem[((dbase + (u32)i) ^ odd) & 0xFFF] = rd8(n, s + (u32)i);
        } else {
            u32 bs = d->ti_siz == 1 ? 1 : 2;
            u32 s = d->ti_addr + sidx * bs;
            for (u32 i = 0; i < (u32)cnt * bs; i++)
                d->tmem[((dbase + i) ^ odd) & 0xFFF] = rd8(n, s + i);
        }
    }
    d->tmem_cnt += (u32)(cnt * (th - tl_ + 1));
}

static void rdp_load_tlut(n64 *n, u32 w0, u32 w1) {
    rdp *d = &n->dp;
    int sl = ((w0 >> 12) & 0xFFF) >> 2, tl_ = (w0 & 0xFFF) >> 2, tile = (w1 >> 24) & 7;
    int sh = ((w1 >> 12) & 0xFFF) >> 2;
    const rdp_tile *t = &d->tiles[tile];
    int cnt = sh - sl + 1;
    if (cnt <= 0) return;
    u32 src = d->ti_addr + ((u32)tl_ * d->ti_w + (u32)sl) * 2;
    for (int i = 0; i < cnt; i++) {
        u16 v = rd16(n, src + (u32)i * 2);
        u32 o = ((u32)t->tmem * 8 + (u32)i * 8) & 0xFF8;
        for (int k = 0; k < 4; k++) wbe16(d->tmem + o + (u32)k * 2, v);
    }
}

/* ───────────────────────── command decoder ───────────────────────── */

static int cmd_len(u32 w0) {
    int c = (w0 >> 24) & 0x3F;
    if (c >= 8 && c <= 15) return 4 + ((c & 4) ? 8 : 0) + ((c & 2) ? 8 : 0) + ((c & 1) ? 2 : 0);
    if (c == 0x24 || c == 0x25) return 2;
    return 1;
}

static void rdp_exec(n64 *n, const u32 *w) {
    rdp *d = &n->dp;
    int c = (w[0] >> 24) & 0x3F;
    switch (c) {
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F:
        rdp_triangle(n, w, c);
        break;
    case 0x24: rdp_tex_rect(n, w, 0); break;
    case 0x25: rdp_tex_rect(n, w, 1); break;
    case 0x29: n64_irq_raise(n, MI_INTR_DP); break;
    case 0x2A:
        d->key_width[2] = (u16)((w[0] >> 0) & 0xFFF); d->key_width[1] = (u16)((w[0] >> 12) & 0xFFF);
        d->key_center[1] = (u8)(w[1] >> 24); d->key_scale[1] = (u8)(w[1] >> 16);
        d->key_center[2] = (u8)(w[1] >> 8); d->key_scale[2] = (u8)w[1];
        rdp_set_const(d);
        break;
    case 0x2B:
        d->key_width[0] = (u16)((w[1] >> 16) & 0xFFF);
        d->key_center[0] = (u8)(w[1] >> 8); d->key_scale[0] = (u8)w[1];
        rdp_set_const(d);
        break;
    case 0x2C: {
        u64 v = (u64)(w[0] & 0x00FFFFFF) << 32 | w[1];
        for (int i = 0; i < 6; i++) d->convert[i] = (s16)sx((u32)(v >> (45 - 9 * i)) & 0x1FF, 9);
        rdp_set_const(d);
        break;
    }
    case 0x2D:
        d->sc_xh = (w[0] >> 12) & 0xFFF; d->sc_yh = w[0] & 0xFFF;
        d->sc_xl = (w[1] >> 12) & 0xFFF; d->sc_yl = w[1] & 0xFFF;
        d->sc_f = (w[1] >> 25) & 1; d->sc_o = (w[1] >> 24) & 1;
        break;
    case 0x2E: d->prim_z = (u16)(w[1] >> 16); d->prim_dz = (u16)w[1]; break;
    case 0x2F: d->om0 = w[0]; d->om1 = w[1]; rdp_derive(d); break;
    case 0x30: rdp_load_tlut(n, w[0], w[1]); break;
    case 0x32: {
        rdp_tile *t = &d->tiles[(w[1] >> 24) & 7];
        t->sl = (w[0] >> 12) & 0xFFF; t->tl = w[0] & 0xFFF;
        t->sh = (w[1] >> 12) & 0xFFF; t->th = w[1] & 0xFFF;
        break;
    }
    case 0x33: rdp_load_block(n, w[0], w[1]); break;
    case 0x34: rdp_load_tile(n, w[0], w[1]); break;
    case 0x35: {
        rdp_tile *t = &d->tiles[(w[1] >> 24) & 7];
        t->fmt = (w[0] >> 21) & 7; t->siz = (w[0] >> 19) & 3;
        t->line = (w[0] >> 9) & 0x1FF; t->tmem = w[0] & 0x1FF;
        t->pal = (w[1] >> 20) & 15;
        t->ct = (w[1] >> 19) & 1; t->mt = (w[1] >> 18) & 1;
        t->mask_t = (w[1] >> 14) & 15; t->shift_t = (w[1] >> 10) & 15;
        t->cs = (w[1] >> 9) & 1; t->ms = (w[1] >> 8) & 1;
        t->mask_s = (w[1] >> 4) & 15; t->shift_s = w[1] & 15;
        break;
    }
    case 0x36: rdp_fill_rect(n, w); break;
    case 0x37: d->fill = w[1]; break;
    case 0x38: for (int i = 0; i < 4; i++) d->fog[i] = (u8)(w[1] >> (24 - 8 * i)); break;
    case 0x39: for (int i = 0; i < 4; i++) d->blend[i] = (u8)(w[1] >> (24 - 8 * i)); break;
    case 0x3A:
        for (int i = 0; i < 4; i++) d->prim[i] = (u8)(w[1] >> (24 - 8 * i));
        d->prim_lod_frac = (u8)w[0]; d->prim_min_lod = (w[0] >> 8) & 31;
        rdp_set_prim_env(d);
        break;
    case 0x3B:
        for (int i = 0; i < 4; i++) d->env[i] = (u8)(w[1] >> (24 - 8 * i));
        rdp_set_prim_env(d);
        break;
    case 0x3C: d->cc0 = w[0]; d->cc1 = w[1]; rdp_derive(d); break;
    case 0x3D:
        d->ti_fmt = (w[0] >> 21) & 7; d->ti_siz = (w[0] >> 19) & 3;
        d->ti_w = (u16)((w[0] & 0x3FF) + 1); d->ti_addr = w[1] & 0x03FFFFFF;
        break;
    case 0x3E: d->z_addr = w[1] & 0x03FFFFFF; break;
    case 0x3F:
        d->ci_fmt = (w[0] >> 21) & 7; d->ci_siz = (w[0] >> 19) & 3;
        d->ci_w = (u16)((w[0] & 0x3FF) + 1); d->ci_addr = w[1] & 0x03FFFFFF;
        break;
    default: break;   /* NOP and the SYNC_* commands that do nothing here */
    }
}

static inline u32 fetch32(const n64 *n, const rdp *d, u32 a) {
    if (d->xbus) return be32(n->sp.dmem + (a & 0xFFC));
    return be32(n->rdram + (a & RMASK & ~3u));
}

static void rdp_run(n64 *n) {
    rdp *d = &n->dp;
    u32 cur = d->dpc_current, end = d->dpc_end;
    int guard = 0;
    while (cur != end && (cur < end || d->xbus) && guard < (1 << 22)) {
        d->cb[d->cb_n++] = fetch32(n, d, cur);
        d->cb[d->cb_n++] = fetch32(n, d, cur + 4);
        cur += 8; guard++;
        if (d->xbus) cur &= 0xFFF;
        int need = cmd_len(d->cb[0]) * 2;
        if (d->cb_n >= need) {
            rdp_exec(n, d->cb);
            d->cb_n = 0;
        }
    }
    d->dpc_current = cur;
    d->clock += (u32)guard * 4;
    d->bufbusy += (u32)guard;
}

/* ───────────────────────── registers ───────────────────────── */

u32 rdp_reg_read(n64 *n, u32 paddr) {
    rdp *d = &n->dp;
    if (paddr >= 0x04200000u) return d->dps[(paddr >> 2) & 3];
    switch ((paddr >> 2) & 7) {
    case 0: return d->dpc_start;
    case 1: return d->dpc_end;
    case 2: return d->dpc_current;
    case 3: {
        u32 s = ST_CBUF_READY;
        if (d->xbus) s |= ST_XBUS;
        if (d->freeze) s |= ST_FREEZE;
        if (d->flush) s |= ST_FLUSH;
        if (d->end_valid) s |= ST_END_VALID;
        if (d->start_valid) s |= ST_START_VALID;
        return s;
    }
    case 4: return d->clock & 0xFFFFFF;
    case 5: return d->bufbusy;
    case 6: return d->pipebusy;
    default: return d->tmem_cnt;
    }
}

static void rdp_kick(n64 *n) {
    rdp *d = &n->dp;
    if (d->freeze) { d->pending_run = 1; return; }
    d->pending_run = 0;
    d->end_valid = 0;
    rdp_run(n);
}

void rdp_reg_write(n64 *n, u32 paddr, u32 val) {
    rdp *d = &n->dp;
    if (paddr >= 0x04200000u) { d->dps[(paddr >> 2) & 3] = val; return; }
    switch ((paddr >> 2) & 7) {
    case 0:
        if (!d->start_valid) { d->start_pending = val & 0x00FFFFF8u; d->start_valid = 1; }
        break;
    case 1:
        if (d->start_valid) {
            d->dpc_current = d->start_pending;
            d->dpc_start = d->start_pending;
            d->start_valid = 0;
        }
        d->dpc_end = val & 0x00FFFFF8u;
        d->end_valid = 1;
        rdp_kick(n);
        break;
    case 3:
        if (val & 1) d->xbus = 0;
        if (val & 2) d->xbus = 1;
        if (val & 4) { d->freeze = 0; if (d->pending_run) rdp_kick(n); }
        if (val & 8) d->freeze = 1;
        if (val & 0x10) d->flush = 0;
        if (val & 0x20) d->flush = 1;
        if (val & 0x40) d->tmem_cnt = 0;
        if (val & 0x80) d->pipebusy = 0;
        if (val & 0x100) d->bufbusy = 0;
        if (val & 0x200) d->clock = 0;
        break;
    default: break;
    }
}

/* ───────────────────────── for the high-level path (hle_gfx.c) ───────────────────────── */

void rdp_hle_cmd(n64 *n, const u32 *w) { rdp_exec(n, w); }

u32 rdp_hle_texel(const rdp *d, int tile, int s, int t) {
    return tex_at(d, &d->tiles[tile & 7], s, t);
}
