/* APU: the four Game Boy PSG channels plus the two DirectSound FIFOs.
 * Mixed at 32768 Hz (every 512 cycles), resampled to 48 kHz stereo. */
#define GBA_INTERNAL
#include <string.h>
#include "gba.h"

#define TICK 512
#define RESAMPLE_STEP 44739u   /* 32768/48000 in 16.16 */

static const u8 duty_tab[4][8] = {
    {0, 0, 0, 0, 0, 0, 0, 1},
    {1, 0, 0, 0, 0, 0, 0, 1},
    {1, 0, 0, 0, 0, 1, 1, 1},
    {0, 1, 1, 1, 1, 1, 1, 0},
};

void apu_reset(G *g) {
    memset(&g->s.apu, 0, sizeof g->s.apu);
    g->s.apu.ch[3].lfsr = 0x7FFF;
    gba_schedule(g, EV_APU, g->s.now + TICK);
}

static int master_on(G *g) { return (IO(0x84) & 0x80) != 0; }

/* ───────────── channel helpers ───────────── */

static int sweep_calc(gba_psg *c) {
    int d = c->sw_shadow >> c->sw_shift;
    int n = c->sw_dir ? c->sw_shadow - d : c->sw_shadow + d;
    if (n > 2047) c->on = 0;
    return n;
}

static void trigger(G *g, int n) {
    gba_psg *c = &g->s.apu.ch[n];
    c->on = c->dac;
    if (c->len == 0) c->len = n == 2 ? 256 : 64;
    if (n != 2) {
        c->vol = c->env_init;
        c->env_timer = c->env_period ? c->env_period : 8;
    }
    if (n == 0) {
        c->sw_shadow = c->freq;
        c->sw_timer = c->sw_period ? c->sw_period : 8;
        c->sw_en = c->sw_period || c->sw_shift;
        if (c->sw_shift) sweep_calc(c);
    }
    if (n == 2) c->pos = 0;
    if (n == 3) c->lfsr = 0x7FFF;
    if (n < 2) c->timer = (2048 - c->freq) * 16;
    else if (n == 2) c->timer = (2048 - c->freq) * 8;
    else c->timer = ((c->div_r ? c->div_r * 16 : 8) << c->shift_s) * 4;
}

static void load_env(gba_psg *c, u16 v) {
    c->env_period = (v >> 8) & 7;
    c->env_dir = (v >> 11) & 1;
    c->env_init = v >> 12;
    c->dac = (v & 0xF800) != 0;
    if (!c->dac) c->on = 0;
}

static void frame_seq(G *g) {
    gba_apu *a = &g->s.apu;
    int step = a->seq_step;
    a->seq_step = (step + 1) & 7;
    if (!(step & 1)) {
        for (int n = 0; n < 4; n++) {
            gba_psg *c = &a->ch[n];
            if (c->len_en && c->len > 0 && --c->len == 0) c->on = 0;
        }
    }
    if (step == 2 || step == 6) {
        gba_psg *c = &a->ch[0];
        if (--c->sw_timer <= 0) {
            c->sw_timer = c->sw_period ? c->sw_period : 8;
            if (c->sw_en && c->sw_period) {
                int nf = sweep_calc(c);
                if (nf <= 2047 && c->sw_shift) {
                    c->sw_shadow = c->freq = nf;
                    sweep_calc(c);
                }
            }
        }
    }
    if (step == 7) {
        for (int n = 0; n < 4; n++) {
            if (n == 2) continue;
            gba_psg *c = &a->ch[n];
            if (!c->env_period) continue;
            if (--c->env_timer <= 0) {
                c->env_timer = c->env_period;
                if (c->env_dir && c->vol < 15) c->vol++;
                else if (!c->env_dir && c->vol > 0) c->vol--;
            }
        }
    }
}

static int step_square(gba_psg *c) {
    c->timer -= TICK;
    s32 period = (2048 - c->freq) * 16;
    while (c->timer <= 0) { c->timer += period; c->pos = (c->pos + 1) & 7; }
    if (!c->on) return 0;
    return duty_tab[c->duty][c->pos] ? c->vol : -c->vol;
}

static int step_wave(G *g) {
    gba_apu *a = &g->s.apu;
    gba_psg *c = &a->ch[2];
    u16 cnt = IO(0x70);
    int dim64 = (cnt >> 5) & 1, bank = (cnt >> 6) & 1;
    int len = dim64 ? 64 : 32;
    c->timer -= TICK;
    s32 period = (2048 - c->freq) * 8;
    while (c->timer <= 0) { c->timer += period; c->pos = (c->pos + 1) % len; }
    if (!c->on) return 0;
    int b = dim64 ? bank ^ (c->pos >> 5) : bank;
    u8 byte = a->wave[b][(c->pos & 31) >> 1];
    int nib = (c->pos & 1) ? byte & 15 : byte >> 4;
    int smp = nib * 2 - 15;
    if (c->w_force75) return smp * 3 / 4;
    switch (c->w_shift) {
    case 0: return 0;
    case 1: return smp;
    case 2: return smp / 2;
    default: return smp / 4;
    }
}

