/* ARM11 MPCore interpreter, user mode only (see arm11.h).
 *
 * r[15] reads as the executing address + 8 (ARM) or + 4 (Thumb); c->pc is the next
 * instruction and arm11_branch() redirects it. Unaligned LDR/STR/LDRH/STRH work as plain
 * unaligned accesses (ARMv6 with SCTLR.U set, which is how the 3DS runs); LDM/STM/LDRD/STRD
 * and the exclusives use the word-aligned address.
 *
 * Decode: ARM by bits 27-20 and 7-4 into a 4096-entry table, Thumb by bits 15-6 into 1024.
 * The few instructions that need more bits (media, coprocessor, hints) sort that out in
 * their handler. */
#define ARM11_INTERNAL
#include "arm11.h"
#include <stdlib.h>
#include <string.h>

typedef void (*arm_fn)(arm11 *c, u32 op);
typedef void (*th_fn)(arm11 *c, u32 op);

static arm_fn arm_table[4096];
static th_fn th_table[1024];
static int tables_ready;
static void build_tables(void);

/* ───────────────────────── memory ───────────────────────── */

static inline u32 rd32(arm11 *c, u32 a) {
    u8 *p = c->pt[a >> ARM_PAGE_BITS];
    if ((a & 0xFFF) > 0xFFC) {   /* crosses into the next page: byte by byte */
        u32 v = 0;
        for (int i = 0; i < 4; i++) v |= (u32)arm11_read8(c, a + i) << (8 * i);
        return v;
    }
    if (p) {
        u32 v;
        memcpy(&v, p + (a & 0xFFF), 4);
        return v;
    }
    return c->hooks.read(c->user, a, 4);
}

static inline u32 rd16(arm11 *c, u32 a) {
    u8 *p = c->pt[a >> ARM_PAGE_BITS];
    if (p && (a & 0xFFF) <= 0xFFE) {
        u16 v;
        memcpy(&v, p + (a & 0xFFF), 2);
        return v;
    }
    if ((a & 0xFFF) == 0xFFF) return arm11_read8(c, a) | (u32)arm11_read8(c, a + 1) << 8;
    return c->hooks.read(c->user, a, 2) & 0xFFFF;
}

static inline u32 rd8(arm11 *c, u32 a) {
    u8 *p = c->pt[a >> ARM_PAGE_BITS];
    if (p) return p[a & 0xFFF];
    return c->hooks.read(c->user, a, 1) & 0xFF;
}

static inline void wr32(arm11 *c, u32 a, u32 v) {
    u8 *p = c->wpt[a >> ARM_PAGE_BITS];
    if (p && (a & 0xFFF) <= 0xFFC) {
        memcpy(p + (a & 0xFFF), &v, 4);
        return;
    }
    if ((a & 0xFFF) > 0xFFC) {
        for (int i = 0; i < 4; i++) arm11_write8(c, a + i, (u8)(v >> (8 * i)));
        return;
    }
    c->hooks.write(c->user, a, v, 4);
}

static inline void wr16(arm11 *c, u32 a, u32 v) {
    u8 *p = c->wpt[a >> ARM_PAGE_BITS];
    if (p && (a & 0xFFF) <= 0xFFE) {
        u16 h = (u16)v;
        memcpy(p + (a & 0xFFF), &h, 2);
        return;
    }
    if ((a & 0xFFF) == 0xFFF) {
        arm11_write8(c, a, (u8)v);
        arm11_write8(c, a + 1, (u8)(v >> 8));
        return;
    }
    c->hooks.write(c->user, a, v & 0xFFFF, 2);
}

static inline void wr8(arm11 *c, u32 a, u32 v) {
    u8 *p = c->wpt[a >> ARM_PAGE_BITS];
    if (p) {
        p[a & 0xFFF] = (u8)v;
        return;
    }
    c->hooks.write(c->user, a, v & 0xFF, 1);
}

u32 arm11_read32(arm11 *c, u32 a) { return rd32(c, a); }
u16 arm11_read16(arm11 *c, u32 a) { return (u16)rd16(c, a); }
u8 arm11_read8(arm11 *c, u32 a) { return (u8)rd8(c, a); }
void arm11_write32(arm11 *c, u32 a, u32 v) { wr32(c, a, v); }
void arm11_write16(arm11 *c, u32 a, u16 v) { wr16(c, a, v); }
void arm11_write8(arm11 *c, u32 a, u8 v) { wr8(c, a, v); }

/* Any store to the monitored granule clears the reservation (single core: one monitor). */
static inline void excl_touch(arm11 *c, u32 a) {
    if (c->excl_valid && ((a ^ c->excl_addr) & ~7u) == 0) c->excl_valid = 0;
}

/* ───────────────────────── helpers ───────────────────────── */

static inline u32 ror32(u32 v, u32 n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }
static inline u32 cflag(arm11 *c) { return (c->cpsr >> 29) & 1; }

void arm11_branch(arm11 *c, u32 addr) {
    if (addr & 1) {
        c->cpsr |= PSR_T;
        c->pc = addr & ~1u;
    } else {
        c->cpsr &= ~PSR_T;
        c->pc = addr & ~3u;
    }
    c->branched = 1;
}

/* Branch within the current state (ALU writes to PC, B, BL) */
static inline void jump(arm11 *c, u32 addr) {
    c->pc = (c->cpsr & PSR_T) ? addr & ~1u : addr & ~3u;
    c->branched = 1;
}

static inline void set_reg(arm11 *c, int rd, u32 v) {
    if (rd == 15) jump(c, v);
    else c->r[rd] = v;
}

/* Loads to PC interwork (ARMv5 and later) */
static inline void load_reg(arm11 *c, int rd, u32 v) {
    if (rd == 15) arm11_branch(c, v);
    else c->r[rd] = v;
}

static inline void set_nz(arm11 *c, u32 res) {
    c->cpsr = (c->cpsr & 0x3FFFFFFF) | (res & PSR_N) | (res ? 0 : PSR_Z);
}

static inline void set_nzc(arm11 *c, u32 res, u32 carry) {
    c->cpsr = (c->cpsr & 0x1FFFFFFF) | (res & PSR_N) | (res ? 0 : PSR_Z) | (carry << 29);
}

static inline u32 op_add(arm11 *c, u32 a, u32 b, u32 cin, int s) {
    u64 r = (u64)a + b + cin;
    u32 res = (u32)r;
    if (s) {
        u32 v = ((~(a ^ b) & (a ^ res)) >> 31) & 1;
        c->cpsr = (c->cpsr & 0x0FFFFFFF) | (res & PSR_N) | (res ? 0 : PSR_Z) |
                  ((u32)(r >> 32) << 29) | (v << 28);
    }
    return res;
}

/* a - b - !cin, ARM carry = no borrow */
static inline u32 op_sub(arm11 *c, u32 a, u32 b, u32 cin, int s) {
    return op_add(c, a, ~b, cin, s);
}

static inline int cond_ok(u32 cpsr, u32 cond) {
    u32 n = cpsr >> 31, z = (cpsr >> 30) & 1, cf = (cpsr >> 29) & 1, v = (cpsr >> 28) & 1;
    switch (cond) {
    case 0x0: return z;
    case 0x1: return !z;
    case 0x2: return cf;
    case 0x3: return !cf;
    case 0x4: return n;
    case 0x5: return !n;
    case 0x6: return v;
    case 0x7: return !v;
    case 0x8: return cf && !z;
    case 0x9: return !cf || z;
    case 0xA: return n == v;
    case 0xB: return n != v;
    case 0xC: return !z && n == v;
    case 0xD: return z || n != v;
    default: return 1;
    }
}

