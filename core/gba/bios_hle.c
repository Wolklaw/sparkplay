/* High-level BIOS: used when no real 16K BIOS is supplied. SWIs run in C;
 * a tiny ARM stub at 0x18 dispatches IRQs to the handler at [0x03FFFFFC]. */
#define GBA_INTERNAL
#include <string.h>
#include "gba.h"

void hle_install(G *g) {
    memset(g->bios, 0, sizeof g->bios);
    static const struct { u32 addr, op; } stub[] = {
        {0x00, 0xEAFFFFFE},   /* reset: b . (never reached, boot skips the BIOS) */
        {0x08, 0xE1B0F00E},   /* swi: movs pc, lr (only used if code jumps here) */
        {0x18, 0xEA000042},   /* irq: b 0x128 */
        {0x128, 0xE92D500F},  /* stmfd sp!, {r0-r3, r12, lr} */
        {0x12C, 0xE3A00301},  /* mov r0, #0x04000000 */
        {0x130, 0xE28FE000},  /* add lr, pc, #0 */
        {0x134, 0xE510F004},  /* ldr pc, [r0, #-4] */
        {0x138, 0xE8BD500F},  /* ldmfd sp!, {r0-r3, r12, lr} */
        {0x13C, 0xE25EF004},  /* subs pc, lr, #4 */
        {0x144, 0xE55EC002},  /* ldrb r12, [lr, #-2] (open-bus value after an SWI) */
    };
    for (size_t i = 0; i < sizeof stub / sizeof *stub; i++) wr32(g->bios + stub[i].addr, stub[i].op);
}

static inline s32 smul(s32 a, s32 b) { return (s32)((u32)a * (u32)b); }

/* ───────────── math ───────────── */

static s32 arctan(s32 i, s32 *r1, s32 *r3) {
    s32 a = -(smul(i, i) >> 14);
    s32 b = (smul(0xA9, a) >> 14) + 0x390;
    b = (smul(b, a) >> 14) + 0x91C;
    b = (smul(b, a) >> 14) + 0xFB6;
    b = (smul(b, a) >> 14) + 0x16AA;
    b = (smul(b, a) >> 14) + 0x2081;
    b = (smul(b, a) >> 14) + 0x3651;
    b = (smul(b, a) >> 14) + 0xA2F9;
    if (r1) *r1 = a;
    if (r3) *r3 = b;
    return smul(i, b) >> 16;
}

static s32 sdiv(s32 a, s32 b) {
    if (b == 0) return 0;
    if (a == INT32_MIN && b == -1) return INT32_MIN;
    return a / b;
}

static s32 arctan2(s32 x, s32 y, s32 *r1) {
    if (!y) return x >= 0 ? 0 : 0x8000;
    if (!x) return y >= 0 ? 0x4000 : 0xC000;
    s32 y14 = smul(y, 16384), x14 = smul(x, 16384);
    if (y >= 0) {
        if (x >= 0) {
            if (x >= y) return arctan(sdiv(y14, x), r1, NULL);
        } else if (-x >= y) {
            return arctan(sdiv(y14, x), r1, NULL) + 0x8000;
        }
        return 0x4000 - arctan(sdiv(x14, y), r1, NULL);
    }
    if (x <= 0) {
        if (-x > -y) return arctan(sdiv(y14, x), r1, NULL) + 0x8000;
    } else if (x >= -y) {
        return arctan(sdiv(y14, x), r1, NULL) + 0x10000;
    }
    return 0xC000 - arctan(sdiv(x14, y), r1, NULL);
}

static void swi_div(G *g, s32 num, s32 den) {
    u32 *r = g->s.r;
    if (den == 0) {
        r[0] = (u32)(num < 0 ? -1 : 1);
        r[1] = (u32)num;
        r[3] = 1;
    } else if (num == INT32_MIN && den == -1) {
        r[0] = (u32)INT32_MIN;
        r[1] = 0;
        r[3] = (u32)INT32_MIN;
    } else {
        s32 q = num / den, m = num % den;
        r[0] = (u32)q;
        r[1] = (u32)m;
        r[3] = (u32)(q < 0 ? -q : q);
    }
}

