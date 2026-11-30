/* GBA core: lifetime, scheduler, IRQs, frame loop, saves, save states and the public API. */
#define GBA_INTERNAL
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "gba.h"

#define NEVER UINT64_MAX
#define STATE_MAGIC 0x41425347u   /* "GSBA" */
#define STATE_VERSION 1u

void gba_schedule(G *g, int ev, u64 when) {
    g->s.ev[ev] = when;
    if (when < g->s.next_event) g->s.next_event = when;
}

static void recompute_next(G *g) {
    u64 m = NEVER;
    for (int i = 0; i < EV_COUNT; i++) if (g->s.ev[i] < m) m = g->s.ev[i];
    g->s.next_event = m;
}

void gba_events(G *g) {
    for (;;) {
        int best = -1;
        u64 m = NEVER;
        for (int i = 0; i < EV_COUNT; i++) if (g->s.ev[i] < m) { m = g->s.ev[i]; best = i; }
        if (best < 0 || m > g->s.now) break;
        g->s.ev[best] = NEVER;
        switch (best) {
        case EV_PPU: ppu_event(g, m); break;
        case EV_TIMER0: case EV_TIMER1: case EV_TIMER2: case EV_TIMER3: timer_event(g, best - EV_TIMER0, m); break;
        case EV_APU: apu_event(g, m); break;
        case EV_SIO: sio_event(g, m); break;
        default: break;
        }
    }
    recompute_next(g);
}

void gba_update_irq(G *g) {
    g->s.irq_line = (IO(0x208) & 1) && (IO(0x200) & IO(0x202) & 0x3FFF);
}

void gba_irq(G *g, u16 bits) {
    IO(0x202) |= bits;
    gba_update_irq(g);
}

void gba_run_until(G *g, u64 target) {
    cpu_run(g, target);
}

/* ───────────── lifetime ───────────── */

int gba_detect(const uint8_t *rom, size_t len) {
    if (!rom || len < 0xC0 || rom[0xB2] != 0x96) return 0;
    u8 chk = 0;
    for (int i = 0xA0; i <= 0xBC; i++) chk = (u8)(chk - rom[i]);
    chk = (u8)(chk - 0x19);
    if (chk == rom[0xBD]) return SC_GBA;
    /* Some homebrew skips the checksum: accept the start of the Nintendo logo instead. */
    if (rom[4] == 0x24 && rom[5] == 0xFF && rom[6] == 0xAE && rom[7] == 0x51) return SC_GBA;
    return 0;
}

/* sin(2*pi*i/256) in Q14 without libm: Taylor series on [-pi, pi]. */
static void build_sine(G *g) {
    const double pi = 3.14159265358979323846;
    for (int i = 0; i < 256; i++) {
        double x = 2.0 * pi * i / 256.0;
        if (x > pi) x -= 2.0 * pi;
        double term = x, sum = x;
        for (int k = 1; k < 12; k++) {
            term *= -x * x / ((2.0 * k) * (2.0 * k + 1));
            sum += term;
        }
        double v = sum * 16384.0;
        g->sine[i] = (s16)(v < 0 ? v - 0.5 : v + 0.5);
    }
}

gba_core *gba_create(const uint8_t *rom, size_t rom_len, const uint8_t *bios, size_t bios_len,
                     int force_dmg) {
    (void)force_dmg;
    if (!gba_detect(rom, rom_len) || rom_len > 0x2000000) return NULL;
    G *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->rom = malloc(rom_len + 4);
    if (!g->rom) { free(g); return NULL; }
    memcpy(g->rom, rom, rom_len);
    memset(g->rom + rom_len, 0, 4);
    g->rom_size = (u32)rom_len;
    if (bios && bios_len == 0x4000) {
        memcpy(g->bios, bios, 0x4000);
        g->real_bios = 1;
    } else {
        hle_install(g);
    }
    memcpy(g->title, rom + 0xA0, 12);
    g->title[12] = 0;
    for (int i = 11; i >= 0 && (g->title[i] == ' ' || g->title[i] == 0); i--) g->title[i] = 0;
    memcpy(g->code, rom + 0xAC, 4);
    g->code[4] = 0;
    cpu_init_tables(g);
    build_sine(g);
    memset(g->s.save, 0xFF, sizeof g->s.save);
    cart_init(g);
    gba_reset(g);
    return g;
}

