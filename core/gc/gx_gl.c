/* The GPU side of the GX: draws the vertices gx_cp.c and gx_xf.c make with OpenGL 3.3 instead
 * of the software rasterizer (gx_raster.c), and keeps the EFB, and the textures the game
 * copies out of it, on the graphics card.
 *
 * Every GL entry point is loaded at run time through the host's get_proc, and the prototypes
 * and constants are declared here, so building needs no GL headers.
 *
 * - The EFB is an offscreen target of scale x 640x528, row 0 (the top line) at y 0; depth is
 *   the 24-bit Z over 2^24.
 * - A draw's vertices go to a staging buffer, and runs of draws under the same registers are
 *   one batch. The batches are handed to GL in one go (gl_exec) when something needs the
 *   picture: an EFB copy, a texture that changes, a save state.
 * - Each TEV setup the game uses becomes one fragment shader in the TEV's own integer
 *   arithmetic; colours, constants and matrices are uniforms.
 * - An EFB copy to a texture stays a GL texture, found again by its address when the game
 *   draws with it, at the render scale. Only a copy the game then reads in some other shape
 *   goes to the console's memory. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "gc/gc.h"

typedef unsigned int GLuint, GLenum, GLbitfield;
typedef int GLint, GLsizei;
typedef float GLfloat;
typedef unsigned char GLboolean, GLubyte;
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;

enum {
    GL_TRIANGLES = 4, GL_TRIANGLE_STRIP = 5, GL_DEPTH_BUFFER_BIT = 0x100, GL_COLOR_BUFFER_BIT = 0x4000,
    GL_NEVER = 0x200, GL_BLEND = 0xBE2, GL_DEPTH_TEST = 0xB71, GL_SCISSOR_TEST = 0xC11, GL_CULL_FACE = 0xB44,
    GL_FRONT = 0x404, GL_BACK = 0x405, GL_FRONT_AND_BACK = 0x408, GL_CCW = 0x901, GL_COLOR_LOGIC_OP = 0xBF2, GL_CLEAR = 0x1500,
    GL_DITHER = 0xBD0, GL_DEPTH_CLAMP = 0x864F, GL_CLIP_DISTANCE0 = 0x3000,
    GL_FUNC_ADD = 0x8006, GL_FUNC_REVERSE_SUBTRACT = 0x800B,
    GL_ZERO = 0, GL_ONE = 1, GL_SRC_COLOR = 0x300, GL_ONE_MINUS_SRC_COLOR = 0x301, GL_SRC_ALPHA = 0x302,
    GL_ONE_MINUS_SRC_ALPHA = 0x303, GL_DST_ALPHA = 0x304, GL_ONE_MINUS_DST_ALPHA = 0x305, GL_DST_COLOR = 0x306,
    GL_ONE_MINUS_DST_COLOR = 0x307, GL_SRC1_ALPHA = 0x8589, GL_ONE_MINUS_SRC1_ALPHA = 0x88FB,
    GL_TEXTURE_2D = 0xDE1, GL_RGBA = 0x1908, GL_BGRA = 0x80E1, GL_RGBA8 = 0x8058, GL_UNSIGNED_BYTE = 0x1401,
    GL_UNSIGNED_INT = 0x1405, GL_FLOAT = 0x1406, GL_DEPTH_COMPONENT = 0x1902, GL_DEPTH_COMPONENT32F = 0x8CAC,
    GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803,
    GL_TEXTURE_MIN_LOD = 0x813A, GL_TEXTURE_MAX_LOD = 0x813B, GL_TEXTURE_MAX_LEVEL = 0x813D, GL_TEXTURE_LOD_BIAS = 0x8501,
    GL_NEAREST = 0x2600, GL_LINEAR = 0x2601, GL_REPEAT = 0x2901, GL_CLAMP_TO_EDGE = 0x812F, GL_MIRRORED_REPEAT = 0x8370,
    GL_TEXTURE0 = 0x84C0, GL_ARRAY_BUFFER = 0x8892, GL_ELEMENT_ARRAY_BUFFER = 0x8893, GL_STREAM_DRAW = 0x88E0, GL_STREAM_READ = 0x88E1, GL_PIXEL_PACK_BUFFER = 0x88EB,
    GL_FRAGMENT_SHADER = 0x8B30, GL_VERTEX_SHADER = 0x8B31, GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82,
    GL_FRAMEBUFFER = 0x8D40, GL_READ_FRAMEBUFFER = 0x8CA8, GL_DRAW_FRAMEBUFFER = 0x8CA9,
    GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_DEPTH_ATTACHMENT = 0x8D00, GL_FRAMEBUFFER_COMPLETE = 0x8CD5,
    GL_PACK_ALIGNMENT = 0xD05, GL_UNPACK_ALIGNMENT = 0xCF5, GL_MAJOR_VERSION = 0x821B, GL_MINOR_VERSION = 0x821C,
    GL_MAX_TEXTURE_SIZE = 0xD33, GL_RENDERBUFFER = 0x8D41, GL_MAX_SAMPLES = 0x8D57, GL_MULTISAMPLE = 0x809D,
    GL_TEXTURE_MAX_ANISOTROPY = 0x84FE, GL_MAX_TEXTURE_MAX_ANISOTROPY = 0x84FF
};

#define GLFUNCS \
    F(void, ClearColor, GLfloat, GLfloat, GLfloat, GLfloat) F(void, ClearDepth, double) F(void, Clear, GLbitfield) \
    F(void, Enable, GLenum) F(void, Disable, GLenum) F(void, DepthFunc, GLenum) F(void, DepthMask, GLboolean) \
    F(void, ColorMask, GLboolean, GLboolean, GLboolean, GLboolean) F(void, CullFace, GLenum) F(void, FrontFace, GLenum) \
    F(void, BlendFuncSeparate, GLenum, GLenum, GLenum, GLenum) F(void, BlendEquationSeparate, GLenum, GLenum) F(void, LogicOp, GLenum) \
    F(void, Viewport, GLint, GLint, GLsizei, GLsizei) F(void, Scissor, GLint, GLint, GLsizei, GLsizei) \
    F(void, PixelStorei, GLenum, GLint) F(void, ReadPixels, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) \
    F(void, GenTextures, GLsizei, GLuint *) F(void, DeleteTextures, GLsizei, const GLuint *) F(void, BindTexture, GLenum, GLuint) \
    F(void, TexImage2D, GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) \
    F(void, TexSubImage2D, GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *) \
    F(void, TexParameteri, GLenum, GLenum, GLint) F(void, ActiveTexture, GLenum) \
    F(void, DrawArrays, GLenum, GLint, GLsizei) F(void, DrawElements, GLenum, GLsizei, GLenum, const void *) \
    F(void, GetIntegerv, GLenum, GLint *) \
    F(GLuint, CreateShader, GLenum) F(void, ShaderSource, GLuint, GLsizei, const GLchar *const *, const GLint *) \
    F(void, CompileShader, GLuint) F(void, GetShaderiv, GLuint, GLenum, GLint *) F(void, DeleteShader, GLuint) \
    F(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei *, GLchar *) \
    F(GLuint, CreateProgram, void) F(void, AttachShader, GLuint, GLuint) F(void, LinkProgram, GLuint) \
    F(void, GetProgramiv, GLuint, GLenum, GLint *) F(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei *, GLchar *) \
    F(void, UseProgram, GLuint) F(void, DeleteProgram, GLuint) F(GLint, GetUniformLocation, GLuint, const GLchar *) \
    F(void, Uniform1i, GLint, GLint) F(void, Uniform2f, GLint, GLfloat, GLfloat) \
    F(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat) F(void, Uniform4i, GLint, GLint, GLint, GLint, GLint) \
    F(void, Uniform4fv, GLint, GLsizei, const GLfloat *) F(void, Uniform4iv, GLint, GLsizei, const GLint *) \
    F(void, GenVertexArrays, GLsizei, GLuint *) F(void, BindVertexArray, GLuint) F(void, DeleteVertexArrays, GLsizei, const GLuint *) \
    F(void, GenBuffers, GLsizei, GLuint *) F(void, BindBuffer, GLenum, GLuint) F(void, DeleteBuffers, GLsizei, const GLuint *) \
    F(void, BufferData, GLenum, GLsizeiptr, const void *, GLenum) F(void, GetBufferSubData, GLenum, ptrdiff_t, GLsizeiptr, void *) \
    F(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void *) F(void, EnableVertexAttribArray, GLuint) \
    F(void, GenFramebuffers, GLsizei, GLuint *) F(void, BindFramebuffer, GLenum, GLuint) F(void, DeleteFramebuffers, GLsizei, const GLuint *) \
    F(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint) F(GLenum, CheckFramebufferStatus, GLenum) \
    F(void, BlitFramebuffer, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) \
    F(void, GenRenderbuffers, GLsizei, GLuint *) F(void, BindRenderbuffer, GLenum, GLuint) F(void, DeleteRenderbuffers, GLsizei, const GLuint *) \
    F(void, RenderbufferStorageMultisample, GLenum, GLsizei, GLenum, GLsizei, GLsizei) \
    F(void, FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint) \
    F(void, GenSamplers, GLsizei, GLuint *) F(void, BindSampler, GLuint, GLuint) F(void, DeleteSamplers, GLsizei, const GLuint *) \
    F(void, SamplerParameteri, GLuint, GLenum, GLint) F(void, SamplerParameterf, GLuint, GLenum, GLfloat)

struct glfn {
#define F(R, N, ...) R (*N)(__VA_ARGS__);
    GLFUNCS
#undef F
};

/* ── what a batch is drawn under ── */

/* uniforms: U_I is an ivec4 array, U_F a vec4 array */
enum { I_REG = 0, I_K = 4, I_MISC = 20, I_FOG = 21, NI = 22 };
enum { F_VPS = 0, F_VPO = 1, F_FOG = 2, F_TC = 3, F_TM = 11, F_IM = 19, F_IS = 25, F_FR = 29, NF = 32 };

struct pkey {                           /* what decides a fragment shader */
    u32 cenv[16], aenv[16], ord[16], ind[16];
    u32 swap, atest, iref;
    u8 ntev, ntex, nind, fog, ortho, ztop, zttype, dual, caon, fogr, pad[2];
};

struct prog { struct pkey k; GLuint id; GLint ui, uf; struct prog *next; int have; s32 I[NI][4]; float F[NF][4]; };

struct ds {
    struct prog *p;
    GLuint tex[8], samp[8];
    u32 mapmask;
    s16 sc[4];
    u16 bs, bd, as, ad;                 /* blend factors */
    u8 ntex, cull, zen, zfunc, zupd, cupd, aupd, blend, sub, logic, lop, pad;
    s32 I[NI][4];
    float F[NF][4];
};

struct batch { struct ds s; u32 first, count; };

#define NCOPY 64
struct cpy {                            /* an EFB copy to a texture */
    u32 addr, w, h, fmt, stride, bytes, built, p0, p1, used;
    int live, in_ram;
    GLuint tex, fbo; int tw, th;
    GLuint tex2, fbo2; int tw2, th2; u32 mid;       /* the same for the picture in between (gx_mid.h), and which one it was */
};

#define NXFB 4
struct xfb { u32 addr, stride, bytes, built, used; int w, h, live; GLuint tex, fbo; int tw, th; GLuint tex2, fbo2; int tw2, th2, mid; };

/* an EFB copy, and the clear after it */
struct cop {
    struct cpy *c;                      /* where it goes, if it's to a texture */
    int sx, sy, w, h, ow, oh, fmt, depth, opaque, half, inten;
    int narrow;                         /* the middle three quarters of it only (16:9) */
    int clear, cw, ch;
    u8 cu, au, zu;                      /* what's cleared */
    float col[4]; double z;
};

#define NSAMP 256
#define VB_CAP (48u << 20)
#define VB_SOFT (6u << 20)
#define IB_CAP (3u << 20)               /* indices */
#define NBATCH 8192

struct gxgl {
    struct glfn f;
    int scale;
    GLuint efb, efb_col, efb_dep;       /* the EFB */
    int aniso;                              /* texture samples along a slope, 0 or 1 the console's own */
    int msaa, msaa_want;                    /* samples a pixel, 0 off: then draws go to mefb, and into efb when something reads it */
    GLuint mefb, mcol, mdep;
    GLuint one, one_col, one_dep;       /* a 1x copy of it, for reading back and loading states */
    GLuint vao[9], vbo, ibo, pvao;
    GLuint cprog; GLint cu[4];          /* the EFB copy program */
    GLuint pprog; GLint pu[5]; GLuint psamp[2];
    GLuint ftex;                        /* a picture from the console's memory, for the screen */
    GLuint otex; int ow, oh, ovl_on;
    GLuint vs[9];
    struct prog *ph[256]; int nprog;
    struct { u32 k0, k1; GLuint id; } smp[NSAMP]; int nsmp;
    u8 *vb; u32 vb_n; u32 *ib; u32 ib_n;
    struct batch *b; int nb;
    u8 *vb0; u32 *ib0; struct batch *b0;    /* where those three's memory starts */
    struct mid *mid;                    /* gx_mid.h, if it was ever on */
    int noms, mid_show; u32 fld_used, fld_n, fld_last;
    u64 st_mid[4];                      /* pictures in between, jumps, draws not found, draws that moved */
    struct ds cur;
    u32 vstride;                        /* the current draw's vertices */
    u32 vfirst, vcount;
    int in_draw; u32 op;
    struct gx_vert lv[2]; u32 ln;       /* lines being assembled */
    struct cpy cp[NCOPY];
    struct xfb xf[NXFB];
    GLuint pz_buf; float *pz;           /* the last picture's depth, for games that peek at it: on its way, and here */
    int pz_want, pz_at;                 /* pictures to go on keeping it for; 1 it's on its way, 2 it's here */
    u32 *pc; int pc_ok;                 /* the EFB's colours, for games that peek at them, and if they still are */
    struct cpy *last;                   /* the copy that was the last thing asked for */
    u32 clock, list;                    /* list: bumped each time the batches are drawn */
    u64 st_draws, st_batches, st_execs, st_copies, st_ramcopies, st_texup;
};