/* Shift by a register amount (0-255). Amount 0 leaves value and carry alone. */
static inline u32 shift_reg(u32 v, int type, u32 amt, u32 *carry) {
    if (amt == 0) return v;
    switch (type) {
    case 0:
        if (amt < 32) { *carry = (v >> (32 - amt)) & 1; return v << amt; }
        *carry = amt == 32 ? v & 1 : 0;
        return 0;
    case 1:
        if (amt < 32) { *carry = (v >> (amt - 1)) & 1; return v >> amt; }
        *carry = amt == 32 ? v >> 31 : 0;
        return 0;
    case 2:
        if (amt < 32) { *carry = ((s32)v >> (amt - 1)) & 1; return (u32)((s32)v >> amt); }
        *carry = v >> 31;
        return (u32)((s32)v >> 31);
    default:
        amt &= 31;
        if (amt == 0) { *carry = v >> 31; return v; }
        *carry = (v >> (amt - 1)) & 1;
        return ror32(v, amt);
    }
}

/* Immediate shift: LSR/ASR #0 mean 32, ROR #0 means RRX */
static inline u32 shift_imm(u32 v, int type, u32 amt, u32 *carry) {
    if (amt == 0) {
        switch (type) {
        case 0: return v;
        case 1: *carry = v >> 31; return 0;
        case 2: *carry = v >> 31; return (u32)((s32)v >> 31);
        default: {
            u32 r = (*carry << 31) | (v >> 1);
            *carry = v & 1;
            return r;
        }
        }
    }
    return shift_reg(v, type, amt, carry);
}

/* ───────────────────────── ARM: data processing ───────────────────────── */

static void dp(arm11 *c, u32 op, u32 a, u32 b, u32 shc) {
    int s = (op >> 20) & 1, rd = (op >> 12) & 15;
    u32 res;
    switch ((op >> 21) & 15) {
    case 0x0: res = a & b; break;
    case 0x1: res = a ^ b; break;
    case 0x2: res = op_sub(c, a, b, 1, s); goto arith;
    case 0x3: res = op_sub(c, b, a, 1, s); goto arith;
    case 0x4: res = op_add(c, a, b, 0, s); goto arith;
    case 0x5: res = op_add(c, a, b, cflag(c), s); goto arith;
    case 0x6: res = op_sub(c, a, b, cflag(c), s); goto arith;
    case 0x7: res = op_sub(c, b, a, cflag(c), s); goto arith;
    case 0x8: set_nzc(c, a & b, shc); return;
    case 0x9: set_nzc(c, a ^ b, shc); return;
    case 0xA: op_sub(c, a, b, 1, 1); return;
    case 0xB: op_add(c, a, b, 0, 1); return;
    case 0xC: res = a | b; break;
    case 0xD: res = b; break;
    case 0xE: res = a & ~b; break;
    default: res = ~b; break;
    }
    if (s && rd != 15) set_nzc(c, res, shc);
arith:
    set_reg(c, rd, res);
}

static void arm_dp_imm(arm11 *c, u32 op) {
    u32 rot = ((op >> 8) & 15) * 2;
    u32 b = ror32(op & 0xFF, rot);
    u32 shc = rot ? b >> 31 : cflag(c);
    dp(c, op, c->r[(op >> 16) & 15], b, shc);
}

static void arm_dp_shimm(arm11 *c, u32 op) {
    u32 shc = cflag(c);
    u32 b = shift_imm(c->r[op & 15], (op >> 5) & 3, (op >> 7) & 31, &shc);
    dp(c, op, c->r[(op >> 16) & 15], b, shc);
}

static void arm_dp_shreg(arm11 *c, u32 op) {
    /* PC as Rn or Rm reads 4 further on with a register shift */
    int rn = (op >> 16) & 15, rm = op & 15;
    u32 a = rn == 15 ? c->r[15] + 4 : c->r[rn];
    u32 m = rm == 15 ? c->r[15] + 4 : c->r[rm];
    u32 shc = cflag(c);
    u32 b = shift_reg(m, (op >> 5) & 3, c->r[(op >> 8) & 15] & 0xFF, &shc);
    dp(c, op, a, b, shc);
}

/* ───────────────────────── ARM: status registers, misc ───────────────────────── */

static void arm_mrs(arm11 *c, u32 op) {
    int rd = (op >> 12) & 15;
    /* SPSR doesn't exist in user mode; reading it is unpredictable, give CPSR */
    c->r[rd] = (c->cpsr & ~0x1Fu) | PSR_USR;
}

static void msr_write(arm11 *c, u32 op, u32 v) {
    if (op & (1u << 22)) return;   /* SPSR: none in user mode */
    u32 mask = 0;
    if (op & (1u << 19)) mask |= 0xF8000000u;   /* f: N Z C V Q */
    if (op & (1u << 18)) mask |= PSR_GE;         /* s: GE[3:0] */
    c->cpsr = (c->cpsr & ~mask) | (v & mask);
}

static void arm_msr_reg(arm11 *c, u32 op) { msr_write(c, op, c->r[op & 15]); }

static void arm_msr_imm(arm11 *c, u32 op) {
    if (!(op & (1u << 22)) && ((op >> 16) & 15) == 0) {
        /* hints: NOP, YIELD, WFE, WFI, SEV. WFI/WFE/YIELD give the slice back. */
        u32 h = op & 0xFF;
        if (h == 1 || h == 2 || h == 3) c->stop = 1;
        return;
    }
    msr_write(c, op, ror32(op & 0xFF, ((op >> 8) & 15) * 2));
}

static void arm_bx(arm11 *c, u32 op) { arm11_branch(c, c->r[op & 15]); }

static void arm_blx_reg(arm11 *c, u32 op) {
    u32 target = c->r[op & 15];
    c->r[14] = c->r[15] - 4;
    arm11_branch(c, target);
}

static void arm_clz(arm11 *c, u32 op) {
    u32 v = c->r[op & 15];
    c->r[(op >> 12) & 15] = v ? (u32)__builtin_clz(v) : 32;
}

static inline s32 sat_add(arm11 *c, s32 a, s32 b) {
    s64 r = (s64)a + b;
    if (r > INT32_MAX) { c->cpsr |= PSR_Q; return INT32_MAX; }
    if (r < INT32_MIN) { c->cpsr |= PSR_Q; return INT32_MIN; }
    return (s32)r;
}

static inline s32 sat_sub(arm11 *c, s32 a, s32 b) {
    s64 r = (s64)a - b;
    if (r > INT32_MAX) { c->cpsr |= PSR_Q; return INT32_MAX; }
    if (r < INT32_MIN) { c->cpsr |= PSR_Q; return INT32_MIN; }
    return (s32)r;
}

/* QADD, QSUB, QDADD, QDSUB: Rd = Rm op Rn (doubled) */
static void arm_qarith(arm11 *c, u32 op) {
    s32 m = (s32)c->r[op & 15], n = (s32)c->r[(op >> 16) & 15];
    int rd = (op >> 12) & 15;
    switch ((op >> 21) & 3) {
    case 0: c->r[rd] = (u32)sat_add(c, m, n); break;
    case 1: c->r[rd] = (u32)sat_sub(c, m, n); break;
    case 2: c->r[rd] = (u32)sat_add(c, m, sat_add(c, n, n)); break;
    default: c->r[rd] = (u32)sat_sub(c, m, sat_add(c, n, n)); break;
    }
}

