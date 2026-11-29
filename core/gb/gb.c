/* Bus, timer, serial (link cable), OAM DMA, joypad, and the public gb_ API. */
#include <stdlib.h>
#include <string.h>

#include "gb_int.h"

#define S (g->s)

static const uint8_t LOGO[48] = {
    0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B, 0x03, 0x73, 0x00, 0x83,
    0x00, 0x0C, 0x00, 0x0D, 0x00, 0x08, 0x11, 0x1F, 0x88, 0x89, 0x00, 0x0E,
    0xDC, 0xCC, 0x6E, 0xE6, 0xDD, 0xDD, 0xD9, 0x99, 0xBB, 0xBB, 0x67, 0x63,
    0x6E, 0x0E, 0xEC, 0xCC, 0xDD, 0xDC, 0x99, 0x9F, 0xBB, 0xB9, 0x33, 0x3E,
};

/* ─── Timer ────────────────────────────────────────────────────────── */

static const uint16_t TAC_BIT[4] = { 1 << 9, 1 << 3, 1 << 5, 1 << 7 };

static int timer_signal(gb_core *g, uint16_t div, uint8_t tac)
{
    (void)g;
    return (tac & 4) && (div & TAC_BIT[tac & 3]);
}

static void tima_inc(gb_core *g)
{
    if (++S.io[0x05] == 0) S.tima_pending = 1;   /* reads 0 for one M-cycle, then reloads */
}

static uint16_t apu_div_bit(gb_core *g) { return S.double_speed ? (1 << 13) : (1 << 12); }

static void div_changed(gb_core *g, uint16_t old, uint16_t now)
{
    if (timer_signal(g, old, S.io[0x07]) && !timer_signal(g, now, S.io[0x07])) tima_inc(g);
    uint16_t b = apu_div_bit(g);
    if ((old & b) && !(now & b)) gb_apu_frame_seq(g);
}

/* ─── Serial / link cable ──────────────────────────────────────────── */

static void serial_start(gb_core *g)
{
    S.serial_active = 1;
    S.serial_count = 0;
    if (g->serial_hook) g->serial_hook(g->serial_ud, S.io[0x01]);
    /* 8 bits at 8192 Hz, or 262144 Hz with the CGB fast clock; counted in CPU cycles, so
     * double speed halves the real time on its own. */
    S.serial_len = (S.cgb && (S.io[0x02] & 2)) ? 8 * 16 : 8 * 512;
}

static void serial_finish(gb_core *g)
{
    gb_core *p = g->peer;
    uint8_t mine = S.io[0x01];
    if (p) {
        S.io[0x01] = p->s.io[0x01];
        p->s.io[0x01] = mine;
        if ((p->s.io[0x02] & 0x81) == 0x80) {
            p->s.io[0x02] &= 0x7F;
            p->s.io[0x0F] |= INT_SERIAL;
        }
    } else {
        S.io[0x01] = 0xFF;
    }
    S.io[0x02] &= 0x7F;
    S.io[0x0F] |= INT_SERIAL;
    S.serial_active = 0;
}

/* ─── One M-cycle ──────────────────────────────────────────────────── */

void gb_tick(gb_core *g)
{
    /* timer */
    S.tima_reloaded = 0;
    if (S.tima_pending) {
        S.tima_pending = 0;
        S.io[0x05] = S.io[0x06];
        S.io[0x0F] |= INT_TIMER;
        S.tima_reloaded = 1;
    }
    uint16_t old = S.div;
    S.div += 4;
    div_changed(g, old, S.div);

    /* serial (internal clock only; an external clock is driven by the peer) */
    if (S.serial_active) {
        S.serial_count += 4;
        if (S.serial_count >= S.serial_len) serial_finish(g);
    }

    /* OAM DMA: a set-up cycle, then one byte per M-cycle; OAM stays blocked during the
     * set-up only when a running transfer is restarted */
    if (S.dma_active) {
        if (S.dma_index >= 0xA0) {
            S.dma_active = 0;
            S.dma_block = 0;
        } else if (S.dma_delay) {
            S.dma_delay--;
        } else {
            uint16_t src = S.dma_src + S.dma_index;
            if (src >= 0xE000) src -= 0x2000;     /* sources above DFFF read echo RAM */
            S.dma_block = 0;                      /* let the bus read real memory */
            uint8_t v = gb_bus_read(g, src);
            S.oam[S.dma_index++] = v;
            S.dma_block = 1;
        }
    }

    int dots = S.double_speed ? 2 : 4;
    gb_ppu_step(g, dots);
    gb_apu_step(g, dots);
    S.dots += dots;
}

