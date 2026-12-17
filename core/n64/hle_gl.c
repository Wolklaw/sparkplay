/* The OpenGL 3.3 backend for the high-level graphics path (hle.h). Every GL entry point is
 * loaded at run time through the host's get_proc, and the prototypes and constants are
 * declared here, so building needs no GL or SDL headers.
 *
 * One uber shader runs the RDP's colour combiner and blender from tables in uniforms (the same
 * cc_ix the RDP's own code uses), so a state change is a handful of uniform writes and no
 * compile. Each image the game draws to (a colour image address) is an offscreen target, copied
 * back into RDRAM as the RDP would have left it when the task ends or before a load reads it. */
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "n64/hle.h"

typedef unsigned int GLuint, GLenum, GLbitfield;
typedef int GLint, GLsizei;
typedef float GLfloat;
typedef unsigned char GLboolean, GLubyte;
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;

enum {
    GL_FALSE = 0, GL_TRUE = 1, GL_TRIANGLES = 4, GL_DEPTH_BUFFER_BIT = 0x100, GL_COLOR_BUFFER_BIT = 0x4000,
    GL_LEQUAL = 0x203, GL_ALWAYS = 0x207, GL_BLEND = 0xBE2, GL_DEPTH_TEST = 0xB71, GL_SCISSOR_TEST = 0xC11,
    GL_CULL_FACE = 0xB44, GL_POLYGON_OFFSET_FILL = 0x8037, GL_DEPTH_CLAMP = 0x864F,
    GL_TEXTURE_2D = 0xDE1, GL_RGBA = 0x1908, GL_RGBA8 = 0x8058, GL_UNSIGNED_BYTE = 0x1401, GL_FLOAT = 0x1406,
    GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_MAG_FILTER = 0x2800, GL_NEAREST = 0x2600,
    GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803, GL_CLAMP_TO_EDGE = 0x812F,
    GL_TEXTURE0 = 0x84C0, GL_ARRAY_BUFFER = 0x8892, GL_STREAM_DRAW = 0x88E0,
    GL_FRAGMENT_SHADER = 0x8B30, GL_VERTEX_SHADER = 0x8B31, GL_COMPILE_STATUS = 0x8B81,
    GL_LINK_STATUS = 0x8B82, GL_INFO_LOG_LENGTH = 0x8B84,
    GL_FRAMEBUFFER = 0x8D40, GL_READ_FRAMEBUFFER = 0x8CA8, GL_DRAW_FRAMEBUFFER = 0x8CA9,
    GL_RENDERBUFFER = 0x8D41, GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_DEPTH_ATTACHMENT = 0x8D00,
    GL_DEPTH_COMPONENT24 = 0x81A6, GL_FRAMEBUFFER_COMPLETE = 0x8CD5, GL_PACK_ALIGNMENT = 0xD05,
    GL_UNPACK_ALIGNMENT = 0xCF5, GL_VERSION = 0x1F02, GL_SRC1_ALPHA = 0x8589,
    GL_ONE_MINUS_SRC1_ALPHA = 0x88FB, GL_SRC_ALPHA = 0x302, GL_ONE_MINUS_SRC_ALPHA = 0x303, GL_ONE = 1,
    GL_TRIANGLE_STRIP = 5, GL_BGRA = 0x80E1, GL_LINEAR = 0x2601,
    GL_ZERO = 0, GL_MAJOR_VERSION = 0x821B, GL_MINOR_VERSION = 0x821C, GL_MAX_SAMPLES = 0x8D57
};

#define GLFUNCS \
    F(void, ClearColor, GLfloat, GLfloat, GLfloat, GLfloat) \
    F(void, ClearDepth, double) \
    F(void, Clear, GLbitfield) \
    F(void, Enable, GLenum) F(void, Disable, GLenum) \
    F(void, DepthFunc, GLenum) F(void, DepthMask, GLboolean) \
    F(void, ColorMask, GLboolean, GLboolean, GLboolean, GLboolean) \
    F(void, BlendFuncSeparate, GLenum, GLenum, GLenum, GLenum) \
    F(void, Viewport, GLint, GLint, GLsizei, GLsizei) \
    F(void, Scissor, GLint, GLint, GLsizei, GLsizei) \
    F(void, PolygonOffset, GLfloat, GLfloat) \
    F(void, PixelStorei, GLenum, GLint) \
    F(void, ReadPixels, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) \
    F(void, GenTextures, GLsizei, GLuint *) F(void, DeleteTextures, GLsizei, const GLuint *) \
    F(void, BindTexture, GLenum, GLuint) \
    F(void, TexImage2D, GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) \
    F(void, TexSubImage2D, GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *) \
    F(void, TexParameteri, GLenum, GLenum, GLint) \
    F(void, ActiveTexture, GLenum) \
    F(void, DrawArrays, GLenum, GLint, GLsizei) \
    F(const GLubyte *, GetString, GLenum) \
    F(void, GetIntegerv, GLenum, GLint *) \
    F(GLuint, CreateShader, GLenum) F(void, ShaderSource, GLuint, GLsizei, const GLchar *const *, const GLint *) \
    F(void, CompileShader, GLuint) F(void, GetShaderiv, GLuint, GLenum, GLint *) \
    F(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei *, GLchar *) \
    F(GLuint, CreateProgram, void) F(void, AttachShader, GLuint, GLuint) F(void, LinkProgram, GLuint) \
    F(void, GetProgramiv, GLuint, GLenum, GLint *) \
    F(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei *, GLchar *) \
    F(void, UseProgram, GLuint) F(GLint, GetUniformLocation, GLuint, const GLchar *) \
    F(void, Uniform1i, GLint, GLint) F(void, Uniform1iv, GLint, GLsizei, const GLint *) \
    F(void, Uniform2f, GLint, GLfloat, GLfloat) F(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat) \
    F(void, Uniform4i, GLint, GLint, GLint, GLint, GLint) \
    F(void, BindAttribLocation, GLuint, GLuint, const GLchar *) \
    F(void, BindFragDataLocationIndexed, GLuint, GLuint, GLuint, const GLchar *) \
    F(void, GenVertexArrays, GLsizei, GLuint *) F(void, BindVertexArray, GLuint) \
    F(void, GenBuffers, GLsizei, GLuint *) F(void, BindBuffer, GLenum, GLuint) \
    F(void, BufferData, GLenum, GLsizeiptr, const void *, GLenum) \
    F(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void *) \
    F(void, EnableVertexAttribArray, GLuint) \
    F(void, GenFramebuffers, GLsizei, GLuint *) F(void, BindFramebuffer, GLenum, GLuint) \
    F(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint) \
    F(void, GenRenderbuffers, GLsizei, GLuint *) F(void, BindRenderbuffer, GLenum, GLuint) \
    F(void, RenderbufferStorage, GLenum, GLenum, GLsizei, GLsizei) \
    F(void, RenderbufferStorageMultisample, GLenum, GLsizei, GLenum, GLsizei, GLsizei) \
    F(void, FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint) \
    F(GLenum, CheckFramebufferStatus, GLenum) \
    F(void, BlitFramebuffer, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) \
    F(void, DeleteFramebuffers, GLsizei, const GLuint *) F(void, DeleteRenderbuffers, GLsizei, const GLuint *) \
    F(void, GenSamplers, GLsizei, GLuint *) F(void, BindSampler, GLuint, GLuint) \
    F(void, SamplerParameteri, GLuint, GLenum, GLint) F(void, DeleteSamplers, GLsizei, const GLuint *) \
    F(void, Uniform1f, GLint, GLfloat) F(void, DeleteProgram, GLuint) F(void, DeleteVertexArrays, GLsizei, const GLuint *) \
    F(void, DeleteBuffers, GLsizei, const GLuint *)

typedef struct glfn {
#define F(R, N, ...) R (*N)(__VA_ARGS__);
    GLFUNCS
#undef F
} glfn;

/* ───────────────────────── shaders ───────────────────────── */

static const char *VS =
"#version 330 core\n"
"layout(location=0) in vec4 a_pos;\n"
"layout(location=1) in vec4 a_col;\n"
"layout(location=2) in vec2 a_st;\n"
"layout(location=3) in vec4 a_prev;\n"   /* frame interpolation: the position in the task before */
"uniform float u_t;\n"                   /* 1: the real picture; below: that far from a_prev to a_pos */
"uniform vec4 u_vp;\n"       /* scale x, scale y, trans x, trans y, in pixels */
"uniform vec2 u_res;\n"
"uniform float u_ui;\n"      /* the image's size in native pixels */
"uniform ivec4 u_flags;\n"   /* shade, direct, persp; 1: to 5 bits with the RDP's dither and its own filter; -1: 8 bits, smooth */
"smooth out vec2 v_st;\n"
"noperspective out vec2 v_stn;\n"
"noperspective out vec4 v_col;\n"
"void main() {\n"
"  vec4 p = u_t >= 1.0 ? a_pos : mix(a_prev, a_pos, u_t);\n"
"  if (u_flags.y != 0) {\n"
"    gl_Position = vec4(p.x / u_res.x * 2.0 - 1.0, p.y / u_res.y * 2.0 - 1.0, p.z, 1.0);\n"
"  } else {\n"
"    float w = p.w;\n"
"    gl_Position = vec4(2.0 * (u_vp.z * w + u_vp.x * p.x) / u_res.x - w,\n"
"                       2.0 * (u_vp.w * w - u_vp.y * p.y) / u_res.y - w, p.z, w);\n"
"  }\n"
"  gl_Position.x *= u_ui;\n"
"  v_col = u_flags.x != 0 ? a_col : vec4(1.0);\n"
"  v_st = a_st; v_stn = a_st;\n"
"}\n";

