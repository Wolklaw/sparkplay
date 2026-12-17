/* The GameCube core's public API (see sparkgc.h) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SGC_INTERNAL
#include "stretch.h"
#include "sparkgc.h"
#include "gc/gc.h"

#define STATE_MAGIC 0x53474353u         /* "SGCS" */
#define STATE_VERSION 5u

struct sgc_core {
    gc *g;
    int verbose;
};

static void fail(char *err, int errlen, const char *msg) {
    if (err && errlen > 0) snprintf(err, (size_t)errlen, "%s", msg);
}

static void log_line(void *user, const char *line) {
    sgc_core *c = user;
    if (c->verbose) fprintf(stderr, "[gc] %s\n", line);
}

sgc_core *sgc_open(const char *path, char *err, int errlen) {
    return sgc_open_changed(path, NULL, 0, err, errlen);
}

sgc_core *sgc_open_changed(const char *path, const sgc_change *changes, int n, char *err, int errlen) {
    sgc_core *c = calloc(1, sizeof *c);
    if (!c) { fail(err, errlen, "Out of memory."); return NULL; }
    c->g = calloc(1, sizeof *c->g);
    if (!c->g) { fail(err, errlen, "Out of memory."); free(c); return NULL; }
    gc *g = c->g;
    g->disc = disc_open(path, err, errlen);
    if (!g->disc) { free(g); free(c); return NULL; }
    for (int i = 0; i < n; i++)
        if (disc_overlay(g->disc, changes[i].offset, changes[i].data, changes[i].len) < 0) {
            fail(err, errlen, "The changes to this disc can't be used.");
            sgc_close(c);
            return NULL;
        }
    u8 h[0x60];
    if (disc_read(g->disc, 0, h, sizeof h) < 0) {
        fail(err, errlen, "Couldn't read the disc header.");
        sgc_close(c);
        return NULL;
    }
    memcpy(g->game_id, h, 6);
    for (int i = 0; i < 6; i++) if (g->game_id[i] < 0x20 || g->game_id[i] > 0x7E) g->game_id[i] = '?';
    memcpy(g->title, h + 0x20, 64);
    g->title[64] = 0;
    c->verbose = getenv("GC_VERBOSE") != NULL;
    g->log = log_line;
    g->log_user = c;
    gc_power(g);
    if (g->halt[0]) {
        fail(err, errlen, g->halt);
        sgc_close(c);
        return NULL;
    }
    return c;
}

void sgc_close(sgc_core *c) {
    if (!c) return;
    if (c->g) { if (c->g->gl) gx_gl_disable(c->g, 1); if (c->g->disc) disc_close(c->g->disc); gx_cache_free(c->g); free(c->g); }
    free(c);
}

const char *sgc_game_id(sgc_core *c) { return c->g->game_id; }
const char *sgc_title(sgc_core *c) { return c->g->title; }
void sgc_set_verbose(sgc_core *c, int on) { c->verbose = on; }

void sgc_set_input(sgc_core *c, int port, uint32_t buttons, int sx, int sy, int cx, int cy,
                   int tl, int tr) {
    if (port < 0 || port > 3) return;
    gc *g = c->g;
    g->buttons[port] = buttons;
    g->stick_x[port] = (s8)(sx < -128 ? -128 : sx > 127 ? 127 : sx);
    g->stick_y[port] = (s8)(sy < -128 ? -128 : sy > 127 ? 127 : sy);
    g->cstick_x[port] = (s8)(cx < -128 ? -128 : cx > 127 ? 127 : cx);
    g->cstick_y[port] = (s8)(cy < -128 ? -128 : cy > 127 ? 127 : cy);
    g->trig_l[port] = (u8)(tl < 0 ? 0 : tl > 255 ? 255 : tl);
    g->trig_r[port] = (u8)(tr < 0 ? 0 : tr > 255 ? 255 : tr);
}
void sgc_set_pads(sgc_core *c, int mask) { c->g->pads = mask & 15; }
void sgc_run_frame(sgc_core *c) { gc_run_frame(c->g); }
int sgc_rumble(sgc_core *c, int port) {                 /* the command the SI repeats to the pad: 0x40, mode, motor */
    if (port < 0 || port > 3) return 0;
    u32 v = c->g->si.reg[port * 3];
    return (v & 0xFF0000u) == 0x400000u && (v & 3) == 1;
}
double sgc_frame_rate(sgc_core *c) { return c->g->vi.pal ? 50.0 : 59.94; }

const uint32_t *sgc_screen(sgc_core *c, int *w, int *h) {
    if (w) *w = c->g->out_w;
    if (h) *h = c->g->out_h;
    return c->g->out;
}