/* ─── Bus ──────────────────────────────────────────────────────────── */

static uint8_t joypad_read(gb_core *g)
{
    uint8_t sel = S.io[0x00] & 0x30, low = 0x0F;
    if (!(sel & 0x10)) low &= ~((S.keys >> 4) & 0x0F);   /* d-pad: R L U D */
    if (!(sel & 0x20)) low &= ~(S.keys & 0x0F);          /* A B Select Start */
    return 0xC0 | sel | low;
}

static uint8_t io_read(gb_core *g, uint8_t r)
{
    switch (r) {
    case 0x00: return joypad_read(g);
    case 0x01: return S.io[0x01];
    case 0x02: return S.io[0x02] | (S.cgb ? 0x7C : 0x7E);
    case 0x04: return S.div >> 8;
    case 0x05: case 0x06: return S.io[r];
    case 0x07: return S.io[0x07] | 0xF8;
    case 0x0F: return S.io[0x0F] | 0xE0;
    case 0x40: return S.io[0x40];
    case 0x41: return S.io[0x41] | 0x80;
    case 0x42: case 0x43: case 0x45: case 0x46: case 0x47: case 0x48: case 0x49: case 0x4A:
    case 0x4B: return S.io[r];
    case 0x44: return S.ly;
    }
    if (r >= 0x10 && r <= 0x3F) return gb_apu_read(g, 0xFF00 | r);
    if (S.cgb) {
        switch (r) {
        case 0x4D: return 0x7E | (S.double_speed ? 0x80 : 0) | (S.io[0x4D] & 1);
        case 0x4F: return 0xFE | S.vram_bank;
        case 0x55: return S.hdma_active ? (S.hdma_left & 0x7F) : 0xFF;
        case 0x68: return S.io[0x68] | 0x40;
        case 0x69: return S.bgpal[S.io[0x68] & 0x3F];
        case 0x6A: return S.io[0x6A] | 0x40;
        case 0x6B: return S.objpal[S.io[0x6A] & 0x3F];
        case 0x6C: return S.io[0x6C] | 0xFE;
        case 0x70: return S.io[0x70] | 0xF8;
        case 0x72: case 0x73: return S.io[r];
        case 0x74: return S.io[r];
        case 0x75: return S.io[0x75] | 0x8F;
        case 0x76: case 0x77: return 0x00;
        }
    }
    return 0xFF;
}

