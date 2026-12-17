/* The GameCube's graphics chip (Flipper's GX): the command processor, the vertex loader,
 * the transform unit, and a software rasterizer with the texture unit, TEV and pixel
 * engine behind it. Written from public documentation (YAGCD, the libogc headers' register
 * layouts); no emulator's code is copied.
 *
 *   gx_cp.c      the CP: FIFO registers, the command parser, BP/CP/XF registers, the vertex loader
 *   gx_xf.c      transform, lighting and texture-coordinate generation
 *   gx_raster.c  clipping, triangle setup, texture sampling, TEV, the pixel engine
 *   gx_copy.c    EFB copies: to the XFB, and to textures
 *   gx_gl.c      the same two jobs on the graphics card, when the frontend has a GL context
 *
 * Everything down to finished vertices (struct gx_vert) is shared; g->gl says which of the
 * two draws them. */
#ifndef GX_H
#define GX_H

#define GX_EFB_W 640
#define GX_EFB_H 528
#define GX_ACC_MAX 2048

/* A vertex after transform: clip-space position, two colours, up to eight texture coordinates */
struct gx_vert {
    float x, y, z, w;
    float c[2][4];                  /* RGBA, 0..255 */
    float t[8][3];                  /* s, t, q */
};

/* A vertex as the vertex loader hands it to the transform unit */
struct gx_vin {
    float pos[3], nrm[3], col[2][4], tex[8][2];
    u32 pmi, tmi[8];                /* which matrices it uses */
};

/* One decoded texture in the texture cache: RGBA bytes (r | g<<8 | b<<16 | a<<24) for each
 * mip level. It is valid while no page it covers was written to since it was built (see
 * gc_dirty in gc.h) and, for palette formats, while the palette is unchanged. */
#define GX_TEXC 1024
struct gx_texent {
    u32 addr, w, h, fmt, tlut_fmt, tlut_hash, nlev;
    u32 built, pages_lo, pages_hi, used, live;
    u32 lw[12], lh[12], *lv[12];
    unsigned gl_tex;                /* gx_gl.c's copy, made when the entry was built at gl_built */
    u32 gl_built;
};

/* A texture map as the BP registers describe it */
struct gx_tmap {
    u32 addr, w, h, fmt, wrap_s, wrap_t, maglin, minf, tlut_off, tlut_fmt;
    u32 tlut_hash;                  /* of the palette entries it can use, 0 if it has none */
    int bias, nlev;                 /* LOD bias in 1/32, number of levels to use */
    int minlod, maxlod;             /* in 1/16 */
    u32 lvoff[12];
    struct gx_texent *e;            /* the decoded texture */
};

/* The part of the GX that is console state (no pointers; copied by save states) */
struct gx_state {
    u32 bp[256];                    /* BP registers as last written */
    u32 bp_mask;                    /* the mask the next BP write is under */
    u32 cp_vcd_lo, cp_vcd_hi, cp_vat[3][8], cp_base[16], cp_stride[16], cp_mtxa, cp_mtxb;
    u32 xfreg[0x60];                /* XF registers 0x1000.. */
    u32 xfmem[0x800];               /* XF memory: matrices 0, normal matrices 0x400, post 0x500, lights 0x600 */
    s16 tevreg[4][4], tevk[4][4];   /* TEV colour registers (prev, 0, 1, 2) and konstant colours, RGBA */
    u32 draw_left, draw_op;         /* a draw command that is still taking vertices */
    u32 acc_n;                      /* bytes of a command waiting for the rest of it */
    u8 acc[GX_ACC_MAX];
    u32 cp_rd;                      /* where the CP is in the FIFO */
    u32 bp_stall;                   /* the CP has stopped at the breakpoint */
    u32 dl_depth;
    u32 quad_n, strip_n;            /* the primitive being assembled */
    struct gx_vert pv[4];
    u32 pv_n;
    u32 frames_drawn, tris, copies; /* counters */
};

/* ── gx_cp.c ── */
void gx_reset(gc *g);
u32 gx_cp_rd16(gc *g, u32 off);
void gx_cp_wr16(gc *g, u32 off, u32 v);
void gx_pump(gc *g);                                    /* the CP reads whatever the FIFO holds */
void gx_wgp_write(gc *g, u32 val, int size);
void gx_run_stream(gc *g, const u8 *p, u32 n);

/* the PE's interrupts, in bus.c */
void gc_pe_done(gc *g);
void gc_pe_token(gc *g, u32 token);

/* ── gx_xf.c ── */
void gx_xf_vertex(gc *g, const struct gx_vin *in, struct gx_vert *out);

/* ── gx_raster.c ── */
void gx_draw_prim(gc *g, int prim, const struct gx_vert *v, int n);
void gx_tmap_get(gc *g, int m, struct gx_tmap *t);      /* from the registers; leaves t->e alone */
struct gx_texent *gx_tex_get(gc *g, const struct gx_tmap *t);   /* decoded now if it has to be; NULL if it can't be */
void gx_cache_reset(gc *g);                             /* forget decoded textures and the draw setup */
void gx_cache_free(gc *g);
void gx_efb_clear(gc *g);

/* ── gx_copy.c ── */
void gx_efb_copy(gc *g, u32 ctrl);

/* ── gx_gl.c: calls between gx_gl_enable and gx_gl_disable come with the GL context current ── */
enum { GX_D_PROG = 1, GX_D_TEX = 2, GX_D_UNI = 4 };     /* g->gx_dirty: the parts of the draw state to look at again */
extern const u8 gx_gl_cat[256];                         /* which of them a BP register feeds */
int gx_gl_enable(gc *g, void *(*get_proc)(const char *), int scale, char *err, int errlen);
void gx_gl_disable(gc *g, int context_lost);
void gx_gl_begin(gc *g, u32 op, u32 count);             /* a draw command: begin, its vertices, end */
void gx_gl_vert(gc *g, const struct gx_vert *v);
void gx_gl_end(gc *g);
void gx_gl_copy(gc *g, u32 ctrl);                       /* an EFB copy, and the clear it may ask for */
u32 gx_gl_peek_z(gc *g, u32 x, u32 y);                   /* a pixel's depth, as of the last picture */
u32 gx_gl_peek_c(gc *g, u32 x, u32 y);                   /* a pixel's colour, as of now */
void gx_gl_sync(gc *g);                                 /* the game's waiting for what it just asked for */
void gx_gl_save(gc *g);                                 /* bring the console's memory up to date for a save state */
void gx_gl_load(gc *g);                                 /* and the graphics card, after loading one */
int gx_gl_has_xfb(gc *g, u32 addr);                     /* is the picture at addr one the graphics card holds? */
int gx_gl_read_scan(gc *g, u32 *rgba, size_t cap, int *w, int *h);
void gx_gl_overlay(gc *g, const u32 *argb, int w, int h);
int gx_gl_present(gc *g, int ww, int wh, float x, float y, float w, float h, int linear, const float *bg);
int gx_gl_set_scale(gc *g, int scale);
int gx_gl_scale(gc *g);
int gx_gl_set_msaa(gc *g, int samples);
int gx_gl_set_aniso(gc *g, int n);
int gx_gl_set_interp(gc *g, int on);                     /* a picture between each two (gx_mid.h) */
void gx_gl_field(gc *g);                                /* once a field, when vi_addr is set */
void gx_gl_stats(gc *g, u64 *out, int n);

#endif
