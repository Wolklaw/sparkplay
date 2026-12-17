/* The AX audio microcode, high level. A game that mixes its sound with the DSP sends, every 5 ms
 * (160 samples at 32 kHz), the address of a command list. The DSP walks the list: it plays every
 * voice in the voice parameter blocks (PBs) into mix buffers, passes the aux buffers to the CPU
 * and back, and writes the result for the AI DMA. This does the same work on the CPU, at the
 * moment the list arrives, and leaves the output where the list says.
 *
 * What is known comes from reading the games' own data (command lists and PBs in RAM), not
 * from the microcode: see the notes on each part. GC_TRACE_AX=1 logs the first command lists
 * and each frame's voice count and peak level. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gc.h"

#define AX_FRAME 160                                    /* samples per frame at 32 kHz */
#define AX_SLICE 32                                     /* a PB's updates come once per slice: 5 per frame */

/* Words of a PB (96 of them, 16 bits each) */
enum {
    PB_NEXT = 0, PB_SELF = 2, PB_SRCSEL = 4, PB_MIXCTRL = 6, PB_STATE = 7,
    PB_MIX = 9,        /* 9 volume/ramp pairs: L R auxA-L auxA-R auxB-L auxB-R auxB-S S auxA-S */
    PB_UPD = 34,       /* updNum[5], then the address of the update list */
    PB_VE = 50,        /* the envelope: volume, delta */
    PB_LOOPFLAG = 55, PB_FORMAT = 56, PB_LOOP = 57, PB_END = 59, PB_CUR = 61,
    PB_COEF = 63, PB_GAIN = 79, PB_PS = 80, PB_YN1 = 81, PB_YN2 = 82,
    PB_RATIO = 83, PB_FRAC = 85, PB_HIST = 86,
    PB_LOOP_PS = 90, PB_LOOP_YN1 = 91, PB_LOOP_YN2 = 92,
    PB_WORDS = 96
};
enum { FMT_ADPCM = 0, FMT_PCM8 = 9, FMT_PCM16 = 10 };

/* the mix buses: [0] main, [1] aux A, [2] aux B; each left, right, surround */
typedef struct { s32 ch[3][AX_FRAME]; } ax_bus;

typedef struct {
    gc *g;
    u16 w[PB_WORDS];
    u32 addr;                                           /* the PB's address in MEM1 */
    int ended;
} ax_voice;

static u32 mem_ok(const gc *g, u32 a, u32 n) { return (u64)a + n <= MEM1_SIZE; }

static void log_once(gc *g, u32 bit, const char *fmt, u32 a, u32 b) {
    if (g->dsp.ax_unk & bit) return;
    g->dsp.ax_unk |= bit;
    gc_log(g, fmt, a, b);
}

/* ── one sample out of ARAM, and where the voice's cursor goes next ── */

static u32 get32(const u16 *w) { return (u32)w[0] << 16 | w[1]; }
static void put32(u16 *w, u32 v) { w[0] = (u16)(v >> 16); w[1] = (u16)v; }

static s16 clamp16(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (s16)v; }

/* The voice has played past its end address: loop, or stop. Addresses count nibbles for
 * ADPCM and samples for PCM. */
static void v_wrap(ax_voice *v, u32 *cur, int adpcm) {
    if (v->w[PB_LOOPFLAG]) {
        *cur = get32(&v->w[PB_LOOP]);
        if (adpcm) {
            v->w[PB_PS] = v->w[PB_LOOP_PS];
            v->w[PB_YN1] = v->w[PB_LOOP_YN1];
            v->w[PB_YN2] = v->w[PB_LOOP_YN2];
        }
    } else {
        v->ended = 1;
    }
}