static void arm_bkpt(arm11 *c, u32 op) {
    if (c->hooks.bkpt) c->hooks.bkpt(c->user, c, c->r[15] - 8);
    else arm11_undefined(c, op);
}

/* SMLAxy, SMLAWy/SMULWy, SMLALxy, SMULxy */
static inline s32 half(u32 v, int top) { return top ? (s32)v >> 16 : (s16)v; }

static void arm_smulxy(arm11 *c, u32 op) {
    u32 rm = c->r[op & 15], rs = c->r[(op >> 8) & 15];
    int x = (op >> 5) & 1, y = (op >> 6) & 1;
    int rd = (op >> 16) & 15, rn = (op >> 12) & 15;
    switch ((op >> 21) & 3) {
    case 0: {   /* SMLAxy */
        s32 p = half(rm, x) * half(rs, y);
        u32 a = c->r[rn];
        u32 r = (u32)p + a;
        if (((~((u32)p ^ a)) & ((u32)p ^ r)) >> 31) c->cpsr |= PSR_Q;
        c->r[rd] = r;
        break;
    }
    case 1: {   /* SMLAWy (bit 5 = 0) / SMULWy (bit 5 = 1) */
        s32 p = (s32)(((s64)(s32)rm * half(rs, y)) >> 16);
        if (x) {
            c->r[rd] = (u32)p;
        } else {
            u32 a = c->r[rn];
            u32 r = (u32)p + a;
            if (((~((u32)p ^ a)) & ((u32)p ^ r)) >> 31) c->cpsr |= PSR_Q;
            c->r[rd] = r;
        }
        break;
    }
    case 2: {   /* SMLALxy: RdHi = bits 19-16, RdLo = bits 15-12 */
        s64 p = (s64)half(rm, x) * half(rs, y);
        u64 acc = ((u64)c->r[rd] << 32 | c->r[rn]) + (u64)p;
        c->r[rn] = (u32)acc;
        c->r[rd] = (u32)(acc >> 32);
        break;
    }
    default:    /* SMULxy */
        c->r[rd] = (u32)(half(rm, x) * half(rs, y));
        break;
    }
}

/* ───────────────────────── ARM: multiplies, swap, exclusives ───────────────────────── */

static void arm_mul(arm11 *c, u32 op) {
    int rd = (op >> 16) & 15, rn = (op >> 12) & 15;
    u32 rm = c->r[op & 15], rs = c->r[(op >> 8) & 15];
    u32 sub = (op >> 21) & 7;
    int s = (op >> 20) & 1;
    if (sub == 0 || sub == 1) {   /* MUL, MLA */
        u32 r = rm * rs + (sub ? c->r[rn] : 0);
        c->r[rd] = r;
        if (s) set_nz(c, r);
        return;
    }
    if (sub == 2) {               /* UMAAL (there is no flag-setting form) */
        if (s) { arm11_undefined(c, op); return; }
        u64 r = (u64)rm * rs + c->r[rn] + c->r[rd];
        c->r[rn] = (u32)r;
        c->r[rd] = (u32)(r >> 32);
        return;
    }
    if (sub < 4) { arm11_undefined(c, op); return; }
    u64 r;
    if (sub & 2) r = (u64)((s64)(s32)rm * (s32)rs);   /* SMULL/SMLAL */
    else r = (u64)rm * rs;                            /* UMULL/UMLAL */
    if (sub & 1) r += (u64)c->r[rd] << 32 | c->r[rn];
    c->r[rn] = (u32)r;
    c->r[rd] = (u32)(r >> 32);
    if (s) c->cpsr = (c->cpsr & 0x3FFFFFFF) | ((u32)(r >> 32) & PSR_N) | (r ? 0 : PSR_Z);
}

static void arm_swp(arm11 *c, u32 op) {
    u32 a = c->r[(op >> 16) & 15], v = c->r[op & 15];
    int rd = (op >> 12) & 15;
    if (op & (1u << 22)) {
        u32 old = rd8(c, a);
        wr8(c, a, v);
        c->r[rd] = old;
    } else {
        u32 old = ror32(rd32(c, a & ~3u), (a & 3) * 8);
        wr32(c, a & ~3u, v);
        c->r[rd] = old;
    }
    excl_touch(c, a);
}

static void arm_excl(arm11 *c, u32 op) {
    u32 a = c->r[(op >> 16) & 15];
    int rd = (op >> 12) & 15, rt = op & 15;
    int load = (op >> 20) & 1;
    int kind = (op >> 21) & 3;   /* 0 word, 1 doubleword, 2 byte, 3 halfword */
    /* UNPREDICTABLE forms (the PC as an operand, a doubleword pair that is not an even
     * register and the next, below r14): undefined here */
    int pair = load ? rd : rt;
    if (((op >> 16) & 15) == 15 || rd == 15 || (!load && rt == 15) ||
        (kind == 1 && ((pair & 1) || pair == 14))) {
        arm11_undefined(c, op);
        return;
    }
    if (load) {
        c->excl_addr = a;
        c->excl_valid = 1;
        switch (kind) {
        case 0: c->r[rd] = rd32(c, a & ~3u); break;
        case 1: c->r[rd] = rd32(c, a & ~7u); c->r[rd + 1] = rd32(c, (a & ~7u) + 4); break;
        case 2: c->r[rd] = rd8(c, a); break;
        default: c->r[rd] = rd16(c, a & ~1u); break;
        }
        return;
    }
    if (!c->excl_valid || ((a ^ c->excl_addr) & ~7u)) {
        c->excl_valid = 0;
        c->r[rd] = 1;
        return;
    }
    c->excl_valid = 0;
    switch (kind) {
    case 0: wr32(c, a & ~3u, c->r[rt]); break;
    case 1: wr32(c, a & ~7u, c->r[rt]); wr32(c, (a & ~7u) + 4, c->r[rt + 1]); break;
    case 2: wr8(c, a, c->r[rt]); break;
    default: wr16(c, a & ~1u, c->r[rt]); break;
    }
    c->r[rd] = 0;
}

/* bits 7-4 = 1001 in the 000 space */
static void arm_mul_swp_excl(arm11 *c, u32 op) {
    u32 hi = (op >> 20) & 0x1F;
    if (hi < 0x10) arm_mul(c, op);
    else if (hi >= 0x18) arm_excl(c, op);
    else if ((hi & 0x1B) == 0x10) arm_swp(c, op);
    else arm11_undefined(c, op);
}

/* ───────────────────────── ARM: loads and stores ───────────────────────── */

static inline u32 addr_mode(arm11 *c, u32 op, u32 off, u32 *wb) {
    u32 base = c->r[(op >> 16) & 15];
    u32 o = (op & (1u << 23)) ? base + off : base - off;
    *wb = o;
    return (op & (1u << 24)) ? o : base;
}

static inline void writeback(arm11 *c, u32 op, u32 wb, int loaded_rd) {
    int rn = (op >> 16) & 15;
    int pre = (op >> 24) & 1, w = (op >> 21) & 1;
    if ((!pre || w) && rn != loaded_rd) {
        if (rn == 15) jump(c, wb);
        else c->r[rn] = wb;
    }
}

