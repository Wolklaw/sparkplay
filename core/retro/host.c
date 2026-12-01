/* Spark Play's libretro host: runs one hardware-rendered libretro core (the 3DS one) inside a
 * window Spark Play made, so 3DS games get the same window, controls, pause screen and save
 * states as Game Boy and GBA games.
 *
 * The window, events and audio device stay in Python. This file owns the two OpenGL contexts:
 *   - the core's context, where the core draws each frame into our framebuffer object;
 *   - the presentation context, which shares the frame's texture, scales it into the window and
 *     blends Spark Play's overlay (pause menu, toasts) on top.
 * Two contexts because the core caches GL state and must not see ours.
 *
 * Neither SDL nor GL headers are needed: SDL is the copy Python already loaded (found by name),
 * and the few GL entry points and constants used here are declared below. */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libretro.h"

#ifdef _WIN32
#include <windows.h>
#define SR_EXPORT __declspec(dllexport)
#define GLAPIENTRY __stdcall
static void *lib_open(const char *path) { return (void *)LoadLibraryA(path); }
static void *lib_sym(void *h, const char *name) { return (void *)GetProcAddress((HMODULE)h, name); }
static const char *lib_error(void) { return "the library could not be loaded"; }
#else
#include <dlfcn.h>
#define SR_EXPORT __attribute__((visibility("default")))
#define GLAPIENTRY
static void *lib_open(const char *path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
static void *lib_sym(void *h, const char *name) { return dlsym(h, name); }
static const char *lib_error(void) { const char *e = dlerror(); return e ? e : "unknown error"; }
#endif

/* ---- SDL3 (values from SDL3's public headers) ---------------------------------------------- */

enum {
    SDL_GL_DOUBLEBUFFER = 5,
    SDL_GL_DEPTH_SIZE = 6,
    SDL_GL_STENCIL_SIZE = 7,
    SDL_GL_CONTEXT_MAJOR_VERSION = 17,
    SDL_GL_CONTEXT_MINOR_VERSION = 18,
    SDL_GL_CONTEXT_FLAGS = 19,
    SDL_GL_CONTEXT_PROFILE_MASK = 20,
    SDL_GL_SHARE_WITH_CURRENT_CONTEXT = 21,
    SDL_GL_CONTEXT_PROFILE_CORE = 1,
};

static struct {
    void *(*GL_CreateContext)(void *window);
    bool (*GL_MakeCurrent)(void *window, void *ctx);
    bool (*GL_DestroyContext)(void *ctx);
    bool (*GL_SetAttribute)(int attr, int value);
    void *(*GL_GetProcAddress)(const char *name);
    bool (*GL_SwapWindow)(void *window);
    bool (*GL_SetSwapInterval)(int interval);
    const char *(*GetError)(void);
} sdl;

/* ---- OpenGL --------------------------------------------------------------------------------- */

typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef float GLfloat;
typedef char GLchar;
typedef unsigned char GLboolean;
typedef uint64_t GLuint64;
typedef struct __GLsync *GLsync;

#define GL_TRIANGLE_STRIP 0x0005
#define GL_ONE 1
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_STENCIL_TEST 0x0B90
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ROW_LENGTH 0x0D02
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_TEXTURE_2D 0x0DE1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_RGBA 0x1908
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_RGBA8 0x8058
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_BGRA 0x80E1
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#define GL_TEXTURE0 0x84C0
#define GL_ACTIVE_TEXTURE 0x84E0
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_PIXEL_UNPACK_BUFFER 0x88EC
#define GL_PIXEL_PACK_BUFFER_BINDING 0x88ED
#define GL_PIXEL_UNPACK_BUFFER_BINDING 0x88EF
#define GL_DEPTH24_STENCIL8 0x88F0
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#define GL_RENDERBUFFER_BINDING 0x8CA7
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#define GL_TIMEOUT_IGNORED 0xFFFFFFFFFFFFFFFFull

#define GL_FUNCS(X)                                                                              \
    X(void, ActiveTexture, (GLenum))                                                             \
    X(void, AttachShader, (GLuint, GLuint))                                                      \
    X(void, BindFramebuffer, (GLenum, GLuint))                                                   \
    X(void, BindRenderbuffer, (GLenum, GLuint))                                                  \
    X(void, BindTexture, (GLenum, GLuint))                                                       \
    X(void, BindVertexArray, (GLuint))                                                           \
    X(void, BindBuffer, (GLenum, GLuint))                                                        \
    X(void, BlendFunc, (GLenum, GLenum))                                                         \
    X(GLenum, CheckFramebufferStatus, (GLenum))                                                  \
    X(void, Clear, (GLbitfield))                                                                 \
    X(void, ClearColor, (GLfloat, GLfloat, GLfloat, GLfloat))                                    \
    X(void, CompileShader, (GLuint))                                                             \
    X(GLuint, CreateProgram, (void))                                                             \
    X(GLuint, CreateShader, (GLenum))                                                            \
    X(void, DeleteFramebuffers, (GLsizei, const GLuint *))                                       \
    X(void, DeleteProgram, (GLuint))                                                             \
    X(void, DeleteRenderbuffers, (GLsizei, const GLuint *))                                      \
    X(void, DeleteShader, (GLuint))                                                              \
    X(void, DeleteSync, (GLsync))                                                                \
    X(void, DeleteTextures, (GLsizei, const GLuint *))                                           \
    X(void, DeleteVertexArrays, (GLsizei, const GLuint *))                                       \
    X(void, Disable, (GLenum))                                                                   \
    X(void, DrawArrays, (GLenum, GLint, GLsizei))                                                \
    X(void, Enable, (GLenum))                                                                    \
    X(GLsync, FenceSync, (GLenum, GLbitfield))                                                   \
    X(void, Flush, (void))                                                                       \
    X(void, FramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint))                           \
    X(void, FramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))                       \
    X(void, GenFramebuffers, (GLsizei, GLuint *))                                                \
    X(void, GenRenderbuffers, (GLsizei, GLuint *))                                               \
    X(void, GenTextures, (GLsizei, GLuint *))                                                    \
    X(void, GenVertexArrays, (GLsizei, GLuint *))                                                \
    X(void, GetIntegerv, (GLenum, GLint *))                                                      \
    X(void, GetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))                           \
    X(void, GetProgramiv, (GLuint, GLenum, GLint *))                                             \
    X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))                            \
    X(void, GetShaderiv, (GLuint, GLenum, GLint *))                                              \
    X(GLint, GetUniformLocation, (GLuint, const GLchar *))                                       \
    X(void, LinkProgram, (GLuint))                                                               \
    X(void, PixelStorei, (GLenum, GLint))                                                        \
    X(void, ReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *))                \
    X(void, RenderbufferStorage, (GLenum, GLenum, GLsizei, GLsizei))                             \
    X(void, ShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *))              \
    X(void, TexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum,          \
                         const void *))                                                          \
    X(void, TexParameteri, (GLenum, GLenum, GLint))                                              \
    X(void, Uniform1i, (GLint, GLint))                                                           \
    X(void, Uniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat))                              \
    X(void, UseProgram, (GLuint))                                                                \
    X(void, Viewport, (GLint, GLint, GLsizei, GLsizei))                                          \
    X(void, WaitSync, (GLsync, GLbitfield, GLuint64))

