/* Spark Play's own Nintendo GameCube core (core/gc) behind a small C API, shaped like
 * spark64.h. One sgc_core is one console running one disc. Every call is made from one thread.
 *
 *   sgc_open      the disc (.iso, .gcm, .rvz, .wia); the console boots as it opens
 *   each frame:   sgc_set_input, sgc_run_frame, sgc_screen, sgc_audio
 *
 * The DSP isn't emulated instruction by instruction. The AX audio microcode that most games
 * upload is handled at a high level (core/gc/ax.c: voices, ADPCM and PCM decoding, mixing,
 * aux effects pass through), so is Nintendo's own one that the Zelda games use
 * (core/gc/dsp_zelda.c), and the DSP's card-unlock check is answered by hand. A game with
 * some other microcode gets silence. sgc_halt_reason says when the core gave up on an
 * instruction or piece of hardware it lacks.
 */
#ifndef SPARKGC_H
#define SPARKGC_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define SGC_API __declspec(dllexport)
#else
#define SGC_API __attribute__((visibility("default")))
#endif

#define SGC_AUDIO_RATE 48000            /* stereo samples a second */

/* Controller buttons */
enum {
    SGC_LEFT = 1 << 0, SGC_RIGHT = 1 << 1, SGC_DOWN = 1 << 2, SGC_UP = 1 << 3,
    SGC_Z = 1 << 4, SGC_R = 1 << 5, SGC_L = 1 << 6,
    SGC_A = 1 << 8, SGC_B = 1 << 9, SGC_X = 1 << 10, SGC_Y = 1 << 11, SGC_START = 1 << 12,
};

typedef struct sgc_core sgc_core;

/* path is UTF-8. Returns NULL with err filled (a sentence for the user) if the disc can't
 * be opened or read, or the machine can't start it. */
SGC_API sgc_core *sgc_open(const char *path, char *err, int errlen);
/* The same, with changes to the disc: n pieces of it, each a place (past the image's end too)
 * and the bytes that stand there instead. The image itself isn't written. */
typedef struct { uint64_t offset; const uint8_t *data; uint32_t len; } sgc_change;
SGC_API sgc_core *sgc_open_changed(const char *path, const sgc_change *changes, int n,
                                   char *err, int errlen);
/* Reads the disc's bytes without starting the console. Returns 0, or -1 with err set. */
SGC_API int sgc_disc_read(const char *path, uint64_t offset, uint8_t *out, uint32_t len,
                          uint64_t *disc_size, char *err, int errlen);
SGC_API void sgc_close(sgc_core *c);

/* From the disc header: the game ID ("GZLE01") and the internal name */
SGC_API const char *sgc_game_id(sgc_core *c);
SGC_API const char *sgc_title(sgc_core *c);

SGC_API void sgc_set_verbose(sgc_core *c, int on);

/* Input for the next frame. Sticks: -128..127 each way, up is positive y. */
SGC_API void sgc_set_input(sgc_core *c, int port, uint32_t buttons, int stick_x, int stick_y,
                           int cstick_x, int cstick_y, int trig_l, int trig_r);
/* Which controllers are plugged in, a bit per port (port 1 alone by default) */
SGC_API void sgc_set_pads(sgc_core *c, int mask);
SGC_API void sgc_run_frame(sgc_core *c);
/* 1 while the game has the controller's motor running */
SGC_API int sgc_rumble(sgc_core *c, int port);
/* The console's reset: the disc boots again (the memory card stays in) */
SGC_API void sgc_reset(sgc_core *c);
/* Frames a second: 59.94 for NTSC, 50 for PAL */
SGC_API double sgc_frame_rate(sgc_core *c);

/* The picture as 0x00RRGGBB rows from the top left, w x h. The pointer stays valid until
 * sgc_close. */
