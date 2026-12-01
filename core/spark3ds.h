/* Spark Play's own 3DS core (core/n3ds) as a shared library the frontend loads with ctypes:
 * build/libspark3ds.so on Linux, build/spark3ds.dll on Windows.
 *
 * One s3_core is one console running one game. The game file stays open while it runs
 * (the core reads its RomFS from it). Every call is made from one thread; the core starts
 * its own helper threads for drawing.
 *
 *   s3_open      the game, then s3_set_font (and any s3_set_system_archive / s3_save_put)
 *   each frame:  s3_set_input, s3_run_frame, s3_screen for both screens, s3_audio
 *   s3_save_dirty -> s3_save_get to keep the save file, s3_close at the end
 */
#ifndef SPARK3DS_H
#define SPARK3DS_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define S3_API __declspec(dllexport)
#else
#define S3_API __attribute__((visibility("default")))
#endif

#define S3_AUDIO_RATE 32728            /* stereo samples a second */
#define S3_TOP_W 400
#define S3_BOTTOM_W 320
#define S3_H 240

/* Buttons, as the 3DS numbers them */
enum {
    S3_A = 1 << 0, S3_B = 1 << 1, S3_SELECT = 1 << 2, S3_START = 1 << 3,
    S3_RIGHT = 1 << 4, S3_LEFT = 1 << 5, S3_UP = 1 << 6, S3_DOWN = 1 << 7,
    S3_R = 1 << 8, S3_L = 1 << 9, S3_X = 1 << 10, S3_Y = 1 << 11,
    S3_ZL = 1 << 14, S3_ZR = 1 << 15,
};

typedef struct s3_core s3_core;

/* path is UTF-8. Returns NULL with err filled (a sentence for the user) if the file can't
 * be opened or isn't a decrypted 3DS game the core can run. */
S3_API s3_core *s3_open(const char *path, char *err, int errlen);
S3_API void s3_close(s3_core *c);

/* The game's title ID, product code ("CTR-P-AJRE") and short name */
S3_API uint64_t s3_title_id(s3_core *c);
S3_API const char *s3_product_code(s3_core *c);
S3_API const char *s3_short_name(s3_core *c);

/* The system font (a CFNT file); 0, or -1 if it isn't one. Before the first frame. */
S3_API int s3_set_font(s3_core *c, const void *data, uint32_t size);
/* A system data title from the user's own console dump, used instead of the core's own
 * stand-in when it has one; see n3ds_set_system_archive */
S3_API int s3_set_system_archive(s3_core *c, uint64_t title_id, const void *data, uint32_t size);
/* The console's language (0 Japanese, 1 English, 2 French, 3 German, 4 Italian,
 * 5 Spanish, 6 Chinese, 7 Korean, 8 Dutch, 9 Portuguese, 10 Russian, 11 Taiwanese).
 * The region follows the game's product code. Before the first frame. */
S3_API void s3_set_language(s3_core *c, int language);
/* Sends the core's log lines to stderr (for bug reports) */
S3_API void s3_set_verbose(s3_core *c, int on);

/* Saves: the game's save data and extra data as one blob */
S3_API int s3_save_put(s3_core *c, const void *data, uint32_t size);
S3_API int s3_save_dirty(s3_core *c);
/* Writes up to cap bytes into out and returns the blob's full size (0 = no saves yet);
 * call with out = NULL to learn the size. Marks everything saved when it fits. */
S3_API size_t s3_save_get(s3_core *c, uint8_t *out, size_t cap);

/* Input for the next frame. circle and cstick: -156..156, up is positive y.
 * touch: 0..319 x 0..239 on the bottom screen while touching. */
S3_API void s3_set_input(s3_core *c, uint32_t buttons, int circle_x, int circle_y,
                         int cstick_x, int cstick_y, int touching, int touch_x, int touch_y);
S3_API void s3_run_frame(s3_core *c);
/* Frames a second the game runs at (59.83) */
S3_API double s3_frame_rate(void);

/* A screen (0 = top 400x240, 1 = bottom 320x240) as 0x00RRGGBB rows from the top left.
 * The pointer stays valid until s3_close. Returns NULL only for a bad screen number; a
 * screen the game hasn't shown anything on yet is black. */
S3_API const uint32_t *s3_screen(s3_core *c, int screen);

/* Sound mixed since the last call: up to max_frames stereo samples at S3_AUDIO_RATE */
S3_API size_t s3_audio(s3_core *c, int16_t *out, size_t max_frames);

/* Why the game stopped (crashed, ended, needs something the core lacks), or NULL while
 * it runs */
S3_API const char *s3_halt_reason(s3_core *c);

/* Save states: the whole console between two frames. s3_state_get writes up to cap
 * bytes into out and returns the state's full size (0 = out of memory); call with
 * out = NULL first to learn the size, then again with a buffer that big for the same
 * state. s3_state_load returns 0, or -1 if the data isn't a state of this game from this
 * version of the core; the game goes on unchanged then (-2: it couldn't be put back,
 * out of memory, and the game has stopped; see s3_halt_reason). Loading moves the game's own
 * saves back to the state's too (s3_save_get gives those from then on). */
S3_API size_t s3_state_get(s3_core *c, uint8_t *out, size_t cap);
S3_API int s3_state_load(s3_core *c, const void *data, size_t size);

/* Starts the game over, keeping its saves */
S3_API int s3_reset(s3_core *c, char *err, int errlen);

#endif
