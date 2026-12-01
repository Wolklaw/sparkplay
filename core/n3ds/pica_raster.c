/* Spark Play 3DS core: PICA200 rasterizer.
 *
 * Triangles arrive in clip space. They are clipped against the near (w > 0) and depth
 * (-w <= z <= 0) planes, plus a wide guard band so window coordinates stay small, then
 * mapped through the viewport and filled with edge functions at pixel centres. Each
 * fragment gets perspective-correct attributes, up to three textures, the six-stage
 * colour combiner, then the alpha, stencil and depth tests and blending or a logic op
 * (3dbrew, "GPU/Internal Registers").
 *
 * Buffers are tiled like everything else on the GPU: 8x8 tiles, Z order inside a tile.
 * Row 0 of a buffer or texture is the bottom (window y = 0, texture v = 0). */
#include "pica.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define GUARD 4.0f          /* clip x and y at 4x the viewport */
#define MAX_POLY 16

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline u8 to_u8(float v) { return (u8)(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

/* ───────────── clipping ───────────── */

static float plane_dist(const pica_vertex *v, int plane) {
    const float *p = &v->v[PV_POS];
    switch (plane) {
    case 0: return p[3] - 1e-5f;              /* w > 0 */
    case 1: return -p[2];                     /* z <= 0 */
    case 2: return p[2] + p[3];               /* z >= -w */
    case 3: return GUARD * p[3] - p[0];
    case 4: return GUARD * p[3] + p[0];
    case 5: return GUARD * p[3] - p[1];
    default: return GUARD * p[3] + p[1];
    }
}

static int clip(pica_vertex *poly, int n) {
    pica_vertex tmp[MAX_POLY];
    for (int plane = 0; plane < 7 && n >= 3; plane++) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            const pica_vertex *a = &poly[i], *b = &poly[(i + 1) % n];
            float da = plane_dist(a, plane), db = plane_dist(b, plane);
            if (da >= 0 && m < MAX_POLY) tmp[m++] = *a;
            if ((da >= 0) != (db >= 0) && m < MAX_POLY) {
                float t = da / (da - db);
                for (int k = 0; k < PV_COUNT; k++)
                    tmp[m].v[k] = a->v[k] + (b->v[k] - a->v[k]) * t;
                m++;
            }
        }
        memcpy(poly, tmp, sizeof(pica_vertex) * (size_t)m);
        n = m;
    }
    return n;
}

/* ───────────── buffers ───────────── */

typedef struct {
    u8 *color, *depth;
    u32 w, h, cfmt, cbpp, dfmt, dbpp;
} target;

static u32 tile_off(u32 x, u32 y, u32 w) {
    return ((y >> 3) * (w >> 3) + (x >> 3)) * 64 + pica_morton(x & 7, y & 7);
}

static const u32 depth_bytes[4] = {2, 0, 3, 4};

/* Render targets number their 16-bit formats RGBA5551 = 2, RGB565 = 3, the other way round
 * from display transfers, whose numbering pica_encode_color() uses */
static const u32 target_fmt[5] = {0, 1, 3, 2, 4};

static int get_target(n3ds *s, target *t) {
    const u32 *r = s->pica->regs;
    t->w = r[0x11E] & 0x7FF;
    t->h = (r[0x11E] >> 12 & 0x3FF) + 1;
    if (t->w < 8 || t->h < 8) return 0;
    t->cfmt = r[0x117] >> 16 & 7;
    if (t->cfmt > 4) return 0;
    t->cfmt = target_fmt[t->cfmt];
    t->cbpp = pica_color_bytes(t->cfmt);
    t->dfmt = r[0x116] & 3;
    t->dbpp = depth_bytes[t->dfmt];
    t->color = (r[0x112] | r[0x113]) & 0xF ? mem_phys(s, r[0x11D] << 3, t->w * t->h * t->cbpp) : NULL;
    t->depth = t->dbpp && (r[0x114] | r[0x115]) & 3 ? mem_phys(s, r[0x11C] << 3, t->w * t->h * t->dbpp)
                                                   : NULL;
    return t->color || t->depth;
}

/* ───────────── textures ───────────── */

static const u8 etc_mod[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42},
                                 {18, 60}, {24, 80}, {33, 106}, {47, 183}};

static void etc1_texel(u64 blk, u32 x, u32 y, u8 out[4]) {
    u32 hi = (u32)(blk >> 32), lo = (u32)blk;
    int diff = hi >> 1 & 1, flip = hi & 1;
    int second = flip ? y >= 2 : x >= 2;
    int base[3];
    if (diff) {
        for (int c = 0; c < 3; c++) {
            int v = hi >> (27 - c * 8) & 0x1F;
            if (second) {
                int d = hi >> (24 - c * 8) & 7;
                v += d >= 4 ? d - 8 : d;
            }
            v &= 0x1F;
            base[c] = v << 3 | v >> 2;
        }
    } else {
        for (int c = 0; c < 3; c++) {
            int v = hi >> (28 - c * 8 - (second ? 4 : 0)) & 0xF;
            base[c] = v * 17;
        }
    }
    u32 table = hi >> (second ? 2 : 5) & 7;
    u32 i = x * 4 + y;
    u32 lsb = lo >> i & 1, msb = lo >> (i + 16) & 1;
    int m = etc_mod[table][lsb];
    if (msb) m = -m;
    for (int c = 0; c < 3; c++) out[c] = (u8)clampi(base[c] + m, 0, 255);
    out[3] = 255;
}

static u8 x4(u32 v) { return (u8)((v & 15) * 17); }
static u8 x5(u32 v) { return (u8)((v & 31) << 3 | (v & 31) >> 2); }

/* Decoding an ETC1 texel means decoding most of its block, and bilinear filtering reads
 * four texels per pixel, mostly from blocks the pixels around it read too. So each
 * rasterizer thread keeps whole blocks decoded, looked up by the block's own bits (the
 * colour half, and the alpha half or all ones without one): the same bits always decode
 * the same, so a texture changing under the cache can't leave it stale. */
#define ETC_SETS 256
typedef struct {
    u64 blk[ETC_SETS], alpha[ETC_SETS];
    u32 px[ETC_SETS][16];         /* RGBA bytes, texel x * 4 + y */
    u8 valid[ETC_SETS];
} etc_cache;

static const u32 *etc_block(etc_cache *ec, u64 blk, u64 alpha) {
    u32 set = (u32)((blk * 0x9E3779B97F4A7C15ull ^ alpha * 0xD6E8FEB86659FD93ull) >> 56);
    if (ec->valid[set] && ec->blk[set] == blk && ec->alpha[set] == alpha) return ec->px[set];
    ec->valid[set] = 1, ec->blk[set] = blk, ec->alpha[set] = alpha;
    for (u32 i = 0; i < 16; i++) {
        u8 c[4];
        etc1_texel(blk, i >> 2, i & 3, c);
        c[3] = x4((u32)(alpha >> (i * 4)));
        memcpy(&ec->px[set][i], c, 4);
    }
    return ec->px[set];
}

/* Texel (x, y) of a texture in format fmt, w pixels wide */
static void texel(etc_cache *ec, const u8 *base, u32 fmt, u32 x, u32 y, u32 w, u8 c[4]) {
    if (fmt >= 12) {   /* ETC1 / ETC1A4: 4x4 blocks, four per 8x8 tile in Z order */
        u32 tile = (y >> 3) * (w >> 3) + (x >> 3);
        u32 sub = (x >> 2 & 1) | (y >> 2 & 1) << 1;
        u32 bs = fmt == 13 ? 16 : 8;
        const u8 *b = base + (tile * 4 + sub) * bs;
        u64 alpha = ~0ull, blk;
        if (fmt == 13) {
            memcpy(&alpha, b, 8);
            b += 8;
        }
        memcpy(&blk, b, 8);
        memcpy(c, &etc_block(ec, blk, alpha)[(x & 3) * 4 + (y & 3)], 4);
        return;
    }
    u32 i = tile_off(x, y, w);
    const u8 *p;
    u32 v;
    switch (fmt) {
    case 0: p = base + i * 4; c[0] = p[3], c[1] = p[2], c[2] = p[1], c[3] = p[0]; return;
    case 1: p = base + i * 3; c[0] = p[2], c[1] = p[1], c[2] = p[0], c[3] = 255; return;
    case 2: /* RGB5A1 */
        p = base + i * 2, v = p[0] | p[1] << 8;
        c[0] = x5(v >> 11), c[1] = x5(v >> 6), c[2] = x5(v >> 1), c[3] = v & 1 ? 255 : 0;
        return;
    case 3: /* RGB565 */
        p = base + i * 2, v = p[0] | p[1] << 8;
        c[0] = x5(v >> 11), c[1] = (u8)((v >> 5 & 63) << 2 | (v >> 5 & 63) >> 4), c[2] = x5(v);
        c[3] = 255;
        return;
    case 4: /* RGBA4 */
        p = base + i * 2, v = p[0] | p[1] << 8;
        c[0] = x4(v >> 12), c[1] = x4(v >> 8), c[2] = x4(v >> 4), c[3] = x4(v);
        return;
    case 5: p = base + i * 2; c[0] = c[1] = c[2] = p[1], c[3] = p[0]; return;   /* IA8 */
    case 6: p = base + i * 2; c[0] = p[1], c[1] = p[0], c[2] = 0, c[3] = 255; return;   /* HILO8 */
    case 7: c[0] = c[1] = c[2] = base[i], c[3] = 255; return;   /* I8 */
    case 8: c[0] = c[1] = c[2] = 0, c[3] = base[i]; return;     /* A8 */
    case 9: v = base[i]; c[0] = c[1] = c[2] = x4(v >> 4), c[3] = x4(v); return;   /* IA4 */
    case 10: v = base[i / 2] >> (i & 1 ? 4 : 0); c[0] = c[1] = c[2] = x4(v), c[3] = 255; return;
    case 11: v = base[i / 2] >> (i & 1 ? 4 : 0); c[0] = c[1] = c[2] = 0, c[3] = x4(v); return;
    }
    c[0] = c[1] = c[2] = 0, c[3] = 255;
}

static const u32 texel_bits[14] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8};

#define TEX_LEVELS 11       /* 1024 down to 1 would be 11; textures stop at 8x8 */

typedef struct {
    const u8 *data;
    int w, h;
} texlevel;

typedef struct {
    texlevel lv[6][TEX_LEVELS];   /* [face][level]: one face unless it is a cube map */
    u32 fmt, wrap_s, wrap_t, type;
    int mag_linear, min_linear, mip_linear;
    int min_level, max_level;     /* LOD is clamped to these */
    float bias;                   /* added to the computed LOD */
    int need_lod;                 /* the level or the filter depends on the LOD */
    int cube;
    int shadow;                   /* unit 0 only: a shadow map, compared against depth */
    u8 border[4];
} texunit;

static const u32 unit_base[3] = {0x081, 0x091, 0x099};
static const u32 unit_fmt[3] = {0x08E, 0x096, 0x09E};

static u32 level_bytes(int w, int h, u32 fmt) { return (u32)w * (u32)h * texel_bits[fmt] / 8; }