void gba_destroy(gba_core *g) {
    if (!g) return;
    gba_unlink(g);
    free(g->rom);
    free(g);
}

int gba_system(const gba_core *g) { (void)g; return SC_GBA; }
const char *gba_title(const gba_core *g) { return g->title; }

void gba_reset(gba_core *g) {
    gba_state *s = &g->s;
    /* the cartridge (save memory, detected type, RTC) survives a reset */
    gba_cart cart = s->cart;
    s64 rtc_off = s->rtc_offset;
    memset(s, 0, offsetof(gba_state, save));
    s->cart = cart;
    s->cart.flash_state = s->cart.flash_id = s->cart.flash_erase = s->cart.flash_write = 0;
    s->cart.flash_bank_next = s->cart.flash_bank = 0;
    s->cart.ee_state = s->cart.ee_count = 0;
    s->rtc_offset = rtc_off;
    for (int i = 0; i < EV_COUNT; i++) s->ev[i] = NEVER;
    s->next_event = NEVER;
    s->keys = 0x3FF;
    bus_update_waitstates(g);
    ppu_reset(g);
    apu_reset(g);
    cpu_reset(g, !g->real_bios);
    if (!g->real_bios) {
        IO(0x000) = 0x80;
        IO(0x088) = 0x200;
        IO(0x300) = 1;
        IO(0x020) = IO(0x026) = 0x100;
        IO(0x030) = IO(0x036) = 0x100;
        s->bios_last = 0xE129F000;
    }
    s->cart.dirty = 0;
    memset(g->out_fb, 0, sizeof g->out_fb);
    g->audio_r = g->audio_w = 0;
}

void gba_set_keys(gba_core *g, uint32_t pressed) {
    u16 nk = (u16)(~pressed & 0x3FF);
    /* opposite directions cannot both be held on the real pad */
    if (!(nk & 0x10) && !(nk & 0x20)) nk |= 0x20;
    if (!(nk & 0x40) && !(nk & 0x80)) nk |= 0x80;
    if (nk != g->s.keys) {
        g->s.keys = nk;
        gba_check_keypad(g);
        if (g->s.halted == 2 && (~nk & 0x3FF)) g->s.halted = 0;
    }
}

void gba_run_frame(gba_core *g) {
    gba_run_until(g, g->s.now + CYCLES_PER_FRAME);
}

const uint32_t *gba_framebuffer(const gba_core *g, int *w, int *h) {
    if (w) *w = GBA_W;
    if (h) *h = GBA_H;
    return g->out_fb;
}

size_t gba_audio(gba_core *g, int16_t *out, size_t max_frames) {
    size_t n = 0;
    while (n < max_frames && g->audio_r != g->audio_w) {
        u32 i = g->audio_r & 8191;
        out[n * 2] = g->audio[i * 2];
        out[n * 2 + 1] = g->audio[i * 2 + 1];
        g->audio_r++;
        n++;
    }
    return n;
}

/* ───────────── battery saves ───────────── */

#define RTC_TAIL 16

size_t gba_save_size(const gba_core *g) {
    size_t n = cart_save_bytes(g);
    if (g->s.cart.has_rtc) n += RTC_TAIL;
    return n;
}

size_t gba_save_get(const gba_core *g, uint8_t *out, size_t max) {
    size_t n = cart_save_bytes(g);
    size_t total = gba_save_size(g);
    if (max < total) return 0;
    memcpy(out, g->s.save, n);
    if (g->s.cart.has_rtc) {
        u8 *t = out + n;
        memset(t, 0, RTC_TAIL);
        memcpy(t, "RTC1", 4);
        t[4] = g->s.cart.rtc.control;
        s64 off = g->s.rtc_offset;
        for (int i = 0; i < 8; i++) t[8 + i] = (u8)((u64)off >> (8 * i));
    }
    return total;
}

