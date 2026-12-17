/* High-level graphics for the N64 core (step 2 of tools/n64rec): instead of running the
 * RSP's F3DZEX2 microcode and the RDP's rasterizer, the display list is read in C and drawn
 * on the GPU.
 *
 *   hle_gfx.c  the front end: walks the display list and keeps the microcode's state
 *              (matrices, vertices, lights, geometry mode) and the RDP's (modes, combiner,
 *              tiles, TMEM). It emits a backend-neutral draw list.
 *   hle_gl.c   the backend: OpenGL 3.3 core, every entry point loaded at run time.
 *
 * The draw list is plain data: float vertices, state snapshots, textures already decoded to
 * RGBA8, and the operations in order. Each draw carries the address of the display-list
 * command that made it, so a later step can match draws between frames.
 *
 * Everything here is off unless the host turns it on (s64_hle_enable); the interpreter and
 * the RDP in rdp.c stay the reference. */
#ifndef N64_HLE_H
#define N64_HLE_H

#include "n64/n64.h"

/* One vertex after the vertex shader's work done in C: position in the microcode's clip space
 * (before the viewport), colour or fog-in-alpha, texture coordinates in texels */
typedef struct hle_vtx {
    float x, y, z, w;
    float r, g, b, a;          /* 0..1 */
    float s, t;                /* texels of the tile, before its shift and clamp (1/32 texel units / 32) */
    float px, py, pz, pw;      /* frame interpolation: where the vertex was in the task before (clip space),
                                  the same as x..w when it can't be told (see hle_set_interp) */
} hle_vtx;

/* A tile as the shader needs it */
typedef struct hle_tile_ref {
    u32 tex;                   /* texture id, 0 = none */
    u16 w, h;                  /* decoded size */
    s16 smax, tmax;            /* last texel of the loaded area */
    u8 mask_s, mask_t, mirror_s, mirror_t, clamp_s, clamp_t;
    float scale_s, scale_t;    /* the tile's shift as a factor */
    float sl, tl;              /* texels */
    u32 src;                   /* a whole 16-bit image in RDRAM (its address; w is its width), which may be one drawn here; 0: none */
} hle_tile_ref;

/* Everything a draw depends on besides its vertices; two draws with equal states share one */
typedef struct hle_state {
    rdp_modes m;
    u8 cc_ix[2][2][4][3];
    u8 prim[4], env[4], fog[4], blend[4];
    u8 prim_lod_frac;
    s16 convert[6];
    u8 key_center[3], key_scale[3];
    u16 key_width[3];
    u32 fill;
    u8 depth_test, depth_write, shade, tex_on, rect, direct, ui, box;
    u8 seam;                             /* tile of a seamless grid, bit 0 s / bit 1 t (seamless_tile) */
    u8 smooth;                           /* a flat picture (do_bg): filtered when drawn larger than native */
    s16 vp_scale[4], vp_trans[4];
    int sc_x0, sc_y0, sc_x1, sc_y1;      /* scissor, whole pixels */
    hle_tile_ref tile[2];
} hle_state;

enum { HOP_TARGET, HOP_TRIS, HOP_FILL, HOP_CLEARZ, HOP_TEX, HOP_TEXRESET, HOP_SYNC };

typedef struct hle_op {
    u8 kind;
    u8 siz;                    /* TARGET: pixel size 2 = 16 bit, 3 = 32 bit */
    u16 w, h;                  /* TARGET: the image's width and height; TEX: size */
    u32 addr, zaddr;           /* TARGET: colour and depth image; SYNC: range start */
    u32 len;                   /* SYNC: range length */
    u32 state;                 /* TRIS/FILL: index into states */
    u32 first, count;          /* TRIS: vertices; TEX: offset into the pixel arena */
    u32 id;                    /* TEX */
    u32 dl;                    /* the display-list command's address */
    s16 x0, y0, x1, y1;        /* FILL, in pixels */
    float color[4];            /* FILL */
} hle_op;

typedef struct hle_dl {
    hle_vtx *verts; u32 nverts, cverts;
    hle_state *states; u32 nstates, cstates;
    hle_op *ops; u32 nops, cops;
    u32 *pixels; u32 npix, cpix;
    u8 *rdram;
    u8 cut;                    /* the last list of a task whose picture jumped (a camera cut): nothing to
                                  draw in between it and the last one */
} hle_dl;

/* What the front end needs from a backend. ctx is the backend's own. */
typedef struct hle_backend {
    void *ctx;
    /* draws the list's operations in order */
    void (*exec)(void *ctx, const hle_dl *dl);
    /* writes every rendered image that overlaps [addr, addr+len) back into RDRAM */
    void (*sync)(void *ctx, u8 *rdram, u32 addr, u32 len);
    /* the end of a task: writes every rendered image back so the VI and the CPU see it */
    void (*end_task)(void *ctx, u8 *rdram);
} hle_backend;

/* A display list is processed whole when the task starts; the SP and DP then finish at a
 * time the front end estimates. */
