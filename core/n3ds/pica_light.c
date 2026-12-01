/* Spark Play 3DS core: PICA200 fragment lighting.
 *
 * The GPU lights each pixel, not each vertex. The vertex shader hands over a normal
 * quaternion and a view vector; per pixel we rotate the surface normal by the
 * quaternion, then for each of up to eight lights look the dot products up in tables
 * the game uploaded (distribution D0/D1, reflection RR/RG/RB, spotlight, distance,
 * Fresnel). The sums feed the colour combiner as the "fragment primary" (diffuse) and
 * "fragment secondary" (specular) colours (3dbrew, "GPU/Internal Registers",
 * lighting registers 0x140-0x1D9).
 *
 * Shadows (CONFIG0 bit 0, with bits 16-19 choosing what they darken and bits 24-25 the
 * texture unit, per libctru/citro3d): the unit's colour multiplies the diffuse and/or
 * specular part of each light whose shadow bit in CONFIG1 is clear. A shadow texture
 * gives a grey level there (pica_raster.c compares depths); any other texture tints the
 * light by its colour, as fincs' public notes describe. */
#include "pica.h"
#include <math.h>
#include <string.h>

enum { L_D0, L_D1, L_SP, L_FR, L_RB, L_RG, L_RR, L_DA };
#define HAS(x) (1u << (x))

/* Which tables each LUT configuration (CONFIG0 bits 4-7) makes available */
static const u8 lut_config[16] = {
    [0] = HAS(L_D0) | HAS(L_RR) | HAS(L_SP) | HAS(L_DA),
    [1] = HAS(L_FR) | HAS(L_RR) | HAS(L_SP) | HAS(L_DA),
    [2] = HAS(L_D0) | HAS(L_D1) | HAS(L_RR) | HAS(L_DA),
    [3] = HAS(L_D0) | HAS(L_D1) | HAS(L_FR) | HAS(L_DA),
    [4] = 0xFF & ~HAS(L_FR),
    [5] = 0xFF & ~HAS(L_D1),
    [6] = 0xFF & ~HAS(L_SP),
    [8] = 0xFF,
};

/* Where each table's field sits in the LUT input registers */
static const u8 in_shift[7] = {0, 4, 8, 12, 16, 20, 24};

static float f20(u32 v) {   /* 1.7.12 */
    v &= 0xFFFFF;
    u32 e = v >> 12 & 127, m = v & 0xFFF;
    float f = e ? ldexpf((float)(m | 0x1000), (int)e - 63 - 12) : 0.0f;
    return v & 0x80000 ? -f : f;
}

static float s1_11(u32 v) { return (float)((s32)(v << 19) >> 19) / 2048.0f; }

static void color(u32 v, float c[3]) {
    c[0] = (float)(v >> 20 & 0xFF) / 255.0f;
    c[1] = (float)(v >> 10 & 0xFF) / 255.0f;
    c[2] = (float)(v & 0xFF) / 255.0f;
}

static const float scales[8] = {1, 2, 4, 8, 1, 1, 0.25f, 0.5f};