SGC_API const uint32_t *sgc_screen(sgc_core *c, int *w, int *h);
/* Sound made since the last call: up to max_frames stereo samples at SGC_AUDIO_RATE */
SGC_API size_t sgc_audio(sgc_core *c, int16_t *out, size_t max_frames);
/* The same sound, or (longer != 0) up to 21 ms more of it, for when the game isn't keeping
 * up: see stretch.h. past: 1024 stereo samples the caller keeps; out: room for n + 1024 */
SGC_API size_t sgc_stretch(int16_t *past, const int16_t *in, size_t n, int16_t *out, int longer);

/* Why the core stopped (an instruction or hardware it lacks), or NULL while it runs */
SGC_API const char *sgc_halt_reason(sgc_core *c);

/* Samples with sound in them that the game has played so far (sgc_audio pads silence on
 * frames where there is none). Zero for as long as nothing audible has come out. */
SGC_API uint64_t sgc_audio_real(sgc_core *c);

/* Memory card in slot A: a 2 MB image (16 Mbit, 251 blocks), 0xFF when blank. Call
 * sgc_card_insert before the game starts reading it; the console starts with no card.
 * sgc_card_take copies the image out and returns 1 if the game changed it since the last
 * call (0, and nothing copied, otherwise). */
#define SGC_CARD_SIZE 0x200000
SGC_API void sgc_card_insert(sgc_core *c, const uint8_t *image, size_t size);
SGC_API int sgc_card_take(sgc_core *c, uint8_t *out, size_t cap);
SGC_API int sgc_card_dirty(sgc_core *c);

/* Reads the disc header without starting the console: game ID (7 bytes), title (65 bytes),
 * and the 96x32 banner as 0x00RRGGBB (3072 values, or NULL). Returns 0, or -1 with err set. */
SGC_API int sgc_disc_info(const char *path, char *id, char *title, uint32_t *banner,
                          char *err, int errlen);

/* Save states: the console's bytes between two frames. Call sgc_state_get with out = NULL
 * to learn the size, then with a buffer that big. sgc_state_load returns 0, or -1 if the
 * data isn't a state of this game from this version of the core. */
SGC_API size_t sgc_state_get(sgc_core *c, uint8_t *out, size_t cap);
SGC_API int sgc_state_load(sgc_core *c, const void *data, size_t size);

/* Drawing with the graphics card (core/gc/gx_gl.c) instead of the software renderer. The
 * frontend owns an OpenGL 3.3 core context and keeps it current on the thread that makes
 * these calls, sgc_run_frame and the state calls.
 *
 *   sgc_gl_enable   scale: the picture's size, in multiples of the console's own. get_proc
 *                   finds GL functions by name. Returns 1, or 0 with err set (the software
 *                   renderer stays). Call it between frames, at any time.
 *   sgc_gl_set_msaa  anti-aliasing: 0 (off), 2, 4 or 8 samples a pixel; returns what it got
 *   sgc_gl_present  draws the console's picture into the current framebuffer (ww x wh) in
 *                   the rectangle x, y, w, h from the top left, the rest bg (RGB 0..1), then
 *                   the overlay over all of it. The frontend swaps.
 *   sgc_gl_overlay  a picture for present to put over the game, 0xAARRGGBB; NULL for none
 *   sgc_gl_read_scan  the picture as it is on the card, RGBA bytes; returns 1, or 0 if it
 *                   isn't on the card (then sgc_screen has it)
 *   sgc_gl_disable  goes back to the software renderer; context_lost means no GL calls */
SGC_API int sgc_gl_enable(sgc_core *c, void *(*get_proc)(const char *), int scale, char *err, int errlen);
SGC_API void sgc_gl_disable(sgc_core *c, int context_lost);
SGC_API int sgc_gl_active(sgc_core *c);
SGC_API int sgc_gl_set_scale(sgc_core *c, int scale);
SGC_API int sgc_gl_set_msaa(sgc_core *c, int samples);
SGC_API int sgc_gl_set_aniso(sgc_core *c, int n);   /* sharper slanted textures: 2 to 16, 0 off */
/* 60 pictures a second for Twilight Princess, which draws 30: one is drawn between each two. */
SGC_API int sgc_gl_set_interp(sgc_core *c, int on);
/* 16:9, for the games that have it (Twilight Princess, with the graphics card drawing): the
 * picture sgc_gl_present draws is then meant for a 16:9 rectangle. sgc_wide: is it so now? */