#define GL_DECLARE(ret, name, args) ret(GLAPIENTRY *name) args;
static struct { GL_FUNCS(GL_DECLARE) } gl;

/* ---- the libretro core ---------------------------------------------------------------------- */

#define CORE_FUNCS(X)                                                                            \
    X(void, retro_set_environment, (retro_environment_t))                                        \
    X(void, retro_set_video_refresh, (retro_video_refresh_t))                                    \
    X(void, retro_set_audio_sample, (retro_audio_sample_t))                                      \
    X(void, retro_set_audio_sample_batch, (retro_audio_sample_batch_t))                          \
    X(void, retro_set_input_poll, (retro_input_poll_t))                                          \
    X(void, retro_set_input_state, (retro_input_state_t))                                        \
    X(void, retro_init, (void))                                                                  \
    X(void, retro_deinit, (void))                                                                \
    X(void, retro_get_system_av_info, (struct retro_system_av_info *))                           \
    X(void, retro_set_controller_port_device, (unsigned, unsigned))                              \
    X(void, retro_reset, (void))                                                                 \
    X(void, retro_run, (void))                                                                   \
    X(size_t, retro_serialize_size, (void))                                                      \
    X(bool, retro_serialize, (void *, size_t))                                                   \
    X(bool, retro_unserialize, (const void *, size_t))                                           \
    X(bool, retro_load_game, (const struct retro_game_info *))                                   \
    X(void, retro_unload_game, (void))

#define CORE_DECLARE(ret, name, args) ret(*name) args;
static struct { CORE_FUNCS(CORE_DECLARE) } core;

/* ---- state (libretro cores are process-wide, so the host is too) ---------------------------- */

#define MAX_OPTIONS 256
#define AUDIO_RING 65536 /* stereo frames, about two seconds at the 3DS's rate */

static struct {
    int ready, loaded, shutdown;
    void *window, *present_ctx, *core_ctx;
    struct retro_hw_render_callback hw;