static u32 isqrt(u32 v) {
    u32 res = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= res + bit) { v -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}

/* 2^x without libm */
static double exp2_d(double x) {
    int n = (int)x;
    if ((double)n > x) n--;
    double f = (x - n) * 0.69314718055994530942;
    double term = 1.0, sum = 1.0;
    for (int k = 1; k < 20; k++) { term *= f / k; sum += term; }
    while (n > 0) { sum *= 2.0; n--; }
    while (n < 0) { sum *= 0.5; n++; }
    return sum;
}

/* ───────────── affine ───────────── */

static void bg_affine_set(G *g, u32 src, u32 dst, u32 n) {
    for (u32 i = 0; i < n; i++, src += 20, dst += 16) {
        s32 ox = (s32)bus_read32(g, src), oy = (s32)bus_read32(g, src + 4);
        s32 cx = (s16)bus_read16(g, src + 8), cy = (s16)bus_read16(g, src + 10);
        s32 sx = (s16)bus_read16(g, src + 12), sy = (s16)bus_read16(g, src + 14);
        u32 ang = bus_read16(g, src + 16) >> 8;
        s32 sn = g->sine[ang], cs = g->sine[(ang + 64) & 255];
        s32 pa = smul(cs, sx) >> 14, pb = -(smul(sn, sx) >> 14);
        s32 pc = smul(sn, sy) >> 14, pd = smul(cs, sy) >> 14;
        bus_write16(g, dst, (u16)pa);
        bus_write16(g, dst + 2, (u16)pb);
        bus_write16(g, dst + 4, (u16)pc);
        bus_write16(g, dst + 6, (u16)pd);
        bus_write32(g, dst + 8, (u32)(ox - (smul(pa, cx) + smul(pb, cy))));
        bus_write32(g, dst + 12, (u32)(oy - (smul(pc, cx) + smul(pd, cy))));
    }
}

static void obj_affine_set(G *g, u32 src, u32 dst, u32 n, u32 off) {
    for (u32 i = 0; i < n; i++, src += 8) {
        s32 sx = (s16)bus_read16(g, src), sy = (s16)bus_read16(g, src + 2);
        u32 ang = bus_read16(g, src + 4) >> 8;
        s32 sn = g->sine[ang], cs = g->sine[(ang + 64) & 255];
        bus_write16(g, dst, (u16)(smul(cs, sx) >> 14));
        bus_write16(g, dst + off, (u16)(-(smul(sn, sx) >> 14)));
        bus_write16(g, dst + 2 * off, (u16)(smul(sn, sy) >> 14));
        bus_write16(g, dst + 3 * off, (u16)(smul(cs, sy) >> 14));
        dst += 4 * off;
    }
}

/* ───────────── memory copy ───────────── */

static void cpu_set(G *g, u32 src, u32 dst, u32 ctrl) {
    u32 count = ctrl & 0x1FFFFF;
    int fill = (ctrl >> 24) & 1;
    if ((src & 0x0E000000) == 0) return;
    if (ctrl & (1u << 26)) {
        src &= ~3u; dst &= ~3u;
        u32 v = bus_read32(g, src);
        for (u32 i = 0; i < count; i++) {
            if (!fill) v = bus_read32(g, src + 4 * i);
            bus_write32(g, dst + 4 * i, v);
        }
    } else {
        src &= ~1u; dst &= ~1u;
        u16 v = bus_read16(g, src);
        for (u32 i = 0; i < count; i++) {
            if (!fill) v = bus_read16(g, src + 2 * i);
            bus_write16(g, dst + 2 * i, v);
        }
    }
    g->s.now += 2 * (u64)count;
}

static void cpu_fast_set(G *g, u32 src, u32 dst, u32 ctrl) {
    u32 count = ((ctrl & 0x1FFFFF) + 7) & ~7u;
    int fill = (ctrl >> 24) & 1;
    if ((src & 0x0E000000) == 0) return;
    src &= ~3u; dst &= ~3u;
    u32 v = bus_read32(g, src);
    for (u32 i = 0; i < count; i++) {
        if (!fill) v = bus_read32(g, src + 4 * i);
        bus_write32(g, dst + 4 * i, v);
    }
    g->s.now += (u64)count;
}

