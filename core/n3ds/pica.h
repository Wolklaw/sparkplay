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

/* One shader unit's memory: the vertex shader and the geometry shader each have one */
typedef struct {
    float f[96][4];               /* float constants c0-c95, as x, y, z, w */
    u32 code[4096];
    u32 desc[128];                /* operand descriptors */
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
    float batch_px;               /* their bounding boxes, in pixels */
    int batching;
    n3ds_workers *workers;        /* rasterizer helper threads, started on first need */
    int workers_tried;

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

/* pica_shader.c: runs the vertex shader on inputs v[16], fills out[16] */
void pica_run_vs(n3ds_pica *p, float in[16][4], float out[16][4]);
/* runs the geometry shader on v[16]; each EMIT calls emit with the outputs so far, the
 * vertex slot SETEMIT chose (0-2), and whether to finish a triangle (and its winding) */
typedef void pica_emit_fn(void *user, float out[16][4], int vtx, int prim, int inv);
void pica_run_gs(n3ds_pica *p, float in[16][4], pica_emit_fn *emit, void *user);

/* pica_raster.c */
void pica_triangle(n3ds *s, const pica_vertex *a, const pica_vertex *b, const pica_vertex *c);
void pica_flush(n3ds *s);   /* rasterizes the batch */

/* pica_xfer.c: colour formats shared with display transfers */
void pica_decode_color(u32 fmt, const u8 *p, u8 rgba[4]);
void pica_encode_color(u32 fmt, u8 *p, const u8 rgba[4]);
u32 pica_color_bytes(u32 fmt);
static inline u32 pica_morton(u32 x, u32 y) {
    return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
}

#endif