static s16 v_next(ax_voice *v) {
    gc *g = v->g;
    u32 cur = get32(&v->w[PB_CUR]), end = get32(&v->w[PB_END]);
    u32 fmt = v->w[PB_FORMAT];
    s16 out = 0;
    if (fmt == FMT_ADPCM) {
        if (cur > end) { v_wrap(v, &cur, 1); if (v->ended) { put32(&v->w[PB_CUR], cur); return 0; } }
        if ((cur & 15) == 0) { v->w[PB_PS] = g->aram[(cur >> 1) & (ARAM_SIZE - 1)]; cur += 2; }
        u32 byte = g->aram[(cur >> 1) & (ARAM_SIZE - 1)];
        int nib = (cur & 1) ? (int)(byte & 15) : (int)(byte >> 4);
        if (nib >= 8) nib -= 16;
        u32 ps = v->w[PB_PS];
        u32 pred = (ps >> 4) & 7, scale = ps & 15;
        s32 c0 = (s16)v->w[PB_COEF + pred * 2], c1 = (s16)v->w[PB_COEF + pred * 2 + 1];
        s32 y1 = (s16)v->w[PB_YN1], y2 = (s16)v->w[PB_YN2];
        s32 x = (s32)(((int64_t)nib * (1 << scale) * 2048 + 1024 + (int64_t)c0 * y1 + (int64_t)c1 * y2) >> 11);
        out = clamp16(x);
        v->w[PB_YN2] = (u16)y1;
        v->w[PB_YN1] = (u16)out;
        cur++;
    } else if (fmt == FMT_PCM16 || fmt == FMT_PCM8) {
        if (cur > end) { v_wrap(v, &cur, 0); if (v->ended) { put32(&v->w[PB_CUR], cur); return 0; } }
        if (fmt == FMT_PCM16) out = (s16)be16(g->aram + ((cur * 2) & (ARAM_SIZE - 1)));
        else out = (s16)((s8)g->aram[cur & (ARAM_SIZE - 1)] * 256);
        if (v->w[PB_GAIN]) out = clamp16((s32)out * v->w[PB_GAIN] >> 11);
        cur++;
    } else {
        log_once(g, 1u << 31, "AX: voice sample format %u not played (%u)", fmt, 0);
        v->ended = 1;
    }
    put32(&v->w[PB_CUR], cur);
    return out;
}

/* ── one voice, one frame ── */

static void v_update(ax_voice *v, u32 *upd, int slice) {
    gc *g = v->g;
    u32 n = v->w[PB_UPD + slice];
    for (u32 i = 0; i < n; i++, *upd += 4) {
        if (!mem_ok(g, *upd, 4)) return;
        u32 off = be16(g->mem1 + *upd), val = be16(g->mem1 + *upd + 2);
        if (off < PB_WORDS) v->w[off] = (u16)val;
    }
}

