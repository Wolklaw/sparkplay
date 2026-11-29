/* SM83 CPU. Every memory access costs one M-cycle (gb_tick, then the access), and each
 * internal delay is an explicit gb_tick, so instruction and memory timing match hardware. */
#include "gb_int.h"

#define S (g->s)
#define FZ 0x80
#define FN 0x40
#define FH 0x20
#define FC 0x10

static inline uint8_t rd(gb_core *g, uint16_t a) { gb_tick(g); return gb_bus_read(g, a); }
static inline void wr(gb_core *g, uint16_t a, uint8_t v) { gb_tick(g); gb_bus_write(g, a, v); }
static inline void idle(gb_core *g) { gb_tick(g); }
static inline uint8_t imm8(gb_core *g) { return rd(g, S.pc++); }
static inline uint16_t imm16(gb_core *g) { uint8_t lo = imm8(g); return lo | (imm8(g) << 8); }

static inline uint16_t BC(gb_core *g) { return (S.b << 8) | S.c; }
static inline uint16_t DE(gb_core *g) { return (S.d << 8) | S.e; }
static inline uint16_t HL(gb_core *g) { return (S.h << 8) | S.l; }
static inline void setBC(gb_core *g, uint16_t v) { S.b = v >> 8; S.c = v; }
static inline void setDE(gb_core *g, uint16_t v) { S.d = v >> 8; S.e = v; }
static inline void setHL(gb_core *g, uint16_t v) { S.h = v >> 8; S.l = v; }

static uint16_t get_rr(gb_core *g, int i)  /* BC DE HL SP */
{
    switch (i) { case 0: return BC(g); case 1: return DE(g); case 2: return HL(g); default: return S.sp; }
}
static void set_rr(gb_core *g, int i, uint16_t v)
{
    switch (i) { case 0: setBC(g, v); break; case 1: setDE(g, v); break; case 2: setHL(g, v); break; default: S.sp = v; }
}

static uint8_t get_r(gb_core *g, int i)   /* B C D E H L (HL) A */
{
    switch (i) {
    case 0: return S.b; case 1: return S.c; case 2: return S.d; case 3: return S.e;
    case 4: return S.h; case 5: return S.l; case 6: return rd(g, HL(g)); default: return S.a;
    }
}
static void set_r(gb_core *g, int i, uint8_t v)
{
    switch (i) {
    case 0: S.b = v; break; case 1: S.c = v; break; case 2: S.d = v; break; case 3: S.e = v; break;
    case 4: S.h = v; break; case 5: S.l = v; break; case 6: wr(g, HL(g), v); break; default: S.a = v;
    }
}

static void push16(gb_core *g, uint16_t v)
{
    wr(g, --S.sp, v >> 8);
    wr(g, --S.sp, v & 0xFF);
}
static uint16_t pop16(gb_core *g)
{
    uint8_t lo = rd(g, S.sp++);
    return lo | (rd(g, S.sp++) << 8);
}

static int cond(gb_core *g, int cc)
{
    switch (cc) {
    case 0: return !(S.f & FZ); case 1: return (S.f & FZ) != 0;
    case 2: return !(S.f & FC); default: return (S.f & FC) != 0;
    }
}

