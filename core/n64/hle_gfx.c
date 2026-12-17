/* The high-level graphics front end: reads an F3DZEX2 display list in C. See hle.h.
 *
 * It does what the microcode does to the RSP's state (matrices, vertices, lights, geometry
 * mode, segments) and borrows the RDP's own state tracker (rdp.c: modes, combiner, tiles,
 * TMEM, loads) so the two stay one implementation. What leaves here is a draw list of float
 * triangles and rectangles with their states, for a backend to draw. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <math.h>
#include "n64/hle.h"

#define RMASK (RDRAM_SIZE - 1)
#define MAXV 64
#define MAXMV 20
#define MAXDL 18

/* geometry mode */
enum { GM_ZBUFFER = 0x1, GM_SHADE = 0x4, GM_CULL_FRONT = 0x200, GM_CULL_BACK = 0x400,
       GM_FOG = 0x10000, GM_LIGHTING = 0x20000, GM_TEXGEN = 0x40000, GM_TEXGEN_LIN = 0x80000,
       GM_SMOOTH = 0x200000, GM_POINT_LIGHT = 0x400000 };

typedef struct tcache_ent { u64 key; u32 id; u16 w, h; } tcache_ent;
#define TC_SIZE 8192

/* frame interpolation: one vertex load of a task, kept until the end of the next */
typedef struct vload { u32 addr, next; u32 used; int pj; float mv[16], mvp[16]; } vload;
#define IPROJ 16                    /* projections of a task kept for it */
#define LB 4096                     /* hash buckets by vertex address */
#define IMATCH 400.0f               /* a load matches the last task's only if its model moved less (world units) */

struct hle {
    hle_backend be;
    int have_be;
    int ws;
    hle_dl dl;
    hle_stats st;

    /* the microcode's state; it lives on between tasks as DMEM does */
    float mv[MAXMV][16]; int mvn;
    float proj[16], mvp[16];
    u8 lights[16][16];
    int numlights;
    u32 geom;
    int tex_on, tex_tile, tex_level; u16 tex_s, tex_t;
    int fog_fm, fog_fo;
    int clip_ratio;                  /* the guard band, in screens either side (0: not set, 2) */
    u32 seg[16];
    s16 vps[4], vpt[4];
    hle_vtx v[MAXV];
    float vzs[MAXV];                 /* screen z, for BRANCH_Z */
    u32 half1, half2;

    /* the RDP-side tracking */
    int target_dirty, tex_dirty, state_dirty;
    int have_state; u32 last_state;
    u32 seam_src, seam_dst;     /* the last state seamless_tile copied, and its copy */
    hle_tile_ref tref[2];
    u32 ranges[16][2]; int nranges;  /* images drawn to in this task: [addr, end) */
    u32 cur_target[2];
    u32 box;                    /* 16:9: the image a painted room was drawn to in this task, else 0 */
    u32 drawn[8], ndrawn;       /* the screen-wide images last drawn to */
    /* the last LoadTile, when it read a strip of one of those (16-bit): the image, its width, where the strip starts, and
       the TMEM it went to. OoT's pause screen draws its saved picture back so, a strip at a time (whole_strip) */
    u32 strip_img, strip_tmem, strip_line; u16 strip_w; int strip_s, strip_t;
    u32 whole_img, whole_tex;   /* that image decoded whole in this task (texture id), 0: none */

    /* decoded textures */
    tcache_ent tc[TC_SIZE]; u32 tc_n, next_id; u64 tc_bytes;
    u64 est_cmds, est_tris;
    u64 main_hash; int s2dex;       /* the task's microcode; S2DEX is loaded for pre-rendered backgrounds */

    /* frame interpolation (hle_set_interp): the vertex loads of this task [lc] and the last [lc ^ 1] */
    int interp, lc;
    vload *ld[2]; u32 nld[2], cld[2];
    u32 *bucket[2];                 /* LB heads each, 0 = empty, else index + 1 */
    u32 i_valid, i_jump;            /* loads in view both times, and of those the ones that jumped */
    u16 i_hist[64];                 /* how far those moved on screen, in steps of 1/32 of the view */
    float pj[2][IPROJ][16]; int npj[2];   /* the projections (the games' cameras) they were drawn with */
    float pm[16]; int i_real;       /* interp_match's answer, and whether it's the same model's */
    u32 i_med;                      /* the median step of the last task with enough loads, same units */
};

/* ───────────────────────── the draw list ───────────────────────── */

#define GROW(arr, n, cap, T) do { if ((n) >= (cap)) { (cap) = (cap) ? (cap) * 2 : 1024; \
    (arr) = (T *)realloc((arr), (size_t)(cap) * sizeof(T)); } } while (0)

static hle_op *op_new(hle *h, int kind) {
    hle_dl *d = &h->dl;
    GROW(d->ops, d->nops, d->cops, hle_op);
    hle_op *o = &d->ops[d->nops++];
    memset(o, 0, sizeof *o);
    o->kind = (u8)kind;
    return o;
}

static void dl_flush(n64 *n, hle *h) {
    hle_dl *d = &h->dl;
    d->rdram = n->rdram;
    if ((d->nops || d->cut) && h->have_be) h->be.exec(h->be.ctx, d);
    d->nverts = d->nstates = d->nops = d->npix = 0;
    d->cut = 0;
    h->have_state = 0;
    h->cur_target[0] = h->cur_target[1] = 0xFFFFFFFFu;
    h->target_dirty = 1;
}

static void mat_ident(float *m);
hle *hle_create(void) {
    hle *h = (hle *)calloc(1, sizeof *h);
    if (h) { h->next_id = 1; mat_ident(h->mv[0]); mat_ident(h->proj); mat_ident(h->mvp); }
    return h;
}

void hle_set_widescreen(hle *h, int on) { if (h) { h->ws = on != 0; h->state_dirty = 1; } }

void hle_set_interp(hle *h, int on) {
    if (!h) return;
    on = on != 0;
    if (on && (!h->bucket[0] || !h->bucket[1])) {
        for (int i = 0; i < 2; i++) {
            if (!h->bucket[i]) h->bucket[i] = (u32 *)calloc(LB, sizeof(u32));
            if (!h->bucket[i]) return;
        }
    }
    if (on && !h->interp) { h->nld[0] = h->nld[1] = 0; h->npj[0] = h->npj[1] = 0; memset(h->bucket[0], 0, LB * 4); memset(h->bucket[1], 0, LB * 4); }
    h->interp = on;
}

void hle_destroy(hle *h) {
    if (!h) return;
    free(h->ld[0]); free(h->ld[1]); free(h->bucket[0]); free(h->bucket[1]);
    free(h->dl.verts); free(h->dl.states); free(h->dl.ops); free(h->dl.pixels);
    free(h);
}

void hle_set_backend(hle *h, const hle_backend *be) {
    if (be) { h->be = *be; h->have_be = 1; }
    else { memset(&h->be, 0, sizeof h->be); h->have_be = 0; }
}

const hle_stats *hle_get_stats(hle *h) { return &h->st; }

/* ───────────────────────── math ───────────────────────── */

static void mat_mul(float *out, const float *a, const float *b) {   /* out = a x b, row vectors */
    float t[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            t[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] +
                           a[i * 4 + 3] * b[12 + j];
    memcpy(out, t, sizeof t);
}

static void mat_ident(float *m) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1;
}

static void mvp_update(hle *h) { mat_mul(h->mvp, h->mv[h->mvn], h->proj); if (h->ws) h->state_dirty = 1; }

static inline u32 segaddr(const hle *h, u32 a) {
    return (h->seg[(a >> 24) & 15] + (a & 0xFFFFFF)) & RMASK;
}

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ───────────────────────── state snapshots and textures ───────────────────────── */

static u64 fnv(u64 hsh, const u8 *p, size_t len) {
    for (size_t i = 0; i < len; i++) { hsh ^= p[i]; hsh *= 0x100000001B3ull; }
    return hsh;
}

static u64 fnv64(const u8 *p, size_t len) { return fnv(0xCBF29CE484222325ull, p, len); }