size_t sgc_audio(sgc_core *c, int16_t *out, size_t max_frames) {
    gc *g = c->g;
    size_t n = g->audio_n < max_frames ? g->audio_n : max_frames;
    memcpy(out, g->audio, n * 4);
    if (n < g->audio_n) memmove(g->audio, g->audio + 2 * n, (g->audio_n - n) * 4);
    g->audio_n -= (u32)n;
    return n;
}

size_t sgc_stretch(int16_t *past, const int16_t *in, size_t n, int16_t *out, int longer) {
    return stretch(past, in, n, out, longer);
}

uint64_t sgc_audio_real(sgc_core *c) { return c->g->audio_real; }

/* A freshly formatted card, from the public layout: 8 KB blocks 0 (header), 1-2 (directory and
 * its backup), 3-4 (block allocation table and its backup), then 251 free data blocks. The
 * checksums are the sum of the big-endian 16-bit words and the sum of their complements. */
static void card_sums(const uint8_t *p, size_t bytes, uint8_t *out) {
    uint16_t a = 0, b = 0;
    for (size_t i = 0; i < bytes; i += 2) { uint16_t w = (uint16_t)(p[i] << 8 | p[i + 1]); a = (uint16_t)(a + w); b = (uint16_t)(b + (uint16_t)~w); }
    if (a == 0xFFFF) a = 0;
    if (b == 0xFFFF) b = 0;
    out[0] = (uint8_t)(a >> 8); out[1] = (uint8_t)a; out[2] = (uint8_t)(b >> 8); out[3] = (uint8_t)b;
}
static void card_format(uint8_t *d, int encode) {
    const size_t B = 0x2000;
    memset(d, 0xFF, GC_CARD_SIZE);
    uint8_t *h = d;                                     /* header */
    memset(h, 0, 0x26);
    {   /* the serial: the flash ID mixed with a sequence seeded by the format time, as the console checks it */
        int64_t r = 0x0000123456789ABCll;
        for (int i = 0; i < 8; i++) h[0x0C + i] = (uint8_t)((uint64_t)r >> (56 - 8 * i));
        for (int i = 0; i < 12; i++) {
            r = (int64_t)((uint64_t)r * 1103515245u + 12345u) >> 16;
            h[i] = (uint8_t)(gc_card_flash_id[i] + (uint8_t)r);
            r = ((int64_t)((uint64_t)r * 1103515245u + 12345u) >> 16) & 0x7FFF;
        }
    }
    h[0x24] = 0; h[0x25] = (uint8_t)encode;             /* 0: the Latin font, 1: Japanese */
    h[0x14 + 3] = 0; h[0x22] = 0; h[0x23] = 0x10;       /* size in Mbit */
    card_sums(h, 0x1FC, h + 0x1FC);
    for (int k = 0; k < 2; k++) {                       /* directory and backup */
        uint8_t *dir = d + B * (size_t)(1 + k);
        dir[0x1FFA] = 0; dir[0x1FFB] = (uint8_t)k;      /* update counter */
        card_sums(dir, 0x1FFC, dir + 0x1FFC);
    }
    for (int k = 0; k < 2; k++) {                       /* block allocation table and backup */
        uint8_t *bat = d + B * (size_t)(3 + k);
        memset(bat + 4, 0, B - 4);
        bat[4] = 0; bat[5] = (uint8_t)k;                /* update counter */
        bat[6] = 0; bat[7] = 251;                       /* free blocks */
        bat[8] = 0; bat[9] = 4;                         /* last block handed out */
        card_sums(bat + 4, 0x1FFC, bat);
    }
}

void sgc_card_insert(sgc_core *c, const uint8_t *image, size_t size) {
    gc *g = c->g;
    memset(g->card.data, 0xFF, sizeof g->card.data);
    if (image) memcpy(g->card.data, image, size < GC_CARD_SIZE ? size : GC_CARD_SIZE);
    int blank = 1;
    for (int i = 0; i < 0x200; i++) if (g->card.data[i] != 0xFF) { blank = 0; break; }
    if (blank) card_format(g->card.data, g->game_id[3] == 'J');                           /* write the new image out */
    g->card.present = 1;
    g->card.dirty = blank;
    g->dsp.card_unl = 0;                                            /* a new card starts locked */
    g->dsp.card_scr_on = 0; g->dsp.card_pend = 0; g->dsp.card_mails = 0; g->dsp.card_jm = 0; g->dsp.card_t = 0;
}
int sgc_card_dirty(sgc_core *c) { return c->g->card.dirty; }
int sgc_card_take(sgc_core *c, uint8_t *out, size_t cap) {
    gc *g = c->g;
    if (!g->card.dirty || cap < GC_CARD_SIZE) return 0;
    memcpy(out, g->card.data, GC_CARD_SIZE);
    g->card.dirty = 0;
    return 1;
}

