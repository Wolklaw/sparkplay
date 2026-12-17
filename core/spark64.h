/* Spark Play's own Nintendo 64 core (core/n64) as a shared library the frontend loads with
 * ctypes: build/libspark64.so on Linux, build/spark64.dll on Windows.
 *
 * One s64_core is one console running one game, read whole into memory at s64_open.
 * Every call is made from one thread.
 *
 *   s64_open     the game, then s64_save_put with the save file if there is one
 *   each frame:  s64_set_input, s64_run_frame, s64_screen, s64_audio
 *   s64_save_dirty -> s64_save_get to keep the save file, s64_close at the end
 */
#ifndef SPARK64_H
#define SPARK64_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define S64_API __declspec(dllexport)
#else
#define S64_API __attribute__((visibility("default")))
#endif

#define S64_AUDIO_RATE 48000            /* stereo samples a second */

/* Controller buttons */
enum {
    S64_A = 1 << 15, S64_B = 1 << 14, S64_Z = 1 << 13, S64_START = 1 << 12,
    S64_DUP = 1 << 11, S64_DDOWN = 1 << 10, S64_DLEFT = 1 << 9, S64_DRIGHT = 1 << 8,
    S64_L = 1 << 5, S64_R = 1 << 4,
    S64_CUP = 1 << 3, S64_CDOWN = 1 << 2, S64_CLEFT = 1 << 1, S64_CRIGHT = 1 << 0,
};

/* The cartridge's save chip (s64_save_type) */
enum { S64_SAVE_NONE, S64_SAVE_EEPROM_4K, S64_SAVE_EEPROM_16K, S64_SAVE_SRAM,
       S64_SAVE_FLASH };

typedef struct s64_core s64_core;

/* path is UTF-8: a .z64, .n64 or .v64 file in any of the three byte orders. Returns NULL
 * with err filled (a sentence for the user) if it can't be opened or isn't an N64 game. */
S64_API s64_core *s64_open(const char *path, char *err, int errlen);
S64_API void s64_close(s64_core *c);

/* From the cartridge header: the internal name (trimmed) and the game code ("NZLE") */
S64_API const char *s64_title(s64_core *c);
S64_API const char *s64_game_code(s64_core *c);
/* The header's revision byte (OoT 1.0 is 0, 1.1 is 1, 1.2 is 2) */
S64_API int s64_rom_version(s64_core *c);
/* Which CIC chip the cartridge has (6101, 6102, 6103, 6105, 6106, 7102) */
S64_API int s64_cic(s64_core *c);

/* Sends the core's log lines (and homebrew's IS-Viewer text) to stderr */
S64_API void s64_set_verbose(s64_core *c, int on);

/* Saves: the save chip's bytes as the console stores them (.eep, .sra or .fla) */
S64_API int s64_save_type(s64_core *c);
/* 0, or -1 if the data isn't the right size for the chip */
S64_API int s64_save_put(s64_core *c, const void *data, uint32_t size);
S64_API int s64_save_dirty(s64_core *c);
/* Writes up to cap bytes into out and returns the chip's size (0 = no save chip); call with
 * out = NULL to learn the size. Marks the save written when it fits. */
S64_API size_t s64_save_get(s64_core *c, uint8_t *out, size_t cap);

/* Input for the next frame. stick: -128..127 each way, up is positive y. */
S64_API void s64_set_input(s64_core *c, int port, uint32_t buttons, int stick_x, int stick_y);
/* Which controllers are plugged in, a bit per port (port 1 alone by default) */
S64_API void s64_set_pads(s64_core *c, int mask);
/* Puts a Rumble Pak in every controller (on = 1) or takes it out. A game finds it the next
 * time it looks for one, usually at boot or when it loads a file. */
S64_API void s64_set_rumble_pak(s64_core *c, int on);
/* How much of the time since the last call port's Rumble Pak motor ran, 0 to 1000 */
S64_API int s64_rumble(s64_core *c, int port);
S64_API void s64_run_frame(s64_core *c);
/* Frames a second the game runs at: 59.83 for NTSC games, 49.92 for PAL */
S64_API double s64_frame_rate(s64_core *c);

/* The picture as 0x00RRGGBB rows from the top left, w x h (up to 640 x 576). The pointer
 * stays valid until s64_close; w and h can change from frame to frame. */
S64_API const uint32_t *s64_screen(s64_core *c, int *w, int *h);

