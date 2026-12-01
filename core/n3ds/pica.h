/* Spark Play 3DS core: the PICA200 GPU, internal header.
 *
 * Games drive the GPU with command lists: pairs of (value, header) words that write its
 * internal registers (3dbrew, "GPU/Internal Registers"). A few registers start work when
 * written: drawing, uploading shader code and constants, jumping to another list. We run
 * it all in software: the vertex shader in an interpreter, then a rasterizer that does
 * texturing, the colour combiners and the framebuffer tests. */
#ifndef N3DS_PICA_H
#define N3DS_PICA_H

#include "n3ds.h"
#include "workers.h"
#include <math.h>

#define PICA_REGS 0x300
#define PICA_MAX_THREADS 16   /* the rasterizer splits a draw call across at most this many */

/* Shader registers as four-float vectors, in one file indexed the way instructions name
 * sources: v0-v15 (0x00), r0-r15 (0x10), c0-c95 (0x20), then a zero and o0-o15 */
typedef float pica_v4 __attribute__((vector_size(16)));
typedef s32 pica_v4i __attribute__((vector_size(16)));
#define PSH_ZERO 0x80
#define PSH_OUT 0x81
#define PSH_REGS (PSH_OUT + 16)

/* An instruction decoded for the interpreter (pica_shader.c) */
typedef struct {
    u8 kind, dst, desc;
    u8 s[3];                      /* source registers */
    u8 rel, relsrc;               /* address register (1 a0.x, 2 a0.y, 3 aL) moving s[relsrc] */
    u32 ins;
} pica_sins;

/* An operand descriptor decoded: shuffle and sign masks per source, the write mask */
typedef struct {
    pica_v4i sw[3], neg[3], mask;
    u32 bits;
} pica_sdesc;

/* One shader unit's memory: the vertex shader and the geometry shader each have one */
typedef struct {
    float f[96][4];               /* float constants c0-c95, as x, y, z, w */
    u32 code[4096];
    u32 desc[128];                /* operand descriptors */
    pica_sins prog[4096];         /* code and desc, decoded as they were uploaded */
    pica_sdesc sdesc[128];
    u32 fidx;                     /* float constant upload: next index, 32-bit mode */
    int f32;
    u32 fbuf[4];
    int fn;
    u32 cidx, didx;               /* code and descriptor upload positions */
} pica_shader;

/* What the vertex shader hands the rasterizer, by meaning (SH_OUTMAP semantics) */
enum {
    PV_POS = 0,                   /* x y z w */
    PV_QUAT = 4,                  /* normal quaternion x y z w */
    PV_COLOR = 8,                 /* r g b a */
    PV_TC0 = 12,                  /* u v */
    PV_TC1 = 14,
    PV_TC0W = 16,
    PV_VIEW = 18,                 /* x y z (17 is unused) */
    PV_TC2 = 22,                  /* u v */
    PV_COUNT = 24,
};

typedef struct {
    float v[PV_COUNT];
} pica_vertex;

/* A pixel the shader inputs became, in window coordinates, with 1/w for perspective */
typedef struct {
    float x, y, z, rw;            /* z = depth 0..1, rw = 1/w */
    float a[PV_COUNT];            /* attributes divided by w */
} pica_wvert;

/* A vertex shader's result: sorted by meaning, or raw for the geometry shader */
#define PICA_VCHUNK 4096
union pica_shaded {
    pica_vertex v;
    float out[16][4];
};