static const char *FS =
"#version 330 core\n"
"layout(location=0, index=0) out vec4 o_col;\n"
"layout(location=0, index=1) out vec4 o_w;\n"
"smooth in vec2 v_st;\n"
"noperspective in vec2 v_stn;\n"
"noperspective in vec4 v_col;\n"
"uniform int u_cc[48];\n"
"uniform vec4 u_prim, u_env, u_fog, u_blend, u_fill, u_k, u_kc, u_ks;\n"
"uniform ivec4 u_misc, u_misc2, u_flags;\n"   /* misc: cycle, bilerp, alpha_cmp, dither_alpha; misc2: force_blend, alpha_cvg_sel, cvg_x_alpha, rgb_dither */
"uniform int u_bm[8];\n"
"uniform int u_stage;\n"
"uniform float u_corner;\n"
"uniform vec2 u_seam;\n"   /* half a texel in st, on the axes of a seamless grid tile (seamless_tile) */   /* half a native pixel, in fragments: the RDP samples attributes at a pixel's corner, GL at its centre */
"uniform sampler2D u_tex0, u_tex1;\n"
"uniform ivec4 u_tdim0, u_tdim1, u_tcl0, u_tcl1, u_tmk0, u_tmk1;\n"
"uniform vec4 u_tpar0, u_tpar1;\n"
"float cv[40];\n"
"int wrapc(int v, int mx, int cl, int mirror, int mask, int dim) {\n"
"  if (cl != 0) v = clamp(v, 0, mx);\n"
"  if (mask > 0) { if (mirror != 0 && (v & (1 << mask)) != 0) v = ~v; v &= (1 << mask) - 1; }\n"
"  return clamp(v, 0, dim - 1);\n"
"}\n"
"vec4 fetch(int i, int x, int y) {\n"
"  if (i == 0) {\n"
"    x = wrapc(x, u_tdim0.z, u_tcl0.x, u_tcl0.z, u_tmk0.x, u_tdim0.x);\n"
"    y = wrapc(y, u_tdim0.w, u_tcl0.y, u_tcl0.w, u_tmk0.y, u_tdim0.y);\n"
"    return texelFetch(u_tex0, ivec2(x, y), 0);\n"
"  }\n"
"  x = wrapc(x, u_tdim1.z, u_tcl1.x, u_tcl1.z, u_tmk1.x, u_tdim1.x);\n"
"  y = wrapc(y, u_tdim1.w, u_tcl1.y, u_tcl1.w, u_tmk1.y, u_tdim1.y);\n"
"  return texelFetch(u_tex1, ivec2(x, y), 0);\n"
"}\n"
"vec4 sample_tile(int i, vec2 st) {\n"
"  vec4 par = i == 0 ? u_tpar0 : u_tpar1;\n"
"  int has = i == 0 ? u_tmk0.z : u_tmk1.z;\n"
"  if (has == 0) return vec4(0.0);\n"
"  vec2 u = vec2(st.x * par.x - par.z, st.y * par.y - par.w);\n"
"  if (u_misc.y != 1) return fetch(i, int(floor(u.x)), int(floor(u.y)));\n"
"  u -= 0.5;\n"
"  vec2 b = floor(u), f = u - b;\n"
"  int x = int(b.x), y = int(b.y);\n"
"  vec4 c00 = fetch(i, x, y);\n"
"  if (u_flags.w < 0) return mix(mix(c00, fetch(i, x + 1, y), f.x), mix(fetch(i, x, y + 1), fetch(i, x + 1, y + 1), f.x), f.y);\n"
"  if (f.x + f.y <= 1.0) {\n"
"    return c00 + f.x * (fetch(i, x + 1, y) - c00) + f.y * (fetch(i, x, y + 1) - c00);\n"
"  }\n"
"  vec4 c11 = fetch(i, x + 1, y + 1);\n"
"  return c11 + (1.0 - f.x) * (fetch(i, x, y + 1) - c11) + (1.0 - f.y) * (fetch(i, x + 1, y) - c11);\n"
"}\n"
"float cc_one(int cyc, int ra, int ch) {\n"
"  int b = ((cyc * 2 + ra) * 4) * 3 + ch;\n"
"  float A = cv[u_cc[b]], B = cv[u_cc[b + 3]], C = cv[u_cc[b + 6]], D = cv[u_cc[b + 9]];\n"
"  return clamp((A - B) * C * (255.0 / 256.0) + D, 0.0, 1.0);\n"
"}\n"
"float noise() { return fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453); }\n"
"float g_w;\n"
"vec3 do_blend(int st, vec3 pix, float a_in, float shade_a, bool force) {\n"
"  int s1 = u_bm[st * 4], bs1 = u_bm[st * 4 + 1], s2 = u_bm[st * 4 + 2], bs2 = u_bm[st * 4 + 3];\n"
"  vec3 c1 = s1 == 0 ? pix : s1 == 2 ? u_blend.rgb : u_fog.rgb;\n"
"  vec3 c2 = s2 == 0 ? pix : s2 == 2 ? u_blend.rgb : u_fog.rgb;\n"
"  float b1 = bs1 == 0 ? a_in : bs1 == 1 ? u_fog.a : bs1 == 2 ? shade_a : 0.0;\n"
"  float b2 = bs2 == 0 ? 1.0 - b1 : bs2 == 3 ? 0.0 : 1.0;\n"
"  g_w = 1.0;\n"
"  if (!force || b1 + b2 <= 0.0) { if (s1 == 1) g_w = 0.0; return c1; }\n"
"  float w1 = b1 / (b1 + b2);\n"
"  if (s2 == 1) { if (s1 == 1) return pix; g_w = w1; return c1; }\n"
"  if (s1 == 1) { g_w = 1.0 - w1; return c2; }\n"
"  return c1 * w1 + c2 * (1.0 - w1);\n"
"}\n"
"const int magic[16] = int[16](0,6,1,7, 4,2,5,3, 3,5,2,4, 7,1,6,0);\n"
"const int bayer[16] = int[16](0,4,1,5, 6,2,7,3, 1,5,0,4, 7,3,6,2);\n"
"void main() {\n"
"  int cyc = u_misc.x;\n"
"  g_w = 1.0;\n"
"  if (cyc == 3) { o_col = u_fill; o_w = vec4(1.0); return; }\n"
"  vec2 st = u_flags.z != 0 ? v_st : v_stn;\n"
"  vec4 vc = v_col;\n"
"  if (u_flags.y == 0 && u_corner > 0.0) {\n"
"    st -= u_corner * (dFdx(st) + dFdy(st));\n"
"    vc = clamp(vc - u_corner * (dFdx(vc) + dFdy(vc)), 0.0, 1.0);\n"
"  }\n"
"  st += u_seam;\n"
"  if (u_misc.y == 2) st.x = floor(st.x * 0.5) * 2.0 + 0.5;\n"   /* two texels to a pixel (do_rect) */
"  vec4 t0 = sample_tile(0, st), t1 = vec4(0.0);\n"
"  if (cyc == 1 || u_tmk1.z != 0) t1 = sample_tile(1, st);\n"
"  if (cyc == 2) {\n"
"    if (u_misc.z != 0 && floor(t0.a * 255.0 + 0.5) < u_blend.a * 255.0) discard;\n"
"    o_col = vec4(t0.rgb, 1.0); o_w = vec4(1.0); return;\n"
"  }\n"
"  for (int i = 0; i < 4; i++) { cv[4 + i] = t0[i]; cv[8 + i] = t1[i]; cv[12 + i] = u_prim[i];\n"
"    cv[16 + i] = vc[i]; cv[20 + i] = u_env[i]; cv[i] = 0.0; }\n"
"  cv[24] = 0.0; cv[25] = u_k.z; cv[26] = u_k.x; cv[27] = u_k.y;\n"
"  cv[28] = u_kc.x; cv[29] = u_kc.y; cv[30] = u_kc.z; cv[31] = u_ks.x; cv[32] = u_ks.y; cv[33] = u_ks.z;\n"
"  cv[34] = noise(); cv[35] = 0.0; cv[36] = 1.0;\n"
"  vec3 col; float a;\n"
"  int st_i = u_stage;\n"
"  if (cyc == 1) {\n"
"    col = vec3(cc_one(0, 0, 0), cc_one(0, 0, 1), cc_one(0, 0, 2)); a = cc_one(0, 1, 0);\n"
"    for (int i = 0; i < 4; i++) { float x = cv[4 + i]; cv[4 + i] = cv[8 + i]; cv[8 + i] = x; }\n"
"    cv[0] = col.r; cv[1] = col.g; cv[2] = col.b; cv[3] = a;\n"
"    col = vec3(cc_one(1, 0, 0), cc_one(1, 0, 1), cc_one(1, 0, 2)); a = cc_one(1, 1, 0);\n"
"  } else {\n"
"    col = vec3(cc_one(st_i, 0, 0), cc_one(st_i, 0, 1), cc_one(st_i, 0, 2)); a = cc_one(st_i, 1, 0);\n"
"  }\n"
"  if (u_misc.z != 0) {\n"
"    float thr = u_misc.w != 0 ? noise() * 255.0 : u_blend.a * 255.0;\n"
"    if (floor(a * 255.0 + 0.5) < floor(thr)) discard;\n"
"  }\n"
"  float cvg = 8.0;\n"
"  if (u_misc2.z != 0) { cvg = floor(a * 255.0 * 8.0 / 255.0 + 0.5); if (cvg < 0.5) discard; }\n"
"  float a_in = u_misc2.y != 0 ? clamp(cvg * 32.0 / 255.0, 0.0, 1.0) : a;\n"
"  bool force = u_misc2.x != 0;\n"
"  vec3 pix = col;\n"
"  float w = 1.0;\n"
"  if (cyc == 1) {\n"
"    pix = do_blend(0, pix, a_in, vc.a, true);\n"
"    if (force) { pix = do_blend(1, pix, a_in, vc.a, true); w = g_w; }\n"
"  } else {\n"
"    pix = do_blend(st_i, pix, a_in, vc.a, force); w = g_w;\n"
"  }\n"
"  if (u_flags.w > 0) {\n"
"    ivec2 p = ivec2(gl_FragCoord.xy);\n"
"    ivec3 ci = ivec3(floor(pix * 255.0 + 0.5));\n"
"    int dm = u_misc2.w;\n"
"    int dv = dm == 2 ? int(noise() * 8.0) : dm == 1 ? bayer[((p.y & 3) << 2) | (p.x & 3)] : magic[((p.y & 3) << 2) | (p.x & 3)];\n"
"    if (dm == 3) dv = 0;\n"
"    ivec3 q = min((ci + dv) >> 3, ivec3(31));\n"
"    if (dm == 3) q = ci >> 3;\n"
"    pix = vec3(((q << 3) | (q >> 2))) / 255.0;\n"
"  }\n"
"  o_col = vec4(pix, 1.0);\n"
"  o_w = vec4(w);\n"
"}\n";

/* ───────────────────────── the backend ───────────────────────── */

typedef struct gtarget {
    u32 addr, zaddr; int w, siz;
    GLuint fbo, tex, depth;
    GLuint nfbo, ntex, ndepth;         /* above scale 1: the same image drawn at native size, the one RDRAM is written from */
    GLuint mfbo, mcol, mdepth;         /* anti-aliasing on: the scaled image is drawn here, then resolved into tex */
    int stale, dirty, used, mdirty;    /* mdirty: mfbo has drawing tex doesn't have yet */
    int mfail;                         /* the driver wouldn't make mfbo at this size: don't ask again */
    int hv; u64 hash;                  /* hv: the texture equals RDRAM as hashed (after a write back or an upload) */
} gtarget;