/* Sound made since the last call: up to max_frames stereo samples at S64_AUDIO_RATE */
S64_API size_t s64_audio(s64_core *c, int16_t *out, size_t max_frames);
/* The same sound, or (longer != 0) up to 21 ms more of it, for when the game isn't keeping
 * up: see stretch.h. past: 1024 stereo samples the caller keeps; out: room for n + 1024 */
S64_API size_t s64_stretch(int16_t *past, const int16_t *in, size_t n, int16_t *out, int longer);

/* Why the game stopped (crashed, or needs something the core lacks), or NULL while it runs */
S64_API const char *s64_halt_reason(s64_core *c);

/* Save states: the whole console between two frames. Call s64_state_get with out = NULL to
 * learn the size, then with a buffer that big. s64_state_load returns 0, or -1 if the data
 * isn't a state of this game from this version of the core (the game goes on unchanged).
 * Loading also moves the save chip back to the state's. */
S64_API size_t s64_state_get(s64_core *c, uint8_t *out, size_t cap);
S64_API int s64_state_load(s64_core *c, const void *data, size_t size);

/* Starts the game over (the reset button), keeping its save */
S64_API void s64_reset(s64_core *c);

/* Hybrid translation (tools/n64rec): load a shared library the converter built from the
 * game's own ROM. Returns 0, or -1 with err filled. Where a translated block exists and the
 * code in memory still matches, it runs natively; everything else is interpreted. */
S64_API int s64_rec_load(s64_core *c, const char *path, char *err, int errlen);
/* How the CPU runs: 0 the plain interpreter (the default), 1 the interpreter taking
 * interrupts only at block boundaries (what a translation does; for comparing runs),
 * 2 translated blocks where there are any (needs s64_rec_load) */
S64_API void s64_rec_mode(s64_core *c, int mode);
/* Instructions run natively and interpreted so far (modes 1 and 2), and how many times
 * a hooked function was reached */
S64_API void s64_rec_stats(s64_core *c, uint64_t *native_insns, uint64_t *interp_insns,
                           uint64_t *hook_calls);
/* Switches the built-in hooks for this game and revision on (or off, 0). Returns how many
 * there are for this ROM. A hook only counts calls to a function; nothing changes. */
S64_API int s64_rec_hooks(s64_core *c, int on);
/* 16:9 for the game's 3D view (Ocarina of Time, GameCube US only so far). The picture stays as
 * wide in pixels as before, 4:3 worth of them, so the host stretches it to 16:9. Returns 1 when
 * it applies to the loaded game. Call before the game builds its first view. */
S64_API int s64_widescreen(s64_core *c, int on);
/* The core's n64 struct (core/n64/n64.h), for tests */
S64_API void *s64_debug_n64(s64_core *c);

/* High-level graphics: draws the game's display lists on the GPU instead of running the RSP and
 * the RDP. Off by default. get_proc is the host's eglGetProcAddress or SDL_GL_GetProcAddress, and
 * an OpenGL 3.3 context must be current on every s64_run_frame. scale 1 is native 320x240.
 * Returns -1 with err filled if the context can't do it. s64_screen still shows the console's own
 * picture, read from the memory the GPU path writes back. */
S64_API int s64_hle_enable(s64_core *c, void *(*get_proc)(const char *), int scale, char *err, int errlen);
/* Turns it off and frees the GPU's objects, so the context must be current. s64_close frees them
 * too if this wasn't called, so the context must be current then as well. */
S64_API void s64_hle_disable(s64_core *c);
S64_API int s64_hle_active(s64_core *c);
/* debug: the last image drawn at a RDRAM address, w x h RGBA8; 0 if none */
S64_API int s64_hle_read_image(s64_core *c, uint32_t addr, uint32_t *rgba, int w, int h);
/* Showing the picture without reading it back. All of these need the GL context current.
 * scanout: the texture of the console's current picture. Returns 1 when it is the GPU's own render
 * target (w, h in texels, from the top left of a tw x th texture), 0 when the GPU didn't draw it
 * this time (a game that draws with the CPU, a state just loaded) and the texture is the console's
 * own picture (s64_screen) instead. Either way the texture is the core's: don't delete it.
 * present: clears the window (size ww x wh) to bg[3] (0..1), draws that picture into the rectangle
 * x, y, w, h (window pixels, y down; linear 0/1 picks the filter) and then the overlay if any.
 * The host swaps. overlay: an image over the whole window, w x h, 32 bit BGRA with alpha already
 * multiplied in (SDL's ARGB8888 surface on a little endian machine); NULL removes it. */
