/* APU: two square channels (one with sweep), wave, noise, the frame sequencer, and a
 * box-filter resampler to 48 kHz stereo with a DC-blocking high-pass. */
#include <string.h>

#include "gb_int.h"

#define S (g->s)
#define R(x) (S.io[(x) & 0x7F])

static const uint8_t DUTY[4] = { 0x01, 0x81, 0x87, 0x7E };   /* bit i = step i high */
static const uint8_t READ_MASK[0x17] = {
    0x80, 0x3F, 0x00, 0xFF, 0xBF,  0xFF, 0x3F, 0x00, 0xFF, 0xBF,
    0x7F, 0xFF, 0x9F, 0xFF, 0xBF,  0xFF, 0xFF, 0x00, 0x00, 0xBF,
    0x00, 0x00, 0x70,
};

static uint16_t ch_freq(gb_core *g, int n)
{
    uint16_t base = 0xFF10 + n * 5;
    return R(base + 3) | ((R(base + 4) & 7) << 8);
}

static int32_t period(gb_core *g, int n)
{
    if (n == 2) return (2048 - ch_freq(g, 2)) * 2;
    if (n == 3) {
        static const uint8_t DIV[8] = { 8, 16, 32, 48, 64, 80, 96, 112 };
        uint8_t nr43 = R(0xFF22);
        return DIV[nr43 & 7] << (nr43 >> 4);
    }
    return (2048 - ch_freq(g, n)) * 4;
}

/* ─── Frame sequencer ──────────────────────────────────────────────── */

static uint16_t sweep_calc(gb_core *g)
{
    gb_chan *c = &S.ch[0];
    uint8_t nr10 = R(0xFF10);
    uint16_t d = c->shadow >> (nr10 & 7);
    uint16_t f;
    if (nr10 & 8) { f = c->shadow - d; c->sweep_neg_used = 1; }
    else f = c->shadow + d;
    if (f > 2047) c->on = 0;
    return f;
}

static void clock_length(gb_core *g)
{
    for (int i = 0; i < 4; i++) {
        gb_chan *c = &S.ch[i];
        if (c->length_en && c->length) {
            if (--c->length == 0) c->on = 0;
        }
    }
}

static void clock_sweep(gb_core *g)
{
    gb_chan *c = &S.ch[0];
    uint8_t nr10 = R(0xFF10), per = (nr10 >> 4) & 7;
    if (c->sweep_timer) c->sweep_timer--;
    if (c->sweep_timer) return;
    c->sweep_timer = per ? per : 8;
    if (!c->sweep_on || !per) return;
    uint16_t f = sweep_calc(g);
    if (f <= 2047 && (nr10 & 7)) {
        c->shadow = f;
        R(0xFF13) = f & 0xFF;
        R(0xFF14) = (R(0xFF14) & 0xF8) | (f >> 8);
        sweep_calc(g);
    }
}

static void clock_envelope(gb_core *g)
{
    static const uint16_t REG[4] = { 0xFF12, 0xFF17, 0, 0xFF21 };
    for (int i = 0; i < 4; i++) {
        if (i == 2) continue;
        gb_chan *c = &S.ch[i];
        uint8_t nrx2 = R(REG[i]), per = nrx2 & 7;
        if (!per || c->env_done) continue;
        if (c->env_timer) c->env_timer--;
        if (c->env_timer) continue;
        c->env_timer = per;
        if (nrx2 & 8) { if (c->vol < 15) c->vol++; else c->env_done = 1; }
        else { if (c->vol > 0) c->vol--; else c->env_done = 1; }
    }
}

void gb_apu_frame_seq(gb_core *g)
{
    if (!S.apu_on) return;
    switch (S.fs_step) {
    case 0: case 4: clock_length(g); break;
    case 2: case 6: clock_length(g); clock_sweep(g); break;
    case 7: clock_envelope(g); break;
    }
    S.fs_step = (S.fs_step + 1) & 7;
}

/* ─── Registers ────────────────────────────────────────────────────── */

uint8_t gb_apu_read(gb_core *g, uint16_t a)
{
    if (a >= 0xFF30) {
        /* while the wave channel plays, the CPU sees the byte being played (CGB behaviour) */
        if (S.ch[2].on) return S.wave[S.ch[2].pos >> 1];
        return S.wave[a - 0xFF30];
    }
    if (a > 0xFF26) return 0xFF;
    if (a == 0xFF26) {
        uint8_t v = (S.apu_on ? 0x80 : 0) | 0x70;
        for (int i = 0; i < 4; i++) if (S.ch[i].on) v |= 1 << i;
        return v;
    }
    return R(a) | READ_MASK[a - 0xFF10];
}