/* Frame interpolation: the pictures in between a frame buffer's last task and the one before, one
   per field the game shows the same picture (OoT and MM draw every third field: two). */
#define IMAXPH 2
#define IMAXSET 3
typedef struct iset {
    u32 addr; int w, siz;              /* the frame buffer's target */
    int open, ok, nph;                 /* open: its task is being drawn; ok: no cut, nothing missed */
    u64 hash, done;                    /* the target's hash when the task ended; when (for reuse) */
    int W, H, samples;                 /* what the images were made for */
    GLuint fbo[IMAXPH], tex[IMAXPH], depth[IMAXPH], mfbo[IMAXPH], mcol[IMAXPH], mdepth[IMAXPH];
} iset;

typedef struct gl_be {
    glfn gl;
    hle_backend be;
    GLuint prog, vao, vbo, rfbo, rtex;
    GLuint pprog, pvao, psamp[2], ftex, otex;   /* the host's picture: program, samplers, fallback and overlay textures */
    GLint pu[6]; int ow, oh, ovl_on;
    int scale, rw, corner, msaa;       /* msaa: samples per pixel of the scaled images, 0 off */
    GLint u[40];
    GLuint *tex; u32 ntex;             /* texture id -> GL texture */
    gtarget tg[16]; int ntg; gtarget *cur;
    u8 *rdram;
    u32 *buf; size_t bufn;
    u32 *nbuf; size_t nbufn;
    /* frame interpolation */
    int interp, nph, dlast, dsure;     /* nph: steps to draw per task; dlast/dsure: fields per picture seen */
    iset is[IMAXSET]; u64 is_serial;
    u32 fb[4]; int nfb;                /* the frame buffers the VI has shown */
    u32 k_addr; u64 k_hash, k_field, p_field; int p_rep;
    u64 shown_mid, shown_real;
} gl_be;

enum { U_CC, U_PRIM, U_ENV, U_FOG, U_BLEND, U_FILL, U_K, U_KC, U_KS, U_MISC, U_MISC2, U_FLAGS, U_BM,
       U_STAGE, U_TEX0, U_TEX1, U_TDIM0, U_TDIM1, U_TCL0, U_TCL1, U_TMK0, U_TMK1, U_TPAR0, U_TPAR1,
       U_VP, U_RES, U_UI, U_CORNER, U_SEAM, U_T, U_COUNT };
static const char *uname[U_COUNT] = {
    "u_cc", "u_prim", "u_env", "u_fog", "u_blend", "u_fill", "u_k", "u_kc", "u_ks", "u_misc", "u_misc2",
    "u_flags", "u_bm", "u_stage", "u_tex0", "u_tex1", "u_tdim0", "u_tdim1", "u_tcl0", "u_tcl1", "u_tmk0",
    "u_tmk1", "u_tpar0", "u_tpar1", "u_vp", "u_res", "u_ui", "u_corner", "u_seam", "u_t" };

static int compile(gl_be *g, GLuint sh, const char *src, char *err, int errlen) {
    glfn *f = &g->gl;
    f->ShaderSource(sh, 1, &src, NULL);
    f->CompileShader(sh);
    GLint ok = 0;
    f->GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { GLsizei n = 0; f->GetShaderInfoLog(sh, errlen - 1, &n, err); err[n] = 0; return 0; }
    return 1;
}

static void be_exec(void *ctx, const hle_dl *dl);
static void be_sync(void *ctx, u8 *rdram, u32 addr, u32 len);
static void be_end_task(void *ctx, u8 *rdram);

static int present_init(gl_be *g, char *err, int errlen);
hle_backend *hle_gl_create(hle_get_proc get_proc, char *err, int errlen) {
    gl_be *g = (gl_be *)calloc(1, sizeof *g);
    if (!g) return NULL;
    glfn *f = &g->gl;
    void **slots = (void **)f;
    const char *names[] = {
#define F(R, N, ...) "gl" #N,
        GLFUNCS
#undef F
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        slots[i] = get_proc(names[i]);
        if (!slots[i] && strcmp(names[i], "glBindFragDataLocationIndexed")) {
            snprintf(err, (size_t)errlen, "missing %s", names[i]);
            free(g); return NULL;
        }
    }
    GLint major = 0, minor = 0;
    f->GetIntegerv(GL_MAJOR_VERSION, &major); f->GetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3 || (major == 3 && minor < 3)) {
        snprintf(err, (size_t)errlen, "OpenGL %d.%d is too old, 3.3 needed", major, minor);
        free(g); return NULL;
    }
    GLuint vs = f->CreateShader(GL_VERTEX_SHADER), fs = f->CreateShader(GL_FRAGMENT_SHADER);
    char log[4096];
    if (!compile(g, vs, VS, log, sizeof log)) { snprintf(err, (size_t)errlen, "vertex shader: %s", log); free(g); return NULL; }
    if (!compile(g, fs, FS, log, sizeof log)) { snprintf(err, (size_t)errlen, "fragment shader: %s", log); free(g); return NULL; }
    g->prog = f->CreateProgram();
    f->AttachShader(g->prog, vs); f->AttachShader(g->prog, fs);
    f->LinkProgram(g->prog);
    GLint ok = 0;
    f->GetProgramiv(g->prog, GL_LINK_STATUS, &ok);
    if (!ok) { GLsizei n = 0; f->GetProgramInfoLog(g->prog, sizeof log - 1, &n, log); log[n] = 0;
               snprintf(err, (size_t)errlen, "link: %s", log); free(g); return NULL; }
    for (int i = 0; i < U_COUNT; i++) g->u[i] = f->GetUniformLocation(g->prog, uname[i]);
    f->GenVertexArrays(1, &g->vao); f->BindVertexArray(g->vao);
    f->GenBuffers(1, &g->vbo); f->BindBuffer(GL_ARRAY_BUFFER, g->vbo);
    f->EnableVertexAttribArray(0); f->EnableVertexAttribArray(1); f->EnableVertexAttribArray(2);
    f->VertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(hle_vtx), (void *)0);
    f->VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(hle_vtx), (void *)16);
    f->VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(hle_vtx), (void *)32);
    f->EnableVertexAttribArray(3);
    f->VertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(hle_vtx), (void *)offsetof(hle_vtx, px));
    f->UseProgram(g->prog);
    f->Uniform1f(g->u[U_T], 1.f);
    if (!present_init(g, log, sizeof log)) { snprintf(err, (size_t)errlen, "%s", log); free(g); return NULL; }
    g->scale = 1;
    g->corner = getenv("HLE_NOCORNER") ? 0 : 1;      /* experiment switch for comparing */
    g->be.ctx = g; g->be.exec = be_exec; g->be.sync = be_sync; g->be.end_task = be_end_task;
    return &g->be;
}

static gl_be *G(hle_backend *be) { return (gl_be *)((char *)be - offsetof(gl_be, be)); }

/* the targets */

static void target_free(gl_be *g, gtarget *t) {
    glfn *f = &g->gl;
    if (t->fbo) f->DeleteFramebuffers(1, &t->fbo);
    if (t->tex) f->DeleteTextures(1, &t->tex);
    if (t->depth) f->DeleteRenderbuffers(1, &t->depth);
    if (t->nfbo) f->DeleteFramebuffers(1, &t->nfbo);
    if (t->ntex) f->DeleteTextures(1, &t->ntex);
    if (t->ndepth) f->DeleteRenderbuffers(1, &t->ndepth);
    if (t->mfbo) f->DeleteFramebuffers(1, &t->mfbo);
    if (t->mcol) f->DeleteRenderbuffers(1, &t->mcol);
    if (t->mdepth) f->DeleteRenderbuffers(1, &t->mdepth);
    memset(t, 0, sizeof *t);
}

static void iset_drop_all(gl_be *g);
void hle_gl_destroy(hle_backend *be) {
    if (!be) return;
    gl_be *g = G(be);
    iset_drop_all(g);
    for (int i = 0; i < g->ntg; i++) target_free(g, &g->tg[i]);
    for (u32 i = 0; i < g->ntex; i++) if (g->tex[i]) g->gl.DeleteTextures(1, &g->tex[i]);
    glfn *f = &g->gl;
    if (g->ftex) f->DeleteTextures(1, &g->ftex);
    if (g->otex) f->DeleteTextures(1, &g->otex);
    if (g->psamp[0]) f->DeleteSamplers(2, g->psamp);
    if (g->pprog) f->DeleteProgram(g->pprog);
    if (g->pvao) f->DeleteVertexArrays(1, &g->pvao);
    if (g->rfbo) { f->DeleteFramebuffers(1, &g->rfbo); f->DeleteTextures(1, &g->rtex); }
    if (g->prog) f->DeleteProgram(g->prog);
    if (g->vao) f->DeleteVertexArrays(1, &g->vao);
    if (g->vbo) f->DeleteBuffers(1, &g->vbo);
    free(g->tex); free(g->buf); free(g->nbuf); free(g);
}

void hle_gl_set_scale(hle_backend *be, int scale) {
    gl_be *g = G(be);
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    if (scale == g->scale) return;
    iset_drop_all(g);
    for (int i = 0; i < g->ntg; i++) target_free(g, &g->tg[i]);
    g->ntg = 0; g->cur = NULL;
    g->scale = scale;
}

/* anti-aliasing: samples per pixel (0 or 1 off, else 2, 4 or 8, as far as the driver goes). It only
 * applies above scale 1: what the game reads back always comes from the native copy, unsmoothed */
static void resolve(gl_be *g, gtarget *t);
static void ms_drop(gl_be *g, gtarget *t) {
    glfn *f = &g->gl;
    if (t->mfbo) f->DeleteFramebuffers(1, &t->mfbo);
    if (t->mcol) f->DeleteRenderbuffers(1, &t->mcol);
    if (t->mdepth) f->DeleteRenderbuffers(1, &t->mdepth);
    t->mfbo = t->mcol = t->mdepth = 0;
    t->mdirty = 0;
}
void hle_gl_set_msaa(hle_backend *be, int samples) {
    gl_be *g = G(be);
    int n = samples >= 8 ? 8 : samples >= 4 ? 4 : samples >= 2 ? 2 : 0;
    GLint most = 0;
    g->gl.GetIntegerv(GL_MAX_SAMPLES, &most);
    while (n > 1 && n > most) n >>= 1;
    if (n < 2) n = 0;
    if (n == g->msaa) return;
    iset_drop_all(g);
    /* keep the images (a paused game keeps its sharp picture): finish what the old samples hold
       into tex and drop them; target_get makes new ones from tex when the image is next drawn */
    for (int i = 0; i < g->ntg; i++) {
        gtarget *t = &g->tg[i];
        resolve(g, t);
        ms_drop(g, t);
        t->mfail = 0;
    }
    if (g->cur) g->gl.BindFramebuffer(GL_FRAMEBUFFER, g->cur->fbo);
    g->msaa = n;
}
int hle_gl_msaa(hle_backend *be) { return G(be)->msaa; }