static int step_noise(gba_psg *c) {
    c->timer -= TICK;
    s32 period = ((c->div_r ? c->div_r * 16 : 8) << c->shift_s) * 4;
    while (c->timer <= 0) {
        c->timer += period;
        int x = (c->lfsr ^ (c->lfsr >> 1)) & 1;
        c->lfsr = (u16)((c->lfsr >> 1) | (x << 14));
        if (c->width7) c->lfsr = (u16)((c->lfsr & ~0x40) | (x << 6));
    }
    if (!c->on) return 0;
    return (~c->lfsr & 1) ? c->vol : -c->vol;
}

static void push_out(G *g, s32 l, s32 r) {
    gba_apu *a = &g->s.apu;
    /* DC-blocking high-pass */
    float xl = (float)l, xr = (float)r;
    float yl = xl - a->hp_xl + 0.995f * a->hp_yl;
    float yr = xr - a->hp_xr + 0.995f * a->hp_yr;
    a->hp_xl = xl; a->hp_yl = yl;
    a->hp_xr = xr; a->hp_yr = yr;
    s32 ol = (s32)yl, orr = (s32)yr;
    if (ol > 32767) ol = 32767;
    if (ol < -32768) ol = -32768;
    if (orr > 32767) orr = 32767;
    if (orr < -32768) orr = -32768;
    if (g->audio_w - g->audio_r >= 8192) g->audio_r++;
    u32 i = (g->audio_w & 8191) * 2;
    g->audio[i] = (int16_t)ol;
    g->audio[i + 1] = (int16_t)orr;
    g->audio_w++;
}

void apu_event(G *g, u64 t) {
    gba_apu *a = &g->s.apu;
    gba_schedule(g, EV_APU, t + TICK);
    s32 l = 0, r = 0;
    if (master_on(g)) {
        if (++a->seq_counter >= 64) { a->seq_counter = 0; frame_seq(g); }
        int out[4];
        out[0] = step_square(&a->ch[0]);
        out[1] = step_square(&a->ch[1]);
        out[2] = step_wave(g);
        out[3] = step_noise(&a->ch[3]);
        u16 cl = IO(0x80), ch = IO(0x82);
        s32 pl = 0, pr = 0;
        for (int n = 0; n < 4; n++) {
            if (cl & (0x1000 << n)) pl += out[n];
            if (cl & (0x100 << n)) pr += out[n];
        }
        pl *= ((cl >> 4) & 7) + 1;
        pr *= (cl & 7) + 1;
        int ps = ch & 3;
        int sh = ps == 0 ? 2 : ps == 1 ? 1 : 0;
        pl >>= sh;
        pr >>= sh;
        l = pl; r = pr;
        s32 da = a->ds_sample[0] * ((ch & 4) ? 4 : 2);
        s32 db = a->ds_sample[1] * ((ch & 8) ? 4 : 2);
        if (ch & 0x200) l += da;
        if (ch & 0x100) r += da;
        if (ch & 0x2000) l += db;
        if (ch & 0x1000) r += db;
        l *= 16;
        r *= 16;
    }
    a->prev_l = a->cur_l; a->prev_r = a->cur_r;
    a->cur_l = l; a->cur_r = r;
    while (a->frac < 0x10000u) {
        s32 ol = a->prev_l + (s32)(((s64)(a->cur_l - a->prev_l) * a->frac) >> 16);
        s32 orr = a->prev_r + (s32)(((s64)(a->cur_r - a->prev_r) * a->frac) >> 16);
        push_out(g, ol, orr);
        a->frac += RESAMPLE_STEP;
    }
    a->frac -= 0x10000u;
}

/* ───────────── registers ───────────── */

static void fifo_reset(gba_apu *a, int f) {
    a->fifo_r[f] = a->fifo_w[f] = a->fifo_n[f] = 0;
}