/* Reads a texture unit's registers. Per unit: border colour, size (height in bits 0-10,
 * width in 16-26), parameters (bit 1 magnification filter, bit 2 minification filter,
 * bits 8-10 and 12-14 the t and s wrap modes, bit 24 the filter between mipmap levels,
 * bits 28-30 the texture type), LOD (a signed 1.4.8 bias in bits 0-12, the highest
 * level in bits 16-19, the lowest in 24-27), then the address. Levels follow each other,
 * each half the size of the one before. Unit 0's cube maps have six faces at the
 * addresses in 0x085-0x08A; faces 2-6 give the low 22 bits and share the top ones with
 * the first face. */
static int get_texture(n3ds *s, int u, texunit *t) {
    const u32 *r = s->pica->regs;
    u32 b = unit_base[u];
    int h = (int)(r[b + 1] & 0x7FF), w = (int)(r[b + 1] >> 16 & 0x7FF);
    u32 param = r[b + 2], lod = r[b + 3];
    t->mag_linear = param >> 1 & 1;
    t->min_linear = param >> 2 & 1;
    t->mip_linear = param >> 24 & 1;
    t->wrap_t = param >> 8 & 7;
    t->wrap_s = param >> 12 & 7;
    t->type = param >> 28 & 7;
    if (u && t->type != 0) t->type = 0;     /* only unit 0 has the other types */
    if (t->type == 5) return 0;             /* disabled */
    t->fmt = r[unit_fmt[u]] & 0xF;
    u32 c = r[b];
    t->border[0] = (u8)c, t->border[1] = (u8)(c >> 8), t->border[2] = (u8)(c >> 16), t->border[3] = (u8)(c >> 24);
    if (t->fmt > 13 || w < 8 || h < 8) return 0;
    int levels = 1;
    while (levels < TEX_LEVELS && w >> levels >= 8 && h >> levels >= 8) levels++;
    t->max_level = (int)(lod >> 16 & 15);
    if (t->max_level > levels - 1) t->max_level = levels - 1;
    t->min_level = (int)(lod >> 24 & 15);
    if (t->min_level > t->max_level) t->min_level = t->max_level;
    t->bias = (float)((s32)(lod << 19) >> 19) / 256.0f;
    t->cube = t->type == 1 || t->type == 4;
    t->shadow = t->type == 2 || t->type == 4;
    int faces = t->cube ? 6 : 1;
    for (int f = 0; f < faces; f++) {
        u32 addr = r[b + 4];
        if (f) addr = (addr & ~0x3FFFFFu) | (r[0x085 + f] & 0x3FFFFF);
        u32 total = 0;
        for (int l = 0; l <= t->max_level; l++) total += level_bytes(w >> l, h >> l, t->fmt);
        const u8 *d = mem_phys(s, addr << 3, total);
        if (!d) {   /* the chain runs off the end of memory: keep the levels that fit */
            d = mem_phys(s, addr << 3, level_bytes(w, h, t->fmt));
            if (!d) return 0;
            t->max_level = t->min_level = 0;
        }
        for (int l = 0; l <= t->max_level; l++) {
            t->lv[f][l] = (texlevel){d, w >> l, h >> l};
            d += level_bytes(w >> l, h >> l, t->fmt);
        }
    }
    t->need_lod = t->max_level > t->min_level || (!t->min_level && t->mag_linear != t->min_linear);
    return 1;
}

/* Wraps texel coordinate i into [0, n); -1 means use the border colour */
static int wrap(int i, int n, u32 mode) {
    if ((u32)i < (u32)n) return i;                           /* inside: every mode agrees */
    if (!(n & (n - 1))) {                                    /* sizes are powers of two */
        if (mode == 2) return i & (n - 1);
        if (mode == 3) {
            int q = i & (2 * n - 1);
            return q < n ? q : 2 * n - 1 - q;
        }
    }
    switch (mode) {
    case 1: return i < 0 || i >= n ? -1 : i;                 /* clamp to border */
    case 2: return ((i % n) + n) % n;                        /* repeat */
    case 3: {                                                /* mirrored repeat */
        int p = ((i % (2 * n)) + 2 * n) % (2 * n);
        return p < n ? p : 2 * n - 1 - p;
    }
    }
    return clampi(i, 0, n - 1);                              /* clamp to edge */
}

static void fetch(etc_cache *ec, const texunit *t, const texlevel *l, int x, int y, u8 c[4]) {
    x = wrap(x, l->w, t->wrap_s);
    y = wrap(y, l->h, t->wrap_t);
    if (x < 0 || y < 0) {
        memcpy(c, t->border, 4);
        return;
    }
    texel(ec, l->data, t->fmt, (u32)x, (u32)(l->h - 1 - y), (u32)l->w, c);
}

typedef float v4f __attribute__((vector_size(16)));
typedef int v4i __attribute__((vector_size(16)));
typedef u8 v4b __attribute__((vector_size(4)));

static inline v4f texf(const u8 c[4]) {
    v4b b;
    memcpy(&b, c, 4);
    return __builtin_convertvector(b, v4f);
}

/* The four texels around (x0, y0) for bilinear filtering: each axis wraps once, and
 * when all four sit in one ETC1 block the block is looked up once */
static void quad(etc_cache *ec, const texunit *t, const texlevel *l, int x0, int y0, u8 c[4][4]) {
    int xs[2] = {wrap(x0, l->w, t->wrap_s), wrap(x0 + 1, l->w, t->wrap_s)};
    int ys[2] = {wrap(y0, l->h, t->wrap_t), wrap(y0 + 1, l->h, t->wrap_t)};
    u32 w = (u32)l->w;
    if (t->fmt >= 12 && (xs[0] | xs[1] | ys[0] | ys[1]) >= 0) {
        u32 r0 = (u32)(l->h - 1 - ys[0]), r1 = (u32)(l->h - 1 - ys[1]);
        u32 a = (u32)xs[0], b = (u32)xs[1];
        if (a >> 2 == b >> 2 && r0 >> 2 == r1 >> 2) {
            u32 tile = (r0 >> 3) * (w >> 3) + (a >> 3);
            u32 sub = (a >> 2 & 1) | (r0 >> 2 & 1) << 1;
            u32 bs = t->fmt == 13 ? 16 : 8;
            const u8 *p = l->data + (tile * 4 + sub) * bs;
            u64 alpha = ~0ull, blk;
            if (t->fmt == 13) {
                memcpy(&alpha, p, 8);
                p += 8;
            }
            memcpy(&blk, p, 8);
            const u32 *px = etc_block(ec, blk, alpha);
            memcpy(c[0], &px[(a & 3) * 4 + (r0 & 3)], 4);
            memcpy(c[1], &px[(b & 3) * 4 + (r0 & 3)], 4);
            memcpy(c[2], &px[(a & 3) * 4 + (r1 & 3)], 4);
            memcpy(c[3], &px[(b & 3) * 4 + (r1 & 3)], 4);
            return;
        }
    }
    for (int j = 0; j < 4; j++) {
        int x = xs[j & 1], y = ys[j >> 1];
        if (x < 0 || y < 0) memcpy(c[j], t->border, 4);
        else texel(ec, l->data, t->fmt, (u32)x, (u32)(l->h - 1 - y), w, c[j]);
    }
}

static void sample_level(etc_cache *ec, const texunit *t, const texlevel *l, int linear, float u, float v, u8 out[4]) {
    float fx = u * (float)l->w, fy = v * (float)l->h;
    if (!linear) {
        fetch(ec, t, l, (int)floorf(fx), (int)floorf(fy), out);
        return;
    }
    fx -= 0.5f, fy -= 0.5f;
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    float ax = fx - (float)x0, ay = fy - (float)y0;
    u8 c[4][4];
    quad(ec, t, l, x0, y0, c);
    v4f c00 = texf(c[0]), c10 = texf(c[1]), c01 = texf(c[2]), c11 = texf(c[3]);
    v4f top = c00 + (c10 - c00) * ax, bot = c01 + (c11 - c01) * ax;
    v4i r = __builtin_convertvector(top + (bot - top) * ay + 0.5f, v4i);
    for (int k = 0; k < 4; k++) out[k] = (u8)r[k];
}

/* Samples at level of detail lod (log2 of texels per pixel, bias already in). At or
 * below 0 the texture is magnified: level 0 with the magnification filter. Above it,
 * the minification filter on the nearest level, or on the two levels around lod
 * blended by its fraction. */
static void sample(etc_cache *ec, const texunit *t, int face, float u, float v, float lod, u8 out[4]) {
    const texlevel *lv = t->lv[face];
    if (!t->need_lod) {
        int l = t->min_level;
        sample_level(ec, t, &lv[l], l ? t->min_linear : t->mag_linear, u, v, out);
        return;
    }
    lod = clampf(lod, (float)t->min_level, (float)t->max_level);
    if (lod <= 0) {
        sample_level(ec, t, &lv[0], t->mag_linear, u, v, out);
        return;
    }
    if (!t->mip_linear) {
        int l = clampi((int)ceilf(lod + 0.5f) - 1, t->min_level, t->max_level);
        sample_level(ec, t, &lv[l], t->min_linear, u, v, out);
        return;
    }
    int l0 = (int)lod;
    float f = lod - (float)l0;
    if (l0 >= t->max_level || f == 0) {
        sample_level(ec, t, &lv[l0], t->min_linear, u, v, out);
        return;
    }
    u8 a[4], c[4];
    sample_level(ec, t, &lv[l0], t->min_linear, u, v, a);
    sample_level(ec, t, &lv[l0 + 1], t->min_linear, u, v, c);
    for (int k = 0; k < 4; k++) out[k] = (u8)((float)a[k] + (float)(c[k] - a[k]) * f + 0.5f);
}

/* A cube map's face and the 2D coordinates on it for direction (x, y, z): the face
 * of the largest component, in the order +x -x +y -y +z -z, with the usual
 * per-face orientation. face_in >= 0 forces the face (for the neighbours used to
 * find the LOD, so they stay on the same face). */
static int cube_coord(float x, float y, float z, int face_in, float *u, float *v) {
    float ax = fabsf(x), ay = fabsf(y), az = fabsf(z);
    int face = face_in;
    if (face < 0) {
        if (ax >= ay && ax >= az) face = x >= 0 ? 0 : 1;
        else if (ay >= az) face = y >= 0 ? 2 : 3;
        else face = z >= 0 ? 4 : 5;
    }
    float sc, tc, ma;
    switch (face) {
    case 0: sc = -z, tc = -y, ma = ax; break;
    case 1: sc = z, tc = -y, ma = ax; break;
    case 2: sc = x, tc = z, ma = ay; break;
    case 3: sc = x, tc = -z, ma = ay; break;
    case 4: sc = x, tc = -y, ma = az; break;
    default: sc = -x, tc = -y, ma = az; break;
    }
    if (ma == 0) ma = 1;
    *u = (sc / ma + 1.0f) * 0.5f;
    *v = (tc / ma + 1.0f) * 0.5f;
    return face;
}

/* A unit's texture coordinates from the fragment's attributes; returns the cube face */
static int tex_coord(const texunit *t, int u, u32 texcfg, const float *at, int face_in, float *tu, float *tv) {
    if (u == 0) {
        float s = at[PV_TC0], q = at[PV_TC0 + 1], w = at[PV_TC0W];
        if (t->cube) return cube_coord(s, q, w, face_in, tu, tv);
        if (t->type == 3 && w != 0) s /= w, q /= w;          /* projection */
        *tu = s, *tv = q;
    } else if (u == 1 || texcfg >> 13 & 1) {
        *tu = at[PV_TC1], *tv = at[PV_TC1 + 1];
    } else {
        *tu = at[PV_TC2], *tv = at[PV_TC2 + 1];
    }
    return 0;
}