static GLuint draw_fbo(const gtarget *t) { return t->mfbo ? t->mfbo : t->fbo; }

/* the multisampled image into tex, where the picture is shown and read from */
static void resolve(gl_be *g, gtarget *t) {
    if (!t->mfbo || !t->mdirty) return;
    glfn *f = &g->gl;
    int W = t->w * g->scale, H = 240 * g->scale;
    f->BindFramebuffer(GL_READ_FRAMEBUFFER, t->mfbo);
    f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, t->fbo);
    f->Disable(GL_SCISSOR_TEST);
    f->BlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    f->Enable(GL_SCISSOR_TEST);
    f->BindFramebuffer(GL_FRAMEBUFFER, g->cur ? draw_fbo(g->cur) : 0);
    t->mdirty = 0;
}

static void draw_quad(gl_be *g, GLuint tex, GLuint samp, float x, float y, float w, float h,
                      float sx, float sy, float sw, float sh, int mode, int ww, int wh);
/* tex (just loaded from RDRAM) into the multisampled image, every sample the same */
static void ms_fill(gl_be *g, gtarget *t) {
    glfn *f = &g->gl;
    int W = t->w * g->scale, H = 240 * g->scale;
    f->BindFramebuffer(GL_FRAMEBUFFER, t->mfbo);
    f->Viewport(0, 0, W, H);
    f->Disable(GL_SCISSOR_TEST); f->Disable(GL_DEPTH_TEST); f->Disable(GL_BLEND);
    f->Disable(GL_POLYGON_OFFSET_FILL);
    f->ColorMask(1, 1, 1, 1);
    f->UseProgram(g->pprog);
    f->BindVertexArray(g->pvao);
    f->Uniform1i(g->pu[4], 0);
    /* the picture program puts its first row at the top of the window; images here keep it at the bottom */
    draw_quad(g, t->tex, g->psamp[0], 0.f, (float)H, (float)W, (float)-H, 0.f, 0.f, (float)W, (float)H, 1, W, H);
    f->UseProgram(g->prog);
    f->BindVertexArray(g->vao);
    f->BindBuffer(GL_ARRAY_BUFFER, g->vbo);
    f->Uniform1i(g->u[U_TEX0], 0); f->Uniform1i(g->u[U_TEX1], 1);
    t->mdirty = 0;
}

/* the multisampled copy of t, if anti-aliasing is on and the driver can; 1 if t has one */
static int ms_make(gl_be *g, gtarget *t) {
    if (t->mfbo) return 1;
    if (g->msaa < 2 || g->scale < 2 || t->mfail) return 0;
    glfn *f = &g->gl;
    int W = t->w * g->scale, H = 240 * g->scale;
    f->GenRenderbuffers(1, &t->mcol); f->BindRenderbuffer(GL_RENDERBUFFER, t->mcol);
    f->RenderbufferStorageMultisample(GL_RENDERBUFFER, g->msaa, GL_RGBA8, W, H);
    f->GenRenderbuffers(1, &t->mdepth); f->BindRenderbuffer(GL_RENDERBUFFER, t->mdepth);
    f->RenderbufferStorageMultisample(GL_RENDERBUFFER, g->msaa, GL_DEPTH_COMPONENT24, W, H);
    f->GenFramebuffers(1, &t->mfbo); f->BindFramebuffer(GL_FRAMEBUFFER, t->mfbo);
    f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t->mcol);
    f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->mdepth);
    if (f->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        ms_drop(g, t);                    /* the driver won't: this image goes without */
        t->mfail = 1;
        return 0;
    }
    return 1;
}

static void target_hash(gl_be *g, gtarget *t);
static void upload_target(gl_be *g, gtarget *t) {
    glfn *f = &g->gl;
    int w = t->w, h = 240, s = g->scale;
    size_t need = (size_t)w * s * h * s;
    if (g->bufn < need) { g->buf = (u32 *)realloc(g->buf, need * 4); g->bufn = need; }
    if (t->ntex && g->nbufn < (size_t)w * h) { g->nbuf = (u32 *)realloc(g->nbuf, (size_t)w * h * 4); g->nbufn = (size_t)w * h; }
    u32 bpp = t->siz == 3 ? 4 : 2;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            u32 off = t->addr + ((u32)y * (u32)w + (u32)x) * bpp;
            u32 px;
            if (off + bpp > RDRAM_SIZE) px = 0xFF000000u;
            else if (bpp == 2) {
                u32 v = be16(g->rdram + off);
                u32 r = v >> 11, gg = (v >> 6) & 31, b = (v >> 1) & 31;
                px = ((v & 1) ? 0xFF000000u : 0) | (((b << 3) | (b >> 2)) << 16) | (((gg << 3) | (gg >> 2)) << 8) |
                     ((r << 3) | (r >> 2));
            } else {
                u32 v = be32(g->rdram + off);
                px = ((v & 0xFF) << 24) | (((v >> 8) & 255) << 16) | (((v >> 16) & 255) << 8) | (v >> 24);
            }
            if (t->ntex) g->nbuf[(size_t)y * (size_t)w + (size_t)x] = px;
            for (int dy = 0; dy < s; dy++)
                for (int dx = 0; dx < s; dx++) g->buf[(size_t)(y * s + dy) * (size_t)(w * s) + (size_t)(x * s + dx)] = px;
        }
    }
    f->BindTexture(GL_TEXTURE_2D, t->tex);
    f->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w * s, h * s, GL_RGBA, GL_UNSIGNED_BYTE, g->buf);
    if (t->ntex) {
        f->BindTexture(GL_TEXTURE_2D, t->ntex);
        f->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, g->nbuf);
    }
    target_hash(g, t);
}

static u64 hash_rdram(const u8 *p, u32 len) {
    u64 h = 0xcbf29ce484222325ull;
    for (u32 i = 0; i + 8 <= len; i += 8) {
        u64 v; memcpy(&v, p + i, 8);
        h = (h ^ v) * 0x100000001b3ull;
        h ^= h >> 29;
    }
    return h;
}
static u32 target_len(const gtarget *t) {
    u32 len = (u32)t->w * 240 * (t->siz == 3 ? 4 : 2);
    if (t->addr >= RDRAM_SIZE) return 0;
    if (t->addr + len > RDRAM_SIZE) len = RDRAM_SIZE - t->addr;
    return len & ~7u;
}
static void target_hash(gl_be *g, gtarget *t) {
    t->hash = hash_rdram(g->rdram + t->addr, target_len(t)); t->hv = 1;
}

static gtarget *target_find(gl_be *g, u32 addr, int w, int siz);
static void writeback(gl_be *g, gtarget *t);
static gtarget *target_get(gl_be *g, u32 addr, u32 zaddr, int w, int siz) {
    glfn *f = &g->gl;
    gtarget *t = NULL;
    for (int i = 0; i < g->ntg; i++)
        if (g->tg[i].addr == addr && g->tg[i].w == w && g->tg[i].siz == siz) { t = &g->tg[i]; break; }
    if (!t) {
        if (g->ntg == 16) { target_free(g, &g->tg[0]); memmove(&g->tg[0], &g->tg[1], 15 * sizeof(gtarget)); g->ntg--; }
        t = &g->tg[g->ntg++];
        memset(t, 0, sizeof *t);
        t->addr = addr; t->zaddr = zaddr; t->w = w; t->siz = siz; t->stale = 1;
        int W = w * g->scale, H = 240 * g->scale;
        f->GenTextures(1, &t->tex); f->BindTexture(GL_TEXTURE_2D, t->tex);
        f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        f->GenRenderbuffers(1, &t->depth); f->BindRenderbuffer(GL_RENDERBUFFER, t->depth);
        f->RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
        f->GenFramebuffers(1, &t->fbo); f->BindFramebuffer(GL_FRAMEBUFFER, t->fbo);
        f->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
        f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->depth);
        if (g->scale > 1) {
            /* what the console sees of this image is drawn natively, whatever the render scale, so
               nothing the game reads back depends on it */
            f->GenTextures(1, &t->ntex); f->BindTexture(GL_TEXTURE_2D, t->ntex);
            f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, 240, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            f->GenRenderbuffers(1, &t->ndepth); f->BindRenderbuffer(GL_RENDERBUFFER, t->ndepth);
            f->RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, 240);
            f->GenFramebuffers(1, &t->nfbo); f->BindFramebuffer(GL_FRAMEBUFFER, t->nfbo);
            f->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->ntex, 0);
            f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->ndepth);
        }
    }
    t->zaddr = zaddr;
    /* images that share RDRAM with this one (a 64-wide scratch image and the 320-wide frame buffer
       at the same address, say) are separate textures here. Write the other one back first, then
       reload whichever of the two is out of date from RDRAM when it is next used. */
    u32 tend = t->addr + (u32)t->w * 240 * (t->siz == 3 ? 4 : 2);
    for (int i = 0; i < g->ntg; i++) {
        gtarget *o = &g->tg[i];
        if (o == t) continue;
        u32 oend = o->addr + (u32)o->w * 240 * (o->siz == 3 ? 4 : 2);
        if (o->addr >= tend || t->addr >= oend) continue;
        if (o->dirty) { writeback(g, o); t->stale = 1; }
        o->stale = 1;
    }
    if (!t->mfbo && ms_make(g, t) && !t->stale) {
        /* anti-aliasing just came on: carry the picture over (the depth starts afresh) */
        ms_fill(g, t);
        f->BindFramebuffer(GL_FRAMEBUFFER, t->mfbo);
        f->DepthMask(1); f->Disable(GL_SCISSOR_TEST);
        f->ClearDepth(1.0); f->Clear(GL_DEPTH_BUFFER_BIT);
        f->Enable(GL_SCISSOR_TEST);
    }
    f->BindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    if (t->stale) {
        upload_target(g, t);
        if (t->mfbo) ms_fill(g, t);
        f->BindFramebuffer(GL_FRAMEBUFFER, draw_fbo(t));
        f->ColorMask(1, 1, 1, 1); f->DepthMask(1);
        f->Disable(GL_SCISSOR_TEST);
        f->ClearDepth(1.0); f->Clear(GL_DEPTH_BUFFER_BIT);
        if (t->nfbo) {
            f->BindFramebuffer(GL_FRAMEBUFFER, t->nfbo);
            f->Disable(GL_SCISSOR_TEST);
            f->Clear(GL_DEPTH_BUFFER_BIT);
            f->BindFramebuffer(GL_FRAMEBUFFER, draw_fbo(t));
        }
        f->Enable(GL_SCISSOR_TEST);
        t->stale = 0;
    }
    f->BindFramebuffer(GL_FRAMEBUFFER, draw_fbo(t));
    f->Viewport(0, 0, w * g->scale, 240 * g->scale);
    return t;
}