SGC_API void sgc_set_wide(sgc_core *c, int on);
SGC_API int sgc_wide(sgc_core *c);
/* Twilight Princess's switches (the US disc): 0 is the game as it is. */
enum {
    TP_TEXT, TP_RUPEES, TP_BEEP, TP_FAR, TP_LOGOS,      /* text at once; a rupee's message once; no low-health beep; things drawn from afar; no logos */
    TP_CAM, TP_CAM_X, TP_CAM_Y,                         /* the right stick turns the camera up and down too; speeds in percent, 0 for 100, negative the other way round */
    TP_MUSIC_CUT, TP_SE_CUT,                            /* how much quieter, 0 to 100 percent */
    TP_INF_HEALTH, TP_INF_OIL, TP_INF_AMMO, TP_INF_RUPEES,
    TP_FORM, TP_CLIMB,                                  /* Down on the d-pad: wolf and back; faster on ladders and vines */
    TP_BOOTS, TP_AUTOSAVE,                              /* SGC_BOOTS: the iron boots on and off; the file saved in each new area */
    TP_INF_KEYS, TP_INF_MAGIC, TP_ALL_POES,             /* cheats; The Wind Waker's use these and the INF ones above too */
    TP_OPTS
};
#define SGC_LOOK 0x10000                                /* a button for sgc_set_input: with TP_CAM, through Link's eyes and back */
#define SGC_BOOTS 0x20000                               /* ...and with TP_BOOTS, the iron boots */
SGC_API void sgc_set_tp(sgc_core *c, int opt, int value);
SGC_API unsigned sgc_autosaves(sgc_core *c);            /* how many TP_AUTOSAVE has made */
SGC_API int sgc_gl_present(sgc_core *c, int ww, int wh, float x, float y, float w, float h,
                           int linear, const float *bg);
SGC_API void sgc_gl_overlay(sgc_core *c, const uint32_t *argb, int w, int h);
SGC_API int sgc_gl_read_scan(sgc_core *c, uint32_t *rgba, size_t cap, int *w, int *h);

/* For randomizers, which change things while the game runs (frontend/sparkplay/rando):
 *   sgc_mem_get/put  main memory, big-endian as the game sees it; -1 outside it
 *   sgc_hook         calls fn(user), on the thread in sgc_run_frame, whenever the game gets to the
 *                    instruction at addr; fn returns 1 to skip to the caller instead (pc = lr)
 *   sgc_reg(_set)    inside such a call: the CPU's general registers 0 to 31, SGC_LR, SGC_PC
 *   sgc_call         inside such a call: runs a function of the game's, arguments in r3 up,
 *                    and returns its r3; the registers are as they were afterwards */
typedef int (*sgc_hook_fn)(void *user);
enum { SGC_LR = 32, SGC_PC };
SGC_API int sgc_mem_get(sgc_core *c, uint32_t addr, uint8_t *out, uint32_t len);
SGC_API int sgc_mem_put(sgc_core *c, uint32_t addr, const uint8_t *data, uint32_t len);
SGC_API int sgc_hook(sgc_core *c, uint32_t addr, sgc_hook_fn fn, void *user);
SGC_API uint32_t sgc_reg(sgc_core *c, int i);
SGC_API void sgc_reg_set(sgc_core *c, int i, uint32_t v);
SGC_API uint32_t sgc_call(sgc_core *c, uint32_t addr, const uint32_t *args, int n);

#ifdef SGC_INTERNAL
struct gc;
/* The core's machine (core/gc/gc.h), for tools and tests */
struct gc *sgc_machine(sgc_core *c);
#endif

#endif
