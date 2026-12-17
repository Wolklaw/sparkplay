/* The transform unit: model to view to clip space, lighting, and texture-coordinate
 * generation. XF memory holds raw words; matrices and lights are floats in them. */
#include "gc/gc.h"
#include <math.h>

static inline float fw(const struct gx_state *x, u32 addr) {
    float f;
    u32 v = x->xfmem[addr & 0x7FF];
    memcpy(&f, &v, 4);
    return f;
}
static inline float fr(const struct gx_state *x, u32 reg) {
    float f;
    u32 v = x->xfreg[reg];
    memcpy(&f, &v, 4);
    return f;
}
typedef float v4 __attribute__((vector_size(16)));
typedef int i4 __attribute__((vector_size(16)));

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void unpack_rgba(u32 v, float c[4]) {
    c[0] = (float)(v >> 24); c[1] = (float)((v >> 16) & 255); c[2] = (float)((v >> 8) & 255); c[3] = (float)(v & 255);
}

/* What the registers ask for, worked out once and kept until one of them changes (xf_write in gx_cp.c says when) */
struct chan { u32 mask, dfn, att; int matv, ambv, lit; };
static struct {
    const gc *of;
    float p[6];
    u32 ortho, nc, ntg;
    int need_n;
    v4 mat[2], amb[2];
    struct chan col[2], alp[2];
    int joint[2];                                      /* the channel's alpha is lit just as its colour is */
    struct { v4 col; float a[3], k[3], lp[3], ld[3]; } L[8];
    struct { u32 type, src, proj, norm, post; int dual; } tg[8];
} P;

static struct chan chan_get(u32 ctl) {
    struct chan c = { ((ctl >> 2) & 15) | ((ctl >> 11) & 15) << 4, (ctl >> 7) & 3, 0, ctl & 1, (ctl >> 6) & 1, (ctl >> 1) & 1 };
    if (ctl & 0x200) c.att = (ctl & 0x400) ? 1 : 2;    /* spot, specular */
    if (!c.lit) { c.mask = c.dfn = c.att = 0; c.ambv = 0; }
    return c;
}

static void plan_build(gc *g) {
    const struct gx_state *x = &g->gx;
    P.of = g;
    g->xf_dirty = 0;
    for (u32 i = 0; i < 6; i++) P.p[i] = fr(x, 0x20 + i);
    P.ortho = x->xfreg[0x26];
    P.nc = x->xfreg[0x09] & 3;
    if (P.nc > 2) P.nc = 2;
    P.need_n = 0;
    for (u32 c = 0; c < P.nc; c++) {
        float t[4];
        unpack_rgba(x->xfreg[0x0C + c], t); memcpy(&P.mat[c], t, 16);
        unpack_rgba(x->xfreg[0x0A + c], t); memcpy(&P.amb[c], t, 16);
        P.col[c] = chan_get(x->xfreg[0x0E + c]);
        P.alp[c] = chan_get(x->xfreg[0x10 + c]);
        P.joint[c] = !memcmp(&P.col[c], &P.alp[c], sizeof P.col[c]);
        if (P.col[c].mask | P.alp[c].mask) P.need_n = 1;
    }
    for (u32 l = 0; l < 8; l++) {
        u32 b = 0x600 + l * 16;
        float t[4];
        unpack_rgba(x->xfmem[b + 3], t);
        memcpy(&P.L[l].col, t, 16);
        for (u32 i = 0; i < 3; i++) {
            P.L[l].a[i] = fw(x, b + 4 + i); P.L[l].k[i] = fw(x, b + 7 + i);
            P.L[l].lp[i] = fw(x, b + 10 + i); P.L[l].ld[i] = fw(x, b + 13 + i);
        }
    }
    P.ntg = x->xfreg[0x3F] & 15;
    if (P.ntg > 8) P.ntg = 8;
    for (u32 i = 0; i < P.ntg; i++) {
        u32 v = x->xfreg[0x40 + i], pw = x->xfreg[0x50 + i];
        P.tg[i].type = (v >> 4) & 3; P.tg[i].src = (v >> 7) & 31; P.tg[i].proj = v & 2;
        P.tg[i].norm = pw & 0x100; P.tg[i].post = 0x500 + (pw & 0x3F) * 4;
        P.tg[i].dual = x->xfreg[0x12] & 1;
        if (P.tg[i].dual && !P.tg[i].norm) {            /* most post-transforms change nothing */
            int same = 1;
            for (u32 k = 0; k < 12; k++) if (fw(x, P.tg[i].post + k) != ((k % 5) ? 0.0f : 1.0f)) same = 0;
            if (same) P.tg[i].dual = 0;
        }
    }
}