static struct gxgl *G(gc *g) { return (struct gxgl *)g->gl; }
static void gl_exec(gc *g);
static int mid_push(struct gxgl *l);
static void mid_drop(struct gxgl *l);
static void mid_note(gc *g, struct gxgl *l);
static void mid_free(struct gxgl *l);
static int mid_rec(const struct gxgl *l);
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

enum { G_PROG = GX_D_PROG, G_TEX = GX_D_TEX, G_UNI = GX_D_UNI };
const u8 gx_gl_cat[256] = {
    [0x00] = G_PROG, [0x06 ... 0x0E] = G_UNI, [0x10 ... 0x1F] = G_PROG, [0x20 ... 0x22] = G_UNI, [0x25 ... 0x26] = G_UNI,
    [0x27 ... 0x2F] = G_PROG, [0x30 ... 0x3F] = G_UNI, [0x40 ... 0x43] = G_PROG, [0x59] = G_UNI, [0x64 ... 0x66] = G_TEX,
    [0x80 ... 0xBF] = G_TEX, [0xC0 ... 0xDF] = G_PROG, [0xE0 ... 0xE7] = G_UNI, [0xE8] = G_PROG | G_UNI,
    [0xE9 ... 0xF0] = G_UNI, [0xF1 ... 0xFD] = G_PROG | G_UNI,
};

/* ── shaders ── */

static int compile(struct gxgl *l, GLuint sh, const char *src, char *err, int errlen) {
    struct glfn *f = &l->f;
    f->ShaderSource(sh, 1, &src, NULL);
    f->CompileShader(sh);
    GLint ok = 0;
    f->GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok && err && errlen > 0) { GLsizei n = 0; f->GetShaderInfoLog(sh, errlen - 1, &n, err); err[errlen - 1] = 0; }
    return ok;
}

static GLuint link2(struct gxgl *l, GLuint vs, GLuint fs, char *err, int errlen) {
    struct glfn *f = &l->f;
    GLuint p = f->CreateProgram();
    f->AttachShader(p, vs); f->AttachShader(p, fs);
    f->LinkProgram(p);
    GLint ok = 0;
    f->GetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        if (err && errlen > 0) { GLsizei n = 0; f->GetProgramInfoLog(p, errlen - 1, &n, err); err[errlen - 1] = 0; }
        f->DeleteProgram(p);
        return 0;
    }
    return p;
}

