/* Spark Play 3DS core: PICA200 command lists, registers and vertex processing.
 *
 * A command list is a run of (value, header) word pairs. The header names a register
 * (bits 0-15), which bytes of it to write (bits 16-19), how many more values follow
 * (bits 20-27) and whether those go to the same register or to the next ones (bit 31).
 * Every command starts on an 8-byte boundary (3dbrew, "GPU/Internal Registers").
 *
 * Drawing: the attribute loader reads each vertex from up to 12 buffers, the vertex
 * shader turns it into clip-space outputs, those are sorted by meaning (position,
 * colour, texture coordinates, ...) and grouped into triangles for the rasterizer.
 * With the geometry stage on, the vertex shader's outputs go to the geometry shader
 * instead, which makes the triangles itself. */
#include "pica.h"
#include <stdlib.h>
#include <string.h>

/* Registers that start something or that we name below */
enum {
    R_FINALIZE = 0x010,
    R_FIXEDATTR_INDEX = 0x232, R_FIXEDATTR_DATA = 0x233,
    R_ATTR_BASE = 0x200, R_ATTR_FMT_LO = 0x201, R_ATTR_FMT_HI = 0x202, R_ATTR_BUF = 0x203,
    R_INDEX_CFG = 0x227, R_NUM_VERTS = 0x228, R_VERT_OFFSET = 0x22A,
    R_DRAW_ARRAYS = 0x22E, R_DRAW_ELEMENTS = 0x22F,
    R_CMDBUF_SIZE0 = 0x238, R_CMDBUF_ADDR0 = 0x23A, R_CMDBUF_JUMP0 = 0x23C,
    R_PRIM_CFG = 0x25E, R_PRIM_RESTART = 0x25F,
    R_OUTMAP_TOTAL = 0x04F, R_OUTMAP_O0 = 0x050,
    R_VSH_INPUT_CFG = 0x2B9, R_VSH_PERM_LO = 0x2BB, R_VSH_PERM_HI = 0x2BC,
    R_VSH_OUTMASK = 0x2BD,
    R_GEO_CONFIG = 0x229, R_GSH_MISC0 = 0x252, R_GSH_MISC1 = 0x254, R_GSH_INPUT_CFG = 0x289,
    R_GSH_PERM_LO = 0x28B, R_GSH_PERM_HI = 0x28C, R_GSH_OUTMASK = 0x28D,
    R_LIGHT_LUT_INDEX = 0x1C5, R_LIGHT_LUT_DATA = 0x1C8,
    R_FOG_LUT_INDEX = 0x0E6, R_FOG_LUT_DATA = 0x0E8,
    R_PROC_LUT_INDEX = 0x0AF, R_PROC_LUT_DATA = 0x0B0,
};

/* Shader unit upload registers, relative to the unit's base (VSH 0x2B0, GSH 0x280) */
enum { SH_FLOAT_INDEX = 0x10, SH_FLOAT_DATA = 0x11, SH_CODE_INDEX = 0x1B, SH_CODE_DATA = 0x1C,
       SH_DESC_INDEX = 0x25, SH_DESC_DATA = 0x26 };