static void sdt(arm11 *c, u32 op, u32 off) {
    u32 wb, a = addr_mode(c, op, off, &wb);
    int rd = (op >> 12) & 15;
    if (op & (1u << 20)) {
        u32 v = (op & (1u << 22)) ? rd8(c, a) : rd32(c, a);
        writeback(c, op, wb, rd);
        load_reg(c, rd, v);
    } else {
        u32 v = c->r[rd];
        if (op & (1u << 22)) wr8(c, a, v);
        else wr32(c, a, v);
        excl_touch(c, a);
        writeback(c, op, wb, -1);
    }
}

static void arm_sdt_imm(arm11 *c, u32 op) { sdt(c, op, op & 0xFFF); }

static void arm_sdt_reg(arm11 *c, u32 op) {
    u32 shc = cflag(c);
    sdt(c, op, shift_imm(c->r[op & 15], (op >> 5) & 3, (op >> 7) & 31, &shc));
}

/* LDRH/STRH/LDRSB/LDRSH/LDRD/STRD */
static void arm_hdt(arm11 *c, u32 op) {
    u32 off = (op & (1u << 22)) ? ((op >> 4) & 0xF0) | (op & 15) : c->r[op & 15];
    u32 wb, a = addr_mode(c, op, off, &wb);
    int rd = (op >> 12) & 15;
    int sh = (op >> 5) & 3;
    if (op & (1u << 20)) {
        u32 v;
        if (sh == 1) v = rd16(c, a);
        else if (sh == 2) v = (u32)(s8)rd8(c, a);
        else v = (u32)(s16)rd16(c, a);
        writeback(c, op, wb, rd);
        load_reg(c, rd, v);
        return;
    }
    if (sh == 1) {
        wr16(c, a, c->r[rd]);
        excl_touch(c, a);
        writeback(c, op, wb, -1);
    } else if (sh == 2) {   /* LDRD */
        u32 lo = rd32(c, a & ~3u), hi = rd32(c, (a & ~3u) + 4);
        writeback(c, op, wb, -1);
        c->r[rd & 14] = lo;
        load_reg(c, (rd & 14) + 1, hi);
    } else {                /* STRD */
        wr32(c, a & ~3u, c->r[rd & 14]);
        wr32(c, (a & ~3u) + 4, c->r[(rd & 14) + 1]);
        excl_touch(c, a);
        excl_touch(c, a + 4);
        writeback(c, op, wb, -1);
    }
}

static void arm_bdt(arm11 *c, u32 op) {
    int rn = (op >> 16) & 15;
    u32 list = op & 0xFFFF;
    int n = __builtin_popcount(list);
    u32 base = c->r[rn];
    int up = (op >> 23) & 1, pre = (op >> 24) & 1, w = (op >> 21) & 1, load = (op >> 20) & 1;
    u32 start, wbv;
    if (n == 0) {   /* unpredictable; ARMv6 transfers nothing useful. Treat as 16 words. */
        n = 16;
    }
    if (up) {
        start = base + (pre ? 4 : 0);
        wbv = base + 4u * n;
    } else {
        start = base - 4u * n + (pre ? 0 : 4);
        wbv = base - 4u * n;
    }
    u32 a = start & ~3u;
    if (load) {
        u32 pcv = 0;
        int haspc = 0;
        if (w) c->r[rn] = wbv;
        for (int i = 0; i < 15; i++) {
            if (list & (1u << i)) {
                c->r[i] = rd32(c, a);
                a += 4;
            }
        }
        if (list & 0x8000) { pcv = rd32(c, a); haspc = 1; }
        if (haspc) arm11_branch(c, pcv);
    } else {
        for (int i = 0; i < 16; i++) {
            if (list & (1u << i)) {
                wr32(c, a, i == 15 ? c->r[15] : c->r[i]);
                excl_touch(c, a);
                a += 4;
            }
        }
        if (w) c->r[rn] = wbv;
    }
}

static void arm_b(arm11 *c, u32 op) {
    u32 off = (u32)((s32)(op << 8) >> 6);
    if (op & (1u << 24)) c->r[14] = c->r[15] - 4;
    jump(c, c->r[15] + off);
}

static void call_svc(arm11 *c, u32 imm) {
    vfp_host_leave(c);
    c->hooks.svc(c->user, c, imm);
    vfp_host_enter(c);
}

static void arm_svc(arm11 *c, u32 op) { call_svc(c, op & 0xFFFFFF); }

void arm11_undefined(arm11 *c, u32 op) {
    u32 addr = c->r[15] - ((c->cpsr & PSR_T) ? 4 : 8);
    if (c->hooks.undef) c->hooks.undef(c->user, c, addr, op);
    c->stop = 1;
}

static void arm_undef(arm11 *c, u32 op) { arm11_undefined(c, op); }

/* ───────────────────────── ARM: media instructions ───────────────────────── */

static inline u32 ge_bits(arm11 *c) { return (c->cpsr >> 16) & 15; }
static inline void set_ge(arm11 *c, u32 ge) { c->cpsr = (c->cpsr & ~PSR_GE) | (ge << 16); }

static inline s32 ssat_n(arm11 *c, s64 v, int bits, int setq) {
    s64 hi = ((s64)1 << (bits - 1)) - 1, lo = -((s64)1 << (bits - 1));
    if (v > hi) { if (setq) c->cpsr |= PSR_Q; return (s32)hi; }
    if (v < lo) { if (setq) c->cpsr |= PSR_Q; return (s32)lo; }
    return (s32)v;
}

static inline u32 usat_n(arm11 *c, s64 v, int bits, int setq) {
    s64 hi = ((s64)1 << bits) - 1;
    if (v > hi) { if (setq) c->cpsr |= PSR_Q; return (u32)hi; }
    if (v < 0) { if (setq) c->cpsr |= PSR_Q; return 0; }
    return (u32)v;
}

/* Parallel add/subtract. kind: 1 S, 2 Q, 3 SH, 5 U, 6 UQ, 7 UH */
static void arm_parallel(arm11 *c, u32 op) {
    u32 n = c->r[(op >> 16) & 15], m = c->r[op & 15];
    int rd = (op >> 12) & 15;
    int kind = (op >> 20) & 7, fn = (op >> 5) & 7;
    int sgn = kind < 4;
    int lanes, width;
    s64 x[4], y[4], r[4];
    int addop[4];
    if (kind == 0 || kind == 4) { arm11_undefined(c, op); return; }
    if (fn == 4 || fn == 7) { lanes = 4; width = 8; }
    else if (fn <= 3) { lanes = 2; width = 16; }
    else { arm11_undefined(c, op); return; }
    for (int i = 0; i < lanes; i++) {
        u32 xn = (n >> (i * width)) & ((1u << width) - 1);
        u32 ym = (m >> (i * width)) & ((1u << width) - 1);
        if (sgn) {
            x[i] = width == 8 ? (s8)xn : (s16)xn;
            y[i] = width == 8 ? (s8)ym : (s16)ym;
        } else {
            x[i] = xn;
            y[i] = ym;
        }
    }
    switch (fn) {
    case 0: addop[0] = addop[1] = 1; break;                       /* ADD16 */
    case 1: { s64 t = y[0]; y[0] = y[1]; y[1] = t; addop[0] = 0; addop[1] = 1; break; } /* ASX */
    case 2: { s64 t = y[0]; y[0] = y[1]; y[1] = t; addop[0] = 1; addop[1] = 0; break; } /* SAX */
    case 3: addop[0] = addop[1] = 0; break;                       /* SUB16 */
    case 4: addop[0] = addop[1] = addop[2] = addop[3] = 1; break; /* ADD8 */
    default: addop[0] = addop[1] = addop[2] = addop[3] = 0; break;/* SUB8 */
    }
    u32 out = 0, ge = 0;
    u32 mask = (1u << width) - 1;
    for (int i = 0; i < lanes; i++) {
        r[i] = addop[i] ? x[i] + y[i] : x[i] - y[i];
        s64 v = r[i];
        int setge;
        if (sgn) setge = v >= 0;
        else setge = addop[i] ? v >= ((s64)1 << width) : v >= 0;
        switch (kind) {
        case 2: v = ssat_n(c, v, width, 0); break;
        case 3: v >>= 1; break;
        case 6: v = usat_n(c, v, width, 0); break;
        case 7: v >>= 1; break;
        default: break;
        }
        out |= ((u32)v & mask) << (i * width);
        if (setge) ge |= (width == 16 ? 3u : 1u) << (i * (width == 16 ? 2 : 1));
    }
    c->r[rd] = out;
    if (kind == 1 || kind == 5) set_ge(c, ge);
}