struct sb { char *p; size_t n, cap; };
static void add(struct sb *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void add(struct sb *s, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(s->p + s->n, s->cap - s->n, fmt, ap);
    va_end(ap);
    if (k > 0) { s->n += (size_t)k; if (s->n >= s->cap) s->n = s->cap - 1; }
}

static void make_vs(struct sb *s, int ntex) {
    add(s, "#version 330 core\nlayout(location=0) in vec4 p;\nlayout(location=1) in vec4 a0;\nlayout(location=2) in vec4 a1;\n");
    for (int i = 0; i < ntex; i++) add(s, "layout(location=%d) in vec3 at%d;\nout vec3 t%d;\n", 3 + i, i, i);
    add(s, "uniform vec4 F[%d];\nout vec4 c0;\nout vec4 c1;\ninvariant gl_Position;\nvoid main() {\n"
           "  vec4 q = vec4((p.x * F[0].x + p.w * F[1].x) / 320.0 - p.w, (p.y * F[0].y + p.w * F[1].y) / 264.0 - p.w,\n"
           "                (p.z * F[0].z + p.w * F[1].z) / 8388608.0 - p.w, p.w);\n"
           "  gl_Position = q;\n  gl_ClipDistance[0] = p.z + p.w;\n  gl_ClipDistance[1] = -p.z;\n  c0 = a0; c1 = a1;\n", NF);
    for (int i = 0; i < ntex; i++) add(s, "  t%d = at%d;\n", i, i);
    add(s, "}\n");
}

static const char *cinp(u32 v) {
    static const char *t[16] = { "r0.rgb", "r0.aaa", "r1.rgb", "r1.aaa", "r2.rgb", "r2.aaa", "r3.rgb", "r3.aaa", "tx.rgb", "tx.aaa",
                                 "rs.rgb", "rs.aaa", "ivec3(255)", "ivec3(128)", "k.rgb", "ivec3(0)" };
    return t[v & 15];
}
static const char *ainp(u32 v) {
    static const char *t[8] = { "r0.a", "r1.a", "r2.a", "r3.a", "tx.a", "rs.a", "k.a", "0" };
    return t[v & 7];
}

static void swz(char o[5], u32 tab) {
    for (int i = 0; i < 4; i++) o[i] = "rgba"[(tab >> (2 * i)) & 3];
    o[4] = 0;
}

/* One combiner, colour (n=3) or alpha (n=1): leaves the result in `dst` (already declared) */
static void combiner(struct sb *s, u32 env, int col, const char *dst) {
    const char *a, *b, *c, *d, *ty = col ? "ivec3" : "int";
    if (col) { a = cinp(env >> 12); b = cinp(env >> 8); c = cinp(env >> 4); d = cinp(env); }
    else { a = ainp(env >> 13); b = ainp(env >> 10); c = ainp(env >> 7); d = ainp(env >> 4); }
    u32 bias = (env >> 16) & 3, sub = (env >> 18) & 1, clampb = (env >> 19) & 1, scale = (env >> 20) & 3;
    if (bias == 3) {
        u32 op = scale << 1 | sub;
        const char *rel = sub ? "==" : ">";
        if (op >= 6 || !col) {
            if (op >= 6 && !col) add(s, "    %s = %s + ((((%s) & 255) %s ((%s) & 255)) ? ((%s) & 255) : 0);\n", dst, d, a, rel, b, c);
            else if (!col) {
                /* the colour inputs of the same stage decide */
                add(s, "    %s = %s + (cmpc ? ((%s) & 255) : 0);\n", dst, d, c);
            } else add(s, "    { bvec3 cv = %s((%s) & 255, (%s) & 255); %s = (%s) + ((%s) & 255) * ivec3(cv); }\n",
                       sub ? "equal" : "greaterThan", a, b, dst, d, c);
        } else add(s, "    %s = (%s) + (cmpc ? ((%s) & 255) : ivec3(0));\n", dst, d, c);
    } else {
        if (!strcmp(c, col ? "ivec3(0)" : "0")) add(s, "    %s = (%s) & 255;\n", dst, a);
        else add(s, "    { %s ia = (%s) & 255, ib = (%s) & 255, ic = (%s) & 255; %s = ((ia << 8) + (ib - ia) * (ic + (ic >> 7)) + 128) >> 8; }\n", ty, a, b, c, dst);
        static const char *bs[3] = { "", " + 128", " - 128" };
        add(s, "    %s = (%s) %c %s%s;\n", dst, d, sub ? '-' : '+', dst, bs[bias]);
        if (scale == 1) add(s, "    %s = %s << 1;\n", dst, dst);
        else if (scale == 2) add(s, "    %s = %s << 2;\n", dst, dst);
        else if (scale == 3) add(s, "    %s = %s >> 1;\n", dst, dst);
    }
    if (clampb) add(s, "    %s = clamp(%s, 0, 255);\n", dst, dst);
    else add(s, "    %s = clamp(%s, -1024, 1023);\n", dst, dst);
}

static void cmp_decl(struct sb *s, u32 cenv, u32 aenv) {
    u32 cop = (((cenv >> 20) & 3) << 1) | ((cenv >> 18) & 1), aop = (((aenv >> 20) & 3) << 1) | ((aenv >> 18) & 1);
    int ccmp = ((cenv >> 16) & 3) == 3 && cop < 6, acmp = ((aenv >> 16) & 3) == 3 && aop < 6;
    for (int i = 0; i < 2; i++) {
        if (!(i ? acmp : ccmp)) continue;
        u32 op = i ? aop : cop;
        add(s, "    { ivec3 ca = (%s) & 255, cb = (%s) & 255; ", cinp(cenv >> 12), cinp(cenv >> 8));
        const char *rel = (op & 1) ? "==" : ">";
        if (op < 2) add(s, "%s = ca.r %s cb.r; }\n", i ? "cmpa" : "cmpc0", rel);
        else if (op < 4) add(s, "%s = (ca.g << 8 | ca.r) %s (cb.g << 8 | cb.r); }\n", i ? "cmpa" : "cmpc0", rel);
        else add(s, "%s = (ca.b << 16 | ca.g << 8 | ca.r) %s (cb.b << 16 | cb.g << 8 | cb.r); }\n", i ? "cmpa" : "cmpc0", rel);
    }
}

static void acmp_expr(struct sb *s, u32 f, int ref) {
    static const char *rel[8] = { NULL, "<", "==", "<=", ">", "!=", ">=", NULL };
    if (f == 0) add(s, "false");
    else if (f == 7) add(s, "true");
    else add(s, "(o.a %s I[%d].%c)", rel[f], I_MISC, ref ? 'y' : 'x');
}

static void make_fs(struct sb *s, const struct pkey *k) {
    u32 maps = 0, coords = 0;
    for (int i = 0; i < k->ntev; i++) if ((k->ord[i] >> 6) & 1) { maps |= 1u << (k->ord[i] & 7); coords |= 1u << ((k->ord[i] >> 3) & 7); }
    for (int j = 0; j < k->nind; j++) { maps |= 1u << ((k->iref >> (6 * j)) & 7); coords |= 1u << ((k->iref >> (6 * j + 3)) & 7); }
    add(s, "#version 330 core\nin vec4 c0;\nin vec4 c1;\n");
    for (int i = 0; i < k->ntex; i++) add(s, "in vec3 t%d;\n", i);
    for (int m = 0; m < 8; m++) if (maps >> m & 1) add(s, "uniform sampler2D s%d;\n", m);
    add(s, "uniform ivec4 I[%d];\nuniform vec4 F[%d];\n", NI, NF);
    if (k->dual) add(s, "layout(location=0, index=0) out vec4 o0;\nlayout(location=0, index=1) out vec4 o1;\n");
    else add(s, "layout(location=0) out vec4 o0;\n");
    add(s, "void main() {\n  ivec4 ra = ivec4(c0 * 255.0 + 0.5), rb = ivec4(c1 * 255.0 + 0.5);\n");
    add(s, "  ivec4 r0 = I[0], r1 = I[1], r2 = I[2], r3 = I[3], tx = ivec4(255), rs = ivec4(0), k = ivec4(0), zt = ivec4(0);\n  bool cmpc0 = false, cmpa = false;\n");
    for (int i = 0; i < 8; i++) {
        if (!(coords >> i & 1)) continue;
        if (i < k->ntex) add(s, "  vec2 u%d = t%d.xy / (t%d.z == 0.0 ? 1.0 : t%d.z) * F[%d].xy;\n", i, i, i, i, F_TC + i);
        else add(s, "  vec2 u%d = vec2(0.0);\n", i);
    }
    for (int j = 0; j < k->nind; j++) {
        u32 m = (k->iref >> (6 * j)) & 7, c = (k->iref >> (6 * j + 3)) & 7;
        add(s, "  ivec3 in%d = ivec4(texture(s%u, u%u * F[%d].xy * F[%d].xy) * 255.0 + 0.5).abg;\n", j, m, c, F_IS + j, F_TM + (int)m);
    }
    if (k->nind) add(s, "  vec2 tp = vec2(0.0);\n");
    for (int i = 0; i < k->ntev; i++) {
        u32 ord = k->ord[i], ae = k->aenv[i], ce = k->cenv[i], ind = k->ind[i];
        u32 map = ord & 7, co = (ord >> 3) & 7, chan = (ord >> 7) & 7;
        int ten = (ord >> 6) & 1;
        char sw[5];
        add(s, "  {\n");
        if (ten) {
            char uv[16];
            snprintf(uv, sizeof uv, "u%u", co);
            if (ind) {
                static const int wr[8] = { 0, 256, 128, 64, 32, 16, -1, -1 };
                u32 js = ind & 3, fmt = (ind >> 2) & 3, bias = (ind >> 4) & 7, mtx = (ind >> 9) & 15, ws = (ind >> 13) & 7, wt = (ind >> 16) & 7;
                add(s, "    vec2 tc = %s;\n", uv);
                if (wr[ws] > 0) add(s, "    tc.x = mod(tc.x, %d.0);\n", wr[ws]); else if (wr[ws] < 0) add(s, "    tc.x = 0.0;\n");
                if (wr[wt] > 0) add(s, "    tc.y = mod(tc.y, %d.0);\n", wr[wt]); else if (wr[wt] < 0) add(s, "    tc.y = 0.0;\n");
                if ((mtx & 3) && js < k->nind) {
                    static const int msk[4] = { 255, 31, 15, 7 };
                    int bv = fmt == 0 ? -128 : 1, mi = (int)(mtx & 3) - 1;
                    add(s, "    vec3 ic = vec3((in%u & %d) + ivec3(%d, %d, %d));\n", js, msk[fmt], bias & 1 ? bv : 0, bias & 2 ? bv : 0, bias & 4 ? bv : 0);
                    if ((mtx >> 2) == 0) add(s, "    tc += vec2(dot(F[%d].xyz, ic), dot(F[%d].xyz, ic));\n", F_IM + mi * 2, F_IM + mi * 2 + 1);
                    else add(s, "    tc += %s * (ic.%c / 256.0) * F[%d].w;\n", uv, (mtx >> 2) == 1 ? 'x' : 'y', F_IM + mi * 2);
                }
                if ((ind >> 20) & 1) add(s, "    tc += tp;\n");
                add(s, "    tp = tc;\n");
                snprintf(uv, sizeof uv, "tc");
            }
            add(s, "    tx = ivec4(texture(s%u, %s * F[%d].xy) * 255.0 + 0.5);\n", map, uv, F_TM + (int)map);
            if (k->ztop) add(s, "    zt = tx;\n");
            swz(sw, (k->swap >> (8 * ((ae >> 2) & 3))) & 255);
            if (strcmp(sw, "rgba")) add(s, "    tx = tx.%s;\n", sw);
        }
        swz(sw, (k->swap >> (8 * (ae & 3))) & 255);
        add(s, "    rs = %s.%s;\n    k = I[%d];\n", chan == 0 ? "ra" : chan == 1 ? "rb" : "ivec4(0)", sw, I_K + i);
        cmp_decl(s, ce, ae);
        add(s, "    ivec3 cr; int ar; bool cmpc;\n    cmpc = cmpc0;\n");
        combiner(s, ce, 1, "cr");
        add(s, "    cmpc = cmpa;\n");
        combiner(s, ae, 0, "ar");
        add(s, "    r%u.rgb = cr; r%u.a = ar;\n  }\n", (ce >> 22) & 3, (ae >> 22) & 3);
    }
    /* what the last stage made, whichever register it went to; unclamped, it wraps (Lake
     * Hylia's glitter goes round past 255) */
    int lt = k->ntev - 1;
    add(s, "  ivec4 o = ivec4(r%u.rgb, r%u.a) & 255;\n", (k->cenv[lt] >> 22) & 3, (k->aenv[lt] >> 22) & 3);
    u32 c0 = k->atest & 7, c1 = (k->atest >> 3) & 7, op = (k->atest >> 6) & 3;
    if (!(c0 == 7 && c1 == 7 && op < 2) && !((c0 == 7 || c1 == 7) && op == 1)) {
        static const char *ops[4] = { "&&", "||", "!=", "==" };
        add(s, "  if (!(");
        acmp_expr(s, c0, 0);
        add(s, " %s ", ops[op]);
        acmp_expr(s, c1, 1);
        add(s, ")) discard;\n");
    }
    if (k->ztop || k->fog) add(s, "  int z = clamp(int(gl_FragCoord.z * 16777216.0), 0, 16777215);\n");
    if (k->ztop) {
        add(s, "  z = (%s + I[%d].w%s) & 0xFFFFFF;\n", k->zttype == 0 ? "zt.a" : k->zttype == 1 ? "(zt.a << 8 | zt.r)" : "(zt.r << 16 | zt.g << 8 | zt.b)",
            I_MISC, k->ztop == 1 ? " + z" : "");
        add(s, "  gl_FragDepth = float(z) / 16777216.0;\n");
    }
    if (k->fog) {
        if (k->ortho) add(s, "  float ze = F[%d].x * float(z) / 16777216.0;\n", F_FOG);
        else add(s, "  float ze = F[%d].x * 16777216.0 / max(F[%d].y - float(z >> I[%d].w), 1.0);\n", F_FOG, F_FOG, I_FOG);
        if (k->fogr) {                  /* thicker towards the sides: a factor every 32 dots from the middle */
            add(s, "  float fx = min(abs(gl_FragCoord.x * F[%d].w - F[%d].w) / 32.0, 9.99);\n  int fk = int(fx);\n", F_FOG, F_FR + 2);
            add(s, "  ze *= mix(F[%d + (fk >> 2)][fk & 3], F[%d + ((fk + 1) >> 2)][(fk + 1) & 3], fx - float(fk));\n", F_FR, F_FR);
        }
        add(s, "  float fg = clamp(ze - F[%d].z, 0.0, 1.0);\n", F_FOG);
        switch (k->fog) {
        case 4: add(s, "  fg = 1.0 - exp2(-8.0 * fg);\n"); break;
        case 5: add(s, "  fg = 1.0 - exp2(-8.0 * fg * fg);\n"); break;
        case 6: add(s, "  fg = exp2(-8.0 * (1.0 - fg));\n"); break;
        case 7: add(s, "  fg = exp2(-8.0 * (1.0 - fg) * (1.0 - fg));\n"); break;
        default: break;
        }
        add(s, "  int fi = int(fg * 256.0 + 0.5);\n  o.rgb = (o.rgb * (256 - fi) + I[%d].rgb * fi) >> 8;\n", I_FOG);
    }
    add(s, "  o0 = vec4(o) / 255.0;\n");
    if (k->dual) add(s, "  o1 = vec4(o0.a);\n");
    if (k->caon) add(s, "  o0.a = float(I[%d].z) / 255.0;\n", I_MISC);
    add(s, "}\n");
}

static struct prog *prog_get(gc *g, const struct pkey *k) {
    struct gxgl *l = G(g);
    u32 h = 2166136261u;
    const u8 *kb = (const u8 *)k;
    for (size_t i = 0; i < sizeof *k; i += 4) { u32 w; memcpy(&w, kb + i, 4); h = (h ^ w) * 16777619u; h ^= h >> 15; }
    h &= 255;
    for (struct prog *p = l->ph[h]; p; p = p->next) if (!memcmp(&p->k, k, sizeof *k)) return p;
    struct prog *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->k = *k;
    static char buf[65536];
    char err[512] = "";
    struct sb s = { buf, 0, sizeof buf };
    struct glfn *f = &l->f;
    if (!l->vs[k->ntex]) {
        make_vs(&s, k->ntex);
        l->vs[k->ntex] = f->CreateShader(GL_VERTEX_SHADER);
        if (!compile(l, l->vs[k->ntex], buf, err, sizeof err)) gc_log(g, "gl: vertex shader: %s", err);
        s.n = 0;
    }
    make_fs(&s, k);
    GLuint fs = f->CreateShader(GL_FRAGMENT_SHADER);
    if (!compile(l, fs, buf, err, sizeof err)) { gc_log(g, "gl: fragment shader: %s\n%s", err, buf); if (getenv("GC_GL_LOG")) fprintf(stderr, "%s\n%s\n", err, buf); }
    else p->id = link2(l, l->vs[k->ntex], fs, err, sizeof err);
    if (!p->id) gc_log(g, "gl: shader link: %s", err);
    f->DeleteShader(fs);
    if (p->id) {
        f->UseProgram(p->id);
        p->ui = f->GetUniformLocation(p->id, "I");
        p->uf = f->GetUniformLocation(p->id, "F");
        for (int m = 0; m < 8; m++) {
            char nm[4] = { 's', (char)('0' + m), 0, 0 };
            GLint u = f->GetUniformLocation(p->id, nm);
            if (u >= 0) f->Uniform1i(u, m);
        }
    }
    p->next = l->ph[h];
    l->ph[h] = p;
    l->nprog++;
    return p;
}

/* ── textures ── */

static GLuint sampler_get(struct gxgl *l, u32 m0, u32 m1, int mips, int nearest_ok) {
    u32 k0 = (m0 & 0x1FFFF) | (mips ? 1u << 20 : 0) | (nearest_ok ? 1u << 21 : 0) | (u32)l->aniso << 22, k1 = m1 & 0xFFFF;
    if (!mips) { k0 &= ~(0xFFu << 9); k1 = 0; }
    for (int i = 0; i < l->nsmp; i++) if (l->smp[i].k0 == k0 && l->smp[i].k1 == k1) return l->smp[i].id;
    struct glfn *f = &l->f;
    if (l->nsmp == NSAMP) { f->DeleteSamplers(1, &l->smp[NSAMP - 1].id); l->nsmp--; }
    GLuint id;
    f->GenSamplers(1, &id);
    static const GLint wr[4] = { GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT, GL_REPEAT };
    f->SamplerParameteri(id, GL_TEXTURE_WRAP_S, wr[m0 & 3]);
    f->SamplerParameteri(id, GL_TEXTURE_WRAP_T, wr[(m0 >> 2) & 3]);
    f->SamplerParameteri(id, GL_TEXTURE_MAG_FILTER, (m0 >> 4) & 1 ? GL_LINEAR : GL_NEAREST);
    u32 mf = (m0 >> 5) & 7;
    GLint mn = mf >= 4 ? GL_LINEAR : GL_NEAREST;
    if (mips) {
        if ((mf & 3) == 1) mn = mf >= 4 ? 0x2701 : 0x2700;
        else if ((mf & 3) == 2) mn = mf >= 4 ? 0x2703 : 0x2702;
        f->SamplerParameterf(id, GL_TEXTURE_LOD_BIAS, (float)(s8)((m0 >> 9) & 255) / 32.0f);
        f->SamplerParameterf(id, GL_TEXTURE_MIN_LOD, (float)(m1 & 255) / 16.0f);
        f->SamplerParameterf(id, GL_TEXTURE_MAX_LOD, (float)((m1 >> 8) & 255) / 16.0f);
    }
    f->SamplerParameteri(id, GL_TEXTURE_MIN_FILTER, mn);
    if (mips && mf >= 4 && l->aniso > 1) f->SamplerParameterf(id, GL_TEXTURE_MAX_ANISOTROPY, (float)l->aniso);
    l->smp[l->nsmp].k0 = k0; l->smp[l->nsmp].k1 = k1; l->smp[l->nsmp].id = id;
    l->nsmp++;
    return id;
}

static int pages_clean(gc *g, u32 p0, u32 p1, u32 built) {
    for (u32 p = p0; p <= p1; p++) if (g->pgstamp[p] >= built) return 0;
    return 1;
}

/* The pages that decide whether a range of memory was written to: the whole ones inside it,
 * or all it touches if there are none */
static void page_range(u32 a, u32 n, u32 *p0, u32 *p1) {
    u32 lo = (a + 4095) >> 12, hi = (a + n) >> 12;
    if (hi > lo) { *p0 = lo; *p1 = hi - 1; }
    else { *p0 = a >> 12; *p1 = (a + n - 1) >> 12; }
    if (*p1 >= (MEM1_SIZE >> 12)) *p1 = (MEM1_SIZE >> 12) - 1;
    if (*p0 > *p1) *p0 = *p1;
}

static void blocks(u32 fmt, u32 *bw, u32 *bh, u32 *by) {
    *bw = *bh = 4; *by = 32;
    switch (fmt) {
    case 0: case 8: case 14: *bw = *bh = 8; break;
    case 1: case 2: case 9: *bw = 8; break;
    case 6: *by = 64; break;
    default: break;
    }
}

/* Writes a copy's picture to the console's memory, in the format the game asked for */
static void copy_to_ram(gc *g, struct cpy *c) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    if (c->in_ram) return;
    c->in_ram = 1;
    gl_exec(g);
    l->st_ramcopies++;
    u8 *px = malloc((size_t)c->tw * (size_t)c->th * 4);
    if (!px) return;
    f->BindFramebuffer(GL_FRAMEBUFFER, c->fbo);
    f->PixelStorei(GL_PACK_ALIGNMENT, 4);
    f->ReadPixels(0, 0, c->tw, c->th, GL_RGBA, GL_UNSIGNED_BYTE, px);
    u32 bw, bh, by;
    blocks(c->fmt, &bw, &bh, &by);
    u32 bx = (c->w + bw - 1) / bw, byn = (c->h + bh - 1) / bh;
    for (u32 j = 0; j < byn; j++) for (u32 i = 0; i < bx; i++) {
        u32 a = c->addr + j * c->stride + i * by;
        if (a + by > MEM1_SIZE) continue;
        u8 *o = g->mem1 + a;
        gc_dirty(g, a, by);
        for (u32 py = 0; py < bh; py++) for (u32 pxx = 0; pxx < bw; pxx++) {
            u32 tx = i * bw + pxx, ty = j * bh + py;
            if (tx >= c->w) tx = c->w - 1;
            if (ty >= c->h) ty = c->h - 1;
            const u8 *p = px + ((size_t)(ty * (u32)l->scale) * (size_t)c->tw + tx * (u32)l->scale) * 4;
            u32 k = py * bw + pxx, r = p[0], gg = p[1], b = p[2], al = p[3];
            switch (c->fmt) {
            case 0: o[k >> 1] = (u8)((k & 1) ? ((o[k >> 1] & 0xF0) | (r >> 4)) : ((r & 0xF0) | (o[k >> 1] & 15))); break;
            case 1: o[k] = (u8)r; break;
            case 2: o[k] = (u8)((al & 0xF0) | (r >> 4)); break;
            case 3: o[k * 2] = (u8)al; o[k * 2 + 1] = (u8)r; break;
            case 4: wbe16(o + k * 2, (u16)((r >> 3) << 11 | (gg >> 2) << 5 | (b >> 3))); break;
            case 5:
                if (al >= 0xE0) wbe16(o + k * 2, (u16)(0x8000 | (r >> 3) << 10 | (gg >> 3) << 5 | (b >> 3)));
                else wbe16(o + k * 2, (u16)((al >> 5) << 12 | (r >> 4) << 8 | (gg >> 4) << 4 | (b >> 4)));
                break;
            default: o[k * 2] = (u8)al; o[k * 2 + 1] = (u8)r; o[32 + k * 2] = (u8)gg; o[32 + k * 2 + 1] = (u8)b; break;
            }
        }
    }
    free(px);
    c->built = ++g->epoch;
}