static void tile_ref(n64 *n, hle *h, int ti, hle_tile_ref *out) {
    const rdp *d = &n->dp;
    const rdp_tile *t = &d->tiles[ti & 7];
    memset(out, 0, sizeof *out);
    int smax = ((int)t->sh - (int)t->sl) >> 2, tmax = ((int)t->th - (int)t->tl) >> 2;
    if (smax < 0) smax = 0;
    if (tmax < 0) tmax = 0;
    int W = t->mask_s ? 1 << t->mask_s : smax + 1, H = t->mask_t ? 1 << t->mask_t : tmax + 1;
    if (W > 1024) W = 1024;
    if (H > 1024) H = 1024;
    out->w = (u16)W; out->h = (u16)H; out->smax = (s16)smax; out->tmax = (s16)tmax;
    out->mask_s = t->mask_s; out->mask_t = t->mask_t;
    out->mirror_s = t->ms; out->mirror_t = t->mt;
    out->clamp_s = (u8)(t->cs || !t->mask_s); out->clamp_t = (u8)(t->ct || !t->mask_t);
    out->scale_s = t->shift_s <= 10 ? 1.0f / (float)(1 << t->shift_s) : (float)(1 << (16 - t->shift_s));
    out->scale_t = t->shift_t <= 10 ? 1.0f / (float)(1 << t->shift_t) : (float)(1 << (16 - t->shift_t));
    out->sl = (float)t->sl / 4.0f; out->tl = (float)t->tl / 4.0f;

    /* what the texels depend on */
    u32 start = (u32)t->tmem * 8, bytes = (u32)H * t->line * 8;
    if (bytes < 8) bytes = 8;
    if (t->siz == 3) { start = 0; bytes = 4096; }
    if (start > 4096) start = 4096;
    if (start + bytes > 4096) bytes = 4096 - start;
    u64 k = 0xCBF29CE484222325ull;
    u8 hdr[24] = { t->fmt, t->siz, t->pal, d->m.tlut_en, d->m.tlut_ia, t->mask_s, t->mask_t, t->ms,
                   t->mt, t->cs, t->ct, (u8)(t->line), (u8)(t->line >> 8), (u8)smax, (u8)(smax >> 8),
                   (u8)tmax, (u8)(tmax >> 8), (u8)W, (u8)(W >> 8), (u8)H, (u8)(H >> 8) };
    k = fnv(k, hdr, sizeof hdr);
    k = fnv(k, d->tmem + start, bytes);
    if (d->m.tlut_en) k = fnv(k, d->tmem + 2048, 2048);
    if (!k) k = 1;

    u32 slot = (u32)(k % TC_SIZE);
    for (u32 i = 0; i < TC_SIZE; i++) {
        tcache_ent *e = &h->tc[(slot + i) % TC_SIZE];
        if (e->key == k && e->id) { out->tex = e->id; h->st.tex_hits++; return; }
        if (!e->id) break;
    }
    /* a new texture. A full table or a big cache starts over, and the backend drops its copies */
    if (h->tc_n > TC_SIZE * 3 / 4 || h->tc_bytes > (192u << 20)) {
        op_new(h, HOP_TEXRESET);
        memset(h->tc, 0, sizeof h->tc);
        h->tc_n = 0; h->tc_bytes = 0; h->have_state = 0;
        h->whole_img = 0;
    }
    hle_dl *dl = &h->dl;
    u32 need = (u32)W * (u32)H;
    while (dl->npix + need > dl->cpix) {
        dl->cpix = dl->cpix ? dl->cpix * 2 : 1u << 20;
        dl->pixels = (u32 *)realloc(dl->pixels, (size_t)dl->cpix * 4);
    }
    u32 *px = dl->pixels + dl->npix;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            u32 c = rdp_hle_texel(d, ti, x, y);
            px[y * W + x] = ((c & 255) << 24) | (((c >> 8) & 255) << 16) | (((c >> 16) & 255) << 8) | (c >> 24);
        }
    hle_op *o = op_new(h, HOP_TEX);
    o->id = h->next_id++; o->w = (u16)W; o->h = (u16)H; o->first = dl->npix;
    dl->npix += need;
    out->tex = o->id;
    for (u32 i = 0; i < TC_SIZE; i++) {
        tcache_ent *e = &h->tc[(slot + i) % TC_SIZE];
        if (!e->id) { e->key = k; e->id = o->id; e->w = (u16)W; e->h = (u16)H; break; }
    }
    h->tc_n++; h->tc_bytes += (u64)need * 4;
    h->st.tex_decoded++;
}

static void mark_dirty(hle *h) { h->state_dirty = 1; }
static void mark_tex(hle *h) { h->tex_dirty = 1; h->state_dirty = 1; }

/* The current state as an index into the list's states; a rectangle names its own tile */
static u32 cur_state(n64 *n, hle *h, int rect, int tile) {
    rdp *d = &n->dp;
    hle_dl *dl = &h->dl;
    if (!rect && !h->state_dirty && h->have_state) return h->last_state;
    hle_state s;
    memset(&s, 0, sizeof s);
    s.m = d->m;
    memcpy(s.cc_ix, d->cc_ix, sizeof s.cc_ix);
    memcpy(s.prim, d->prim, 4); memcpy(s.env, d->env, 4);
    memcpy(s.fog, d->fog, 4); memcpy(s.blend, d->blend, 4);
    s.prim_lod_frac = d->prim_lod_frac;
    memcpy(s.convert, d->convert, sizeof s.convert);
    memcpy(s.key_center, d->key_center, 3); memcpy(s.key_scale, d->key_scale, 3);
    memcpy(s.key_width, d->key_width, sizeof s.key_width);
    s.fill = d->fill;
    s.rect = (u8)rect; s.direct = (u8)rect;
    /* in 16:9, 2D is squeezed back to 4:3: rectangles, orthographic geometry, and 3D drawn through a
     * viewport narrower than the image (HUD pieces such as OoT's A button, a small perspective view
     * of their own; the world's views are full width, and letterboxing narrows the height only).
     * Only on screen-wide images: one narrower is drawn offscreen and shown later as a rectangle,
     * which is squeezed then (OoT's Link on the equipment page) */
    s.ui = (u8)(h->ws && d->ci_w >= 300 && (rect || (h->proj[3] == 0.f && h->proj[7] == 0.f && h->proj[11] == 0.f && h->proj[15] != 0.f)
                          || (h->vps[0] > 0 && h->vps[0] < 4 * 150)));
    s.box = (u8)(h->box && h->box == d->ci_addr && !rect && !s.ui);
    s.shade = rect ? 1 : (h->geom & GM_SHADE) != 0;   /* a rectangle carries its shade in its vertices (do_rect) */
    s.depth_test = !rect && (h->geom & GM_ZBUFFER) && d->m.z_cmp;
    s.depth_write = !rect && (h->geom & GM_ZBUFFER) && d->m.z_upd;
    s.tex_on = rect ? 1 : (u8)h->tex_on;
    for (int i = 0; i < 4; i++) { s.vp_scale[i] = h->vps[i]; s.vp_trans[i] = h->vpt[i]; }
    s.sc_x0 = d->sc_xh >> 2; s.sc_y0 = d->sc_yh >> 2;
    s.sc_x1 = (d->sc_xl + 3) >> 2; s.sc_y1 = (d->sc_yl + 3) >> 2;
    int t0 = rect ? tile : h->tex_tile;
    if (rect || h->tex_dirty || h->state_dirty) {
        if (s.tex_on && d->m.need_t0) tile_ref(n, h, t0, &s.tile[0]);
        if (s.tex_on && d->m.need_t1) tile_ref(n, h, t0 + 1, &s.tile[1]);
        if (!rect) { h->tref[0] = s.tile[0]; h->tref[1] = s.tile[1]; }
    }
    h->tex_dirty = 0;
    if (!rect && h->have_state && !memcmp(&dl->states[h->last_state], &s, sizeof s)) {
        h->state_dirty = 0;
        return h->last_state;
    }
    GROW(dl->states, dl->nstates, dl->cstates, hle_state);
    dl->states[dl->nstates] = s;
    h->last_state = dl->nstates++;
    h->have_state = 1;
    if (!rect) h->state_dirty = 0;
    return h->last_state;
}

static void ensure_target(n64 *n, hle *h) {
    rdp *d = &n->dp;
    if (!h->target_dirty && h->cur_target[0] == d->ci_addr && h->cur_target[1] == d->z_addr) return;
    h->target_dirty = 0;
    h->cur_target[0] = d->ci_addr; h->cur_target[1] = d->z_addr;
    if (d->ci_w >= 300) {
        u32 i = 0;
        while (i < 8 && h->drawn[i] != d->ci_addr) i++;
        if (i == 8) h->drawn[h->ndrawn++ & 7] = d->ci_addr;
    }
    hle_op *o = op_new(h, HOP_TARGET);
    o->addr = d->ci_addr; o->zaddr = d->z_addr; o->siz = d->ci_siz; o->w = d->ci_w; o->h = 240;
    u32 bpp = d->ci_siz == 3 ? 4 : d->ci_siz == 2 ? 2 : 1, end = d->ci_addr + (u32)d->ci_w * 240 * bpp;
    for (int i = 0; i < h->nranges; i++)
        if (h->ranges[i][0] == d->ci_addr) { if (end > h->ranges[i][1]) h->ranges[i][1] = end; return; }
    if (h->nranges < 16) { h->ranges[h->nranges][0] = d->ci_addr; h->ranges[h->nranges][1] = end; h->nranges++; }
}

static hle_vtx *vtx_new(hle *h, int count, hle_op **opout, u32 state, u32 dladdr) {
    hle_dl *dl = &h->dl;
    while (dl->nverts + (u32)count > dl->cverts) {
        dl->cverts = dl->cverts ? dl->cverts * 2 : 1u << 16;
        dl->verts = (hle_vtx *)realloc(dl->verts, (size_t)dl->cverts * sizeof(hle_vtx));
    }
    hle_op *o = dl->nops ? &dl->ops[dl->nops - 1] : NULL;
    if (!(o && o->kind == HOP_TRIS && o->state == state && o->first + o->count == dl->nverts)) {
        o = op_new(h, HOP_TRIS);
        o->state = state; o->first = dl->nverts; o->dl = dladdr;
        h->st.draws++;
    }
    hle_vtx *v = dl->verts + dl->nverts;
    dl->nverts += (u32)count;
    o->count += (u32)count;
    *opout = o;
    return v;
}

/* ───────────────────────── vertices and triangles ───────────────────────── */

static inline u32 lhash(u32 a) { return (a >> 3) * 2654435761u >> 20; }   /* LB = 4096 buckets */

