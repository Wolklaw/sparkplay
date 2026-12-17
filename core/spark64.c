/* The N64 core's public API (see spark64.h) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "stretch.h"
#include "spark64.h"
#include "n64/n64.h"
#include "n64/rec.h"
#include "n64/hle.h"
#include "n64/oot_enh.h"

#define MAX_ROM (64u << 20)
#define STATE_MAGIC 0x53363453u         /* "S64S" */
#define STATE_VERSION 1u

struct s64_core {
    n64 *n;
    u8 *rom;
    u32 rom_size;
    char title[21];
    char code[5];
    int verbose;
    hle_backend *gl;
    int ws;
    int interp;                 /* frame interpolation asked for (s64_hle_set_interpolation) */
    struct host_hook { s64_hook_fn fn; int id; } hooks[128];
    int nhooks;
    oot_enh *enh;               /* game enhancements, see the end of this file */
};

static FILE *open_utf8(const char *path) {
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = malloc((size_t)n * sizeof *w);
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, n);
    FILE *f = _wfopen(w, L"rb");
    free(w);
    return f;
#else
    return fopen(path, "rb");
#endif
}

static void fail(char *err, int errlen, const char *msg) {
    if (err && errlen > 0) snprintf(err, (size_t)errlen, "%s", msg);
}

static void log_line(void *user, const char *line) {
    s64_core *c = user;
    if (c->verbose) fprintf(stderr, "[n64] %s\n", line);
}

/* Dumps come in three byte orders; the console's own (.z64) is big-endian */
static int normalize(u8 *rom, u32 size) {
    u32 magic = be32(rom);
    if (magic == 0x80371240) return 0;
    if (magic == 0x37804012) {                        /* .v64: 16-bit words swapped */
        for (u32 i = 0; i + 1 < size; i += 2) {
            u8 t = rom[i]; rom[i] = rom[i + 1]; rom[i + 1] = t;
        }
        return 0;
    }
    if (magic == 0x40123780) {                        /* .n64: little-endian words */
        for (u32 i = 0; i + 3 < size; i += 4) {
            u8 a = rom[i], b = rom[i + 1];
            rom[i] = rom[i + 3]; rom[i + 1] = rom[i + 2]; rom[i + 2] = b; rom[i + 3] = a;
        }
        return 0;
    }
    return -1;
}

s64_core *s64_open(const char *path, char *err, int errlen) {
    s64_core *c = calloc(1, sizeof *c);
    if (!c) { fail(err, errlen, "Out of memory."); return NULL; }
    FILE *f = path ? open_utf8(path) : NULL;
    if (!f) { fail(err, errlen, "Couldn't open the game file."); free(c); return NULL; }
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (size < 0x1000 || (unsigned long)size > MAX_ROM) {
        fclose(f);
        fail(err, errlen, size < 0x1000 ? "The game file is too small to be an N64 game."
                                        : "The game file is bigger than any N64 cartridge.");
        free(c);
        return NULL;
    }
    /* Rounded up to a whole word, so the bus can read the last one */
    c->rom_size = (u32)((size + 3) & ~3l);
    c->rom = calloc(1, c->rom_size);
    c->n = calloc(1, sizeof *c->n);
    if (!c->rom || !c->n) {
        fclose(f);
        fail(err, errlen, "Out of memory.");
        s64_close(c);
        return NULL;
    }
    rewind(f);
    size_t got = fread(c->rom, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) {
        fail(err, errlen, "Couldn't read the game file.");
        s64_close(c);
        return NULL;
    }
    if (normalize(c->rom, c->rom_size) < 0) {
        fail(err, errlen, "This isn't an N64 game (the file doesn't start with an N64 header).");
        s64_close(c);
        return NULL;
    }
    memcpy(c->title, c->rom + 0x20, 20);
    for (int i = 19; i >= 0 && (c->title[i] == ' ' || c->title[i] == 0); i--) c->title[i] = 0;
    for (int i = 0; i < 4; i++) {
        u8 ch = c->rom[0x3B + i];
        c->code[i] = (char)(ch >= 0x20 && ch < 0x7F ? ch : '?');
    }
    n64 *n = c->n;
    n->rom = c->rom;
    n->rom_size = c->rom_size;
    n->log = log_line;
    n->log_user = c;
    n->pads = 1;
    n->save_type = n64_save_type_for(c->rom, c->rom_size);
    /* Blank chips read as all ones */
    memset(n->eeprom, 0xFF, sizeof n->eeprom);
    memset(n->sram, 0xFF, sizeof n->sram);
    memset(n->flash, 0xFF, sizeof n->flash);
    n64_power(n);
    return c;
}

