/* The JAudio2 ("Zelda") DSP microcode, high level. Twilight Princess (and other JSystem games)
 * load a DSP program of their own instead of AX. The CPU talks to it with mail:
 *
 *   count, then count words      a command; the first word's top byte is its number
 *     0x81  set up the table     voice array, SRC filter table, ADPCM coefficients, FX lines;
 *                                answered with 0xDCD10004 and 0xF355 + the command's tag
 *     0x82  sync frame           subframe count, master level, the output buffers
 *   0, then one word             "release halt": group g (voices 16g..16g+15) may be mixed;
 *                                the word is g << 16 | the bitmap of the group's active voices
 *
 * The program runs a frame as N subframes of 80 samples. For each it waits for the CPU to
 * release the four groups, then runs the four FX lines, mixes the active voices into its buses,
 * applies the master level and writes 80 samples to the left and right output buffers. It says
 * it's done with 0xDCD10004, 0xF355FFxx. After the last subframe it sends 0xDCD10005 and waits
 * for the task library: 3 = go on, 1 = the library is switching to another program (the card
 * unlock).
 *
 * What is known comes from the games' own code (zeldaret's decompilation of the library, which
 * is CC0) and from reading the program with a disassembler of our own. The sums are the
 * program's, down to the rounding. Voices are the 0x180-byte TChannel records in RAM, and what
 * the program keeps for a voice between subframes is in the record too: the game's streamed
 * music reads the position back out of it. The buses are named by the addresses they have in
 * the DSP's memory, as the records do.
 *
 * The Wind Waker's program is an older one, which differs in a few ways: see older().
 *
 * Not done: the oscillator voices and four-channel output, which neither game uses. */
#include <string.h>
#include "gc.h"

#define SUB 80                                          /* samples in a subframe */
#define VOICE 0x180                                     /* bytes in a voice's record, */
#define KEPT 0x100                                      /* and those the program writes back */