/* ───────────── shadow maps ───────────── */

/* A shadow map texel holds a 24-bit depth and an 8-bit shadow strength (0 = full
 * shadow, 255 = none), in a buffer whose format is RGBA8 (fincs' public notes). We keep
 * the depth in R, G, B with R the high byte and the strength in A, and the shadow
 * rendering below writes the same layout, so both sides agree. */
static void shadow_texel(etc_cache *ec, const texunit *t, const texlevel *l, int x, int y, u32 *depth, u32 *strength) {
    u8 c[4];
    fetch(ec, t, l, x, y, c);
    *depth = (u32)c[0] << 16 | (u32)c[1] << 8 | c[2];
    *strength = c[3];
}

static float shadow_test(etc_cache *ec, const texunit *t, const texlevel *l, int x, int y, u32 z) {
    u32 d, st;
    shadow_texel(ec, t, l, x, y, &d, &st);
    return z > d ? 0.0f : (float)st / 255.0f;
}

/* How lit (0..1) a fragment at light-space depth z (0..1) is. The bias is taken off the
 * fragment's depth first, against shadow acne. With linear filtering the four nearest
 * texels are each compared and the results blended (percentage-closer filtering). */
static float shadow_lookup(etc_cache *ec, const texunit *t, int face, float u, float v, float z, float bias) {
    const texlevel *l = &t->lv[face][0];
    u32 zq = (u32)(clampf(z - bias, 0.0f, 1.0f) * 16777215.0f);
    float fx = u * (float)l->w, fy = v * (float)l->h;
    if (!t->mag_linear)
        return shadow_test(ec, t, l, (int)floorf(fx), (int)floorf(fy), zq);
    fx -= 0.5f, fy -= 0.5f;
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    float ax = fx - (float)x0, ay = fy - (float)y0;
    float s00 = shadow_test(ec, t, l, x0, y0, zq), s10 = shadow_test(ec, t, l, x0 + 1, y0, zq);
    float s01 = shadow_test(ec, t, l, x0, y0 + 1, zq), s11 = shadow_test(ec, t, l, x0 + 1, y0 + 1, zq);
    float top = s00 + (s10 - s00) * ax, bot = s01 + (s11 - s01) * ax;
    return top + (bot - top) * ay;
}

/* Unit 0 reading a shadow map: texture coordinate 0 gives u and v, and its w the depth,
 * with u and v divided by w unless the shadow register (0x08B) says orthographic (bit 0).
 * A shadow cube map uses (u, v, w) as a direction, with its largest component as the
 * depth. The bias sits in bits 1-23 of the same register, in units of 2^-24. */
static void shadow_sample(etc_cache *ec, const texunit *t, const float *at, int persp, float bias, u8 out[4]) {
    float s = at[PV_TC0], q = at[PV_TC0 + 1], w = at[PV_TC0W], tu, tv, z;
    int face = 0;
    if (t->cube) {
        face = cube_coord(s, q, w, -1, &tu, &tv);
        z = fmaxf(fabsf(s), fmaxf(fabsf(q), fabsf(w)));
    } else {
        if (persp && w != 0) s /= w, q /= w;
        tu = s, tv = q, z = w;
    }
    u8 lit = to_u8(shadow_lookup(ec, t, face, tu, tv, z, bias));
    out[0] = out[1] = out[2] = out[3] = lit;
}

/* Shadow rendering (fragment operation mode 3): the colour buffer is the shadow map.
 * The depth test is always "less" against the stored depth, and only the combiner's
 * green output counts: zero writes the fragment's depth (a hard shadow), anything else
 * is a soft shadow's strength, scaled by the penumbra factor 1 / (L + H * z / zref)
 * with L and H the low and high halves (f16) of register 0x130, and the depth stays.
 * Blending, write masks and the other tests do not apply (fincs' notes). Keeping the
 * darker of the old and new strength, so overlapping penumbras don't lighten each
 * other, is our choice. */
static void shadow_fragment(const target *t, float pen_l, float pen_h, u32 x, u32 y, float depth, u8 green) {
    if (!t->color || t->cbpp != 4) return;
    u8 *cp = t->color + tile_off(x, t->h - 1 - y, t->w) * 4;
    u32 zref = (u32)cp[1] | (u32)cp[2] << 8 | (u32)cp[3] << 16;
    u32 z = (u32)(clampf(depth, 0.0f, 1.0f) * 16777215.0f);
    if (!(z < zref)) return;
    if (!green) {
        cp[1] = (u8)z, cp[2] = (u8)(z >> 8), cp[3] = (u8)(z >> 16);
        return;
    }
    float f = pen_l + pen_h * (float)z / (float)zref;
    float st = f > 0 ? (float)green / f : 255.0f;
    u8 v = st >= 255.0f ? 255 : (u8)(st + 0.5f);
    if (v < cp[0]) cp[0] = v;
}

/* ───────────── colour combiner ───────────── */

static const u32 stage_reg[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};

/* The combiner set-up, read from the registers once per triangle */
typedef struct {
    u8 rsel[3], rop[3], asel[3], aop[3];
    u8 op, afn, sc, asc, pass, upd_rgb, upd_a;
    u8 konst[4];
} stage_cfg;

typedef struct {
    stage_cfg st[6];
    int n;                        /* stages after the last one that changes the colour pass it on */
    u8 buf[4];
    u32 uses;                     /* bit n: some stage reads source n (0 primary ... 6 texture 3) */
} comb_cfg;

/* Selects "the previous stage's result" (pick() falls back to it for unused numbers) */
static int is_prev(u32 sel) { return sel == 15 || (sel >= 7 && sel <= 12); }

/* How many of a combine function's three operands it reads (combine() and the dot products) */
static int operands(u32 fn) {
    switch (fn) {
    case 1: case 2: case 3: case 5: case 6: case 7: return 2;
    case 4: case 8: case 9: return 3;
    }
    return 1;
}

static void combiner_setup(const n3ds_pica *p, comb_cfg *c) {
    const u32 *r = p->regs;
    u32 bc = r[0x0FD], upd = r[0x0E0];
    c->buf[0] = (u8)bc, c->buf[1] = (u8)(bc >> 8), c->buf[2] = (u8)(bc >> 16), c->buf[3] = (u8)(bc >> 24);
    c->n = 0;
    for (int i = 0; i < 6; i++) {
        const u32 *reg = &r[stage_reg[i]];
        u32 srcs = reg[0], ops = reg[1], fn = reg[2], kc = reg[3], scale = reg[4];
        stage_cfg *st = &c->st[i];
        for (int k = 0; k < 3; k++) {
            st->rsel[k] = srcs >> (k * 4) & 0xF;
            st->asel[k] = srcs >> (16 + k * 4) & 0xF;
            st->rop[k] = ops >> (k * 4) & 0xF;
            st->aop[k] = ops >> (12 + k * 4) & 7;
        }
        st->op = fn & 0xF, st->afn = fn >> 16 & 0xF;
        st->sc = (u8)(1u << (scale & 3)), st->asc = (u8)(1u << (scale >> 16 & 3));
        st->konst[0] = (u8)kc, st->konst[1] = (u8)(kc >> 8), st->konst[2] = (u8)(kc >> 16), st->konst[3] = (u8)(kc >> 24);
        st->upd_rgb = i < 4 && upd >> (8 + i) & 1;
        st->upd_a = i < 4 && upd >> (12 + i) & 1;
        st->pass = st->op == 0 && st->afn == 0 && st->rop[0] == 0 && st->aop[0] == 0 &&
                   is_prev(st->rsel[0]) && is_prev(st->asel[0]) && st->sc == 1 && st->asc == 1;
        if (!st->pass) c->n = i + 1;
    }
    c->uses = 0;
    for (int i = 0; i < c->n; i++) {
        const stage_cfg *st = &c->st[i];
        if (st->pass) continue;
        /* the dot products read RGB operands, also when they make the alpha */
        int nr = operands(st->op), na = st->op == 7 ? 0 : operands(st->afn);
        if ((st->afn == 6 || st->afn == 7) && st->op != 7 && nr < 2) nr = 2;
        for (int k = 0; k < nr; k++) c->uses |= 1u << st->rsel[k];
        if (st->afn != 6 && st->afn != 7)
            for (int k = 0; k < na; k++) c->uses |= 1u << st->asel[k];
    }
}

/* ───────────── shading in batches ─────────────
 *
 * The rasterizer collects up to BATCH fragments of a triangle's row that pass the early
 * tests, then shades them together one step at a time: every fragment's attributes, then
 * every fragment's texture unit 0, and so on, and the combiner stage by stage. The
 * per-draw choices (which texture format, which combiner operation) are then made once
 * per step instead of once per fragment, and the combiner's inner loops are plain
 * arithmetic over arrays that the compiler turns into vector code. Fragments of one
 * triangle never share a pixel, so shading them in a different order changes nothing. */
#define BATCH 32

enum { SRC_PRIMARY, SRC_FRAG_PRI, SRC_FRAG_SEC, SRC_TEX0, SRC_COUNT = 7 };

/* One rasterizer thread's scratch memory, kept between draws */
typedef struct {
    etc_cache etc;
    int px[BATCH];
    u32 off[BATCH];
    float l0[BATCH], l1[BATCH], l2[BATCH], rw[BATCH], w[BATCH], depth[BATCH];
    float at[BATCH][PV_COUNT], atx[BATCH][PV_COUNT], aty[BATCH][PV_COUNT];
    u32 src[SRC_COUNT][BATCH];    /* combiner sources 0-6: primary colour, fragment primary
                                   * and secondary, textures 0-3; RGBA bytes in a word */
    u32 res[2][BATCH], buf[BATCH], next[BATCH], kon[BATCH];
    int rgb[3][3][BATCH], al[3][BATCH], dot[BATCH], o[3][BATCH], a[BATCH];
} shade_ctx;

/* The colours a combiner source selector picks (unused numbers mean the previous stage) */
static const u32 *pick(const shade_ctx *sc, u32 sel, const u32 *prev, const u32 *kon) {
    if (sel < SRC_COUNT) return sc->src[sel];
    if (sel == 13) return sc->buf;
    if (sel == 14) return kon;
    return prev;
}

/* An RGB operand: the colour, one of its channels in all three, or 255 minus either */
static void rgb_operands(u32 op, const u32 *c, int n, int (*o)[BATCH]) {
    int byte = -1, inv = 0;
    switch (op) {
    case 1: inv = 255; break;
    case 2: byte = 3; break;
    case 3: byte = 3, inv = 255; break;
    case 4: byte = 0; break;
    case 5: byte = 0, inv = 255; break;
    case 8: byte = 1; break;
    case 9: byte = 1, inv = 255; break;
    case 12: byte = 2; break;
    case 13: byte = 2, inv = 255; break;
    }
    if (byte < 0) {
        for (int i = 0; i < n; i++) {
            o[0][i] = (int)((c[i] & 255) ^ (u32)inv);
            o[1][i] = (int)((c[i] >> 8 & 255) ^ (u32)inv);
            o[2][i] = (int)((c[i] >> 16 & 255) ^ (u32)inv);
        }
        return;
    }
    int sh = byte * 8;
    for (int i = 0; i < n; i++) o[0][i] = o[1][i] = o[2][i] = (int)((c[i] >> sh & 255) ^ (u32)inv);
}