/* the task's projection now, as an index into those it has used; -1 if there are too many */
static int interp_proj(hle *h, int c) {
    for (int i = h->npj[c] - 1; i >= 0; i--) if (!memcmp(h->pj[c][i], h->proj, sizeof h->proj)) return i;
    if (h->npj[c] >= IPROJ) return -1;
    memcpy(h->pj[c][h->npj[c]], h->proj, sizeof h->proj);
    return h->npj[c]++;
}

/* how differently two model matrices are turned and scaled: 0 the same, 6 the opposite. *flip: an
   axis turned more than a right angle, so halfway between the two the model would be flat */
static float interp_turn(const float *a, const float *b, int *flip) {
    float e = 0;
    *flip = 0;
    for (int r = 0; r < 12; r += 4) {
        float aa = a[r] * a[r] + a[r+1] * a[r+1] + a[r+2] * a[r+2], bb = b[r] * b[r] + b[r+1] * b[r+1] + b[r+2] * b[r+2];
        float ab = a[r] * b[r] + a[r+1] * b[r+1] + a[r+2] * b[r+2];
        if (aa + bb <= 0) continue;
        e += (aa + bb - 2 * ab) / (aa + bb);
        if (ab < 0) *flip = 1;
    }
    return e;
}

/* Frame interpolation: this load is noted, and the last task's load of the same vertices whose
   model matrix was placed nearest (and not taken yet) gives the matrix the vertices had then. The
   games put the camera in the projection, so the model matrix's translation is a place in the
   world, and the nearest one is the same object even when the draw order changed. Of several in
   one place (the shadows of Link's feet, one per light) it's the one turned the same way, then the
   first drawn. Something new, or turned too far to move between, only follows the camera. NULL:
   nothing to go by. */
static const float *interp_match(hle *h, u32 a, int nv) {
    h->i_real = 0;
    if (!h->interp || h->s2dex || nv <= 0) return NULL;
    const float *mv = h->mv[h->mvn];
    int c = h->lc, p = c ^ 1, flip = 0, fl;
    GROW(h->ld[c], h->nld[c], h->cld[c], vload);
    vload *L = &h->ld[c][h->nld[c]];
    u32 b = lhash(a);
    L->addr = a; L->used = 0;
    L->pj = interp_proj(h, c);
    memcpy(L->mv, mv, sizeof L->mv);
    memcpy(L->mvp, h->mvp, sizeof L->mvp);
    L->next = h->bucket[c][b];
    h->bucket[c][b] = ++h->nld[c];
    h->st.i_loads++;
    vload *best = NULL;
    float bd = 1e30f;
    for (u32 k = h->bucket[p][b]; k; k = h->ld[p][k - 1].next) {
        vload *q = &h->ld[p][k - 1];
        if (q->addr != a || q->used) continue;
        float dx = q->mv[12] - mv[12], dy = q->mv[13] - mv[13], dz = q->mv[14] - mv[14], d = dx * dx + dy * dy + dz * dz;
        if (d >= IMATCH * IMATCH || d > bd) continue;
        d += 100.0f * interp_turn(q->mv, mv, &fl);
        if (d <= bd) { bd = d; best = q; flip = fl; }     /* <=: the list runs from the last drawn to the first */
    }
    const float *pj = NULL;
    if (best) {
        best->used = 1;
        h->st.i_matched++;
        h->i_real = 1;
        if (!flip) return best->mvp;
        if (best->pj >= 0) pj = h->pj[p][best->pj];
    } else {                           /* the camera's last place: the projection most like this one */
        float pd = 1e30f;
        for (int i = 0; i < h->npj[p]; i++) {
            const float *q = h->pj[p][i];
            if ((q[15] == 1.f) != (h->proj[15] == 1.f)) continue;
            float d = 0;
            for (int k = 0; k < 16; k++) d += (q[k] - h->proj[k]) * (q[k] - h->proj[k]);
            if (d < pd) { pd = d; pj = q; }
        }
    }
    if (!pj) return NULL;
    float m[16];
    memcpy(m, mv, sizeof m);
    if (best) memcpy(m + 12, best->mv + 12, 3 * sizeof(float));
    mat_mul(h->pm, m, pj);
    return h->pm;
}

static void do_vtx(n64 *n, hle *h, u32 w0, u32 w1) {
    int nv = (w0 >> 12) & 0xFF, v0 = (int)((w0 >> 1) & 0x7F) - nv;
    u32 a = segaddr(h, w1);
    const float *mv = h->mv[h->mvn];
    int lit = (h->geom & GM_LIGHTING) != 0, texgen = (h->geom & GM_TEXGEN) != 0;
    int amb_slot = 2 + h->numlights;
    const float *pm = interp_match(h, a, nv);
    for (int i = 0; i < nv; i++) {
        int idx = v0 + i;
        if (idx < 0 || idx >= MAXV) continue;
        const u8 *p = n->rdram + ((a + (u32)i * 16) & RMASK);
        float x = (float)(s16)be16(p), y = (float)(s16)be16(p + 2), z = (float)(s16)be16(p + 4);
        hle_vtx *o = &h->v[idx];
        o->x = x * h->mvp[0] + y * h->mvp[4] + z * h->mvp[8] + h->mvp[12];
        o->y = x * h->mvp[1] + y * h->mvp[5] + z * h->mvp[9] + h->mvp[13];
        o->z = x * h->mvp[2] + y * h->mvp[6] + z * h->mvp[10] + h->mvp[14];
        o->w = x * h->mvp[3] + y * h->mvp[7] + z * h->mvp[11] + h->mvp[15];
        if (pm) {
            o->px = x * pm[0] + y * pm[4] + z * pm[8] + pm[12];
            o->py = x * pm[1] + y * pm[5] + z * pm[9] + pm[13];
            o->pz = x * pm[2] + y * pm[6] + z * pm[10] + pm[14];
            o->pw = x * pm[3] + y * pm[7] + z * pm[11] + pm[15];
            if (i == 0 && h->i_real && o->w > 1.0f && o->pw > 1.0f) {     /* for telling a camera cut */
                h->i_valid++;
                float dx = o->x / o->w - o->px / o->pw, dy = o->y / o->w - o->py / o->pw;
                if (fabsf(dx) > 0.8f || fabsf(dy) > 0.8f) h->i_jump++;
                float m = fmaxf(fabsf(dx), fabsf(dy)) * 16.0f;
                h->i_hist[m < 63.0f ? (int)m : 63]++;
            }
        } else { o->px = o->x; o->py = o->y; o->pz = o->z; o->pw = o->w; }
        float s = (float)(s16)be16(p + 8), t = (float)(s16)be16(p + 10);
        float nx = 0, ny = 0, nz = 0;
        if (lit || texgen) {
            float ix = (float)(s8)p[12], iy = (float)(s8)p[13], iz = (float)(s8)p[14];
            nx = ix * mv[0] + iy * mv[4] + iz * mv[8];
            ny = ix * mv[1] + iy * mv[5] + iz * mv[9];
            nz = ix * mv[2] + iy * mv[6] + iz * mv[10];
            float l = sqrtf(nx * nx + ny * ny + nz * nz);
            if (l > 0) { nx /= l; ny /= l; nz /= l; }
        }
        if (lit) {
            const u8 *am = h->lights[amb_slot & 15];
            float r = am[0], g = am[1], b = am[2];
            float vx = 0, vy = 0, vz = 0;
            for (int k = 0; k < h->numlights; k++) {
                const u8 *L = h->lights[(2 + k) & 15];
                float dot, att = 1.0f;
                if ((h->geom & GM_POINT_LIGHT) && L[3]) {   /* a point light: position in view space */
                    {
                        vx = x * mv[0] + y * mv[4] + z * mv[8] + mv[12];
                        vy = x * mv[1] + y * mv[5] + z * mv[9] + mv[13];
                        vz = x * mv[2] + y * mv[6] + z * mv[10] + mv[14];
                    }
                    float lx = (float)(s16)be16(L + 8) - vx, ly = (float)(s16)be16(L + 10) - vy,
                          lz = (float)(s16)be16(L + 12) - vz;
                    float dist = sqrtf(lx * lx + ly * ly + lz * lz);
                    if (dist > 0) { lx /= dist; ly /= dist; lz /= dist; }
                    dot = nx * lx + ny * ly + nz * lz;
                    float den = L[3] / 16.0f + L[7] / 1024.0f * dist + L[15] / 32768.0f * dist * dist;
                    att = den > 1.0f ? 1.0f / den : 1.0f;
                } else {
                    dot = (nx * (float)(s8)L[8] + ny * (float)(s8)L[9] + nz * (float)(s8)L[10]) / 127.0f;
                }
                if (dot < 0) dot = 0;
                dot *= att;
                r += L[0] * dot; g += L[1] * dot; b += L[2] * dot;
            }
            o->r = clampf(r, 0, 255) / 255.0f; o->g = clampf(g, 0, 255) / 255.0f;
            o->b = clampf(b, 0, 255) / 255.0f;
        } else {
            o->r = p[12] / 255.0f; o->g = p[13] / 255.0f; o->b = p[14] / 255.0f;
        }
        o->a = p[15] / 255.0f;
        if (h->geom & GM_FOG) {
            float zn = o->w > 0 ? o->z / o->w : (o->z > 0 ? 1.f : -1.f);
            o->a = clampf(zn * (float)h->fog_fm + (float)h->fog_fo, 0, 255) / 255.0f;
        }
        if (texgen) {
            /* The microcode normalises the look-at directions but not the vertex normal, so the
               dot scales with the normal's stored length. Curves measured on the RSP running the
               games' own microcode: plain 0.5 + 0.4922 d, linear 0.5 + 0.26468 d + 0.22051 d^3
               (the same in Ocarina of Time and Majora's Mask). */
            const u8 *lx = h->lights[0], *ly = h->lights[1];
            float ix = (float)(s8)p[12], iy = (float)(s8)p[13], iz = (float)(s8)p[14];
            float nl = sqrtf(ix * ix + iy * iy + iz * iz) / 127.0f;
            float ax = (float)(s8)lx[8], ay = (float)(s8)lx[9], az = (float)(s8)lx[10];
            float bx = (float)(s8)ly[8], by = (float)(s8)ly[9], bz = (float)(s8)ly[10];
            float la = sqrtf(ax * ax + ay * ay + az * az), lb = sqrtf(bx * bx + by * by + bz * bz);
            float ds = la > 0 ? (nx * ax + ny * ay + nz * az) / la * nl : 0;
            float dt = lb > 0 ? (nx * bx + ny * by + nz * bz) / lb * nl : 0;
            if (h->geom & GM_TEXGEN_LIN) {
                s = 16384.0f + (0.26468f * ds + 0.22051f * ds * ds * ds) * 32768.0f;
                t = 16384.0f + (0.26468f * dt + 0.22051f * dt * dt * dt) * 32768.0f;
            } else {
                s = 16384.0f + 0.49219f * ds * 32768.0f; t = 16384.0f + 0.49219f * dt * 32768.0f;
            }
        }
        o->s = s * ((float)h->tex_s / 65536.0f) / 32.0f;
        o->t = t * ((float)h->tex_t / 65536.0f) / 32.0f;
        h->vzs[idx] = o->w > 0 ? o->z / o->w * (float)h->vps[2] + (float)h->vpt[2] : 0;
    }
}