static inline u32 rot_rm(arm11 *c, u32 op) { return ror32(c->r[op & 15], ((op >> 10) & 3) * 8); }

/* bits 24-23 = 01 */
static void arm_pack_sat(arm11 *c, u32 op) {
    int rd = (op >> 12) & 15, rn = (op >> 16) & 15;
    u32 o1 = (op >> 20) & 7, o2 = (op >> 5) & 7;
    if (o1 == 0 && (o2 & 1) == 0) {   /* PKHBT / PKHTB */
        u32 shc = 0, m = c->r[op & 15];
        u32 amt = (op >> 7) & 31;
        if (op & (1u << 6)) {
            m = shift_imm(m, 2, amt, &shc);
            c->r[rd] = (c->r[rn] & 0xFFFF0000u) | (m & 0xFFFF);
        } else {
            m = m << amt;
            c->r[rd] = (c->r[rn] & 0xFFFF) | (m & 0xFFFF0000u);
        }
        return;
    }
    if ((o1 & 2) && (o2 & 1) == 0) {  /* SSAT / USAT */
        u32 shc = 0;
        u32 v = c->r[op & 15];
        u32 amt = (op >> 7) & 31;
        v = (op & (1u << 6)) ? shift_imm(v, 2, amt, &shc) : v << amt;
        int sat = (op >> 16) & 31;
        if (o1 & 4) c->r[rd] = usat_n(c, (s32)v, sat, 1);
        else c->r[rd] = (u32)ssat_n(c, (s32)v, sat + 1, 1);
        return;
    }
    u32 m = c->r[op & 15];
    switch (o1 << 3 | o2) {
    case 0x05: {   /* SEL */
        u32 ge = ge_bits(c), n = c->r[rn], out = 0;
        for (int i = 0; i < 4; i++) out |= ((ge >> i) & 1 ? n : m) & (0xFFu << (i * 8));
        c->r[rd] = out;
        return;
    }
    case 0x03: {   /* SXTAB16 / SXTB16 */
        u32 v = rot_rm(c, op);
        u32 lo = (u32)(s32)(s8)v, hi = (u32)(s32)(s8)(v >> 16);
        if (rn != 15) {
            lo += c->r[rn];
            hi += c->r[rn] >> 16;
        }
        c->r[rd] = (lo & 0xFFFF) | (hi << 16);
        return;
    }
    case 0x11: {   /* SSAT16 */
        int sat = ((op >> 16) & 15) + 1;
        u32 lo = (u32)ssat_n(c, (s16)m, sat, 1) & 0xFFFF;
        u32 hi = (u32)ssat_n(c, (s16)(m >> 16), sat, 1) & 0xFFFF;
        c->r[rd] = lo | hi << 16;
        return;
    }
    case 0x13:     /* SXTAB / SXTB */
        c->r[rd] = (u32)(s32)(s8)rot_rm(c, op) + (rn == 15 ? 0 : c->r[rn]);
        return;
    case 0x19:     /* REV */
        c->r[rd] = __builtin_bswap32(m);
        return;
    case 0x1B:     /* SXTAH / SXTH */
        c->r[rd] = (u32)(s32)(s16)rot_rm(c, op) + (rn == 15 ? 0 : c->r[rn]);
        return;
    case 0x1D:     /* REV16 */
        c->r[rd] = ((m >> 8) & 0x00FF00FFu) | ((m << 8) & 0xFF00FF00u);
        return;
    case 0x23: {   /* UXTAB16 / UXTB16 */
        u32 v = rot_rm(c, op);
        u32 lo = v & 0xFF, hi = (v >> 16) & 0xFF;
        if (rn != 15) {
            lo += c->r[rn];
            hi += c->r[rn] >> 16;
        }
        c->r[rd] = (lo & 0xFFFF) | (hi << 16);
        return;
    }
    case 0x31: {   /* USAT16 */
        int sat = (op >> 16) & 15;
        u32 lo = usat_n(c, (s16)m, sat, 1), hi = usat_n(c, (s16)(m >> 16), sat, 1);
        c->r[rd] = (lo & 0xFFFF) | hi << 16;
        return;
    }
    case 0x33:     /* UXTAB / UXTB */
        c->r[rd] = (rot_rm(c, op) & 0xFF) + (rn == 15 ? 0 : c->r[rn]);
        return;
    case 0x3B:     /* UXTAH / UXTH */
        c->r[rd] = (rot_rm(c, op) & 0xFFFF) + (rn == 15 ? 0 : c->r[rn]);
        return;
    case 0x3D:     /* REVSH */
        c->r[rd] = (u32)(s32)(s16)(((m >> 8) & 0xFF) | ((m & 0xFF) << 8));
        return;
    default:
        arm11_undefined(c, op);
    }
}

/* bits 24-23 = 10: SMLAD, SMLSD, SMLALD, SMLSLD, SMMLA, SMMLS, SMMUL (+ SMUAD, SMUSD) */
static void arm_media_mul(arm11 *c, u32 op) {
    int rd = (op >> 16) & 15, ra = (op >> 12) & 15;
    u32 n = c->r[op & 15], m = c->r[(op >> 8) & 15];
    u32 o1 = (op >> 20) & 7, o2 = (op >> 5) & 7;
    if (o1 == 0 || o1 == 4) {
        if (o2 & 4) { arm11_undefined(c, op); return; }
        if (o2 & 1) m = ror32(m, 16);
        s32 p1 = (s16)n * (s16)m;
        s32 p2 = (s32)(s16)(n >> 16) * (s32)(s16)(m >> 16);
        int sub = (o2 >> 1) & 1;
        if (o1 == 0) {
            s64 sum = sub ? (s64)p1 - p2 : (s64)p1 + p2;
            if (ra != 15) sum += (s32)c->r[ra];
            /* Q: the exact sum doesn't fit in 32 bits */
            if (sum > INT32_MAX || sum < INT32_MIN) c->cpsr |= PSR_Q;
            c->r[rd] = (u32)sum;
        } else {
            s64 sum = sub ? (s64)p1 - p2 : (s64)p1 + p2;
            u64 acc = ((u64)c->r[rd] << 32 | c->r[ra]) + (u64)sum;
            c->r[ra] = (u32)acc;
            c->r[rd] = (u32)(acc >> 32);
        }
        return;
    }
    if (o1 == 5) {
        s64 p = (s64)(s32)n * (s32)m;
        s64 acc;
        if (o2 == 0 || o2 == 1) acc = (ra == 15 ? 0 : (s64)((u64)c->r[ra] << 32)) + p;
        else if (o2 == 6 || o2 == 7) acc = (s64)((u64)c->r[ra] << 32) - p;
        else { arm11_undefined(c, op); return; }
        if (o2 & 1) acc += 0x80000000LL;
        c->r[rd] = (u32)((u64)acc >> 32);
        return;
    }
    arm11_undefined(c, op);
}