static void trigger(gb_core *g, int n)
{
    gb_chan *c = &S.ch[n];
    static const uint16_t NRX2[4] = { 0xFF12, 0xFF17, 0xFF1C, 0xFF21 };
    uint16_t max = n == 2 ? 256 : 64;
    c->on = c->dac;
    if (c->length == 0) {
        c->length = max;
        if (c->length_en && (S.fs_step & 1)) c->length--;
    }
    c->timer = period(g, n);
    if (n == 2) {
        c->pos = 0;
        c->timer += 6;      /* the wave channel starts a little late */
    } else {
        uint8_t nrx2 = R(NRX2[n]);
        c->vol = nrx2 >> 4;
        c->env_timer = nrx2 & 7;
        c->env_done = 0;
    }
    if (n == 3) c->lfsr = 0x7FFF;
    if (n == 0) {
        uint8_t nr10 = R(0xFF10), per = (nr10 >> 4) & 7;
        c->shadow = ch_freq(g, 0);
        c->sweep_timer = per ? per : 8;
        c->sweep_on = per || (nr10 & 7);
        c->sweep_neg_used = 0;
        if (nr10 & 7) sweep_calc(g);
    }
}

static void write_nrx4(gb_core *g, int n, uint8_t v)
{
    gb_chan *c = &S.ch[n];
    int was = c->length_en;
    c->length_en = (v & 0x40) != 0;
    /* enabling the length counter in the half that doesn't clock it clocks it once */
    if (!was && c->length_en && (S.fs_step & 1) && c->length) {
        if (--c->length == 0 && !(v & 0x80)) c->on = 0;
    }
    if (v & 0x80) trigger(g, n);
}

void gb_apu_write(gb_core *g, uint16_t a, uint8_t v)
{
    if (a >= 0xFF30) {
        if (S.ch[2].on) S.wave[S.ch[2].pos >> 1] = v;
        else S.wave[a - 0xFF30] = v;
        return;
    }
    if (a > 0xFF26) return;
    if (a == 0xFF26) {
        int on = (v & 0x80) != 0;
        if (S.apu_on && !on) {
            for (uint16_t r = 0xFF10; r < 0xFF26; r++) R(r) = 0;
            for (int i = 0; i < 4; i++) {
                uint16_t len = S.ch[i].length;
                memset(&S.ch[i], 0, sizeof S.ch[i]);
                if (!S.cgb) S.ch[i].length = len;     /* DMG keeps length counters */
            }
        } else if (!S.apu_on && on) {
            S.fs_step = 0;
        }
        S.apu_on = on;
        return;
    }
    if (!S.apu_on) {
        /* powered off: only the DMG's length registers are writable */
        if (S.cgb) return;
        if (a == 0xFF11) S.ch[0].length = 64 - (v & 63);
        else if (a == 0xFF16) S.ch[1].length = 64 - (v & 63);
        else if (a == 0xFF1B) S.ch[2].length = 256 - v;
        else if (a == 0xFF20) S.ch[3].length = 64 - (v & 63);
        return;
    }
    uint8_t old = R(a);
    R(a) = v;
    switch (a) {
    case 0xFF10:
        if ((old & 8) && !(v & 8) && S.ch[0].sweep_neg_used) S.ch[0].on = 0;
        break;
    case 0xFF11: S.ch[0].length = 64 - (v & 63); break;
    case 0xFF16: S.ch[1].length = 64 - (v & 63); break;
    case 0xFF1B: S.ch[2].length = 256 - v; break;
    case 0xFF20: S.ch[3].length = 64 - (v & 63); break;
    case 0xFF12: case 0xFF17: case 0xFF21: {
        int n = a == 0xFF12 ? 0 : a == 0xFF17 ? 1 : 3;
        S.ch[n].dac = (v & 0xF8) != 0;
        if (!S.ch[n].dac) S.ch[n].on = 0;
        break;
    }
    case 0xFF1A:
        S.ch[2].dac = (v & 0x80) != 0;
        if (!S.ch[2].dac) S.ch[2].on = 0;
        break;
    case 0xFF14: write_nrx4(g, 0, v); break;
    case 0xFF19: write_nrx4(g, 1, v); break;
    case 0xFF1E: write_nrx4(g, 2, v); break;
    case 0xFF23: write_nrx4(g, 3, v); break;
    }
}

void gb_apu_reset(gb_core *g)
{
    memset(S.ch, 0, sizeof S.ch);
    S.apu_on = 1;
    S.fs_step = 0;
    static const uint8_t init[0x17] = {
        0x80, 0xBF, 0xF3, 0xFF, 0xBF, 0x00, 0x3F, 0x00, 0xFF, 0xBF,
        0x7F, 0xFF, 0x9F, 0xFF, 0xBF, 0x00, 0xFF, 0x00, 0x00, 0xBF,
        0x77, 0xF3, 0xF1,
    };
    for (int i = 0; i < 0x16; i++) S.io[0x10 + i] = init[i];
    /* the boot chime has faded: channel 1 is still on (NR52 reads F1) at volume 0 */
    S.ch[0].dac = 1;
    S.ch[0].on = 1;
    S.ch[0].vol = 0;
    S.ch[0].env_done = 1;
    S.ch[0].timer = (2048 - ch_freq(g, 0)) * 4;
    static const uint8_t wave_dmg[16] = {
        0x84, 0x40, 0x43, 0xAA, 0x2D, 0x78, 0x92, 0x3C, 0x60, 0x59, 0x59, 0xB0, 0x34, 0xB8, 0x2E, 0xDA,
    };
    static const uint8_t wave_cgb[16] = {
        0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF,
    };
    memcpy(S.wave, S.cgb ? wave_cgb : wave_dmg, 16);
    S.hp_l = S.hp_r = 0;
}