    GLuint fbo, color, depth; /* in the core's context; `color` is shared */
    int tex_w, tex_h;         /* allocated size of `color` */
    int frame_w, frame_h;     /* size of the last frame the core drew */
    int has_frame;
    GLsync fence;

    GLuint program, vao, overlay; /* in the presentation context */
    GLint u_uv, u_tex, u_alpha;
    int overlay_w, overlay_h;
    int view_x, view_y, view_w, view_h, win_w, win_h;

    char *save_dir, *system_dir;
    char *opt_key[MAX_OPTIONS], *opt_val[MAX_OPTIONS];
    int n_opts, opts_changed, debug;

    uint32_t buttons;
    int16_t analog[2][2];
    int16_t ptr_x, ptr_y;
    int ptr_down;

    int16_t audio[AUDIO_RING * 2];
    size_t audio_head, audio_count;
    double sample_rate, fps;
    int base_w, base_h;

    char message[512];
    char error[512];
} S;

static void set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(S.error, sizeof S.error, fmt, ap);
    va_end(ap);
}

static void RETRO_CALLCONV core_log(enum retro_log_level level, const char *fmt, ...) {
    if (level < RETRO_LOG_WARN && !S.debug)
        return;
    va_list ap;
    va_start(ap, fmt);
    fputs("[3ds] ", stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static void make_current(void *ctx) {
    sdl.GL_MakeCurrent(S.window, ctx);
}

/* (Re)size the frame texture and its depth/stencil buffer. Runs in the core's context, possibly
 * in the middle of retro_run, so every binding it touches is put back. */
static void alloc_frame(int w, int h) {
    if (w <= 0 || h <= 0 || (w == S.tex_w && h == S.tex_h))
        return;
    GLint active, tex, rb, draw_fb, read_fb, unpack;
    gl.GetIntegerv(GL_ACTIVE_TEXTURE, &active);
    gl.ActiveTexture(GL_TEXTURE0);
    gl.GetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
    gl.GetIntegerv(GL_RENDERBUFFER_BINDING, &rb);
    gl.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
    gl.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
    gl.GetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);

    if (!S.color) {
        gl.GenTextures(1, &S.color);
        gl.GenRenderbuffers(1, &S.depth);
        gl.GenFramebuffers(1, &S.fbo);
    }
    gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    gl.BindTexture(GL_TEXTURE_2D, S.color);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.BindRenderbuffer(GL_RENDERBUFFER, S.depth);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
    gl.BindFramebuffer(GL_FRAMEBUFFER, S.fbo);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, S.color, 0);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                               S.depth);
    if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        fprintf(stderr, "[3ds] frame buffer %dx%d is incomplete\n", w, h);
    S.tex_w = w;
    S.tex_h = h;

    gl.BindTexture(GL_TEXTURE_2D, (GLuint)tex);
    gl.ActiveTexture((GLenum)active);
    gl.BindRenderbuffer(GL_RENDERBUFFER, (GLuint)rb);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw_fb);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
    gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)unpack);
}

/* ---- libretro callbacks --------------------------------------------------------------------- */

static uintptr_t RETRO_CALLCONV get_framebuffer(void) {
    return S.fbo;
}

static retro_proc_address_t RETRO_CALLCONV get_proc(const char *name) {
    return (retro_proc_address_t)sdl.GL_GetProcAddress(name);
}

static const char *option(const char *key) {
    for (int i = 0; i < S.n_opts; i++)
        if (!strcmp(S.opt_key[i], key))
            return S.opt_val[i];
    return NULL;
}

static char *dup_str(const char *s);

/* Record an option's default as the engine declares it; values set by Spark Play win. */
static void default_option(const char *key, const char *value, size_t len) {
    if (!key || !value || option(key) || S.n_opts >= MAX_OPTIONS)
        return;
    char *v = malloc(len + 1);
    if (!v)
        return;
    memcpy(v, value, len);
    v[len] = 0;
    S.opt_key[S.n_opts] = dup_str(key);
    S.opt_val[S.n_opts] = v;
    S.n_opts++;
}

