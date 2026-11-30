/* Spark Play core API. Both cores (gb/ for Game Boy + Color, gba/ for Game Boy Advance)
 * implement exactly this interface; they build into one shared library, libsparkcore.so,
 * which the Python frontend loads with ctypes. Each core's functions are prefixed
 * (gb_ / gba_) and dispatch.c exposes the sc_ names below.
 *
 * Rules shared by both cores:
 *  - No global mutable state: every instance lives in its own context, so one process can
 *    run several consoles side by side (that is how link-cable trading works).
 *  - No I/O, no threads, no allocation after create (except create/destroy themselves).
 *  - Framebuffer is 0x00RRGGBB (XRGB8888), row-major, stride = width.
 *  - Audio is signed 16-bit stereo interleaved at SC_AUDIO_RATE, pulled after each frame.
 */
#ifndef SPARK_CORE_H
#define SPARK_CORE_H

#include <stddef.h>
#include <stdint.h>

#define SC_AUDIO_RATE 48000

enum sc_system { SC_NONE = 0, SC_GB = 1, SC_GBC = 2, SC_GBA = 3 };

/* Button bits: the GBA KEYINPUT order, so the GBA core can use it directly. */
enum {
    SC_A = 1 << 0, SC_B = 1 << 1, SC_SELECT = 1 << 2, SC_START = 1 << 3,
    SC_RIGHT = 1 << 4, SC_LEFT = 1 << 5, SC_UP = 1 << 6, SC_DOWN = 1 << 7,
    SC_R = 1 << 8, SC_L = 1 << 9,
};

typedef struct sc_core sc_core;

/* Detects the system from the ROM (GBA header / GB header, CGB flag 0x143).
 * bios may be NULL: the GBA core then boots with its built-in BIOS replacement (HLE SWIs),
 * the GB core skips the boot ROM. force_dmg=1 runs a dual-mode GBC cart as an original GB.
 * Returns NULL if the ROM is not recognised. */
sc_core *sc_create(const uint8_t *rom, size_t rom_len, const uint8_t *bios, size_t bios_len,
                   int force_dmg);
void sc_destroy(sc_core *c);
int sc_system(const sc_core *c);
const char *sc_title(const sc_core *c);       /* header title, NUL-terminated */
void sc_reset(sc_core *c);

void sc_set_keys(sc_core *c, uint32_t pressed);   /* bitmask of SC_* currently held */
void sc_run_frame(sc_core *c);                    /* one video frame (~1/59.7 s) */
const uint32_t *sc_framebuffer(const sc_core *c, int *w, int *h);
/* Copies up to max_frames stereo frames (2 int16 each) produced since the last call. */
size_t sc_audio(sc_core *c, int16_t *out, size_t max_frames);

/* Battery save (SRAM / Flash / EEPROM, plus RTC registers appended where the cart has one). */
size_t sc_save_size(const sc_core *c);
size_t sc_save_get(const sc_core *c, uint8_t *out, size_t max);
int sc_save_put(sc_core *c, const uint8_t *data, size_t len);   /* 0 ok */
int sc_save_dirty(sc_core *c);    /* 1 if the save changed since the last call; clears flag */

/* Save states: a full snapshot. Size is constant for a given core instance. */
size_t sc_state_size(const sc_core *c);
size_t sc_state_save(const sc_core *c, uint8_t *out, size_t max);
int sc_state_load(sc_core *c, const uint8_t *data, size_t len); /* 0 ok */

/* Real-time clock: seconds added to the host clock (games' clocks can be set in-game). */
void sc_set_rtc_offset(sc_core *c, int64_t seconds);

/* Link cable. Cores in one group are cabled together (GB: 2 max; GBA: up to 4, index =
 * player number). sc_run_frame_linked() advances every core in the group by one frame in
 * lockstep (small slices, alternating) so serial transfers land at the right time.
 * Cores of different families (GB vs GBA) cannot be linked: returns -1. */
int sc_link(sc_core **cores, int n);
void sc_unlink(sc_core *c);
void sc_run_frame_linked(sc_core **cores, int n);

#endif