/* The EFB copy this texture map shows, or NULL. Copies it covers in some other shape are put in memory. */
static struct cpy *copy_for(gc *g, const struct gx_tmap *t, u32 bytes) {
    struct gxgl *l = G(g);
    struct cpy *hit = NULL;
    for (int i = 0; i < NCOPY; i++) {
        struct cpy *c = &l->cp[i];
        if (!c->live || c->addr >= t->addr + bytes || c->addr + c->bytes <= t->addr) continue;
        if (!pages_clean(g, c->p0, c->p1, c->built)) { c->live = 0; continue; }
        if (c->addr == t->addr && c->fmt == t->fmt && t->nlev == 1) {
            u32 bw, bh, by;
            blocks(t->fmt, &bw, &bh, &by);
            if ((t->w + bw - 1) / bw * by == c->stride && (t->h + bh - 1) / bh <= (c->h + bh - 1) / bh) { hit = c; continue; }
        }
        copy_to_ram(g, c);
    }
    return hit;
}

static void tex_upload(gc *g, struct gx_texent *e) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    if (e->gl_tex && l->nb) gl_exec(g);   /* batches still to be drawn use the old picture */
    if (!e->gl_tex) f->GenTextures(1, &e->gl_tex);
    f->ActiveTexture(GL_TEXTURE0 + 8);
    f->BindTexture(GL_TEXTURE_2D, e->gl_tex);
    f->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (u32 i = 0; i < e->nlev && i < 12; i++)
        f->TexImage2D(GL_TEXTURE_2D, (GLint)i, GL_RGBA8, (GLsizei)e->lw[i], (GLsizei)e->lh[i], 0, GL_RGBA, GL_UNSIGNED_BYTE, e->lv[i]);
    f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint)e->nlev - 1);
    f->ActiveTexture(GL_TEXTURE0);
    e->gl_built = e->built;
    l->st_texup++;
}

static void tex_bind(gc *g, struct ds *d, int m) {
    struct gxgl *l = G(g);
    struct gx_state *x = &g->gx;
    struct gx_tmap t;
    gx_tmap_get(g, m, &t);
    u32 m0 = m < 4 ? x->bp[0x80 + m] : x->bp[0xA0 + m - 4], m1 = m < 4 ? x->bp[0x84 + m] : x->bp[0xA4 + m - 4];
    u32 bw, bh, by;
    blocks(t.fmt, &bw, &bh, &by);
    u32 bytes = (t.w + bw - 1) / bw * ((t.h + bh - 1) / bh) * by;
    float w = (float)t.w, h = (float)t.h;
    struct cpy *c = copy_for(g, &t, bytes);
    if (c) {
        c->used = ++l->clock;
        d->tex[m] = c->tex;
        w = (float)c->w; h = (float)c->h;
        d->samp[m] = sampler_get(l, m0, m1, 0, 0);
    } else {
        struct gx_texent *e = gx_tex_get(g, &t);
        if (!e) { d->tex[m] = 0; d->samp[m] = 0; }
        else {
            if (!e->gl_tex || e->gl_built != e->built) tex_upload(g, e);
            d->tex[m] = e->gl_tex;
            d->samp[m] = sampler_get(l, m0, m1, e->nlev > 1, 0);
        }
    }
    d->F[F_TM + m][0] = 1.0f / w; d->F[F_TM + m][1] = 1.0f / h;
}

/* ── the draw state, from the registers ── */

static float xff(u32 v) { float f; memcpy(&f, &v, 4); return f; }

static u16 gl_factor(u32 v, int dst, int has_alpha, int dual) {
    switch (v) {
    case 0: return GL_ZERO;
    case 1: return GL_ONE;
    case 2: return dst ? GL_SRC_COLOR : GL_DST_COLOR;
    case 3: return dst ? GL_ONE_MINUS_SRC_COLOR : GL_ONE_MINUS_DST_COLOR;
    case 4: return dual ? GL_SRC1_ALPHA : GL_SRC_ALPHA;
    case 5: return dual ? GL_ONE_MINUS_SRC1_ALPHA : GL_ONE_MINUS_SRC_ALPHA;
    case 6: return has_alpha ? GL_DST_ALPHA : GL_ONE;
    default: return has_alpha ? GL_ONE_MINUS_DST_ALPHA : GL_ZERO;
    }
}

static int s11(u32 v) { v &= 0x7FF; return v & 0x400 ? (int)v - 0x800 : (int)v; }

static void state_refresh(gc *g) {
    struct gxgl *l = G(g);
    struct gx_state *x = &g->gx;
    struct ds *d = &l->cur;
    u32 dirty = g->gx_dirty;
    g->gx_dirty = 0;
    if (dirty & G_PROG) {
        struct pkey k;
        memset(&k, 0, sizeof k);
        u32 gm = x->bp[0], cm = x->bp[0x41], zm = x->bp[0x40], pf = x->bp[0x43] & 7;
        k.ntex = (u8)(gm & 15);
        if (k.ntex > 8) k.ntex = 8;
        k.ntev = (u8)(((gm >> 10) & 15) + 1);
        u32 nind = (gm >> 16) & 7, maps = 0, used = 0;
        if (nind > 4) nind = 4;
        for (int i = 0; i < k.ntev; i++) {
            u32 ro = x->bp[0x28 + (i >> 1)];
            if (i & 1) ro >>= 12;
            ro &= 0x3FF;
            if (!((ro >> 6) & 1)) ro &= ~0x7Fu;
            else {
                maps |= 1u << (ro & 7);
                u32 ind = x->bp[0x10 + i] & 0x1FFFFF & ~(3u << 7);
                if (nind && (ind & ~0x7Fu)) { k.ind[i] = ind; if ((ind >> 9) & 3) used = 1; }
            }
            if (((ro >> 7) & 7) > 1) ro |= 7u << 7;
            k.ord[i] = ro;
            k.cenv[i] = x->bp[0xC0 + 2 * i];
            k.aenv[i] = x->bp[0xC1 + 2 * i];
        }
        (void)used;
        k.nind = (u8)nind;
        if (nind) {
            k.iref = x->bp[0x27] & ((1u << (6 * nind)) - 1);
            for (u32 j = 0; j < nind; j++) maps |= 1u << ((k.iref >> (6 * j)) & 7);
        }
        for (int s = 0; s < 4; s++) k.swap |= ((x->bp[0xF6 + 2 * s] & 15) | (x->bp[0xF7 + 2 * s] & 15) << 4) << (8 * s);
        k.atest = (x->bp[0xF3] >> 16) & 0xFF;
        k.fog = (u8)((x->bp[0xF1] >> 21) & 7);
        if (k.fog < 2) k.fog = 0;
        k.ortho = k.fog ? (u8)((x->bp[0xF1] >> 20) & 1) : 0;
        k.fogr = k.fog && (x->bp[0xE8] & 0x400);
        d->zen = zm & 1; d->zfunc = (u8)((zm >> 1) & 7); d->zupd = (u8)((zm >> 4) & 1);
        k.ztop = (u8)((x->bp[0xF5] >> 2) & 3);
        if (!d->zen || k.ztop == 3) k.ztop = 0;
        if (k.ztop) k.zttype = (u8)(x->bp[0xF5] & 3);
        int has_a = pf == 1;
        d->cupd = (cm >> 3) & 1; d->aupd = (u8)(((cm >> 4) & 1) && has_a);
        d->logic = !(cm & 1) && ((cm >> 1) & 1);
        d->lop = d->logic ? (u8)((cm >> 12) & 15) : 0;
        d->sub = (cm >> 11) & 1;
        d->blend = (cm & 1) || d->sub;
        int caon = (x->bp[0x42] >> 8) & 1 && d->aupd;
        u32 sf = (cm >> 8) & 7, df = (cm >> 5) & 7;
        int dual = caon && d->blend && !d->sub && (sf == 4 || sf == 5 || df == 4 || df == 5);
        k.caon = (u8)caon; k.dual = (u8)dual;
        if (d->sub) { d->bs = d->as = GL_ONE; d->bd = d->ad = GL_ONE; }
        else if (d->blend) {
            d->bs = gl_factor(sf, 0, has_a, dual); d->bd = gl_factor(df, 1, has_a, dual);
            if (caon) { d->as = GL_ONE; d->ad = GL_ZERO; } else { d->as = d->bs; d->ad = d->bd; }
        } else { d->bs = d->as = GL_ONE; d->bd = d->ad = GL_ZERO; }
        d->cull = (u8)((gm >> 14) & 3);
        d->ntex = k.ntex;
        if (maps != d->mapmask) {
            for (int m = 0; m < 8; m++) if (!(maps >> m & 1)) { d->tex[m] = d->samp[m] = 0; d->F[F_TM + m][0] = d->F[F_TM + m][1] = 0; }
            d->mapmask = maps;
            dirty |= G_TEX;
        }
        d->p = prog_get(g, &k);
        dirty |= G_UNI;
    }
    if (dirty & G_TEX) for (int m = 0; m < 8; m++) if (d->mapmask >> m & 1) tex_bind(g, d, m);
    if (dirty & G_UNI) {
        u32 off = x->bp[0x59];
        int ox = off ? (int)(off & 0x3FF) * 2 : 342, oy = off ? (int)((off >> 10) & 0x3FF) * 2 : 342;
        u32 tl = x->bp[0x20], br = x->bp[0x21];
        int x0 = (int)((tl >> 12) & 0x7FF) - ox, y0 = (int)(tl & 0x7FF) - oy, x1 = (int)((br >> 12) & 0x7FF) - ox, y1 = (int)(br & 0x7FF) - oy;
        int wide = g->wide ? g->half_w / 3 : 0;                     /* (what squeeze() then brings into the picture) */
        x0 = clampi(x0, -wide, GX_EFB_W); y0 = clampi(y0, 0, GX_EFB_H); x1 = clampi(x1 + 1, x0, GX_EFB_W + wide); y1 = clampi(y1 + 1, y0, GX_EFB_H);
        d->sc[0] = (s16)x0; d->sc[1] = (s16)y0; d->sc[2] = (s16)(x1 - x0); d->sc[3] = (s16)(y1 - y0);
        for (int i = 0; i < 3; i++) { d->F[F_VPS][i] = xff(x->xfreg[0x1A + i]); d->F[F_VPO][i] = xff(x->xfreg[0x1D + i]); }
        d->F[F_VPO][0] -= (float)ox; d->F[F_VPO][1] -= (float)oy;
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) d->I[I_REG + r][c] = x->tevreg[r][c];
        int ntev = (int)((x->bp[0] >> 10) & 15) + 1;
        for (int i = 0; i < 16; i++) {
            if (i >= ntev) { memset(d->I[I_K + i], 0, 16); continue; }
            static const int kf[8] = { 255, 224, 192, 160, 128, 96, 64, 32 };
            u32 ks = x->bp[0xF6 + (i >> 1)], kc = (ks >> (i & 1 ? 14 : 4)) & 31, ka = (ks >> (i & 1 ? 19 : 9)) & 31;
            for (int c = 0; c < 3; c++)
                d->I[I_K + i][c] = kc < 8 ? kf[kc] : kc < 12 ? 255 : kc < 16 ? x->tevk[kc - 12][c] : x->tevk[(kc - 16) & 3][(kc - 16) >> 2];
            d->I[I_K + i][3] = ka < 8 ? kf[ka] : ka < 16 ? 255 : x->tevk[(ka - 16) & 3][(ka - 16) >> 2];
        }
        d->I[I_MISC][0] = (int)(x->bp[0xF3] & 255); d->I[I_MISC][1] = (int)((x->bp[0xF3] >> 8) & 255);
        d->I[I_MISC][2] = (int)(x->bp[0x42] & 255); d->I[I_MISC][3] = (int)(x->bp[0xF4] & 0xFFFFFF);
        if (d->p && d->p->k.fog) {
            u32 a = x->bp[0xEE], c = x->bp[0xF1];
            d->F[F_FOG][0] = xff((a >> 19 & 1) << 31 | (a >> 11 & 255) << 23 | (a & 0x7FF) << 12);
            d->F[F_FOG][1] = (float)(x->bp[0xEF] & 0xFFFFFF);
            d->F[F_FOG][2] = xff((c >> 19 & 1) << 31 | (c >> 11 & 255) << 23 | (c & 0x7FF) << 12);
            u32 fc = x->bp[0xF2];
            d->I[I_FOG][0] = (int)(fc >> 16 & 255); d->I[I_FOG][1] = (int)(fc >> 8 & 255); d->I[I_FOG][2] = (int)(fc & 255);
            d->I[I_FOG][3] = (int)(x->bp[0xF0] & 31);
        } else { memset(d->F[F_FOG], 0, 16); memset(d->I[I_FOG], 0, 16); }
        for (int i = 0; i < 8; i++) {
            d->F[F_TC + i][0] = i < d->ntex ? (float)(x->bp[0x30 + 2 * i] & 0xFFFF) + 1 : 0;
            d->F[F_TC + i][1] = i < d->ntex ? (float)(x->bp[0x31 + 2 * i] & 0xFFFF) + 1 : 0;
        }
        int nind = d->p ? d->p->k.nind : 0;
        memset(d->F[F_IM], 0, (NF - F_IM) * 16);
        if (nind) {
            for (int m = 0; m < 3; m++) {
                u32 r0 = x->bp[6 + 3 * m], r1 = x->bp[7 + 3 * m], r2 = x->bp[8 + 3 * m];
                int sc = (int)((r0 >> 22) & 3) | (int)((r1 >> 22) & 3) << 2 | (int)((r2 >> 22) & 3) << 4;
                float k = ldexpf(1.0f, sc - 17);
                u32 r[3] = { r0, r1, r2 };
                for (int c = 0; c < 3; c++) {
                    d->F[F_IM + 2 * m][c] = (float)s11(r[c]) / 1024.0f * k;
                    d->F[F_IM + 2 * m + 1][c] = (float)s11(r[c] >> 11) / 1024.0f * k;
                }
                d->F[F_IM + 2 * m][3] = k;
            }
            for (int j = 0; j < 4; j++) {
                u32 v = x->bp[0x25 + (j >> 1)] >> (8 * (j & 1));
                d->F[F_IS + j][0] = 1.0f / (float)(1 << (v & 15));
                d->F[F_IS + j][1] = 1.0f / (float)(1 << ((v >> 4) & 15));
            }
        }
        if (d->p && d->p->k.fogr) {
            d->F[F_FOG][3] = 1.0f / (float)l->scale;
            d->F[F_FR][0] = 1;
            for (int i = 0; i < 10; i++)
                d->F[F_FR + ((i + 1) >> 2)][(i + 1) & 3] = (float)((x->bp[0xE9 + (i >> 1)] >> (i & 1 ? 12 : 0)) & 0xFFF) / 256.0f;
            d->F[F_FR + 2][3] = (float)((int)(x->bp[0xE8] & 0x3FF) - 342);
        }
    }
}