static u32 pa(u32 a) { return a & 0x01FFFFFFu; }
static int ok(u32 a, u32 n) { return (u64)pa(a) + n <= MEM1_SIZE; }
static u16 r16(const gc *g, u32 a) { const u8 *p = g->mem1 + pa(a); return (u16)(p[0] << 8 | p[1]); }
static void w16(gc *g, u32 a, u32 v) { u8 *p = g->mem1 + pa(a); p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static s16 sat(s64 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (s16)v; }
/* the top half of a product, to the nearest (a tie goes to the even one) */
static s32 rnd(s64 v) { return (s32)((v + (v & 0x10000 ? 0x8000 : 0x7FFF)) >> 16); }

/* the DSP's buses, by address */
enum { CENTRE = 0x9A0, B_A00 = 0xA00, B_BE0 = 0xBE0, B_C40 = 0xC40, REAR_R = 0xCA0, LEFT = 0xD00, RIGHT = 0xD60,
       WOBBLE = 0xA60, WW_C00 = 0xC00, WW_C50 = 0xC50,
       FX = 0xDC0, FX2 = 0xE80, FX3 = 0xEE0, REAR_L = 0xF40, B_FA0 = 0xFA0 };
static s16 *bus(gc *g, u32 a) { return a >= ZL_BUSES && a + SUB <= 0x1000 ? g->zl_bus + (a - ZL_BUSES) : NULL; }

static void mix(s16 *out, const s16 *in, s32 gain, int n) {
    for (int i = 0; i < n; i++) out[i] = (s16)(out[i] + rnd((s64)2 * gain * in[i]));
}

/* Wind Waker's program is an older one */
static int older(const gc *g) { return !memcmp(g->mem1, "GZL", 3); }

/* the voice's words, by byte */
enum {
    V_ACTIVE = 0x00, V_DONE = 0x02, V_PITCH = 0x04, V_RESET = 0x08, V_ENDED = 0x0A, V_PAUSE = 0x0C, V_DELAY = 0x0E, V_OUT = 0x10,
    V_PAN = 0x50, V_FXMIX = 0x52, V_WAS = 0x54, V_VOL = 0x56, V_AUTO = 0x58,
    V_FRAC = 0x60, V_LEFT = 0x64, V_HELD = 0x66, V_START = 0x68, V_ROOM = 0x6C, V_POS = 0x70, V_REMAIN = 0x74,
    V_WIN = 0x78, V_FIRH = 0x80, V_IIRH = 0xA8, V_BLOCK = 0xB0, V_Y2 = 0xCC, V_Y1 = 0xCE, V_DELAYH = 0xD0, V_DISTH = 0xF0,
    V_BPB = 0x100, V_LOOP = 0x102, V_LAST = 0x104, V_PENULT = 0x106, V_FILTER = 0x108, V_STOP = 0x10A,
    V_LSTART = 0x110, V_END = 0x114, V_ARAM = 0x118, V_FIR = 0x120, V_IIR = 0x148, V_DIST = 0x150
};
enum { RING = 33 };                                     /* a V_BPB that isn't one */
typedef struct { u16 w[VOICE / 2]; } voice;
#define W(a) (v->w[(a) / 2])
#define SW(a) ((s16)W(a))
static u32 get(const voice *v, int a) { return (u32)W(a) << 16 | W(a + 2); }
static void put(voice *v, int a, u32 x) { W(a) = (u16)(x >> 16); W(a + 2) = (u16)x; }
static u8 aram(const gc *g, u32 a) { return g->aram[a & (ARAM_SIZE - 1)]; }

/* AFC ADPCM, 16 samples a block: a header (scale in the high nibble, predictor in the low), then
 * signed values of 4 bits (9 bytes a block) or 2 (5) */
static void decode(gc *g, voice *v, s16 *out, u32 blocks) {
    u32 at = get(v, V_POS), bpb = W(V_BPB);
    s32 y1 = SW(V_Y1), y2 = SW(V_Y2);
    for (u32 b = 0; b < blocks; b++, at += bpb) {
        u32 hdr = aram(g, at);
        u32 t = g->zl.adpcm + (hdr & 15) * 4;
        s32 c1 = (s16)r16(g, t), c2 = (s16)r16(g, t + 2);
        for (u32 j = 0; j < 16; j++) {
            s32 x;
            if (bpb == 9) { x = aram(g, at + 1 + (j >> 1)) >> (j & 1 ? 0 : 4) & 15; x = (x ^ 8) - 8; }
            else { x = aram(g, at + 1 + (j >> 2)) >> (6 - 2 * (j & 3)) & 3; x = ((x ^ 2) - 2) * 4; }
            s16 y = sat(((s64)x * (1 << ((hdr >> 4) + 11)) + (s64)y1 * c1 + (s64)y2 * c2) >> 11);
            y2 = y1; y1 = y;
            *out++ = y;
        }
    }
    W(V_Y1) = (u16)y1; W(V_Y2) = (u16)y2;
    put(v, V_POS, at);
}

/* The next n samples. Blocks are decoded whole: the last one's unused samples wait at the end of
 * V_BLOCK, whose last two words are also what the decoder carries on from. */
static void adpcm(gc *g, voice *v, s16 *out, u32 n) {
    if (W(V_RESET)) {
        W(V_LEFT) = W(V_Y1) = W(V_Y2) = 0;
        put(v, V_REMAIN, get(v, V_END));
        put(v, V_POS, get(v, V_ARAM));
    }
    for (int tries = 0; tries < 1000; tries++) {
        u32 left = W(V_LEFT), take = n < left ? n : left;
        for (u32 i = 0; i < take; i++) *out++ = SW(V_BLOCK + 2 * (16 - left + i));
        n -= take;
        W(V_LEFT) = (u16)(left - take);
        if (!n) return;
        u32 r = get(v, V_REMAIN);
        if (r >= n) {
            u32 blocks = (n + 15) / 16, all = blocks * 16;
            decode(g, v, out, blocks);
            left = (r >= all ? all : r) - n;
            r -= r >= all ? all : r;
            W(V_LEFT) = (u16)left;
            put(v, V_REMAIN, r);
            if (left) {
                for (u32 i = 0; i < 16; i++) W(V_BLOCK + 2 * i) = (u16)out[all - 16 + i];
                if (!r && W(V_END + 2))
                    for (u32 i = 0, e = (get(v, V_END) - 1) & 15; i < left && i <= e; i++)
                        W(V_BLOCK + 2 * (15 - i)) = W(V_BLOCK + 2 * (e - i));
            }
            return;
        }
        decode(g, v, out, (r + 15) / 16);
        out += r; n -= r;
        if (!W(V_LOOP)) break;
        u32 ls = get(v, V_LSTART), bpb = W(V_BPB);
        s16 block[16];
        put(v, V_POS, get(v, V_ARAM) + (ls >> 4) * bpb);
        W(V_Y1) = W(V_LAST); W(V_Y2) = W(V_PENULT);
        decode(g, v, block, 1);
        for (u32 i = 0; i < 16; i++) W(V_BLOCK + 2 * i) = (u16)block[i];
        left = 16 - (ls & 15);
        s32 more = (s32)(get(v, V_END) - ls - left);
        W(V_LEFT) = (u16)left;
        put(v, V_REMAIN, more > 0 ? (u32)more : 0);
    }
    W(V_DONE) = 1;
    memset(out, 0, n * sizeof *out);
}

static void pcm(gc *g, voice *v, s16 *out, u32 n) {
    const u32 size = W(V_BPB) / 8;
    int set = W(V_RESET) != 0;
    if (set) W(V_ENDED) = 0;
    for (int tries = 0; n && tries < 1000; tries++) {
        if (W(V_ENDED)) {
            W(V_ENDED) = 0;
            if (!W(V_LOOP)) break;
            put(v, V_START, get(v, V_LSTART));
            set = 1;
        }
        if (set) {
            put(v, V_REMAIN, get(v, V_END) - get(v, V_START));
            put(v, V_POS, get(v, V_ARAM) + get(v, V_START) * size);
            set = 0;
        }
        u32 r = get(v, V_REMAIN), at = get(v, V_POS), take = n < r ? n : r;
        for (u32 i = 0; i < take; i++, at += size)
            *out++ = (s16)(size == 1 ? aram(g, at) << 8 : aram(g, at) << 8 | aram(g, at + 1));
        n -= take; r -= take;
        put(v, V_POS, at);
        put(v, V_REMAIN, r);
        if (!r) W(V_ENDED) = 1;
    }
    if (n) W(V_DONE) = 1;
    memset(out, 0, n * sizeof *out);
}

/* From main memory: streamed music, a ring of samples that the game keeps filling (it looks at
 * V_ROOM and V_REMAIN to know where this is) */
static void ring(gc *g, voice *v, s16 *out, u32 n) {
    u32 r = get(v, V_REMAIN), play = n;
    if (r <= n) { play = r; W(V_DONE) = 1; }
    put(v, V_REMAIN, r - play);
    u32 len = W(V_END), at = W(V_START);
    if (!W(V_DONE)) W(V_ROOM) = (u16)(len - at);
    for (u32 i = 0; i < play; i++) {
        if (at >= len) at = 0;
        u32 a = get(v, V_ARAM) + at++ * 2;
        out[i] = (s16)(ok(a, 2) ? r16(g, a) : 0);
    }
    W(V_START) = (u16)at;
    for (u32 i = play; i < n; i++) out[i] = out[(s32)play - 1];        /* (the window's last when there's none) */
}

/* the voice's 80 samples at the console's rate */
static void play(gc *g, voice *v, s16 *out) {
    s16 in[4 + 1296 + 16];                              /* at the highest pitch, and a block's tail */
    u32 pitch = W(V_PITCH), frac = W(V_FRAC) & 0xFFF;
    u32 n = (frac + pitch * SUB) >> 12;
    for (int i = 0; i < 4; i++) in[i] = SW(V_WIN + 2 * i);
    if (W(V_BPB) == RING) ring(g, v, in + 4, n);
    else if (W(V_BPB) == 8 || W(V_BPB) == 16) pcm(g, v, in + 4, n);
    else adpcm(g, v, in + 4, n);
    const s16 *x = in;
    for (int i = 0; i < SUB; i++) {
        if (pitch >> 12 >= 4) out[i] = x[0];
        else {
            u32 t = g->zl.res + (frac >> 6) * 8;
            s64 y = 0;
            for (u32 k = 0; k < 4; k++) y += (s32)(s16)r16(g, t + 2 * k) * x[k];
            out[i] = sat(rnd(2 * y));
        }
        frac += pitch;
        x += frac >> 12;
        frac &= 0xFFF;
    }
    W(V_FRAC) = (u16)frac;
    W(V_HELD) = (u16)out[SUB - 1];
    for (int i = 0; i < 4; i++) W(V_WIN + 2 * i) = (u16)x[i];
}

static void filters(voice *v, s16 *s) {
    if (W(V_RESET)) W(V_DISTH) = W(V_DISTH + 2) = 0;
    if (W(V_DIST)) {
        s32 c = SW(V_DIST), y = SW(V_DISTH), x1 = SW(V_DISTH + 2);
        for (int i = 0; i < SUB; i++) {
            s32 x = s[i];
            y = sat((y * (s64)65536 + (s64)(s16)(x - x1) * c * 512) >> 16);
            x1 = x;
            s[i] = (s16)y;
        }
        W(V_DISTH) = (u16)y; W(V_DISTH + 2) = (u16)x1;
    }
    const int taps = W(V_FILTER) & 0x1F;
    if (taps) {
        s16 x[32 + SUB];
        for (int i = 0; i < taps; i++) x[i] = SW(V_FIRH + 2 * i);
        memcpy(x + taps, s, SUB * sizeof *s);
        for (int i = 0; i < SUB; i++) {
            s64 y = 0;
            for (int k = 0; k < taps; k++) y += (s32)SW(V_FIR + 2 * k) * x[i + k];
            s[i] = (s16)rnd(2 * y);
        }
        for (int i = 0; i < taps; i++) W(V_FIRH + 2 * i) = (u16)x[SUB + i];
    }
    if (W(V_FILTER) & 0x20) {
        const s32 c0 = SW(V_IIR), c1 = SW(V_IIR + 2), c2 = SW(V_IIR + 4), c3 = SW(V_IIR + 6);
        if (c0 == 0x7FFF && !c1 && !c2 && !c3) return;
        s32 x1 = SW(V_IIRH), x2 = SW(V_IIRH + 2), y1 = SW(V_IIRH + 4), y2 = SW(V_IIRH + 6);
        for (int i = 0; i < SUB; i++) {
            s32 y = sat((2 * ((s64)c0 * x1 + (s64)c1 * x2 + (s64)c2 * y1 + (s64)c3 * y2)) >> 16);
            x2 = x1; x1 = s[i];
            y2 = y1; y1 = y;
            s[i] = (s16)y;
        }
        W(V_IIRH) = (u16)x1; W(V_IIRH + 2) = (u16)x2; W(V_IIRH + 4) = (u16)y1; W(V_IIRH + 6) = (u16)y2;
    }
}

enum { LATE = 256 };                                    /* the longest an output can be delayed */

/* Mix into a bus, the volume moving a 32nd of the way every two samples */
static void ramp(s16 *out, const s16 *s, s32 vol, s32 change) {
    if (!out || (!vol && !change)) return;
    const s32 step = change * 65536 / 32;
    for (int i = 0; i < SUB; i++) {
        s32 t = i ? (i - 1) / 2 : 0;
        s32 gain = (s32)((vol * (s64)65536 + (s64)step * (t < 32 ? t : 32)) >> 16);
        out[i] = sat((out[i] * (s64)65536 + (s64)gain * s[i]) >> 16);
    }
}

/* s has LATE samples of room before it */
static void mix_voice(gc *g, voice *v, s16 *s) {
    if (!W(V_AUTO)) {                                   /* six outputs: a bus, the volume to reach, the volume now, the delay to reach and now */
        const int late = W(V_DELAY) < 16 ? W(V_DELAY) : 16;
        for (int i = 1; i <= late; i++) s[-i] = SW(V_DELAYH + 32 - 2 * i);
        if (W(V_STOP)) {                                /* told to stop: fade out */
            u32 any = 0;
            for (int o = V_OUT; o < V_OUT + 48; o += 8) {
                W(o + 2) = (u16)(SW(o + 4) >> 1);
                any |= older(g) ? W(o + 4) : W(o + 2);
            }
            if (!any) W(V_DONE) = 1;
        }
        for (int o = V_OUT; o < V_OUT + 48; o += 8) {
            const int d = W(o + 6) & 0xFF, to = W(o + 6) >> 8;
            if (d != to) W(o + 6) = (u16)(W(o + 6) + (d < to ? 1 : -1));
            if (!W(o)) continue;
            ramp(bus(g, W(o)), s - d, SW(o + 4), SW(o + 2) - SW(o + 4));
            W(o + 4) = W(o + 2);
        }
        for (int i = 1; i <= late; i++) W(V_DELAYH + 32 - 2 * i) = (u16)s[SUB - i];
        return;
    }
    /* A volume, a place from left to right and from front to back, and how much goes to the effects */
    if (W(V_STOP)) {
        W(V_VOL) = (u16)(SW(V_WAS) >> 1);
        if (!(older(g) ? W(V_WAS) : W(V_VOL))) W(V_DONE) = 1;
    }
    const u16 to[8] = { LEFT, RIGHT, REAR_L, REAR_R, FX2, FX3, older(g) ? WW_C00 : B_BE0, older(g) ? WW_C50 : B_C40 };
    const u32 sine = g->zl.res + 0x400;
    const u32 pan = W(V_PAN) >> 8 & 127, dol = W(V_PAN) & 127;
    const s32 a = (s16)r16(g, sine + pan * 2), b = (s16)r16(g, sine + dol * 2);
    const s32 c = (s16)r16(g, sine + (pan ^ 127) * 2), d = (s16)r16(g, sine + (dol ^ 127) * 2);
    const s32 x = older(g) ? 1 : 2;                     /* how its products come out */
    const s32 k4[4] = { x * c * d >> 16, x * a * d >> 16, x * c * b >> 16, x * a * b >> 16 };
    const s32 fx = SW(V_FXMIX), was = SW(V_WAS), change = (s16)(W(V_VOL) - W(V_WAS));
    for (int k = 0; k < 4; k++) {
        s32 m = x * k4[k] * change >> 16;
        ramp(bus(g, to[k]), s, x * k4[k] * was >> 16, m);
        ramp(bus(g, to[4 + k]), s, x * k4[k] * (2 * fx * was >> 16) >> 16, x * m * fx >> 16);
    }
    W(V_WAS) = W(V_VOL);
}

static void run_voice(gc *g, u32 cb) {
    voice rec, *v = &rec;
    for (u32 i = 0; i < VOICE / 2; i++) rec.w[i] = r16(g, cb + i * 2);
    if (!W(V_ACTIVE) || W(V_DONE)) return;
    u32 bpb = W(V_BPB);
    if (bpb != 9 && bpb != 5 && bpb != 8 && bpb != 16 && bpb != RING) return;
    s16 room[LATE + SUB] = { 0 }, *s = room + LATE;
    const int paused = W(V_PAUSE) != 0;
    if (!paused) play(g, v, s);
    else for (int i = 0; i < SUB; i++) s[i] = SW(V_HELD);
    filters(v, s);
    mix_voice(g, v, s);
    if (!paused) W(V_RESET) = 0;
    for (u32 i = 0; i < KEPT / 2; i++) w16(g, cb + i * 2, rec.w[i]);
}

/* The FX lines: a delay line in RAM (its length in 0xA0-byte blocks) that a bus goes round, an 8-tap
 * filter and two sends. Returns the line's block for this subframe. */
enum { F_FLAGS, F_LEN, F_BUF, F_BUS_A = 4, F_GAIN_A, F_BUS_B, F_GAIN_B, F_FIR };
static u32 fx_block(gc *g, int i) {
    const u16 *f = g->zl_fx[i];
    u32 len = f[F_LEN], buf = (u32)f[F_BUF] << 16 | f[F_BUF + 1];
    if (!f[F_FLAGS] || !len || !buf || !ok(buf, len * SUB * 2)) return 0;
    if (g->zl.fx_pos[i] >= len) g->zl.fx_pos[i] = 0;
    return buf + g->zl.fx_pos[i] * SUB * 2;
}
static void fx_filter(const u16 *f, s16 *x) {           /* looks 8 samples ahead, which is what the bus' first 8 words are for */
    for (int n = 0; n < SUB; n++) {
        s64 y = 0;
        for (int k = 0; k < 8; k++) y += (s32)(s16)f[F_FIR + k] * x[n + k];
        x[n] = (s16)rnd(2 * y);
    }
}
static void fx_out(gc *g, int i) {
    const u16 *f = g->zl_fx[i];
    s16 *line = bus(g, FX + (u32)i * 0x60), x[SUB], *a, *b;
    u32 blk = fx_block(g, i);
    if (!blk) return;
    for (u32 n = 0; n < SUB; n++) x[n] = (s16)r16(g, blk + n * 2);
    if (older(g)) memcpy(line + 8, x, sizeof x);
    else mix(line + 8, x, 0x7FFF, SUB);
    if (f[F_FLAGS] & 1) fx_filter(f, line);
    if (f[F_BUS_A] && (a = bus(g, f[F_BUS_A]))) mix(a, line, (s16)f[F_GAIN_A], SUB);
    if (f[F_BUS_B] && (b = bus(g, f[F_BUS_B]))) mix(b, line, (s16)f[F_GAIN_B], SUB);
    if (f[F_FLAGS] & 2) fx_filter(f, line);
}
static void fx_in(gc *g, int i) {
    const s16 *line = bus(g, FX + (u32)i * 0x60);
    u32 blk = fx_block(g, i);
    if (!blk) return;
    for (u32 n = 0; n < SUB; n++) w16(g, blk + n * 2, (u16)line[n]);
    g->zl.fx_pos[i] = (g->zl.fx_pos[i] + 1) % g->zl_fx[i][F_LEN];
}

/* What's behind the listener, its phase turned (Wind Waker's) */
static void turn(s16 *s, s16 *h) {
    const s32 a = -0x7DC0, b = 0x7FFF, c = 0x7DBF, d = -0x7BC1;
    for (int i = 0; i < SUB; i++) {
        const s32 x = s[i];
        const s16 y = sat(rnd(2 * (2 * (s64)a * h[0] + (s64)b * h[1] + 2 * (s64)c * h[2] + (s64)d * h[3] - (s64)d * x)));
        h[1] = h[0]; h[0] = (s16)x;
        h[3] = h[2]; h[2] = y;
        s[i] = y;
    }
}

/* Wind Waker's bus that wobbles: played back a little slower than it comes in, then a little faster */
static void wobble(gc *g) {
    struct gc_zl *z = &g->zl;
    s16 *line = g->zl_bus + (WOBBLE - ZL_BUSES), *s = bus(g, B_A00);
    z->wob_to = z->wob_to ? SUB : 0;
    memcpy(line + z->wob_to, s, SUB * 2);
    z->wob_to ^= SUB;
    z->wob_at %= 2 * SUB;
    u32 d = 2 * SUB - z->wob_at;
    if (d >= SUB) d -= SUB;
    if (!z->wob_fast && d >= 48) z->wob_fast = 1;
    else if (z->wob_fast && d <= 16) z->wob_fast = 0;
    for (int i = 0; i < SUB; i++) {
        s[i] = line[z->wob_at];
        z->wob_frac += z->wob_fast ? 0x10200 : 0xFE00;
        z->wob_at = (z->wob_at + (z->wob_frac >> 16)) % (2 * SUB);
        z->wob_frac &= 0xFFFF;
    }
    mix(bus(g, RIGHT), s, 0x3FFF, SUB); mix(bus(g, LEFT), s, 0x3FFF, SUB);
}

static void subframe(gc *g) {
    const int old = older(g);
    struct gc_zl *z = &g->zl;
    s16 *l = bus(g, LEFT), *r = bus(g, RIGHT), *rl = bus(g, REAR_L), *rr = bus(g, REAR_R);
    s16 *f2 = bus(g, FX2), *f3 = bus(g, FX3), *e = bus(g, old ? WW_C00 : B_BE0), *c = bus(g, old ? WW_C50 : B_C40), t[SUB];
    if (!ok(z->res, 0x500) || !ok(z->adpcm, 64)) return;

    /* what went behind the listener in the last subframe, as Dolby Surround has it */
    memset(l, 0, SUB * 2); memset(r, 0, SUB * 2);
    memset(t, 0, sizeof t); mix(t, rl, 0x6784, SUB); if (old) turn(t, z->rear[0]); mix(l, t, 0x7FFF, SUB); mix(r, t, -0x47E0, SUB);
    memset(t, 0, sizeof t); mix(t, rr, 0x6784, SUB); if (old) turn(t, z->rear[1]); mix(l, t, 0x47E0, SUB); mix(r, t, -0x7FFF, SUB);
    memset(rl, 0, SUB * 2); memset(rr, 0, SUB * 2);
    memset(bus(g, B_FA0), 0, SUB * 2); memset(bus(g, B_A00), 0, SUB * 2); memset(bus(g, CENTRE), 0, SUB * 2);
    for (u32 i = 0; i < 4; i++) {
        s16 *line = bus(g, FX + i * 0x60);
        memcpy(line, line + SUB, 16);
        memset(line + 8, 0, SUB * 2);
    }
    for (int i = 0; i < 4; i++) fx_out(g, i);
    mix(f2, e, 0x7FFF, SUB); mix(f3, e, -0x47E0, SUB);
    mix(f2, c + 40, -0x47E0, 40); mix(f3, c + 40, 0x7FFF, 40);
    memset(e, 0, SUB * 2); memset(c, 0, SUB * 2);

    if (z->ch_buf && ok(z->ch_buf, 64 * VOICE))
        for (u32 gr = 0; gr < 4; gr++)
            for (u32 i = 0; i < 16; i++)
                if (z->mask[gr] & (0x8000u >> i)) run_voice(g, z->ch_buf + (gr * 16 + i) * VOICE);

    if (old) wobble(g);
    mix(l, bus(g, CENTRE), 0x5A82, SUB); mix(r, bus(g, CENTRE), 0x5A82, SUB);
    mix(r, bus(g, B_FA0), -0x8000, SUB);
    const s16 *side[2] = { l, r };
    for (int k = 0; k < 2; k++) {
        u32 to = (k ? z->buf_r : z->buf_l) + z->k * SUB * 2;
        if (!ok(to, SUB * 2)) continue;
        for (u32 n = 0; n < SUB; n++) w16(g, to + n * 2, (u16)sat((side[k][n] * (s64)z->level) >> 12));
        gc_dirty(g, pa(to), SUB * 2);
    }
    mix(f2 + 40, c, -0x47E0, 40); mix(f3 + 40, c, 0x7FFF, 40);
    for (int i = 0; i < 4; i++) fx_in(g, i);
}

void zl_reset(gc *g) {
    memset(&g->zl, 0, sizeof g->zl);
    memset(g->zl_bus, 0, sizeof g->zl_bus);
    memset(g->zl_fx, 0, sizeof g->zl_fx);
}

/* Back from another program: the tables the library set up are still in the DSP, a command is in progress no more */
void zl_resume(gc *g) { g->zl.have_cnt = g->zl.sync = g->zl.wait5 = 0; memset(g->zl.mask, 0, sizeof g->zl.mask); }

static void command(gc *g) {
    struct gc_zl *z = &g->zl;
    if (z->rel) {
        u32 gr = z->w[0] >> 16 & 3;
        z->mask[gr] = z->w[0] & 0xFFFF;
        if (gr == 3 && z->sync) {
            subframe(g);
            z->k++;
            bus_dsp_reply(g, 0xDCD10004u, 20000, 1);
            bus_dsp_reply(g, 0xF355FF00u | (z->k & 0xFF), 20000, 0);
            if (z->k >= z->subframes) { z->sync = 0; z->wait5 = 1; bus_dsp_reply(g, 0xDCD10005u, 20500, 1); }
        }
        return;
    }
    switch (z->w[0] >> 24 & 0x3F) {
    case 1:
        z->wob_at = 150;
        z->ch_buf = z->w[1]; z->res = z->w[2]; z->adpcm = z->w[3]; z->fxbuf = z->w[4];
        bus_dsp_reply(g, 0xDCD10004u, 4000, 1);
        bus_dsp_reply(g, 0xF3550000u | (z->w[0] >> 16 & 0xFFFF), 4000, 0);
        break;
    case 2:
        z->subframes = z->w[0] >> 16 & 0xFF; z->level = z->w[0] & 0xFFFF;
        z->buf_l = z->w[1]; z->buf_r = z->w[2];
        z->k = 0; z->sync = z->subframes != 0;
        if (ok(z->fxbuf, sizeof g->zl_fx))
            for (u32 i = 0; i < 64; i++) g->zl_fx[i / 16][i % 16] = r16(g, z->fxbuf + i * 2);
        break;
    default:                                            /* Wind Waker's 0x8D (the rear speakers' delay), say: done */
        bus_dsp_reply(g, 0xDCD10004u, 4000, 1);
        bus_dsp_reply(g, 0xF3550000u | (z->w[0] >> 16 & 0xFFFF), 4000, 0);
        break;
    }
}

/* A mail from the CPU while this program runs. Returns 1 if the library is now switching to another
 * program (the caller takes over the mails that follow). */
int zl_mail(gc *g, u32 m) {
    struct gc_zl *z = &g->zl;
    if (z->wait5) {
        if (m >> 16 == 0xCDD1) {
            z->wait5 = 0;
            if ((m & 0xFFFF) == 1) return 1;
        }
        return 0;
    }
    if (!z->have_cnt) {
        z->have_cnt = 1; z->n = 0; z->rel = m == 0; z->exp = m ? m : 1;
        return 0;
    }
    if (z->n < 5) z->w[z->n] = m;
    if (++z->n >= z->exp) { z->have_cnt = 0; command(g); }
    return 0;
}