/* the render scale (1..8) between frames; returns the scale now in use. read_scan: the picture at that scale as RGBA8
 * (r in the low byte), w x h from the top left, into room for cap pixels; 0 if the GPU's copy isn't the current one */
S64_API int s64_hle_set_scale(s64_core *c, int scale);
S64_API int s64_hle_read_scan(s64_core *c, uint32_t *rgba, size_t cap, int *w, int *h);
/* anti-aliasing of the scaled picture (it needs scale 2 or more): samples per pixel, 0 off, 2, 4 or 8;
 * returns the number in use (lower if the driver can't do more). Only the shown picture is smoothed */
S64_API int s64_hle_set_msaa(s64_core *c, int samples);
S64_API int s64_hle_scanout(s64_core *c, uint32_t *tex, int *tw, int *th, int *w, int *h);
S64_API int s64_hle_present(s64_core *c, int ww, int wh, float x, float y, float w, float h, int linear,
                            const float *bg);
S64_API void s64_hle_overlay(s64_core *c, const uint32_t *bgra, int w, int h);
/* debug: tasks, triangles, draws, textures decoded, texture hits, rects, commands, unknown commands,
 * then frame interpolation: vertex loads, loads matched to the task before, camera cuts, in-between
 * pictures shown, real pictures shown */
S64_API void s64_hle_stats(s64_core *c, uint64_t *out, int n);
/* frame interpolation (off by default): when a game shows each picture for several fields, show
 * pictures in between, drawn with every vertex part of the way from the frame before. Costs one
 * more draw of the frame per extra field and two fields of delay. Returns 1 if on */
S64_API int s64_hle_set_interpolation(s64_core *c, int on);
/* debug: in-between picture step for frame buffer addr, whole, bottom row first; 0 if none ready */
S64_API int s64_hle_read_interp(s64_core *c, uint32_t addr, int step, uint32_t *rgba, size_t cap, int *w, int *h);

/* ── game enhancements ──
 * Ocarina of Time (GameCube US, Master Quest GameCube US, N64 1.0) and Majora's Mask (N64 US);
 * every one is off until set, and with all of them off the game runs bit for bit as without. The
 * ids are the OOT_ENH_* values below. s64_set_enhancement returns 1 when the setting applies to the
 * loaded game (the value is kept either way), and it is safe to call at any time, also before the
 * game has started. */
#define S64_ENH_FREECAM        0   /* 1: the aux stick orbits the camera around Link */
#define S64_ENH_CAM_INVERT_X   1
#define S64_ENH_CAM_INVERT_Y   2
#define S64_ENH_CAM_SPEED      3   /* percent, default 100, 10..400 */
#define S64_ENH_CAM_IDLE       4   /* game updates (20 a second) of a still stick before the game's
                                      camera takes over again, default 60, 0 = never */
#define S64_ENH_FAST_TEXT      5   /* text speed: 0 the game's, 1..4 for 2x..5x */
#define S64_ENH_NO_SHAKE       6   /* 1: no camera shake */
#define S64_ENH_NO_LOWHP_BEEP  7   /* 1: no low-health beeping */
#define S64_ENH_SKIP_INTRO     8   /* 1: the Nintendo logo goes straight to the file select (and so
                                      does anything that would show the title screen); it changes
                                      nothing while the title or the file select is up */
#define S64_ENH_NO_NAVI_CALL   9   /* 1: Navi (Tatl in Majora's Mask) doesn't call out "Hey!" or
                                      "Listen!" when the C-up icon starts flashing; the icon still
                                      flashes */
#define S64_ENH_FAST_CHESTS   10   /* 1: every chest opens the short way: Link flips the lid and
                                      holds the item up, with no slow kneel and creak first */
#define S64_ENH_DPAD_MENUS    11   /* 1: the D-pad moves the cursor in menus (the pause menu, the
                                      file select) as the stick does, when the stick is near
                                      the centre; it is left alone during gameplay. A host that
                                      puts other buttons on the pad's D-pad sends the N64 D-pad
                                      for it while s64_menu_up says so. */
#define S64_ENH_FAST_SONGS    12   /* 1: after Link plays a song on the ocarina, the game goes
                                      straight to its name and effect; the notes aren't played
                                      back first */