void s64_close(s64_core *c) {
    if (!c) return;
    if (c->n) { c->n->hle_on = 0; hle_destroy(c->n->hle); c->n->hle = NULL; }
    if (c->gl) hle_gl_destroy(c->gl);
    oot_enh_free(c->enh);
    rec_free(c->n);
    free(c->n);
    free(c->rom);
    free(c);
}

const char *s64_title(s64_core *c) { return c->title; }
const char *s64_game_code(s64_core *c) { return c->code; }
const uint8_t *s64_rom(s64_core *c, uint32_t *size) { *size = c->rom_size; return c->rom; }
int s64_rom_version(s64_core *c) { return c->rom[0x3F]; }
int s64_cic(s64_core *c) { return (int)c->n->cic; }
void s64_set_verbose(s64_core *c, int on) { c->verbose = on; }

/* ── saves ── */

int s64_save_type(s64_core *c) { return c->n->save_type; }

static u8 *chip(n64 *n, size_t *size) {
    switch (n->save_type) {
    case SAVE_EEPROM_4K: *size = 512; return n->eeprom;
    case SAVE_EEPROM_16K: *size = 2048; return n->eeprom;
    case SAVE_SRAM: *size = SRAM_SIZE; return n->sram;
    case SAVE_FLASH: *size = FLASH_SIZE; return n->flash;
    }
    *size = 0;
    return NULL;
}

int s64_save_put(s64_core *c, const void *data, uint32_t size) {
    size_t want;
    u8 *p = chip(c->n, &want);
    if (!p || !data) return -1;
    /* Some tools write a 4 Kbit EEPROM as 2 KB with the rest unused: take the start */
    if (size < want) return -1;
    memcpy(p, data, want);
    c->n->save_dirty = 0;
    return 0;
}

int s64_save_dirty(s64_core *c) { return c->n->save_dirty; }

size_t s64_save_get(s64_core *c, uint8_t *out, size_t cap) {
    size_t size;
    u8 *p = chip(c->n, &size);
    if (!p) return 0;
    if (out && cap >= size) {
        memcpy(out, p, size);
        c->n->save_dirty = 0;
    }
    return size;
}

/* ── running ── */

void s64_set_input(s64_core *c, int port, uint32_t buttons, int stick_x, int stick_y) {
    if (port < 0 || port > 3) return;
    n64 *n = c->n;
    if (stick_x < -128) stick_x = -128;
    if (stick_x > 127) stick_x = 127;
    if (stick_y < -128) stick_y = -128;
    if (stick_y > 127) stick_y = 127;
    if (port == 0 && c->enh && !oot_enh_menu_stick(c->enh, buttons, &stick_x, &stick_y))
        oot_enh_aim_stick(c->enh, &stick_x, &stick_y);
    if (port == 0 && c->enh) {
        buttons = oot_enh_equip_input(c->enh, buttons);
        if (oot_enh_rushing(c->enh)) return;        /* the pad is the cutscene's being run through */
    }
    n->buttons[port] = buttons & 0xFFFF & ~0xC0u;      /* bits 6 and 7 aren't buttons */
    n->stick_x[port] = (s8)stick_x;
    n->stick_y[port] = (s8)stick_y;
}

void s64_set_pads(s64_core *c, int mask) { c->n->pads = mask & 0xF; }

void s64_set_rumble_pak(s64_core *c, int on) {
    c->n->rumble_pak = on != 0;
    if (!on) memset(c->n->motor, 0, sizeof c->n->motor);
}

int s64_rumble(s64_core *c, int port) { return pif_motor(c->n, port); }