static void io_write(gb_core *g, uint8_t r, uint8_t v)
{
    if (r >= 0x10 && r <= 0x3F) { gb_apu_write(g, 0xFF00 | r, v); return; }
    switch (r) {
    case 0x00: S.io[0x00] = v & 0x30; return;
    case 0x01: S.io[0x01] = v; return;
    case 0x02:
        S.io[0x02] = v & (S.cgb ? 0x83 : 0x81);
        if ((v & 0x81) == 0x81) serial_start(g);
        else S.serial_active = 0;
        return;
    case 0x04: { uint16_t old = S.div; S.div = 0; div_changed(g, old, 0); return; }
    case 0x05:
        if (S.tima_reloaded) return;              /* write lost to the reload */
        S.tima_pending = 0;                       /* a write in the 0 cycle cancels it */
        S.io[0x05] = v;
        return;
    case 0x06:
        S.io[0x06] = v;
        if (S.tima_reloaded) S.io[0x05] = v;
        return;
    case 0x07: {
        uint8_t old = S.io[0x07];
        S.io[0x07] = v & 7;
        if (timer_signal(g, S.div, old) && !timer_signal(g, S.div, S.io[0x07])) tima_inc(g);
        return;
    }
    case 0x0F: S.io[0x0F] = v & 0x1F; return;
    case 0x40: gb_ppu_lcdc_write(g, v); return;
    case 0x41: S.io[0x41] = (S.io[0x41] & 0x07) | (v & 0x78); gb_ppu_update_stat(g); return;
    case 0x44: return;
    case 0x45: S.io[0x45] = v; gb_ppu_update_stat(g); return;
    case 0x46:
        S.io[0x46] = v;
        S.dma_src = v << 8;
        S.dma_index = 0;
        S.dma_delay = 1;
        S.dma_active = 1;
        /* dma_block keeps its value: a restart keeps OAM blocked through the set-up */
        return;
    case 0x42: case 0x43: case 0x47: case 0x48: case 0x49: case 0x4A: case 0x4B:
        S.io[r] = v; return;
    case 0x50: S.io[0x50] = 1; return;
    }
    if (!S.cgb) return;
    switch (r) {
    case 0x4D: S.io[0x4D] = (S.io[0x4D] & ~1) | (v & 1); return;
    case 0x4F: S.vram_bank = v & 1; return;
    case 0x51: S.hdma_src = (S.hdma_src & 0x00FF) | (v << 8); return;
    case 0x52: S.hdma_src = (S.hdma_src & 0xFF00) | (v & 0xF0); return;
    case 0x53: S.hdma_dst = (S.hdma_dst & 0x00FF) | ((v & 0x1F) << 8); return;
    case 0x54: S.hdma_dst = (S.hdma_dst & 0xFF00) | (v & 0xF0); return;
    case 0x55: gb_hdma_write(g, v); return;
    case 0x68: S.io[0x68] = v & 0xBF; return;
    case 0x69:
        S.bgpal[S.io[0x68] & 0x3F] = v;
        if (S.io[0x68] & 0x80) S.io[0x68] = 0x80 | ((S.io[0x68] + 1) & 0x3F);
        return;
    case 0x6A: S.io[0x6A] = v & 0xBF; return;
    case 0x6B:
        S.objpal[S.io[0x6A] & 0x3F] = v;
        if (S.io[0x6A] & 0x80) S.io[0x6A] = 0x80 | ((S.io[0x6A] + 1) & 0x3F);
        return;
    case 0x6C: S.io[0x6C] = v & 1; return;
    case 0x70: S.io[0x70] = v & 7; S.wram_bank = (v & 7) ? (v & 7) : 1; return;
    case 0x72: case 0x73: case 0x74: S.io[r] = v; return;
    case 0x75: S.io[0x75] = v & 0x70; return;
    }
}

uint8_t gb_bus_read(gb_core *g, uint16_t a)
{
    if (a < 0x8000) return gb_mbc_read_rom(g, a);
    if (a < 0xA000) return S.vram[(S.vram_bank << 13) | (a & 0x1FFF)];
    if (a < 0xC000) return gb_mbc_read_ram(g, a);
    if (a < 0xE000) {
        if (a < 0xD000) return S.wram[a & 0x0FFF];
        return S.wram[(S.wram_bank << 12) | (a & 0x0FFF)];
    }
    if (a < 0xFE00) return gb_bus_read(g, a - 0x2000);
    if (a < 0xFEA0) return S.dma_block ? 0xFF : S.oam[a - 0xFE00];
    if (a < 0xFF00) return 0x00;
    if (a < 0xFF80) return io_read(g, a & 0x7F);
    if (a < 0xFFFF) return S.hram[a & 0x7F];
    return S.ie;
}