#define S64_ENH_FAST_TRANSFORM 13  /* 1: putting on or taking off the Deku, Goron or Zora Mask
                                      (Majora's Mask) gives Link back after about 1.5 seconds
                                      instead of 4 to 6 */
#define S64_ENH_SKIP_AREA_INTROS 14 /* 1: the camera pan over an area the first time Link
                                      enters it (OoT: Lake Hylia, Kakariko...; MM: Southern Swamp,
                                      Snowhead...) is skipped: Link has control at once. Only the
                                      known pans (14 OoT, 17 MM); story scenes still play */
#define S64_ENH_DPAD_EQUIP    15   /* 1 (Ocarina of Time): in play, a D-pad press puts on or takes
                                      off boots or a tunic, as the pause menu would: left the Iron
                                      Boots, right the Hover Boots, up the Goron Tunic, down the
                                      Zora Tunic (again: back to the Kokiri ones). Adult Link,
                                      owned items only. A host that puts other buttons on the
                                      pad's D-pad sends the N64 D-pad for it while
                                      s64_dpad_equip says so. */
#define S64_ENH_DPAD_ITEMS    16   /* 1 (Majora's Mask): in play, a D-pad press uses an item as a
                                      C button would, whatever the C buttons hold: up the Goron
                                      Mask, left the Deku Mask, right the Zora Mask, down the
                                      ocarina. Items in the inventory only. The item is lent to
                                      C-left for about a tenth of a second (C-left is held for the
                                      game meanwhile), then C-left gets its own back. The host
                                      sends the N64 D-pad while s64_dpad_equip says so. */
#define S64_ENH_FULL_DETAIL_LINK 17 /* 1: Link is always drawn with his full-detail model. The
                                      game switches to a low-detail one when he is a short way
                                      in front of the camera (160 units). Ocarina of Time only:
                                      Majora's Mask draws the same model at every distance. */
#define S64_ENH_REMEMBER_SAVE 18   /* 1 (Ocarina of Time): loading a file starts Link where he
                                      was saved, at the entrance he last came in by, instead of
                                      his house or the Temple of Time. Dungeons, boss rooms and
                                      grottos keep the game's own choice. */
#define S64_ENH_FAR_ACTORS    19   /* 1 (Ocarina of Time, Majora's Mask): actors past their draw
                                      distance are still drawn when they are in view. Only the
                                      picture changes: the game updates an actor only after it
                                      was in range, and that is left as it was, so a far actor
                                      stands still until Link gets near. */
#define S64_ENH_FAST_PUSH     20   /* 1: push and pull blocks move two to three
                                      times as fast, and the rest between one push and the next
                                      is shorter */
#define S64_ENH_MUSIC_VOL     21   /* percent, default 100, 0..100: the game's music and fanfares */
#define S64_ENH_SFX_VOL       22   /* percent, default 100, 0..100: sound effects and voices (and
                                      Majora's Mask's ambience) */
#define S64_ENH_AUTOSAVE      23   /* 1: a moment after Link comes into a new area, the file is
                                      saved. Not right after loading a state. Ocarina of Time: as
                                      the pause menu saves it, once it could there. Majora's
                                      Mask: as an owl statue saves it, but loading it starts at
                                      the entrance it was made at and (while this is 1) doesn't
                                      use it up. The game saving the file itself does. */
/* Cheats (Ocarina of Time and Majora's Mask), only while a file is being played: */
#define S64_ENH_INF_HEALTH    24   /* 1: hearts are filled back up after a hit; a hit that takes
                                      the last heart still kills */
#define S64_ENH_INF_MAGIC     25   /* 1: the magic meter is filled back up whenever no spell is
                                      drawing on it */
#define S64_ENH_INF_AMMO      26   /* 1: sticks, nuts, bombs, bombchus, arrows and seeds the file
                                      has stay at what the bag or quiver holds */
#define S64_ENH_INF_RUPEES    27   /* 1: the wallet stays full */
#define S64_ENH_SKIP_CUTSCENES 28  /* 1: pressing Start while a cutscene plays skips it.
                                      It is run through (s64_rushing), and the text boxes in
                                      it, until it's over, something has to be answered or
                                      played, or Start is pressed again. In Ocarina of Time an
                                      area's entrance cutscene is jumped to its end instead,
                                      when its script ends it by itself (a "go to an area" or
                                      "stop" command) with nothing to answer or play first.
                                      Not in the title's demo. */