/* ───────────── decompression ───────────── */

typedef struct { u32 dst; int vram; u8 pending; } sink;

static void sink_put(G *g, sink *k, u8 b) {
    if (!k->vram) { bus_write8(g, k->dst++, b); return; }
    if (k->dst & 1) bus_write16(g, k->dst - 1, (u16)(k->pending | b << 8));
    else k->pending = b;
    k->dst++;
}

static u8 sink_get(G *g, sink *k, u32 addr) {
    if (k->vram && (k->dst & 1) && addr == k->dst - 1) return k->pending;
    return bus_read8(g, addr);
}

static void lz77(G *g, u32 src, u32 dst, int vram) {
    u32 hdr = bus_read32(g, src);
    u32 size = hdr >> 8, out = 0;
    src += 4;
    sink k = {dst, vram, 0};
    while (out < size) {
        u8 flags = bus_read8(g, src++);
        for (int b = 7; b >= 0 && out < size; b--) {
            if (flags & (1 << b)) {
                u8 b0 = bus_read8(g, src), b1 = bus_read8(g, src + 1);
                src += 2;
                u32 disp = (u32)((b0 & 0xF) << 8 | b1) + 1;
                int len = (b0 >> 4) + 3;
                for (int j = 0; j < len && out < size; j++, out++)
                    sink_put(g, &k, sink_get(g, &k, k.dst - disp));
            } else {
                sink_put(g, &k, bus_read8(g, src++));
                out++;
            }
        }
    }
    g->s.now += 4 * (u64)size;
}

static void rl(G *g, u32 src, u32 dst, int vram) {
    u32 hdr = bus_read32(g, src);
    u32 size = hdr >> 8, out = 0;
    src += 4;
    sink k = {dst, vram, 0};
    while (out < size) {
        u8 f = bus_read8(g, src++);
        if (f & 0x80) {
            int len = (f & 0x7F) + 3;
            u8 b = bus_read8(g, src++);
            for (int j = 0; j < len && out < size; j++, out++) sink_put(g, &k, b);
        } else {
            int len = (f & 0x7F) + 1;
            for (int j = 0; j < len && out < size; j++, out++) sink_put(g, &k, bus_read8(g, src++));
        }
    }
    g->s.now += 3 * (u64)size;
}

static void huff(G *g, u32 src, u32 dst) {
    u32 hdr = bus_read32(g, src);
    u32 size = hdr >> 8;
    int symbits = hdr & 15;
    if (symbits != 4 && symbits != 8) symbits = 8;
    u32 tree = src + 5;
    u32 data = src + 4 + ((u32)bus_read8(g, src + 4) + 1) * 2;
    u32 naddr = tree;
    u8 node = bus_read8(g, naddr);
    u32 word = 0, written = 0;
    int bits = 0;
    dst &= ~3u;
    while (written < size) {
        u32 in = bus_read32(g, data);
        data += 4;
        for (int b = 31; b >= 0 && written < size; b--) {
            int bit = (in >> b) & 1;
            u32 next = (naddr & ~1u) + (u32)(node & 0x3F) * 2 + 2 + (u32)bit;
            int leaf = bit ? (node & 0x40) : (node & 0x80);
            if (leaf) {
                word |= (u32)(bus_read8(g, next) & ((1 << symbits) - 1)) << bits;
                bits += symbits;
                naddr = tree;
                node = bus_read8(g, naddr);
                if (bits == 32) {
                    bus_write32(g, dst, word);
                    dst += 4;
                    written += 4;
                    word = 0;
                    bits = 0;
                }
            } else {
                naddr = next;
                node = bus_read8(g, naddr);
            }
        }
        if (data - src > 0x1000000) break;   /* corrupt stream guard */
    }
    g->s.now += 8 * (u64)size;
}