/* ambient plus what the lights give */
static inline v4 light(struct chan c, v4 sum, const float vp[3], const float vn[3]) {
    for (u32 m = c.mask; m; m &= m - 1) {
        u32 l = (u32)__builtin_ctz(m);
        float f = 1;
        if (c.dfn | c.att) {
            const float *lp = P.L[l].lp, *ld = P.L[l].ld, *A = P.L[l].a, *K = P.L[l].k;
            float L[3] = {lp[0] - vp[0], lp[1] - vp[1], lp[2] - vp[2]};
            float d2 = L[0] * L[0] + L[1] * L[1] + L[2] * L[2], d = sqrtf(d2);
            float inv = d > 0 ? 1.0f / d : 0;
            float ndl = (vn[0] * L[0] + vn[1] * L[1] + vn[2] * L[2]) * inv;
            if (c.dfn == 1) f = ndl;
            else if (c.dfn) { if (!(ndl > 0)) continue; f = ndl; }
            if (c.att == 1) {
                float cs = (L[0] * ld[0] + L[1] * ld[1] + L[2] * ld[2]) * inv;
                if (cs < 0) cs = 0;
                float ca = A[0] + A[1] * cs + A[2] * cs * cs, da = K[0] + K[1] * d + K[2] * d2;
                f *= ca > 0 && da != 0 ? ca / da : 0;
            } else if (c.att == 2) {
                float s = ndl > 0 ? vn[0] * ld[0] + vn[1] * ld[1] + vn[2] * ld[2] : 0;
                if (s < 0) s = 0;
                float ca = A[0] + A[1] * s + A[2] * s * s, da = K[0] + K[1] * s + K[2] * s * s;
                f *= ca > 0 && da != 0 ? ca / da : 0;
            }
        }
        sum += P.L[l].col * f;
    }
    const v4 lo = {0, 0, 0, 0}, hi = {255, 255, 255, 255};
    i4 m = sum > lo;                                    /* clamped, with a NaN as 0 */
    sum = (v4)((i4)sum & m);
    m = sum < hi;
    return (v4)(((i4)sum & m) | ((i4)hi & ~m));
}

static inline v4 chan_eval(struct chan k, int c, v4 vc, const float vp[3], const float vn[3]) {
    v4 mat = k.matv ? vc : P.mat[c];
    if (!k.lit) return mat;
    return mat * light(k, k.ambv ? vc : P.amb[c], vp, vn) * (1.0f / 255.0f);
}

void gx_xf_vertex(gc *g, const struct gx_vin *in, struct gx_vert *out) {
    const struct gx_state *x = &g->gx;
    if (g->xf_dirty || P.of != g) plan_build(g);
    float m[12], vp[3], vn[3] = {0, 0, 0};
    const float *pos = in->pos, *nrm = in->nrm;
    memcpy(m, &x->xfmem[(in->pmi & 0x3F) * 4], 48);     /* at most row 63 + 2, well inside XF memory */
    for (int r = 0; r < 3; r++) vp[r] = m[r * 4] * pos[0] + m[r * 4 + 1] * pos[1] + m[r * 4 + 2] * pos[2] + m[r * 4 + 3];
    if (P.need_n) {
        memcpy(m, &x->xfmem[0x400 + (in->pmi & 0x1F) * 3], 36);
        for (int r = 0; r < 3; r++) vn[r] = m[r * 3] * nrm[0] + m[r * 3 + 1] * nrm[1] + m[r * 3 + 2] * nrm[2];
        float nl = sqrtf(vn[0] * vn[0] + vn[1] * vn[1] + vn[2] * vn[2]);
        if (nl > 0) { nl = 1 / nl; vn[0] *= nl; vn[1] *= nl; vn[2] *= nl; }
    }

    /* projection */
    const float *p = P.p;
    if (!P.ortho) {
        out->x = p[0] * vp[0] + p[1] * vp[2];
        out->y = p[2] * vp[1] + p[3] * vp[2];
        out->z = p[4] * vp[2] + p[5];
        out->w = -vp[2];
    } else {
        out->x = p[0] * vp[0] + p[1];
        out->y = p[2] * vp[1] + p[3];
        out->z = p[4] * vp[2] + p[5];
        out->w = 1;
    }

    /* colours */
    for (u32 c = 0; c < 2; c++) {
        v4 r = {255, 255, 255, 255};
        if (c < P.nc) {
            v4 vc;
            memcpy(&vc, in->col[c], 16);
            r = chan_eval(P.col[c], (int)c, vc, vp, vn);
            if (!P.joint[c]) r[3] = chan_eval(P.alp[c], (int)c, vc, vp, vn)[3];
        }
        memcpy(out->c[c], &r, 16);
    }

    /* texture coordinates */
    for (u32 i = 0; i < P.ntg; i++) {
        u32 type = P.tg[i].type, src = P.tg[i].src;
        float s, t, q = 1;
        if (type >= 2) {                                /* colour-generated: the channel's red and green */
            s = out->c[type - 2][0] / 255; t = out->c[type - 2][1] / 255;
        } else {
            float a = 0, b = 0, c = 1;
            if (src >= 5 && src <= 12) { a = in->tex[src - 5][0]; b = in->tex[src - 5][1]; }
            else if (src == 0) { a = pos[0]; b = pos[1]; c = pos[2]; }
            else if (src == 1) { a = nrm[0]; b = nrm[1]; c = nrm[2]; }
            else if (src == 2) { a = in->col[0][0] / 255; b = in->col[0][1] / 255; }
            memcpy(m, &x->xfmem[(in->tmi[i] & 0x7F) * 4], 48);
            s = m[0] * a + m[1] * b + m[2] * c + m[3];
            t = m[4] * a + m[5] * b + m[6] * c + m[7];
            if (P.tg[i].proj) q = m[8] * a + m[9] * b + m[10] * c + m[11];
        }
        if (P.tg[i].dual) {
            if (P.tg[i].norm) {
                float l = sqrtf(s * s + t * t + q * q);
                if (l > 0) { s /= l; t /= l; q /= l; }
            }
            memcpy(m, &x->xfmem[P.tg[i].post], 48);
            float ps = m[0] * s + m[1] * t + m[2] * q + m[3];
            float pt = m[4] * s + m[5] * t + m[6] * q + m[7];
            q = m[8] * s + m[9] * t + m[10] * q + m[11];
            s = ps; t = pt;
        }
        out->t[i][0] = s; out->t[i][1] = t; out->t[i][2] = q;
    }
    if (P.ntg < 8) memset(out->t[P.ntg], 0, (8 - P.ntg) * sizeof out->t[0]);
}