void s64_run_frame(s64_core *c) {
    if (c->n->halt[0]) return;
    n64_run_frame(c->n);
    if (c->enh) oot_enh_frame(c->n, c->enh);
}

double s64_frame_rate(s64_core *c) {
    switch (c->n->tv) {
    case 0: return 49656530.0 / (3178.0 * 313.0);
    case 2: return 48628316.0 / (3091.0 * 263.0);
    default: return 48681812.0 / (3094.0 * 263.0);
    }
}

const uint32_t *s64_screen(s64_core *c, int *w, int *h) {
    if (w) *w = c->n->out_w;
    if (h) *h = c->n->out_h;
    return c->n->out;
}

size_t s64_audio(s64_core *c, int16_t *out, size_t max_frames) {
    n64 *n = c->n;
    size_t take = n->audio_n < max_frames ? n->audio_n : max_frames;
    memcpy(out, n->audio, take * 4);
    memmove(n->audio, n->audio + 2 * take, (n->audio_n - take) * 4);
    n->audio_n -= (u32)take;
    return take;
}

size_t s64_stretch(int16_t *past, const int16_t *in, size_t n, int16_t *out, int longer) {
    return stretch(past, in, n, out, longer);
}

const char *s64_halt_reason(s64_core *c) { return c->n->halt[0] ? c->n->halt : NULL; }

/* ── states: a header, then the console's bytes ── */

struct state_head { u32 magic, version, size, crc1, crc2; };

static size_t state_bytes(void) { return offsetof(n64, state_end); }

size_t s64_state_get(s64_core *c, uint8_t *out, size_t cap) {
    size_t total = sizeof(struct state_head) + state_bytes();
    if (!out || cap < total) return total;
    struct state_head h = { STATE_MAGIC, STATE_VERSION, (u32)state_bytes(),
                            be32(c->rom + 0x10), be32(c->rom + 0x14) };
    memcpy(out, &h, sizeof h);
    memcpy(out + sizeof h, c->n, state_bytes());
    _Static_assert(offsetof(n64, rdram) == 0, "a state starts with rdram");
    if (c->enh) oot_enh_state_saving(c->enh, out + sizeof h);
    return total;
}

int s64_state_load(s64_core *c, const void *data, size_t size) {
    struct state_head h;
    if (!data || size != sizeof h + state_bytes()) return -1;
    memcpy(&h, data, sizeof h);
    if (h.magic != STATE_MAGIC || h.version != STATE_VERSION || h.size != state_bytes() ||
        h.crc1 != be32(c->rom + 0x10) || h.crc2 != be32(c->rom + 0x14))
        return -1;
    memcpy(c->n, (const u8 *)data + sizeof h, state_bytes());
    c->n->halt[0] = 0;
    memset(&c->n->gfx, 0, sizeof c->n->gfx);
    c->n->rec.hrem = 0;
    rec_dirty_all(c->n);
    if (c->gl) hle_gl_invalidate(c->gl);
    c->n->audio_n = 0;
    memset(c->n->motor, 0, sizeof c->n->motor);
    c->n->save_dirty = 1;
    oot_enh_state_loaded(c->enh);
    vi_frame(c->n);
    return 0;
}

void s64_reset(s64_core *c) {
    n64_power(c->n);
}

/* ── the translation (rec.c) and testing ── */

int s64_rec_load(s64_core *c, const char *path, char *err, int errlen) {
    char msg[200] = "";
    if (rec_load(c->n, path, msg, (int)sizeof msg) < 0) { fail(err, errlen, msg); return -1; }
    return 0;
}

void s64_rec_mode(s64_core *c, int mode) { rec_set_mode(c->n, mode); }

void s64_rec_stats(s64_core *c, uint64_t *native_insns, uint64_t *interp_insns, uint64_t *hook_calls) {
    rec_stats(c->n, native_insns, interp_insns, hook_calls);
}

int s64_rec_hooks(s64_core *c, int on) {
    if (!on) { rec_hooks_enable(c->n, 0); return 0; }
    return rec_hooks_install_builtin(c->n);
}