static void diff8(G *g, u32 src, u32 dst, int vram) {
    u32 size = bus_read32(g, src) >> 8;
    src += 4;
    sink k = {dst, vram, 0};
    u8 v = 0;
    for (u32 i = 0; i < size; i++) {
        v = (u8)(v + bus_read8(g, src + i));
        sink_put(g, &k, v);
    }
}

static void diff16(G *g, u32 src, u32 dst) {
    u32 size = bus_read32(g, src) >> 8;
    src += 4;
    u16 v = 0;
    for (u32 i = 0; i + 1 < size + 1 && i < size; i += 2) {
        v = (u16)(v + bus_read16(g, src + i));
        bus_write16(g, dst + i, v);
    }
}

static void bit_unpack(G *g, u32 src, u32 dst, u32 info) {
    u32 len = bus_read16(g, info);
    int sw = bus_read8(g, info + 2), dw = bus_read8(g, info + 3);
    u32 off = bus_read32(g, info + 4);
    int zero = (off >> 31) & 1;
    off &= 0x7FFFFFFF;
    if (sw != 1 && sw != 2 && sw != 4 && sw != 8) return;
    if (dw != 1 && dw != 2 && dw != 4 && dw != 8 && dw != 16 && dw != 32) return;
    u32 word = 0;
    int bits = 0;
    dst &= ~3u;
    for (u32 i = 0; i < len; i++) {
        u8 b = bus_read8(g, src + i);
        for (int s = 0; s < 8; s += sw) {
            u32 v = (b >> s) & ((1u << sw) - 1);
            if (v || zero) v += off;
            if (dw < 32) v &= (1u << dw) - 1;
            word |= v << bits;
            bits += dw;
            if (bits >= 32) {
                bus_write32(g, dst, word);
                dst += 4;
                word = 0;
                bits = 0;
            }
        }
    }
}

/* ───────────── resets ───────────── */

static void register_ram_reset(G *g, u32 f) {
    gba_state *s = &g->s;
    io_write16(g, 0x000, 0x80);
    if (f & 0x01) memset(s->ewram, 0, sizeof s->ewram);
    if (f & 0x02) memset(s->iwram, 0, 0x7E00);
    if (f & 0x04) memset(s->pram, 0, sizeof s->pram);
    if (f & 0x08) memset(s->vram, 0, sizeof s->vram);
    if (f & 0x10) memset(s->oam, 0, sizeof s->oam);
    if (f & 0x20) {
        for (u32 o = 0x120; o < 0x130; o += 2) IO(o) = 0;
        IO(0x134) = 0x8000;
        for (u32 o = 0x140; o < 0x15A; o += 2) IO(o) = 0;
    }
    if (f & 0x40) {
        io_write16(g, 0x84, 0);
        io_write16(g, 0x84, 0x80);
        for (u32 o = 0x60; o < 0x82; o += 2) io_write16(g, o, 0);
        io_write16(g, 0x82, 0x8800);
        io_write16(g, 0x82, 0);
        io_write16(g, 0x84, 0);
        for (int b = 0; b < 2; b++) memset(s->apu.wave[b], 0, 16);
        IO(0x88) = 0x200;
    }
    if (f & 0x80) {
        for (u32 o = 0x002; o < 0x060; o += 2) io_write16(g, o, 0);
        IO(0x020) = IO(0x026) = IO(0x030) = IO(0x036) = 0x100;
        for (u32 o = 0xB0; o < 0xE0; o += 2) io_write16(g, o, 0);
        for (u32 o = 0x100; o < 0x110; o += 2) io_write16(g, o, 0);
        IO(0x200) = IO(0x202) = IO(0x204) = IO(0x208) = 0;
        bus_update_waitstates(g);
        gba_update_irq(g);
    }
}

static void soft_reset(G *g) {
    gba_state *s = &g->s;
    u8 flag = s->iwram[0x7FFA];
    memset(s->iwram + 0x7E00, 0, 0x200);
    cpu_set_mode(g, M_SVC);
    s->r[13] = 0x03007FE0; s->r[14] = 0; s->spsr = 0;
    cpu_set_mode(g, M_IRQ);
    s->r[13] = 0x03007FA0; s->r[14] = 0; s->spsr = 0;
    cpu_set_mode(g, M_SYS);
    s->r[13] = 0x03007F00;
    for (int i = 0; i < 13; i++) s->r[i] = 0;
    s->r[14] = 0;
    s->cpsr = M_SYS;
    cpu_branch(g, flag ? 0x02000000 : 0x08000000);
}