/* bits 24-23 = 11: USAD8 / USADA8 */
static void arm_usad(arm11 *c, u32 op) {
    if (((op >> 20) & 7) != 0 || ((op >> 5) & 7) != 0) { arm11_undefined(c, op); return; }
    int rd = (op >> 16) & 15, ra = (op >> 12) & 15;
    u32 n = c->r[op & 15], m = c->r[(op >> 8) & 15], sum = 0;
    for (int i = 0; i < 4; i++) {
        int d = (int)((n >> (i * 8)) & 0xFF) - (int)((m >> (i * 8)) & 0xFF);
        sum += (u32)(d < 0 ? -d : d);
    }
    c->r[rd] = sum + (ra == 15 ? 0 : c->r[ra]);
}

static void arm_media(arm11 *c, u32 op) {
    switch ((op >> 23) & 3) {
    case 0: arm_parallel(c, op); break;
    case 1: arm_pack_sat(c, op); break;
    case 2: arm_media_mul(c, op); break;
    default: arm_usad(c, op); break;
    }
}

/* ───────────────────────── ARM: coprocessors ───────────────────────── */

static void cp15(arm11 *c, u32 op) {
    int load = (op >> 20) & 1, rd = (op >> 12) & 15;
    u32 crn = (op >> 16) & 15, crm = op & 15, op1 = (op >> 21) & 7, op2 = (op >> 5) & 7;
    if (op1 == 0 && crn == 13 && crm == 0) {
        if (op2 == 3 && load) { c->r[rd] = c->tls; return; }
        if (op2 == 2) {
            if (load) c->r[rd] = c->tpidrurw;
            else c->tpidrurw = c->r[rd];
            return;
        }
    }
    /* user mode may only flush the prefetch buffer (c7 c5 4) and use the barriers
     * (c7 c10 4 DSB, c7 c10 5 DMB); cache maintenance is privileged */
    if (op1 == 0 && crn == 7 && !load &&
        ((crm == 5 && op2 == 4) || (crm == 10 && (op2 == 4 || op2 == 5)))) return;
    arm11_undefined(c, op);
}

static void arm_coproc(arm11 *c, u32 op) {
    u32 cp = (op >> 8) & 15;
    u32 cls = (op >> 25) & 7;
    if (cp == 10 || cp == 11) {
        if (cls == 6) {
            if (((op >> 21) & 15) == 2) vfp_two_reg(c, op);
            else vfp_ldst(c, op);
        } else if (op & 0x10) {
            vfp_reg_transfer(c, op);
        } else {
            vfp_cdp(c, op);
        }
        return;
    }
    if (cp == 15 && cls == 7 && (op & 0x10)) { cp15(c, op); return; }
    arm11_undefined(c, op);
}

/* ───────────────────────── ARM: unconditional space ───────────────────────── */

static void arm_unconditional(arm11 *c, u32 op) {
    if ((op & 0x0E000000u) == 0x0A000000u) {   /* BLX imm */
        u32 off = (u32)((s32)(op << 8) >> 6) | ((op >> 23) & 2);
        c->r[14] = c->r[15] - 4;
        arm11_branch(c, (c->r[15] + off) | 1);
        return;
    }
    if ((op & 0x0D70F000u) == 0x0550F000u &&         /* PLD (no register-shifted form) */
        !((op & 0x02000010u) == 0x02000010u)) return;
    if (op == 0xF57FF01Fu) { c->excl_valid = 0; return; }   /* CLREX */
    if ((op & 0x0FFFFDFFu) == 0x01010000u) {        /* SETEND: big endian not supported */
        if (op & 0x200) arm11_undefined(c, op);
        return;
    }
    if ((op & 0x0FF10020u) == 0x01000000u) return;  /* CPS: no effect in user mode */
    arm11_undefined(c, op);
}

/* ───────────────────────── Thumb ───────────────────────── */

static void th_shift_imm(arm11 *c, u32 op) {
    int rd = op & 7;
    u32 shc = cflag(c);
    u32 r = shift_imm(c->r[(op >> 3) & 7], (op >> 11) & 3, (op >> 6) & 31, &shc);
    c->r[rd] = r;
    set_nzc(c, r, shc);
}

static void th_addsub(arm11 *c, u32 op) {
    u32 a = c->r[(op >> 3) & 7];
    u32 b = (op & 0x400) ? (op >> 6) & 7 : c->r[(op >> 6) & 7];
    c->r[op & 7] = (op & 0x200) ? op_sub(c, a, b, 1, 1) : op_add(c, a, b, 0, 1);
}

static void th_imm8(arm11 *c, u32 op) {
    int rd = (op >> 8) & 7;
    u32 imm = op & 0xFF;
    switch ((op >> 11) & 3) {
    case 0: c->r[rd] = imm; set_nz(c, imm); break;
    case 1: op_sub(c, c->r[rd], imm, 1, 1); break;
    case 2: c->r[rd] = op_add(c, c->r[rd], imm, 0, 1); break;
    default: c->r[rd] = op_sub(c, c->r[rd], imm, 1, 1); break;
    }
}

static void th_alu(arm11 *c, u32 op) {
    int rd = op & 7;
    u32 a = c->r[rd], b = c->r[(op >> 3) & 7], shc = cflag(c), r;
    switch ((op >> 6) & 15) {
    case 0x0: r = a & b; break;
    case 0x1: r = a ^ b; break;
    case 0x2: r = shift_reg(a, 0, b & 0xFF, &shc); break;
    case 0x3: r = shift_reg(a, 1, b & 0xFF, &shc); break;
    case 0x4: r = shift_reg(a, 2, b & 0xFF, &shc); break;
    case 0x5: c->r[rd] = op_add(c, a, b, cflag(c), 1); return;
    case 0x6: c->r[rd] = op_sub(c, a, b, cflag(c), 1); return;
    case 0x7: r = shift_reg(a, 3, b & 0xFF, &shc); break;
    case 0x8: set_nzc(c, a & b, shc); return;
    case 0x9: c->r[rd] = op_sub(c, 0, b, 1, 1); return;
    case 0xA: op_sub(c, a, b, 1, 1); return;
    case 0xB: op_add(c, a, b, 0, 1); return;
    case 0xC: r = a | b; break;
    case 0xD: r = a * b; c->r[rd] = r; set_nz(c, r); return;
    case 0xE: r = a & ~b; break;
    default: r = ~b; break;
    }
    c->r[rd] = r;
    set_nzc(c, r, shc);
}