static void alu(gb_core *g, int op, uint8_t v)
{
    uint8_t a = S.a, c = (S.f & FC) ? 1 : 0;
    unsigned r;
    switch (op) {
    case 0: /* ADD */
        r = a + v;
        S.f = ((r & 0xFF) ? 0 : FZ) | (((a & 0xF) + (v & 0xF)) > 0xF ? FH : 0) | (r > 0xFF ? FC : 0);
        S.a = r; break;
    case 1: /* ADC */
        r = a + v + c;
        S.f = ((r & 0xFF) ? 0 : FZ) | (((a & 0xF) + (v & 0xF) + c) > 0xF ? FH : 0) | (r > 0xFF ? FC : 0);
        S.a = r; break;
    case 2: /* SUB */
        r = a - v;
        S.f = FN | ((r & 0xFF) ? 0 : FZ) | ((a & 0xF) < (v & 0xF) ? FH : 0) | (a < v ? FC : 0);
        S.a = r; break;
    case 3: /* SBC */
        r = a - v - c;
        S.f = FN | ((r & 0xFF) ? 0 : FZ) | ((a & 0xF) < (v & 0xF) + c ? FH : 0) | (a < v + c ? FC : 0);
        S.a = r; break;
    case 4: S.a &= v; S.f = (S.a ? 0 : FZ) | FH; break;
    case 5: S.a ^= v; S.f = S.a ? 0 : FZ; break;
    case 6: S.a |= v; S.f = S.a ? 0 : FZ; break;
    default: /* CP */
        r = a - v;
        S.f = FN | ((r & 0xFF) ? 0 : FZ) | ((a & 0xF) < (v & 0xF) ? FH : 0) | (a < v ? FC : 0);
    }
}

static void cb_op(gb_core *g)
{
    uint8_t op = imm8(g);
    int r = op & 7, bit = (op >> 3) & 7;
    uint8_t v = get_r(g, r), c;
    switch (op >> 6) {
    case 1: /* BIT: no write back */
        S.f = (S.f & FC) | FH | ((v >> bit) & 1 ? 0 : FZ);
        return;
    case 2: set_r(g, r, v & ~(1 << bit)); return;
    case 3: set_r(g, r, v | (1 << bit)); return;
    }
    switch (bit) {
    case 0: c = v >> 7; v = (v << 1) | c; break;                       /* RLC */
    case 1: c = v & 1; v = (v >> 1) | (c << 7); break;                 /* RRC */
    case 2: c = v >> 7; v = (v << 1) | ((S.f & FC) ? 1 : 0); break;    /* RL */
    case 3: c = v & 1; v = (v >> 1) | ((S.f & FC) ? 0x80 : 0); break;  /* RR */
    case 4: c = v >> 7; v <<= 1; break;                                /* SLA */
    case 5: c = v & 1; v = (v >> 1) | (v & 0x80); break;               /* SRA */
    case 6: c = 0; v = (v << 4) | (v >> 4); break;                     /* SWAP */
    default: c = v & 1; v >>= 1; break;                                /* SRL */
    }
    S.f = (v ? 0 : FZ) | (c ? FC : 0);
    set_r(g, r, v);
}

static void service_interrupt(gb_core *g)
{
    idle(g);
    idle(g);
    wr(g, --S.sp, S.pc >> 8);
    /* The vector is picked after the high byte is pushed: a push onto IE can cancel it. */
    uint8_t pending = S.ie & S.io[0x0F] & 0x1F;
    wr(g, --S.sp, S.pc & 0xFF);
    S.ime = 0;
    if (!pending) {
        S.pc = 0;
    } else {
        int i = 0;
        while (!(pending & (1 << i))) i++;
        S.io[0x0F] &= ~(1 << i);
        S.pc = 0x40 + i * 8;
    }
    idle(g);
}