/* ── drawing ── */

static void apply(struct gxgl *l, const struct ds *d, const struct ds *o) {
    struct glfn *f = &l->f;
    int s = l->scale;
    struct prog *p = d->p;
    if (!o || o->p != p) f->UseProgram(p->id);
    if (!p->have || memcmp(p->I, d->I, sizeof d->I)) { f->Uniform4iv(p->ui, NI, d->I[0]); memcpy(p->I, d->I, sizeof d->I); }
    if (!p->have || memcmp(p->F, d->F, sizeof d->F)) { f->Uniform4fv(p->uf, NF, d->F[0]); memcpy(p->F, d->F, sizeof d->F); }
    p->have = 1;
    for (int m = 0; m < 8; m++) {
        if (!(d->mapmask >> m & 1)) continue;
        if (!o || o->tex[m] != d->tex[m]) { f->ActiveTexture(GL_TEXTURE0 + (GLenum)m); f->BindTexture(GL_TEXTURE_2D, d->tex[m]); }
        if (!o || o->samp[m] != d->samp[m]) f->BindSampler((GLuint)m, d->samp[m]);
    }
    if (!o || o->ntex != d->ntex) f->BindVertexArray(l->vao[d->ntex]);
    if (!o || memcmp(o->sc, d->sc, sizeof d->sc)) f->Scissor(d->sc[0] * s, d->sc[1] * s, d->sc[2] * s, d->sc[3] * s);
    if (!o || o->cull != d->cull) {
        if (!d->cull) f->Disable(GL_CULL_FACE);
        else { f->Enable(GL_CULL_FACE); f->CullFace(d->cull == 1 ? GL_BACK : d->cull == 2 ? GL_FRONT : GL_FRONT_AND_BACK); }
    }
    if (!o || o->zen != d->zen || o->zfunc != d->zfunc || o->zupd != d->zupd) {
        if (d->zen) f->Enable(GL_DEPTH_TEST); else f->Disable(GL_DEPTH_TEST);
        f->DepthFunc(GL_NEVER + d->zfunc);
        f->DepthMask(d->zupd);
    }
    if (!o || o->cupd != d->cupd || o->aupd != d->aupd) f->ColorMask(d->cupd, d->cupd, d->cupd, d->aupd);
    if (!o || o->blend != d->blend || o->sub != d->sub || o->bs != d->bs || o->bd != d->bd || o->as != d->as || o->ad != d->ad) {
        if (d->blend) f->Enable(GL_BLEND); else f->Disable(GL_BLEND);
        f->BlendFuncSeparate(d->bs, d->bd, d->as, d->ad);
        GLenum eq = d->sub ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD;
        f->BlendEquationSeparate(eq, eq);
    }
    if (!o || o->logic != d->logic || o->lop != d->lop) {
        if (d->logic) { f->Enable(GL_COLOR_LOGIC_OP); f->LogicOp(GL_CLEAR + d->lop); } else f->Disable(GL_COLOR_LOGIC_OP);
    }
}

static GLuint draw_fbo(const struct gxgl *l) { return l->msaa ? l->mefb : l->efb; }

/* With anti-aliasing: brings a part of the EFB (in its own pixels) up to date for reading */
static void resolve(struct gxgl *l, int x, int y, int w, int h, int depth) {
    struct glfn *f = &l->f;
    if (!l->msaa) return;
    int x1 = clampi(x + w, 0, GX_EFB_W) * l->scale, y1 = clampi(y + h, 0, GX_EFB_H) * l->scale;
    x = clampi(x, 0, GX_EFB_W) * l->scale; y = clampi(y, 0, GX_EFB_H) * l->scale;
    if (x1 <= x || y1 <= y) return;
    f->BindFramebuffer(GL_READ_FRAMEBUFFER, l->mefb);
    f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, l->efb);
    f->BlitFramebuffer(x, y, x1, y1, x, y, x1, y1, (GLbitfield)(GL_COLOR_BUFFER_BIT | (depth ? GL_DEPTH_BUFFER_BIT : 0)), GL_NEAREST);
}

/* GL state for anything that isn't a batch: plain quads, clears, blits */
static void plain(struct gxgl *l) {
    struct glfn *f = &l->f;
    f->Disable(GL_SCISSOR_TEST); f->Disable(GL_DEPTH_TEST); f->Disable(GL_CULL_FACE); f->Disable(GL_BLEND); f->Disable(GL_COLOR_LOGIC_OP);
    f->Disable(GL_CLIP_DISTANCE0); f->Disable(GL_CLIP_DISTANCE0 + 1); f->Disable(GL_DEPTH_CLAMP);
    f->ColorMask(1, 1, 1, 1);
    f->DepthMask(1);
    f->BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
}

static void draw_list(struct gxgl *l, const u8 *vb, u32 vb_n, const u32 *ib, u32 ib_n, const struct batch *bs, int nb) {
    struct glfn *f = &l->f;
    f->BindFramebuffer(GL_FRAMEBUFFER, draw_fbo(l));
    f->Viewport(0, 0, GX_EFB_W * l->scale, GX_EFB_H * l->scale);
    f->Enable(GL_SCISSOR_TEST); f->Enable(GL_DEPTH_CLAMP); f->Enable(GL_CLIP_DISTANCE0); f->Enable(GL_CLIP_DISTANCE0 + 1);
    f->Disable(GL_DITHER);
    f->FrontFace(GL_CCW);
    f->BindVertexArray(0);
    f->BindBuffer(GL_ARRAY_BUFFER, l->vbo);
    f->BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)vb_n, vb, GL_STREAM_DRAW);
    f->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, l->ibo);
    f->BufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)ib_n * 4, ib, GL_STREAM_DRAW);
    const struct ds *o = NULL;
    for (int i = 0; i < nb; i++) {
        const struct batch *b = &bs[i];
        if (!b->s.p || !b->s.p->id || !b->count) continue;
        apply(l, &b->s, o);
        o = &b->s;
        f->DrawElements(GL_TRIANGLES, (GLsizei)b->count, GL_UNSIGNED_INT, (const void *)((size_t)b->first * 4));
    }
    for (int m = 0; m < 8; m++) f->BindSampler((GLuint)m, 0);
    f->ActiveTexture(GL_TEXTURE0);
    f->BindVertexArray(0);
    plain(l);
}

/* Draws every batch so far into the EFB */
static void gl_exec(gc *g) {
    struct gxgl *l = G(g);
    l->list++;
    if (!l->nb) return;
    l->st_execs++;
    l->st_batches += (u64)l->nb;
    draw_list(l, l->vb, l->vb_n, l->ib, l->ib_n, l->b, l->nb);
    const u8 *from = l->vb + l->vfirst * l->vstride;    /* the vertices of a draw that isn't finished are kept */
    u32 n = l->in_draw ? l->vcount * l->vstride : 0;
    if (l->mid && (!mid_rec(l) || l->in_draw || !mid_push(l)) && (mid_rec(l) || l->vb != l->vb0)) mid_drop(l);
    if (n) memmove(l->vb, from, n);
    l->vfirst = 0; l->vb_n = n; l->ib_n = 0;
    l->nb = 0;
}

void gx_gl_begin(gc *g, u32 op, u32 count) {
    struct gxgl *l = G(g);
    l->pc_ok = 0;
    l->last = NULL;
    if (g->gx_dirty) state_refresh(g);
    l->op = op & 0xF8;
    l->in_draw = 0;
    u32 st = 24 + 12u * l->cur.ntex;
    u32 need = count * (l->op >= 0xA8 ? 4u : 1u) * st;
    for (int i = 0; i < 2; i++) {
        u32 vt = (u32)(l->vb - l->vb0), it = (u32)(l->ib - l->ib0);     /* what's being kept (gx_mid.h) */
        int full = vt + l->vb_n + need + st > VB_CAP || it + l->ib_n + count * 6 > IB_CAP || (int)(l->b - l->b0) + l->nb >= NBATCH - 1;
        if (i ? full : full || l->vb_n > VB_SOFT) { if (i) mid_drop(l); else gl_exec(g); }
    }
    l->vstride = st;
    l->vfirst = (l->vb_n + st - 1) / st;
    l->vcount = 0;
    l->vb_n = l->vfirst * st;
    l->in_draw = 1;
    l->ln = 0;
    l->st_draws++;
}

static inline u32 pack_col(const float *c) {
    return (u32)(int)(c[0] + 0.5f) | (u32)(int)(c[1] + 0.5f) << 8 | (u32)(int)(c[2] + 0.5f) << 16 | (u32)(int)(c[3] + 0.5f) << 24;
}

static inline void put(struct gxgl *l, const struct gx_vert *v) {
    u8 *o = l->vb + l->vb_n;
    memcpy(o, &v->x, 16);
    u32 c[2] = { pack_col(v->c[0]), pack_col(v->c[1]) };
    memcpy(o + 16, c, 8);
    memcpy(o + 24, v->t, 12u * l->cur.ntex);
    l->vb_n += l->vstride;
    l->vcount++;
}

/* Lines and points are quads on the screen, their width in EFB pixels */
static void put_quad(gc *g, const struct gx_vert *a, const struct gx_vert *b, int point) {
    struct gxgl *l = G(g);
    u32 ws = g->gx.bp[0x22];
    float hw = (float)(point ? (ws >> 8) & 255 : ws & 255) / 12.0f;
    if (hw < 0.5f) hw = 0.5f;
    float sx = l->cur.F[F_VPS][0], sy = l->cur.F[F_VPS][1];
    if (a->w <= 0 || b->w <= 0 || sx == 0 || sy == 0) return;
    struct gx_vert q[4] = { *a, *a, *b, *b };
    if (point) {
        for (int i = 0; i < 4; i++) {
            q[i].x += ((i & 1) ? hw : -hw) * a->w / sx;
            q[i].y += ((i & 2) ? hw : -hw) * a->w / sy;
        }
    } else {
        float dx = fabsf(b->x / b->w * sx - a->x / a->w * sx), dy = fabsf(b->y / b->w * sy - a->y / a->w * sy);
        for (int i = 0; i < 4; i++) {
            float o = (i & 1) ? hw : -hw;
            if (dx >= dy) q[i].y += o * q[i].w / sy; else q[i].x += o * q[i].w / sx;
        }
    }
    u32 n = l->vfirst + l->vcount;
    for (int i = 0; i < 4; i++) put(l, &q[i]);
    u32 ix[6] = { n, n + 1, n + 2, n + 2, n + 1, n + 3 };
    memcpy(l->ib + l->ib_n, ix, sizeof ix);
    l->ib_n += 6;
}

void gx_gl_vert(gc *g, const struct gx_vert *v) {
    struct gxgl *l = G(g);
    if (!l->in_draw) return;
    if (l->op < 0xA8) { put(l, v); return; }
    if (l->op == 0xB8) { put_quad(g, v, v, 1); return; }
    if (l->ln == 0) { l->lv[0] = *v; l->ln = 1; return; }
    put_quad(g, &l->lv[0], v, 0);
    if (l->op == 0xB0) l->lv[0] = *v; else l->ln = 0;
}

/* 16:9 (tp_enh.c): the world already has its shape; what's flat, and 3D drawn for a menu, is
 * squeezed to the middle three quarters. Not what covers the whole width (fades, the
 * picture drawn over itself), and not what's drawn to be copied (its viewport is smaller).
 * A tall plain block that starts at the screen's edge (the black round the Hawkeye) still does;
 * the thin bars of the meters, moved out past that edge by tp_enh.c, are squeezed with the rest. */