static void th_hireg(arm11 *c, u32 op) {
    int rd = (op & 7) | ((op >> 4) & 8), rm = (op >> 3) & 15;
    u32 m = c->r[rm];
    switch ((op >> 8) & 3) {
    case 0: set_reg(c, rd, c->r[rd] + m); break;
    case 1: op_sub(c, c->r[rd], m, 1, 1); break;
    case 2: set_reg(c, rd, m); break;
    default:
        if (op & 0x80) c->r[14] = (c->r[15] - 2) | 1;   /* BLX */
        arm11_branch(c, m);
        break;
    }
}

static void th_ldr_pc(arm11 *c, u32 op) {
    c->r[(op >> 8) & 7] = rd32(c, (c->r[15] & ~3u) + (op & 0xFF) * 4);
}

static void th_ldst_reg(arm11 *c, u32 op) {
    u32 a = c->r[(op >> 3) & 7] + c->r[(op >> 6) & 7];
    int rd = op & 7;
    switch ((op >> 9) & 7) {
    case 0: wr32(c, a, c->r[rd]); excl_touch(c, a); break;
    case 1: wr16(c, a, c->r[rd]); excl_touch(c, a); break;
    case 2: wr8(c, a, c->r[rd]); excl_touch(c, a); break;
    case 3: c->r[rd] = (u32)(s8)rd8(c, a); break;
    case 4: c->r[rd] = rd32(c, a); break;
    case 5: c->r[rd] = rd16(c, a); break;
    case 6: c->r[rd] = rd8(c, a); break;
    default: c->r[rd] = (u32)(s16)rd16(c, a); break;
    }
}

static void th_ldst_imm(arm11 *c, u32 op) {
    int rd = op & 7, byte = (op >> 12) & 1;
    u32 off = (op >> 6) & 31;
    u32 a = c->r[(op >> 3) & 7] + (byte ? off : off * 4);
    if (op & 0x800) c->r[rd] = byte ? rd8(c, a) : rd32(c, a);
    else {
        if (byte) wr8(c, a, c->r[rd]);
        else wr32(c, a, c->r[rd]);
        excl_touch(c, a);
    }
}

static void th_ldst_half(arm11 *c, u32 op) {
    int rd = op & 7;
    u32 a = c->r[(op >> 3) & 7] + ((op >> 6) & 31) * 2;
    if (op & 0x800) c->r[rd] = rd16(c, a);
    else { wr16(c, a, c->r[rd]); excl_touch(c, a); }
}

static void th_ldst_sp(arm11 *c, u32 op) {
    int rd = (op >> 8) & 7;
    u32 a = c->r[13] + (op & 0xFF) * 4;
    if (op & 0x800) c->r[rd] = rd32(c, a);
    else { wr32(c, a, c->r[rd]); excl_touch(c, a); }
}

static void th_addr(arm11 *c, u32 op) {
    u32 base = (op & 0x800) ? c->r[13] : (c->r[15] & ~3u);
    c->r[(op >> 8) & 7] = base + (op & 0xFF) * 4;
}

static void th_misc(arm11 *c, u32 op) {
    switch ((op >> 8) & 15) {
    case 0x0: {
        u32 imm = (op & 0x7F) * 4;
        c->r[13] = (op & 0x80) ? c->r[13] - imm : c->r[13] + imm;
        return;
    }
    case 0x2: {
        u32 m = c->r[(op >> 3) & 7];
        int rd = op & 7;
        switch ((op >> 6) & 3) {
        case 0: c->r[rd] = (u32)(s32)(s16)m; break;
        case 1: c->r[rd] = (u32)(s32)(s8)m; break;
        case 2: c->r[rd] = m & 0xFFFF; break;
        default: c->r[rd] = m & 0xFF; break;
        }
        return;
    }
    case 0x4: case 0x5: {   /* PUSH */
        u32 list = (op & 0xFF) | ((op & 0x100) ? 0x4000 : 0);
        u32 a = c->r[13] - 4u * __builtin_popcount(list);
        c->r[13] = a;
        for (int i = 0; i < 15; i++) {
            if (list & (1u << i)) { wr32(c, a, c->r[i]); excl_touch(c, a); a += 4; }
        }
        return;
    }
    case 0xC: case 0xD: {   /* POP */
        u32 a = c->r[13];
        for (int i = 0; i < 8; i++) {
            if (op & (1u << i)) { c->r[i] = rd32(c, a); a += 4; }
        }
        if (op & 0x100) {
            u32 v = rd32(c, a);
            a += 4;
            c->r[13] = a;
            arm11_branch(c, v);
            return;
        }
        c->r[13] = a;
        return;
    }
    case 0x6:
        if ((op & 0xFFF7) == 0xB650) {          /* SETEND */
            if (op & 8) arm11_undefined(c, op);
            return;
        }
        if ((op & 0xFFE8) == 0xB660) return;    /* CPS */
        break;
    case 0xA: {
        u32 m = c->r[(op >> 3) & 7];
        int rd = op & 7;
        switch ((op >> 6) & 3) {
        case 0: c->r[rd] = __builtin_bswap32(m); return;
        case 1: c->r[rd] = ((m >> 8) & 0x00FF00FFu) | ((m << 8) & 0xFF00FF00u); return;
        case 3: c->r[rd] = (u32)(s32)(s16)(((m >> 8) & 0xFF) | ((m & 0xFF) << 8)); return;
        default: break;
        }
        break;
    }
    case 0xE:
        if (c->hooks.bkpt) { c->hooks.bkpt(c->user, c, c->r[15] - 4); return; }
        break;
    default:
        break;
    }
    arm11_undefined(c, op);
}

static void th_ldstm(arm11 *c, u32 op) {
    int rn = (op >> 8) & 7;
    u32 list = op & 0xFF;
    u32 a = c->r[rn];
    if (list == 0) { arm11_undefined(c, op); return; }
    if (op & 0x800) {
        for (int i = 0; i < 8; i++) {
            if (list & (1u << i)) { c->r[i] = rd32(c, a & ~3u); a += 4; }
        }
        if (!(list & (1u << rn))) c->r[rn] = a;
    } else {
        for (int i = 0; i < 8; i++) {
            if (list & (1u << i)) { wr32(c, a & ~3u, c->r[i]); excl_touch(c, a); a += 4; }
        }
        c->r[rn] = a;
    }
}

static void th_bcond(arm11 *c, u32 op) {
    u32 cond = (op >> 8) & 15;
    if (cond == 0xF) { call_svc(c, op & 0xFF); return; }
    if (cond == 0xE) { arm11_undefined(c, op); return; }
    if (cond_ok(c->cpsr, cond)) jump(c, c->r[15] + (u32)((s32)(s8)op * 2));
}

static void th_b(arm11 *c, u32 op) {
    jump(c, c->r[15] + (u32)(((s32)(op << 21)) >> 20));
}

static void th_bl_prefix(arm11 *c, u32 op) {
    c->r[14] = c->r[15] + (u32)(((s32)(op << 21)) >> 9);
}

static void th_bl_suffix(arm11 *c, u32 op) {
    u32 next = c->r[15] - 2;
    u32 target = c->r[14] + (op & 0x7FF) * 2;
    c->r[14] = next | 1;
    if (op & 0x1000) {
        jump(c, target);
    } else {                       /* BLX: to ARM */
        if (op & 1) { arm11_undefined(c, op); return; }
        c->cpsr &= ~PSR_T;
        c->pc = target & ~3u;
        c->branched = 1;
    }
}

/* ───────────────────────── decode tables ───────────────────────── */