/* An alpha operand: alpha, red, green or blue, or 255 minus it */
static void alpha_operands(u32 op, const u32 *c, int n, int *o) {
    static const u8 byte[8] = {3, 3, 0, 0, 1, 1, 2, 2};
    int sh = byte[op & 7] * 8;
    u32 inv = op & 1 ? 255 : 0;
    for (int i = 0; i < n; i++) o[i] = (int)((c[i] >> sh & 255) ^ inv);
}

static inline int clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* x / 255 for 0 <= x <= 66298, in a form that vectorizes (a signed division doesn't) */
static inline int d255(int x) { return (int)((u32)x * 0x8081u >> 23); }

/* A combine function over one channel of n fragments, clamped, scaled and clamped again.
 * Operands are 0..255, so every product below is at most 255 * 255. */
static void combine(u32 op, const int *a, const int *b, const int *c, int sc, int n, int *o) {
    switch (op) {
    case 1: for (int i = 0; i < n; i++) o[i] = d255(a[i] * b[i]); break;
    case 2: for (int i = 0; i < n; i++) o[i] = a[i] + b[i]; break;
    case 3: for (int i = 0; i < n; i++) o[i] = a[i] + b[i] - 128; break;
    case 4: for (int i = 0; i < n; i++) o[i] = d255(a[i] * c[i] + b[i] * (255 - c[i])); break;
    case 5: for (int i = 0; i < n; i++) o[i] = a[i] - b[i]; break;
    case 8: for (int i = 0; i < n; i++) o[i] = d255(a[i] * b[i]) + c[i]; break;
    case 9: for (int i = 0; i < n; i++) o[i] = d255((a[i] + b[i] > 255 ? 255 : a[i] + b[i]) * c[i]); break;
    default: for (int i = 0; i < n; i++) o[i] = a[i]; break;
    }
    for (int i = 0; i < n; i++) o[i] = clamp8(clamp8(o[i]) * sc);
}

/* The six stages over n fragments whose sources are in sc->src; returns their colours */
static const u32 *combiners(const comb_cfg *c, shade_ctx *sc, int n) {
    u32 *prev = sc->res[0], *res = sc->res[1];
    u32 b0;
    memcpy(&b0, c->buf, 4);
    for (int i = 0; i < n; i++) prev[i] = 0, sc->buf[i] = b0, sc->next[i] = b0;
    for (int s = 0; s < c->n; s++) {
        const stage_cfg *st = &c->st[s];
        if (st->pass) {
            memcpy(res, prev, (size_t)n * 4);
        } else {
            u32 op = st->op, afn = st->afn;
            int dot3 = op == 6 || op == 7, adot = op == 7 || afn == 6 || afn == 7;
            int nr = dot3 ? 2 : operands(op), na = adot ? 0 : operands(afn);
            if (adot && nr < 2) nr = 2;
            u32 kw;
            memcpy(&kw, st->konst, 4);
            for (int k = 0; k < 3; k++)
                if ((k < nr && st->rsel[k] == 14) || (k < na && st->asel[k] == 14)) {
                    for (int i = 0; i < n; i++) sc->kon[i] = kw;
                    break;
                }
            for (int k = 0; k < nr; k++) rgb_operands(st->rop[k], pick(sc, st->rsel[k], prev, sc->kon), n, sc->rgb[k]);
            for (int k = 0; k < na; k++) alpha_operands(st->aop[k], pick(sc, st->asel[k], prev, sc->kon), n, sc->al[k]);
            if (dot3 || adot) {   /* DOT3_RGB, DOT3_RGBA */
                for (int i = 0; i < n; i++) {
                    int d = 0;
                    for (int k = 0; k < 3; k++) d += (sc->rgb[0][k][i] * 2 - 255) * (sc->rgb[1][k][i] * 2 - 255);
                    sc->dot[i] = clamp8(d / 255);
                }
            }
            if (dot3) {
                for (int i = 0; i < n; i++) sc->o[0][i] = sc->o[1][i] = sc->o[2][i] = clamp8(sc->dot[i] * st->sc);
            } else {
                for (int k = 0; k < 3; k++)
                    combine(op, sc->rgb[0][k], sc->rgb[1][k], sc->rgb[2][k], st->sc, n, sc->o[k]);
            }
            const int *a = sc->dot;
            if (!adot) {
                combine(afn, sc->al[0], sc->al[1], sc->al[2], st->asc, n, sc->a);
                a = sc->a;
            }
            for (int i = 0; i < n; i++)
                res[i] = (u32)sc->o[0][i] | (u32)sc->o[1][i] << 8 | (u32)sc->o[2][i] << 16 | (u32)a[i] << 24;
        }
        /* the buffer a stage reads was written two stages earlier */
        memcpy(sc->buf, sc->next, (size_t)n * 4);
        if (st->upd_rgb)
            for (int i = 0; i < n; i++) sc->next[i] = (sc->next[i] & 0xFF000000u) | (res[i] & 0xFFFFFFu);
        if (st->upd_a)
            for (int i = 0; i < n; i++) sc->next[i] = (sc->next[i] & 0xFFFFFFu) | (res[i] & 0xFF000000u);
        u32 *tmp = prev;
        prev = res, res = tmp;
    }
    return prev;
}

/* ───────────── fragment operations ───────────── */

static int test(u32 fn, u32 a, u32 b) {
    switch (fn & 7) {
    case 0: return 0;
    case 1: return 1;
    case 2: return a == b;
    case 3: return a != b;
    case 4: return a < b;
    case 5: return a <= b;
    case 6: return a > b;
    }
    return a >= b;
}

static u8 stencil_op(u32 op, u8 old, u8 ref) {
    switch (op & 7) {
    case 1: return 0;
    case 2: return ref;
    case 3: return old == 255 ? 255 : old + 1;
    case 4: return old ? old - 1 : 0;
    case 5: return (u8)~old;
    case 6: return (u8)(old + 1);
    case 7: return (u8)(old - 1);
    }
    return old;
}

static int factor(u32 f, int k, const u8 *src, const u8 *dst, const u8 *kc) {
    switch (f) {
    case 0: return 0;
    case 1: return 255;
    case 2: return src[k];
    case 3: return 255 - src[k];
    case 4: return dst[k];
    case 5: return 255 - dst[k];
    case 6: return src[3];
    case 7: return 255 - src[3];
    case 8: return dst[3];
    case 9: return 255 - dst[3];
    case 10: return kc[k];
    case 11: return 255 - kc[k];
    case 12: return kc[3];
    case 13: return 255 - kc[3];
    case 14: if (k == 3) return 255; return src[3] < 255 - dst[3] ? src[3] : 255 - dst[3];
    }
    return 255;
}

static int equation(u32 eq, int s, int d, int sv, int dv) {
    switch (eq & 7) {
    case 1: return (s * sv - d * dv) / 255;
    case 2: return (d * dv - s * sv) / 255;
    case 3: return sv < dv ? sv : dv;
    case 4: return sv > dv ? sv : dv;
    }
    return (s * sv + d * dv) / 255;
}

static u8 logic(u32 op, u8 s, u8 d) {
    switch (op & 0xF) {
    case 0: return 0;
    case 1: return s & d;
    case 2: return s & (u8)~d;
    case 3: return s;
    case 4: return 255;
    case 5: return (u8)~s;
    case 6: return d;
    case 7: return (u8)~d;
    case 8: return (u8)~(s & d);
    case 9: return s | d;
    case 10: return (u8)~(s | d);
    case 11: return s ^ d;
    case 12: return (u8)~(s ^ d);
    case 13: return (u8)~s & d;
    case 14: return s | (u8)~d;
    }
    return (u8)~s | d;
}

/* The framebuffer registers a fragment needs: 0x100-0x107, then 0x115 */
typedef struct {
    u32 r[8], depth_write;
} fb_regs;

/* The stencil and depth tests, with their writes, for the pixel at offset off in the
 * target's tiles. Returns 0 when the fragment is dropped. */
static int depth_stencil(const fb_regs *fb, const target *t, u32 off, float depth) {
    const u32 *r = fb->r - 0x100;
    u8 *dp = t->depth ? t->depth + off * t->dbpp : NULL;
    u32 dmax = t->dfmt == 0 ? 0xFFFF : 0xFFFFFF;
    u32 z = (u32)(clampf(depth, 0.0f, 1.0f) * (float)dmax);
    u32 old_z = 0;
    u8 sten = 0;
    if (dp) {
        if (t->dfmt == 0) old_z = dp[0] | dp[1] << 8;
        else old_z = dp[0] | dp[1] << 8 | (u32)dp[2] << 16;
        if (t->dfmt == 3) sten = dp[3];
    }
    u32 sc = r[0x105], sop = r[0x106];
    int stencil_on = sc & 1 && dp && t->dfmt == 3;
    u8 sref = (u8)(sc >> 16), smask = (u8)(sc >> 24), swmask = (u8)(sc >> 8);
    if (stencil_on && !test(sc >> 4, (u32)(sref & smask), (u32)(sten & smask))) {
        u8 ns = stencil_op(sop, sten, sref);
        dp[3] = (u8)((sten & ~swmask) | (ns & swmask));
        return 0;
    }
    u32 dm = r[0x107];
    int zpass = 1;
    if (dm & 1 && dp) zpass = test(dm >> 4, z, old_z);
    if (stencil_on) {
        u8 ns = stencil_op(zpass ? sop >> 8 : sop >> 4, sten, sref);
        dp[3] = (u8)((sten & ~swmask) | (ns & swmask));
    }
    if (!zpass) return 0;
    if (dp && dm >> 12 & 1 && fb->depth_write & 2) {
        dp[0] = (u8)z, dp[1] = (u8)(z >> 8);
        if (t->dfmt != 0) dp[2] = (u8)(z >> 16);
    }
    return 1;
}

/* RGBA8 targets (format 0) hold the word 0xRRGGBBAA: one byte swap each way */
static inline void read_color(u32 fmt, const u8 *p, u8 c[4]) {
    if (fmt) {
        pica_decode_color(fmt, p, c);
        return;
    }
    u32 v;
    memcpy(&v, p, 4);
    v = __builtin_bswap32(v);
    memcpy(c, &v, 4);
}

static inline void write_color(u32 fmt, u8 *p, const u8 c[4]) {
    if (fmt) {
        pica_encode_color(fmt, p, c);
        return;
    }
    u32 v;
    memcpy(&v, c, 4);
    v = __builtin_bswap32(v);
    memcpy(p, &v, 4);
}

/* Blending or the logic op, then the colour write mask */
static void color_out(const fb_regs *fb, const target *t, u32 off, const u8 col[4]) {
    const u32 *r = fb->r - 0x100;
    u32 dm = r[0x107], mask = dm >> 8 & 0xF;
    if (!t->color || !mask) return;
    u8 *cp = t->color + off * t->cbpp;
    u8 dst[4], out[4];
    if (!(r[0x100] >> 8 & 1) && (r[0x102] & 0xF) == 3 && mask == 0xF) {   /* a plain copy */
        write_color(t->cfmt, cp, col);
        return;
    }
    read_color(t->cfmt, cp, dst);
    if (r[0x100] >> 8 & 1) {   /* blending */
        u32 b = r[0x101], kc = r[0x103];
        if (b == 0x76760000) {   /* add, source alpha and one minus source alpha, for all four */
            int a = col[3];
            for (int k = 0; k < 4; k++) out[k] = (u8)d255(col[k] * a + dst[k] * (255 - a));
        } else {
            u8 konst[4] = {(u8)kc, (u8)(kc >> 8), (u8)(kc >> 16), (u8)(kc >> 24)};
            for (int k = 0; k < 4; k++) {
                u32 eq = k < 3 ? b & 7 : b >> 8 & 7;
                u32 sf = k < 3 ? b >> 16 & 0xF : b >> 24 & 0xF, df = k < 3 ? b >> 20 & 0xF : b >> 28 & 0xF;
                int s = factor(sf, k, col, dst, konst), d = factor(df, k, col, dst, konst);
                out[k] = (u8)clampi(equation(eq, s, d, col[k], dst[k]), 0, 255);
            }
        }
    } else {
        for (int k = 0; k < 4; k++) out[k] = logic(r[0x102], col[k], dst[k]);
    }
    for (int k = 0; k < 4; k++)
        if (!(mask >> k & 1)) out[k] = dst[k];
    write_color(t->cfmt, cp, out);
}

/* Writes one fragment through the alpha test, stencil, depth and blending, in that order */
static void fragment(const fb_regs *fb, const target *t, u32 off, float depth, const u8 col[4]) {
    u32 at = fb->r[4];
    if (at & 1 && !test(at >> 4, col[3], at >> 8 & 0xFF)) return;
    if (depth_stencil(fb, t, off, depth)) color_out(fb, t, off, col);
}

/* ───────────── triangles ───────────── */

typedef struct {
    float x, y;               /* window position in pixels */
    float depth;              /* z/w, already through the depth map, for z-buffering */
    float rw;                 /* 1/w */
    float zc;                 /* clip z / w (for w-buffering, perspective-interpolated) */
    float a[PV_COUNT];        /* attributes / w */
} wv;

static void to_window(n3ds_pica *p, const pica_vertex *v, wv *o) {
    const u32 *r = p->regs;
    float w = v->v[PV_POS + 3];
    float rw = 1.0f / w;
    float hw = pica_f24(r[0x041]), hh = pica_f24(r[0x043]);
    s32 ox = (s32)(r[0x068] << 22) >> 22, oy = (s32)(r[0x068] >> 16 << 22) >> 22;
    o->x = (v->v[PV_POS] * rw + 1.0f) * hw + (float)ox;
    o->y = (v->v[PV_POS + 1] * rw + 1.0f) * hh + (float)oy;
    float scale = pica_f24(r[0x04D]), offset = pica_f24(r[0x04E]);
    o->depth = v->v[PV_POS + 2] * rw * scale + offset;
    o->zc = v->v[PV_POS + 2] * rw;
    o->rw = rw;
    for (int k = 0; k < PV_COUNT; k++) o->a[k] = v->v[k] * rw;
}

/* What every triangle of one draw call shares, read from the registers once */
typedef struct {
    target t;
    fb_regs fb;
    texunit tex[3];
    int have[3], need_lod;
    u32 texcfg, cull, scm;
    int sx0, sy0, sx1, sy1;
    comb_cfg comb;
    int wbuf;
    float dscale, doff;
    pica_lighting light;
    pica_proctex proc;
    int shadow_mode, shadow_persp;  /* fragment operation mode 3; shadow lookups divide by w */
    float shadow_bias, pen_l, pen_h;
    int fog, fog_flip;
    u8 fog_col[3];
    float fog_val[128], fog_diff[128];
    int early_ds;                   /* depth and stencil can run before shading */
    int color_on;                   /* the colour buffer gets written at all */
    int attr_lo, attr_hi;           /* the attributes shading reads: [attr_lo, attr_hi) */
    int primary;                    /* the combiners read the primary colour */
} rstate;

static int rstate_setup(n3ds *s, rstate *rs) {
    n3ds_pica *p = s->pica;
    const u32 *r = p->regs;
    if (!get_target(s, &rs->t)) return 0;
    memcpy(rs->fb.r, &r[0x100], sizeof rs->fb.r);
    rs->fb.depth_write = r[0x115];
    rs->texcfg = r[0x080];
    combiner_setup(p, &rs->comb);
    pica_light_setup(p, &rs->light);
    /* Only what the combiners read gets computed: lighting when they use its colours,
     * and a texture unit when they (or the lighting's bump or shadow input) sample it */
    u32 uses = rs->comb.uses;
    const pica_lighting *L = &rs->light;
    if (L->on && uses & 6) {
        if (L->bump_mode) uses |= 1u << (3 + L->bump_unit);
        if (L->shadow_pri || L->shadow_sec || L->shadow_alpha) uses |= 1u << (3 + L->shadow_unit);
    } else {
        rs->light.on = 0;
    }
    for (int u = 0; u < 3; u++)
        rs->have[u] = rs->texcfg >> u & 1 && uses >> (3 + u) & 1 ? get_texture(s, u, &rs->tex[u]) : 0;
    rs->need_lod = 0;
    for (int u = 0; u < 3; u++) rs->need_lod |= rs->have[u] && rs->tex[u].need_lod;
    pica_proctex_setup(p, &rs->proc);
    if (!(uses >> 6 & 1)) rs->proc.on = 0;
    rs->need_lod |= pica_proctex_needs_lod(&rs->proc);
    /* Only the attributes something reads get interpolated for each fragment */
    static const int proc_attr[3] = {PV_TC0, PV_TC1, PV_TC2};
    u32 need = 0;
    rs->primary = uses & 1;
    if (rs->primary) need |= 0xFu << PV_COLOR;
    if (rs->light.on) need |= 0xFu << PV_QUAT | 0x7u << PV_VIEW;
    if (rs->have[0]) need |= 3u << PV_TC0 | 1u << PV_TC0W;
    if (rs->have[1]) need |= 3u << PV_TC1;
    if (rs->have[2]) need |= 3u << (rs->texcfg >> 13 & 1 ? PV_TC1 : PV_TC2);
    if (rs->proc.on) need |= 3u << proc_attr[rs->proc.coord];
    rs->attr_lo = need ? __builtin_ctz(need) : 0;
    rs->attr_hi = need ? 32 - __builtin_clz(need) : 0;
    rs->cull = r[0x040] & 3;
    rs->scm = r[0x065] & 3;
    rs->sx0 = (int)(r[0x066] & 0x3FF), rs->sy0 = (int)(r[0x066] >> 16 & 0x3FF);
    rs->sx1 = (int)(r[0x067] & 0x3FF), rs->sy1 = (int)(r[0x067] >> 16 & 0x3FF);
    rs->wbuf = !(r[0x06D] & 1);
    rs->shadow_mode = (r[0x100] & 3) == 3;
    rs->pen_l = pica_f16(r[0x130]), rs->pen_h = pica_f16(r[0x130] >> 16);
    rs->shadow_persp = !(r[0x08B] & 1);
    rs->shadow_bias = (float)(r[0x08B] & 0xFFFFFE) / 16777216.0f;
    rs->dscale = pica_f24(r[0x04D]), rs->doff = pica_f24(r[0x04E]);
    /* With no alpha test (or one that always passes) the colour can't drop a fragment,
     * so the depth and stencil tests may come first and spare the shading of hidden ones */
    rs->early_ds = !rs->shadow_mode && (!(r[0x104] & 1) || (r[0x104] >> 4 & 7) == 1);
    rs->color_on = rs->t.color && r[0x107] >> 8 & 0xF;
    /* fog: register 0x0E0 bits 0-2 = 5, colour in 0x0E1, and a 128-entry table indexed by
     * depth whose entries hold an 11-bit value (bits 13-23) and a signed 13-bit slope to
     * the next entry (bits 0-12), both with 11 fraction bits */
    rs->fog = (r[0x0E0] & 7) == 5;
    if (rs->fog) {
        rs->fog_flip = r[0x0E0] >> 16 & 1;
        u32 fc = r[0x0E1];
        rs->fog_col[0] = (u8)fc, rs->fog_col[1] = (u8)(fc >> 8), rs->fog_col[2] = (u8)(fc >> 16);
        for (int i = 0; i < 128; i++) {
            u32 e = p->fog_lut[i];
            rs->fog_val[i] = (float)(e >> 13 & 0x7FF) / 2048.0f;
            rs->fog_diff[i] = (float)((s32)(e << 19) >> 19) / 2048.0f;
        }
    }
    return 1;
}

/* How much of the fragment's own colour survives the fog (0..1) */
static float fog_factor(const rstate *rs, float depth) {
    float d = clampf(depth, 0.0f, 1.0f);
    if (rs->fog_flip) d = 1.0f - d;
    float x = d * 128.0f;
    int i = (int)x;
    if (i > 127) i = 127;
    return clampf(rs->fog_val[i] + rs->fog_diff[i] * (x - (float)i), 0.0f, 1.0f);
}

/* What every fragment of one triangle shares */
typedef struct {
    const wv *v[3];
    float dax[PV_COUNT], day[PV_COUNT], drwx, drwy;   /* attribute steps for the LOD */
} tri;

/* Shades and writes the n fragments of row py collected in sc */
static void shade(const rstate *rs, shade_ctx *sc, const tri *tr, int py, int n) {
    const target *t = &rs->t;
    const wv *v0 = tr->v[0], *v1 = tr->v[1], *v2 = tr->v[2];
    etc_cache *ec = &sc->etc;
    int lo = rs->attr_lo, hi = rs->attr_hi;
    for (int i = 0; i < n; i++) {
        float l0 = sc->l0[i], l1 = sc->l1[i], l2 = sc->l2[i], w = sc->w[i];
        float *at = sc->at[i];
        for (int k = lo; k < hi; k++)
            at[k] = (l0 * v0->a[k] + l1 * v1->a[k] + l2 * v2->a[k]) * w;
    }
    if (rs->primary)
        for (int i = 0; i < n; i++) {
            u8 c[4];
            for (int k = 0; k < 4; k++) c[k] = to_u8(sc->at[i][PV_COLOR + k]);
            memcpy(&sc->src[SRC_PRIMARY][i], c, 4);
        }
    if (rs->need_lod) {   /* the attributes one pixel right and one pixel down */
        int tlo = lo > PV_TC0 ? lo : PV_TC0;
        for (int i = 0; i < n; i++) {
            float rw = sc->rw[i];
            float wx = 1.0f / (rw + tr->drwx), wy = 1.0f / (rw + tr->drwy);
            for (int k = tlo; k < hi; k++) {
                float a = sc->at[i][k] * rw;
                sc->atx[i][k] = (a + tr->dax[k]) * wx;
                sc->aty[i][k] = (a + tr->day[k]) * wy;
            }
        }
    }
    for (int u = 0; u < 3; u++) {
        u32 *dst = sc->src[SRC_TEX0 + u];
        if (!rs->have[u]) {
            memset(dst, 0, (size_t)n * 4);
            continue;
        }
        const texunit *x = &rs->tex[u];
        u32 texcfg = rs->texcfg;
        for (int i = 0; i < n; i++) {
            u8 c[4];
            const float *at = sc->at[i];
            if (x->shadow) {
                shadow_sample(ec, x, at, rs->shadow_persp, rs->shadow_bias, c);
            } else {
                float tu, tv, lod = 0;
                int face = tex_coord(x, u, texcfg, at, -1, &tu, &tv);
                if (x->need_lod) {
                    float ux, vx, uy, vy;
                    tex_coord(x, u, texcfg, sc->atx[i], face, &ux, &vx);
                    tex_coord(x, u, texcfg, sc->aty[i], face, &uy, &vy);
                    float W = (float)x->lv[0][0].w, H = (float)x->lv[0][0].h;
                    float dux = (ux - tu) * W, dvx = (vx - tv) * H, duy = (uy - tu) * W, dvy = (vy - tv) * H;
                    float rho2 = fmaxf(dux * dux + dvx * dvx, duy * duy + dvy * dvy);
                    lod = (rho2 > 0 ? 0.5f * log2f(rho2) : -100.0f) + x->bias;
                }
                sample(ec, x, face, tu, tv, lod, c);
            }
            memcpy(&dst[i], c, 4);
        }
    }
    u32 *ptex = sc->src[SRC_TEX0 + 3];
    if (rs->proc.on) {
        static const int pc[3] = {PV_TC0, PV_TC1, PV_TC2};
        int k = pc[rs->proc.coord];
        int plod = pica_proctex_needs_lod(&rs->proc);
        for (int i = 0; i < n; i++) {
            const float *at = sc->at[i];
            float lod = 0;
            u8 c[4];
            if (plod)
                lod = pica_proctex_lod(&rs->proc, at[k], at[k + 1], sc->atx[i][k], sc->atx[i][k + 1],
                                       sc->aty[i][k], sc->aty[i][k + 1]);
            pica_proctex_sample(&rs->proc, at[k], at[k + 1], lod, c);
            memcpy(&ptex[i], c, 4);
        }
    } else {
        memset(ptex, 0, (size_t)n * 4);
    }
    const pica_lighting *light = &rs->light;
    if (light->on) {
        for (int i = 0; i < n; i++) {
            u8 tex[4][4], pri[4], sec[4];
            for (int u = 0; u < 4; u++) memcpy(tex[u], &sc->src[SRC_TEX0 + u][i], 4);
            pica_light_fragment(light, &sc->at[i][PV_QUAT], &sc->at[i][PV_VIEW], (const u8 (*)[4])tex, pri, sec);
            memcpy(&sc->src[SRC_FRAG_PRI][i], pri, 4);
            memcpy(&sc->src[SRC_FRAG_SEC][i], sec, 4);
        }
    } else {
        memset(sc->src[SRC_FRAG_PRI], 0, (size_t)n * 4);
        memset(sc->src[SRC_FRAG_SEC], 0, (size_t)n * 4);
    }
    const u32 *out = combiners(&rs->comb, sc, n);
    for (int i = 0; i < n; i++) {
        u8 col[4];
        memcpy(col, &out[i], 4);
        float depth = sc->depth[i];
        if (rs->shadow_mode) {
            shadow_fragment(t, rs->pen_l, rs->pen_h, (u32)sc->px[i], (u32)py, depth, col[1]);
            continue;
        }
        if (rs->fog) {
            float f = fog_factor(rs, depth);
            for (int k = 0; k < 3; k++)
                col[k] = (u8)lrintf((float)col[k] * f + (float)rs->fog_col[k] * (1.0f - f));
        }
        if (rs->early_ds) color_out(&rs->fb, t, sc->off[i], col);
        else fragment(&rs->fb, t, sc->off[i], depth, col);
    }
}

/* Draws the rows of one triangle that belong to this band: tile rows (8 pixels) are dealt
 * out to the bands in turn, so each pixel is only ever touched by one thread, in the
 * order the triangles came. */
static void raster(const rstate *rs, shade_ctx *sc, const wv *v0, const wv *v1, const wv *v2, int band, int nbands) {
    const target *t = &rs->t;
    /* 4 bits of sub-pixel precision */
    s64 x0 = (s64)lrintf(v0->x * 16), y0 = (s64)lrintf(v0->y * 16);
    s64 x1 = (s64)lrintf(v1->x * 16), y1 = (s64)lrintf(v1->y * 16);
    s64 x2 = (s64)lrintf(v2->x * 16), y2 = (s64)lrintf(v2->y * 16);
    s64 area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (!area) return;
    u32 cull = rs->cull;
    if ((cull == 1 && area > 0) || (cull == 2 && area < 0)) return;
    if (area < 0) {   /* make the winding positive */
        const wv *tv = v1; v1 = v2; v2 = tv;
        s64 t0 = x1; x1 = x2; x2 = t0;
        t0 = y1; y1 = y2; y2 = t0;
        area = -area;
    }
    s64 minx = x0 < x1 ? x0 : x1, maxx = x0 > x1 ? x0 : x1;
    s64 miny = y0 < y1 ? y0 : y1, maxy = y0 > y1 ? y0 : y1;
    if (x2 < minx) minx = x2;
    if (x2 > maxx) maxx = x2;
    if (y2 < miny) miny = y2;
    if (y2 > maxy) maxy = y2;
    int bx0 = (int)(minx >> 4), bx1 = (int)((maxx + 15) >> 4), by0 = (int)(miny >> 4), by1 = (int)((maxy + 15) >> 4);
    bx0 = clampi(bx0, 0, (int)t->w - 1), bx1 = clampi(bx1, 0, (int)t->w - 1);
    by0 = clampi(by0, 0, (int)t->h - 1), by1 = clampi(by1, 0, (int)t->h - 1);
    u32 scm = rs->scm;
    int sx0 = rs->sx0, sy0 = rs->sy0, sx1 = rs->sx1, sy1 = rs->sy1;
    if (scm == 3) {
        if (bx0 < sx0) bx0 = sx0;
        if (by0 < sy0) by0 = sy0;
        if (bx1 > sx1) bx1 = sx1;
        if (by1 > sy1) by1 = sy1;
    }
    if (bx0 > bx1 || by0 > by1) return;
    if (nbands > 1 && (by1 >> 3) - (by0 >> 3) < nbands - 1) {   /* does it reach this band? */
        int row = by0 >> 3;
        while (row <= by1 >> 3 && row % nbands != band) row++;
        if (row > by1 >> 3) return;
    }

    /* top-left rule: pixels exactly on a right or bottom edge belong to the neighbour */
    s64 bias0 = ((y2 - y1) > 0 || ((y2 - y1) == 0 && (x2 - x1) < 0)) ? 0 : -1;
    s64 bias1 = ((y0 - y2) > 0 || ((y0 - y2) == 0 && (x0 - x2) < 0)) ? 0 : -1;
    s64 bias2 = ((y1 - y0) > 0 || ((y1 - y0) == 0 && (x1 - x0) < 0)) ? 0 : -1;

    int wbuf = rs->wbuf, early_ds = rs->early_ds, color_on = rs->color_on;
    float dscale = rs->dscale, doff = rs->doff;
    float inv_area = 1.0f / (float)area;
    tri tr;
    tr.v[0] = v0, tr.v[1] = v1, tr.v[2] = v2;
    tr.drwx = tr.drwy = 0;

    /* For the level of detail: how the texture coordinate attributes (still divided by
     * w) and 1/w change from one pixel to the next, across and down */
    if (rs->need_lod) {
        float l0x = -(float)(y2 - y1) * 16 * inv_area, l0y = (float)(x2 - x1) * 16 * inv_area;
        float l1x = -(float)(y0 - y2) * 16 * inv_area, l1y = (float)(x0 - x2) * 16 * inv_area;
        float l2x = -l0x - l1x, l2y = -l0y - l1y;
        for (int k = PV_TC0; k < PV_COUNT; k++) {
            tr.dax[k] = l0x * v0->a[k] + l1x * v1->a[k] + l2x * v2->a[k];
            tr.day[k] = l0y * v0->a[k] + l1y * v1->a[k] + l2y * v2->a[k];
        }
        tr.drwx = l0x * v0->rw + l1x * v1->rw + l2x * v2->rw;
        tr.drwy = l0y * v0->rw + l1y * v1->rw + l2y * v2->rw;
    }

    for (int py = by0; py <= by1; py++) {
        if (nbands > 1 && (py >> 3) % nbands != band) {
            py |= 7;   /* skip the rest of this tile row */
            continue;
        }
        s64 cy = (s64)py * 16 + 8, cx = (s64)bx0 * 16 + 8;
        /* the edge functions at the row's first pixel, then stepped one pixel at a time */
        s64 e0 = (x2 - x1) * (cy - y1) - (y2 - y1) * (cx - x1) + bias0;
        s64 e1 = (x0 - x2) * (cy - y2) - (y0 - y2) * (cx - x2) + bias1;
        s64 e2 = (x1 - x0) * (cy - y0) - (y1 - y0) * (cx - x0) + bias2;
        s64 d0 = (y2 - y1) * 16, d1 = (y0 - y2) * 16, d2 = (y1 - y0) * 16;
        int entered = 0, n = 0;
        u32 ty = t->h - 1 - (u32)py;
        for (int px = bx0; px <= bx1; px++, e0 -= d0, e1 -= d1, e2 -= d2) {
            if ((e0 | e1 | e2) < 0) {
                if (entered) break;   /* a triangle is convex: once left, the row is done */
                continue;
            }
            entered = 1;
            if (scm == 1 && px >= sx0 && px <= sx1 && py >= sy0 && py <= sy1) continue;
            float l0 = (float)(e0 - bias0) * inv_area, l1 = (float)(e1 - bias1) * inv_area;
            float l2 = 1.0f - l0 - l1;
            float rw = l0 * v0->rw + l1 * v1->rw + l2 * v2->rw;
            if (rw == 0) continue;
            float w = 1.0f / rw;
            float depth;
            if (wbuf) depth = (l0 * v0->a[PV_POS + 2] + l1 * v1->a[PV_POS + 2] + l2 * v2->a[PV_POS + 2]) * w * dscale + doff;
            else depth = l0 * v0->depth + l1 * v1->depth + l2 * v2->depth;
            u32 off = tile_off((u32)px, ty, t->w);
            if (early_ds && (!depth_stencil(&rs->fb, t, off, depth) || !color_on)) continue;
            sc->px[n] = px, sc->off[n] = off, sc->depth[n] = depth;
            sc->l0[n] = l0, sc->l1[n] = l1, sc->l2[n] = l2, sc->rw[n] = rw, sc->w[n] = w;
            if (++n == BATCH) {
                shade(rs, sc, &tr, py, n);
                n = 0;
            }
        }
        if (n) shade(rs, sc, &tr, py, n);
    }
}

/* Clips a triangle and turns it into window-space triangles; returns how many */
static int prepare(n3ds_pica *p, const pica_vertex *a, const pica_vertex *b, const pica_vertex *c,
                   wv w[MAX_POLY]) {
    pica_vertex poly[MAX_POLY] = {*a, *b, *c};
    int n = 3;
    int inside = 1;
    for (int plane = 0; plane < 7 && inside; plane++)
        for (int i = 0; i < 3; i++)
            if (plane_dist(&poly[i], plane) < 0) inside = 0;
    if (!inside) n = clip(poly, n);
    if (n < 3) return 0;
    for (int i = 0; i < n; i++) to_window(p, &poly[i], &w[i]);
    return n - 2;
}

/* Immediate-mode triangles collect in the batch too: pica.c queues them before the next
 * register write that isn't more vertex data */
void pica_triangle(n3ds *s, const pica_vertex *a, const pica_vertex *b, const pica_vertex *c) {
    n3ds_pica *p = s->pica;
    wv w[MAX_POLY];
    int n = prepare(p, a, b, c, w);
    if (!n) return;
    if (p->nbatch + (u32)n > p->capbatch) {
        u32 cap = p->capbatch ? p->capbatch * 2 : 1024;
        while (cap < p->nbatch + (u32)n) cap *= 2;
        wv *nb = realloc(p->batch, (size_t)cap * 3 * sizeof(wv));
        if (!nb) return;
        p->batch = nb, p->capbatch = cap;
    }
    wv *q = (wv *)p->batch + (size_t)p->nbatch * 3;
    for (int i = 1; i <= n; i++, q += 3) q[0] = w[0], q[1] = w[i], q[2] = w[i + 1];
    p->nbatch += (u32)n;
}

/* Vertex shading's helper threads */
n3ds_workers *pica_workers(n3ds_pica *p) {
    if (!p->workers && !p->workers_tried) {
        p->workers_tried = 1;
        int cpus = workers_cpus();
        if (cpus > PICA_MAX_THREADS) cpus = PICA_MAX_THREADS;
        if (cpus > 1) p->workers = workers_new(cpus - 1);
    }
    return p->workers;
}

/* ───────────── the job queue ─────────────
 *
 * Draw calls, display transfers and memory fills go into a ring of jobs that the stream's
 * threads work through in order (workers.c), each thread taking its own band of every
 * draw: the tile rows whose number modulo the thread count is its part. Within one target
 * that keeps every pixel on one thread, in the order the triangles came, so draw calls can
 * overlap freely as long as they only draw. They can't when a job reads what an earlier
 * one may still be writing (a texture rendered just before), writes what an earlier one
 * may still be reading, or writes the same memory split another way (another thread
 * would own each pixel: a different layout, a transfer or fill split by rows or bytes, or
 * a draw that reads its own target and so runs on one thread). Fills of a whole render
 * target and transfers out of one split by the target's own tile rows, so they go along
 * with the draws into it. The main thread keeps the memory the jobs in flight read and
 * write and which job last did, and a job that clashes starts only once the last job it
 * clashes with is done; the others go straight on. */

enum { JOB_DRAW, JOB_XFER, JOB_FILL, JOB_PRESENT };
#define JOB_RING 64
#define SPANS 32
#define TARGETS 8

/* A copy of what both screens show at a vblank, for n3ds_screen */
typedef struct {
    const u8 *src[2];             /* NULL: nothing on that screen */
    u32 fmt[2], stride[2], cols[2];
    u8 *rgb[2];
} present_job;

typedef struct {
    int kind, solo;               /* solo: one thread does it all */
    union {
        pica_xfer_job xfer;
        pica_fill_job fill;
        present_job present;
    } u;
    wv *tris;                     /* the draw call's triangles, three corners each */
    u32 ntris, cap;
    u32 lut_gen;                  /* the light_gen lut was copied at (0 = never) */
    rstate rs;
    u32 lut[24][256];             /* the light tables as the draw saw them */
} gjob;

/* Memory a job reads or writes, and the last job in flight that did. Banded spans are a
 * draw's target, split by tile rows: two of them share memory safely with the same start,
 * size and pixel size, since each pixel stays on the same thread. */
typedef struct {
    uintptr_t lo, hi;
    u32 w, h, bpp;
    int banded;
    u32 job;
} span;

struct pica_jobs {
    n3ds_stream *stream;          /* NULL with one CPU: jobs run when queued */
    gjob *slot;                   /* JOB_RING of them */
    span wr[SPANS], rd[SPANS];    /* what the jobs in flight touch */
    int nwr, nrd;
    span targets[TARGETS];        /* render targets drawn lately, newest first, so fills
                                   * and transfers of a whole one can split like draws */
    /* Screens as of the last vblanks: present n fills shot[n & 1]; n3ds_screen shows the
     * one before the last, which the GPU has long finished while the game went on */
    u8 *shot[2][2];
    int shot_ok[2][2];
    u32 shot_mark[2];
    u32 presents;
    shade_ctx *shade[PICA_MAX_THREADS + 1];   /* each thread's scratch memory, by part */
};

static void job_run(void *ctx, unsigned slot, int part, int parts) {
    n3ds_pica *p = ctx;
    const gjob *j = &p->jobs->slot[slot];
    if (j->solo) {
        if (part) return;
        parts = 1;
    }
    switch (j->kind) {
    case JOB_DRAW: {
        shade_ctx *sc = p->jobs->shade[part];
        if (!sc && !(sc = p->jobs->shade[part] = calloc(1, sizeof *sc))) return;
        for (u32 i = 0; i < j->ntris; i++)
            raster(&j->rs, sc, &j->tris[i * 3], &j->tris[i * 3 + 1], &j->tris[i * 3 + 2], part, parts);
        return;
    }
    case JOB_XFER:
        pica_xfer_part(&j->u.xfer, part, parts);
        return;
    case JOB_PRESENT:
        for (int k = 0; k < 2; k++) {
            const present_job *pr = &j->u.present;
            if (!pr->src[k]) continue;
            u32 c = pr->cols[k];
            pica_screen_cols(pr->src[k], pr->fmt[k], pr->stride[k], c, c * (u32)part / (u32)parts,
                             c * (u32)(part + 1) / (u32)parts, pr->rgb[k]);
        }
        return;
    default:
        pica_fill_part(&j->u.fill, part, parts);
        return;
    }
}

static struct pica_jobs *get_jobs(n3ds_pica *p) {
    if (p->jobs) return p->jobs;
    struct pica_jobs *q = calloc(1, sizeof *q);
    if (!q) return NULL;
    q->slot = calloc(JOB_RING, sizeof *q->slot);
    if (!q->slot) {
        free(q);
        return NULL;
    }
    p->jobs = q;
    int cpus = workers_cpus();   /* one is the emulator's own thread */
    if (cpus > PICA_MAX_THREADS + 1) cpus = PICA_MAX_THREADS + 1;
    if (cpus > 1) q->stream = stream_new(cpus - 1, JOB_RING, job_run, p);
    return q;
}

static unsigned take_slot(struct pica_jobs *q) { return q->stream ? stream_slot(q->stream) : 0; }

/* What a draw reads (its textures, every face and level) and writes (its target) */
typedef struct {
    span wr[2], rd[19];   /* the depth buffer when only tested, and every texture face */
    int nwr, nrd;
} draw_spans;

static void spans_of(const rstate *rs, draw_spans *d) {
    const target *t = &rs->t;
    d->nwr = d->nrd = 0;
    /* the depth buffer only counts as written when the draw can change it: a pass that
     * samples its own depth buffer as a texture (with depth writes off) still splits */
    const u32 *r = rs->fb.r - 0x100;
    u32 dm = r[0x107], sc = r[0x105];
    int stencil = (sc & 1) && t->dfmt == 3;
    int zwrite = ((dm >> 12 & 1) && (rs->fb.depth_write & 2)) || (stencil && (u8)(sc >> 8));
    int zread = (dm & 1) || stencil;
    if (t->color && ((dm >> 8 & 0xF) || rs->shadow_mode))
        d->wr[d->nwr++] = (span){(uintptr_t)t->color, (uintptr_t)(t->color + t->w * t->h * t->cbpp), t->w, t->h, t->cbpp, 1, 0};
    if (t->depth && (zwrite || zread)) {
        span z = {(uintptr_t)t->depth, (uintptr_t)(t->depth + t->w * t->h * t->dbpp), t->w, t->h, t->dbpp, 1, 0};
        if (zwrite) d->wr[d->nwr++] = z;
        else d->rd[d->nrd++] = z;
    }
    for (int u = 0; u < 3; u++) {
        if (!rs->have[u]) continue;
        const texunit *x = &rs->tex[u];
        for (int f = 0; f < (x->cube ? 6 : 1); f++) {
            const texlevel *top = &x->lv[f][x->max_level];
            d->rd[d->nrd++] = (span){(uintptr_t)x->lv[f][0].data,
                                     (uintptr_t)(top->data + level_bytes(top->w, top->h, x->fmt)), 0, 0, 0, 0, 0};
        }
    }
}

/* The CPU keeps off what the job just queued uses until it's done (mem.c) */
static void guard_spans(n3ds *s, struct pica_jobs *q, const draw_spans *d) {
    if (!q->stream) return;
    u32 mark = stream_pushed(q->stream);
    for (int i = 0; i < d->nwr; i++)
        mem_guard(s, (const u8 *)d->wr[i].lo, (const u8 *)d->wr[i].hi, GUARD_W, mark);
    for (int i = 0; i < d->nrd; i++)
        mem_guard(s, (const u8 *)d->rd[i].lo, (const u8 *)d->rd[i].hi, GUARD_R, mark);
}

static int overlaps(const span *a, const span *b) { return a->lo < b->hi && b->lo < a->hi; }
static int same_layout(const span *a, const span *b) {
    return a->lo == b->lo && a->hi == b->hi && a->w == b->w && a->h == b->h && a->bpp == b->bpp;
}

/* A texture that is also the target can't be split across threads: rows read by one
 * thread may be written by another */
static int reads_own_target(const draw_spans *d) {
    for (int i = 0; i < d->nrd; i++)
        for (int k = 0; k < d->nwr; k++)
            if (overlaps(&d->rd[i], &d->wr[k])) return 1;
    return 0;
}

static int later(u32 a, u32 b) { return (s32)(a - b) > 0; }

static void need(int *wait, u32 *after, const span *x) {
    if (!*wait || later(x->job + 1, *after)) *after = x->job + 1;
    *wait = 1;
}

/* The earlier jobs in flight a new one clashes with: it waits for the first *after jobs */
static int clash(const span *a, const span *b) {
    return overlaps(a, b) && !(a->banded && b->banded && same_layout(a, b));
}

static int depends(const struct pica_jobs *q, const draw_spans *d, u32 *after) {
    int wait = 0;
    for (int i = 0; i < d->nrd; i++)
        for (int k = 0; k < q->nwr; k++)
            if (clash(&d->rd[i], &q->wr[k])) need(&wait, after, &q->wr[k]);
    for (int i = 0; i < d->nwr; i++) {
        for (int k = 0; k < q->nrd; k++)
            if (clash(&d->wr[i], &q->rd[k])) need(&wait, after, &q->rd[k]);
        for (int k = 0; k < q->nwr; k++)
            if (clash(&d->wr[i], &q->wr[k])) need(&wait, after, &q->wr[k]);
    }
    return wait;
}

/* Drops the spans of jobs every thread has finished */
static void prune(span *list, int *n, u32 done) {
    int k = 0;
    for (int i = 0; i < *n; i++)
        if (later(list[i].job + 1, done)) list[k++] = list[i];
    *n = k;
}

/* Same memory, layout and split: the newer job stands for both, as every thread runs
 * its part of the older one first */
static int add_span(span *list, int *n, const span *x, u32 job, u32 done) {
    for (int i = 0; i < *n; i++)
        if (same_layout(&list[i], x) && list[i].banded == x->banded) {
            list[i].job = job;
            return 1;
        }
    if (*n == SPANS) prune(list, n, done);
    if (*n == SPANS) return 0;
    list[*n] = *x;
    list[(*n)++].job = job;
    return 1;
}

static int record(struct pica_jobs *q, const draw_spans *d, u32 job) {
    u32 done = stream_completed(q->stream);
    for (int i = 0; i < d->nwr; i++)
        if (!add_span(q->wr, &q->nwr, &d->wr[i], job, done)) return 0;
    for (int i = 0; i < d->nrd; i++)
        if (!add_span(q->rd, &q->nrd, &d->rd[i], job, done)) return 0;
    return 1;
}

/* Hands the filled slot to the threads, after whatever it clashes with */
static void submit(n3ds *s, unsigned slot, const draw_spans *d) {
    n3ds_pica *p = s->pica;
    struct pica_jobs *q = p->jobs;
    if (!q->stream) {
        job_run(p, slot, 0, 1);
        return;
    }
    u32 job = stream_pushed(q->stream), after = 0;
    int wait = depends(q, d, &after);
    if (!record(q, d, job)) {   /* too much in flight to follow: after all of it, then */
        q->nwr = q->nrd = 0;
        record(q, d, job);
        wait = 1, after = job;
    }
    stream_push(q->stream, wait, after);
    guard_spans(s, q, d);
}

static void note_target(struct pica_jobs *q, const span *x) {
    if (!x->banded) return;
    int i = 0;
    while (i < TARGETS - 1 && !same_layout(&q->targets[i], x)) i++;
    memmove(&q->targets[1], &q->targets[0], (size_t)i * sizeof *q->targets);
    q->targets[0] = *x;
}

void pica_flush(n3ds *s) {
    n3ds_pica *p = s->pica;
    u32 n = p->nbatch;
    p->nbatch = 0;
    if (!n) return;
    struct pica_jobs *q = get_jobs(p);
    if (!q) return;
    unsigned slot = take_slot(q);
    gjob *j = &q->slot[slot];
    if (!rstate_setup(s, &j->rs)) return;
    j->kind = JOB_DRAW;
    if (j->rs.light.on) {   /* the tables may change before the job runs */
        if (j->lut_gen != p->light_gen) {
            memcpy(j->lut, p->light_lut, sizeof j->lut);
            j->lut_gen = p->light_gen;
        }
        j->rs.light.lut = (const u32 (*)[256])j->lut;
    }
    /* hand the batch over and keep the slot's old buffer for the next one */
    wv *old = j->tris;
    u32 old_cap = j->cap;
    j->tris = p->batch, j->cap = p->capbatch, j->ntris = n;
    p->batch = old, p->capbatch = old_cap;
    draw_spans d;
    spans_of(&j->rs, &d);
    j->solo = reads_own_target(&d);
    if (j->solo)   /* one thread does all of it, so its target isn't split by rows */
        for (int i = 0; i < d.nwr; i++) d.wr[i].banded = 0;
    for (int i = 0; i < d.nrd; i++) d.rd[i].banded &= !j->solo;
    for (int i = 0; i < d.nwr; i++) note_target(q, &d.wr[i]);
    for (int i = 0; i < d.nrd; i++) note_target(q, &d.rd[i]);
    submit(s, slot, &d);
}

/* What a transfer or fill touches: their threads split it by rows or bytes */
static void add_flat(span *list, int *n, const u8 *p, u32 len) {
    if (len) list[(*n)++] = (span){(uintptr_t)p, (uintptr_t)(p + len), 0, 0, 0, 0, 0};
}

/* The render target drawn lately that holds [p, p + len) and starts it on a tile row, if
 * any. Its tile rows must be whole for a fill or transfer to split them as draws do. */
static const span *target_of(const struct pica_jobs *q, const u8 *p, u32 len, int whole) {
    for (int i = 0; i < TARGETS; i++) {
        const span *x = &q->targets[i];
        if (!x->h || (x->h & 7) || (uintptr_t)p < x->lo || (uintptr_t)(p + len) > x->hi) continue;
        if (whole ? x->lo == (uintptr_t)p && x->hi == (uintptr_t)(p + len)
                  : ((uintptr_t)p - x->lo) % (x->w * 8 * x->bpp) == 0)
            return x;
    }
    return NULL;
}

void pica_queue_xfer(n3ds *s, const pica_xfer_job *x, int solo) {
    n3ds_pica *p = s->pica;
    struct pica_jobs *q = get_jobs(p);
    if (!q) {
        pica_xfer_part(x, 0, 1);
        return;
    }
    unsigned slot = take_slot(q);
    gjob *j = &q->slot[slot];
    j->kind = JOB_XFER, j->solo = solo, j->u.xfer = *x;
    draw_spans d = {.nwr = 0, .nrd = 0};
    add_flat(d.rd, &d.nrd, x->in, x->raw ? x->raw : x->iw * x->ih * x->ib);
    add_flat(d.wr, &d.nwr, x->out, x->raw ? x->raw : x->ow * x->oh * x->ob);
    /* rows of a render target copied out: each thread reads the rows it draws */
    const span *t = solo || x->raw || x->tiled ? NULL : target_of(q, x->in, x->iw * x->h * x->sy * x->ib, 0);
    if (t && t->w == x->iw && t->bpp == x->ib) {
        j->u.xfer.bands = t->h >> 3;
        j->u.xfer.band0 = (u32)(((uintptr_t)x->in - t->lo) / (t->w * 8 * t->bpp));
        d.rd[0] = *t, d.rd[0].job = 0;
    }
    submit(s, slot, &d);
}

void pica_queue_fill(n3ds *s, const pica_fill_job *f) {
    n3ds_pica *p = s->pica;
    struct pica_jobs *q = get_jobs(p);
    if (!q) {
        pica_fill_part(f, 0, 1);
        return;
    }
    unsigned slot = take_slot(q);
    gjob *j = &q->slot[slot];
    j->kind = JOB_FILL, j->solo = 0, j->u.fill = *f;
    draw_spans d = {.nwr = 0, .nrd = 0};
    add_flat(d.wr, &d.nwr, f->p, f->n);
    /* clearing a whole render target: each thread clears the rows it draws */
    const span *t = target_of(q, f->p, f->n, 1);
    u32 unit = f->width == 0 ? 2 : f->width == 1 ? 3 : 4;
    if (t && (f->n / (t->h >> 3)) % unit == 0) {
        j->u.fill.bands = t->h >> 3, j->u.fill.row = f->n / (t->h >> 3);
        d.wr[0] = *t, d.wr[0].job = 0;
    }
    submit(s, slot, &d);
}

void pica_present(n3ds *s) {
    n3ds_pica *p = s->pica;
    struct pica_jobs *q = p ? get_jobs(p) : NULL;
    if (!q) return;
    u32 b = q->presents & 1;
    for (int k = 0; k < 2; k++)
        if (!q->shot[b][k] && !(q->shot[b][k] = malloc((k ? 320 : 400) * 240 * 3))) return;
    unsigned slot = take_slot(q);
    gjob *j = &q->slot[slot];
    present_job *pr = &j->u.present;
    draw_spans d = {.nwr = 0, .nrd = 0};
    for (int k = 0; k < 2; k++) {
        pr->src[k] = pica_screen_source(s, k, &pr->fmt[k], &pr->stride[k], &pr->cols[k]);
        pr->rgb[k] = q->shot[b][k];
        q->shot_ok[b][k] = pr->src[k] != NULL;
        if (pr->src[k])
            d.rd[d.nrd++] = (span){(uintptr_t)pr->src[k],
                                   (uintptr_t)(pr->src[k] + pr->stride[k] * (pr->cols[k] - 1) +
                                               240 * pica_color_bytes(pr->fmt[k])), 0, 0, 0, 0, 0};
    }
    j->kind = JOB_PRESENT, j->solo = 0;
    submit(s, slot, &d);
    q->shot_mark[b] = pica_job_mark(s);
    q->presents++;
}

int n3ds_screen(n3ds *s, int screen, u8 *rgb) {
    struct pica_jobs *q = s->pica ? s->pica->jobs : NULL;
    screen &= 1;
    if (!q || !q->shot[0][0]) {   /* no copies (out of memory): the screen as it is now */
        pica_sync(s);
        u32 fmt, stride, cols;
        const u8 *src = pica_screen_source(s, screen, &fmt, &stride, &cols);
        if (!src) return 0;
        pica_screen_cols(src, fmt, stride, cols, 0, cols, rgb);
        return 1;
    }
    if (q->presents < 2) return 0;
    u32 b = (q->presents - 2) & 1;
    if (!q->shot_ok[b][screen]) return 0;
    pica_sync_to(s, q->shot_mark[b]);
    memcpy(rgb, q->shot[b][screen], (screen ? 320 : 400) * 240 * 3);
    return 1;
}

void pica_sync(n3ds *s) {
    if (s->pica && s->pica->jobs) stream_sync(s->pica->jobs->stream);
}

u32 pica_job_mark(n3ds *s) {
    return s->pica && s->pica->jobs ? stream_pushed(s->pica->jobs->stream) : 0;
}

u32 pica_jobs_done(n3ds *s) {
    return s->pica && s->pica->jobs ? stream_completed(s->pica->jobs->stream) : 0;
}

void pica_sync_to(n3ds *s, u32 mark) {
    if (s->pica && s->pica->jobs) stream_sync_to(s->pica->jobs->stream, mark);
}

void pica_jobs_free(n3ds_pica *p) {
    struct pica_jobs *q = p->jobs;
    if (!q) return;
    stream_free(q->stream);
    for (int i = 0; i < JOB_RING; i++) free(q->slot[i].tris);
    for (int i = 0; i < 4; i++) free(q->shot[i / 2][i % 2]);
    for (int i = 0; i <= PICA_MAX_THREADS; i++) free(q->shade[i]);
    free(q->slot);
    free(q);
    p->jobs = NULL;
}

/* Save states: the last two presented screens, so n3ds_screen shows the same picture
 * right after a load as it did when the state was made */
void pica_shots_save(n3ds *s, n3ds_sw *w) {
    struct pica_jobs *q = s->pica ? s->pica->jobs : NULL;
    if (!q || !q->shot[0][0]) {
        sw_u32(w, 0);
        return;
    }
    sw_u32(w, 1);
    sw_u32(w, q->presents);
    for (int b = 0; b < 2; b++)
        for (int k = 0; k < 2; k++) {
            u8 ok = q->shot_ok[b][k] && q->shot[b][k];
            sw_put(w, &ok, 1);
            if (ok) sw_put(w, q->shot[b][k], (k ? 320 : 400) * 240 * 3);
        }
}

void pica_shots_load(n3ds *s, n3ds_sr *r) {
    if (!sr_u32(r)) return;
    struct pica_jobs *q = get_jobs(s->pica);
    u32 presents = sr_u32(r);
    for (int b = 0; b < 2; b++)
        for (int k = 0; k < 2; k++) {
            u8 ok = 0;
            sr_take(r, &ok, 1);
            size_t n = (size_t)(k ? 320 : 400) * 240 * 3;
            const u8 *d = ok ? sr_get(r, n) : NULL;
            if (q && !q->shot[b][k]) q->shot[b][k] = malloc(n);
            if (!q || !q->shot[b][k]) continue;
            if (d) memcpy(q->shot[b][k], d, n);
            q->shot_ok[b][k] = d != NULL;
        }
    if (!q) return;
    q->presents = presents;
    q->shot_mark[0] = q->shot_mark[1] = pica_job_mark(s);
}