/* an image back into RDRAM, as the RDP leaves it */
static void read_native(gl_be *g, gtarget *t, u32 *out) {
    glfn *f = &g->gl;
    f->BindFramebuffer(GL_FRAMEBUFFER, t->nfbo ? t->nfbo : t->fbo);
    f->PixelStorei(GL_PACK_ALIGNMENT, 4);
    f->ReadPixels(0, 0, t->w, 240, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

static void writeback(gl_be *g, gtarget *t) {
    int w = t->w;
    size_t need = (size_t)w * 240;
    u32 *px = (u32 *)malloc(need * 4);
    if (!px) return;
    read_native(g, t, px);
    u32 bpp = t->siz == 3 ? 4 : 2;
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < w; x++) {
            u32 off = t->addr + ((u32)y * (u32)w + (u32)x) * bpp;
            if (off + bpp > RDRAM_SIZE) continue;
            u32 c = px[(size_t)y * (size_t)w + (size_t)x];
            u32 r = c & 255, gg = (c >> 8) & 255, b = (c >> 16) & 255, a = c >> 24;
            if (bpp == 2) wbe16(g->rdram + off, (u16)((r >> 3) << 11 | (gg >> 3) << 6 | (b >> 3) << 1 | (a >= 128)));
            else wbe32(g->rdram + off, r << 24 | gg << 16 | b << 8 | (a & 0xF8) | 7);
        }
    free(px);
    t->dirty = 0;
    target_hash(g, t);
}

static void be_sync(void *ctx, u8 *rdram, u32 addr, u32 len) {
    gl_be *g = (gl_be *)ctx;
    g->rdram = rdram;
    for (int i = 0; i < g->ntg; i++) {
        gtarget *t = &g->tg[i];
        u32 end = t->addr + (u32)t->w * 240 * (t->siz == 3 ? 4 : 2);
        if (t->dirty && addr < end && addr + len > t->addr) writeback(g, t);
    }
}

static void iset_close(gl_be *g);
static void be_end_task(void *ctx, u8 *rdram) {
    gl_be *g = (gl_be *)ctx;
    g->rdram = rdram;
    for (int i = 0; i < g->ntg; i++) {
        if (g->tg[i].dirty) writeback(g, &g->tg[i]);
        resolve(g, &g->tg[i]);
        g->tg[i].stale = 1;
    }
    iset_close(g);
}

/* drawing */

/* the image drawn here that the game now draws from (MM's motion blur copies each picture and lays it over the
   next), if RDRAM still holds what was drawn: the scaled image is then as good a copy, and stays sharp */
static gtarget *drawn_src(gl_be *g, const hle_tile_ref *r) {
    if (!r->src || g->scale < 2) return NULL;
    gtarget *t = target_find(g, r->src, r->w, 2);
    if (!t || t == g->cur || t->dirty || !t->hv || r->h > 240) return NULL;
    return hash_rdram(g->rdram + t->addr, target_len(t)) == t->hash ? t : NULL;
}

static void set_tile(gl_be *g, int i, const hle_tile_ref *r, int scaled) {
    glfn *f = &g->gl;
    gtarget *t = scaled ? drawn_src(g, r) : NULL;
    if (t) resolve(g, t);
    f->ActiveTexture(GL_TEXTURE0 + (GLenum)i);
    if (t) {
        int sc = g->scale;
        f->BindTexture(GL_TEXTURE_2D, t->tex);
        f->Uniform4i(g->u[i ? U_TDIM1 : U_TDIM0], r->w * sc, r->h * sc, r->w * sc - 1, r->h * sc - 1);
        f->Uniform4i(g->u[i ? U_TCL1 : U_TCL0], 1, 1, 0, 0);
        f->Uniform4i(g->u[i ? U_TMK1 : U_TMK0], 0, 0, 1, 0);
        f->Uniform4f(g->u[i ? U_TPAR1 : U_TPAR0], (float)sc, (float)sc, 0.f, 0.f);
        return;
    }
    f->BindTexture(GL_TEXTURE_2D, r->tex && r->tex < g->ntex ? g->tex[r->tex] : 0);
    f->Uniform4i(g->u[i ? U_TDIM1 : U_TDIM0], r->w, r->h, r->smax, r->tmax);
    f->Uniform4i(g->u[i ? U_TCL1 : U_TCL0], r->clamp_s, r->clamp_t, r->mirror_s, r->mirror_t);
    f->Uniform4i(g->u[i ? U_TMK1 : U_TMK0], r->mask_s, r->mask_t, r->tex ? 1 : 0, 0);
    f->Uniform4f(g->u[i ? U_TPAR1 : U_TPAR0], r->scale_s, r->scale_t, r->sl, r->tl);
}

static void set_pass(gl_be *g, const hle_state *s, int sc);
static void apply_state(gl_be *g, const hle_state *s) {
    glfn *f = &g->gl;
    const rdp_modes *m = &s->m;
    GLint cc[48];
    for (int c = 0; c < 2; c++) for (int r = 0; r < 2; r++) for (int k = 0; k < 4; k++) for (int ch = 0; ch < 3; ch++)
        cc[((c * 2 + r) * 4 + k) * 3 + ch] = s->cc_ix[c][r][k][ch];
    f->Uniform1iv(g->u[U_CC], 48, cc);
    f->Uniform4f(g->u[U_PRIM], s->prim[0] / 255.f, s->prim[1] / 255.f, s->prim[2] / 255.f, s->prim[3] / 255.f);
    f->Uniform4f(g->u[U_ENV], s->env[0] / 255.f, s->env[1] / 255.f, s->env[2] / 255.f, s->env[3] / 255.f);
    f->Uniform4f(g->u[U_FOG], s->fog[0] / 255.f, s->fog[1] / 255.f, s->fog[2] / 255.f, s->fog[3] / 255.f);
    f->Uniform4f(g->u[U_BLEND], s->blend[0] / 255.f, s->blend[1] / 255.f, s->blend[2] / 255.f, s->blend[3] / 255.f);
    f->Uniform4f(g->u[U_K], s->convert[4] / 255.f, s->convert[5] / 255.f, s->prim_lod_frac / 255.f, 0);
    f->Uniform4f(g->u[U_KC], s->key_center[0] / 255.f, s->key_center[1] / 255.f, s->key_center[2] / 255.f, 0);
    f->Uniform4f(g->u[U_KS], s->key_scale[0] / 255.f, s->key_scale[1] / 255.f, s->key_scale[2] / 255.f, 0);
    int bpp16 = g->cur && g->cur->siz == 2;
    float fr, fg, fb, fa;
    if (bpp16) {
        u32 c = s->fill >> 16;
        fr = ((c >> 11) & 31) / 31.f; fg = ((c >> 6) & 31) / 31.f; fb = ((c >> 1) & 31) / 31.f; fa = (float)(c & 1);
    } else { fr = (s->fill >> 24) / 255.f; fg = ((s->fill >> 16) & 255) / 255.f; fb = ((s->fill >> 8) & 255) / 255.f; fa = (s->fill & 255) / 255.f; }
    f->Uniform4f(g->u[U_FILL], fr, fg, fb, fa);
    f->Uniform4i(g->u[U_MISC2], m->force_blend, m->alpha_cvg_sel, m->cvg_x_alpha, m->rgb_dither);
    GLint bm[8];
    for (int i = 0; i < 8; i++) bm[i] = m->bm[i >> 2][i & 3];
    f->Uniform1iv(g->u[U_BM], 8, bm);
    f->Uniform1i(g->u[U_STAGE], m->stage);
    f->Uniform4f(g->u[U_VP], s->vp_scale[0] / 4.f, s->vp_scale[1] / 4.f, s->vp_trans[0] / 4.f, s->vp_trans[1] / 4.f);
    set_tile(g, 1, &s->tile[1], 1);
    set_tile(g, 0, &s->tile[0], 1);
    /* depth */
    if ((s->depth_test || s->depth_write)) {
        f->Enable(GL_DEPTH_TEST);
        f->DepthFunc(s->depth_test ? GL_LEQUAL : GL_ALWAYS);
        f->DepthMask(s->depth_write ? 1 : 0);
    } else f->Disable(GL_DEPTH_TEST);
    if (m->z_mode == 3) { f->Enable(GL_POLYGON_OFFSET_FILL); f->PolygonOffset(-2.f, -2.f); }
    else f->Disable(GL_POLYGON_OFFSET_FILL);
    /* blending against the image: only where the blender reads it */
    int mem = 0;
    if (m->cycle == 1) mem = m->bm[0][0] == 1 || m->bm[0][2] == 1 || m->bm[1][0] == 1 || m->bm[1][2] == 1;
    else if (m->cycle == 0) mem = m->bm[m->stage][0] == 1 || m->bm[m->stage][2] == 1;
    if (m->cycle < 2 && mem) { f->Enable(GL_BLEND); f->BlendFuncSeparate(GL_SRC1_ALPHA, GL_ONE_MINUS_SRC1_ALPHA, GL_ONE, GL_ZERO); }
    else f->Disable(GL_BLEND);
    set_pass(g, s, g->scale);
}

/* what depends on the size of the image drawn to: the scissor, and how close to the RDP it is. The native image is
   the one the game may read back, so it gets the RDP's 16-bit dither and three-point filter; the scaled one is only
   looked at, and both would show there (a dither four pixels wide, diamonds along every texture edge) */
static void set_pass(gl_be *g, const hle_state *s, int sc) {
    glfn *f = &g->gl;
    const rdp_modes *m = &s->m;
    int bpp16 = g->cur && g->cur->siz == 2;
    f->Uniform1f(g->u[U_UI], s->ui ? 0.75f : 1.f);
    int seam = sc > 1 ? s->seam : 0;
    f->Uniform1f(g->u[U_CORNER], g->corner && !seam ? 0.5f * (float)sc : 0.f);
    f->Uniform2f(g->u[U_SEAM], seam & 1 ? 0.5f / s->tile[0].scale_s : 0.f, seam & 2 ? 0.5f / s->tile[0].scale_t : 0.f);
    f->Uniform4i(g->u[U_FLAGS], s->shade, s->direct, m->persp, sc > 1 ? -1 : bpp16);
    /* a pre-rendered room or a saved screen is a picture 320 wide: above native its texels are blocks of
       several pixels each, so it is filtered there (the native pass, which the game may read back, stays exact) */
    f->Uniform4i(g->u[U_MISC], m->cycle, s->smooth && sc > 1 ? 1 : m->bilerp, m->alpha_cmp, m->dither_alpha);
    int x0 = s->sc_x0, x1 = s->sc_x1;
    if (s->ui) {    /* 2D squeezed to 4:3 is squeezed inside its scissor too, or a label clipped to its box loses its left side */
        float c = 0.5f * (float)g->cur->w;
        x0 = (int)floorf(c + ((float)x0 - c) * 0.75f);
        x1 = (int)ceilf(c + ((float)x1 - c) * 0.75f);
    }
    if (s->box) {   /* a room whose painted picture is 4:3: nothing beside it */
        int e = g->cur->w / 8;
        if (x0 < e) x0 = e;
        if (x1 > g->cur->w - e) x1 = g->cur->w - e;
    }
    if (x0 < 0) x0 = 0;
    if (x1 > g->cur->w) x1 = g->cur->w;
    int y0 = s->sc_y0 < 0 ? 0 : s->sc_y0, y1 = s->sc_y1 > 240 ? 240 : s->sc_y1;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    f->Scissor(x0 * sc, y0 * sc, (x1 - x0) * sc, (y1 - y0) * sc);
}

static void shadow_bind(gl_be *g, gtarget *t) {
    g->gl.BindFramebuffer(GL_FRAMEBUFFER, t->nfbo);
    g->gl.Viewport(0, 0, t->w, 240);
}
static void main_bind(gl_be *g, gtarget *t) {
    g->gl.BindFramebuffer(GL_FRAMEBUFFER, draw_fbo(t));
    g->gl.Viewport(0, 0, t->w * g->scale, 240 * g->scale);
}

static int target_stale(gl_be *g, u32 addr, int w, int siz);
static void iset_open(gl_be *g, gtarget *t);
static void iset_spoil(gl_be *g);
static void interp_passes(gl_be *g, const hle_dl *dl, gtarget *cur0);
static void be_exec(void *ctx, const hle_dl *dl) {
    gl_be *g = (gl_be *)ctx;
    glfn *f = &g->gl;
    g->rdram = dl->rdram;
    gtarget *cur0 = g->cur;
    f->UseProgram(g->prog);
    f->BindVertexArray(g->vao);
    f->BindBuffer(GL_ARRAY_BUFFER, g->vbo);
    if (dl->nverts) f->BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)dl->nverts * (GLsizeiptr)sizeof(hle_vtx), dl->verts, GL_STREAM_DRAW);
    f->Disable(GL_CULL_FACE);
    f->Enable(GL_DEPTH_CLAMP);
    f->Enable(GL_SCISSOR_TEST);
    f->Uniform1i(g->u[U_TEX0], 0); f->Uniform1i(g->u[U_TEX1], 1);
    f->Uniform1f(g->u[U_T], 1.f);
    f->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    int sc = g->scale;
    if (dl->cut) iset_spoil(g);       /* the camera cut: nothing to move between */
    for (u32 i = 0; i < dl->nops; i++) {
        const hle_op *o = &dl->ops[i];
        switch (o->kind) {
        case HOP_TEXRESET:
            iset_spoil(g);            /* the in-between passes would want the textures before this */
            for (u32 k = 0; k < g->ntex; k++) if (g->tex[k]) f->DeleteTextures(1, &g->tex[k]);
            memset(g->tex, 0, g->ntex * sizeof(GLuint));
            break;
        case HOP_TEX: {
            if (o->id >= g->ntex) {
                u32 nn = g->ntex ? g->ntex : 256;
                while (nn <= o->id) nn *= 2;
                g->tex = (GLuint *)realloc(g->tex, nn * sizeof(GLuint));
                memset(g->tex + g->ntex, 0, (nn - g->ntex) * sizeof(GLuint));
                g->ntex = nn;
            }
            GLuint *t = &g->tex[o->id];
            if (*t) f->DeleteTextures(1, t);
            f->ActiveTexture(GL_TEXTURE0);
            f->GenTextures(1, t); f->BindTexture(GL_TEXTURE_2D, *t);
            f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, o->w, o->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, dl->pixels + o->first);
            f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            break;
        }
        case HOP_TARGET: {
            int fresh = g->interp && g->nph > 0 && target_stale(g, o->addr, o->w, o->siz);
            g->cur = target_get(g, o->addr, o->zaddr, o->w, o->siz);
            if (fresh) iset_open(g, g->cur);
            f->Uniform2f(g->u[U_RES], (float)o->w, 240.f);
            break;
        }
        case HOP_FILL:
            if (!g->cur) break;
            f->Disable(GL_BLEND);
            f->ColorMask(1, 1, 1, 1);
            f->ClearColor(o->color[0], o->color[1], o->color[2], o->color[3]);
            f->Scissor(o->x0 * sc, o->y0 * sc, (o->x1 - o->x0) * sc, (o->y1 - o->y0) * sc);
            f->Clear(GL_COLOR_BUFFER_BIT);
            if (g->cur->nfbo) {
                shadow_bind(g, g->cur);
                f->Scissor(o->x0, o->y0, o->x1 - o->x0, o->y1 - o->y0);
                f->Clear(GL_COLOR_BUFFER_BIT);
                main_bind(g, g->cur);
            }
            g->cur->dirty = 1;
            if (g->cur->mfbo) g->cur->mdirty = 1;
            break;
        case HOP_CLEARZ:
            if (!g->cur) break;
            f->DepthMask(1);
            f->Scissor(o->x0 * sc, o->y0 * sc, (o->x1 - o->x0) * sc, (o->y1 - o->y0) * sc);
            f->ClearDepth(1.0);
            f->Clear(GL_DEPTH_BUFFER_BIT);
            if (g->cur->nfbo) {
                shadow_bind(g, g->cur);
                f->Scissor(o->x0, o->y0, o->x1 - o->x0, o->y1 - o->y0);
                f->Clear(GL_DEPTH_BUFFER_BIT);
                main_bind(g, g->cur);
            }
            break;
        case HOP_TRIS:
            if (!g->cur) break;
            apply_state(g, &dl->states[o->state]);
            f->DrawArrays(GL_TRIANGLES, (GLint)o->first, (GLsizei)o->count);
            if (g->cur->nfbo) {
                shadow_bind(g, g->cur);
                const hle_state *s = &dl->states[o->state];
                set_pass(g, s, 1);
                for (int k = 1; k >= 0; k--) if (s->tile[k].src) set_tile(g, k, &s->tile[k], 0);
                f->DrawArrays(GL_TRIANGLES, (GLint)o->first, (GLsizei)o->count);
                main_bind(g, g->cur);
            }
            g->cur->dirty = 1;
            if (g->cur->mfbo) g->cur->mdirty = 1;
            break;
        default: break;
        }
    }
    if (g->interp) interp_passes(g, dl, cur0);
}