#define WMIN (1.0f / 64)    /* the eye plane, for clipping: w below this is at or behind the eye */

/* A picture too big for TMEM is drawn as a grid of quads, one tile each, every tile clamped and
   sharing its last row and column of texels with the next (OoT's prerendered rooms). The RDP's
   bilinear filter samples half a texel early, so at the far edge of a quad it reaches only half way
   into the last texel, and at the near edge it clamps for half a texel. At 1x that is under a pixel;
   at a higher scale each tile edge shows as a line. A triangle that spans its whole tile (the
   corners on the first and last texels) gets a copy of its state marked seam, one bit per axis.
   Above 1x the backend moves the filter back by that half texel on those axes, so both quads reach
   the shared texel exactly at their common edge, and leaves out its half-pixel corner offset (it
   would clamp the first fragments of each tile again). At 1x it draws them as before. */
static int seamless_axis(hle_vtx *p, int np, int is_t, float scale, float base, int last) {
    if (last < 2) return 0;
    int lo = 0, hi = 0;
    for (int i = 0; i < np; i++) {
        float u = (is_t ? p[i].t : p[i].s) * scale - base;
        if (fabsf(u) < 0.01f) lo = 1;
        else if (fabsf(u - (float)last) < 0.01f) hi = 1;
        else return 0;
    }
    return lo && hi;
}

static u32 seamless_tile(hle *h, u32 st, hle_vtx *p, int np) {
    hle_dl *dl = &h->dl;
    const hle_state *s = &dl->states[st];
    const hle_tile_ref *r = &s->tile[0];
    if (!s->tex_on || !s->m.bilerp || !r->tex || s->m.cycle >= 2 || s->rect) return st;
    int hit = 0;
    if (r->clamp_s && !r->mask_s && seamless_axis(p, np, 0, r->scale_s, r->sl, r->smax)) hit |= 1;
    if (r->clamp_t && !r->mask_t && seamless_axis(p, np, 1, r->scale_t, r->tl, r->tmax)) hit |= 2;
    if (!hit) return st;
    hle_state c = *s;
    c.seam = (u8)hit;
    if (h->seam_dst < dl->nstates && h->seam_src == st && !memcmp(&dl->states[h->seam_dst], &c, sizeof c))
        return h->seam_dst;
    GROW(dl->states, dl->nstates, dl->cstates, hle_state);
    dl->states[dl->nstates] = c;
    h->seam_src = st;
    h->seam_dst = dl->nstates++;
    return h->seam_dst;
}

/* Clipping, done here in clip space the way the microcode does it, so colour and texture
   coordinates are cut at the same places and the result is split into the same triangles. The RDP
   steps colour across the screen linearly between the vertices it is given, so both matter: sent
   whole, a big floor triangle with one dark corner far off screen came out half again too bright,
   and split along the other diagonal its shading still differed. Plane 0 is the eye (w >= WMIN):
   the GPU's near plane is off for the depth clamp, and drivers do not all get vertices behind the
   eye right (the ground under the camera vanished in a low fly-over). The others are the sides of
   the guard band, x and y within clip_ratio * w, the ratio the game sets (OoT: 2).
   Observed on the reference (13 OoT scenes, every clipped polygon compared with the triangles the
   real microcode sent the RDP): the sides are cut in the order bottom, top, right, left; each pass
   walks the edges starting with the one from the last vertex back to the first; and the polygon is
   drawn as a fan around its last vertex. */
#define MAXPOLY 9

static float clip_dist(const hle_vtx *v, int plane, float gb) {
    switch (plane) {
    case 0: return v->w - WMIN;
    case 1: return gb * v->w + v->y;     /* bottom */
    case 2: return gb * v->w - v->y;     /* top */
    case 3: return gb * v->w - v->x;     /* right */
    default: return gb * v->w + v->x;    /* left */
    }
}

static int clip_plane(hle_vtx *poly, int np, int plane, float gb) {
    hle_vtx in[MAXPOLY];
    memcpy(in, poly, sizeof(hle_vtx) * (size_t)np);
    int no = 0;
    for (int i = 0; i < np; i++) {
        const hle_vtx *p = &in[(i + np - 1) % np], *q = &in[i];
        float dp = clip_dist(p, plane, gb), dq = clip_dist(q, plane, gb);
        if ((dp >= 0) != (dq >= 0) && no < MAXPOLY) {
            float t = dp / (dp - dq);
            const float *pf = &p->x, *qf = &q->x;
            float *of = &poly[no].x;
            for (int k = 0; k < 14; k++) of[k] = pf[k] + (qf[k] - pf[k]) * t;
            if (plane == 0) poly[no].w = WMIN;
            no++;
        }
        if (dq >= 0 && no < MAXPOLY) poly[no++] = *q;
    }
    return no;
}

/* all three behind the near plane, or all on one side outside: nothing to draw. The games' microcode
   does no near-plane clipping: a triangle in front of the near plane (w still positive) is drawn, its
   depth clamped (GL_DEPTH_CLAMP); ones at or behind the eye are not. o: 0 tests where the vertices are,
   10 where they were in the task before (px..pw) */
static int tri_off(const hle_vtx *va, const hle_vtx *vb, const hle_vtx *vc, int o) {
    const float *A = &va->x + o, *B = &vb->x + o, *C = &vc->x + o;
    return (A[2] < -A[3] && B[2] < -B[3] && C[2] < -C[3] && (A[3] <= 0 || B[3] <= 0 || C[3] <= 0)) ||
        (A[0] > A[3] && B[0] > B[3] && C[0] > C[3]) || (A[0] < -A[3] && B[0] < -B[3] && C[0] < -C[3]) ||
        (A[1] > A[3] && B[1] > B[3] && C[1] > C[3]) || (A[1] < -A[3] && B[1] < -B[3] && C[1] < -C[3]);
}