static bool RETRO_CALLCONV environment(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool *)data = true;
        return true;
    case RETRO_ENVIRONMENT_SET_MESSAGE: {
        const struct retro_message *m = data;
        if (m && m->msg)
            snprintf(S.message, sizeof S.message, "%s", m->msg);
        return true;
    }
    case RETRO_ENVIRONMENT_SET_MESSAGE_EXT: {
        const struct retro_message_ext *m = data;
        if (m && m->msg && m->level >= RETRO_LOG_WARN)
            snprintf(S.message, sizeof S.message, "%s", m->msg);
        return true;
    }
    case RETRO_ENVIRONMENT_SHUTDOWN:
        S.shutdown = 1;
        return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char **)data = S.system_dir;
        return S.system_dir != NULL;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = S.save_dir;
        return S.save_dir != NULL;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_XRGB8888;
    case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
        *(unsigned *)data = RETRO_HW_CONTEXT_OPENGL_CORE;
        return true;
    case RETRO_ENVIRONMENT_SET_HW_RENDER: {
        struct retro_hw_render_callback *hw = data;
        if (hw->context_type != RETRO_HW_CONTEXT_OPENGL_CORE &&
            hw->context_type != RETRO_HW_CONTEXT_OPENGL)
            return false;
        if (hw->context_type == RETRO_HW_CONTEXT_OPENGL_CORE &&
            (hw->version_major > 4 || (hw->version_major == 4 && hw->version_minor > 3)))
            return false;
        hw->get_current_framebuffer = get_framebuffer;
        hw->get_proc_address = get_proc;
        S.hw = *hw;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT:
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = data;
        v->value = v->key ? option(v->key) : NULL;
        if (S.debug)
            fprintf(stderr, "[3ds] option %s = %s\n", v->key ? v->key : "?",
                    v->value ? v->value : "(core default)");
        return v->value != NULL;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = S.opts_changed;
        S.opts_changed = 0;
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = core_log;
        return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
        const struct retro_system_av_info *av = data;
        S.sample_rate = av->timing.sample_rate;
        S.fps = av->timing.fps;
        S.base_w = (int)av->geometry.base_width;
        S.base_h = (int)av->geometry.base_height;
        if (S.color)
            alloc_frame(S.base_w, S.base_h);
        return true;
    }
    case RETRO_ENVIRONMENT_SET_GEOMETRY: {
        const struct retro_game_geometry *g = data;
        S.base_w = (int)g->base_width;
        S.base_h = (int)g->base_height;
        if (S.color)
            alloc_frame(S.base_w, S.base_h);
        return true;
    }
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
        if (data)
            *(int *)data = 3;
        return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        *(unsigned *)data = 2;
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        /* "Description; first|second|..." - the first value is the default */
        for (const struct retro_variable *v = data; v && v->key; v++) {
            const char *vals = v->value ? strstr(v->value, "; ") : NULL;
            if (vals) {
                vals += 2;
                default_option(v->key, vals, strcspn(vals, "|"));
            }
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS: {
        for (const struct retro_core_option_definition *d = data; d && d->key; d++) {
            const char *def = d->default_value ? d->default_value : d->values[0].value;
            if (def)
                default_option(d->key, def, strlen(def));
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2: {
        const struct retro_core_options_v2 *o = data;
        for (const struct retro_core_option_v2_definition *d = o ? o->definitions : NULL;
             d && d->key; d++) {
            const char *def = d->default_value ? d->default_value : d->values[0].value;
            if (def)
                default_option(d->key, def, strlen(def));
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
        return true;
    default:
        return false;
    }
}

static void RETRO_CALLCONV video_refresh(const void *data, unsigned w, unsigned h, size_t pitch) {
    (void)pitch;
    if (data != RETRO_HW_FRAME_BUFFER_VALID)
        return; /* NULL means "same frame as last time" */
    S.frame_w = (int)w;
    S.frame_h = (int)h;
    S.has_frame = 1;
}

static size_t RETRO_CALLCONV audio_batch(const int16_t *data, size_t frames) {
    for (size_t i = 0; i < frames; i++) {
        size_t at = (S.audio_head + S.audio_count) % AUDIO_RING;
        S.audio[at * 2] = data[i * 2];
        S.audio[at * 2 + 1] = data[i * 2 + 1];
        if (S.audio_count < AUDIO_RING)
            S.audio_count++;
        else
            S.audio_head = (S.audio_head + 1) % AUDIO_RING; /* full: drop the oldest */
    }
    return frames;
}

static void RETRO_CALLCONV audio_sample(int16_t l, int16_t r) {
    int16_t s[2] = {l, r};
    audio_batch(s, 1);
}

static void RETRO_CALLCONV input_poll(void) {}

static int16_t RETRO_CALLCONV input_state(unsigned port, unsigned device, unsigned index,
                                          unsigned id) {
    if (port != 0)
        return 0;
    switch (device) {
    case RETRO_DEVICE_JOYPAD:
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
            return (int16_t)(S.buttons & 0xFFFF);
        return id < 16 ? (int16_t)((S.buttons >> id) & 1) : 0;
    case RETRO_DEVICE_ANALOG:
        return (index < 2 && id < 2) ? S.analog[index][id] : 0;
    case RETRO_DEVICE_MOUSE:
        return id == RETRO_DEVICE_ID_MOUSE_LEFT ? (int16_t)S.ptr_down : 0;
    case RETRO_DEVICE_POINTER:
        if (index != 0)
            return 0;
        if (id == RETRO_DEVICE_ID_POINTER_X)
            return S.ptr_x;
        if (id == RETRO_DEVICE_ID_POINTER_Y)
            return S.ptr_y;
        if (id == RETRO_DEVICE_ID_POINTER_PRESSED)
            return (int16_t)S.ptr_down;
        if (id == RETRO_DEVICE_ID_POINTER_COUNT)
            return (int16_t)S.ptr_down;
        return 0;
    default:
        return 0;
    }
}

/* ---- presentation --------------------------------------------------------------------------- */

static const char *VERTEX_SRC =
    "#version 330 core\n"
    "uniform vec4 uv_rect;\n"
    "out vec2 uv;\n"
    "void main() {\n"
    "    vec2 p = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
    "    uv = mix(uv_rect.xy, uv_rect.zw, p);\n"
    "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char *FRAGMENT_SRC =
    "#version 330 core\n"
    "uniform sampler2D tex;\n"
    "uniform int use_alpha;\n"
    "in vec2 uv;\n"
    "out vec4 color;\n"
    "void main() {\n"
    "    vec4 c = texture(tex, uv);\n"
    "    color = use_alpha != 0 ? c : vec4(c.rgb, 1.0);\n"
    "}\n";

static GLuint compile(GLenum type, const char *src) {
    GLuint s = gl.CreateShader(type);
    gl.ShaderSource(s, 1, &src, NULL);
    gl.CompileShader(s);
    GLint ok = 0;
    gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512] = "";
        gl.GetShaderInfoLog(s, sizeof log, NULL, log);
        set_error("presentation shader failed: %s", log);
        gl.DeleteShader(s);
        return 0;
    }
    return s;
}

static int setup_presenter(void) {
    GLuint vs = compile(GL_VERTEX_SHADER, VERTEX_SRC);
    GLuint fs = compile(GL_FRAGMENT_SHADER, FRAGMENT_SRC);
    if (!vs || !fs)
        return 0;
    S.program = gl.CreateProgram();
    gl.AttachShader(S.program, vs);
    gl.AttachShader(S.program, fs);
    gl.LinkProgram(S.program);
    gl.DeleteShader(vs);
    gl.DeleteShader(fs);
    GLint ok = 0;
    gl.GetProgramiv(S.program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512] = "";
        gl.GetProgramInfoLog(S.program, sizeof log, NULL, log);
        set_error("presentation shader failed to link: %s", log);
        return 0;
    }
    S.u_uv = gl.GetUniformLocation(S.program, "uv_rect");
    S.u_tex = gl.GetUniformLocation(S.program, "tex");
    S.u_alpha = gl.GetUniformLocation(S.program, "use_alpha");
    gl.GenVertexArrays(1, &S.vao);
    gl.GenTextures(1, &S.overlay);
    gl.BindTexture(GL_TEXTURE_2D, S.overlay);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return 1;
}