hle *hle_create(void);
/* Widescreen: 2D draws (rectangles, orthographic geometry) are squeezed to 3/4 of the image width,
 * centred, so that when the host stretches the 4:3 image to 16:9 they keep their 4:3 shape. */
void hle_set_widescreen(hle *h, int on);
/* Frame interpolation: every vertex also gets where it was in the last task (px..pw), found by
 * matching each vertex load with one of the last task's from the same address whose model matrix
 * puts it nearest. A load with no match gets its own position, so it stays still in between. */
void hle_set_interp(hle *h, int on);
void hle_destroy(hle *h);
void hle_set_backend(hle *h, const hle_backend *be);
/* The task in DMEM, if it is one this can run: 1 = it is, and it has been drawn (or was already
 * drawn before a yield) and a completion has been scheduled on the SP; 0 = leave it to the RSP */
int hle_start_task(n64 *n);
/* The scheduled completion */
void hle_complete(n64 *n);
/* The CPU wrote SP_STATUS while a task is running here (a yield request) */
void hle_status_write(n64 *n, u32 value);
/* The statistics of the last tasks, for the harness */
typedef struct hle_stats {
    u64 tasks, tris, draws, tex_decoded, tex_hits, rects, cmds, unknown_cmds, culled, clipped_away;
    u64 sync_reads;
    u64 i_loads, i_matched, i_cuts;    /* frame interpolation: vertex loads, matched ones, cuts seen */
} hle_stats;
const hle_stats *hle_get_stats(hle *h);

/* rdp.c: what the front end borrows from the RDP's state tracker */
void rdp_hle_cmd(n64 *n, const u32 *w);                     /* a state or load command */
u32 rdp_hle_texel(const rdp *d, int tile, int s, int t);    /* RGBA, r in the high byte */

/* hle_gl.c: the OpenGL backend. get_proc is eglGetProcAddress or SDL_GL_GetProcAddress. A
 * context must be current whenever the core runs a frame. Returns NULL (and err) if the
 * context is too old. */
typedef void *(*hle_get_proc)(const char *name);
hle_backend *hle_gl_create(hle_get_proc get_proc, char *err, int errlen);
void hle_gl_destroy(hle_backend *be);
/* the render scale (1 = native 320x240) */
void hle_gl_set_scale(hle_backend *be, int scale);
/* anti-aliasing above scale 1: samples per pixel (0 off, 2, 4 or 8; less if the driver can't), and
 * the number in use */
void hle_gl_set_msaa(hle_backend *be, int samples);
int hle_gl_msaa(hle_backend *be);
/* the host's picture. scanout: the texture holding the VI's current image: the GPU's own
 * render target when RDRAM still equals what it wrote back (returns 1), else a texture of the
 * VI's copy of it (0). tw, th: the texture's size; w, h: the picture's size inside it, from
 * the top left. present: clears the window to bg (rgb 0..1), draws that picture into the
 * rectangle x, y, w, h (window pixels, y down) and then the overlay if there is one; the caller
 * swaps. overlay: a premultiplied BGRA image over the whole window (NULL = none). invalidate: a
 * save state was loaded, so no image can be trusted. */
int hle_gl_scanout(hle_backend *be, n64 *n, u32 *tex, int *tw, int *th, int *w, int *h);
int hle_gl_present(hle_backend *be, n64 *n, int ww, int wh, float x, float y, float w, float h, int linear,
                   const float *bg);
void hle_gl_overlay(hle_backend *be, const u32 *argb, int w, int h);
void hle_gl_invalidate(hle_backend *be);
/* Frame interpolation (needs hle_set_interp on the front end): for the game's frame buffers, each
 * task is also drawn at the steps in between it and the last one, and present shows those on the
 * fields the game would show the same picture again. Pictures come one game frame later. */
void hle_gl_set_interp(hle_backend *be, int on);
/* debug: the in-between picture step (0-based) of the image at addr, RGBA8 at the render scale
 * (w x 240*scale, from the top left); 0 if there is none for the image as it is now */
int hle_gl_read_interp(hle_backend *be, n64 *n, u32 addr, int step, u32 *rgba, size_t cap, int *w, int *h);
/* debug: how many fields present showed an in-between picture, and how many the real one */
void hle_gl_interp_stats(hle_backend *be, u64 *shown_mid, u64 *shown_real);
/* the render scale in use, and the VI's picture at that scale (RGBA8, r in the low byte, w x h
 * from the top left) into rgba (room for cap pixels); 0 if the GPU's copy isn't the current one */
int hle_gl_scale(hle_backend *be);
int hle_gl_read_scan(hle_backend *be, n64 *n, u32 *rgba, size_t cap, int *w, int *h);
/* debug: the image last drawn to at addr as RGBA8, w x h; returns 0 if there is none */
int hle_gl_read_image(hle_backend *be, u32 addr, u32 *rgba, int w, int h);

#endif