static void do_tri(n64 *n, hle *h, int a, int b, int c, u32 dladdr) {
    if (a >= MAXV || b >= MAXV || c >= MAXV) return;
    hle_vtx *va = &h->v[a], *vb = &h->v[b], *vc = &h->v[c];
    h->est_tris++;
    /* With frame interpolation, a triangle off screen now but on it in the task before is kept: the
       in-between pictures show it on its way out (a wall leaving the edge as the camera turns). Thrown
       away, what was drawn behind it showed there instead, a band at the edge in every in-between
       picture. The real picture is the same either way: nothing of it lands on the screen. */
    int edge_only = 0;
    if (tri_off(va, vb, vc, 0)) {
        if (!h->interp || tri_off(va, vb, vc, (int)(offsetof(hle_vtx, px) / sizeof(float)))) { h->st.clipped_away++; return; }
        edge_only = 1;
    }
    /* cut off what lies behind the eye or outside the guard band (see clip_plane) */
    hle_vtx poly[MAXPOLY];
    int np = 3;
    poly[0] = *va; poly[1] = *vb; poly[2] = *vc;
    if (!(h->geom & GM_SMOOTH)) {   /* flat: one colour, from the first vertex */
        poly[1].r = poly[2].r = poly[0].r; poly[1].g = poly[2].g = poly[0].g;
        poly[1].b = poly[2].b = poly[0].b; poly[1].a = poly[2].a = poly[0].a;
    }
    float gb = h->clip_ratio > 0 ? (float)h->clip_ratio : 2.0f;
    for (int plane = 0; plane < (edge_only ? 1 : 5); plane++) {   /* the guard band is where it is now */
        int out = 0;
        for (int i = 0; i < np; i++) out |= clip_dist(&poly[i], plane, gb) < 0;
        if (!out) continue;
        np = clip_plane(poly, np, plane, gb);
        if (np < 3) { h->st.clipped_away++; return; }
    }
    if (h->geom & (GM_CULL_FRONT | GM_CULL_BACK)) {
        float area = 0;                 /* twice the signed area on screen, the whole polygon */
        for (int i = 0; i < np; i++) {
            const hle_vtx *p = &poly[i], *q = &poly[(i + 1) % np];
            area += (p->x / p->w) * (q->y / q->w) - (q->x / q->w) * (p->y / p->w);
        }
        int front = area > 0;
        if (area == 0 || ((h->geom & GM_CULL_BACK) && !front) || ((h->geom & GM_CULL_FRONT) && front)) {
            h->st.culled++; return;
        }
    }
    ensure_target(n, h);
    u32 st = cur_state(n, h, 0, 0);
    /* The microcode hands the RDP s and t already multiplied by 1/w, with the triangle's nearest
       corner at one half, and expects the RDP to divide by w. With perspective correction off
       nothing divides, and the pixels get those numbers as they are (Majora's Mask's rising sun) */
    int raw_st = !n->dp.m.persp && n->dp.m.cycle < 2;
    if (!raw_st) st = seamless_tile(h, st, poly, np);
    hle_op *o;
    hle_vtx *out = vtx_new(h, (np - 2) * 3, &o, st, dladdr);
    for (int i = 0; i + 2 < np; i++) {   /* a fan around the last vertex */
        out[0] = poly[np - 1]; out[1] = poly[i]; out[2] = poly[i + 1];
        if (raw_st) {
            float wn = fminf(out[0].w, fminf(out[1].w, out[2].w));
            for (int k = 0; k < 3; k++) {
                float f = out[k].w > 0 && wn > 0 ? 0.5f * wn / out[k].w : 0.5f;
                out[k].s *= f; out[k].t *= f;
            }
        }
        out += 3;
    }
    h->st.tris++;
}

/* ───────────────────────── rectangles ───────────────────────── */

/* shade: the shade colour the combiner sees (1 for texture rectangles, 0 for a fill rectangle in
   1/2-cycle mode, which has no shade; see rdp_fill_rect) */
/* A whole 16-bit image in RDRAM as a texture of its own (do_bg, whole_strip): its id */
static u32 whole_tex(n64 *n, hle *h, u32 img, int w, int ht) {
    hle_dl *dl = &h->dl;
    u32 need = (u32)w * (u32)ht;
    while (dl->npix + need > dl->cpix) {
        dl->cpix = dl->cpix ? dl->cpix * 2 : 1u << 20;
        dl->pixels = (u32 *)realloc(dl->pixels, (size_t)dl->cpix * 4);
    }
    u32 *px = dl->pixels + dl->npix;
    for (int y = 0; y < ht; y++)
        for (int x = 0; x < w; x++) {
            u16 c = be16(n->rdram + ((img + (u32)(y * w + x) * 2) & RMASK));
            u32 r = (c >> 11) & 31, g = (c >> 6) & 31, b = (c >> 1) & 31, a = (c & 1) ? 255 : 0;
            r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
            px[y * w + x] = (a << 24) | (b << 16) | (g << 8) | r;
        }
    hle_op *to = op_new(h, HOP_TEX);
    to->id = h->next_id++; to->w = (u16)w; to->h = (u16)ht; to->first = dl->npix;
    dl->npix += need;
    h->tc_bytes += (u64)need * 4;
    return to->id;
}

static void whole_image(hle *h, hle_tile_ref *t, u32 tex, u32 img, int w, int ht) {
    (void)h;
    memset(t, 0, sizeof *t);
    t->tex = tex; t->w = (u16)w; t->h = (u16)ht; t->smax = (s16)(w - 1); t->tmax = (s16)(ht - 1);
    t->clamp_s = t->clamp_t = 1; t->scale_s = t->scale_t = 1.0f;
    t->src = img & RMASK;
}

/* A rectangle copying a strip of a screen image drawn here, which the last LoadTile put in TMEM (OoT's pause screen
 * draws its saved picture back so): drawn from the whole image instead, at the same texels. The native pass reads
 * what the strip held; above native the picture is filtered, which a strip alone can't do without a line at each
 * of its edges. */
static void whole_strip(n64 *n, hle *h, hle_state *s, const rdp_tile *tl) {
    if (h->whole_img != h->strip_img) {
        h->whole_tex = whole_tex(n, h, h->strip_img, h->strip_w, 240);
        h->whole_img = h->strip_img;
    }
    hle_tile_ref *r = &s->tile[0];
    whole_image(h, r, h->whole_tex, h->strip_img, h->strip_w, 240);
    r->sl = (float)tl->sl / 4.0f - (float)h->strip_s;
    r->tl = (float)tl->tl / 4.0f - (float)h->strip_t;
    s->tile[1] = *r;
    s->smooth = 1;
}

static void do_rect(n64 *n, hle *h, const u32 *w, int flip, float shade, u32 dladdr) {
    rdp *d = &n->dp;
    int xl = (w[0] >> 12) & 0xFFF, yl = w[0] & 0xFFF, xh = (w[1] >> 12) & 0xFFF, yh = w[1] & 0xFFF;
    int tile = (w[1] >> 24) & 7;
    int S = (s16)(w[2] >> 16), T = (s16)w[2], DsDx = (s16)(w[3] >> 16), DtDy = (s16)w[3];
    int cy = d->m.cycle;
    int x0 = xh >> 2, y0 = yh >> 2, x1, y1;
    if (cy >= 2) { x1 = (xl >> 2) + 1; y1 = (yl >> 2) + 1; }
    else { x1 = (xl + 3) >> 2; y1 = (yl + 3) >> 2; }
    if (x0 >= x1 || y0 >= y1) return;
    float ds = (float)DsDx / 1024.0f, dt = (float)DtDy / 1024.0f;
    if (cy == 2) { ds /= 4.0f; dt = (float)DtDy / 1024.0f; }
    float s0 = (float)S / 32.0f, t0 = (float)T / 32.0f, wpx = (float)(x1 - x0), hpx = (float)(y1 - y0);
    float sx_x, sx_y, tx_x, tx_y;   /* d(s,t)/d(x,y) */
    if (!flip) { sx_x = ds; sx_y = 0; tx_x = 0; tx_y = dt; }
    else { sx_x = 0; sx_y = ds; tx_x = dt; tx_y = 0; }
    /* the RDP samples at the pixel's corner; a fragment is at its centre */
    /* A 16-bit picture read as 8-bit texels, two to a pixel (how Ocarina of Time turns its last picture brown):
     * the two bytes mean different things, so a pixel drawn larger must not slide from one onto the other */
    const rdp_tile *tl = &d->tiles[tile];
    int pairs = !flip && cy < 2 && DsDx == 2048 && !(S & 63) && tl->fmt == 2 && tl->siz == 1 && d->m.tlut_en && !d->m.bilerp;
    if (!pairs) s0 -= 0.5f * (sx_x + sx_y);
    t0 -= 0.5f * (tx_x + tx_y);
    /* texel-edge bias: the corner correction lands exactly on texel edges, and float rounding
       can then floor to the neighbouring texel (a 1px diagonal shift) */
    s0 += 1.0f / 64; t0 += 1.0f / 64;
    /* COPY mode writes the texel as it is: the combiner and the blender are not in the path, so the
       state is built as a one-cycle texel0 draw and put back after */
    rdp_modes save_m = d->m;
    u8 save_cc[2][2][4][3];
    int is_copy = d->m.cycle == 2;
    if (is_copy) {
        memcpy(save_cc, d->cc_ix, sizeof save_cc);
        for (int r = 0; r < 2; r++) for (int k = 0; k < 4; k++) for (int ch = 0; ch < 3; ch++)
            d->cc_ix[0][r][k][ch] = d->cc_ix[1][r][k][ch] = 35;      /* CV_ZERO */
        for (int ch = 0; ch < 3; ch++) d->cc_ix[0][0][3][ch] = d->cc_ix[1][0][3][ch] = (u8)(4 + ch);   /* CV_T0 */
        d->cc_ix[0][1][3][0] = d->cc_ix[1][1][3][0] = 7;
        d->m.cycle = 0; d->m.stage = 1; d->m.need_t0 = 1; d->m.need_t1 = 0;
        memset(d->m.bm, 0, sizeof d->m.bm);
        d->m.force_blend = 0; d->m.alpha_cvg_sel = 0; d->m.cvg_x_alpha = 0; d->m.aa_en = 0; d->m.image_read = 0;
    }
    ensure_target(n, h);
    u32 st = cur_state(n, h, 1, tile);
    if (x1 - x0 >= 300.f) h->dl.states[st].ui = 0;     /* a full-width rectangle is a backdrop or a fade: let it fill the wide image */
    if (pairs) h->dl.states[st].m.bilerp = 2;
    if (is_copy && !flip && h->strip_img && tl->tmem == h->strip_tmem && tl->line == h->strip_line
        && tl->fmt == 0 && tl->siz == 2 && !tl->mask_s && !tl->mask_t && DsDx == 4096 && DtDy == 1024)
        whole_strip(n, h, &h->dl.states[st], tl);
    if (is_copy) { d->m = save_m; memcpy(d->cc_ix, save_cc, sizeof save_cc); }
    hle_op *o;
    hle_vtx *v = vtx_new(h, 6, &o, st, dladdr);
    float px[4] = { (float)x0, (float)x1, (float)x0, (float)x1 };
    float py[4] = { (float)y0, (float)y0, (float)y1, (float)y1 };
    hle_vtx q[4];
    for (int i = 0; i < 4; i++) {
        float fx = i & 1 ? wpx : 0, fy = i & 2 ? hpx : 0;
        q[i].x = q[i].px = px[i]; q[i].y = q[i].py = py[i]; q[i].z = q[i].pz = 0; q[i].w = q[i].pw = 1;
        q[i].r = q[i].g = q[i].b = q[i].a = shade;
        q[i].s = s0 + fx * sx_x + fy * sx_y;
        q[i].t = t0 + fx * tx_x + fy * tx_y;
    }
    v[0] = q[0]; v[1] = q[1]; v[2] = q[2]; v[3] = q[1]; v[4] = q[3]; v[5] = q[2];
    h->st.rects++;
}