static void v_run(gc *g, u32 pb, ax_bus *bus) {
    ax_voice v;
    v.g = g; v.addr = pb; v.ended = 0;
    for (int i = 0; i < PB_WORDS; i++) v.w[i] = be16(g->mem1 + pb + (u32)i * 2);
    u32 upd = get32(&v.w[PB_UPD + 5]) & 0x01FFFFFF;

    /* volumes, kept with room above 1.0 (0x8000) and ramped per sample */
    s32 mv[9], md[9];
    s32 ve = v.w[PB_VE], ved;
    ved = (s16)v.w[PB_VE + 1];
    for (int i = 0; i < 9; i++) { mv[i] = v.w[PB_MIX + i * 2]; md[i] = (s16)v.w[PB_MIX + i * 2 + 1]; }

    u32 ratio;
    for (int s = 0; s < AX_FRAME / AX_SLICE; s++) {
        v_update(&v, &upd, s);
        if (s == 0 || v.w[PB_UPD + s]) {                /* an update may have set new volumes or a new pitch */
            ve = v.w[PB_VE]; ved = (s16)v.w[PB_VE + 1];
            for (int i = 0; i < 9; i++) { mv[i] = v.w[PB_MIX + i * 2]; md[i] = (s16)v.w[PB_MIX + i * 2 + 1]; }
        }
        if (v.w[PB_STATE] != 1 || v.ended) break;
        ratio = get32(&v.w[PB_RATIO]);
        if (v.w[PB_SRCSEL] == 2) ratio = 0x10000;       /* no sample-rate conversion */
        u32 frac = v.w[PB_FRAC];
        s32 h2 = (s16)v.w[PB_HIST + 2], h3 = (s16)v.w[PB_HIST + 3];
        for (int i = 0; i < AX_SLICE; i++) {
            /* linear interpolation between the two newest samples; the cursor moves by the ratio */
            s32 smp = h2 + (((h3 - h2) * (s32)frac) >> 16);
            frac += ratio;
            while (frac >= 0x10000 && !v.ended) {
                frac -= 0x10000;
                h2 = h3;
                h3 = v_next(&v);
            }
            if (v.ended) { smp = 0; frac = 0; }
            int o = s * AX_SLICE + i;
            s32 e = (smp * ve) >> 15;
            if (e) {
                static const u8 bus_of[9] = { 0, 0, 1, 1, 2, 2, 2, 0, 1 };      /* mix index -> bus */
                static const u8 ch_of[9] = { 0, 1, 0, 1, 0, 1, 2, 2, 2 };       /* ... and its channel */
                for (int k = 0; k < 9; k++) if (mv[k]) bus[bus_of[k]].ch[ch_of[k]][o] += (e * mv[k]) >> 15;
            }
            ve += ved; if (ve < 0) ve = 0; else if (ve > 0xFFFF) ve = 0xFFFF;
            for (int k = 0; k < 9; k++) {
                if (md[k]) { mv[k] += md[k]; if (mv[k] < 0) mv[k] = 0; else if (mv[k] > 0xFFFF) mv[k] = 0xFFFF; }
            }
        }
        v.w[PB_HIST + 0] = (u16)(s16)h2;                /* the history as the SRC left it */
        v.w[PB_HIST + 1] = (u16)(s16)h2;
        v.w[PB_HIST + 2] = (u16)(s16)h2;
        v.w[PB_HIST + 3] = (u16)(s16)h3;
        v.w[PB_FRAC] = (u16)frac;
    }
    if (v.ended) v.w[PB_STATE] = 0;

    /* what the DSP owns goes back: the cursor, the history, the envelope and the volumes */
    for (int i = 0; i < 9; i++) { v.w[PB_MIX + i * 2] = (u16)mv[i]; }
    v.w[PB_VE] = (u16)ve;
    for (int i = 0; i < 5; i++) v.w[PB_UPD + i] = 0;
    static const u8 own[] = { PB_STATE, PB_VE, PB_CUR, PB_CUR + 1, PB_PS, PB_YN1, PB_YN2, PB_FRAC,
                              PB_HIST, PB_HIST + 1, PB_HIST + 2, PB_HIST + 3, PB_LOOP_PS };
    for (unsigned i = 0; i < sizeof own; i++) wbe16(g->mem1 + pb + (u32)own[i] * 2, v.w[own[i]]);
    for (int i = 0; i < 9; i++) wbe16(g->mem1 + pb + (u32)(PB_MIX + i * 2) * 2, v.w[PB_MIX + i * 2]);
    for (int i = 0; i < 5; i++) wbe16(g->mem1 + pb + (u32)(PB_UPD + i) * 2, 0);
    gc_dirty(g, pb, PB_WORDS * 2);
}

/* ── the aux buses go to the CPU's effects and come back ── */

static void aux_upload(gc *g, u32 a, const ax_bus *bus, int which) {
    a &= 0x01FFFFFF;
    if (!mem_ok(g, a, 3 * AX_FRAME * 4)) return;
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < AX_FRAME; i++) wbe32(g->mem1 + a + (u32)(c * AX_FRAME + i) * 4, (u32)bus[which].ch[c][i]);
    gc_dirty(g, a, 3 * AX_FRAME * 4);
}

static void aux_download(gc *g, u32 a, ax_bus *main) {
    a &= 0x01FFFFFF;
    if (!mem_ok(g, a, 3 * AX_FRAME * 4)) return;
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < AX_FRAME; i++) main->ch[c][i] += (s32)be32(g->mem1 + a + (u32)(c * AX_FRAME + i) * 4);
}

/* ── the command list ── */