void pica_light_setup(const n3ds_pica *p, pica_lighting *L) {
    const u32 *r = p->regs;
    memset(L, 0, sizeof *L);
    L->on = (r[0x08F] & 1) && !(r[0x1C6] & 1);
    if (!L->on) return;
    u32 c0 = r[0x1C3], c1 = r[0x1C4];
    L->n = (int)(r[0x1C2] & 7) + 1;
    color(r[0x1C0], L->ambient);
    L->fresnel = c0 >> 2 & 3;
    L->bump_unit = c0 >> 22 & 3;
    L->clamp_highlights = c0 >> 27 & 1;
    L->bump_mode = c0 >> 28 & 3;
    L->renorm = !(c0 >> 30 & 1);
    int shadows = c0 & 1;
    L->shadow_pri = shadows && c0 >> 16 & 1;
    L->shadow_sec = shadows && c0 >> 17 & 1;
    L->shadow_invert = c0 >> 18 & 1;
    L->shadow_alpha = shadows && c0 >> 19 & 1;
    L->shadow_unit = c0 >> 24 & 3;
    u32 has = lut_config[c0 >> 4 & 0xF];
    static const u8 off_bit[7] = {16, 17, 0, 19, 20, 21, 22};
    for (int t = 0; t < 7; t++)
        if (t != L_SP && c1 >> off_bit[t] & 1) has &= ~HAS(t);
    /* without their own tables green and blue reflection follow red */
    L->rg_from_rr = !(lut_config[c0 >> 4 & 0xF] & HAS(L_RG));
    L->has = has;
    for (int t = 0; t < 7; t++) {
        L->abs[t] = !(r[0x1D0] >> (in_shift[t] + 1) & 1);
        L->input[t] = r[0x1D1] >> in_shift[t] & 7;
        L->scale[t] = scales[r[0x1D2] >> in_shift[t] & 7];
    }
    for (int i = 0; i < L->n; i++) {
        u32 id = r[0x1D9] >> (i * 4) & 7;
        const u32 *lr = r + 0x140 + id * 0x10;
        pica_light *l = &L->l[i];
        l->id = id;
        color(lr[0], l->spec0);
        color(lr[1], l->spec1);
        color(lr[2], l->diffuse);
        color(lr[3], l->ambient);
        l->pos[0] = pica_f16(lr[4]), l->pos[1] = pica_f16(lr[4] >> 16), l->pos[2] = pica_f16(lr[5]);
        l->spot[0] = s1_11(lr[6]), l->spot[1] = s1_11(lr[6] >> 16), l->spot[2] = s1_11(lr[7]);
        l->directional = lr[9] & 1;
        l->two_sided = lr[9] >> 1 & 1;
        l->spot_on = (has & HAS(L_SP)) && !(c1 >> (8 + id) & 1);
        l->dist_on = (has & HAS(L_DA)) && !(c1 >> (24 + id) & 1);
        l->shadow = shadows && !(c1 >> id & 1);
        l->da_bias = f20(lr[0xA]);
        l->da_scale = f20(lr[0xB]);
    }
    L->lut = p->light_lut;
}

/* A table entry is a 12-bit value and a signed 12-bit step to the next one */
static float lut_at(const u32 *lut, u32 i, float frac) {
    u32 e = lut[i & 0xFF];
    float v = (float)(e & 0xFFF) / 4095.0f;
    float d = (float)((s32)(e << 8) >> 20) / 2047.0f;
    return v + d * frac;
}

/* Unsigned input: 0..1 over all 256 entries. Signed: -1..1, entries 128-255 for negatives. */
static float lookup(const u32 *lut, float x, int absolute) {
    if (absolute) {
        x = fabsf(x);
        if (x > 1.0f) x = 1.0f;
        float f = x * 256.0f;
        int i = (int)f;
        if (i > 255) i = 255;
        return lut_at(lut, (u32)i, f - (float)i);
    }
    if (x > 1.0f) x = 1.0f;
    if (x < -1.0f) x = -1.0f;
    float f = x * 128.0f;
    float fl = floorf(f);
    int i = (int)fl;
    if (i > 127) i = 127, fl = 127.0f;
    return lut_at(lut, (u32)i & 0xFF, f - fl);
}

static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static float norm3(float *v) {
    float len = sqrtf(dot3(v, v));
    if (len > 0) {
        float k = 1.0f / len;
        v[0] *= k, v[1] *= k, v[2] *= k;
    }
    return len;
}

/* Rotates v by the unit quaternion q (x, y, z, w) */
static void rotate(const float q[4], const float v[3], float o[3]) {
    float t[3] = {2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]), 2 * (q[0] * v[1] - q[1] * v[0])};
    o[0] = v[0] + q[3] * t[0] + (q[1] * t[2] - q[2] * t[1]);
    o[1] = v[1] + q[3] * t[1] + (q[2] * t[0] - q[0] * t[2]);
    o[2] = v[2] + q[3] * t[2] + (q[0] * t[1] - q[1] * t[0]);
}

static inline u8 sat(float v) { return (u8)(v <= 0 ? 0 : v >= 1 ? 255 : v * 255.0f + 0.5f); }