static void draw_quad(GLuint tex, float u0, float v0, float u1, float v1, int alpha) {
    gl.BindTexture(GL_TEXTURE_2D, tex);
    gl.Uniform4f(S.u_uv, u0, v0, u1, v1);
    gl.Uniform1i(S.u_alpha, alpha);
    gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* ---- the API Python uses -------------------------------------------------------------------- */

static int load_sdl(const char *sdl_path) {
    void *h = lib_open(sdl_path);
    if (!h) {
        set_error("can't open SDL (%s): %s", sdl_path, lib_error());
        return 0;
    }
#define SDL_LOAD(field, name)                                                                    \
    if (!(*(void **)&sdl.field = lib_sym(h, name))) {                                            \
        set_error("SDL has no %s", name);                                                        \
        return 0;                                                                                \
    }
    SDL_LOAD(GL_CreateContext, "SDL_GL_CreateContext")
    SDL_LOAD(GL_MakeCurrent, "SDL_GL_MakeCurrent")
    SDL_LOAD(GL_DestroyContext, "SDL_GL_DestroyContext")
    SDL_LOAD(GL_SetAttribute, "SDL_GL_SetAttribute")
    SDL_LOAD(GL_GetProcAddress, "SDL_GL_GetProcAddress")
    SDL_LOAD(GL_SwapWindow, "SDL_GL_SwapWindow")
    SDL_LOAD(GL_SetSwapInterval, "SDL_GL_SetSwapInterval")
    SDL_LOAD(GetError, "SDL_GetError")
    return 1;
}

static int load_core(const char *core_path) {
    void *h = lib_open(core_path);
    if (!h) {
        set_error("can't open the 3DS engine (%s): %s", core_path, lib_error());
        return 0;
    }
#define CORE_LOAD(ret, name, args)                                                               \
    if (!(*(void **)&core.name = lib_sym(h, #name))) {                                           \
        set_error("the 3DS engine has no %s", #name);                                            \
        return 0;                                                                                \
    }
    CORE_FUNCS(CORE_LOAD)
    return 1;
}

static int load_gl(void) {
#define GL_LOAD(ret, name, args)                                                                 \
    if (!(*(void **)&gl.name = sdl.GL_GetProcAddress("gl" #name))) {                             \
        set_error("OpenGL has no gl%s", #name);                                                  \
        return 0;                                                                                \
    }
    GL_FUNCS(GL_LOAD)
    return 1;
}

static char *dup_str(const char *s) {
    if (!s)
        return NULL;
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

SR_EXPORT const char *sr_error(void) {
    return S.error;
}

/* Set (or add) one core option. Takes effect at load, or on the next frame afterwards. */
SR_EXPORT void sr_set_option(const char *key, const char *value) {
    for (int i = 0; i < S.n_opts; i++) {
        if (!strcmp(S.opt_key[i], key)) {
            if (strcmp(S.opt_val[i], value)) {
                free(S.opt_val[i]);
                S.opt_val[i] = dup_str(value);
                S.opts_changed = 1;
            }
            return;
        }
    }
    if (S.n_opts < MAX_OPTIONS) {
        S.opt_key[S.n_opts] = dup_str(key);
        S.opt_val[S.n_opts] = dup_str(value);
        S.n_opts++;
        S.opts_changed = 1;
    }
}

/* Open the core and set up both GL contexts on `window` (an SDL window made with
 * SDL_WINDOW_OPENGL). Returns 0 on success; see sr_error() otherwise. */
SR_EXPORT int sr_open(const char *sdl_path, const char *core_path, void *window,
                      const char *save_dir, const char *system_dir, int debug) {
    if (S.ready) {
        set_error("a 3DS game is already running in this process");
        return -1;
    }
    S.debug = debug;
    if (!load_sdl(sdl_path) || !load_core(core_path))
        return -1;
    S.window = window;
    S.save_dir = dup_str(save_dir);
    S.system_dir = dup_str(system_dir);

    sdl.GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    sdl.GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    sdl.GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    sdl.GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    sdl.GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    S.present_ctx = sdl.GL_CreateContext(window);
    if (!S.present_ctx) {
        set_error("this graphics driver has no OpenGL 4.3: %s", sdl.GetError());
        return -1;
    }
    sdl.GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
    S.core_ctx = sdl.GL_CreateContext(window);
    sdl.GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    if (!S.core_ctx) {
        set_error("can't make the 3DS engine's OpenGL context: %s", sdl.GetError());
        return -1;
    }
    make_current(S.present_ctx);
    if (!load_gl() || !setup_presenter())
        return -1;
    sdl.GL_SetSwapInterval(0);

    core.retro_set_environment(environment);
    core.retro_set_video_refresh(video_refresh);
    core.retro_set_audio_sample(audio_sample);
    core.retro_set_audio_sample_batch(audio_batch);
    core.retro_set_input_poll(input_poll);
    core.retro_set_input_state(input_state);
    make_current(S.core_ctx);
    core.retro_init();
    S.ready = 1;
    return 0;
}

/* Load a game. Returns 0 on success; on failure sr_error() (or the core's message) says why. */
SR_EXPORT int sr_load(const char *rom_path) {
    if (!S.ready)
        return -1;
    make_current(S.core_ctx);
    struct retro_game_info info = {rom_path, NULL, 0, NULL};
    S.message[0] = 0;
    if (!core.retro_load_game(&info)) {
        set_error("%s", S.message[0] ? S.message : "the 3DS engine couldn't start this game");
        S.message[0] = 0;
        return -1;
    }
    if (!S.hw.context_reset) {
        set_error("the 3DS engine didn't ask for OpenGL");
        core.retro_unload_game();
        return -1;
    }
    core.retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);

    struct retro_system_av_info av;
    memset(&av, 0, sizeof av);
    core.retro_get_system_av_info(&av);
    S.sample_rate = av.timing.sample_rate;
    S.fps = av.timing.fps;
    S.base_w = (int)av.geometry.base_width;
    S.base_h = (int)av.geometry.base_height;
    alloc_frame(S.base_w ? S.base_w : 400, S.base_h ? S.base_h : 480);

    S.hw.context_reset(); /* this is where the core actually boots the game */
    S.loaded = 1;
    if (S.message[0] && S.shutdown) {
        set_error("%s", S.message);
        return -1;
    }
    return 0;
}

SR_EXPORT double sr_sample_rate(void) {
    return S.sample_rate;
}

SR_EXPORT double sr_fps(void) {
    return S.fps;
}

/* 1 once the core has asked to stop (for example after a fatal error). */
SR_EXPORT int sr_shutdown_requested(void) {
    return S.shutdown;
}

/* The core's last on-screen message, or "" (cleared by reading). */
SR_EXPORT const char *sr_take_message(void) {
    static char out[sizeof S.message];
    memcpy(out, S.message, sizeof out);
    S.message[0] = 0;
    return out;
}

/* Buttons are libretro joypad ids as bits (B=0 Y=1 SELECT=2 START=3 UP DOWN LEFT RIGHT A=8 X=9
 * L=10 R=11 ZL=12 ZR=13 L3=14 R3=15); sticks are -32767..32767. */
SR_EXPORT void sr_set_input(uint32_t buttons, int lx, int ly, int rx, int ry) {
    S.buttons = buttons;
    S.analog[0][0] = (int16_t)lx;
    S.analog[0][1] = (int16_t)ly;
    S.analog[1][0] = (int16_t)rx;
    S.analog[1][1] = (int16_t)ry;
}

/* The mouse, in window pixels (top-left origin). Mapped onto the frame as last presented. */
SR_EXPORT void sr_set_pointer(double x, double y, int down) {
    S.ptr_down = down ? 1 : 0;
    if (S.view_w <= 0 || S.view_h <= 0)
        return;
    double nx = (x - S.view_x) / S.view_w;
    double ny = (y - (S.win_h - S.view_y - S.view_h)) / S.view_h;
    if (nx < 0) nx = 0;
    if (nx > 1) nx = 1;
    if (ny < 0) ny = 0;
    if (ny > 1) ny = 1;
    int px = (int)(nx * 0xFFFE) - 0x7FFF;
    int py = (int)(ny * 0xFFFE) - 0x7FFF;
    /* the core treats exactly (0, 0) as "no pointer" */
    S.ptr_x = (int16_t)(px == 0 && py == 0 ? 1 : px);
    S.ptr_y = (int16_t)py;
}

/* Run the core for one frame. */
SR_EXPORT void sr_run(void) {
    if (!S.loaded || S.shutdown)
        return;
    make_current(S.core_ctx);
    core.retro_run();
    if (S.fence)
        gl.DeleteSync(S.fence);
    S.fence = gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    gl.Flush();
}

/* Draw the last frame into the window (scaled to fit, `smooth` = linear filtering), then the
 * overlay if any: a BGRA image the size of the window, top-left origin, `pitch` bytes a row.
 * `overlay_changed` = 0 reuses the last overlay uploaded. */
SR_EXPORT void sr_present(int win_w, int win_h, const void *overlay, int ow, int oh, int pitch,
                          int overlay_changed, int smooth) {
    if (!S.ready)
        return;
    make_current(S.present_ctx);
    if (S.fence) {
        gl.WaitSync(S.fence, 0, GL_TIMEOUT_IGNORED);
        gl.DeleteSync(S.fence);
        S.fence = NULL;
    }
    S.win_w = win_w;
    S.win_h = win_h;
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.Disable(GL_SCISSOR_TEST);
    gl.Disable(GL_DEPTH_TEST);
    gl.Disable(GL_STENCIL_TEST);
    gl.Disable(GL_CULL_FACE);
    gl.Disable(GL_FRAMEBUFFER_SRGB);
    gl.Viewport(0, 0, win_w, win_h);
    gl.ClearColor(4 / 255.0f, 9 / 255.0f, 11 / 255.0f, 1); /* Spark Play's background */
    gl.Clear(GL_COLOR_BUFFER_BIT);
    gl.UseProgram(S.program);
    gl.BindVertexArray(S.vao);
    gl.ActiveTexture(GL_TEXTURE0);
    gl.Uniform1i(S.u_tex, 0);

    if (S.has_frame && S.frame_w > 0 && S.frame_h > 0 && S.tex_w > 0) {
        double scale = (double)win_w / S.frame_w;
        if (S.frame_h * scale > win_h)
            scale = (double)win_h / S.frame_h;
        int w = (int)(S.frame_w * scale + 0.5), h = (int)(S.frame_h * scale + 0.5);
        S.view_x = (win_w - w) / 2;
        S.view_y = (win_h - h) / 2;
        S.view_w = w;
        S.view_h = h;
        gl.BindTexture(GL_TEXTURE_2D, S.color);
        GLint filter = smooth ? GL_LINEAR : GL_NEAREST;
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        gl.Viewport(S.view_x, S.view_y, w, h);
        draw_quad(S.color, 0, 0, (float)S.frame_w / S.tex_w, (float)S.frame_h / S.tex_h, 0);
    }

    if (overlay && ow > 0 && oh > 0) {
        gl.BindTexture(GL_TEXTURE_2D, S.overlay);
        if (overlay_changed || ow != S.overlay_w || oh != S.overlay_h) {
            gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
            gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
            gl.PixelStorei(GL_UNPACK_ROW_LENGTH, pitch / 4);
            gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ow, oh, 0, GL_BGRA, GL_UNSIGNED_BYTE,
                          overlay);
            gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            S.overlay_w = ow;
            S.overlay_h = oh;
        }
        gl.Viewport(0, 0, win_w, win_h);
        gl.Enable(GL_BLEND);
        gl.BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); /* SDL's software renderer gives premultiplied colour */
        draw_quad(S.overlay, 0, 1, 1, 0, 1);
        gl.Disable(GL_BLEND);
    }
    sdl.GL_SwapWindow(S.window);
}

/* Copy the last frame as XRGB8888, top row first. Returns 0, or -1 if there is none yet.
 * Call with out = NULL to get just the size. */
SR_EXPORT int sr_frame(uint32_t *out, int *w, int *h) {
    if (!S.has_frame)
        return -1;
    *w = S.frame_w;
    *h = S.frame_h;
    if (!out)
        return 0;
    make_current(S.core_ctx);
    GLint read_fb, pack;
    gl.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
    gl.GetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
    gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, S.fbo);
    gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    gl.ReadPixels(0, 0, S.frame_w, S.frame_h, GL_BGRA, GL_UNSIGNED_BYTE, out);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
    gl.BindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack);
    /* GL rows are bottom-up */
    size_t row = (size_t)S.frame_w;
    uint32_t *tmp = malloc(row * 4);
    if (tmp) {
        for (int y = 0; y < S.frame_h / 2; y++) {
            uint32_t *a = out + (size_t)y * row, *b = out + (size_t)(S.frame_h - 1 - y) * row;
            memcpy(tmp, a, row * 4);
            memcpy(a, b, row * 4);
            memcpy(b, tmp, row * 4);
        }
        free(tmp);
    }
    return 0;
}

/* Up to `max_frames` stereo frames of audio made since the last call. */
SR_EXPORT size_t sr_audio(int16_t *out, size_t max_frames) {
    size_t n = S.audio_count < max_frames ? S.audio_count : max_frames;
    for (size_t i = 0; i < n; i++) {
        size_t at = (S.audio_head + i) % AUDIO_RING;
        out[i * 2] = S.audio[at * 2];
        out[i * 2 + 1] = S.audio[at * 2 + 1];
    }
    S.audio_head = (S.audio_head + n) % AUDIO_RING;
    S.audio_count -= n;
    return n;
}

SR_EXPORT void sr_reset(void) {
    if (!S.loaded)
        return;
    make_current(S.core_ctx);
    core.retro_reset();
}

SR_EXPORT size_t sr_state_size(void) {
    if (!S.loaded)
        return 0;
    make_current(S.core_ctx);
    return core.retro_serialize_size();
}

SR_EXPORT int sr_state_save(void *buf, size_t size) {
    if (!S.loaded)
        return -1;
    make_current(S.core_ctx);
    return core.retro_serialize(buf, size) ? 0 : -1;
}

SR_EXPORT int sr_state_load(const void *buf, size_t size) {
    if (!S.loaded)
        return -1;
    make_current(S.core_ctx);
    return core.retro_unserialize(buf, size) ? 0 : -1;
}

/* Stop the game and release everything. The engine library itself stays loaded: it has threads
 * and static state that don't survive being unloaded. */
SR_EXPORT void sr_close(void) {
    if (!S.ready)
        return;
    make_current(S.core_ctx);
    if (S.loaded) {
        if (S.hw.context_destroy)
            S.hw.context_destroy();
        core.retro_unload_game();
        S.loaded = 0;
    }
    core.retro_deinit();
    if (S.fence)
        gl.DeleteSync(S.fence);
    if (S.fbo) {
        gl.DeleteFramebuffers(1, &S.fbo);
        gl.DeleteRenderbuffers(1, &S.depth);
        gl.DeleteTextures(1, &S.color);
    }
    make_current(S.present_ctx);
    gl.DeleteTextures(1, &S.overlay);
    gl.DeleteVertexArrays(1, &S.vao);
    gl.DeleteProgram(S.program);
    make_current(NULL);
    sdl.GL_DestroyContext(S.core_ctx);
    sdl.GL_DestroyContext(S.present_ctx);
    for (int i = 0; i < S.n_opts; i++) {
        free(S.opt_key[i]);
        free(S.opt_val[i]);
    }
    free(S.save_dir);
    free(S.system_dir);
    memset(&S, 0, sizeof S);
}