int s64_widescreen(s64_core *c, int on) {
    int r = rec_widescreen(c->n, on);
    c->ws = r;
    if (c->n->hle) hle_set_widescreen(c->n->hle, r);
    return r;
}

void *s64_debug_n64(s64_core *c) { return c->n; }

/* ── high-level graphics (core/n64/hle.h), off unless a host enables it ── */

int s64_hle_enable(s64_core *c, void *(*get_proc)(const char *), int scale, char *err, int errlen) {
    if (!c->n->hle) c->n->hle = hle_create();
    if (!c->n->hle) { fail(err, errlen, "Out of memory."); return -1; }
    if (!c->gl) {
        char msg[512] = "";
        c->gl = hle_gl_create(get_proc, msg, (int)sizeof msg);
        if (!c->gl) { fail(err, errlen, msg); return -1; }
    }
    hle_gl_set_scale(c->gl, scale);
    hle_set_backend(c->n->hle, c->gl);
    hle_set_widescreen(c->n->hle, c->ws);
    hle_set_interp(c->n->hle, c->interp);
    hle_gl_set_interp(c->gl, c->interp);
    c->n->hle_on = 1;
    return 0;
}

void s64_hle_disable(s64_core *c) {
    c->n->hle_on = 0;
    if (c->gl) {                              /* needs the context current: it frees GL objects */
        if (c->n->hle) hle_set_backend(c->n->hle, NULL);
        hle_gl_destroy(c->gl);
        c->gl = NULL;
    }
}

int s64_hle_active(s64_core *c) { return c->n->hle_on && c->n->hle != NULL; }

int s64_hle_read_image(s64_core *c, uint32_t addr, uint32_t *rgba, int w, int h) {
    return c->gl ? hle_gl_read_image(c->gl, addr, rgba, w, h) : 0;
}

int s64_hle_set_scale(s64_core *c, int scale) {
    if (!c->gl) return -1;
    hle_gl_set_scale(c->gl, scale);
    return hle_gl_scale(c->gl);
}

int s64_hle_set_msaa(s64_core *c, int samples) {
    if (!c->gl) return -1;
    hle_gl_set_msaa(c->gl, samples);
    return hle_gl_msaa(c->gl);
}

int s64_hle_read_scan(s64_core *c, uint32_t *rgba, size_t cap, int *w, int *h) {
    if (!c->gl || !c->n->hle_on) return 0;
    return hle_gl_read_scan(c->gl, c->n, rgba, cap, w, h);
}

int s64_hle_scanout(s64_core *c, uint32_t *tex, int *tw, int *th, int *w, int *h) {
    u32 t = 0;
    if (!c->gl || !c->n->hle_on) return -1;
    int r = hle_gl_scanout(c->gl, c->n, &t, tw, th, w, h);
    *tex = t;
    return r;
}

int s64_hle_present(s64_core *c, int ww, int wh, float x, float y, float w, float h, int linear, const float *bg) {
    if (!c->gl || !c->n->hle_on) return -1;
    return hle_gl_present(c->gl, c->n, ww, wh, x, y, w, h, linear, bg);
}

void s64_hle_overlay(s64_core *c, const uint32_t *bgra, int w, int h) {
    if (c->gl) hle_gl_overlay(c->gl, bgra, w, h);
}

void s64_hle_stats(s64_core *c, uint64_t *out, int n) {
    const hle_stats *s = c->n->hle ? hle_get_stats(c->n->hle) : NULL;
    uint64_t v[13] = { 0 };
    if (s) { v[0] = s->tasks; v[1] = s->tris; v[2] = s->draws; v[3] = s->tex_decoded; v[4] = s->tex_hits;
             v[5] = s->rects; v[6] = s->cmds; v[7] = s->unknown_cmds;
             v[8] = s->i_loads; v[9] = s->i_matched; v[10] = s->i_cuts; }
    if (c->gl) hle_gl_interp_stats(c->gl, &v[11], &v[12]);
    for (int i = 0; i < n && i < 13; i++) out[i] = v[i];
}