float pica_f24(u32 v) {
    v &= 0xFFFFFF;
    if (!(v & 0x7FFFFF)) return v ? -0.0f : 0.0f;
    u32 sign = v >> 23, exp = v >> 16 & 0x7F, man = v & 0xFFFF, bits;
    if (exp == 0x7F) bits = sign << 31 | 0xFFu << 23 | man << 7;
    else bits = sign << 31 | (exp + 64) << 23 | man << 7;
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

static float f32_of(u32 v) {
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* Three words hold four 24-bit floats, w first */
static void unpack_f24x4(const u32 w[3], float out[4]) {
    out[0] = pica_f24(w[2]);
    out[1] = pica_f24(w[2] >> 24 | w[1] << 8);
    out[2] = pica_f24(w[1] >> 16 | w[0] << 16);
    out[3] = pica_f24(w[0] >> 8);
}

void pica_free(n3ds *s) {
    n3ds_pica *p = s->pica;
    if (p) {
        pica_jobs_free(p);
        workers_free(p->workers);
        free(p->batch);
        free(p->vstamp), free(p->vslot), free(p->vorder), free(p->vuniq), free(p->vshaded), free(p->vbad);
    }
    free(p);
    s->pica = NULL;
}

int pica_init(n3ds *s) {
    n3ds_pica *p = s->pica = calloc(1, sizeof *s->pica);
    if (!p) return -1;
    p->vstamp = calloc(0x10000, sizeof *p->vstamp);
    p->vslot = malloc(0x10000 * sizeof *p->vslot);
    p->vorder = malloc(PICA_VCHUNK * sizeof *p->vorder);
    p->vuniq = malloc(PICA_VCHUNK * sizeof *p->vuniq);
    p->vshaded = malloc(PICA_VCHUNK * sizeof *p->vshaded);
    p->vbad = malloc(PICA_VCHUNK);
    if (!p->vstamp || !p->vslot || !p->vorder || !p->vuniq || !p->vshaded || !p->vbad) {
        pica_free(s);
        return -1;
    }
    pica_shader_decode_all(&p->vs);
    pica_shader_decode_all(&p->gs);
    return 0;
}

/* ───────────── shader uploads ───────────── */

static void shader_write(n3ds_pica *p, pica_shader *sh, u32 r, u32 v) {
    if (r == SH_FLOAT_INDEX) {
        sh->fidx = v & 0xFF;
        sh->f32 = v >> 31;
        sh->fn = 0;
    } else if (r >= SH_FLOAT_DATA && r < SH_FLOAT_DATA + 8) {
        sh->fbuf[sh->fn++] = v;
        if (sh->fn == (sh->f32 ? 4 : 3)) {
            float f[4];
            if (sh->f32) f[0] = f32_of(sh->fbuf[3]), f[1] = f32_of(sh->fbuf[2]),
                         f[2] = f32_of(sh->fbuf[1]), f[3] = f32_of(sh->fbuf[0]);
            else unpack_f24x4(sh->fbuf, f);
            if (sh->fidx < 96) memcpy(sh->f[sh->fidx], f, sizeof f);
            sh->fidx++;
            sh->fn = 0;
        }
    } else if (r == SH_CODE_INDEX) {
        sh->cidx = v & 0xFFF;
    } else if (r >= SH_CODE_DATA && r < SH_CODE_DATA + 8) {
        u32 pc = sh->cidx++ & 4095;
        sh->code[pc] = v;
        pica_shader_decode(sh, pc);
    } else if (r == SH_DESC_INDEX) {
        sh->didx = v & 0x7F;
    } else if (r >= SH_DESC_DATA && r < SH_DESC_DATA + 8) {
        u32 i = sh->didx++ & 127;
        sh->desc[i] = v;
        pica_shader_decode_desc(sh, i);
    }
    (void)p;
}

/* ───────────── vertices ───────────── */

/* Sorts the outputs of the last shader stage by meaning */
static void map_outputs(n3ds_pica *p, float o[16][4], u32 mask, pica_vertex *v) {
    memset(v, 0, sizeof *v);
    v->v[PV_COLOR + 3] = 1.0f;
    u32 total = p->regs[R_OUTMAP_TOTAL] & 7;
    u32 k = 0;
    for (u32 r = 0; r < 16 && k < total; r++) {
        if (!(mask >> r & 1)) continue;
        u32 map = p->regs[R_OUTMAP_O0 + k++];
        for (int c = 0; c < 4; c++) {
            u32 sem = map >> (c * 8) & 0x1F;
            if (sem < PV_COUNT) v->v[sem] = o[r][c];
        }
    }
}

static int geo_on(const n3ds_pica *p) {
    return (p->regs[R_GEO_CONFIG] & 3) == 2;
}

/* EMIT: SETEMIT chose the slot; a primitive flag makes a triangle of slots 0-2 */
static void gs_emit(void *user, float out[16][4], int vtx, int prim, int inv) {
    n3ds *s = user;
    n3ds_pica *p = s->pica;
    if (vtx > 2) return;
    map_outputs(p, out, p->regs[R_GSH_OUTMASK], &p->gs_vtx[vtx]);
    if (!prim) return;
    p->triangles++;
    if (inv) pica_triangle(s, &p->gs_vtx[0], &p->gs_vtx[2], &p->gs_vtx[1]);
    else pica_triangle(s, &p->gs_vtx[0], &p->gs_vtx[1], &p->gs_vtx[2]);
}

/* The geometry shader's three ways of taking vertices (GSH_MISC0 bits 0-1, the modes
 * picasso's manual describes for its .gsh directive):
 *
 *  0 point: the vertex shader's outputs (each enabled register, in order) fill the input
 *    buffer; every `stride` of them, permuted into v0-v15, is one run.
 *  1 variable size: each primitive in the index list is preceded by its vertex count N.
 *    The shader starts with N in all of c0; after it come the first M vertices whole
 *    (`stride` registers each, M = GSH_MISC1 + 1) and then only the position of the rest.
 *  2 fixed size: every M vertices (MISC0 bits 8-11, plus 1) are one run, stored whole
 *    from float uniform c[MISC0 bits 16-23] on.
 *
 * In the two uniform modes a vertex's registers are stored in output order. */
static void gs_run_uniforms(n3ds *s) {
    n3ds_pica *p = s->pica;
    float in[16][4] = {{0}};
    pica_run_gs(p, in, gs_emit, s);
}

static void gs_feed(n3ds *s, float out[16][4]) {
    n3ds_pica *p = s->pica;
    const u32 *r = p->regs;
    u32 mode = r[R_GSH_MISC0] & 3, stride = (r[R_GSH_INPUT_CFG] & 0xF) + 1, mask = r[R_VSH_OUTMASK];
    if (mode == 0) {
        u64 perm = (u64)r[R_GSH_PERM_LO] | (u64)r[R_GSH_PERM_HI] << 32;
        for (u32 k = 0; k < 16; k++) {
            if (!(mask >> k & 1)) continue;
            memcpy(p->gs_in[p->gs_n++], out[k], 16);
            if (p->gs_n < stride) continue;
            float in[16][4] = {{0}};
            for (u32 i = 0; i < stride; i++) memcpy(in[perm >> (i * 4) & 0xF], p->gs_in[i], 16);
            p->gs_n = 0;
            pica_run_gs(p, in, gs_emit, s);
        }
        return;
    }
    if (mode == 3) {
        if (!p->gs_warned++) n3ds_log(s, "gpu: geometry shader mode 3");
        return;
    }
    /* the vertex's registers in output order */
    float vtx[16][4];
    u32 n = 0;
    for (u32 k = 0; k < 16 && n < stride; k++)
        if (mask >> k & 1) memcpy(vtx[n++], out[k], 16);
    for (; n < stride; n++) memset(vtx[n], 0, 16);
    if (mode == 2) {
        u32 start = r[R_GSH_MISC0] >> 16 & 0xFF, num = (r[R_GSH_MISC0] >> 8 & 0xF) + 1;
        u32 at = start + p->gs_k * stride;
        for (u32 i = 0; i < stride && at + i < 96; i++) memcpy(p->gs.f[at + i], vtx[i], 16);
        if (++p->gs_k < num) return;
        p->gs_k = 0;
        gs_run_uniforms(s);
        return;
    }
    /* variable size: the count came first (draw_vertices) */
    if (!p->gs_size) return;
    u32 whole = (r[R_GSH_MISC1] & 0xF) + 1;
    if (p->gs_k < whole) {
        u32 at = 1 + p->gs_k * stride;
        for (u32 i = 0; i < stride && at + i < 96; i++) memcpy(p->gs.f[at + i], vtx[i], 16);
    } else {
        u32 at = 1 + whole * stride + (p->gs_k - whole);
        if (at < 96) memcpy(p->gs.f[at], vtx[0], 16);
    }
    if (++p->gs_k < p->gs_size) return;
    p->gs_k = p->gs_size = 0;
    gs_run_uniforms(s);
}

/* Variable-size mode reads a count before each primitive from the index list */
static int gs_variable(const n3ds_pica *p) {
    return geo_on(p) && (p->regs[R_GSH_MISC0] & 3) == 1;
}

static void gs_begin_variable(n3ds_pica *p, u32 count) {
    p->gs_size = count;
    p->gs_k = 0;
    for (int c = 0; c < 4; c++) p->gs.f[0][c] = (float)count;
}

/* Runs the vertex shader on one vertex's attributes and passes the result on */
static void shade(n3ds *s, float attrs[16][4], pica_vertex *v, int *have_v) {
    n3ds_pica *p = s->pica;
    float in[16][4] = {{0}}, out[16][4] = {{0}};
    u32 n = (p->regs[R_VSH_INPUT_CFG] & 0xF) + 1;
    u64 perm = (u64)p->regs[R_VSH_PERM_LO] | (u64)p->regs[R_VSH_PERM_HI] << 32;
    for (u32 i = 0; i < n; i++) memcpy(in[perm >> (i * 4) & 0xF], attrs[i], 16);
    pica_run_vs(p, in, out);
    if (geo_on(p)) {
        *have_v = 0;
        gs_feed(s, out);
        return;
    }
    map_outputs(p, out, p->regs[R_VSH_OUTMASK], v);
    *have_v = 1;
    pica_vertex_out(s, v);
}

static void process(n3ds *s, float attrs[16][4]) {
    pica_vertex v;
    int have;
    shade(s, attrs, &v, &have);
}

/* Primitive assembly: triangle lists, strips and fans */
void pica_vertex_out(n3ds *s, const pica_vertex *v) {
    n3ds_pica *p = s->pica;
    u32 mode = p->regs[R_PRIM_CFG] >> 8 & 3;
    if (p->nstrip < 2) {
        p->strip[p->nstrip++] = *v;
        return;
    }
    p->triangles++;
    switch (mode) {
    case 1: /* strip: every other triangle turns the other way */
        if (p->strip_odd) pica_triangle(s, &p->strip[1], &p->strip[0], v);
        else pica_triangle(s, &p->strip[0], &p->strip[1], v);
        p->strip_odd ^= 1;
        p->strip[0] = p->strip[1];
        p->strip[1] = *v;
        return;
    case 2: /* fan */
        pica_triangle(s, &p->strip[0], &p->strip[1], v);
        p->strip[1] = *v;
        return;
    default: /* list */
        pica_triangle(s, &p->strip[0], &p->strip[1], v);
        p->nstrip = 0;
        return;
    }
}

static void reset_primitive(n3ds_pica *p) {
    p->nstrip = 0;
    p->strip_odd = 0;
    p->gs_n = 0;
    p->gs_k = p->gs_size = 0;
}

static const u32 type_size[4] = {1, 1, 2, 4};

static float read_component(const u8 *q, u32 type) {
    switch (type) {
    case 0: return (float)(s8)q[0];
    case 1: return (float)q[0];
    case 2: { s16 v; memcpy(&v, q, 2); return (float)v; }
    }
    float f;
    memcpy(&f, q, 4);
    return f;
}

/* Reads vertex `idx` from the attribute buffers into attrs */
static int load_vertex(n3ds *s, u32 idx, float attrs[16][4]) {
    n3ds_pica *p = s->pica;
    const u32 *r = p->regs;
    u32 base = r[R_ATTR_BASE] << 3;
    u64 fmt = (u64)r[R_ATTR_FMT_LO] | (u64)(r[R_ATTR_FMT_HI] & 0xFFFF) << 32;
    u32 fixed = r[R_ATTR_FMT_HI] >> 16 & 0xFFF, total = (r[R_ATTR_FMT_HI] >> 28) + 1;
    for (u32 a = 0; a < total; a++) {
        if (fixed >> a & 1) memcpy(attrs[a], p->fixed[a], 16);
        else attrs[a][0] = attrs[a][1] = attrs[a][2] = 0, attrs[a][3] = 1;
    }
    for (int b = 0; b < 12; b++) {
        u32 off = r[R_ATTR_BUF + b * 3] & 0x0FFFFFFF;
        u32 c1 = r[R_ATTR_BUF + b * 3 + 1], c2 = r[R_ATTR_BUF + b * 3 + 2];
        u32 ncomp = c2 >> 28, stride = c2 >> 16 & 0xFF;
        if (!ncomp) continue;
        u32 addr = base + off + idx * stride, pos = 0;
        u64 comps = (u64)c1 | (u64)(c2 & 0xFFFF) << 32;
        for (u32 k = 0; k < ncomp; k++) {
            u32 a = comps >> (k * 4) & 0xF;
            if (a >= 12) { pos += (a - 11) * 4; continue; }
            u32 f = fmt >> (a * 4) & 0xF, type = f & 3, cnt = (f >> 2) + 1, sz = type_size[type];
            pos = (pos + sz - 1) & ~(sz - 1);
            const u8 *q = mem_phys(s, addr + pos, sz * cnt);
            if (!q) return -1;
            if (a < total && !(fixed >> a & 1))
                for (u32 c = 0; c < cnt; c++) attrs[a][c] = read_component(q + c * sz, type);
            pos += sz * cnt;
        }
    }
    return 0;
}

/* Variable-size geometry primitives read their counts from the index list as they go,
 * so those draws run one vertex after another */
static void draw_variable(n3ds *s, const u8 *ib, int wide, u32 count) {
    n3ds_pica *p = s->pica;
    for (u32 i = 0; i < count; i++) {
        u32 idx = wide ? (u32)ib[i * 2] | (u32)ib[i * 2 + 1] << 8 : ib[i];
        if (!p->gs_size) {
            if (idx) gs_begin_variable(p, idx);
            continue;
        }
        float attrs[16][4];
        if (load_vertex(s, idx, attrs)) {
            n3ds_log(s, "gpu: vertex %u outside memory", idx);
            return;
        }
        process(s, attrs);
    }
}

typedef struct {
    n3ds *s;
    u32 n;
    int geo;
} shade_job;

/* Loads and shades slots [n * part / parts, n * (part + 1) / parts) */
static void shade_part(void *ctx, int part, int parts) {
    const shade_job *j = ctx;
    n3ds_pica *p = j->s->pica;
    const u32 *r = p->regs;
    u32 lo = (u32)((u64)j->n * (u32)part / (u32)parts), hi = (u32)((u64)j->n * (u32)(part + 1) / (u32)parts);
    if (lo >= hi) return;
    u32 inputs = (r[R_VSH_INPUT_CFG] & 0xF) + 1, mask = r[R_VSH_OUTMASK];
    u64 perm = (u64)r[R_VSH_PERM_LO] | (u64)r[R_VSH_PERM_HI] << 32;
    pica_shstate st;
    pica_vs_setup(p, &st);
    for (u32 k = lo; k < hi; k++) {
        float attrs[16][4];
        p->vbad[k] = load_vertex(j->s, p->vuniq[k], attrs) != 0;
        if (p->vbad[k]) continue;
        memset(st.reg, 0, 16 * sizeof st.reg[0]);
        for (u32 i = 0; i < inputs; i++) memcpy(&st.reg[perm >> (i * 4) & 0xF], attrs[i], 16);
        pica_vs_exec(p, &st);
        float (*out)[4] = (float (*)[4])&st.reg[PSH_OUT];
        if (j->geo) memcpy(p->vshaded[k].out, out, sizeof p->vshaded[k].out);
        else map_outputs(p, out, mask, &p->vshaded[k].v);
    }
}

/* Below this many different vertices in a chunk, waking the helpers costs more than it saves */
#define THREAD_MIN_VERTS 128

/* Every vertex is shaded once per chunk, however often the index list repeats it (the
 * shader only sees the vertex's attributes, so a repeat gives the same result), all of
 * them before primitive assembly, which then takes them in the list's order */
static void draw_vertices(n3ds *s, int indexed) {
    n3ds_pica *p = s->pica;
    const u32 *r = p->regs;
    u32 count = r[R_NUM_VERTS], first = r[R_VERT_OFFSET];
    u32 icfg = r[R_INDEX_CFG];
    const u8 *ib = NULL;
    int wide = icfg >> 31;
    if (indexed) {
        ib = mem_phys_ro(s, (r[R_ATTR_BASE] << 3) + (icfg & 0x0FFFFFFF), count << wide);
        if (!ib) {
            n3ds_log(s, "gpu: index buffer outside memory");
            return;
        }
    }
    p->draws++;
    if (indexed && gs_variable(p)) {
        draw_variable(s, ib, wide, count);
        return;
    }
    shade_job job = {s, 0, geo_on(p)};
    for (u32 base = 0; base < count; base += PICA_VCHUNK) {
        u32 n = count - base < PICA_VCHUNK ? count - base : PICA_VCHUNK, nu = 0;
        if (!++p->vgen) {
            memset(p->vstamp, 0, 0x10000 * sizeof *p->vstamp);
            p->vgen = 1;
        }
        for (u32 i = 0; i < n; i++) {
            if (!indexed) {
                p->vuniq[nu] = first + base + i;
                p->vorder[i] = nu++;
                continue;
            }
            u32 k = base + i, idx = wide ? (u32)ib[k * 2] | (u32)ib[k * 2 + 1] << 8 : ib[k];
            if (p->vstamp[idx] != p->vgen) {
                p->vstamp[idx] = p->vgen;
                p->vslot[idx] = (u16)nu;
                p->vuniq[nu++] = idx;
            }
            p->vorder[i] = p->vslot[idx];
        }
        job.n = nu;
        n3ds_workers *w = nu >= THREAD_MIN_VERTS ? pica_workers(p) : NULL;
        if (w) workers_run(w, shade_part, &job);
        else shade_part(&job, 0, 1);
        for (u32 i = 0; i < n; i++) {
            u32 k = p->vorder[i];
            if (p->vbad[k]) {
                n3ds_log(s, "gpu: vertex %u outside memory", p->vuniq[k]);
                return;
            }
            if (job.geo) gs_feed(s, p->vshaded[k].out);
            else pica_vertex_out(s, &p->vshaded[k].v);
        }
    }
}

/* The registers can't change during a draw call, so its triangles are collected and
 * rasterized together at the end, split across threads */
static void draw(n3ds *s, int indexed) {
    n3ds_pica *p = s->pica;
    const u32 *r = p->regs;
    if (s->trace)   /* the target, then the output merger's mode, blend, logic op, alpha
                     * test, stencil and colour/depth mask registers */
        n3ds_log(s, "gpu draw%s %u at %08x %ux%u: om %08x %08x %08x %08x %08x %08x %08x",
                 indexed ? " indexed" : "", r[R_NUM_VERTS], r[0x11D] << 3, r[0x11E] & 0x7FF,
                 (r[0x11E] >> 12 & 0x3FF) + 1, r[0x100], r[0x101], r[0x102], r[0x103], r[0x104],
                 r[0x105], r[0x107]);
    p->batching = 1;
    draw_vertices(s, indexed);
    p->batching = 0;
    reset_primitive(p);
    pica_flush(s);
}

/* FIXEDATTRIB_DATA: a default attribute value, or with index 15 the next attribute of an
 * immediate-mode vertex */
static void fixed_attr_word(n3ds *s, u32 v) {
    n3ds_pica *p = s->pica;
    p->attr_buf[p->attr_n++] = v;
    if (p->attr_n < 3) return;
    p->attr_n = 0;
    u32 idx = p->regs[R_FIXEDATTR_INDEX] & 0xF;
    float f[4];
    unpack_f24x4(p->attr_buf, f);
    if (idx != 15) {
        memcpy(p->fixed[idx], f, sizeof f);
        return;
    }
    memcpy(p->imm[p->imm_attr++], f, sizeof f);
    if (p->imm_attr >= (int)(p->regs[R_VSH_INPUT_CFG] & 0xF) + 1) {
        p->imm_attr = 0;
        process(s, p->imm);
    }
}

static void lut_write(u32 *lut, u32 size, u32 *index_reg, u32 v) {
    u32 i = *index_reg & 0xFF;
    lut[i % size] = v;
    *index_reg = (*index_reg & ~0xFFu) | ((i + 1) & 0xFF);
}

/* ───────────── command lists ───────────── */

static int write_reg(n3ds *s, u32 id, u32 v, u32 bytes, u32 *jump) {
    n3ds_pica *p = s->pica;
    if (id >= PICA_REGS) return 0;
    u32 m = (bytes & 1 ? 0xFFu : 0) | (bytes & 2 ? 0xFF00u : 0) | (bytes & 4 ? 0xFF0000u : 0) |
            (bytes & 8 ? 0xFF000000u : 0);
    v = (p->regs[id] & ~m) | (v & m);
    /* immediate-mode triangles wait in the batch until something other than more vertex
     * data comes, which may change how they draw */
    if (p->nbatch && !p->batching && (id < R_FIXEDATTR_DATA || id > R_FIXEDATTR_DATA + 2)) pica_flush(s);
    switch (id) {
    case R_DRAW_ARRAYS:
    case R_DRAW_ELEMENTS:
        p->regs[id] = v;
        draw(s, id == R_DRAW_ELEMENTS);
        return 0;
    case R_FIXEDATTR_INDEX:
        p->regs[id] = v;
        p->attr_n = 0;
        p->imm_attr = 0;
        if ((v & 0xF) == 15) reset_primitive(p);
        return 0;
    case R_FIXEDATTR_DATA: case R_FIXEDATTR_DATA + 1: case R_FIXEDATTR_DATA + 2:
        fixed_attr_word(s, v);
        return 0;
    case R_PRIM_RESTART:
        reset_primitive(p);
        break;
    case R_CMDBUF_JUMP0:
    case R_CMDBUF_JUMP0 + 1:
        *jump = id - R_CMDBUF_JUMP0 + 1;
        break;
    case R_LIGHT_LUT_DATA: case R_LIGHT_LUT_DATA + 1: case R_LIGHT_LUT_DATA + 2:
    case R_LIGHT_LUT_DATA + 3: case R_LIGHT_LUT_DATA + 4: case R_LIGHT_LUT_DATA + 5:
    case R_LIGHT_LUT_DATA + 6: case R_LIGHT_LUT_DATA + 7: {
        u32 lut = p->regs[R_LIGHT_LUT_INDEX] >> 8 & 0x1F;
        if (lut < 24) lut_write(p->light_lut[lut], 256, &p->regs[R_LIGHT_LUT_INDEX], v);
        if (!++p->light_gen) p->light_gen = 1;
        return 0;
    }
    case R_FOG_LUT_DATA: case R_FOG_LUT_DATA + 1: case R_FOG_LUT_DATA + 2:
    case R_FOG_LUT_DATA + 3: case R_FOG_LUT_DATA + 4: case R_FOG_LUT_DATA + 5:
    case R_FOG_LUT_DATA + 6: case R_FOG_LUT_DATA + 7:
        lut_write(p->fog_lut, 128, &p->regs[R_FOG_LUT_INDEX], v);
        return 0;
    case R_PROC_LUT_DATA: case R_PROC_LUT_DATA + 1: case R_PROC_LUT_DATA + 2:
    case R_PROC_LUT_DATA + 3: case R_PROC_LUT_DATA + 4: case R_PROC_LUT_DATA + 5:
    case R_PROC_LUT_DATA + 6: case R_PROC_LUT_DATA + 7: {
        u32 t = p->regs[R_PROC_LUT_INDEX] >> 8 & 7;
        lut_write(p->proc_lut[t], 256, &p->regs[R_PROC_LUT_INDEX], v);
        return 0;
    }
    }
    if (id >= 0x2B0 && id < 0x2DE && id - 0x2B0 >= SH_FLOAT_INDEX) {
        shader_write(p, &p->vs, id - 0x2B0, v);
        /* VSH_COM_MODE bit 0: the geometry unit gets the same uploads */
        if (p->regs[0x244] & 1) shader_write(p, &p->gs, id - 0x2B0, v);
        if (id - 0x2B0 != SH_FLOAT_INDEX && id - 0x2B0 != SH_CODE_INDEX &&
            id - 0x2B0 != SH_DESC_INDEX)
            return 0;
    } else if (id >= 0x280 && id < 0x2AE && id - 0x280 >= SH_FLOAT_INDEX) {
        shader_write(p, &p->gs, id - 0x280, v);
    }
    p->regs[id] = v;
    return id == R_FINALIZE;
}

/* Runs a command list at physical memory (or a virtual address with va set). Games chain
 * many lists with the jump registers (one per material is common), so only a list that
 * jumps around forever, which would hang the real GPU, gets cut off. */
#define MAX_LIST_HOPS 0x100000
static void run_list(n3ds *s, u32 addr, u32 size, int va) {
    for (u32 hops = 0; size; hops++) {
        if (hops == MAX_LIST_HOPS) {
            n3ds_log(s, "gpu: command list %08x still jumping after %u lists, stopped", addr, hops);
            return;
        }
        const u8 *base = va ? mem_host_ro(s, addr, size) : mem_phys_ro(s, addr, size);
        if (!base) {
            n3ds_log(s, "gpu: command list %08x (%u bytes) outside memory", addr, size);
            return;
        }
        u32 n = size / 4, i = 0, jump = 0;
        while (i + 1 < n && !jump) {
            u32 val, hdr;
            memcpy(&val, base + i * 4, 4);
            memcpy(&hdr, base + i * 4 + 4, 4);
            u32 id = hdr & 0xFFFF, bytes = hdr >> 16 & 0xF, extra = hdr >> 20 & 0xFF;
            int seq = hdr >> 31;
            i += 2;
            if (write_reg(s, id, val, bytes, &jump)) return;
            for (u32 k = 0; k < extra && i < n; k++, i++) {
                memcpy(&val, base + i * 4, 4);
                if (write_reg(s, seq ? id + k + 1 : id, val, bytes, &jump)) return;
            }
            if (extra & 1) i++;
        }
        if (!jump) return;
        u32 ch = jump - 1;
        addr = s->pica->regs[R_CMDBUF_ADDR0 + ch] << 3;
        size = s->pica->regs[R_CMDBUF_SIZE0 + ch] << 3;
        va = 0;
    }
}

void pica_run_list(n3ds *s, u32 va, u32 size) {
    if (!s->pica) return;
    run_list(s, va, size, 1);
    pica_flush(s);   /* immediate-mode triangles still waiting */
}

/* ───────────── save states ─────────────
 * Everything up to the batch is the GPU as the game sees it; the decoded shader programs
 * in it are made again from code and desc on load rather than trusted from the file. */
#define PICA_STATE_BYTES offsetof(n3ds_pica, batch)

void pica_state_save(n3ds *s, n3ds_sw *w) {
    /* The decoded shaders follow from code and desc (loading decodes them again), and
     * their structures have padding the host's stack filled: written as zeros */
    n3ds_pica *out = malloc(sizeof *out);
    if (!out) {
        w->err = 1;
        return;
    }
    memcpy(out, s->pica, PICA_STATE_BYTES);
    memset(out->vs.prog, 0, sizeof out->vs.prog);
    memset(out->vs.sdesc, 0, sizeof out->vs.sdesc);
    memset(out->gs.prog, 0, sizeof out->gs.prog);
    memset(out->gs.sdesc, 0, sizeof out->gs.sdesc);
    sw_put(w, out, PICA_STATE_BYTES);
    free(out);
    pica_shots_save(s, w);
}

static int shader_sane(const pica_shader *sh) { return sh->fn >= 0 && sh->fn < 4; }

void pica_state_load(n3ds *s, n3ds_sr *r) {
    n3ds_pica *p = s->pica;
    const u8 *d = sr_get(r, PICA_STATE_BYTES);
    if (!d) return;
    n3ds_pica *in = malloc(sizeof *in);
    if (!in) {
        r->err = 1;
        return;
    }
    memcpy(in, d, PICA_STATE_BYTES);
    if (in->attr_n < 0 || in->attr_n >= 3 || in->imm_attr < 0 || in->imm_attr >= 16 ||
        in->nstrip < 0 || in->nstrip > 2 || in->gs_n >= 16 || !shader_sane(&in->vs) ||
        !shader_sane(&in->gs))
        r->err = 1;
    else
        memcpy(p, in, PICA_STATE_BYTES);
    free(in);
    if (r->err) return;
    pica_shader_decode_all(&p->vs);
    pica_shader_decode_all(&p->gs);
    if (!++p->light_gen) p->light_gen = 1;   /* the jobs' copies of the tables are stale */
    pica_shots_load(s, r);
}