#define S64_ENH_MM_MASK       29   /* Ocarina of Time: 0 off; 1..24: one of Majora's Mask's masks
                                      by its number there (1 Mask of Truth .. 24 Deku Mask) is drawn
                                      on Link's head, child or adult. Needs s64_set_mm_rom first;
                                      a mask of his own Link has on wins. Three work as there:
                                      4 Bunny Hood, runs half again as fast (not drawn; no ROM
                                      needed); 18 Blast Mask, B makes an explosion at his face
                                      (it hurts him too), then waits two seconds; 20 Giant's
                                      Mask, twice the size S64_ENH_LINK_SIZE gives, up to 300%.
                                      The rest are only a look. */
#define S64_ENH_LINK_SIZE     30   /* percent, default 100, 25..300: Link's size (Ocarina of Time,
                                      Majora's Mask). Only how big he is drawn and stands: his
                                      speed, reach and jumps stay the game's */
#define S64_ENH_ALL_TOKENS    31   /* 1 (cheat): the Gold Skulltula token count is kept at 100
                                      (Ocarina of Time), and at 30 for each Spider House
                                      (Majora's Mask). Turned off, the count stays where it is. */
#define S64_ENH_INF_KEYS      32   /* 1 (cheat): every dungeon with small keys has one at least */
S64_API int s64_set_enhancement(s64_core *c, int id, int value);
/* Reads Majora's Mask's masks out of a Majora's Mask N64 US ROM (any byte order) for
   S64_ENH_MM_MASK; NULL forgets them. Returns a bit for each mask that can be drawn (bit i for
   mask i + 1; 22 of the 24), 0 if the ROM isn't that game. */
S64_API unsigned s64_set_mm_rom(s64_core *c, const uint8_t *rom, size_t len);
/* MM masks drawn on Link so far, in frames (for tests) */
S64_API unsigned s64_mask_draws(s64_core *c);
S64_API int s64_get_enhancement(s64_core *c, int id);
/* The second stick, in the N64 stick's units (about -80..80, up is positive), as s64_set_input
 * takes the first. Call it every frame. It only does anything with S64_ENH_FREECAM on; it
 * doesn't press any button, so the host stops mapping that stick to the C buttons while the
 * free camera is on and gives the C buttons other inputs. */
S64_API void s64_set_aux_stick(s64_core *c, int x, int y);
/* Game updates the free camera has steered so far (tests) */
S64_API unsigned s64_cam_steered(s64_core *c);
/* Navi's (Tatl's) calls kept quiet so far (tests) */
S64_API unsigned s64_navi_muted(s64_core *c);
/* Forced talks with Navi made optional (C-up) so far, Ocarina of Time (tests) */
S64_API unsigned s64_navi_unforced(s64_core *c);
/* Frames fast chests turned a chest's opening short so far (tests) */
S64_API unsigned s64_chest_flips(s64_core *c);
/* Frames the D-pad drove the stick in a menu so far (tests) */
S64_API unsigned s64_dpad_frames(s64_core *c);
/* Frames the right stick aimed (first person, bow...) with the free camera on so far (tests) */
S64_API unsigned s64_aim_frames(s64_core *c);
/* Song playbacks S64_ENH_FAST_SONGS cut short so far (for tests) */
S64_API unsigned s64_song_skips(s64_core *c);
/* Mask transformations S64_ENH_FAST_TRANSFORM cut short so far (for tests) */
S64_API unsigned s64_xf_skips(s64_core *c);
/* Song of Time swirls (MM) S64_ENH_FAST_SONGS cut short so far (for tests) */
S64_API unsigned s64_sot_skips(s64_core *c);
/* Warp song arrivals (OoT) S64_ENH_FAST_SONGS cut short so far (for tests) */
S64_API unsigned s64_warp_skips(s64_core *c);
/* Song of Double Time swirls (MM) S64_ENH_FAST_SONGS cut short so far (for tests) */
S64_API unsigned s64_dt_skips(s64_core *c);
/* Song of Soaring departures (MM) S64_ENH_FAST_SONGS cut short so far (for tests) */
S64_API unsigned s64_sc_skips(s64_core *c);
/* First-visit area pans (OoT, MM) S64_ENH_SKIP_AREA_INTROS skipped so far (for tests) */
S64_API unsigned s64_intro_skips(s64_core *c);
/* 1 while S64_ENH_SKIP_CUTSCENES is running a cutscene through: until it's 0 again,
   run frames as fast as they go. The pad is the skip's meanwhile, but for Start, which stops it. */
S64_API int s64_rushing(s64_core *c);
/* 1: frames run without drawing or sound, many times faster; the picture and the sound then hold
   nothing to show. The game runs on the same. For s64_rushing. */
S64_API void s64_set_draw_skip(s64_core *c, int on);
/* Cutscenes S64_ENH_SKIP_CUTSCENES jumped or ran through so far (for tests) */
S64_API unsigned s64_cs_skips(s64_core *c);
/* Saves S64_ENH_AUTOSAVE wrote so far (for tests) */
S64_API unsigned s64_autosaves(s64_core *c);
/* Values the cheats (S64_ENH_INF_*) filled back up so far (for tests) */
S64_API unsigned s64_cheat_refills(s64_core *c);
/* 1 while S64_ENH_DPAD_MENUS is on and a menu is up, as of the last frame run */
S64_API int s64_menu_up(s64_core *c);
/* Boots and tunic changes S64_ENH_DPAD_EQUIP made so far (for tests) */
S64_API unsigned s64_equip_swaps(s64_core *c);
S64_API unsigned s64_mask_blasts(s64_core *c);       /* Blast Mask explosions made */
S64_API unsigned s64_mask_blast_bomb(s64_core *c);   /* the last one's actor */
S64_API unsigned s64_mask_bunny_boosts(s64_core *c); /* Bunny Hood: updates sped up */
/* D-pad presses for boots or a tunic the game answered itself, so S64_ENH_DPAD_EQUIP left them
 * alone (some randomizer seeds have their own D-pad boots; for tests) */
S64_API unsigned s64_equip_game(s64_core *c);
/* 1 while S64_ENH_DPAD_EQUIP or S64_ENH_DPAD_ITEMS is on and the loaded game has it, or the
 * game has a D-pad of its own in play (an OoT Randomizer seed: S64_ENH_DPAD_EQUIP isn't offered
 * there), and no text box (nor the ocarina) is up, as of the last frame run */
S64_API int s64_dpad_equip(s64_core *c);
/* Items S64_ENH_DPAD_ITEMS used so far (for tests) */
S64_API unsigned s64_item_uses(s64_core *c);
/* Low-detail draws of Link S64_ENH_FULL_DETAIL_LINK turned full-detail so far (for tests) */
S64_API unsigned s64_lod_forced(s64_core *c);
/* Actor draws S64_ENH_FAR_ACTORS added so far (for tests) */
S64_API unsigned s64_far_drawn(s64_core *c);
/* Game updates of block pushes S64_ENH_FAST_PUSH sped up so far (for tests) */
S64_API unsigned s64_push_steps(s64_core *c);
/* Volumes S64_ENH_MUSIC_VOL and S64_ENH_SFX_VOL changed so far (for tests) */
S64_API unsigned s64_vol_writes(s64_core *c);
/* The address of sequence player idx (0 music, 1 fanfares, 2 effects, 3 more music, 4 ambience in
   Majora's Mask) as the volume hook last saw it, or 0 (for tests) */
S64_API unsigned s64_seq_player(s64_core *c, int idx);

/* ── shared seeds (frontend/sparkplay/shared.py) ── */

/* Whether a save file is being played: not the title screen, its demos or the file select. For Ocarina
 * of Time (US 1.0, so also the randomizer's seeds) and Majora's Mask (US). */
S64_API int s64_in_play(s64_core *c);
/* The console's 8 MB of memory, big-endian. Valid until s64_close; between frames only. */
S64_API uint8_t *s64_ram(s64_core *c);
/* The cartridge, big-endian, and how many bytes it is. Valid until s64_close. */
S64_API const uint8_t *s64_rom(s64_core *c, uint32_t *size);

/* ── hooks for the host (frontend/sparkplay/rando: the randomizer) ──
 * fn(id) runs on the thread in s64_run_frame whenever the game calls addr and the nwords (0 to 4)
 * instruction words there are the given ones. ovl: addr is in code the game loads at run time.
 * Inside fn the registers and s64_ram may be read and written, and s64_rom read, but nothing else called. fn
 * returns 0 to let the game's function run, or 1 to return to its caller at once (with v0, register
 * 2, as fn left it). There is no taking one out. 0, or -1 when there's no room for it. */
typedef int (*s64_hook_fn)(int id);
S64_API int s64_hook(s64_core *c, uint32_t addr, const uint32_t *words, int nwords, int ovl, s64_hook_fn fn, int id);
/* General registers (0 to 31), low 32 bits; a set one is sign-extended, as the console's are */
S64_API uint32_t s64_reg(s64_core *c, int i);
S64_API void s64_reg_set(s64_core *c, int i, uint32_t v);

#endif