void gb_bus_write(gb_core *g, uint16_t a, uint8_t v)
{
    if (a < 0x8000) { gb_mbc_write_rom(g, a, v); return; }
    if (a < 0xA000) { S.vram[(S.vram_bank << 13) | (a & 0x1FFF)] = v; return; }
    if (a < 0xC000) { gb_mbc_write_ram(g, a, v); return; }
    if (a < 0xE000) {
        if (a < 0xD000) S.wram[a & 0x0FFF] = v;
        else S.wram[(S.wram_bank << 12) | (a & 0x0FFF)] = v;
        return;
    }
    if (a < 0xFE00) { gb_bus_write(g, a - 0x2000, v); return; }
    if (a < 0xFEA0) { if (!S.dma_block) S.oam[a - 0xFE00] = v; return; }
    if (a < 0xFF00) return;
    if (a < 0xFF80) { io_write(g, a & 0x7F, v); return; }
    if (a < 0xFFFF) { S.hram[a & 0x7F] = v; return; }
    S.ie = v;
}

/* ─── Public API ───────────────────────────────────────────────────── */

static uint8_t header_checksum(const uint8_t *rom)
{
    uint8_t x = 0;
    for (int i = 0x134; i <= 0x14C; i++) x = x - rom[i] - 1;
    return x;
}

int gb_detect(const uint8_t *rom, size_t len)
{
    if (!rom || len < 0x150) return 0;
    int logo = memcmp(rom + 0x104, LOGO, 24) == 0;
    int sum = header_checksum(rom) == rom[0x14D];
    if (!logo && !sum) return 0;
    return (rom[0x143] & 0x80) ? SC_GBC : SC_GB;
}

static void power_on(gb_core *g)
{
    uint8_t cram[GB_CRAM_MAX];
    uint8_t rtc[5];
    int64_t rtc_last = S.rtc_last;
    memcpy(cram, S.cram, sizeof cram);          /* the battery RAM survives a reset */
    memcpy(rtc, S.rtc, sizeof rtc);
    uint8_t keys = S.keys;
    memset(&g->s, 0, sizeof g->s);
    memcpy(S.cram, cram, sizeof cram);
    memcpy(S.rtc, rtc, sizeof rtc);
    S.rtc_last = rtc_last;
    S.keys = keys;

    S.cgb = g->system == SC_GBC;
    S.rom_check = g->rom[0x14E] << 8 | g->rom[0x14F];
    S.wram_bank = 1;
    gb_cpu_reset(g);
    gb_mbc_init(g);

    S.div = S.cgb ? 0x1EA0 : 0xABC8;   /* DMG value from mooneye boot_div */
    S.io[0x00] = 0x00;        /* P1 reads CF: both select lines left low */
    S.io[0x07] = 0x00;
    S.io[0x0F] = 0x01;
    S.io[0x40] = 0x91;
    S.io[0x41] = 0x05;
    S.io[0x47] = 0xFC;
    S.io[0x48] = 0xFF;
    S.io[0x49] = 0xFF;
    S.io[0x50] = 1;
    S.mode = 1;
    S.dot = 400;               /* the boot ROM hands over in the last VBlank line */
    S.ly = 153;
    if (S.cgb) {
        /* the boot ROM leaves every BG colour white; OBJ palettes are unset */
        memset(S.bgpal, 0xFF, sizeof S.bgpal);
        for (int i = 1; i < 64; i += 2) S.bgpal[i] = 0x7F;
        for (int i = 0; i < 64; i++) S.objpal[i] = (uint8_t)(i * 37 + 11);
    }
    gb_apu_reset(g);
    for (int i = 0; i < GB_W * GB_H; i++) g->front[i] = g->back[i] = 0xFFFFFF;
}