void gb_cpu_step(gb_core *g)
{
    if (S.stall) { S.stall--; idle(g); return; }
    if (S.locked) { idle(g); return; }

    uint8_t pending = S.ie & S.io[0x0F] & 0x1F;
    if (S.halted) {
        if (!pending) { idle(g); return; }
        S.halted = 0;
    }
    if (S.ime && pending) { service_interrupt(g); return; }
    if (S.ei_pending) { S.ei_pending = 0; S.ime = 1; }

    uint8_t op = rd(g, S.pc);
    if (S.halt_bug) S.halt_bug = 0; else S.pc++;

    /* LD r,r' / HALT */
    if (op >= 0x40 && op < 0x80) {
        if (op == 0x76) {
            if (!S.ime && (S.ie & S.io[0x0F] & 0x1F)) S.halt_bug = 1;
            else S.halted = 1;
            return;
        }
        set_r(g, (op >> 3) & 7, get_r(g, op & 7));
        return;
    }
    if (op >= 0x80 && op < 0xC0) { alu(g, (op >> 3) & 7, get_r(g, op & 7)); return; }

    uint16_t t;
    uint8_t v;
    switch (op) {
    case 0x00: break;
    case 0x01: case 0x11: case 0x21: case 0x31: set_rr(g, op >> 4, imm16(g)); break;
    case 0x02: wr(g, BC(g), S.a); break;
    case 0x12: wr(g, DE(g), S.a); break;
    case 0x22: t = HL(g); wr(g, t, S.a); setHL(g, t + 1); break;
    case 0x32: t = HL(g); wr(g, t, S.a); setHL(g, t - 1); break;
    case 0x0A: S.a = rd(g, BC(g)); break;
    case 0x1A: S.a = rd(g, DE(g)); break;
    case 0x2A: t = HL(g); S.a = rd(g, t); setHL(g, t + 1); break;
    case 0x3A: t = HL(g); S.a = rd(g, t); setHL(g, t - 1); break;
    case 0x03: case 0x13: case 0x23: case 0x33:
        set_rr(g, op >> 4, get_rr(g, op >> 4) + 1); idle(g); break;
    case 0x0B: case 0x1B: case 0x2B: case 0x3B:
        set_rr(g, op >> 4, get_rr(g, op >> 4) - 1); idle(g); break;
    case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C: {
        int r = (op >> 3) & 7;
        v = get_r(g, r) + 1;
        S.f = (S.f & FC) | (v ? 0 : FZ) | ((v & 0xF) == 0 ? FH : 0);
        set_r(g, r, v);
        break;
    }
    case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D: {
        int r = (op >> 3) & 7;
        v = get_r(g, r) - 1;
        S.f = (S.f & FC) | FN | (v ? 0 : FZ) | ((v & 0xF) == 0xF ? FH : 0);
        set_r(g, r, v);
        break;
    }
    case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E:
        v = imm8(g); set_r(g, (op >> 3) & 7, v); break;
    case 0x07: v = S.a >> 7; S.a = (S.a << 1) | v; S.f = v ? FC : 0; break;
    case 0x0F: v = S.a & 1; S.a = (S.a >> 1) | (v << 7); S.f = v ? FC : 0; break;
    case 0x17: v = S.a >> 7; S.a = (S.a << 1) | ((S.f & FC) ? 1 : 0); S.f = v ? FC : 0; break;
    case 0x1F: v = S.a & 1; S.a = (S.a >> 1) | ((S.f & FC) ? 0x80 : 0); S.f = v ? FC : 0; break;
    case 0x08: t = imm16(g); wr(g, t, S.sp & 0xFF); wr(g, t + 1, S.sp >> 8); break;
    case 0x09: case 0x19: case 0x29: case 0x39: {
        uint16_t hl = HL(g), rr = get_rr(g, op >> 4);
        unsigned r = hl + rr;
        S.f = (S.f & FZ) | (((hl & 0xFFF) + (rr & 0xFFF)) > 0xFFF ? FH : 0) | (r > 0xFFFF ? FC : 0);
        setHL(g, r);
        idle(g);
        break;
    }
    case 0x10: /* STOP */
        S.pc++;
        if (S.cgb && (S.io[0x4D] & 1)) {
            S.double_speed ^= 1;
            S.io[0x4D] &= ~1;
            S.div = 0;
        }
        break;
    case 0x18: { int8_t e = (int8_t)imm8(g); S.pc += e; idle(g); break; }
    case 0x20: case 0x28: case 0x30: case 0x38: {
        int8_t e = (int8_t)imm8(g);
        if (cond(g, (op >> 3) & 3)) { S.pc += e; idle(g); }
        break;
    }
    case 0x27: {
        uint8_t a = S.a;
        int c = (S.f & FC) != 0;
        if (!(S.f & FN)) {
            if (c || a > 0x99) { a += 0x60; c = 1; }
            if ((S.f & FH) || (a & 0x0F) > 9) a += 6;
        } else {
            if (c) a -= 0x60;
            if (S.f & FH) a -= 6;
        }
        S.a = a;
        S.f = (S.f & FN) | (a ? 0 : FZ) | (c ? FC : 0);
        break;
    }
    case 0x2F: S.a = ~S.a; S.f |= FN | FH; break;
    case 0x37: S.f = (S.f & FZ) | FC; break;
    case 0x3F: S.f = (S.f & (FZ | FC)) ^ FC; break;

    case 0xC0: case 0xC8: case 0xD0: case 0xD8:
        idle(g);
        if (cond(g, (op >> 3) & 3)) { S.pc = pop16(g); idle(g); }
        break;
    case 0xC9: S.pc = pop16(g); idle(g); break;
    case 0xD9: S.pc = pop16(g); idle(g); S.ime = 1; break;
    case 0xC1: case 0xD1: case 0xE1: set_rr(g, (op >> 4) & 3, pop16(g)); break;
    case 0xF1: t = pop16(g); S.a = t >> 8; S.f = t & 0xF0; break;
    case 0xC5: case 0xD5: case 0xE5: idle(g); push16(g, get_rr(g, (op >> 4) & 3)); break;
    case 0xF5: idle(g); push16(g, (S.a << 8) | S.f); break;
    case 0xC2: case 0xCA: case 0xD2: case 0xDA:
        t = imm16(g);
        if (cond(g, (op >> 3) & 3)) { S.pc = t; idle(g); }
        break;
    case 0xC3: S.pc = imm16(g); idle(g); break;
    case 0xC4: case 0xCC: case 0xD4: case 0xDC:
        t = imm16(g);
        if (cond(g, (op >> 3) & 3)) { idle(g); push16(g, S.pc); S.pc = t; }
        break;
    case 0xCD: t = imm16(g); idle(g); push16(g, S.pc); S.pc = t; break;
    case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE:
        alu(g, (op >> 3) & 7, imm8(g)); break;
    case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF:
        idle(g); push16(g, S.pc); S.pc = op & 0x38; break;
    case 0xCB: cb_op(g); break;
    case 0xE0: wr(g, 0xFF00 | imm8(g), S.a); break;
    case 0xF0: S.a = rd(g, 0xFF00 | imm8(g)); break;
    case 0xE2: wr(g, 0xFF00 | S.c, S.a); break;
    case 0xF2: S.a = rd(g, 0xFF00 | S.c); break;
    case 0xEA: wr(g, imm16(g), S.a); break;
    case 0xFA: S.a = rd(g, imm16(g)); break;
    case 0xE8: case 0xF8: {
        int8_t e = (int8_t)imm8(g);
        uint16_t sp = S.sp, r = sp + e;
        uint8_t u = (uint8_t)e;
        S.f = (((sp & 0xF) + (u & 0xF)) > 0xF ? FH : 0) | (((sp & 0xFF) + u) > 0xFF ? FC : 0);
        idle(g);
        if (op == 0xE8) { idle(g); S.sp = r; } else setHL(g, r);
        break;
    }
    case 0xE9: S.pc = HL(g); break;
    case 0xF9: S.sp = HL(g); idle(g); break;
    case 0xF3: S.ime = 0; S.ei_pending = 0; break;
    case 0xFB: S.ei_pending = 1; break;
    default: /* D3 DB DD E3 E4 EB EC ED F4 FC FD: the CPU hangs */
        S.locked = 1;
        break;
    }
}

void gb_cpu_reset(gb_core *g)
{
    if (S.cgb) {
        S.a = 0x11; S.f = 0x80; S.b = 0x00; S.c = 0x00;
        S.d = 0xFF; S.e = 0x56; S.h = 0x00; S.l = 0x0D;
    } else {
        uint8_t hc = g->rom[0x14D];
        S.a = 0x01; S.f = hc ? 0xB0 : 0x80; S.b = 0x00; S.c = 0x13;
        S.d = 0x00; S.e = 0xD8; S.h = 0x01; S.l = 0x4D;
    }
    S.sp = 0xFFFE;
    S.pc = 0x0100;
    S.ime = 0; S.ei_pending = 0; S.halted = 0; S.halt_bug = 0; S.locked = 0;
}