/* ───────────────────────── frame interpolation ─────────────────────────
 * OoT and MM show each picture for three fields. With this on, the task that draws a frame
 * buffer is drawn again into one image per extra field, every vertex moved part of the way from
 * where it was in the task before (the front end's a_prev) to where it is now. When the VI goes
 * to that frame buffer the in-between images are shown first, one per field, then the real one:
 * motion at the field rate, two fields later than it would otherwise be. The real image, the one
 * written back and read by the game, is drawn exactly as without. */

static gtarget *target_find(gl_be *g, u32 addr, int w, int siz) {
    for (int i = 0; i < g->ntg; i++)
        if (g->tg[i].addr == addr && g->tg[i].w == w && g->tg[i].siz == siz) return &g->tg[i];
    return NULL;
}
static int target_stale(gl_be *g, u32 addr, int w, int siz) {
    gtarget *t = target_find(g, addr, w, siz);
    return t ? t->stale : 1;
}

static void iset_free(gl_be *g, iset *s) {
    glfn *f = &g->gl;
    for (int k = 0; k < IMAXPH; k++) {
        if (s->fbo[k]) f->DeleteFramebuffers(1, &s->fbo[k]);
        if (s->tex[k]) f->DeleteTextures(1, &s->tex[k]);
        if (s->depth[k]) f->DeleteRenderbuffers(1, &s->depth[k]);
        if (s->mfbo[k]) f->DeleteFramebuffers(1, &s->mfbo[k]);
        if (s->mcol[k]) f->DeleteRenderbuffers(1, &s->mcol[k]);
        if (s->mdepth[k]) f->DeleteRenderbuffers(1, &s->mdepth[k]);
    }
    memset(s, 0, sizeof *s);
}
static void iset_drop_all(gl_be *g) {
    for (int i = 0; i < IMAXSET; i++) iset_free(g, &g->is[i]);
}

/* image k of s, the size and samples s was set up for; 0 if the driver won't */
static int iset_alloc(gl_be *g, iset *s, int k) {
    glfn *f = &g->gl;
    int W = s->W, H = s->H;
    f->GenTextures(1, &s->tex[k]); f->BindTexture(GL_TEXTURE_2D, s->tex[k]);
    f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    f->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    f->GenRenderbuffers(1, &s->depth[k]); f->BindRenderbuffer(GL_RENDERBUFFER, s->depth[k]);
    f->RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
    f->GenFramebuffers(1, &s->fbo[k]); f->BindFramebuffer(GL_FRAMEBUFFER, s->fbo[k]);
    f->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->tex[k], 0);
    f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s->depth[k]);
    if (f->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return 0;
    if (s->samples) {
        f->GenRenderbuffers(1, &s->mcol[k]); f->BindRenderbuffer(GL_RENDERBUFFER, s->mcol[k]);
        f->RenderbufferStorageMultisample(GL_RENDERBUFFER, s->samples, GL_RGBA8, W, H);
        f->GenRenderbuffers(1, &s->mdepth[k]); f->BindRenderbuffer(GL_RENDERBUFFER, s->mdepth[k]);
        f->RenderbufferStorageMultisample(GL_RENDERBUFFER, s->samples, GL_DEPTH_COMPONENT24, W, H);
        f->GenFramebuffers(1, &s->mfbo[k]); f->BindFramebuffer(GL_FRAMEBUFFER, s->mfbo[k]);
        f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s->mcol[k]);
        f->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s->mdepth[k]);
        if (f->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return 0;
    }
    return 1;
}
static GLuint iset_fbo(const iset *s, int k) { return s->mfbo[k] ? s->mfbo[k] : s->fbo[k]; }