gb_core *gb_create(const uint8_t *rom, size_t rom_len, const uint8_t *bios, size_t bios_len,
                   int force_dmg)
{
    (void)bios; (void)bios_len;
    int sys = gb_detect(rom, rom_len);
    if (!sys) return NULL;
    if (sys == SC_GBC && force_dmg && rom[0x143] != 0xC0) sys = SC_GB;

    gb_core *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    size_t size = 0x8000;
    while (size < rom_len) size <<= 1;
    g->rom = calloc(1, size);
    if (!g->rom) { free(g); return NULL; }
    memcpy(g->rom, rom, rom_len);
    /* mirror a short ROM up to the power of two so wrapped bank numbers read real data */
    for (size_t i = rom_len; i < size; i++) g->rom[i] = rom[i % rom_len];
    g->rom_len = size;
    g->rom_mask = (uint32_t)(size / 0x4000) - 1;
    g->system = sys;

    int n = 0;
    for (int i = 0x134; i < 0x144 && rom[i] && n < 16; i++) {
        uint8_t ch = rom[i];
        if (sys == SC_GBC && i >= 0x13F) break;  /* CGB titles are 11 + maker code */
        g->title[n++] = (ch >= 0x20 && ch < 0x7F) ? ch : ' ';
    }
    while (n > 0 && g->title[n - 1] == ' ') n--;
    g->title[n] = 0;

    memset(g->s.cram, 0xFF, sizeof g->s.cram);
    g->s.rtc_last = gb_host_time(g);
    power_on(g);
    return g;
}

void gb_destroy(gb_core *g)
{
    if (!g) return;
    gb_unlink(g);
    free(g->rom);
    free(g);
}

int gb_system(const gb_core *g) { return g->system; }
const char *gb_title(const gb_core *g) { return g->title; }
void gb_reset(gb_core *g) { power_on(g); }

void gb_set_keys(gb_core *g, uint32_t pressed)
{
    uint8_t old = joypad_read(g);
    S.keys = pressed & 0xFF;
    uint8_t now = joypad_read(g);
    if (old & ~now & 0x0F) S.io[0x0F] |= INT_JOYPAD;
}

void gb_run_frame(gb_core *g)
{
    uint64_t start = S.dots;
    S.frame_done = 0;
    while (!S.frame_done && S.dots - start < GB_DOTS_PER_FRAME) gb_cpu_step(g);
    if (!S.frame_done) gb_ppu_blank(g);
}

const uint32_t *gb_framebuffer(const gb_core *g, int *w, int *h)
{
    if (w) *w = GB_W;
    if (h) *h = GB_H;
    return g->front;
}

size_t gb_audio(gb_core *g, int16_t *out, size_t max_frames)
{
    size_t n = g->audio_len < max_frames ? g->audio_len : max_frames;
    memcpy(out, g->audio, n * 4);
    if (n < g->audio_len) memmove(g->audio, g->audio + n * 2, (g->audio_len - n) * 4);
    g->audio_len -= n;
    return n;
}

/* ─── Battery saves ────────────────────────────────────────────────── */

#define RTC_BLOB 48

size_t gb_save_size(const gb_core *g)
{
    if (!g->battery) return 0;
    return g->cram_size + (g->has_rtc ? RTC_BLOB : 0);
}

static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

size_t gb_save_get(const gb_core *g, uint8_t *out, size_t max)
{
    size_t n = gb_save_size(g);
    if (!n || max < n) return 0;
    memcpy(out, g->s.cram, g->cram_size);
    if (g->has_rtc) {
        gb_rtc_update((gb_core *)g);
        uint8_t *p = out + g->cram_size;
        for (int i = 0; i < 5; i++) put32(p + i * 4, g->s.rtc[i]);
        for (int i = 0; i < 5; i++) put32(p + 20 + i * 4, g->s.rtc_latched[i]);
        uint64_t t = (uint64_t)(g->s.rtc_last - g->rtc_offset);
        put32(p + 40, (uint32_t)t);
        put32(p + 44, (uint32_t)(t >> 32));
    }
    return n;
}

int gb_save_put(gb_core *g, const uint8_t *data, size_t len)
{
    if (!g->battery || len < g->cram_size) return -1;
    memcpy(S.cram, data, g->cram_size);
    size_t extra = len - g->cram_size;
    if (g->has_rtc && (extra == 48 || extra == 44)) {
        const uint8_t *p = data + g->cram_size;
        for (int i = 0; i < 5; i++) S.rtc[i] = get32(p + i * 4);
        for (int i = 0; i < 5; i++) S.rtc_latched[i] = get32(p + 20 + i * 4);
        uint64_t t = get32(p + 40);
        if (extra == 48) t |= (uint64_t)get32(p + 44) << 32;
        S.rtc_last = (int64_t)t + g->rtc_offset;  /* the blob holds plain host time */
        gb_rtc_update(g);
    }
    return 0;
}

