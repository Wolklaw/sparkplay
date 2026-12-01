/* Spark Play 3DS core: the PICA200 procedural texture unit ("texture unit 3").
 *
 * Instead of reading memory, this unit computes a colour from a texture coordinate:
 *
 *   (u, v) -> |u|, |v| -> + 2D noise -> |u|, |v| -> shift -> clamp/repeat/mirror
 *          -> one value from a fixed function of u and v (u, u², u+v, sqrt(u²+v²)...)
 *          -> a game-supplied mapping table -> a 1D colour table (optionally mipmapped)
 *
 * with a second function and mapping table for alpha when the game asks for it.
 *
 * Sources: the register layout from libctru's gpu headers and citro3d's C3D_ProcTex
 * (interface documentation only), and the pipeline, noise generator, shift, clamp and
 * combining functions from fincs' public "Random PICA200 RE Notes" (the PRNG was worked
 * out by MerryMage, wwylele and fincs). Two things are not documented anywhere we could
 * find and are our own choice: the 1D colour table is indexed like the 128-entry tables
 * (value × entries, forward differences to the next entry), and its mipmap levels start
 * at the offsets in PROCTEX5 bits 8-31 (citro3d's default 0x80, 0xC0, 0xE0 is exactly
 * a 128-entry chain of halving levels). */
#include "pica.h"
#include <math.h>
#include <string.h>

enum {
    R_TEXCFG = 0x080,
    R_PROCTEX0 = 0x0A8,   /* clamp, functions, noise on, shift, LOD bias low byte (20-27) */
    R_PROCTEX1 = 0x0A9,   /* u noise amplitude (s3.12) and phase (f16) */
    R_PROCTEX2 = 0x0AA,   /* v noise amplitude and phase */
    R_PROCTEX3 = 0x0AB,   /* u and v noise frequency (f16) */
    R_PROCTEX4 = 0x0AC,   /* colour filter, table width, LOD bias high bits */
    R_PROCTEX5 = 0x0AD,   /* table offset, mip level offsets */
};

/* the five tables behind PROCTEX_LUT (0x0AF bits 8-11) */
enum { T_NOISE = 0, T_RGBMAP = 2, T_ALPHAMAP = 3, T_COLOR = 4, T_COLORDIF = 5 };

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static float f16(u32 v) {   /* 1.5.10 */
    v &= 0xFFFF;
    u32 e = v >> 10 & 31, m = v & 0x3FF;
    float f = e ? ldexpf((float)(m | 0x400), (int)e - 25) : ldexpf((float)m, -24);
    return v & 0x8000 ? -f : f;
}

/* A 128-entry table: 12-bit value (bits 0-11) and a signed 12-bit step to the next
 * entry (bits 12-23), both in units of 1/4095 */
static void load_table(const u32 *src, pica_ptable *t) {
    for (int i = 0; i < 128; i++) {
        t->val[i] = (float)(src[i] & 0xFFF) / 4095.0f;
        t->diff[i] = (float)((s32)(src[i] << 8) >> 20) / 4095.0f;
    }
}

static float lookup(const pica_ptable *t, float x) {
    x = clampf(x, 0.0f, 1.0f) * 128.0f;
    int i = (int)x;
    if (i > 127) i = 127;
    return t->val[i] + t->diff[i] * (x - (float)i);
}