static void squeeze(gc *g, struct gxgl *l) {
    const struct gx_state *x = &g->gx;
    int half = g->half_w;
    if (l->cur.F[F_VPS][0] != half || !l->vcount) return;
    u8 *v = l->vb + l->vfirst * l->vstride;
    float p;
    int fill = 0;
    float edge = 0.999f;
    if (x->xfreg[0x26]) {
        if (xff(x->xfreg[0x20]) > 0.1f) return;         /* not in screen units: the glow, which is drawn in pieces */
        float lo = 2, hi = -2, top = -2, bot = 2, y;
        for (u32 i = 0; i < l->vcount; i++) {
            memcpy(&p, v + i * l->vstride, 4);
            if (p < lo) lo = p;
            if (p > hi) hi = p;
            memcpy(&y, v + i * l->vstride + 4, 4);
            if (y > top) top = y;
            if (y < bot) bot = y;
        }
        if (lo <= -0.99f && hi >= 0.99f) {
            /* but a picture that size off the disc (the safety warning) is still 4:3 */
            if ((x->bp[0x88] & 0x3FF) + 1 < 512 || l->cur.ntex != 1) return;
            for (int i = 0; i < NCOPY; i++) if (l->cp[i].live && l->cp[i].tex == l->cur.tex[0]) return;
        }
        fill = top - bot > 0.25f && (!l->cur.ntex || (l->cur.ntex == 1 && (x->bp[0x88] & 0x3FF) + 1 <= 8));
        if (half == 320 && (lo < -1.02f || hi > 1.02f)) fill = 0;   /* (The Wind Waker's small map, moved out past it) */
        if (fill && lo <= -0.95f && hi >= 0.95f) edge = 0.95f;      /* (what dims it all, to where a television's edge was) */
        int x0 = l->cur.sc[0], x1 = x0 + l->cur.sc[2];
        if (x0 > 0 || x1 < 2 * half) {
            x0 = half + (x0 - half) * 3 / 4; x1 = half + (x1 - half) * 3 / 4;
            l->cur.sc[0] = (s16)x0; l->cur.sc[2] = (s16)(x1 - x0);
        }
    } else {
        float px = xff(x->xfreg[0x20]), py = xff(x->xfreg[0x22]);
        if (fabsf(py - 2.41421f) > 0.001f || fabsf(py / px - 608.0f / 448.0f) > 0.01f) return;  /* the menus' 45 degrees */
    }
    for (u32 i = 0; i < l->vcount; i++) {
        memcpy(&p, v + i * l->vstride, 4);
        if (!fill || fabsf(p) < edge) p *= 0.75f;
        else if (fabsf(p) < 1) p = p < 0 ? -1 : 1;
        memcpy(v + i * l->vstride, &p, 4);
    }
}

void gx_gl_end(gc *g) {
    struct gxgl *l = G(g);
    if (!l->in_draw) return;
    l->in_draw = 0;
    s16 sx = l->cur.sc[0], sw = l->cur.sc[2];
    if (g->wide) squeeze(g, l);
    struct batch *b = l->nb ? &l->b[l->nb - 1] : NULL;
    u32 n = l->vcount, f = l->vfirst, at = l->ib_n, cull = l->cur.cull;
    u32 *ix = l->ib + at;
    u32 first = at;
    switch (l->op) {
    case 0x80: case 0x88:
        for (u32 i = 0; i + 3 < n; i += 4) { ix[0] = f + i; ix[1] = f + i + 1; ix[2] = f + i + 2; ix[3] = f + i; ix[4] = f + i + 2; ix[5] = f + i + 3; ix += 6; }
        break;
    case 0x90: for (u32 i = 0; i + 2 < n; i += 3) { ix[0] = f + i; ix[1] = f + i + 1; ix[2] = f + i + 2; ix += 3; } break;
    case 0x98: for (u32 i = 2; i < n; i++) { u32 o = i & 1; ix[0] = f + i - 2 + o; ix[1] = f + i - 1 - o; ix[2] = f + i; ix += 3; } break;
    case 0xA0: for (u32 i = 2; i < n; i++) { ix[0] = f; ix[1] = f + i - 1; ix[2] = f + i; ix += 3; } break;
    default: break;
    }
    l->ib_n = (u32)(ix - l->ib);
    if (l->op >= 0xA8) {                                /* the quads' indices are already there; they're never culled */
        u32 q = n / 4 * 6;
        first = l->ib_n - q;
        l->cur.cull = 0;
    }
    if (l->ib_n > first) {
        if (b && !memcmp(&b->s, &l->cur, sizeof l->cur)) b->count += l->ib_n - first;
        else {
            b = &l->b[l->nb++];
            b->s = l->cur;
            b->first = first;
            b->count = l->ib_n - first;
        }
    }
    l->cur.cull = (u8)cull;
    l->cur.sc[0] = sx; l->cur.sc[2] = sw;
    if (mid_rec(l)) mid_note(g, l);
}

/* ── EFB copies ── */

static const char *QVS =
"#version 330 core\n"
"out vec2 uv;\n"
"void main() { uv = vec2(float((gl_VertexID & 1) * 2), float(gl_VertexID & 2)); gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0); }\n";

static const char *CFS =
"#version 330 core\n"
"in vec2 uv;\nuniform sampler2D u_c;\nuniform sampler2D u_z;\nuniform vec4 u_src;\nuniform ivec4 u_m;\nout vec4 o;\n"  /* u_m: format, depth, alpha is 1, intensity */
"void main() {\n"
"  vec2 p = u_src.xy + uv * u_src.zw;\n"
"  vec4 c;\n"
"  if (u_m.y != 0) {\n"
"    int z = clamp(int(textureLod(u_z, p / vec2(640.0, 528.0), 0.0).r * 16777216.0), 0, 16777215);\n"
"    c = vec4(float(z >> 16), float((z >> 8) & 255), float(z & 255), 255.0) / 255.0;\n"
"  } else c = textureLod(u_c, p / vec2(640.0, 528.0), 0.0);\n"
"  if (u_m.z != 0) c.a = 1.0;\n"
"  if (u_m.w != 0) c.rgb = vec3(dot(c.rgb, vec3(66.0, 129.0, 25.0)) / 256.0 + 16.0 / 255.0, dot(c.rgb, vec3(-38.0, -74.0, 112.0)) / 256.0 + 128.0 / 255.0,\n"
"                               dot(c.rgb, vec3(112.0, -94.0, -18.0)) / 256.0 + 128.0 / 255.0);\n"
"  switch (u_m.x) {\n"
"  case 0: case 1: case 8: o = c.rrrr; break;\n"
"  case 2: case 3: o = c.rrra; break;\n"
"  case 4: o = vec4(c.rgb, 1.0); break;\n"
"  case 5: { float a = floor(c.a * 255.0 + 0.5); o = vec4(c.rgb, a >= 224.0 ? 1.0 : floor(a / 32.0) / 7.0); } break;\n"
"  case 7: o = c.aaaa; break;\n"
"  case 9: o = c.gggg; break;\n"
"  case 10: o = c.bbbb; break;\n"
"  case 11: o = c.rrrg; break;\n"
"  case 12: o = c.gggb; break;\n"
"  default: o = c; break;\n"
"  }\n"
"}\n";

static void target_size(struct gxgl *l, GLuint *tex, GLuint *fbo, int *tw, int *th, int w, int h) {
    struct glfn *f = &l->f;
    if (*tex && *tw == w && *th == h) return;
    if (!*tex) { f->GenTextures(1, tex); f->GenFramebuffers(1, fbo); }
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, *tex);
    f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    f->BindFramebuffer(GL_FRAMEBUFFER, *fbo);
    f->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex, 0);
    *tw = w; *th = h;
}

static void copy_xfb(struct gxgl *l, const struct cop *o, GLuint fbo) {
    struct glfn *f = &l->f;
    int s = l->scale;
    f->BindFramebuffer(GL_READ_FRAMEBUFFER, l->efb);
    f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
    f->BlitFramebuffer(o->sx * s, o->sy * s, (o->sx + o->w) * s, (o->sy + o->h) * s, 0, 0, o->w * s, o->h * s, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

static void copy_tex(struct gxgl *l, const struct cop *o, GLuint fbo) {
    struct glfn *f = &l->f;
    plain(l);
    f->BindFramebuffer(GL_FRAMEBUFFER, fbo);
    f->Viewport(0, 0, o->ow * l->scale, o->oh * l->scale);
    f->UseProgram(l->cprog);
    f->BindVertexArray(l->pvao);
    f->ActiveTexture(GL_TEXTURE0 + 1);
    f->BindTexture(GL_TEXTURE_2D, l->efb_dep);
    f->BindSampler(1, l->psamp[0]);
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, l->efb_col);
    f->BindSampler(0, l->psamp[o->half ? 1 : 0]);
    float sx = (float)o->sx, sw = (float)(o->half ? o->ow * 2 : o->ow);
    if (o->narrow) { sx += sw / 8; sw *= 0.75f; }
    f->Uniform4f(l->cu[2], sx, (float)o->sy, sw, (float)(o->half ? o->oh * 2 : o->oh));
    f->Uniform4i(l->cu[3], o->fmt, o->depth, o->opaque, o->inten);
    f->DrawArrays(GL_TRIANGLES, 0, 3);
    f->BindSampler(0, 0);
    f->BindSampler(1, 0);
    f->ActiveTexture(GL_TEXTURE0 + 1);
    f->BindTexture(GL_TEXTURE_2D, 0);
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, 0);
    f->BindVertexArray(0);
}

/* Clears what was copied, if that was asked for */
static void copy_clear(struct gxgl *l, const struct cop *o) {
    struct glfn *f = &l->f;
    int s = l->scale;
    if (!o->clear) return;
    f->BindFramebuffer(GL_FRAMEBUFFER, draw_fbo(l));
    f->Enable(GL_SCISSOR_TEST);
    f->Scissor(o->sx * s, o->sy * s, o->cw * s, o->ch * s);
    f->ColorMask(o->cu, o->cu, o->cu, o->au);
    f->DepthMask(o->zu);
    f->ClearColor(o->col[0], o->col[1], o->col[2], o->col[3]);
    f->ClearDepth(o->z);
    f->Clear((GLbitfield)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT));
    plain(l);
}

static struct xfb *xfb_for(gc *g, u32 addr, int *y);
#include "gc/gx_mid.h"
static int mid_rec(const struct gxgl *l) { return l->mid && l->mid->rec; }

/* A game that peeks at the EFB's depth (Twilight Princess: is something in front of the sun?)
 * gets the last finished picture's, so that nothing waits for the graphics card */
#define PZ_BYTES ((GLsizeiptr)sizeof(float) * GX_EFB_W * GX_EFB_H)
static void keep_z(struct gxgl *l) {
    struct glfn *f = &l->f;
    if (!l->pz_want) return;
    l->pz_want--;
    resolve(l, 0, 0, GX_EFB_W, GX_EFB_H, 1);
    f->BindFramebuffer(GL_READ_FRAMEBUFFER, l->efb);
    f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, l->one);
    f->BlitFramebuffer(0, 0, GX_EFB_W * l->scale, GX_EFB_H * l->scale, 0, 0, GX_EFB_W, GX_EFB_H, (GLbitfield)GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    f->BindFramebuffer(GL_READ_FRAMEBUFFER, l->one);
    if (!l->pz_buf) f->GenBuffers(1, &l->pz_buf);
    f->BindBuffer(GL_PIXEL_PACK_BUFFER, l->pz_buf);
    f->BufferData(GL_PIXEL_PACK_BUFFER, PZ_BYTES, NULL, GL_STREAM_READ);
    f->PixelStorei(GL_PACK_ALIGNMENT, 4);
    f->ReadPixels(0, 0, GX_EFB_W, GX_EFB_H, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    f->BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    l->pz_at = 1;
}

u32 gx_gl_peek_z(gc *g, u32 x, u32 y) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    l->pz_want = 60;
    if (l->pz_at == 1) {
        if (!l->pz && !(l->pz = malloc((size_t)PZ_BYTES))) return 0;
        f->BindBuffer(GL_PIXEL_PACK_BUFFER, l->pz_buf);
        f->GetBufferSubData(GL_PIXEL_PACK_BUFFER, 0, PZ_BYTES, l->pz);
        f->BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        l->pz_at = 2;
    }
    return l->pz_at ? (u32)clampi((int)(l->pz[y * GX_EFB_W + x] * 16777216.0f), 0, 0xFFFFFF) : 0;
}

/* A game that peeks at its colours (The Wind Waker: what's in a photo?) has drawn what it wants
 * to see, and waits for it. In 16:9 that was squeezed, so it's found nearer the middle. */
u32 gx_gl_peek_c(gc *g, u32 x, u32 y) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    if (!l->pc && !(l->pc = malloc(sizeof(u32) * GX_EFB_W * GX_EFB_H))) return 0;
    if (!l->pc_ok) {
        l->pc_ok = 1;
        gl_exec(g);
        plain(l);
        resolve(l, 0, 0, GX_EFB_W, GX_EFB_H, 0);
        f->BindFramebuffer(GL_READ_FRAMEBUFFER, l->efb);
        f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, l->one);
        f->BlitFramebuffer(0, 0, GX_EFB_W * l->scale, GX_EFB_H * l->scale, 0, 0, GX_EFB_W, GX_EFB_H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        f->BindFramebuffer(GL_FRAMEBUFFER, l->one);
        f->PixelStorei(GL_PACK_ALIGNMENT, 4);
        f->ReadPixels(0, 0, GX_EFB_W, GX_EFB_H, GL_BGRA, GL_UNSIGNED_BYTE, l->pc);
    }
    if (g->wide) x = (u32)clampi(g->half_w + ((int)x - g->half_w) * 3 / 4, 0, GX_EFB_W - 1);
    return l->pc[y * GX_EFB_W + x];
}

/* A game that waits for a copy, with nothing drawn after it, is going to look at it in its memory
 * (The Wind Waker's photos) */
void gx_gl_sync(gc *g) {
    struct gxgl *l = G(g);
    if (l->last && l->last->live) copy_to_ram(g, l->last);
    l->last = NULL;
}