int gb_save_dirty(gb_core *g)
{
    int d = g->save_dirty;
    g->save_dirty = 0;
    return d;
}

/* ─── Save states ──────────────────────────────────────────────────── */

typedef struct { uint32_t magic, version, size, cgb; } state_hdr;

size_t gb_state_size(const gb_core *g) { (void)g; return sizeof(state_hdr) + sizeof(gb_state); }

size_t gb_state_save(const gb_core *g, uint8_t *out, size_t max)
{
    size_t n = gb_state_size(g);
    if (max < n) return 0;
    state_hdr h = { GB_STATE_MAGIC, GB_STATE_VERSION, (uint32_t)sizeof(gb_state), g->s.cgb };
    memcpy(out, &h, sizeof h);
    memcpy(out + sizeof h, &g->s, sizeof g->s);
    return n;
}

int gb_state_load(gb_core *g, const uint8_t *data, size_t len)
{
    state_hdr h;
    if (len != gb_state_size(g)) return -1;
    memcpy(&h, data, sizeof h);
    if (h.magic != GB_STATE_MAGIC || h.version != GB_STATE_VERSION || h.size != sizeof(gb_state))
        return -1;
    const gb_state *st = (const gb_state *)(data + sizeof h);
    if (st->cgb != g->s.cgb || st->rom_check != g->s.rom_check) return -1;
    uint64_t dots = S.dots;
    memcpy(&g->s, st, sizeof g->s);
    /* keep the real-time clock and the link timeline where they are */
    if (g->peer) g->link_goal += S.dots - dots;
    g->audio_len = 0;
    return 0;
}

void gb_set_rtc_offset(gb_core *g, int64_t seconds)
{
    /* bank the time that passed under the old offset; the change itself then moves the
     * game's clock on the next read (forward, or not at all if it goes back) */
    gb_rtc_update(g);
    g->rtc_offset = seconds;
}

/* ─── Link cable ───────────────────────────────────────────────────── */

int gb_link(gb_core **cores, int n)
{
    if (n < 1 || n > 2) return -1;
    for (int i = 0; i < n; i++) gb_unlink(cores[i]);
    if (n == 2) {
        if (cores[0] == cores[1]) return -1;
        cores[0]->peer = cores[1];
        cores[1]->peer = cores[0];
    }
    for (int i = 0; i < n; i++) cores[i]->link_goal = cores[i]->s.dots;
    return 0;
}

void gb_unlink(gb_core *g)
{
    if (g->peer) {
        g->peer->peer = NULL;
        g->peer = NULL;
    }
}

#define LINK_SLICE 32   /* dots: well under the 128-dot fastest CGB transfer */

void gb_run_frame_linked(gb_core **cores, int n)
{
    if (n == 1) { gb_run_frame(cores[0]); return; }
    if (n != 2) return;
    gb_core *a = cores[0], *b = cores[1];
    uint64_t base_a = a->link_goal, base_b = b->link_goal;
    a->link_goal += GB_DOTS_PER_FRAME;
    b->link_goal += GB_DOTS_PER_FRAME;
    a->s.frame_done = b->s.frame_done = 0;
    for (uint32_t t = LINK_SLICE; ; t += LINK_SLICE) {
        if (t > GB_DOTS_PER_FRAME) t = GB_DOTS_PER_FRAME;
        while (a->s.dots < base_a + t) gb_cpu_step(a);
        while (b->s.dots < base_b + t) gb_cpu_step(b);
        if (t == GB_DOTS_PER_FRAME) break;
    }
    if (!(a->s.io[0x40] & 0x80)) gb_ppu_blank(a);
    if (!(b->s.io[0x40] & 0x80)) gb_ppu_blank(b);
}