int gba_save_put(gba_core *g, const uint8_t *data, size_t len) {
    gba_cart *c = &g->s.cart;
    if (c->has_rtc && len >= RTC_TAIL && memcmp(data + len - RTC_TAIL, "RTC1", 4) == 0) {
        const u8 *t = data + len - RTC_TAIL;
        c->rtc.control = t[4];
        len -= RTC_TAIL;
    }
    if (len == 0 || len > sizeof g->s.save) return -1;
    if (c->type == SAVE_NONE || c->type == SAVE_SRAM) {
        if (len == 0x10000) c->type = SAVE_FLASH64;
        else if (len == 0x20000) c->type = SAVE_FLASH128;
        else if (len == 0x200 || len == 0x2000) c->type = SAVE_EEPROM;
        else c->type = SAVE_SRAM;
    }
    if (c->type == SAVE_EEPROM) c->eeprom_bits = len > 0x200 ? 14 : 6;
    if (c->type == SAVE_FLASH64 && len == 0x20000) c->type = SAVE_FLASH128;
    memset(g->s.save, 0xFF, sizeof g->s.save);
    memcpy(g->s.save, data, len);
    c->dirty = 0;
    return 0;
}

int gba_save_dirty(gba_core *g) {
    int d = g->s.cart.dirty;
    g->s.cart.dirty = 0;
    return d;
}

/* ───────────── save states ───────────── */

#define STATE_HDR 16

size_t gba_state_size(const gba_core *g) { (void)g; return STATE_HDR + sizeof(gba_state); }

size_t gba_state_save(const gba_core *g, uint8_t *out, size_t max) {
    size_t n = gba_state_size(g);
    if (max < n) return 0;
    wr32(out, STATE_MAGIC);
    wr32(out + 4, STATE_VERSION);
    wr32(out + 8, (u32)sizeof(gba_state));
    u32 h = 2166136261u;
    for (int i = 0; i < 0xC0; i++) h = (h ^ g->rom[i]) * 16777619u;
    wr32(out + 12, h);
    memcpy(out + STATE_HDR, &g->s, sizeof(gba_state));
    return n;
}

int gba_state_load(gba_core *g, const uint8_t *data, size_t len) {
    if (len != gba_state_size(g)) return -1;
    if (rd32(data) != STATE_MAGIC || rd32(data + 4) != STATE_VERSION || rd32(data + 8) != sizeof(gba_state))
        return -1;
    u32 h = 2166136261u;
    for (int i = 0; i < 0xC0; i++) h = (h ^ g->rom[i]) * 16777619u;
    if (rd32(data + 12) != h) return -1;
    memcpy(&g->s, data + STATE_HDR, sizeof(gba_state));
    memcpy(g->out_fb, g->s.fb, sizeof g->out_fb);
    return 0;
}

void gba_set_rtc_offset(gba_core *g, int64_t seconds) { g->s.rtc_offset = seconds; }

/* ───────────── link cable ───────────── */

int gba_link(gba_core **cores, int n) {
    if (n < 1 || n > 4) return -1;
    for (int i = 0; i < n; i++) if (!cores[i]) return -1;
    for (int i = 0; i < n; i++) gba_unlink(cores[i]);
    for (int i = 0; i < n; i++) {
        G *g = cores[i];
        g->link_n = n;
        g->link_index = i;
        for (int k = 0; k < 4; k++) g->peers[k] = k < n ? cores[k] : NULL;
    }
    return 0;
}

void gba_unlink(gba_core *c) {
    if (!c || c->link_n == 0) return;
    G *rest[4];
    int m = 0;
    for (int k = 0; k < c->link_n; k++)
        if (c->peers[k] && c->peers[k] != c) rest[m++] = c->peers[k];
    c->link_n = 0;
    c->link_index = 0;
    for (int k = 0; k < 4; k++) c->peers[k] = NULL;
    for (int i = 0; i < m; i++) {
        G *g = rest[i];
        g->link_index = i;
        g->link_n = m >= 2 ? m : 0;
        for (int k = 0; k < 4; k++) g->peers[k] = (m >= 2 && k < m) ? rest[k] : NULL;
    }
}

void gba_run_frame_linked(gba_core **cores, int n) {
    if (n <= 0) return;
    if (n > 4) n = 4;
    u64 start[4];
    for (int i = 0; i < n; i++) start[i] = cores[i]->s.now;
    u64 done = 0;
    while (done < CYCLES_PER_FRAME) {
        int busy = 0;
        for (int i = 0; i < n; i++) busy |= cores[i]->s.sio_active;
        u64 slice = busy ? 64 : 512;
        done += slice;
        if (done > CYCLES_PER_FRAME) done = CYCLES_PER_FRAME;
        for (int i = 0; i < n; i++) gba_run_until(cores[i], start[i] + done);
    }
}