void gx_gl_copy(gc *g, u32 ctrl) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    struct gx_state *x = &g->gx;
    int sx = (int)(x->bp[0x49] & 0x3FF), sy = (int)((x->bp[0x49] >> 10) & 0x3FF);
    int w = (int)(x->bp[0x4A] & 0x3FF) + 1, h = (int)((x->bp[0x4A] >> 10) & 0x3FF) + 1, s = l->scale;
    u32 dst = (x->bp[0x4B] & 0x1FFFFF) << 5, stride = (x->bp[0x4D] & 0x3FF) * 32;
    int pf = x->bp[0x43] & 7, depth = pf == 3;
    /* One plain channel: palette indices, as a rule (Twilight Princess's map), which mustn't be blended */
    int index = l->msaa && !(ctrl & 0x4200) && (ctrl & 0x8) && (ctrl & 0x70) < 0x30 && !depth;
    if (index) f->Disable(GL_MULTISAMPLE);
    l->noms = index;
    gl_exec(g);
    l->noms = 0;
    if (index) f->Enable(GL_MULTISAMPLE);
    l->st_copies++;
    l->pc_ok = 0;
    l->last = NULL;
    x->copies++;
    if (dst >= MEM1_SIZE) dst = 0;
    resolve(l, sx - 1, sy - 1, w + 3, h + 3, depth);
    u32 ca = x->bp[0x4F], cb = x->bp[0x50], cm = x->bp[0x41];
    struct cop o = {
        .sx = sx, .sy = sy, .w = w, .h = h, .depth = depth, .opaque = !depth && pf != 1, .clear = (ctrl >> 11) & 1, .cw = w, .ch = h,
        .cu = (cm >> 3) & 1, .au = (cm >> 4) & 1, .zu = (x->bp[0x40] >> 4) & 1,
        .col = { (float)(ca & 255) / 255.0f, (float)(cb >> 8 & 255) / 255.0f, (float)(cb & 255) / 255.0f, (float)(ca >> 8 & 255) / 255.0f },
        .z = (double)(x->bp[0x51] & 0xFFFFFF) / 16777216.0,
    };
    struct xfb *shown = NULL;
    if (ctrl & 0x4000) {                                /* to the XFB */
        struct xfb *c = NULL;
        for (int i = 0; i < NXFB; i++) if (l->xf[i].live && l->xf[i].addr == dst) c = &l->xf[i];
        if (!c) { c = &l->xf[0]; for (int i = 1; i < NXFB; i++) if (l->xf[i].used < c->used) c = &l->xf[i]; }
        int ys = (int)(x->bp[0x4E] & 0x1FF);
        if (!ys) ys = 256;
        if (sx + w > GX_EFB_W) w = GX_EFB_W - sx;
        if (sy + h > GX_EFB_H) h = GX_EFB_H - sy;
        if (w > 0 && h > 0 && dst) {
            target_size(l, &c->tex, &c->fbo, &c->tw, &c->th, w * s, h * s);
            o.w = w; o.h = h;
            copy_xfb(l, &o, c->fbo);
            shown = c;
            c->addr = dst; c->stride = stride; c->w = w; c->h = h * 256 / ys;
            c->bytes = stride * (u32)c->h;
            gc_dirty(g, dst, c->bytes);
            c->built = ++g->epoch;
            c->used = ++l->clock;
            c->live = 1;
        }
        x->frames_drawn++;
    } else if (dst && stride) {                         /* to a texture */
        static const u8 nat[16] = { 0, 1, 2, 3, 4, 5, 6, 1, 1, 1, 1, 3, 3, 6, 6, 6 };
        u32 fmt = ((ctrl >> 4) & 7) | (((ctrl >> 3) & 1) << 3), bw, bh, by;
        int half = (ctrl >> 9) & 1, inten = ((ctrl >> 15) & 1) && !depth;
        int ow = half ? (w + 1) / 2 : w, oh = half ? (h + 1) / 2 : h;
        blocks(nat[fmt], &bw, &bh, &by);
        struct cpy *c = NULL;
        for (int i = 0; i < NCOPY; i++) if (l->cp[i].live && l->cp[i].addr == dst) { c = &l->cp[i]; break; }
        if (!c) {
            for (int i = 0; i < NCOPY && !c; i++) if (!l->cp[i].live && l->cp[i].tex && l->cp[i].tw == ow * s && l->cp[i].th == oh * s) c = &l->cp[i];
            for (int i = 0; i < NCOPY && !c; i++) if (!l->cp[i].live) c = &l->cp[i];
            if (!c) { c = &l->cp[0]; for (int i = 1; i < NCOPY; i++) if (l->cp[i].used < c->used) c = &l->cp[i]; copy_to_ram(g, c); }
        }
        target_size(l, &c->tex, &c->fbo, &c->tw, &c->th, ow * s, oh * s);
        o.narrow = g->wide && g->wide_photo && (be32(g->mem1 + g->wide_photo) & 0x3FFFFFFF) == dst;
        o.c = c; o.ow = ow; o.oh = oh; o.fmt = (int)fmt; o.half = half; o.inten = inten;
        copy_tex(l, &o, c->fbo);
        u32 rows = ((u32)oh + bh - 1) / bh;
        c->addr = dst; c->w = (u32)ow; c->h = (u32)oh; c->fmt = nat[fmt]; c->stride = stride;
        c->bytes = (rows - 1) * stride + ((u32)ow + bw - 1) / bw * by;
        for (u32 j = 0; j < rows; j++) gc_dirty(g, dst + j * stride, ((u32)ow + bw - 1) / bw * by);
        page_range(dst, c->bytes, &c->p0, &c->p1);
        c->built = ++g->epoch;
        c->used = ++l->clock;
        c->live = 1;
        c->in_ram = 0;
        l->last = c;
    }
    if (ctrl & 0x4000) keep_z(l);
    copy_clear(l, &o);
    if (ctrl & 0x4000) mid_frame(l, shown, &o); else mid_copy(l, &o);
    g->gx_dirty |= G_TEX;
}

/* ── the EFB, to and from the console's state ── */

void gx_gl_save(gc *g) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    gl_exec(g);
    for (int i = 0; i < NCOPY; i++)
        if (l->cp[i].live && pages_clean(g, l->cp[i].p0, l->cp[i].p1, l->cp[i].built)) copy_to_ram(g, &l->cp[i]);
    plain(l);
    resolve(l, 0, 0, GX_EFB_W, GX_EFB_H, 1);
    f->BindFramebuffer(GL_READ_FRAMEBUFFER, l->efb);
    f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, l->one);
    f->BlitFramebuffer(0, 0, GX_EFB_W * l->scale, GX_EFB_H * l->scale, 0, 0, GX_EFB_W, GX_EFB_H, (GLbitfield)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT), GL_NEAREST);
    f->BindFramebuffer(GL_FRAMEBUFFER, l->one);
    f->PixelStorei(GL_PACK_ALIGNMENT, 4);
    f->ReadPixels(0, 0, GX_EFB_W, GX_EFB_H, GL_BGRA, GL_UNSIGNED_BYTE, g->efb_c);
    float *z = malloc(sizeof(float) * GX_EFB_W * GX_EFB_H);
    if (!z) return;
    f->ReadPixels(0, 0, GX_EFB_W, GX_EFB_H, GL_DEPTH_COMPONENT, GL_FLOAT, z);
    for (int i = 0; i < GX_EFB_W * GX_EFB_H; i++) g->efb_z[i] = (u32)clampi((int)(z[i] * 16777216.0f), 0, 0xFFFFFF);
    free(z);
}

static void efb_upload(gc *g) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    plain(l);
    f->ActiveTexture(GL_TEXTURE0);
    f->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    f->BindTexture(GL_TEXTURE_2D, l->one_col);
    f->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GX_EFB_W, GX_EFB_H, GL_BGRA, GL_UNSIGNED_BYTE, g->efb_c);
    float *z = malloc(sizeof(float) * GX_EFB_W * GX_EFB_H);
    if (z) {
        for (int i = 0; i < GX_EFB_W * GX_EFB_H; i++) z[i] = (float)(g->efb_z[i] & 0xFFFFFF) / 16777216.0f;
        f->BindTexture(GL_TEXTURE_2D, l->one_dep);
        f->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GX_EFB_W, GX_EFB_H, GL_DEPTH_COMPONENT, GL_FLOAT, z);
        free(z);
    }
    f->BindTexture(GL_TEXTURE_2D, 0);
    f->BindFramebuffer(GL_READ_FRAMEBUFFER, l->one);
    f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, l->efb);
    f->BlitFramebuffer(0, 0, GX_EFB_W, GX_EFB_H, 0, 0, GX_EFB_W * l->scale, GX_EFB_H * l->scale, (GLbitfield)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT), GL_NEAREST);
    if (l->msaa) {
        int w = GX_EFB_W * l->scale, h = GX_EFB_H * l->scale;
        f->BindFramebuffer(GL_READ_FRAMEBUFFER, l->efb);
        f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, l->mefb);
        f->BlitFramebuffer(0, 0, w, h, 0, 0, w, h, (GLbitfield)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT), GL_NEAREST);
    }
}

void gx_gl_load(gc *g) {
    struct gxgl *l = G(g);
    l->nb = 0; l->vb_n = l->ib_n = 0; l->in_draw = 0;
    l->pc_ok = 0; l->last = NULL;
    mid_drop(l);
    l->list++;
    for (int i = 0; i < NCOPY; i++) l->cp[i].live = 0;
    for (int i = 0; i < NXFB; i++) l->xf[i].live = 0;
    efb_upload(g);
    g->gx_dirty = ~0u;
}

/* ── the screen ── */

/* The XFB copy the screen shows, or NULL; *y: the line of it the screen starts at */
static struct xfb *xfb_for(gc *g, u32 addr, int *y) {
    struct gxgl *l = G(g);
    struct xfb *best = NULL;
    for (int i = 0; i < NXFB; i++) {
        struct xfb *c = &l->xf[i];
        if (!c->live || addr < c->addr || addr >= c->addr + c->bytes || !c->stride) continue;
        u32 p0, p1;
        page_range(c->addr, c->bytes, &p0, &p1);
        if (!pages_clean(g, p0, p1, c->built)) continue;
        if (!best || c->used > best->used) best = c;
    }
    if (best) *y = (int)((addr - best->addr) / best->stride);
    return best;
}

int gx_gl_has_xfb(gc *g, u32 addr) { int y; return xfb_for(g, addr, &y) != NULL; }

/* The picture at the render scale, RGBA bytes from the top left; 0 if it's only in the console's memory */
int gx_gl_read_scan(gc *g, u32 *rgba, size_t cap, int *w, int *h) {
    struct gxgl *l = G(g);
    int y;
    struct xfb *c = xfb_for(g, g->vi_addr, &y);
    if (!c || (size_t)c->tw * (size_t)c->th > cap) return 0;
    l->f.BindFramebuffer(GL_FRAMEBUFFER, l->mid_show && c->mid ? c->fbo2 : c->fbo);
    l->f.PixelStorei(GL_PACK_ALIGNMENT, 4);
    l->f.ReadPixels(0, 0, c->tw, c->th, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    *w = c->tw; *h = c->th;
    return 1;
}

static const char *PVS =
"#version 330 core\n"
"uniform vec4 u_rect;\nuniform vec2 u_win;\nout vec2 uv;\n"
"void main() {\n"
"  uv = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
"  vec2 p = u_rect.xy + uv * u_rect.zw;\n"
"  gl_Position = vec4(p.x / u_win.x * 2.0 - 1.0, 1.0 - p.y / u_win.y * 2.0, 0.0, 1.0);\n"
"}\n";
static const char *PFS =
"#version 330 core\n"
"in vec2 uv;\nuniform sampler2D u_tex;\nuniform vec4 u_src;\nuniform int u_mode;\nout vec4 o;\n"
"void main() {\n"
"  vec2 p = clamp(u_src.xy + uv * u_src.zw, u_src.xy + 0.5, u_src.xy + u_src.zw - 0.5);\n"
"  o = texture(u_tex, p / vec2(textureSize(u_tex, 0)));\n"
"  if (u_mode == 0) o.a = 1.0;\n"
"}\n";

static void draw_quad(struct gxgl *l, GLuint tex, GLuint samp, float x, float y, float w, float h, float sw, float sh, int mode, int ww, int wh) {
    struct glfn *f = &l->f;
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, tex);
    f->BindSampler(0, samp);
    f->Uniform4f(l->pu[0], x, y, w, h);
    f->Uniform2f(l->pu[1], (float)ww, (float)wh);
    f->Uniform4f(l->pu[2], 0, 0, sw, sh);
    f->Uniform1i(l->pu[3], mode);
    f->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    f->BindSampler(0, 0);
}

void gx_gl_overlay(gc *g, const u32 *argb, int w, int h) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    if (!argb) { l->ovl_on = 0; return; }
    if (!l->otex) { f->GenTextures(1, &l->otex); l->ow = l->oh = 0; }
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, l->otex);
    f->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (l->ow != w || l->oh != h) {
        f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, argb);
        l->ow = w; l->oh = h;
    } else f->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, argb);
    l->ovl_on = 1;
}