/* ───────────── dispatcher ───────────── */

static void intr_wait(G *g, int discard, u16 flags) {
    gba_state *s = &g->s;
    u16 chk = rd16(s->iwram + 0x7FF8);
    if (discard) { chk &= (u16)~flags; wr16(s->iwram + 0x7FF8, chk); }
    else if (chk & flags) {
        wr16(s->iwram + 0x7FF8, (u16)(chk & ~flags));
        return;
    }
    IO(0x208) = 1;
    gba_update_irq(g);
    s->halted = 1;
    /* re-run this SWI after the interrupt, with r0 = 0 so it only checks the flags */
    s->r[0] = 0;
    s->r[1] = flags;
    s->pc = s->exec;
    s->branched = 1;
}

void hle_swi(G *g, u32 num) {
    gba_state *s = &g->s;
    u32 *r = s->r;
    s->now += 20;
    switch (num) {
    case 0x00: soft_reset(g); break;
    case 0x01: register_ram_reset(g, r[0]); break;
    case 0x02: s->halted = 1; break;
    case 0x03: s->halted = 2; break;
    case 0x04: intr_wait(g, r[0] != 0, (u16)r[1]); break;
    case 0x05: intr_wait(g, 1, 1); break;
    case 0x06: swi_div(g, (s32)r[0], (s32)r[1]); s->now += 40; break;
    case 0x07: swi_div(g, (s32)r[1], (s32)r[0]); s->now += 40; break;
    case 0x08: r[0] = isqrt(r[0]); s->now += 40; break;
    case 0x09: {
        s32 a, b;
        r[0] = (u32)arctan((s32)r[0], &a, &b);
        r[1] = (u32)a;
        r[3] = (u32)b;
        break;
    }
    case 0x0A: {
        s32 a = (s32)r[1];
        r[0] = (u16)arctan2((s32)r[0], (s32)r[1], &a);
        r[1] = (u32)a;
        r[3] = 0x170;
        break;
    }
    case 0x0B: cpu_set(g, r[0], r[1], r[2]); break;
    case 0x0C: cpu_fast_set(g, r[0], r[1], r[2]); break;
    case 0x0D: r[0] = 0xBAAE187F; r[1] = 1; r[3] = 0x4000; break;
    case 0x0E: bg_affine_set(g, r[0], r[1], r[2]); break;
    case 0x0F: obj_affine_set(g, r[0], r[1], r[2], r[3]); break;
    case 0x10: bit_unpack(g, r[0], r[1], r[2]); break;
    case 0x11: lz77(g, r[0], r[1], 0); break;
    case 0x12: lz77(g, r[0], r[1], 1); break;
    case 0x13: huff(g, r[0], r[1]); break;
    case 0x14: rl(g, r[0], r[1], 0); break;
    case 0x15: rl(g, r[0], r[1], 1); break;
    case 0x16: diff8(g, r[0], r[1], 0); break;
    case 0x17: diff8(g, r[0], r[1], 1); break;
    case 0x18: diff16(g, r[0], r[1]); break;
    case 0x19: IO(0x88) = (u16)((IO(0x88) & ~0x3FF) | (r[0] ? 0x200 : 0)); break;
    case 0x1F: {
        double freq = (double)bus_read32(g, r[0] + 4);
        double e = (180.0 - (double)r[1] - (double)r[2] / 256.0) / 12.0;
        double v = freq / exp2_d(e);
        r[0] = v <= 0 ? 0 : v >= 4294967295.0 ? 0xFFFFFFFFu : (u32)v;
        break;
    }
    default:
        /* 0x1A-0x1E and 0x20-0x2A: sound driver calls, no-ops here */
        break;
    }
    s->bios_last = 0xE3A02004;
}