/* a task starts drawing t: if t is one of the frame buffers the VI shows, its in-between images
   start from what t holds now (what RDRAM had), with their depth cleared as t's was */
static void iset_open(gl_be *g, gtarget *t) {
    glfn *f = &g->gl;
    int known = 0;
    for (int i = 0; i < g->nfb; i++) if (g->fb[i] == t->addr) known = 1;
    if (!known) return;
    iset *s = NULL;
    for (int i = 0; i < IMAXSET && !s; i++) if (g->is[i].addr == t->addr) s = &g->is[i];
    if (s && s->open) return;         /* drawn into again in the same task: carry on */
    for (int i = 0; i < IMAXSET && !s; i++) if (!g->is[i].addr) s = &g->is[i];
    if (!s)                            /* else the one finished longest ago */
        for (int i = 0; i < IMAXSET; i++)
            if (!g->is[i].open && (!s || g->is[i].done < s->done)) s = &g->is[i];
    if (!s || s->open) return;
    int W = t->w * g->scale, H = 240 * g->scale, sm = t->mfbo ? g->msaa : 0;
    if (s->W != W || s->H != H || s->samples != sm) { iset_free(g, s); s->W = W; s->H = H; s->samples = sm; }
    for (int k = 0; k < g->nph; k++)
        if (!s->fbo[k] && !iset_alloc(g, s, k)) { iset_free(g, s); f->BindFramebuffer(GL_FRAMEBUFFER, draw_fbo(t)); return; }
    s->addr = t->addr; s->w = t->w; s->siz = t->siz;
    s->nph = g->nph; s->open = 1; s->ok = 1; s->hash = 0;
    f->Disable(GL_SCISSOR_TEST);
    f->ColorMask(1, 1, 1, 1); f->DepthMask(1); f->ClearDepth(1.0);
    for (int k = 0; k < s->nph; k++) {
        f->BindFramebuffer(GL_READ_FRAMEBUFFER, draw_fbo(t));
        f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, iset_fbo(s, k));
        f->BlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        f->BindFramebuffer(GL_FRAMEBUFFER, iset_fbo(s, k));
        f->Clear(GL_DEPTH_BUFFER_BIT);
    }
    f->Enable(GL_SCISSOR_TEST);
    f->BindFramebuffer(GL_FRAMEBUFFER, draw_fbo(t));
}

/* the sets being drawn can't be trusted this task */
static void iset_spoil(gl_be *g) {
    for (int i = 0; i < IMAXSET; i++) if (g->is[i].open) g->is[i].ok = 0;
}

static iset *iset_drawing(gl_be *g, const gtarget *t) {
    if (!t) return NULL;
    for (int i = 0; i < IMAXSET; i++) {
        iset *s = &g->is[i];
        if (s->open && s->ok && s->addr == t->addr && s->w == t->w && s->siz == t->siz) return s;
    }
    return NULL;
}

/* the ops just drawn, again into each open set's images: only what lands on its frame buffer */
static void interp_passes(gl_be *g, const hle_dl *dl, gtarget *cur0) {
    glfn *f = &g->gl;
    int most = 0;
    for (int i = 0; i < IMAXSET; i++) if (g->is[i].open && g->is[i].ok && g->is[i].nph > most) most = g->is[i].nph;
    if (!most) return;
    gtarget *end = g->cur;
    int sc = g->scale;
    for (int k = 0; k < most; k++) {
        gtarget *t = cur0;
        iset *s = iset_drawing(g, t);
        int bound = 0;
        g->cur = t;
        if (t) f->Uniform2f(g->u[U_RES], (float)t->w, 240.f);
        for (u32 i = 0; i < dl->nops; i++) {
            const hle_op *o = &dl->ops[i];
            if (o->kind == HOP_TARGET) {
                t = target_find(g, o->addr, o->w, o->siz);
                g->cur = t;
                s = iset_drawing(g, t);
                bound = 0;
                f->Uniform2f(g->u[U_RES], (float)o->w, 240.f);
                continue;
            }
            if (!s || k >= s->nph) continue;
            if (o->kind != HOP_FILL && o->kind != HOP_CLEARZ && o->kind != HOP_TRIS) continue;
            if (!bound) {
                f->BindFramebuffer(GL_FRAMEBUFFER, iset_fbo(s, k));
                f->Viewport(0, 0, s->W, s->H);
                f->Uniform1f(g->u[U_T], (float)(k + 1) / (float)(s->nph + 1));
                bound = 1;
            }
            switch (o->kind) {
            case HOP_FILL:
                f->Disable(GL_BLEND);
                f->ColorMask(1, 1, 1, 1);
                f->ClearColor(o->color[0], o->color[1], o->color[2], o->color[3]);
                f->Scissor(o->x0 * sc, o->y0 * sc, (o->x1 - o->x0) * sc, (o->y1 - o->y0) * sc);
                f->Clear(GL_COLOR_BUFFER_BIT);
                break;
            case HOP_CLEARZ:
                f->DepthMask(1);
                f->Scissor(o->x0 * sc, o->y0 * sc, (o->x1 - o->x0) * sc, (o->y1 - o->y0) * sc);
                f->ClearDepth(1.0);
                f->Clear(GL_DEPTH_BUFFER_BIT);
                break;
            default:
                apply_state(g, &dl->states[o->state]);
                if (dl->states[o->state].tile[0].src) f->BindFramebuffer(GL_FRAMEBUFFER, iset_fbo(s, k));
                f->DrawArrays(GL_TRIANGLES, (GLint)o->first, (GLsizei)o->count);
                break;
            }
        }
    }
    f->Uniform1f(g->u[U_T], 1.f);
    g->cur = end;
    if (end) { main_bind(g, end); f->Uniform2f(g->u[U_RES], (float)end->w, 240.f); }
}