static uint32_t rd32be(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* opening.bnr's picture: RGB5A3, 96x32, in 4x4 tiles */
static void banner_pixels(const uint8_t *b, uint32_t *out) {
    for (int ty = 0; ty < 8; ty++)
        for (int tx = 0; tx < 24; tx++)
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++) {
                    const uint8_t *q = b + 0x20 + (((ty * 24 + tx) * 16 + y * 4 + x) * 2);
                    unsigned v = (unsigned)q[0] << 8 | q[1], r, gg, bb;
                    if (v & 0x8000) {
                        r = (v >> 10 & 31) * 255 / 31; gg = (v >> 5 & 31) * 255 / 31; bb = (v & 31) * 255 / 31;
                    } else {                           /* translucent: over black */
                        unsigned a = (v >> 12 & 7) * 255 / 7;
                        r = (v >> 8 & 15) * 17 * a / 255; gg = (v >> 4 & 15) * 17 * a / 255; bb = (v & 15) * 17 * a / 255;
                    }
                    out[(ty * 4 + y) * 96 + tx * 4 + x] = r << 16 | gg << 8 | bb;
                }
}

int sgc_disc_read(const char *path, uint64_t offset, uint8_t *out, uint32_t len, uint64_t *size,
                  char *err, int errlen) {
    gc_disc *d = disc_open(path, err, errlen);
    if (!d) return -1;
    if (size) *size = disc_size(d);
    int r = disc_read(d, offset, out, len);
    if (r) fail(err, errlen, "The disc image couldn't be read there.");
    disc_close(d);
    return r;
}

int sgc_disc_info(const char *path, char *id, char *title, uint32_t *banner, char *err, int errlen) {
    gc_disc *d = disc_open(path, err, errlen);
    if (!d) return -1;
    uint8_t h[0x440];
    if (disc_read(d, 0, h, sizeof h) < 0) { fail(err, errlen, "Couldn't read the disc header."); disc_close(d); return -1; }
    if (id) {
        memcpy(id, h, 6); id[6] = 0;
        for (int i = 0; i < 6; i++) if (id[i] < 0x20 || id[i] > 0x7E) id[i] = '?';
    }
    if (title) { memcpy(title, h + 0x20, 64); title[64] = 0; }
    if (banner) {
        memset(banner, 0, 96 * 32 * sizeof *banner);
        uint32_t fo = rd32be(h + 0x424), fs = rd32be(h + 0x428);
        uint8_t *fst = fs >= 12 && fs <= 0x400000 ? malloc(fs) : NULL;
        if (fst && disc_read(d, fo, fst, fs) == 0) {
            uint32_t n = rd32be(fst + 8), names = n * 12;
            for (uint32_t i = 1; i < n && i * 12 + 12 <= fs; i++) {
                uint32_t e = rd32be(fst + i * 12);
                if (e >> 24) continue;
                uint32_t no = names + (e & 0xFFFFFF);
                if (no < fs && strncmp((const char *)fst + no, "opening.bnr", fs - no) == 0) {
                    uint8_t *b = malloc(0x1820);
                    if (b && rd32be(fst + i * 12 + 8) >= 0x1820 && disc_read(d, rd32be(fst + i * 12 + 4), b, 0x1820) == 0 &&
                        (memcmp(b, "BNR1", 4) == 0 || memcmp(b, "BNR2", 4) == 0))
                        banner_pixels(b, banner);
                    free(b);
                    break;
                }
            }
        }
        free(fst);
    }
    disc_close(d);
    return 0;
}

const char *sgc_halt_reason(sgc_core *c) { return c->g->halt[0] ? c->g->halt : NULL; }

struct state_head { u32 magic, version, size, id; };

static size_t state_bytes(void) { return offsetof(gc, state_end); }
static size_t oldest_state(void) { return offsetof(gc, zl_bus); }

size_t sgc_state_get(sgc_core *c, uint8_t *out, size_t cap) {
    size_t total = sizeof(struct state_head) + state_bytes();
    if (!out) return total;
    if (cap < total) return 0;
    struct state_head h = { STATE_MAGIC, STATE_VERSION, (u32)state_bytes(), be32((u8 *)c->g->game_id) };
    if (c->g->gl) gx_gl_save(c->g);
    memcpy(out, &h, sizeof h);
    memcpy(out + sizeof h, c->g, state_bytes());
    return total;
}

/* The machine's bytes changed all at once: drop everything worked out from the old ones */
static void forget(gc *g) {
    g->as_skip = 1;
    gekko_tlb_flush(g);
    gekko_jit_flush(g);
    gx_cache_reset(g);
    if (g->gl) gx_gl_load(g);
}