void apu_write(G *g, u32 off, u16 v) {
    gba_apu *a = &g->s.apu;
    if (off >= 0x90 && off < 0xA0) {
        int bank = !((IO(0x70) >> 6) & 1);
        wr16(&a->wave[bank][off - 0x90], v);
        return;
    }
    if (off >= 0xA0 && off < 0xA8) { apu_fifo_write(g, off >= 0xA4, v, 2); return; }
    if (off < 0x82 && !master_on(g)) return;
    gba_psg *c;
    switch (off) {
    case 0x60:
        c = &a->ch[0];
        c->sw_shift = v & 7; c->sw_dir = (v >> 3) & 1; c->sw_period = (v >> 4) & 7;
        IO(off) = v & 0x7F;
        return;
    case 0x62: case 0x68:
        c = &a->ch[off == 0x62 ? 0 : 1];
        c->len = 64 - (v & 63);
        c->duty = (v >> 6) & 3;
        load_env(c, v);
        IO(off) = v;
        return;
    case 0x64: case 0x6C: {
        int n = off == 0x64 ? 0 : 1;
        c = &a->ch[n];
        c->freq = v & 0x7FF;
        c->len_en = (v >> 14) & 1;
        if (v & 0x8000) trigger(g, n);
        IO(off) = v & 0x7FFF;
        return;
    }
    case 0x70:
        c = &a->ch[2];
        c->dac = (v >> 7) & 1;
        if (!c->dac) c->on = 0;
        IO(off) = v & 0xE0;
        return;
    case 0x72:
        c = &a->ch[2];
        c->len = 256 - (v & 0xFF);
        c->w_shift = (v >> 13) & 3;
        c->w_force75 = (v >> 15) & 1;
        IO(off) = v;
        return;
    case 0x74:
        c = &a->ch[2];
        c->freq = v & 0x7FF;
        c->len_en = (v >> 14) & 1;
        if (v & 0x8000) trigger(g, 2);
        IO(off) = v & 0x7FFF;
        return;
    case 0x78:
        c = &a->ch[3];
        c->len = 64 - (v & 63);
        load_env(c, v);
        IO(off) = v;
        return;
    case 0x7C:
        c = &a->ch[3];
        c->div_r = v & 7;
        c->width7 = (v >> 3) & 1;
        c->shift_s = (v >> 4) & 15;
        c->len_en = (v >> 14) & 1;
        if (v & 0x8000) trigger(g, 3);
        IO(off) = v & 0x7FFF;
        return;
    case 0x80:
        IO(off) = v;
        return;
    case 0x82:
        if (v & 0x0800) fifo_reset(a, 0);
        if (v & 0x8000) fifo_reset(a, 1);
        IO(off) = v & 0x770F;
        return;
    case 0x84:
        if (!(v & 0x80)) {
            for (u32 o = 0x60; o < 0x82; o += 2) IO(o) = 0;
            for (int n = 0; n < 4; n++) {
                c = &a->ch[n];
                c->on = c->dac = c->len = c->len_en = c->vol = 0;
                c->freq = 0;
            }
            a->seq_step = 0;
        }
        IO(off) = v & 0x80;
        return;
    default:
        IO(off) = v;
        return;
    }
}

u16 apu_read(G *g, u32 off) {
    gba_apu *a = &g->s.apu;
    if (off >= 0x90 && off < 0xA0) {
        int bank = !((IO(0x70) >> 6) & 1);
        return rd16(&a->wave[bank][off - 0x90]);
    }
    switch (off) {
    case 0x60: return IO(off) & 0x7F;
    case 0x62: case 0x68: return IO(off) & 0xFFC0;
    case 0x64: case 0x6C: case 0x74: return IO(off) & 0x4000;
    case 0x70: return IO(off) & 0xE0;
    case 0x72: return IO(off) & 0xE000;
    case 0x78: return IO(off) & 0xFF00;
    case 0x7C: return IO(off) & 0x40FF;
    case 0x80: return IO(off) & 0xFF77;
    case 0x82: return IO(off) & 0x770F;
    case 0x84: {
        u16 v = IO(off) & 0x80;
        for (int n = 0; n < 4; n++) if (a->ch[n].on) v |= (u16)(1 << n);
        return v;
    }
    case 0x88: return IO(off);
    case 0x66: case 0x6A: case 0x6E: case 0x76: case 0x7A: case 0x7E: case 0x86: case 0x8A:
        return 0;
    default:
        return 0;   /* FIFO and unused are write-only */
    }
}

void apu_fifo_write(G *g, int fifo, u32 v, int bytes) {
    gba_apu *a = &g->s.apu;
    for (int i = 0; i < bytes; i++) {
        if (a->fifo_n[fifo] >= 32) break;
        a->fifo[fifo][a->fifo_w[fifo]] = (s8)(v >> (8 * i));
        a->fifo_w[fifo] = (a->fifo_w[fifo] + 1) & 31;
        a->fifo_n[fifo]++;
    }
}

void apu_timer_overflow(G *g, int timer) {
    gba_apu *a = &g->s.apu;
    if (!master_on(g)) return;
    u16 ch = IO(0x82);
    for (int f = 0; f < 2; f++) {
        int sel = (ch >> (f ? 14 : 10)) & 1;
        if (sel != timer) continue;
        if (a->fifo_n[f] > 0) {
            a->ds_sample[f] = a->fifo[f][a->fifo_r[f]];
            a->fifo_r[f] = (a->fifo_r[f] + 1) & 31;
            a->fifo_n[f]--;
        }
        if (a->fifo_n[f] <= 16) dma_sound_request(g, f);
    }
}