typedef struct n3ds_pica {
    u32 regs[PICA_REGS];
    pica_shader vs, gs;

    float fixed[16][4];           /* fixed (default) attribute values */
    u32 attr_buf[3];              /* FIXEDATTRIB_DATA words so far */
    int attr_n;
    float imm[16][4];             /* immediate mode: the vertex being sent */
    int imm_attr;

    pica_vertex strip[2];         /* primitive assembly between vertices */
    int nstrip, strip_odd;

    float gs_in[16][4];           /* geometry shader input buffer: vertex shader outputs */
    u32 gs_n;                     /*   so far, run once it holds a full stride */
    pica_vertex gs_vtx[3];        /* vertices placed by SETEMIT and EMIT */
    int gs_warned;
    /* fixed and variable primitive modes: vertices stored in the geometry shader's float
     * uniforms so far, and in variable mode the size of the primitive being read (0 while
     * the next index is its size) */
    u32 gs_k, gs_size;

    u32 light_lut[24][256];
    u32 fog_lut[128];
    u32 proc_lut[8][256];

    /* a draw call's triangles, in window space, waiting to be rasterized together */
    void *batch;
    u32 nbatch, capbatch;
    int batching;
    n3ds_workers *workers;        /* vertex shading helper threads, started on first need */
    int workers_tried;
    /* rasterizing, display transfers and memory fills run as jobs on their own threads
     * (pica_raster.c), so the CPU and the vertex shader carry on meanwhile */
    struct pica_jobs *jobs;
    u32 light_gen;                /* counts light table writes, so jobs copy them only when new */

    /* a draw call's vertices, shaded ahead of primitive assembly in chunks of
     * PICA_VCHUNK: each index once (vstamp/vslot find repeats), on the helper threads */
    u32 *vstamp, vgen;
    u16 *vslot;
    u32 *vorder;                  /* the chunk's vertices, as slots */
    u32 *vuniq;                   /* each slot's index */
    union pica_shaded *vshaded;
    u8 *vbad;                     /* slots whose attributes lie outside memory */

    u64 draws, triangles;         /* counters for the test tools */
} n3ds_pica;

/* Fragment lighting, read from the registers once per draw call (pica_light.c) */
typedef struct {
    float spec0[3], spec1[3], diffuse[3], ambient[3];
    float pos[3], spot[3];
    float da_bias, da_scale;
    u32 id;
    int directional, two_sided, spot_on, dist_on, shadow;
} pica_light;

typedef struct {
    int on, n;
    pica_light l[8];
    float ambient[3];
    u32 has;                      /* tables in use */
    int rg_from_rr;
    int abs[7];
    u32 input[7];
    float scale[7];
    u32 fresnel, bump_unit, bump_mode;
    int renorm, clamp_highlights;
    /* shadows: the selected texture unit's colour scales the lights that use it */
    int shadow_pri, shadow_sec, shadow_alpha, shadow_invert;
    u32 shadow_unit;
    const u32 (*lut)[256];
} pica_lighting;

void pica_light_setup(const n3ds_pica *p, pica_lighting *L);
void pica_light_fragment(const pica_lighting *L, const float quat[4], const float view[3],
                         const u8 tex[4][4], u8 pri[4], u8 sec[4]);

/* The procedural texture unit, read from the registers once per draw call (pica_proctex.c) */
#define PROCTEX_LEVELS 4
typedef struct { float val[128], diff[128]; } pica_ptable;
typedef struct {
    int on, coord;                /* coord: texture coordinate set 0-2 */
    u32 clamp[2], shift[2], rgb_func, alpha_func;
    int separate, noise, filter, levels;
    float ampl[2], freq[2], phase[2], bias;
    pica_ptable noise_lut, rgb_lut, alpha_lut;
    int width[PROCTEX_LEVELS], offset[PROCTEX_LEVELS];
    float color[256][4], cdiff[256][4];
} pica_proctex;

void pica_proctex_setup(const n3ds_pica *p, pica_proctex *pt);
int pica_proctex_needs_lod(const pica_proctex *pt);
/* the colour table's level of detail from the coordinate here, one pixel right, one down */
float pica_proctex_lod(const pica_proctex *pt, float u, float v, float ux, float vx, float uy, float vy);
void pica_proctex_sample(const pica_proctex *pt, float u, float v, float lod, u8 out[4]);

/* pica.c */
float pica_f24(u32 v);

/* 1.5.10 half float, as the lighting, proctex and shadow registers hold */
static inline float pica_f16(u32 v) {
    v &= 0xFFFF;
    u32 e = v >> 10 & 31, m = v & 0x3FF;
    float f = e ? ldexpf((float)(m | 0x400), (int)e - 25) : ldexpf((float)m, -24);
    return v & 0x8000 ? -f : f;
}
void pica_vertex_out(n3ds *s, const pica_vertex *v);   /* primitive assembly */