int sgc_state_load(sgc_core *c, const void *data, size_t size) {
    struct state_head h;
    if (!data || size < sizeof h) return -1;
    memcpy(&h, data, sizeof h);
    if (h.magic != STATE_MAGIC || h.version != STATE_VERSION || size != sizeof h + h.size ||
        (h.size != state_bytes() && h.size != oldest_state()) || h.id != be32((u8 *)c->g->game_id))
        return -1;
    memcpy(c->g, (const u8 *)data + sizeof h, h.size);
    memset((u8 *)c->g + h.size, 0, state_bytes() - h.size);
    c->g->halt[0] = 0;
    forget(c->g);
    bus_audio_loaded(c->g);
    return 0;
}

void sgc_reset(sgc_core *c) {
    int pads = c->g->pads;
    gc_power(c->g);
    c->g->pads = pads;
    forget(c->g);
}

int sgc_gl_enable(sgc_core *c, void *(*get_proc)(const char *), int scale, char *err, int errlen) {
    return gx_gl_enable(c->g, get_proc, scale, err, errlen);
}
void sgc_gl_disable(sgc_core *c, int context_lost) { if (c->g->gl) gx_gl_disable(c->g, context_lost); }
int sgc_gl_active(sgc_core *c) { return c->g->gl != NULL; }
int sgc_gl_set_scale(sgc_core *c, int scale) { return c->g->gl ? gx_gl_set_scale(c->g, scale) : 0; }
int sgc_gl_set_msaa(sgc_core *c, int samples) { return c->g->gl ? gx_gl_set_msaa(c->g, samples) : 0; }
int sgc_gl_set_aniso(sgc_core *c, int n) { return c->g->gl ? gx_gl_set_aniso(c->g, n) : 0; }
int sgc_gl_set_interp(sgc_core *c, int on) { return c->g->gl ? gx_gl_set_interp(c->g, on) : 0; }
void sgc_set_wide(sgc_core *c, int on) { c->g->wide_want = on != 0; }
void sgc_set_tp(sgc_core *c, int opt, int value) { if (opt >= 0 && opt < TP_OPTS) c->g->tp[opt] = value; }
unsigned sgc_autosaves(sgc_core *c) { return c->g->autosaves; }
int sgc_wide(sgc_core *c) { return c->g->wide; }
int sgc_gl_present(sgc_core *c, int ww, int wh, float x, float y, float w, float h, int linear, const float *bg) {
    return c->g->gl ? gx_gl_present(c->g, ww, wh, x, y, w, h, linear, bg) : 0;
}
void sgc_gl_overlay(sgc_core *c, const uint32_t *argb, int w, int h) { if (c->g->gl) gx_gl_overlay(c->g, argb, w, h); }
int sgc_gl_read_scan(sgc_core *c, uint32_t *rgba, size_t cap, int *w, int *h) {
    return c->g->gl ? gx_gl_read_scan(c->g, rgba, cap, w, h) : 0;
}

int sgc_mem_get(sgc_core *c, uint32_t addr, uint8_t *out, uint32_t len) {
    uint32_t a = addr & 0x3FFFFFFF;
    if (a >= MEM1_SIZE || len > MEM1_SIZE - a) return -1;
    memcpy(out, c->g->mem1 + a, len);
    return 0;
}
int sgc_mem_put(sgc_core *c, uint32_t addr, const uint8_t *data, uint32_t len) {
    uint32_t a = addr & 0x3FFFFFFF;
    if (a >= MEM1_SIZE || len > MEM1_SIZE - a) return -1;
    memcpy(c->g->mem1 + a, data, len);
    gc_dirty(c->g, a, len);
    return 0;
}
int sgc_hook(sgc_core *c, uint32_t addr, sgc_hook_fn fn, void *user) { return fn ? gekko_hook(c->g, addr, fn, user) : -1; }
uint32_t sgc_reg(sgc_core *c, int i) {
    gekko *k = &c->g->cpu;
    return i >= 0 && i < 32 ? k->gpr[i] : i == SGC_LR ? k->lr : i == SGC_PC ? k->pc : 0;
}
void sgc_reg_set(sgc_core *c, int i, uint32_t v) {
    gekko *k = &c->g->cpu;
    if (i >= 0 && i < 32) k->gpr[i] = v;
    else if (i == SGC_LR) k->lr = v;
}
uint32_t sgc_call(sgc_core *c, uint32_t addr, const uint32_t *args, int n) { return gekko_call(c->g, addr, args, n); }

struct gc *sgc_machine(sgc_core *c) { return c->g; }