static arm_fn arm_classify(u32 op) {
    u32 b74 = (op >> 4) & 15;
    switch ((op >> 25) & 7) {
    case 0:
        if ((b74 & 9) == 9) {
            if ((b74 & 6) == 0) return arm_mul_swp_excl;
            return arm_hdt;
        }
        if ((op & 0x01900000u) == 0x01000000u) {   /* misc space: bits 24-23 = 10, S = 0 */
            u32 sub = (op >> 21) & 3;
            if (b74 & 8) return arm_smulxy;        /* bit 7 = 1, bit 4 = 0 */
            switch (b74 & 7) {
            case 0: return sub & 1 ? arm_msr_reg : arm_mrs;
            case 1: return sub == 1 ? arm_bx : sub == 3 ? arm_clz : arm_undef;
            case 2: return sub == 1 ? arm_bx : arm_undef;     /* BXJ: no Jazelle, acts as BX */
            case 3: return sub == 1 ? arm_blx_reg : arm_undef;
            case 5: return arm_qarith;
            case 7: return sub == 1 ? arm_bkpt : arm_undef;
            default: return arm_undef;
            }
        }
        return (b74 & 1) ? arm_dp_shreg : arm_dp_shimm;
    case 1:
        if ((op & 0x01B00000u) == 0x01000000u) return arm_undef;   /* MOVW/MOVT are v6T2 */
        if ((op & 0x01B00000u) == 0x01200000u)   /* MSR imm, CPSR or SPSR, and hints */
            return arm_msr_imm;
        return arm_dp_imm;
    case 2: return arm_sdt_imm;
    case 3:
        if (b74 & 1) return arm_media;
        return arm_sdt_reg;
    case 4: return arm_bdt;
    case 5: return arm_b;
    case 6: return arm_coproc;
    default:
        if (op & (1u << 24)) return arm_svc;
        return arm_coproc;
    }
}

static th_fn th_classify(u32 op) {
    switch (op >> 13) {
    case 0: return ((op >> 11) & 3) == 3 ? th_addsub : th_shift_imm;
    case 1: return th_imm8;
    case 2:
        if ((op >> 10) == 0x10) return th_alu;
        if ((op >> 10) == 0x11) return th_hireg;
        if ((op >> 11) == 0x09) return th_ldr_pc;
        return th_ldst_reg;
    case 3: return th_ldst_imm;
    case 4: return (op & 0x1000) ? th_ldst_sp : th_ldst_half;
    case 5: return (op & 0x1000) ? th_misc : th_addr;
    case 6: return (op & 0x1000) ? th_bcond : th_ldstm;
    default:
        switch ((op >> 11) & 3) {
        case 0: return th_b;
        case 1: return th_bl_suffix;
        case 2: return th_bl_prefix;
        default: return th_bl_suffix;
        }
    }
}

static void build_tables(void) {
    for (u32 i = 0; i < 4096; i++) {
        u32 op = ((i >> 4) << 20) | ((i & 15) << 4);
        arm_table[i] = arm_classify(op);
    }
    for (u32 i = 0; i < 1024; i++) th_table[i] = th_classify(i << 6);
    tables_ready = 1;
}

/* ───────────────────────── run loop ───────────────────────── */

void arm11_init(arm11 *c, u8 **page_table, const arm11_hooks *hooks, void *user) {
    memset(c, 0, sizeof *c);
    c->pt = c->wpt = page_table;
    c->hooks = *hooks;
    c->user = user;
    if (!tables_ready) build_tables();   /* the tables are the same for every CPU */
    arm11_reset(c, 0, 0);
    const char *e = getenv("SPARK_N3DS_JIT");
    arm11_set_jit(c, !e ? 1 : e[0] == '0' ? 0 : !strcmp(e, "verify") ? 2 : 1);
}

void arm11_free(arm11 *c) {
    arm11_set_jit(c, 0);
    free(c->code_pages);
    c->code_pages = NULL;
}

/* code_pages stays when the JIT is turned off: its pages are still write-protected, and
 * the first write to each lifts it as usual */
int arm11_set_jit(arm11 *c, int on) {
    if (!on) {
        jit_free(c->jit);
        c->jit = NULL;
        return 0;
    }
    if (!c->code_pages) c->code_pages = calloc(ARM_PAGES, 1);
    if (!c->code_pages) return 0;
    if (!c->jit) c->jit = jit_new();
    if (c->jit) jit_set_verify(c->jit, on == 2);
    return c->jit != NULL;
}

int arm11_code_written(arm11 *c, u32 addr) {
    u32 page = addr >> ARM_PAGE_BITS;
    if (!arm11_code_page(c, page)) return 0;
    u8 *m = &c->code_pages[page];
    *m = (u8)((*m & 0xFE) + (*m < 0xFE ? 2 : 0));
    if (c->jit) jit_page_written(c->jit, page);
    c->branched = 1;   /* the running block may be the code that changed: leave it */
    return 1;
}

void arm11_jit_flush(arm11 *c) {
    if (c->jit) jit_clear(c->jit);
}

arm11_op arm11_arm_op(u32 op) {
    if (op >> 28 == 0xF) return arm_unconditional;
    return arm_table[((op >> 16) & 0xFF0) | ((op >> 4) & 15)];
}

arm11_op arm11_thumb_op(u32 op) { return th_table[(op & 0xFFFF) >> 6]; }

void arm11_reset(arm11 *c, u32 entry, int thumb) {
    memset(c->r, 0, sizeof c->r);
    memset(&c->vfp, 0, sizeof c->vfp);
    c->cpsr = PSR_USR;
    c->fpscr = 0;
    c->fpexc = 0x40000000u;   /* VFP enabled */
    c->excl_valid = 0;
    c->branched = 0;
    c->stop = 0;
    arm11_branch(c, entry | (thumb ? 1 : 0));
    c->branched = 0;
}

static inline void step(arm11 *c) {
    u32 pc = c->pc;
    c->branched = 0;
    if (c->cpsr & PSR_T) {
        u32 op = rd16(c, pc);
        c->r[15] = pc + 4;
        c->pc = pc + 2;
        th_table[op >> 6](c, op);
    } else {
        u32 op = rd32(c, pc);
        c->r[15] = pc + 8;
        c->pc = pc + 4;
        u32 cond = op >> 28;
        if (cond == 0xF) arm_unconditional(c, op);
        else if (cond == 0xE || cond_ok(c->cpsr, cond))
            arm_table[((op >> 16) & 0xFF0) | ((op >> 4) & 15)](c, op);
    }
    c->ticks++;
}

s64 arm11_run(arm11 *c, s64 n) {
    if (n <= 0) return 0;
    u64 start = c->ticks, end = start + (u64)n;
    c->stop = 0;
    c->jit_end = end;
    c->jit_link = NULL;
    vfp_host_enter(c);
    /* ticks counts as it goes, so a hook can read the time mid-run */
    while (c->ticks < end && !c->stop) {
        if (c->jit) {
            const jit_block *b = jit_find(c, c->pc, (c->cpsr & PSR_T) != 0);
            if (b) {
                if ((u64)b->n <= end - c->ticks) {
                    b->fn(c);
                    continue;
                }
                /* the block is longer than what is left of the slice: finish it here */
                while (c->ticks < end && !c->stop) step(c);
                break;
            }
        }
        step(c);
    }
    vfp_host_leave(c);
    return (s64)(c->ticks - start);
}