/* S2DEX backgrounds: the room's pre-rendered picture. The microcode would load strips of the image into TMEM and
 * draw a rectangle for each; here the picture is decoded whole and drawn as one quad. RGBA16 only (that is what
 * the game's decoder writes). */
static void before_load(n64 *n, hle *h, u32 addr, u32 len);

static void do_bg(n64 *n, hle *h, u32 w1, int copy, u32 dladdr) {
    rdp *d = &n->dp;
    hle_dl *dl = &h->dl;
    const u8 *p = n->rdram + (segaddr(h, w1) & RMASK);
    /* the structure as the game builds it: each pair of halfwords is stored X first, then the size */
    float imageX = (float)(s16)be16(p) / 32.0f, imageY = (float)(s16)be16(p + 8) / 32.0f;
    int imageW = be16(p + 2) >> 2, imageH = be16(p + 10) >> 2;
    float frameX = (float)(s16)be16(p + 4) / 4.0f, frameY = (float)(s16)be16(p + 12) / 4.0f;
    int frameW = be16(p + 6) >> 2, frameH = be16(p + 14) >> 2;
    u32 img = segaddr(h, be32(p + 16));
    int fmt = p[22], siz = p[23];
    float scaleW = 1.0f, scaleH = 1.0f;
    if (scaleW <= 0) scaleW = 1;
    if (scaleH <= 0) scaleH = 1;
    if (siz != 2 || fmt != 0 || imageW <= 0 || imageH <= 0 || imageW > 1024 || imageH > 1024 || frameW <= 0 || frameH <= 0) return;
    before_load(n, h, img, (u32)imageW * (u32)imageH * 2);     /* the image may be one drawn on the GPU */
    ensure_target(n, h);
    /* In 16:9 a painted room stays 4:3, in the middle with black beside it: its things are placed by
     * the 3D view, which shows more at the sides at the same height, so a picture stretched to fill
     * the width would no longer be under them. Not a picture of the screen itself (the pause screen's). */
    int room = h->ws && d->ci_w >= 300 && imageW >= 300;
    for (int i = 0; i < 8; i++) if (h->drawn[i] == (img & RMASK)) room = 0;
    int save = d->m.cycle;
    if (room) {
        h->box = d->ci_addr;
        u32 bl = cur_state(n, h, 1, 0);
        hle_state *b = &dl->states[bl];
        b->ui = 0;
        memset(b->cc_ix, 35, sizeof b->cc_ix);          /* CV_ZERO */
        memset(b->m.bm, 0, sizeof b->m.bm);
        b->m.cycle = 0; b->m.stage = 1; b->m.need_t0 = b->m.need_t1 = 0;
        b->m.alpha_cmp = b->m.force_blend = b->m.alpha_cvg_sel = b->m.cvg_x_alpha = 0;
        b->m.aa_en = b->m.image_read = 0;
        hle_op *bo;
        hle_vtx *bv = vtx_new(h, 6, &bo, bl, dladdr);
        static const u8 corner[6] = { 0, 1, 2, 1, 3, 2 };
        for (int i = 0; i < 6; i++) {
            memset(&bv[i], 0, sizeof bv[i]);
            bv[i].x = bv[i].px = corner[i] & 1 ? (float)d->ci_w : 0;
            bv[i].y = bv[i].py = corner[i] & 2 ? 240.0f : 0;
            bv[i].w = bv[i].pw = bv[i].a = 1;
        }
    }
    if (copy) d->m.cycle = 2;
    u32 st = cur_state(n, h, 1, 0);
    d->m.cycle = save;
    hle_state *sp = &dl->states[st];
    sp->ui = (u8)room;                                  /* any other background fills the whole image */
    sp->smooth = 1;
    whole_image(h, &sp->tile[0], whole_tex(n, h, img, imageW, imageH), img, imageW, imageH);
    sp->tile[1] = sp->tile[0];
    hle_op *o;
    hle_vtx *v = vtx_new(h, 6, &o, st, dladdr);
    float x0 = frameX, y0 = frameY, x1 = frameX + (float)frameW, y1 = frameY + (float)frameH;
    float px4[4] = { x0, x1, x0, x1 }, py4[4] = { y0, y0, y1, y1 };
    hle_vtx q[4];
    for (int i = 0; i < 4; i++) {
        q[i].x = q[i].px = px4[i]; q[i].y = q[i].py = py4[i]; q[i].z = q[i].pz = 0; q[i].w = q[i].pw = 1;
        q[i].r = q[i].g = q[i].b = q[i].a = 1;
        q[i].s = imageX + (px4[i] - x0) / scaleW;
        q[i].t = imageY + (py4[i] - y0) / scaleH;
    }
    v[0] = q[0]; v[1] = q[1]; v[2] = q[2]; v[3] = q[1]; v[4] = q[3]; v[5] = q[2];
    h->st.rects++;
}

static void do_fill_rect(n64 *n, hle *h, const u32 *w, u32 dladdr) {
    rdp *d = &n->dp;
    int xl = (w[0] >> 12) & 0xFFF, yl = w[0] & 0xFFF, xh = (w[1] >> 12) & 0xFFF, yh = w[1] & 0xFFF;
    if (d->m.cycle != 3) {   /* a plain rectangle through the combiner */
        u32 ww[4] = { w[0], w[1], 0, 0 };
        /* OoT's and MM's fades stop one pixel short of the right edge (and the bottom), which a TV
           hid past its borders and a window shows as a lit line: take them to the edge */
        if (xh == 0 && d->ci_w >= 300 && xl == (d->ci_w - 1) * 4) {
            xl += 4;
            if (yh == 0 && yl == 239 * 4) yl += 4;
            ww[0] = (w[0] & 0xFF000000u) | ((u32)xl << 12) | (u32)yl;
        }
        d->tiles[7].mask_s = d->tiles[7].mask_t = 0;
        int save = h->tex_on;
        h->tex_on = 0;
        do_rect(n, h, ww, 0, 0.0f, dladdr);
        h->tex_on = save;
        return;
    }
    /* in fill mode the far edges are part of the rectangle */
    int x0 = xh >> 2, y0 = yh >> 2, x1 = (xl >> 2) + 1, y1 = (yl >> 2) + 1;
    int sx0 = d->sc_xh >> 2, sx1 = (d->sc_xl + 3) >> 2, sy0 = d->sc_yh >> 2, sy1 = (d->sc_yl + 3) >> 2;
    if (x0 < sx0) x0 = sx0;
    if (y0 < sy0) y0 = sy0;
    if (x1 > sx1) x1 = sx1;
    if (y1 > sy1) y1 = sy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 >= x1 || y0 >= y1) return;
    ensure_target(n, h);
    hle_op *o;
    if (d->ci_addr == d->z_addr) {
        o = op_new(h, HOP_CLEARZ);
    } else {
        o = op_new(h, HOP_FILL);
        if (d->ci_siz == 3) {
            for (int i = 0; i < 4; i++) o->color[i] = (float)((d->fill >> (24 - 8 * i)) & 255) / 255.0f;
        } else {
            u32 c = d->fill >> 16;
            o->color[0] = (float)((c >> 11) & 31) / 31.0f; o->color[1] = (float)((c >> 6) & 31) / 31.0f;
            o->color[2] = (float)((c >> 1) & 31) / 31.0f; o->color[3] = (float)(c & 1);
        }
    }
    o->x0 = (s16)x0; o->y0 = (s16)y0; o->x1 = (s16)x1; o->y1 = (s16)y1; o->dl = dladdr;
    h->st.rects++;
}

/* ───────────────────────── loads that read a rendered image ───────────────────────── */

/* a load from RDRAM that may read what the GPU drew: draw what is queued, write it back */
static void before_load(n64 *n, hle *h, u32 addr, u32 len) {
    for (int i = 0; i < h->nranges; i++) {
        if (addr < h->ranges[i][1] && addr + len > h->ranges[i][0]) {
            dl_flush(n, h);
            if (h->have_be) h->be.sync(h->be.ctx, n->rdram, addr, len);
            h->st.sync_reads++;
            return;
        }
    }
}

/* ───────────────────────── the display list ───────────────────────── */