/* ─── Sound generation ─────────────────────────────────────────────── */

static int channel_out(gb_core *g, int n)
{
    gb_chan *c = &S.ch[n];
    if (!c->on) return 0;
    switch (n) {
    case 0: case 1: {
        uint8_t duty = R(n == 0 ? 0xFF11 : 0xFF16) >> 6;
        return ((DUTY[duty] >> c->pos) & 1) ? c->vol : 0;
    }
    case 2: {
        uint8_t code = (R(0xFF1C) >> 5) & 3;
        if (!code) return 0;
        uint8_t s = (c->pos & 1) ? (c->wave_buf & 0x0F) : (c->wave_buf >> 4);
        return s >> (code - 1);
    }
    default:
        return (~c->lfsr & 1) ? c->vol : 0;
    }
}

static void run_channels(gb_core *g, int dots)
{
    for (int n = 0; n < 4; n++) {
        gb_chan *c = &S.ch[n];
        if (!c->on) continue;
        c->timer -= dots;
        while (c->timer <= 0) {
            int32_t p = period(g, n);
            c->timer += p > 0 ? p : 8;
            switch (n) {
            case 0: case 1: c->pos = (c->pos + 1) & 7; break;
            case 2:
                c->pos = (c->pos + 1) & 31;
                c->wave_buf = S.wave[c->pos >> 1];
                break;
            default: {
                uint16_t x = (c->lfsr ^ (c->lfsr >> 1)) & 1;
                c->lfsr = (c->lfsr >> 1) | (x << 14);
                if (R(0xFF22) & 8) c->lfsr = (c->lfsr & ~0x40) | (x << 6);
                break;
            }
            }
        }
    }
}

static void emit(gb_core *g, int32_t l, int32_t r)
{
    if (g->audio_len >= GB_AUDIO_CAP) {          /* nobody is pulling: drop the oldest */
        memmove(g->audio, g->audio + 2048 * 2, (GB_AUDIO_CAP - 2048) * 4);
        g->audio_len -= 2048;
    }
    /* DC-blocking high-pass, like the output capacitor (R ~ 0.996 at 48 kHz) */
    int32_t xl = l << 8, xr = r << 8;
    int32_t yl = xl - S.hp_l, yr = xr - S.hp_r;
    S.hp_l += (yl * 15) >> 12;   /* leak: tracks the DC level slowly */
    S.hp_r += (yr * 15) >> 12;
    yl >>= 8; yr >>= 8;
    yl = yl > 32767 ? 32767 : yl < -32768 ? -32768 : yl;
    yr = yr > 32767 ? 32767 : yr < -32768 ? -32768 : yr;
    g->audio[g->audio_len * 2] = (int16_t)yl;
    g->audio[g->audio_len * 2 + 1] = (int16_t)yr;
    g->audio_len++;
}

void gb_apu_step(gb_core *g, int dots)
{
    if (S.apu_on) run_channels(g, dots);

    int32_t l = 0, r = 0;
    if (S.apu_on) {
        uint8_t nr51 = R(0xFF25), nr50 = R(0xFF24);
        for (int n = 0; n < 4; n++) {
            if (!S.ch[n].dac) continue;
            /* DAC: 0..15 maps to +/- around the midpoint, x2 to keep it integral */
            int v = channel_out(g, n) * 2 - 15;
            if (nr51 & (1 << (n + 4))) l += v;
            if (nr51 & (1 << n)) r += v;
        }
        l *= ((nr50 >> 4) & 7) + 1;
        r *= (nr50 & 7) + 1;
    }
    /* 4 channels x 15 x 8 = 480 full scale; scale to about 85% of int16 */
    S.acc_l += l * dots;
    S.acc_r += r * dots;
    S.acc_n += dots;
    S.sample_phase += dots * SC_AUDIO_RATE;
    if (S.sample_phase >= GB_CLOCK) {
        S.sample_phase -= GB_CLOCK;
        int32_t al = S.acc_l * 58 / (int32_t)S.acc_n;
        int32_t ar = S.acc_r * 58 / (int32_t)S.acc_n;
        S.acc_l = S.acc_r = 0;
        S.acc_n = 0;
        emit(g, al, ar);
    }
}