void pica_proctex_setup(const n3ds_pica *p, pica_proctex *pt) {
    const u32 *r = p->regs;
    u32 cfg = r[R_TEXCFG];
    pt->on = cfg >> 10 & 1;
    if (!pt->on) return;
    pt->coord = (int)(cfg >> 8 & 3);
    if (pt->coord > 2) pt->coord = 2;
    u32 p0 = r[R_PROCTEX0], p4 = r[R_PROCTEX4], p5 = r[R_PROCTEX5];
    pt->clamp[0] = p0 & 7, pt->clamp[1] = p0 >> 3 & 7;
    pt->rgb_func = p0 >> 6 & 15, pt->alpha_func = p0 >> 10 & 15;
    pt->separate = p0 >> 14 & 1;
    pt->noise = p0 >> 15 & 1;
    pt->shift[0] = p0 >> 16 & 3, pt->shift[1] = p0 >> 18 & 3;
    pt->bias = f16((p0 >> 20 & 0xFF) | (p4 >> 19 & 0xFF) << 8);
    if (!(pt->bias == pt->bias)) pt->bias = 0;   /* NaN */
    if (pt->noise) {
        pt->ampl[0] = (float)(s16)(r[R_PROCTEX1] & 0xFFFF) / 4096.0f;
        pt->ampl[1] = (float)(s16)(r[R_PROCTEX2] & 0xFFFF) / 4096.0f;
        pt->phase[0] = f16(r[R_PROCTEX1] >> 16), pt->phase[1] = f16(r[R_PROCTEX2] >> 16);
        pt->freq[0] = f16(r[R_PROCTEX3]), pt->freq[1] = f16(r[R_PROCTEX3] >> 16);
        load_table(p->proc_lut[T_NOISE], &pt->noise_lut);
    }
    load_table(p->proc_lut[T_RGBMAP], &pt->rgb_lut);
    if (pt->separate) load_table(p->proc_lut[T_ALPHAMAP], &pt->alpha_lut);

    pt->filter = (int)(p4 & 7);
    if (pt->filter > 5) pt->filter = 1;
    int width = (int)(p4 >> 11 & 0xFF);
    pt->width[0] = width ? width : 1;
    pt->offset[0] = (int)(p5 & 0xFF);
    pt->levels = 1;
    if (pt->filter >= 2) {
        for (int l = 1; l < PROCTEX_LEVELS && (width >> l) >= 1; l++) {
            pt->width[l] = width >> l;
            pt->offset[l] = (int)(p5 >> (8 * l) & 0xFF);
            pt->levels = l + 1;
        }
    }
    /* colours are R in bits 0-7 up to A in 24-31; the difference table holds half the
     * signed step to the next colour per channel */
    const u32 *col = p->proc_lut[T_COLOR], *dif = p->proc_lut[T_COLORDIF];
    for (int i = 0; i < 256; i++)
        for (int k = 0; k < 4; k++) {
            pt->color[i][k] = (float)(col[i] >> (8 * k) & 0xFF);
            pt->cdiff[i][k] = (float)(s8)(dif[i] >> (8 * k) & 0xFF) * 2.0f;
        }
}

/* ───────────── noise ───────────── */

/* The noise generator gives 4-bit numbers on an integer grid, repeating every 144
 * (16 × 9) steps in both directions */
static int prng17(int v) {
    static const u8 h[16] = {0, 4, 10, 8, 4, 9, 7, 12, 5, 15, 13, 14, 11, 15, 2, 11};
    return ((v % 9 + 2) * 3 & 0xF) ^ h[(v / 9) & 0xF];
}

static float grid_rand(int x, int y) {
    static const u8 h[16] = {10, 2, 15, 8, 0, 7, 4, 5, 5, 13, 2, 6, 13, 9, 3, 14};
    int u2 = prng17(x), v2 = prng17(y);
    v2 += (u2 & 3) == 1 ? 4 : 0;
    v2 ^= (u2 & 1) * 6;
    v2 += 10 + u2;
    v2 &= 0xF;
    v2 ^= h[u2];
    return -1.0f + (float)v2 * 2.0f / 15.0f;
}

static int grid_cell(float g) {
    float m = fmodf(g, 144.0f);
    int i = (int)m;
    return i < 0 ? 0 : i > 143 ? 143 : i;
}

/* Perlin-style noise: random values at the grid points, blended across the cell with
 * the game's noise table (usually 3x² - 2x³) */
static float noise(const pica_proctex *pt, float u, float v) {
    float gu = 9.0f * pt->freq[0] * fabsf(u + pt->phase[0]);
    float gv = 9.0f * pt->freq[1] * fabsf(v + pt->phase[1]);
    if (!(gu < 1e9f) || !(gv < 1e9f)) return 0;
    float fu = gu - floorf(gu), fv = gv - floorf(gv);
    int x0 = grid_cell(floorf(gu)), y0 = grid_cell(floorf(gv));
    int x1 = (x0 + 1) % 144, y1 = (y0 + 1) % 144;
    float s = fu + fv;
    float g0 = grid_rand(x0, y0) * s;
    float g1 = grid_rand(x1, y0) * (s - 1.0f);
    float g2 = grid_rand(x0, y1) * (s - 1.0f);
    float g3 = grid_rand(x1, y1) * (s - 2.0f);
    float bu = lookup(&pt->noise_lut, fu), bv = lookup(&pt->noise_lut, fv);
    float a = g0 + (g1 - g0) * bu, b = g2 + (g3 - g2) * bu;
    return a + (b - a) * bv;
}

/* ───────────── shift, clamp, combine ───────────── */

static float shift(u32 mode, u32 clamp, float x, float other) {
    float off = clamp == 3 ? 1.0f : 0.5f;
    int o = (int)floorf(other);
    if (mode == 1) return x + off * (float)((o / 2) % 2);
    if (mode == 2) return x + off * (float)(((o + 1) / 2) % 2);
    return x;
}