static void other_mode(n64 *n, hle *h, int high, u32 w0, u32 w1) {
    rdp *d = &n->dp;
    int len = (int)(w0 & 0xFF) + 1, sft = 32 - (int)((w0 >> 8) & 0xFF) - len;
    if (sft < 0) return;
    u32 mask = (len >= 32 ? 0xFFFFFFFFu : ((1u << len) - 1)) << sft;
    u32 om0 = d->om0, om1 = d->om1;
    if (high) om0 = (om0 & ~mask) | (w1 & mask);
    else om1 = (om1 & ~mask) | (w1 & mask);
    u32 w[2] = { 0xEF000000u | (om0 & 0xFFFFFF), om1 };
    w[0] = (w[0] & 0x00FFFFFFu) | (0x2Fu << 24);   /* RDP command 0x2F */
    rdp_hle_cmd(n, w);
    mark_tex(h);
}

static void run_dl(n64 *n, hle *h, u32 start) {
    rdp *d = &n->dp;
    u32 stack[MAXDL]; int sp = 0;
    u32 pc = segaddr(h, start);
    u64 guard = 0;
    for (;;) {
        if (++guard > 4000000) break;
        u32 w0 = be32(n->rdram + (pc & RMASK)), w1 = be32(n->rdram + ((pc + 4) & RMASK));
        u32 cur = pc;
        pc += 8;
        int op = w0 >> 24;
        h->st.cmds++;
        h->est_cmds++;
        if (h->s2dex && op != 0xDD) {
            if (op == 0x09 || op == 0x0A) { do_bg(n, h, w1, op == 0x0A, cur); continue; }
            if (op < 0x20 || (op >= 0xD7 && op <= 0xDC)) continue;   /* S2DEX's own commands, not ours */
        }
        switch (op) {
        case 0xDD: {   /* LOAD_UCODE */
            u64 hv = fnv64(n->rdram + (w1 & RMASK & ~7u), 0x1000);
            h->s2dex = h->main_hash && hv != h->main_hash;
            break;
        }
        case 0x00: break;
        case 0x01: do_vtx(n, h, w0, w1); break;
        case 0x02: {   /* MODIFYVTX */
            int idx = (int)((w0 >> 1) & 0x7FFF), where = (w0 >> 16) & 0xFF;
            if (idx >= 0 && idx < MAXV) {
                hle_vtx *v = &h->v[idx];
                if (where == 0x10) { v->r = (w1 >> 24) / 255.f; v->g = ((w1 >> 16) & 255) / 255.f;
                                     v->b = ((w1 >> 8) & 255) / 255.f; v->a = (w1 & 255) / 255.f; }
                else if (where == 0x14) { v->s = (float)(s16)(w1 >> 16) * ((float)h->tex_s / 65536.f) / 32.f;
                                          v->t = (float)(s16)w1 * ((float)h->tex_t / 65536.f) / 32.f; }
            }
            break;
        }
        case 0x03: break;   /* CULLDL: draw everything */
        case 0x04: {        /* BRANCH_Z */
            int idx = (int)((w0 >> 1) & 0x7FF) / 5;
            if (idx < 0 || idx >= MAXV) idx = 0;
            if (h->vzs[idx] < (float)(s32)w1 && h->half1) pc = segaddr(h, h->half1);
            break;
        }
        case 0x05: do_tri(n, h, ((w0 >> 16) & 0xFF) / 2, ((w0 >> 8) & 0xFF) / 2, (w0 & 0xFF) / 2, cur); break;
        case 0x06: case 0x07:
            do_tri(n, h, ((w0 >> 16) & 0xFF) / 2, ((w0 >> 8) & 0xFF) / 2, (w0 & 0xFF) / 2, cur);
            do_tri(n, h, ((w1 >> 16) & 0xFF) / 2, ((w1 >> 8) & 0xFF) / 2, (w1 & 0xFF) / 2, cur);
            break;
        case 0x09: case 0x0A: break;   /* LINE3D; 0x0A is unused */
        case 0xD3: case 0xD4: case 0xD5: case 0xD6: break;
        case 0xD7:
            h->tex_on = (w0 >> 1) & 0x7F ? 1 : 0;
            h->tex_tile = (w0 >> 8) & 7; h->tex_level = (w0 >> 11) & 7;
            h->tex_s = (u16)(w1 >> 16); h->tex_t = (u16)w1;
            mark_tex(h);
            break;
        case 0xD8: {
            int cnt = (int)(w1 >> 6);
            h->mvn -= cnt; if (h->mvn < 0) h->mvn = 0;
            mvp_update(h);
            break;
        }
        case 0xD9:
            h->geom = (h->geom & (w0 & 0xFFFFFF)) | w1;
            mark_dirty(h);
            break;
        case 0xDA: {
            u32 a = segaddr(h, w1);
            const u8 *p = n->rdram + (a & RMASK);
            float m[16];
            for (int i = 0; i < 16; i++)
                m[i] = (float)(s16)be16(p + i * 2) + (float)be16(p + 32 + i * 2) / 65536.0f;
            int param = w0 & 0xFF;
            if (param & 4) {
                if (param & 2) memcpy(h->proj, m, sizeof m);
                else mat_mul(h->proj, m, h->proj);
            } else {
                if (!(param & 1) && h->mvn + 1 < MAXMV) { memcpy(h->mv[h->mvn + 1], h->mv[h->mvn], 64); h->mvn++; }
                if (param & 2) memcpy(h->mv[h->mvn], m, sizeof m);
                else mat_mul(h->mv[h->mvn], m, h->mv[h->mvn]);
            }
            mvp_update(h);
            break;
        }
        case 0xDB: {
            int idx = (w0 >> 16) & 0xFF, off = w0 & 0xFFFF;
            switch (idx) {
            case 0x02: h->numlights = (int)(w1 / 24); if (h->numlights > 7) h->numlights = 7; break;
            case 0x06: h->seg[(off / 4) & 15] = w1 & RMASK; break;
            case 0x08: h->fog_fm = (s16)(w1 >> 16); h->fog_fo = (s16)w1; break;
            case 0x04: if (off == 0x04) h->clip_ratio = (s16)w1 > 0 ? (s16)w1 : 0; break;
            default: break;
            }
            mark_dirty(h);
            break;
        }
        case 0xDC: {
            int idx = w0 & 0xFF, off = (int)((w0 >> 8) & 0xFF) * 8, len = (int)((w0 >> 19) & 0x1F) * 8 + 8;
            const u8 *p = n->rdram + (segaddr(h, w1) & RMASK);
            if (idx == 0x08) {
                for (int i = 0; i < 4; i++) { h->vps[i] = (s16)be16(p + i * 2); h->vpt[i] = (s16)be16(p + 8 + i * 2); }
                mark_dirty(h);
            } else if (idx == 0x0A) {
                for (int o = 0; o + 16 <= len; o += 24) {
                    int slot = (off + o) / 24;
                    if (slot < 16) memcpy(h->lights[slot], p + o, 16);
                }
                if (len == 16 || len == 8) { int slot = off / 24; if (slot < 16) memcpy(h->lights[slot], p, len < 16 ? len : 16); }
            }
            break;
        }
        case 0xDE: {
            u32 tgt = w1;
            if (!((w0 >> 16) & 1)) { if (sp < MAXDL) stack[sp++] = pc; }
            pc = segaddr(h, tgt);
            break;
        }
        case 0xDF:
            if (sp == 0) goto done;
            pc = stack[--sp];
            break;
        case 0xE1: h->half1 = w1; break;
        case 0xF1: h->half2 = w1; break;
        case 0xE0: case 0xE6: case 0xE7: case 0xE8: case 0xE9: break;
        case 0xE2: other_mode(n, h, 0, w0, w1); break;
        case 0xE3: other_mode(n, h, 1, w0, w1); break;
        case 0xE4: case 0xE5: {
            /* the two words that follow are RDPHALF_1 and RDPHALF_2 */
            u32 h1 = be32(n->rdram + ((pc + 4) & RMASK)), h2 = be32(n->rdram + ((pc + 12) & RMASK));
            pc += 16;
            u32 r[4] = { w0, w1, h1, h2 };
            do_rect(n, h, r, op == 0xE5, 1.0f, cur);
            break;
        }
        case 0xF6: do_fill_rect(n, h, (u32[2]){ w0, w1 }, cur); break;
        case 0xF0: case 0xF3: case 0xF4: {
            u32 cmd[2] = { 0, w1 }, len;
            cmd[0] = (w0 & 0x00FFFFFFu) | ((u32)(op & 0x3F) << 24);
            if (op == 0xF3) {
                u32 sh = (w1 >> 12) & 0xFFF;
                len = (sh + 1) * 4 + 8;
            } else if (op == 0xF4) {
                u32 rows = (((w1 >> 0) & 0xFFF) - ((w0 >> 0) & 0xFFF)) / 4 + 1;
                len = (rows & 0x3FF) * d->ti_w * 4 + 64;
            } else len = 0x800;
            before_load(n, h, d->ti_addr, len);
            rdp_hle_cmd(n, cmd);
            mark_tex(h);
            h->strip_img = 0;
            if (op == 0xF4 && d->ti_fmt == 0 && d->ti_siz == 2 && d->ti_w >= 300 && d->ti_w <= 400)   /* 320 wide: 240 high */ {
                const rdp_tile *lt = &d->tiles[(w1 >> 24) & 7];
                for (int i = 0; i < 8; i++)
                    if (h->drawn[i] && (h->drawn[i] & RMASK) == (d->ti_addr & RMASK)) {
                        h->strip_img = d->ti_addr & RMASK; h->strip_w = d->ti_w;
                        h->strip_tmem = lt->tmem; h->strip_line = lt->line;
                        h->strip_s = (int)((w0 >> 12) & 0xFFF) >> 2; h->strip_t = (int)(w0 & 0xFFF) >> 2;
                    }
            }
            break;
        }
        case 0xFF: case 0xFE: case 0xFD: case 0xFC: case 0xFB: case 0xFA: case 0xF9: case 0xF8:
        case 0xF7: case 0xF5: case 0xF2: case 0xEF: case 0xED: case 0xEE: case 0xEC: case 0xEB: case 0xEA: {
            u32 cmd[2] = { (w0 & 0x00FFFFFFu) | ((u32)(op & 0x3F) << 24), w1 };
            if (op == 0xFD || op == 0xFE || op == 0xFF) cmd[1] = segaddr(h, w1);
            if (op == 0xEF) { d->om0 = cmd[0]; }
            rdp_hle_cmd(n, cmd);
            if (op == 0xFF || op == 0xFE) h->target_dirty = 1;
            if (op == 0xF5 || op == 0xF2 || op == 0xEF || op == 0xFC) mark_tex(h); else mark_dirty(h);
            break;
        }
        default:
            h->st.unknown_cmds++;
            break;
        }
    }
done:
    return;
}