int s64_hle_set_interpolation(s64_core *c, int on) {
    c->interp = on ? 1 : 0;
    if (c->n->hle) hle_set_interp(c->n->hle, c->interp);
    if (c->gl) hle_gl_set_interp(c->gl, c->interp);
    return c->interp;
}

int s64_hle_read_interp(s64_core *c, uint32_t addr, int step, uint32_t *rgba, size_t cap, int *w, int *h) {
    if (!c->gl || !c->n->hle_on) return 0;
    return hle_gl_read_interp(c->gl, c->n, addr, step, rgba, cap, w, h);
}

/* ── game enhancements (core/n64/oot_enh.h) ── */

int s64_set_enhancement(s64_core *c, int id, int value) {
    if (!c->enh) c->enh = oot_enh_new();
    if (!c->enh) return 0;
    return oot_enh_set(c->n, c->enh, id, value);
}

int s64_get_enhancement(s64_core *c, int id) { return c->enh ? oot_enh_get(c->enh, id) : 0; }

unsigned s64_set_mm_rom(s64_core *c, const uint8_t *rom, size_t len) {
    if (!c->enh) c->enh = oot_enh_new();
    if (!c->enh) return 0;
    oot_enh_mm_rom(c->enh, rom, len);
    return oot_enh_mm_masks(c->enh);
}
unsigned s64_mask_draws(s64_core *c) { return c->enh ? oot_enh_mask_draws(c->enh) : 0; }

void s64_set_aux_stick(s64_core *c, int x, int y) {
    if (!c->enh) c->enh = oot_enh_new();
    if (c->enh) oot_enh_set_aux_stick(c->enh, x, y);
}

unsigned s64_cam_steered(s64_core *c) { return c->enh ? oot_enh_cam_steered(c->enh) : 0; }
unsigned s64_navi_muted(s64_core *c) { return c->enh ? oot_enh_navi_muted(c->enh) : 0; }
unsigned s64_navi_unforced(s64_core *c) { return c->enh ? oot_enh_navi_unforced(c->enh) : 0; }
unsigned s64_chest_flips(s64_core *c) { return c->enh ? oot_enh_chest_flips(c->enh) : 0; }
unsigned s64_dpad_frames(s64_core *c) { return c->enh ? oot_enh_dpad_frames(c->enh) : 0; }
unsigned s64_aim_frames(s64_core *c) { return c->enh ? oot_enh_aim_frames(c->enh) : 0; }
unsigned s64_song_skips(s64_core *c) { return c->enh ? oot_enh_song_skips(c->enh) : 0; }
unsigned s64_xf_skips(s64_core *c) { return c->enh ? oot_enh_xf_skips(c->enh) : 0; }
unsigned s64_sot_skips(s64_core *c) { return c->enh ? oot_enh_sot_skips(c->enh) : 0; }
unsigned s64_warp_skips(s64_core *c) { return c->enh ? oot_enh_warp_skips(c->enh) : 0; }
unsigned s64_dt_skips(s64_core *c) { return c->enh ? oot_enh_dt_skips(c->enh) : 0; }
unsigned s64_sc_skips(s64_core *c) { return c->enh ? oot_enh_sc_skips(c->enh) : 0; }
unsigned s64_intro_skips(s64_core *c) { return c->enh ? oot_enh_intro_skips(c->enh) : 0; }
int s64_rushing(s64_core *c) { return c->enh && oot_enh_rushing(c->enh); }
void s64_set_draw_skip(s64_core *c, int on) { c->n->draw_skip = on != 0; }
unsigned s64_cs_skips(s64_core *c) { return c->enh ? oot_enh_cs_skips(c->enh) : 0; }
unsigned s64_autosaves(s64_core *c) { return c->enh ? oot_enh_autosaves(c->enh) : 0; }
unsigned s64_cheat_refills(s64_core *c) { return c->enh ? oot_enh_cheat_refills(c->enh) : 0; }
int s64_menu_up(s64_core *c) { return c->enh ? oot_enh_menu_up(c->enh) : 0; }
unsigned s64_equip_swaps(s64_core *c) { return c->enh ? oot_enh_equip_swaps(c->enh) : 0; }
unsigned s64_mask_blasts(s64_core *c) { return c->enh ? oot_enh_blasts(c->enh) : 0; }
unsigned s64_mask_blast_bomb(s64_core *c) { return c->enh ? oot_enh_blast_bomb(c->enh) : 0; }
unsigned s64_mask_bunny_boosts(s64_core *c) { return c->enh ? oot_enh_bunny_boosts(c->enh) : 0; }
unsigned s64_equip_game(s64_core *c) { return c->enh ? oot_enh_equip_game(c->enh) : 0; }
int s64_dpad_equip(s64_core *c) { return c->enh ? oot_enh_dpad_equip(c->enh) : 0; }
unsigned s64_item_uses(s64_core *c) { return c->enh ? oot_enh_item_uses(c->enh) : 0; }
unsigned s64_lod_forced(s64_core *c) { return c->enh ? oot_enh_lod_forced(c->enh) : 0; }
unsigned s64_far_drawn(s64_core *c) { return c->enh ? oot_enh_far_drawn(c->enh) : 0; }
unsigned s64_push_steps(s64_core *c) { return c->enh ? oot_enh_push_steps(c->enh) : 0; }
unsigned s64_vol_writes(s64_core *c) { return c->enh ? oot_enh_vol_writes(c->enh) : 0; }
unsigned s64_seq_player(s64_core *c, int idx) { return c->enh ? oot_enh_seq_player(c->enh, idx) : 0; }