static float clamp_mode(u32 mode, float x) {
    switch (mode) {
    case 0: return x > 1.0f ? 0.0f : x;                     /* clamp to zero */
    case 1: return x > 1.0f ? 1.0f : x;                     /* clamp to edge */
    case 2: return x - floorf(x);                           /* repeat */
    case 3: {                                               /* mirrored repeat */
        float i = floorf(x), f = x - i;
        return fmodf(i, 2.0f) == 0.0f ? f : 1.0f - f;
    }
    case 4: return x >= 0.5f ? 1.0f : 0.0f;                 /* pulse */
    }
    return x > 1.0f ? 1.0f : x;
}

static float combine(u32 fn, float u, float v) {
    float r;
    switch (fn) {
    case 0: r = u; break;
    case 1: r = u * u; break;
    case 2: r = v; break;
    case 3: r = v * v; break;
    case 4: r = (u + v) * 0.5f; break;
    case 5: r = (u * u + v * v) * 0.5f; break;
    case 6: r = sqrtf(u * u + v * v); break;
    case 7: r = u < v ? u : v; break;
    case 8: r = u > v ? u : v; break;
    case 9: r = ((u + v) * 0.5f + sqrtf(u * u + v * v)) * 0.5f; break;
    default: r = u; break;
    }
    return clampf(r, 0.0f, 1.0f);
}

/* The coordinate up to the mapping tables: the colour table position (0..1) and, when
 * alpha has its own function, the alpha (0..1) */
static float evaluate(const pica_proctex *pt, float u, float v, float *alpha) {
    u = fabsf(u), v = fabsf(v);
    float u0 = u, v0 = v;
    if (pt->noise) {
        float n = noise(pt, u, v);
        u = fabsf(u + pt->ampl[0] * n);
        v = fabsf(v + pt->ampl[1] * n);
    }
    u = shift(pt->shift[0], pt->clamp[0], u, v0);
    v = shift(pt->shift[1], pt->clamp[1], v, u0);
    u = clamp_mode(pt->clamp[0], u);
    v = clamp_mode(pt->clamp[1], v);
    if (pt->separate) *alpha = lookup(&pt->alpha_lut, combine(pt->alpha_func, u, v));
    return lookup(&pt->rgb_lut, combine(pt->rgb_func, u, v));
}

/* ───────────── colour table ───────────── */

static void color_level(const pica_proctex *pt, int level, int linear, float x, float out[4]) {
    int w = pt->width[level], base = pt->offset[level];
    float pos = clampf(x, 0.0f, 1.0f) * (float)w;
    int i = (int)pos;
    if (i > w - 1) i = w - 1;
    float f = linear ? pos - (float)i : 0.0f;
    if (f > 1.0f) f = 1.0f;
    int e = (base + i) & 0xFF;
    for (int k = 0; k < 4; k++) out[k] = pt->color[e][k] + pt->cdiff[e][k] * f;
}

int pica_proctex_needs_lod(const pica_proctex *pt) { return pt->on && pt->filter >= 2 && pt->levels > 1; }

float pica_proctex_lod(const pica_proctex *pt, float u, float v, float ux, float vx, float uy, float vy) {
    float a;
    float c = evaluate(pt, u, v, &a);
    float cx = evaluate(pt, ux, vx, &a), cy = evaluate(pt, uy, vy, &a);
    float w = (float)pt->width[0];
    float rho = fmaxf(fabsf(cx - c), fabsf(cy - c)) * w;
    return (rho > 0 ? log2f(rho) : -100.0f) + pt->bias;
}

void pica_proctex_sample(const pica_proctex *pt, float u, float v, float lod, u8 out[4]) {
    float alpha = 0;
    float x = evaluate(pt, u, v, &alpha);
    /* filters: 0 nearest, 1 linear, 2-5 nearest/linear within a level with the nearest
     * level (2, 3) or a blend of two levels (4, 5) */
    int f = pt->filter;
    int linear = f == 1 || f == 3 || f == 5;
    float c[4];
    if (f < 2 || pt->levels < 2 || lod <= 0.0f) {
        color_level(pt, 0, linear, x, c);
    } else {
        float maxl = (float)(pt->levels - 1);
        if (lod > maxl) lod = maxl;
        if (f <= 3) {
            int l = (int)ceilf(lod + 0.5f) - 1;
            if (l < 0) l = 0;
            if (l > pt->levels - 1) l = pt->levels - 1;
            color_level(pt, l, linear, x, c);
        } else {
            int l0 = (int)floorf(lod);
            float t = lod - (float)l0;
            color_level(pt, l0, linear, x, c);
            if (t > 0 && l0 + 1 < pt->levels) {
                float d[4];
                color_level(pt, l0 + 1, linear, x, d);
                for (int k = 0; k < 4; k++) c[k] += (d[k] - c[k]) * t;
            }
        }
    }
    for (int k = 0; k < 4; k++) {
        float q = clampf(c[k], 0.0f, 255.0f);
        out[k] = (u8)(q + 0.5f);
    }
    if (pt->separate) out[3] = (u8)(clampf(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
}