/* ───────────────────────── the SP side ───────────────────────── */

#define ST_HALT 0x1u
#define ST_BROKE 0x2u
#define ST_INTBREAK 0x40u
#define ST_SIG0 0x80u
#define ST_SIG1 0x100u
#define ST_SIG2 0x200u

static u64 ucode_hashes[8];
static int ucode_nhashes = 0;


/* the microcodes this front end knows, by the hash of their 4 KB of text */
static int ucode_known(n64 *n, u32 addr) {
    u64 hv = fnv64(n->rdram + (addr & RMASK & ~7u), 0x1000);
    /* F3DZEX2 builds checked against the software RDP: GameCube Ocarina of Time and Master Quest,
       N64 Ocarina of Time 1.0 (and randomizer seeds made from it), N64 Majora's Mask (USA) */
    static const u64 known[] = { 0x25b57dd6a30111d1ull, 0x53b27814790b1a3bull, 0xf7ec201e8049d5cfull };
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) if (known[i] && known[i] == hv) return 1;
    for (int i = 0; i < ucode_nhashes; i++) if (ucode_hashes[i] == hv) return getenv("SPARK_HLE_ANY") != NULL;
    if (ucode_nhashes < 8) ucode_hashes[ucode_nhashes++] = hv;
    if (getenv("SPARK_HLE_HASH")) fprintf(stderr, "hle: ucode %08x hash %016llx\n", addr, (unsigned long long)hv);
    return getenv("SPARK_HLE_ANY") != NULL;
}

int hle_start_task(n64 *n) {
    hle *h = n->hle;
    int draws = n->hle_on && h && h->have_be;
    if (!draws && !n->draw_skip && !n->gfx.skipped) return 0;
    const u8 *dm = n->sp.dmem;
    u32 type = be32(dm + 0xFC0), flags = be32(dm + 0xFC4), ucode = be32(dm + 0xFD0), data = be32(dm + 0xFF0);
    if (getenv("SPARK_HLE_TRACE")) fprintf(stderr, "hle: start type %u flags %u data %08x cyc %llu\n", type, flags, data, (unsigned long long)n->cycles);
    if (type == 2 && n->draw_skip) {        /* sound nobody will hear: over in about the usual time */
        n->gfx.busy = n->gfx.sound = 1;
        n64_schedule(n, EV_GFX, 150000);
        return 1;
    }
    if (type != 1) return 0;
    int resuming = (flags & 1) && n->gfx.rendered && n->gfx.task == data;
    /* a resumed task has its ucode pointer cleared by the OS: it was checked at the start */
    if (!resuming && !ucode_known(n, ucode)) { if (getenv("SPARK_HLE_TRACE")) fprintf(stderr, "hle: ucode %08x unknown\n", ucode); return 0; }
    if (!resuming && !draws && !n->draw_skip) { n->gfx.skipped = 0; return 0; }
    if (!resuming) n->gfx.skipped = n->draw_skip != 0;
    if (!resuming && n->gfx.skipped) {
        n->gfx.rendered = 1;
        n->gfx.task = data;
        n->gfx.remain = 400000;         /* about what a room takes */
    } else if (!resuming) {
        h->main_hash = fnv64(n->rdram + (ucode & RMASK & ~7u), 0x1000);
        h->s2dex = 0;
        h->nranges = 0;
        h->est_cmds = h->est_tris = 0;
        h->tex_dirty = h->state_dirty = 1;
        h->box = 0;
        h->strip_img = h->whole_img = 0;
        h->target_dirty = 1; h->have_state = 0;
        h->cur_target[0] = h->cur_target[1] = 0xFFFFFFFFu;
        if (h->mvn < 0 || h->mvn >= MAXMV) h->mvn = 0;
        mvp_update(h);
        h->dl.rdram = n->rdram;
        if (h->interp) {          /* this task's loads start afresh; the last task's are the ones to match */
            h->lc ^= 1;
            h->nld[h->lc] = 0; h->npj[h->lc] = 0;
            memset(h->bucket[h->lc], 0, LB * sizeof(u32));
            h->i_valid = h->i_jump = 0;
            memset(h->i_hist, 0, sizeof h->i_hist);
        }
        run_dl(n, h, data);
        /* a cut, not motion: most of what was in view both times jumped across the screen, or the
           typical step went from small to a large share of the view in one frame (real camera moves
           speed up over a few frames; a cut doesn't). Missing a cut smears two pictures together;
           a false one only shows that frame without the in-between pictures. */
        h->dl.cut = 0;
        if (h->interp && h->i_valid >= 8) {
            u32 c = 0, med = 64;
            for (int k = 0; k < 64; k++) { c += h->i_hist[k]; if (c * 2 >= h->i_valid) { med = k + 1; break; } }
            h->dl.cut = h->i_jump * 10 > h->i_valid * 6 || (med >= 8 && med >= 3 * h->i_med);
            h->i_med = med;
        }
        if (h->dl.cut) h->st.i_cuts++;
        dl_flush(n, h);
        h->st.tasks++;
        n->gfx.rendered = 1;
        n->gfx.task = data;
        /* the time the RSP and RDP would have taken, in CPU cycles */
        n->gfx.remain = 30000 + h->est_cmds * 70 + h->est_tris * 160;
    }
    if (getenv("SPARK_HLE_TRACE")) fprintf(stderr, "hle: remain %llu status %x cmds %llu tris %llu\n", (unsigned long long)n->gfx.remain, n->sp.status, (unsigned long long)h->est_cmds, (unsigned long long)h->est_tris);
    n->gfx.busy = 1;
    n->gfx.yield_pending = 0;
    n->gfx.since = n->cycles;
    if ((n->sp.status & ST_SIG0) && n->gfx.remain > 2000) {
        n->gfx.yield_pending = 1;
        n->gfx.remain -= 2000;
        n64_schedule(n, EV_GFX, 2000);
    } else {
        n64_schedule(n, EV_GFX, n->gfx.remain ? n->gfx.remain : 1);
    }
    return 1;
}

void hle_status_write(n64 *n, u32 value) {
    (void)value;
    if (!n->gfx.busy || n->gfx.yield_pending || n->gfx.sound) return;
    u64 el = n->cycles > n->gfx.since ? n->cycles - n->gfx.since : 0;
    if (el + 2000 >= n->gfx.remain) return;       /* it is nearly done: it just finishes */
    n->gfx.remain -= el + 2000;
    n->gfx.yield_pending = 1;
    n64_schedule(n, EV_GFX, 2000);
}

void hle_complete(n64 *n) {
    hle *h = n->hle;
    if (getenv("SPARK_HLE_TRACE")) fprintf(stderr, "hle: complete %s cyc %llu\n", n->gfx.yield_pending ? "yield" : "done", (unsigned long long)n->cycles);
    if (!n->gfx.busy) return;        /* a state was loaded under it: the task is gone */
    n->gfx.busy = 0;
    if (n->gfx.sound) {
        n->gfx.sound = 0;
        n->sp.status |= ST_HALT | ST_BROKE | ST_SIG2;
        if (n->sp.status & ST_INTBREAK) n64_irq_raise(n, MI_INTR_SP);
        return;
    }
    if (n->gfx.yield_pending) {
        n->gfx.yield_pending = 0;
        n->sp.status |= ST_HALT | ST_BROKE | ST_SIG1 | ST_SIG2;
        if (n->sp.status & ST_INTBREAK) n64_irq_raise(n, MI_INTR_SP);
        return;
    }
    if (h && h->have_be && !n->gfx.skipped) h->be.end_task(h->be.ctx, n->rdram);
    n->gfx.rendered = n->gfx.skipped = 0;
    n->gfx.remain = 0;
    n->sp.status |= ST_HALT | ST_BROKE | ST_SIG2;
    u32 out = be32(n->sp.dmem + 0xFE8) & RMASK;
    n->dp.dpc_start = n->dp.dpc_current = n->dp.dpc_end = out;
    if (n->sp.status & ST_INTBREAK) n64_irq_raise(n, MI_INTR_SP);
    n64_irq_raise(n, MI_INTR_DP);
}