/* pica_shader.c */
typedef void pica_emit_fn(void *user, float out[16][4], int vtx, int prim, int inv);
typedef struct {
    pica_v4 reg[PSH_REGS];
    s32 a0[2], al;
    int cmp[2];
    u32 bools, ints[4];
    int emit_vtx, emit_prim, emit_inv;   /* geometry shader: set by SETEMIT */
    pica_emit_fn *emit;
    void *user;
} pica_shstate;

/* after code word pc or descriptor i changes; _all after the whole unit does */
void pica_shader_decode(pica_shader *sh, u32 pc);
void pica_shader_decode_desc(pica_shader *sh, u32 i);
void pica_shader_decode_all(pica_shader *sh);
/* A vertex shader run on one thread's own state: setup once a draw (uniforms), then for
 * each vertex fill reg[0..15] with its inputs and exec; outputs land in reg[PSH_OUT..] */
void pica_vs_setup(const n3ds_pica *p, pica_shstate *st);
void pica_vs_exec(const n3ds_pica *p, pica_shstate *st);
/* runs the vertex shader on inputs v[16], fills out[16] */
void pica_run_vs(n3ds_pica *p, float in[16][4], float out[16][4]);
/* runs the geometry shader on v[16]; each EMIT calls emit with the outputs so far, the
 * vertex slot SETEMIT chose (0-2), and whether to finish a triangle (and its winding) */
void pica_run_gs(n3ds_pica *p, float in[16][4], pica_emit_fn *emit, void *user);

/* pica_raster.c */
void pica_triangle(n3ds *s, const pica_vertex *a, const pica_vertex *b, const pica_vertex *c);
void pica_flush(n3ds *s);   /* queues the batch to be rasterized */
n3ds_workers *pica_workers(n3ds_pica *p);   /* the vertex helper threads, started on first use */

/* The GPU's job queue (pica_sync and friends are in n3ds.h) */
typedef struct {
    const u8 *in;
    u8 *out;
    u32 iw, ih, ow, oh, ifmt, ofmt, ib, ob;
    u32 sx, sy, w, h;             /* downscale steps, and the size written */
    u32 raw;                      /* bytes, for a raw copy (0 = convert) */
    int flip, tiled;
    u32 bands, band0;             /* nonzero: the input is in a render target this many
                                   * tile rows high, from its tile row band0 on, and split
                                   * between threads the way draws are */
} pica_xfer_job;
typedef struct {
    u8 *p;
    u32 n, value, width;          /* width: 0 = 16-bit, 1 = 24-bit, else 32-bit */
    u32 bands, row;               /* nonzero: a whole render target of that many tile rows
                                   * of row bytes each, split the way draws are */
} pica_fill_job;
/* The thread that draws a render target's memory tile row m (bottom row first) of bands */
static inline int pica_band_of(u32 m, u32 bands, int parts) { return (int)((bands - 1 - m) % (u32)parts); }
void pica_xfer_part(const pica_xfer_job *j, int part, int parts);
void pica_fill_part(const pica_fill_job *j, int part, int parts);
void pica_queue_xfer(n3ds *s, const pica_xfer_job *j, int solo);
void pica_queue_fill(n3ds *s, const pica_fill_job *j);
void pica_jobs_free(n3ds_pica *p);   /* finishes the queued jobs first */
void pica_shots_save(n3ds *s, n3ds_sw *w);   /* save states: the presented screens */
void pica_shots_load(n3ds *s, n3ds_sr *r);

/* pica_xfer.c: colour formats shared with display transfers */
void pica_decode_color(u32 fmt, const u8 *p, u8 rgba[4]);
void pica_encode_color(u32 fmt, u8 *p, const u8 rgba[4]);
u32 pica_color_bytes(u32 fmt);
void pica_screen_cols(const u8 *src, u32 fmt, u32 stride, u32 cols, u32 x0, u32 x1, u8 *rgb);
const u8 *pica_screen_source(n3ds *s, int screen, u32 *fmt, u32 *stride, u32 *cols);
static inline u32 pica_morton(u32 x, u32 y) {
    return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
}

#endif