void ax_frame(gc *g, u32 addr, u32 len) {
    static int traced;
    addr &= 0x01FFFFFF;
    if (!mem_ok(g, addr, len * 2) || !len) return;
    if (getenv("GC_TRACE_AX") && traced < 8) {
        char b[512]; int k = 0;
        for (u32 i = 0; i < len && i < 64 && k < 480; i++) k += snprintf(b + k, sizeof b - (size_t)k, "%04X ", be16(g->mem1 + addr + i * 2));
        gc_log(g, "AX: list %08X len %u: %s", addr, len, b);
        traced++;
    }
    static ax_bus bus[3];
    memset(bus, 0, sizeof bus);
    u32 pbs = 0;
    int voices = 0;
    const u8 *p = g->mem1 + addr;
    for (u32 i = 0; i < len;) {
        u32 cmd = be16(p + i * 2);
        u32 a1 = i + 2 < len ? be32(p + (i + 1) * 2) : 0, a2 = i + 4 < len ? be32(p + (i + 3) * 2) : 0;
        if (cmd == 0xF) break;
        switch (cmd) {
        case 0x0: i += 3; break;                        /* the address of the DSP's setup block: nothing in it matters here */
        case 0x7: i += 3; break;                        /* an address of the final mix; unused */
        case 0x12:                                      /* Ocarina of Time's lists: an opcode and one 16-bit value, 0x8000 there (a unity
                                                           volume, by the look of it); not emulated */
            log_once(g, 1u << 19, "AX: command %u (one 16-bit value) is skipped, not emulated", cmd, 0);
            i += 2;
            break;
        case 0xA:                                       /* an opcode and an address, as in Colosseum's lists; not emulated */
            log_once(g, 1u << 20, "AX: command %u (an address in a list) is skipped, not emulated", cmd, 0);
            i += 3;
            break;
        case 0x6: case 0x9: case 0x11:                  /* Pokemon Colosseum's lists: each is an opcode and one address (their
                                                           meaning isn't known; the lists line up on 0xE and 0xF with 3 words each) */
            log_once(g, 1u << (16 + (cmd == 6 ? 0 : cmd == 9 ? 1 : 2)), "AX: command %u (an address in a list) is skipped, not emulated", cmd, 0);
            i += 3;
            break;
        case 0x2: pbs = a1; i += 3; break;              /* the first voice's PB */
        case 0x3: {                                     /* play every voice */
            u32 pb = pbs & 0x01FFFFFF;
            for (int n = 0; pb && n < 256 && mem_ok(g, pb, PB_WORDS * 2); n++) {
                if (be16(g->mem1 + pb + PB_STATE * 2) == 1) { v_run(g, pb, bus); voices++; }
                pb = get32((u16[2]){ be16(g->mem1 + pb), be16(g->mem1 + pb + 2) }) & 0x01FFFFFF;
            }
            i += 1;
            break;
        }
        case 0x4: case 0x5: {                           /* an aux bus: what the CPU made of last frame's comes in, this frame's goes out */
            int w = cmd == 4 ? 1 : 2;
            aux_download(g, a1, &bus[0]);
            aux_upload(g, a2, bus, w);
            i += 5;
            break;
        }
        case 0xE: {                                     /* the result, as 16-bit stereo for the AI DMA */
            u32 o = a2 & 0x01FFFFFF;
            if (mem_ok(g, o, AX_FRAME * 4)) {
                for (int s = 0; s < AX_FRAME; s++) {
                    wbe16(g->mem1 + o + (u32)s * 4, (u16)clamp16(bus[0].ch[0][s]));
                    wbe16(g->mem1 + o + (u32)s * 4 + 2, (u16)clamp16(bus[0].ch[1][s]));
                }
                gc_dirty(g, o, AX_FRAME * 4);
            }
            (void)a1;
            i += 5;
            break;
        }
        default:
            log_once(g, 1u << (cmd & 15), "AX: command %u in a list isn't known (word %u): the rest of the list is skipped", cmd, i);
            i = len;
            break;
        }
    }
    if (getenv("GC_TRACE_AX")) {
        int pk = 0;
        for (int s = 0; s < AX_FRAME; s++) for (int c = 0; c < 2; c++) { int v = abs(bus[0].ch[c][s]); if (v > pk) pk = v; }
        static int fr;
        if (fr++ % 50 == 0) gc_log(g, "AX: frame %d: %d voices, main peak %d", fr, voices, pk);
    }
}