int gx_gl_present(gc *g, int ww, int wh, float x, float y, float w, float h, int linear, const float *bg) {
    struct gxgl *l = G(g);
    struct glfn *f = &l->f;
    int yy = 0;
    struct xfb *c = xfb_for(g, g->vi_addr, &yy);
    plain(l);
    f->BindFramebuffer(GL_FRAMEBUFFER, 0);
    f->Viewport(0, 0, ww, wh);
    f->ClearColor(bg[0], bg[1], bg[2], 1.f);
    f->Clear(GL_COLOR_BUFFER_BIT);
    f->UseProgram(l->pprog);
    f->BindVertexArray(l->pvao);
    f->Uniform1i(l->pu[4], 0);
    if (c) draw_quad(l, l->mid_show && c->mid ? c->tex2 : c->tex, l->psamp[linear ? 1 : 0], x, y, w, h, (float)c->tw, (float)c->th, 0, ww, wh);
    else if (g->out_w > 0 && g->out_h > 0) {
        f->ActiveTexture(GL_TEXTURE0);
        if (!l->ftex) {
            f->GenTextures(1, &l->ftex);
            f->BindTexture(GL_TEXTURE_2D, l->ftex);
            f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, VI_MAX_W, VI_MAX_H, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        }
        f->BindTexture(GL_TEXTURE_2D, l->ftex);
        f->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        f->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, g->out_w, g->out_h, GL_BGRA, GL_UNSIGNED_BYTE, g->out);
        draw_quad(l, l->ftex, l->psamp[linear ? 1 : 0], x, y, w, h, (float)g->out_w, (float)g->out_h, 0, ww, wh);
    }
    if (l->ovl_on && l->otex) {
        f->Enable(GL_BLEND);
        f->BlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        draw_quad(l, l->otex, l->psamp[0], 0, 0, (float)ww, (float)wh, (float)l->ow, (float)l->oh, 1, ww, wh);
        f->Disable(GL_BLEND);
    }
    f->BindTexture(GL_TEXTURE_2D, 0);
    f->BindVertexArray(0);
    return c != NULL;
}

/* ── on and off ── */

static void make_target(struct gxgl *l, GLuint *fbo, GLuint *col, GLuint *dep, int w, int h) {
    struct glfn *f = &l->f;
    if (!*fbo) { f->GenFramebuffers(1, fbo); f->GenTextures(1, col); f->GenTextures(1, dep); }
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, *col);
    f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    f->BindTexture(GL_TEXTURE_2D, *dep);
    f->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    f->BindTexture(GL_TEXTURE_2D, 0);
    f->BindFramebuffer(GL_FRAMEBUFFER, *fbo);
    f->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *col, 0);
    f->FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, *dep, 0);
}

static int clamp_scale(struct gxgl *l, int s) {
    GLint max = 4096;
    l->f.GetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
    if (s < 1) s = 1;
    while (s > 1 && s * GX_EFB_W > max) s--;
    return s;
}

/* The anti-aliased EFB, for l->scale and the samples wanted; l->msaa says what it got */
static void make_msaa(struct gxgl *l, int samples) {
    struct glfn *f = &l->f;
    if (l->mefb) { f->DeleteFramebuffers(1, &l->mefb); f->DeleteRenderbuffers(1, &l->mcol); f->DeleteRenderbuffers(1, &l->mdep); }
    l->mefb = l->mcol = l->mdep = 0;
    GLint max = 0;
    f->GetIntegerv(GL_MAX_SAMPLES, &max);
    if (samples > max) samples = max;
    l->msaa = samples = samples >= 8 ? 8 : samples >= 4 ? 4 : samples >= 2 ? 2 : 0;
    if (!samples) return;
    int w = GX_EFB_W * l->scale, h = GX_EFB_H * l->scale;
    f->GenFramebuffers(1, &l->mefb); f->GenRenderbuffers(1, &l->mcol); f->GenRenderbuffers(1, &l->mdep);
    f->BindRenderbuffer(GL_RENDERBUFFER, l->mcol);
    f->RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
    f->BindRenderbuffer(GL_RENDERBUFFER, l->mdep);
    f->RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT32F, w, h);
    f->BindFramebuffer(GL_FRAMEBUFFER, l->mefb);
    f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, l->mcol);
    f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, l->mdep);
    if (f->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) make_msaa(l, 0);
}

/* Ground and walls seen at a slant stay sharp: up to 2 to 16 texture samples along the slant, 0
 * the console's own. Returns what the driver gave (0 without the extension). The old samplers
 * stay, as draws kept for the in-betweens may use them. */
int gx_gl_set_aniso(gc *g, int n) {
    struct gxgl *l = G(g);
    if (!l) return 0;
    GLint max = 0;
    l->f.GetIntegerv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &max);
    n = n > max ? max : n;
    n = n >= 16 ? 16 : n < 2 ? 0 : n;
    if (n != l->aniso) { l->aniso = n; g->gx_dirty = ~0u; }
    return n;
}

/* Samples a pixel: 0 (off), 2, 4 or 8. Returns what the driver gave. */
int gx_gl_set_msaa(gc *g, int samples) {
    struct gxgl *l = G(g);
    if (!l) return 0;
    if (samples == l->msaa_want) return l->msaa;
    gx_gl_save(g);
    mid_drop(l);
    l->msaa_want = samples;
    make_msaa(l, samples);
    efb_upload(g);
    g->gx_dirty = ~0u;
    return l->msaa;
}

int gx_gl_set_scale(gc *g, int scale) {
    struct gxgl *l = G(g);
    if (!l) return 0;
    scale = clamp_scale(l, scale);
    if (scale == l->scale) return scale;
    gx_gl_save(g);
    mid_drop(l);
    l->scale = scale;
    make_target(l, &l->efb, &l->efb_col, &l->efb_dep, GX_EFB_W * scale, GX_EFB_H * scale);
    make_msaa(l, l->msaa_want);
    for (int i = 0; i < NCOPY; i++) l->cp[i].live = 0;
    efb_upload(g);
    g->gx_dirty = ~0u;
    return scale;
}

void gx_gl_disable(gc *g, int context_lost) {
    struct gxgl *l = G(g);
    if (!l) return;
    if (!context_lost) gx_gl_save(g);
    for (int i = 0; i < GX_TEXC; i++) {
        if (!context_lost && g->texc[i].gl_tex) l->f.DeleteTextures(1, &g->texc[i].gl_tex);
        g->texc[i].gl_tex = 0;
    }
    for (int i = 0; i < 256; i++)
        for (struct prog *p = l->ph[i], *n; p; p = n) { n = p->next; if (!context_lost && p->id) l->f.DeleteProgram(p->id); free(p); }
    if (!context_lost) {
        struct glfn *f = &l->f;
        for (int i = 0; i < NCOPY; i++) if (l->cp[i].tex) { f->DeleteTextures(1, &l->cp[i].tex); f->DeleteFramebuffers(1, &l->cp[i].fbo); f->DeleteTextures(1, &l->cp[i].tex2); f->DeleteFramebuffers(1, &l->cp[i].fbo2); }
        for (int i = 0; i < NXFB; i++) if (l->xf[i].tex) { f->DeleteTextures(1, &l->xf[i].tex); f->DeleteFramebuffers(1, &l->xf[i].fbo); f->DeleteTextures(1, &l->xf[i].tex2); f->DeleteFramebuffers(1, &l->xf[i].fbo2); }
        for (int i = 0; i < l->nsmp; i++) f->DeleteSamplers(1, &l->smp[i].id);
        for (int i = 0; i < 9; i++) if (l->vs[i]) f->DeleteShader(l->vs[i]);
        GLuint t[6] = { l->efb_col, l->efb_dep, l->one_col, l->one_dep, l->ftex, l->otex };
        f->DeleteTextures(6, t);
        make_msaa(l, 0);
        f->DeleteFramebuffers(1, &l->efb); f->DeleteFramebuffers(1, &l->one);
        f->DeleteVertexArrays(9, l->vao); f->DeleteVertexArrays(1, &l->pvao);
        f->DeleteBuffers(1, &l->vbo); f->DeleteBuffers(1, &l->ibo); f->DeleteBuffers(1, &l->pz_buf);
        f->DeleteProgram(l->cprog); f->DeleteProgram(l->pprog); f->DeleteSamplers(2, l->psamp);
    }
    mid_free(l);
    free(l->pz);
    free(l->pc);
    free(l->vb0); free(l->ib0); free(l->b0);
    free(l);
    g->gl = NULL;
    gx_cache_reset(g);
}

static int fail(gc *g, struct gxgl *l, char *err, int errlen, const char *msg) {
    if (err && errlen > 0 && !err[0]) snprintf(err, (size_t)errlen, "%s", msg);
    free(l->vb0); free(l->ib0); free(l->b0);
    free(l);
    g->gl = NULL;
    return 0;
}

int gx_gl_enable(gc *g, void *(*get_proc)(const char *), int scale, char *err, int errlen) {
    if (g->gl) return 1;
    if (err && errlen > 0) err[0] = 0;
    struct gxgl *l = calloc(1, sizeof *l);
    if (!l) return 0;
    struct glfn *f = &l->f;
    const char *missing = NULL;
#define F(R, N, ...) { union { void *p; R (*fn)(__VA_ARGS__); } u; u.p = get_proc("gl" #N); f->N = u.fn; if (!u.p) missing = "gl" #N; }
    GLFUNCS
#undef F
    if (missing) {
        char m[64];
        snprintf(m, sizeof m, "The graphics driver has no %s.", missing);
        return fail(g, l, err, errlen, m);
    }
    GLint maj = 0, min = 0;
    f->GetIntegerv(GL_MAJOR_VERSION, &maj);
    f->GetIntegerv(GL_MINOR_VERSION, &min);
    if (maj * 10 + min < 33) return fail(g, l, err, errlen, "OpenGL 3.3 is needed.");
    l->vb = l->vb0 = malloc(VB_CAP); l->ib = l->ib0 = malloc((size_t)IB_CAP * 4); l->b = l->b0 = calloc(NBATCH, sizeof *l->b);
    if (!l->vb || !l->ib || !l->b) return fail(g, l, err, errlen, "Out of memory.");
    l->scale = clamp_scale(l, scale);
    f->GenBuffers(1, &l->vbo); f->GenBuffers(1, &l->ibo);
    f->GenVertexArrays(9, l->vao); f->GenVertexArrays(1, &l->pvao);
    for (int n = 0; n < 9; n++) {
        GLsizei st = 24 + 12 * n;
        f->BindVertexArray(l->vao[n]);
        f->BindBuffer(GL_ARRAY_BUFFER, l->vbo);
        f->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, l->ibo);
        f->VertexAttribPointer(0, 4, GL_FLOAT, 0, st, (const void *)0);
        f->VertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, 1, st, (const void *)16);
        f->VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, 1, st, (const void *)20);
        for (int i = 0; i < 3 + n; i++) f->EnableVertexAttribArray((GLuint)i);
        for (int i = 0; i < n; i++) f->VertexAttribPointer((GLuint)(3 + i), 3, GL_FLOAT, 0, st, (const void *)(size_t)(24 + 12 * i));
    }
    f->BindVertexArray(0);
    GLuint vs = f->CreateShader(GL_VERTEX_SHADER), fs = f->CreateShader(GL_FRAGMENT_SHADER);
    GLuint pv = f->CreateShader(GL_VERTEX_SHADER), pp = f->CreateShader(GL_FRAGMENT_SHADER);
    if (!compile(l, vs, QVS, err, errlen) || !compile(l, fs, CFS, err, errlen) || !compile(l, pv, PVS, err, errlen) || !compile(l, pp, PFS, err, errlen) ||
        !(l->cprog = link2(l, vs, fs, err, errlen)) || !(l->pprog = link2(l, pv, pp, err, errlen)))
        return fail(g, l, err, errlen, "A shader didn't compile.");
    f->DeleteShader(vs); f->DeleteShader(fs); f->DeleteShader(pv); f->DeleteShader(pp);
    static const char *cn[4] = { "u_c", "u_z", "u_src", "u_m" }, *pn[5] = { "u_rect", "u_win", "u_src", "u_mode", "u_tex" };
    for (int i = 0; i < 4; i++) l->cu[i] = f->GetUniformLocation(l->cprog, cn[i]);
    for (int i = 0; i < 5; i++) l->pu[i] = f->GetUniformLocation(l->pprog, pn[i]);
    f->UseProgram(l->cprog);
    f->Uniform1i(l->cu[0], 0);
    f->Uniform1i(l->cu[1], 1);
    f->GenSamplers(2, l->psamp);
    for (int i = 0; i < 2; i++) {
        GLint m = i ? GL_LINEAR : GL_NEAREST;
        f->SamplerParameteri(l->psamp[i], GL_TEXTURE_MIN_FILTER, m);
        f->SamplerParameteri(l->psamp[i], GL_TEXTURE_MAG_FILTER, m);
        f->SamplerParameteri(l->psamp[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        f->SamplerParameteri(l->psamp[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    make_target(l, &l->one, &l->one_col, &l->one_dep, GX_EFB_W, GX_EFB_H);
    make_target(l, &l->efb, &l->efb_col, &l->efb_dep, GX_EFB_W * l->scale, GX_EFB_H * l->scale);
    if (f->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return fail(g, l, err, errlen, "The graphics driver can't make the picture's buffers.");
    g->gl = l;
    gx_cache_reset(g);
    g->gx_dirty = ~0u;
    efb_upload(g);
    return 1;
}

int gx_gl_scale(gc *g) { return g->gl ? G(g)->scale : 0; }

void gx_gl_stats(gc *g, u64 *out, int n) {
    struct gxgl *l = G(g);
    if (!l) return;
    u64 v[11] = { l->st_draws, l->st_batches, l->st_execs, l->st_copies, l->st_ramcopies, l->st_texup, (u64)l->nprog, l->st_mid[0], l->st_mid[1], l->st_mid[2], l->st_mid[3] };
    for (int i = 0; i < n && i < 11; i++) out[i] = v[i];
}