/* ── shared seeds ── */

/* Ocarina of Time's and Majora's Mask's save in memory: the file being played (0xFF: none), the
 * game mode (0: in play) and a word that's there once there's a save */
static const struct { char code[5]; uint32_t file, mode, magic; char word[7]; } SAVES[] = {
    { "CZLE", 0x8011A5D0u + 0x1354, 0x8011A5D0u + 0x135C, 0x8011A5D0u + 0x1C, "ZELDAZ" },
    { "NZSE", 0x801EF670u + 0x3CA0, 0x801EF670u + 0x3CA8, 0x801EF670u + 0x24, "ZELDA3" },
};

int s64_in_play(s64_core *c) {
    const n64 *n = c->n;
    if (!n->rom || n->rom_size < 0x40 || n->rom[0x3F]) return 0;
    for (size_t i = 0; i < sizeof SAVES / sizeof *SAVES; i++) {
        const uint8_t *file = n->rdram + (SAVES[i].file & 0x7FFFFF), *mode = n->rdram + (SAVES[i].mode & 0x7FFFFF);
        if (!memcmp(n->rom + 0x3B, SAVES[i].code, 4))
            return !file[0] && !file[1] && !file[2] && file[3] < 8 && !memcmp(mode, "\0\0\0", 4) &&
                   !memcmp(n->rdram + (SAVES[i].magic & 0x7FFFFF), SAVES[i].word, 6);
    }
    return 0;
}
uint8_t *s64_ram(s64_core *c) { return c->n->rdram; }

static int host_hook(n64 *n, void *ctx) {
    const struct host_hook *h = ctx;
    if (!h->fn(h->id)) return 0;
    rec_return(n);
    return 1;
}

int s64_hook(s64_core *c, uint32_t addr, const uint32_t *words, int nwords, int ovl, s64_hook_fn fn, int id) {
    if (!fn || c->nhooks >= (int)(sizeof c->hooks / sizeof *c->hooks)) return -1;
    struct host_hook *h = &c->hooks[c->nhooks];
    h->fn = fn; h->id = id;
    if ((ovl ? rec_hook_add_ovl : rec_hook_add)(c->n, addr, words, nwords, host_hook, h, "host")) return -1;
    rec_hook_first(c->n);
    c->nhooks++;
    c->n->rec.hooks_on = 1;
    return 0;
}

uint32_t s64_reg(s64_core *c, int i) { return (uint32_t)c->n->cpu.gpr[i & 31]; }
void s64_reg_set(s64_core *c, int i, uint32_t v) { if (i & 31) c->n->cpu.gpr[i & 31] = (u64)(s64)(s32)v; }