/* the task is over: the sets drawn are ready to show while their frame buffer holds what it wrote */
static void iset_close(gl_be *g) {
    glfn *f = &g->gl;
    int any = 0;
    for (int i = 0; i < IMAXSET; i++) {
        iset *s = &g->is[i];
        if (!s->open) continue;
        s->open = 0; any = 1;
        gtarget *t = target_find(g, s->addr, s->w, s->siz);
        if (!t || !t->hv) s->ok = 0;
        else s->hash = t->hash;
        s->done = ++g->is_serial;
        for (int k = 0; k < s->nph; k++) {
            if (!s->mfbo[k]) continue;
            f->BindFramebuffer(GL_READ_FRAMEBUFFER, s->mfbo[k]);
            f->BindFramebuffer(GL_DRAW_FRAMEBUFFER, s->fbo[k]);
            f->Disable(GL_SCISSOR_TEST);
            f->BlitFramebuffer(0, 0, s->W, s->H, 0, 0, s->W, s->H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            f->Enable(GL_SCISSOR_TEST);
        }
    }
    if (any) f->BindFramebuffer(GL_FRAMEBUFFER, g->cur ? draw_fbo(g->cur) : 0);
}

/* at present: t is the VI's image. Learns the frame buffers and how many fields a picture stays,
   and gives the in-between image to show instead of t this field, or 0 for t itself */
static GLuint interp_pick(gl_be *g, n64 *n, const gtarget *t) {
    int known = 0;
    for (int i = 0; i < g->nfb; i++) if (g->fb[i] == t->addr) known = 1;
    if (!known) {
        if (g->nfb == 4) { memmove(g->fb, g->fb + 1, 3 * sizeof g->fb[0]); g->nfb--; }
        g->fb[g->nfb++] = t->addr;
    }
    u64 fl = n->scan.fields;
    if (t->addr != g->k_addr || t->hash != g->k_hash) {
        u64 d = fl - g->k_field;
        if (g->k_field && d >= 1 && d <= 8) {
            if ((int)d == g->dlast) { if (g->dsure < 8) g->dsure++; }
            else { g->dlast = (int)d; g->dsure = 0; }
            if (g->dsure >= 2) g->nph = g->dlast - 1 > IMAXPH ? IMAXPH : g->dlast - 1;
        }
        g->k_addr = t->addr; g->k_hash = t->hash; g->k_field = fl;
    }
    u64 step = fl - g->k_field;
    for (int i = 0; i < IMAXSET; i++) {
        const iset *s = &g->is[i];
        if (s->open || !s->ok || s->addr != t->addr || s->w != t->w || s->siz != t->siz || s->hash != t->hash) continue;
        if (step < (u64)s->nph) { g->shown_mid++; return s->tex[step]; }
    }
    g->shown_real++;
    return 0;
}

void hle_gl_set_interp(hle_backend *be, int on) {
    gl_be *g = G(be);
    on = on ? 1 : 0;
    if (on == g->interp) return;
    iset_drop_all(g);
    g->interp = on; g->nph = 0; g->dlast = g->dsure = 0; g->nfb = 0;
    g->k_addr = 0; g->k_hash = 0; g->k_field = 0;
}

void hle_gl_interp_stats(hle_backend *be, u64 *shown_mid, u64 *shown_real) {
    gl_be *g = G(be);
    *shown_mid = g->shown_mid; *shown_real = g->shown_real;
}

/* in-between image step of the set for frame buffer addr, whole, at the render scale, from the
   bottom row up (as GL keeps it); 0 if there isn't one ready */
int hle_gl_read_interp(hle_backend *be, n64 *n, u32 addr, int step, u32 *rgba, size_t cap, int *w, int *h) {
    gl_be *g = G(be);
    glfn *f = &g->gl;
    (void)n;
    for (int i = 0; i < IMAXSET; i++) {
        const iset *s = &g->is[i];
        if (s->addr != addr || s->open || !s->ok || step < 0 || step >= s->nph) continue;
        if ((size_t)s->W * (size_t)s->H > cap) return 0;
        f->BindFramebuffer(GL_FRAMEBUFFER, s->fbo[step]);
        f->PixelStorei(GL_PACK_ALIGNMENT, 4);
        f->ReadPixels(0, 0, s->W, s->H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        f->BindFramebuffer(GL_FRAMEBUFFER, g->cur ? draw_fbo(g->cur) : 0);
        *w = s->W; *h = s->H;
        return 1;
    }
    return 0;
}

int hle_gl_read_image(hle_backend *be, u32 addr, u32 *rgba, int w, int h) {
    gl_be *g = G(be);
    for (int i = 0; i < g->ntg; i++) {
        gtarget *t = &g->tg[i];
        if (t->addr != addr || t->w != w || h > 240) continue;
        u32 *px = (u32 *)malloc((size_t)w * 240 * 4);
        read_native(g, t, px);
        memcpy(rgba, px, (size_t)w * (size_t)h * 4);
        free(px);
        return 1;
    }
    return 0;
}

/* ───────────────────────── showing the picture ─────────────────────────
 * The host owns the window. After a frame it asks for the picture of the VI's current image:
 * the target's own texture when the GPU drew it and RDRAM still matches what was written back
 * (the hash), else the VI's copy of RDRAM (n->out) uploaded as a plain texture. */

static const char *PVS =
"#version 330 core\n"
"uniform vec4 u_rect;\n" "uniform vec2 u_win;\n"
"out vec2 v_uv;\n"
"void main() {\n"
"  vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
"  v_uv = c;\n"
"  vec2 p = u_rect.xy + c * u_rect.zw;\n"
"  gl_Position = vec4(p.x / u_win.x * 2.0 - 1.0, 1.0 - p.y / u_win.y * 2.0, 0.0, 1.0);\n"
"}\n";
static const char *PFS =
"#version 330 core\n"
"in vec2 v_uv;\n" "uniform sampler2D u_tex;\n" "uniform vec4 u_src;\n" "uniform int u_mode;\n"
"out vec4 o;\n"
"void main() {\n"
"  vec2 ts = vec2(textureSize(u_tex, 0));\n"
"  vec2 p = clamp(u_src.xy + v_uv * u_src.zw, u_src.xy + 0.5, u_src.xy + u_src.zw - 0.5);\n"
"  o = texture(u_tex, p / ts);\n"
"  if (u_mode == 0) o.a = 1.0;\n"
"}\n";

static int present_init(gl_be *g, char *err, int errlen) {
    glfn *f = &g->gl;
    GLuint vs = f->CreateShader(GL_VERTEX_SHADER), fs = f->CreateShader(GL_FRAGMENT_SHADER);
    if (!compile(g, vs, PVS, err, errlen) || !compile(g, fs, PFS, err, errlen)) return 0;
    g->pprog = f->CreateProgram();
    f->AttachShader(g->pprog, vs); f->AttachShader(g->pprog, fs);
    f->LinkProgram(g->pprog);
    GLint ok = 0;
    f->GetProgramiv(g->pprog, GL_LINK_STATUS, &ok);
    if (!ok) { snprintf(err, (size_t)errlen, "picture shader link failed"); return 0; }
    static const char *nm[5] = { "u_rect", "u_win", "u_src", "u_mode", "u_tex" };
    for (int i = 0; i < 5; i++) g->pu[i] = f->GetUniformLocation(g->pprog, nm[i]);
    f->GenVertexArrays(1, &g->pvao);
    f->GenSamplers(2, g->psamp);
    for (int i = 0; i < 2; i++) {
        GLint filt = i ? GL_LINEAR : GL_NEAREST;
        f->SamplerParameteri(g->psamp[i], GL_TEXTURE_MIN_FILTER, filt);
        f->SamplerParameteri(g->psamp[i], GL_TEXTURE_MAG_FILTER, filt);
        f->SamplerParameteri(g->psamp[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        f->SamplerParameteri(g->psamp[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    return 1;
}

void hle_gl_invalidate(hle_backend *be) {
    gl_be *g = G(be);
    for (int i = 0; i < g->ntg; i++) { g->tg[i].stale = 1; g->tg[i].dirty = 0; g->tg[i].hv = 0; }
    for (int i = 0; i < IMAXSET; i++) { g->is[i].ok = 0; g->is[i].open = 0; }
    g->cur = NULL;
}

/* the target holding the VI's image, if the GPU's copy is the current one; *x, *y: where the picture starts in it
 * (the VI's origin can be a few rows or pixels into the frame buffer), in native pixels */
static gtarget *scan_target(gl_be *g, n64 *n, int *x, int *y) {
    if (!n->scan.valid || n->scan.h > 240) return NULL;
    int siz = n->scan.type == 3 ? 3 : 2;
    u32 bpp = siz == 3 ? 4 : 2;
    for (int i = 0; i < g->ntg; i++) {
        gtarget *t = &g->tg[i];
        if (t->w != (int)n->scan.stride || t->siz != siz || t->dirty || !t->hv) continue;
        if (n->scan.origin < t->addr) continue;
        u32 off = n->scan.origin - t->addr, row = (u32)t->w * bpp;
        u32 yy = off / row, xb = off % row;
        if (xb % bpp) continue;
        u32 xx = xb / bpp;
        if (yy + (u32)n->scan.h > 240 || xx + (u32)n->scan.w > (u32)t->w) continue;
        if (hash_rdram(n->rdram + t->addr, target_len(t)) != t->hash) continue;
        *x = (int)xx; *y = (int)yy;
        resolve(g, t);
        return t;
    }
    return NULL;
}

int hle_gl_scale(hle_backend *be) { return G(be)->scale; }

/* the picture at the render scale, RGBA8 (r in the low byte), from the top left; 0 if the GPU's copy isn't current */
int hle_gl_read_scan(hle_backend *be, n64 *n, u32 *rgba, size_t cap, int *w, int *h) {
    gl_be *g = G(be);
    glfn *f = &g->gl;
    g->rdram = n->rdram;
    int ox, oy;
    gtarget *t = scan_target(g, n, &ox, &oy);
    if (!t) return 0;
    int tw = t->w * g->scale, th = 240 * g->scale, sw = n->scan.w * g->scale, sh = n->scan.h * g->scale;
    if ((size_t)sw * (size_t)sh > cap) return 0;
    u32 *all = (u32 *)malloc((size_t)tw * (size_t)th * 4);
    if (!all) return 0;
    f->BindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    f->PixelStorei(GL_PACK_ALIGNMENT, 4);
    f->ReadPixels(0, 0, tw, th, GL_RGBA, GL_UNSIGNED_BYTE, all);
    for (int y = 0; y < sh; y++)
        memcpy(rgba + (size_t)y * (size_t)sw, all + (size_t)(y + oy * g->scale) * (size_t)tw + (size_t)(ox * g->scale), (size_t)sw * 4);
    free(all);
    *w = sw; *h = sh;
    return 1;
}

static int scan_pick(gl_be *g, n64 *n, u32 *tex, int *tw, int *th, int *sx, int *sy, int *w, int *h);
int hle_gl_scanout(hle_backend *be, n64 *n, u32 *tex, int *tw, int *th, int *w, int *h) {
    int sx, sy;
    return scan_pick(G(be), n, tex, tw, th, &sx, &sy, w, h);
}

static int scan_pick(gl_be *g, n64 *n, u32 *tex, int *tw, int *th, int *sx, int *sy, int *w, int *h) {
    glfn *f = &g->gl;
    g->rdram = n->rdram;
    int ox, oy;
    gtarget *t = scan_target(g, n, &ox, &oy);
    if (t) {
        GLuint mid = g->interp ? interp_pick(g, n, t) : 0;
        *tex = mid ? mid : t->tex; *tw = t->w * g->scale; *th = 240 * g->scale;
        *sx = ox * g->scale; *sy = oy * g->scale;
        *w = n->scan.w * g->scale; *h = n->scan.h * g->scale;
        return 1;
    }
    int ow = n->out_w, oh = n->out_h;
    if (!g->ftex) {
        f->GenTextures(1, &g->ftex); f->BindTexture(GL_TEXTURE_2D, g->ftex);
        f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, VI_MAX_W, VI_MAX_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    if (ow < 1 || oh < 1 || ow > VI_MAX_W || oh > VI_MAX_H) { ow = 320; oh = 240; }
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, g->ftex);
    f->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    f->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ow, oh, GL_BGRA, GL_UNSIGNED_BYTE, n->out);
    *tex = g->ftex; *tw = VI_MAX_W; *th = VI_MAX_H; *sx = *sy = 0; *w = ow; *h = oh;
    return 0;
}

void hle_gl_overlay(hle_backend *be, const u32 *argb, int w, int h) {
    gl_be *g = G(be);
    glfn *f = &g->gl;
    if (!argb) { g->ovl_on = 0; return; }
    if (!g->otex) { f->GenTextures(1, &g->otex); g->ow = g->oh = 0; }
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, g->otex);
    f->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (g->ow != w || g->oh != h) {
        f->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, argb);
        g->ow = w; g->oh = h;
    } else f->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, argb);
    g->ovl_on = 1;
}

static void draw_quad(gl_be *g, GLuint tex, GLuint samp, float x, float y, float w, float h,
                      float sx, float sy, float sw, float sh, int mode, int ww, int wh) {
    glfn *f = &g->gl;
    f->ActiveTexture(GL_TEXTURE0);
    f->BindTexture(GL_TEXTURE_2D, tex);
    f->BindSampler(0, samp);
    f->Uniform4f(g->pu[0], x, y, w, h);
    f->Uniform2f(g->pu[1], (float)ww, (float)wh);
    f->Uniform4f(g->pu[2], sx, sy, sw, sh);
    f->Uniform1i(g->pu[3], mode);
    f->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    f->BindSampler(0, 0);
}

int hle_gl_present(hle_backend *be, n64 *n, int ww, int wh, float x, float y, float w, float h, int linear,
                   const float *bg) {
    gl_be *g = G(be);
    glfn *f = &g->gl;
    u32 tex; int tw, th, sw, sh, sx, sy;
    int direct = scan_pick(g, n, &tex, &tw, &th, &sx, &sy, &sw, &sh);
    f->BindFramebuffer(GL_FRAMEBUFFER, 0);
    f->Viewport(0, 0, ww, wh);
    f->Disable(GL_SCISSOR_TEST); f->Disable(GL_DEPTH_TEST); f->Disable(GL_CULL_FACE);
    f->Disable(GL_POLYGON_OFFSET_FILL); f->Disable(GL_BLEND);
    f->ColorMask(1, 1, 1, 1);
    f->ClearColor(bg[0], bg[1], bg[2], 1.f);
    f->Clear(GL_COLOR_BUFFER_BIT);
    f->UseProgram(g->pprog);
    f->BindVertexArray(g->pvao);
    f->Uniform1i(g->pu[4], 0);
    draw_quad(g, tex, g->psamp[linear ? 1 : 0], x, y, w, h, (float)sx, (float)sy, (float)sw, (float)sh, 0, ww, wh);
    if (g->ovl_on && g->otex) {
        f->Enable(GL_BLEND);
        f->BlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        draw_quad(g, g->otex, g->psamp[0], 0.f, 0.f, (float)ww, (float)wh, 0.f, 0.f, (float)g->ow, (float)g->oh, 1, ww, wh);
        f->Disable(GL_BLEND);
    }
    f->BindTexture(GL_TEXTURE_2D, 0);
    f->Enable(GL_SCISSOR_TEST);
    return direct;
}