void pica_light_fragment(const pica_lighting *L, const float quat_in[4], const float view_in[3],
                         const u8 tex[4][4], u8 pri[4], u8 sec[4]) {
    float q[4] = {quat_in[0], quat_in[1], quat_in[2], quat_in[3]};
    float ql = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (ql > 0) q[0] /= ql, q[1] /= ql, q[2] /= ql, q[3] /= ql;
    else q[3] = 1;

    float sn[3] = {0, 0, 1}, st[3] = {1, 0, 0};   /* surface normal and tangent */
    if (L->bump_mode) {
        const u8 *b = tex[L->bump_unit];
        float m[3] = {b[0] / 127.5f - 1.0f, b[1] / 127.5f - 1.0f, b[2] / 127.5f - 1.0f};
        if (L->renorm) {
            float zz = 1.0f - m[0] * m[0] - m[1] * m[1];
            m[2] = zz > 0 ? sqrtf(zz) : 0;
        }
        if (L->bump_mode == 1) memcpy(sn, m, sizeof m);
        else if (L->bump_mode == 2) memcpy(st, m, sizeof m);
    }
    float n[3], tg[3];
    rotate(q, sn, n);
    rotate(q, st, tg);
    float v[3] = {view_in[0], view_in[1], view_in[2]};
    norm3(v);

    float sh[4] = {1, 1, 1, 1};
    if (L->shadow_pri || L->shadow_sec || L->shadow_alpha)
        for (int k = 0; k < 4; k++) {
            sh[k] = (float)tex[L->shadow_unit][k] / 255.0f;
            if (L->shadow_invert) sh[k] = 1.0f - sh[k];
        }

    float dsum[3] = {0, 0, 0}, ssum[3] = {0, 0, 0};
    float fresnel = 1.0f;
    for (int i = 0; i < L->n; i++) {
        const pica_light *l = &L->l[i];
        float lv[3] = {l->pos[0], l->pos[1], l->pos[2]};
        if (!l->directional) lv[0] += view_in[0], lv[1] += view_in[1], lv[2] += view_in[2];
        float dist = norm3(lv);
        float h[3] = {lv[0] + v[0], lv[1] + v[1], lv[2] + v[2]};
        norm3(h);
        float nl = dot3(n, lv);

        float dots[6];
        dots[0] = dot3(n, h);
        dots[1] = dot3(v, h);
        dots[2] = dot3(n, v);
        dots[3] = nl;
        dots[4] = -dot3(lv, l->spot);
        /* cos phi: the half vector projected on the surface, against the tangent */
        float hp[3] = {h[0] - n[0] * dots[0], h[1] - n[1] * dots[0], h[2] - n[2] * dots[0]};
        norm3(hp);
        dots[5] = dot3(hp, tg);

#define LUT(t, lutnum) (lookup(L->lut[lutnum], dots[L->input[t] < 6 ? L->input[t] : 0], L->abs[t]) * L->scale[t])
        float atten = 1.0f;
        if (l->spot_on) atten *= LUT(L_SP, 8 + l->id);
        if (l->dist_on) {
            float x = dist * l->da_scale + l->da_bias;
            x = x < 0 ? 0 : x > 1 ? 1 : x;
            float f = x * 256.0f;
            int k = (int)f;
            if (k > 255) k = 255;
            atten *= lut_at(L->lut[16 + l->id], (u32)k, f - (float)k);
        }

        float dd = l->two_sided ? fabsf(nl) : (nl > 0 ? nl : 0);
        float hl = L->clamp_highlights && nl <= 0 ? 0.0f : 1.0f;

        float d0 = L->has & HAS(L_D0) ? LUT(L_D0, 0) : 1.0f;
        float d1 = L->has & HAS(L_D1) ? LUT(L_D1, 1) : 1.0f;
        float rr = L->has & HAS(L_RR) ? LUT(L_RR, 6) : 1.0f;
        float rg = L->rg_from_rr ? rr : L->has & HAS(L_RG) ? LUT(L_RG, 5) : 1.0f;
        float rb = L->rg_from_rr ? rr : L->has & HAS(L_RB) ? LUT(L_RB, 4) : 1.0f;
        if (L->has & HAS(L_FR)) fresnel = LUT(L_FR, 3);
#undef LUT
        float refl[3] = {rr, rg, rb};
        for (int k = 0; k < 3; k++) {
            float ds = l->shadow && L->shadow_pri ? sh[k] : 1.0f;
            float ss = l->shadow && L->shadow_sec ? sh[k] : 1.0f;
            dsum[k] += (l->ambient[k] + l->diffuse[k] * dd * ds) * atten;
            ssum[k] += (d0 * l->spec0[k] + d1 * refl[k] * l->spec1[k]) * hl * atten * ss;
        }
    }
    for (int k = 0; k < 3; k++) {
        pri[k] = sat(dsum[k] + L->ambient[k]);
        sec[k] = sat(ssum[k]);
    }
    float sa = L->shadow_alpha ? sh[3] : 1.0f;
    pri[3] = sat((L->fresnel & 1 ? fresnel : 1.0f) * sa);
    sec[3] = sat((L->fresnel & 2 ? fresnel : 1.0f) * sa);
}
