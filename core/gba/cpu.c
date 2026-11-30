/* ARM7TDMI interpreter: ARM and Thumb instruction sets, banked registers, exceptions.
 * r[15] reads as the executing address + 8 (ARM) or + 4 (Thumb); s.pc is the next
 * instruction to execute and cpu_branch() redirects it. Decode is a table lookup:
 * ARM by bits 27-20 and 7-4 (4096 entries), Thumb by bits 15-6 (1024 entries). */
#define GBA_INTERNAL
#include "gba.h"

#define FN 0x80000000u
#define FZ 0x40000000u
#define FC 0x20000000u
#define FV 0x10000000u
#define FT 0x20u
#define CF(g) (((g)->s.cpsr >> 29) & 1)

static int bank_of(u32 mode) {
    switch (mode & 0x1F) {
    case M_FIQ: return 1;
    case M_IRQ: return 2;
    case M_SVC: return 3;
    case M_ABT: return 4;
    case M_UND: return 5;
    default: return 0;
    }
}

void cpu_set_mode(G *g, u32 mode) {
    gba_state *s = &g->s;
    u32 old = s->cpsr & 0x1F;
    mode &= 0x1F;
    if (old == mode) return;
    int oi = bank_of(old), ni = bank_of(mode);
    if (oi != ni) {
        s->bank_sp[oi] = s->r[13];
        s->bank_lr[oi] = s->r[14];
        s->bank_spsr[oi] = s->spsr;
        if (old == M_FIQ) {
            for (int i = 0; i < 5; i++) { s->bank_fiq[i] = s->r[8 + i]; s->r[8 + i] = s->bank_usr[i]; }
        } else if (mode == M_FIQ) {
            for (int i = 0; i < 5; i++) { s->bank_usr[i] = s->r[8 + i]; s->r[8 + i] = s->bank_fiq[i]; }
        }
        s->r[13] = s->bank_sp[ni];
        s->r[14] = s->bank_lr[ni];
        s->spsr = ni ? s->bank_spsr[ni] : s->cpsr;
    }
    s->cpsr = (s->cpsr & ~0x1Fu) | mode;
}

static void cpu_set_cpsr(G *g, u32 v) {
    cpu_set_mode(g, v | 0x10);
    g->s.cpsr = v | 0x10;
}

static inline int has_spsr(G *g) { return bank_of(g->s.cpsr) != 0; }

static inline int code_cost(G *g, u32 addr, int thumb, int seq) {
    u32 r = (addr >> 24) & 15;
    if (addr >> 28) return 1;
    if (seq && r >= 8 && r <= 0xD && (IO(0x204) & 0x4000)) return thumb ? 1 : 2;
    return thumb ? (seq ? g->s.ws_s16[r] : g->s.ws_n16[r]) : (seq ? g->s.ws_s32[r] : g->s.ws_n32[r]);
}

void cpu_branch(G *g, u32 addr) {
    int thumb = (g->s.cpsr & FT) != 0;
    addr &= thumb ? ~1u : ~3u;
    g->s.pc = addr;
    g->s.branched = 1;   /* cpu_run refills the pipeline: N + S fetch */
}

static void cpu_exception(G *g, u32 vector, u32 mode, u32 lr) {
    u32 old = g->s.cpsr;
    cpu_set_mode(g, mode);
    g->s.spsr = old;
    g->s.r[14] = lr;
    g->s.cpsr = (g->s.cpsr & ~FT) | 0x80;
    cpu_branch(g, vector);
}

static void cpu_irq(G *g) {
    cpu_exception(g, 0x18, M_IRQ, g->s.pc + 4);
}

static inline void set_reg(G *g, int rd, u32 v) {
    if (rd == 15) cpu_branch(g, v);
    else g->s.r[rd] = v;
}

static inline void set_nz(G *g, u32 res) {
    g->s.cpsr = (g->s.cpsr & ~(FN | FZ)) | (res & FN) | (res ? 0 : FZ);
}

static inline void set_nzc(G *g, u32 res, u32 c) {
    g->s.cpsr = (g->s.cpsr & ~(FN | FZ | FC)) | (res & FN) | (res ? 0 : FZ) | (c ? FC : 0);
}

static inline u32 op_add(G *g, u32 a, u32 b, u32 cin, int sflag) {
    u64 r = (u64)a + b + cin;
    u32 res = (u32)r;
    if (sflag) {
        u32 v = (~(a ^ b) & (a ^ res)) >> 31;
        g->s.cpsr = (g->s.cpsr & 0x0FFFFFFF) | (res & FN) | (res ? 0 : FZ) |
                    ((r >> 32) ? FC : 0) | (v ? FV : 0);
    }
    return res;
}

/* a - b - !cin, with C = no borrow */
static inline u32 op_sub(G *g, u32 a, u32 b, u32 cin, int sflag) {
    u32 res = a - b - (cin ^ 1);
    if (sflag) {
        int c = (u64)a >= (u64)b + (cin ^ 1);
        u32 v = ((a ^ b) & (a ^ res)) >> 31;
        g->s.cpsr = (g->s.cpsr & 0x0FFFFFFF) | (res & FN) | (res ? 0 : FZ) | (c ? FC : 0) | (v ? FV : 0);
    }
    return res;
}

static inline int mul_cycles(u32 rs) {
    if ((rs >> 8) == 0 || (rs >> 8) == 0xFFFFFF) return 1;
    if ((rs >> 16) == 0 || (rs >> 16) == 0xFFFF) return 2;
    if ((rs >> 24) == 0 || (rs >> 24) == 0xFF) return 3;
    return 4;
}

/* ─────────────────────────── ARM ─────────────────────────── */

static inline u32 sh_imm(G *g, u32 op, u32 *carry) {
    u32 rm = g->s.r[op & 15];
    int amt = (op >> 7) & 31;
    u32 c = CF(g);
    switch ((op >> 5) & 3) {
    case 0:
        if (amt) { c = (rm >> (32 - amt)) & 1; rm <<= amt; }
        break;
    case 1:
        if (amt) { c = (rm >> (amt - 1)) & 1; rm >>= amt; }
        else { c = rm >> 31; rm = 0; }
        break;
    case 2:
        if (amt) { c = (rm >> (amt - 1)) & 1; rm = (u32)((s32)rm >> amt); }
        else { c = rm >> 31; rm = c ? 0xFFFFFFFFu : 0; }
        break;
    default:
        if (amt) { c = (rm >> (amt - 1)) & 1; rm = ror32(rm, amt); }
        else { u32 nc = rm & 1; rm = (c << 31) | (rm >> 1); c = nc; }
        break;
    }
    *carry = c;
    return rm;
}

static inline u32 shift_by_reg(u32 rm, int type, u32 amt, u32 *carry) {
    u32 c = *carry;
    switch (type) {
    case 0:
        if (amt == 0) break;
        if (amt < 32) { c = (rm >> (32 - amt)) & 1; rm <<= amt; }
        else if (amt == 32) { c = rm & 1; rm = 0; }
        else { c = 0; rm = 0; }
        break;
    case 1:
        if (amt == 0) break;
        if (amt < 32) { c = (rm >> (amt - 1)) & 1; rm >>= amt; }
        else if (amt == 32) { c = rm >> 31; rm = 0; }
        else { c = 0; rm = 0; }
        break;
    case 2:
        if (amt == 0) break;
        if (amt < 32) { c = (rm >> (amt - 1)) & 1; rm = (u32)((s32)rm >> amt); }
        else { c = rm >> 31; rm = c ? 0xFFFFFFFFu : 0; }
        break;
    default:
        if (amt == 0) break;
        amt &= 31;
        if (amt == 0) c = rm >> 31;
        else { c = (rm >> (amt - 1)) & 1; rm = ror32(rm, amt); }
        break;
    }
    *carry = c;
    return rm;
}

static void arm_dp_core(G *g, u32 op, u32 b, u32 shc) {
    int opc = (op >> 21) & 15;
    int sflag = (op >> 20) & 1;
    int rd = (op >> 12) & 15;
    u32 a = g->s.r[(op >> 16) & 15];
    u32 res = 0;
    int write = 1, logical = 1;
    u32 c = CF(g);
    int fl = sflag && rd != 15;
    switch (opc) {
    case 0x0: res = a & b; break;
    case 0x1: res = a ^ b; break;
    case 0x2: res = op_sub(g, a, b, 1, fl); logical = 0; break;
    case 0x3: res = op_sub(g, b, a, 1, fl); logical = 0; break;
    case 0x4: res = op_add(g, a, b, 0, fl); logical = 0; break;
    case 0x5: res = op_add(g, a, b, c, fl); logical = 0; break;
    case 0x6: res = op_sub(g, a, b, c, fl); logical = 0; break;
    case 0x7: res = op_sub(g, b, a, c, fl); logical = 0; break;
    case 0x8: res = a & b; write = 0; break;
    case 0x9: res = a ^ b; write = 0; break;
    case 0xA: op_sub(g, a, b, 1, 1); write = 0; logical = 0; break;
    case 0xB: op_add(g, a, b, 0, 1); write = 0; logical = 0; break;
    case 0xC: res = a | b; break;
    case 0xD: res = b; break;
    case 0xE: res = a & ~b; break;
    default: res = ~b; break;
    }
    if (sflag) {
        if (rd == 15 && has_spsr(g)) {
            /* also the "bad" TST/TEQ/CMP/CMN with Rd = 15: restores CPSR, no flush */
            cpu_set_cpsr(g, g->s.spsr);
        } else if (logical && !(rd == 15 && write)) {
            set_nzc(g, res, shc);
        }
    }
    if (write) set_reg(g, rd, res);
}

static void arm_dp_imm(G *g, u32 op) {
    int rot = ((op >> 8) & 15) * 2;
    u32 imm = ror32(op & 0xFF, rot);
    arm_dp_core(g, op, imm, rot ? imm >> 31 : CF(g));
}

static void arm_dp_regimm(G *g, u32 op) {
    u32 c;
    u32 b = sh_imm(g, op, &c);
    arm_dp_core(g, op, b, c);
}

static void arm_dp_regreg(G *g, u32 op) {
    u32 c = CF(g);
    int rmn = op & 15;
    u32 rm = g->s.r[rmn] + (rmn == 15 ? 4 : 0);
    u32 b = shift_by_reg(rm, (op >> 5) & 3, g->s.r[(op >> 8) & 15] & 0xFF, &c);
    g->s.r[15] += 4;          /* Rn = PC reads +12 here */
    g->s.now += 1;
    arm_dp_core(g, op, b, c);
}

static void arm_mrs(G *g, u32 op) {
    g->s.r[(op >> 12) & 15] = (op & (1 << 22)) ? (has_spsr(g) ? g->s.spsr : g->s.cpsr) : g->s.cpsr;
}

static void arm_msr_val(G *g, u32 op, u32 val) {
    u32 mask = 0;
    if (op & (1 << 19)) mask |= 0xFF000000u;
    if (op & (1 << 18)) mask |= 0x00FF0000u;
    if (op & (1 << 17)) mask |= 0x0000FF00u;
    if (op & (1 << 16)) mask |= 0x000000FFu;
    if (op & (1 << 22)) {
        if (has_spsr(g)) g->s.spsr = (g->s.spsr & ~mask) | (val & mask);
    } else {
        if ((g->s.cpsr & 0x1F) == M_USR) mask &= 0xFF000000u;
        u32 nv = (g->s.cpsr & ~mask) | (val & mask);
        nv = (nv & ~FT) | (g->s.cpsr & FT);
        cpu_set_cpsr(g, nv);
    }
}

static void arm_msr_reg(G *g, u32 op) { arm_msr_val(g, op, g->s.r[op & 15]); }
static void arm_msr_imm(G *g, u32 op) { arm_msr_val(g, op, ror32(op & 0xFF, ((op >> 8) & 15) * 2)); }

static void arm_mul(G *g, u32 op) {
    int rd = (op >> 16) & 15, rn = (op >> 12) & 15, rs = (op >> 8) & 15, rm = op & 15;
    u32 vs = g->s.r[rs];
    u32 res = g->s.r[rm] * vs;
    g->s.now += mul_cycles(vs);
    if (op & (1 << 21)) { res += g->s.r[rn]; g->s.now += 1; }
    g->s.r[rd] = res;
    if (op & (1 << 20)) set_nz(g, res);
}

static void arm_mull(G *g, u32 op) {
    int hi = (op >> 16) & 15, lo = (op >> 12) & 15, rs = (op >> 8) & 15, rm = op & 15;
    u32 vs = g->s.r[rs], vm = g->s.r[rm];
    u64 res = (op & (1 << 22)) ? (u64)((s64)(s32)vm * (s64)(s32)vs) : (u64)vm * vs;
    g->s.now += mul_cycles(vs) + 1;
    if (op & (1 << 21)) { res += ((u64)g->s.r[hi] << 32) | g->s.r[lo]; g->s.now += 1; }
    g->s.r[lo] = (u32)res;
    g->s.r[hi] = (u32)(res >> 32);
    if (op & (1 << 20))
        g->s.cpsr = (g->s.cpsr & ~(FN | FZ)) | ((res >> 63) ? FN : 0) | (res ? 0 : FZ);
}

static void arm_swp(G *g, u32 op) {
    int rn = (op >> 16) & 15, rd = (op >> 12) & 15, rm = op & 15;
    u32 addr = g->s.r[rn], v = g->s.r[rm], t;
    if (op & (1 << 22)) {
        t = bus_read8(g, addr);
        bus_write8(g, addr, (u8)v);
        g->s.now += 2 * bus_cost(g, addr, 0, 0) + 1;
    } else {
        t = ror32(bus_read32(g, addr), (addr & 3) * 8);
        bus_write32(g, addr, v);
        g->s.now += 2 * bus_cost(g, addr, 1, 0) + 1;
    }
    g->s.r[rd] = t;
}

static void arm_bx(G *g, u32 op) {
    u32 v = g->s.r[op & 15];
    if (v & 1) g->s.cpsr |= FT; else g->s.cpsr &= ~FT;
    cpu_branch(g, v);
}

static void arm_hdt(G *g, u32 op) {
    int p = (op >> 24) & 1, u = (op >> 23) & 1, w = (op >> 21) & 1, l = (op >> 20) & 1;
    int rn = (op >> 16) & 15, rd = (op >> 12) & 15, sh = (op >> 5) & 3;
    u32 off = (op & (1 << 22)) ? (((op >> 4) & 0xF0) | (op & 0xF)) : g->s.r[op & 15];
    u32 base = g->s.r[rn];
    u32 wb = u ? base + off : base - off;
    u32 addr = p ? wb : base;
    if (l) {
        u32 v;
        if (sh == 1) v = ror32(bus_read16(g, addr), (addr & 1) * 8);
        else if (sh == 2 || (addr & 1)) v = (u32)(s32)(s8)bus_read8(g, addr);
        else v = (u32)(s32)(s16)bus_read16(g, addr);
        g->s.now += bus_cost(g, addr, 0, 0) + 1;
        if (!p || w) g->s.r[rn] = wb;
        set_reg(g, rd, v);
    } else {
        if (sh == 1) {
            u32 v = g->s.r[rd] + (rd == 15 ? 4 : 0);
            bus_write16(g, addr, (u16)v);
            g->s.now += bus_cost(g, addr, 0, 0);
        }
        if (!p || w) g->s.r[rn] = wb;
    }
}

static void arm_sdt(G *g, u32 op) {
    int p = (op >> 24) & 1, u = (op >> 23) & 1, b = (op >> 22) & 1, w = (op >> 21) & 1, l = (op >> 20) & 1;
    int rn = (op >> 16) & 15, rd = (op >> 12) & 15;
    u32 off;
    if (op & (1 << 25)) { u32 c; off = sh_imm(g, op, &c); }
    else off = op & 0xFFF;
    u32 base = g->s.r[rn];
    u32 wb = u ? base + off : base - off;
    u32 addr = p ? wb : base;
    if (l) {
        u32 v = b ? bus_read8(g, addr) : ror32(bus_read32(g, addr), (addr & 3) * 8);
        g->s.now += bus_cost(g, addr, !b, 0) + 1;
        if (!p || w) g->s.r[rn] = wb;
        set_reg(g, rd, v);
    } else {
        u32 v = g->s.r[rd] + (rd == 15 ? 4 : 0);
        if (b) bus_write8(g, addr, (u8)v); else bus_write32(g, addr, v);
        g->s.now += bus_cost(g, addr, !b, 0);
        if (!p || w) g->s.r[rn] = wb;
    }
}

static void arm_bdt(G *g, u32 op) {
    int p = (op >> 24) & 1, u = (op >> 23) & 1, sb = (op >> 22) & 1, w = (op >> 21) & 1, l = (op >> 20) & 1;
    int rn = (op >> 16) & 15;
    u32 list = op & 0xFFFF;
    u32 base = g->s.r[rn];
    int n = __builtin_popcount(list);
    if (!list) { list = 0x8000; n = 16; }
    u32 start, wbv;
    if (u) { start = p ? base + 4 : base; wbv = base + 4 * n; }
    else { start = p ? base - 4 * n : base - 4 * n + 4; wbv = base - 4 * n; }
    u32 mode = g->s.cpsr & 0x1F;
    int user_bank = sb && !(l && (list & 0x8000)) && mode != M_USR && mode != M_SYS;
    if (user_bank) cpu_set_mode(g, M_USR);
    u32 addr = start;
    int seq = 0;
    if (l) {
        u32 pcv = 0;
        for (int i = 0; i < 16; i++) {
            if (!(list & (1u << i))) continue;
            u32 v = bus_read32(g, addr);
            g->s.now += bus_cost(g, addr, 1, seq);
            seq = 1;
            if (i == 15) pcv = v; else g->s.r[i] = v;
            addr += 4;
        }
        g->s.now += 1;
        if (user_bank) cpu_set_mode(g, mode);
        if (w && !(list & (1u << rn))) g->s.r[rn] = wbv;
        if (list & 0x8000) {
            if (sb && has_spsr(g)) cpu_set_cpsr(g, g->s.spsr);
            cpu_branch(g, pcv);
        }
    } else {
        int first = __builtin_ctz(list);
        for (int i = 0; i < 16; i++) {
            if (!(list & (1u << i))) continue;
            u32 v;
            if (i == 15) v = g->s.r[15] + 4;
            else if (i == rn && i != first && w) v = wbv;
            else v = g->s.r[i];
            bus_write32(g, addr, v);
            g->s.now += bus_cost(g, addr, 1, seq);
            seq = 1;
            addr += 4;
        }
        if (user_bank) cpu_set_mode(g, mode);
        if (w) g->s.r[rn] = wbv;
    }
}

static void arm_b(G *g, u32 op) {
    s32 off = (s32)(op << 8) >> 6;
    if (op & (1 << 24)) g->s.r[14] = g->s.exec + 4;
    cpu_branch(g, g->s.r[15] + (u32)off);
}

static void arm_swi(G *g, u32 op) {
    if (!g->real_bios) { hle_swi(g, (op >> 16) & 0xFF); return; }
    cpu_exception(g, 0x08, M_SVC, g->s.exec + 4);
}

static void arm_undef(G *g, u32 op) {
    (void)op;
    if (g->real_bios) cpu_exception(g, 0x04, M_UND, g->s.exec + 4);
}

static void arm_nop(G *g, u32 op) { (void)g; (void)op; }

/* ─────────────────────────── Thumb ─────────────────────────── */

static void th_shift(G *g, u16 op) {
    int amt = (op >> 6) & 31, rd = op & 7;
    u32 v = g->s.r[(op >> 3) & 7], c = CF(g);
    switch ((op >> 11) & 3) {
    case 0:
        if (amt) { c = (v >> (32 - amt)) & 1; v <<= amt; }
        break;
    case 1:
        if (amt) { c = (v >> (amt - 1)) & 1; v >>= amt; } else { c = v >> 31; v = 0; }
        break;
    default:
        if (amt) { c = (v >> (amt - 1)) & 1; v = (u32)((s32)v >> amt); }
        else { c = v >> 31; v = c ? 0xFFFFFFFFu : 0; }
        break;
    }
    g->s.r[rd] = v;
    set_nzc(g, v, c);
}

static void th_addsub(G *g, u16 op) {
    u32 b = (op & 0x400) ? (u32)((op >> 6) & 7) : g->s.r[(op >> 6) & 7];
    u32 a = g->s.r[(op >> 3) & 7];
    g->s.r[op & 7] = (op & 0x200) ? op_sub(g, a, b, 1, 1) : op_add(g, a, b, 0, 1);
}

static void th_imm(G *g, u16 op) {
    int rd = (op >> 8) & 7;
    u32 imm = op & 0xFF;
    switch ((op >> 11) & 3) {
    case 0: g->s.r[rd] = imm; set_nz(g, imm); break;
    case 1: op_sub(g, g->s.r[rd], imm, 1, 1); break;
    case 2: g->s.r[rd] = op_add(g, g->s.r[rd], imm, 0, 1); break;
    default: g->s.r[rd] = op_sub(g, g->s.r[rd], imm, 1, 1); break;
    }
}

static void th_alu(G *g, u16 op) {
    int rd = op & 7;
    u32 a = g->s.r[rd], b = g->s.r[(op >> 3) & 7], res, c;
    switch ((op >> 6) & 15) {
    case 0x0: res = a & b; g->s.r[rd] = res; set_nz(g, res); break;
    case 0x1: res = a ^ b; g->s.r[rd] = res; set_nz(g, res); break;
    case 0x2: case 0x3: case 0x4: case 0x7: {
        static const int types[8] = {0, 0, 0, 1, 2, 0, 0, 3};
        c = CF(g);
        res = shift_by_reg(a, types[(op >> 6) & 7], b & 0xFF, &c);
        g->s.r[rd] = res;
        set_nzc(g, res, c);
        g->s.now += 1;
        break;
    }
    case 0x5: g->s.r[rd] = op_add(g, a, b, CF(g), 1); break;
    case 0x6: g->s.r[rd] = op_sub(g, a, b, CF(g), 1); break;
    case 0x8: set_nz(g, a & b); break;
    case 0x9: g->s.r[rd] = op_sub(g, 0, b, 1, 1); break;
    case 0xA: op_sub(g, a, b, 1, 1); break;
    case 0xB: op_add(g, a, b, 0, 1); break;
    case 0xC: res = a | b; g->s.r[rd] = res; set_nz(g, res); break;
    case 0xD: res = a * b; g->s.now += mul_cycles(a); g->s.r[rd] = res; set_nz(g, res); break;
    case 0xE: res = a & ~b; g->s.r[rd] = res; set_nz(g, res); break;
    default: res = ~b; g->s.r[rd] = res; set_nz(g, res); break;
    }
}

static void th_hireg(G *g, u16 op) {
    int rs = ((op >> 3) & 7) | ((op >> 3) & 8);
    int rd = (op & 7) | ((op >> 4) & 8);
    u32 v = g->s.r[rs];
    switch ((op >> 8) & 3) {
    case 0: set_reg(g, rd, g->s.r[rd] + v); break;
    case 1: op_sub(g, g->s.r[rd], v, 1, 1); break;
    case 2: set_reg(g, rd, v); break;
    default:
        if (v & 1) g->s.cpsr |= FT; else g->s.cpsr &= ~FT;
        cpu_branch(g, v);
        break;
    }
}

static void th_ldr_pc(G *g, u16 op) {
    u32 addr = ((g->s.r[15]) & ~2u) + (op & 0xFF) * 4;
    g->s.r[(op >> 8) & 7] = bus_read32(g, addr);
    g->s.now += bus_cost(g, addr, 1, 0) + 1;
}

static void th_ldst_reg(G *g, u16 op) {
    int rd = op & 7;
    u32 addr = g->s.r[(op >> 3) & 7] + g->s.r[(op >> 6) & 7];
    switch ((op >> 10) & 3) {
    case 0: bus_write32(g, addr, g->s.r[rd]); g->s.now += bus_cost(g, addr, 1, 0); break;
    case 1: bus_write8(g, addr, (u8)g->s.r[rd]); g->s.now += bus_cost(g, addr, 0, 0); break;
    case 2: g->s.r[rd] = ror32(bus_read32(g, addr), (addr & 3) * 8); g->s.now += bus_cost(g, addr, 1, 0) + 1; break;
    default: g->s.r[rd] = bus_read8(g, addr); g->s.now += bus_cost(g, addr, 0, 0) + 1; break;
    }
}

static void th_ldst_sign(G *g, u16 op) {
    int rd = op & 7;
    u32 addr = g->s.r[(op >> 3) & 7] + g->s.r[(op >> 6) & 7];
    int code = (((op >> 10) & 1) << 1) | ((op >> 11) & 1);
    g->s.now += bus_cost(g, addr, 0, 0);
    switch (code) {
    case 0: bus_write16(g, addr, (u16)g->s.r[rd]); break;
    case 1: g->s.r[rd] = ror32(bus_read16(g, addr), (addr & 1) * 8); g->s.now++; break;
    case 2: g->s.r[rd] = (u32)(s32)(s8)bus_read8(g, addr); g->s.now++; break;
    default:
        if (addr & 1) g->s.r[rd] = (u32)(s32)(s8)bus_read8(g, addr);
        else g->s.r[rd] = (u32)(s32)(s16)bus_read16(g, addr);
        g->s.now++;
        break;
    }
}

static void th_ldst_imm(G *g, u16 op) {
    int rd = op & 7, off = (op >> 6) & 31;
    u32 base = g->s.r[(op >> 3) & 7];
    switch ((op >> 11) & 3) {
    case 0: { u32 a = base + off * 4; bus_write32(g, a, g->s.r[rd]); g->s.now += bus_cost(g, a, 1, 0); break; }
    case 1: { u32 a = base + off * 4; g->s.r[rd] = ror32(bus_read32(g, a), (a & 3) * 8); g->s.now += bus_cost(g, a, 1, 0) + 1; break; }
    case 2: { u32 a = base + off; bus_write8(g, a, (u8)g->s.r[rd]); g->s.now += bus_cost(g, a, 0, 0); break; }
    default: { u32 a = base + off; g->s.r[rd] = bus_read8(g, a); g->s.now += bus_cost(g, a, 0, 0) + 1; break; }
    }
}

static void th_ldst_half(G *g, u16 op) {
    int rd = op & 7;
    u32 a = g->s.r[(op >> 3) & 7] + ((op >> 6) & 31) * 2;
    g->s.now += bus_cost(g, a, 0, 0);
    if (op & 0x800) { g->s.r[rd] = ror32(bus_read16(g, a), (a & 1) * 8); g->s.now++; }
    else bus_write16(g, a, (u16)g->s.r[rd]);
}

static void th_ldst_sp(G *g, u16 op) {
    int rd = (op >> 8) & 7;
    u32 a = g->s.r[13] + (op & 0xFF) * 4;
    g->s.now += bus_cost(g, a, 1, 0);
    if (op & 0x800) { g->s.r[rd] = ror32(bus_read32(g, a), (a & 3) * 8); g->s.now++; }
    else bus_write32(g, a, g->s.r[rd]);
}

static void th_addr(G *g, u16 op) {
    u32 base = (op & 0x800) ? g->s.r[13] : (g->s.r[15] & ~2u);
    g->s.r[(op >> 8) & 7] = base + (op & 0xFF) * 4;
}

static void th_sp(G *g, u16 op) {
    u32 off = (op & 0x7F) * 4;
    if (op & 0x80) g->s.r[13] -= off; else g->s.r[13] += off;
}

static void th_pushpop(G *g, u16 op) {
    u32 list = op & 0xFF;
    int R = (op >> 8) & 1;
    int seq = 0;
    if (!(op & 0x800)) {                     /* PUSH */
        if (!list && !R) {
            g->s.r[13] -= 0x40;
            bus_write32(g, g->s.r[13], g->s.r[15] + 2);
            g->s.now += bus_cost(g, g->s.r[13], 1, 0);
            return;
        }
        int n = __builtin_popcount(list) + R;
        u32 a = g->s.r[13] - 4 * n;
        g->s.r[13] = a;
        for (int i = 0; i < 8; i++) {
            if (!(list & (1u << i))) continue;
            bus_write32(g, a, g->s.r[i]);
            g->s.now += bus_cost(g, a, 1, seq); seq = 1;
            a += 4;
        }
        if (R) { bus_write32(g, a, g->s.r[14]); g->s.now += bus_cost(g, a, 1, seq); }
    } else {                                 /* POP */
        u32 a = g->s.r[13];
        if (!list && !R) {
            u32 v = bus_read32(g, a);
            g->s.now += bus_cost(g, a, 1, 0) + 1;
            g->s.r[13] = a + 0x40;
            cpu_branch(g, v);
            return;
        }
        for (int i = 0; i < 8; i++) {
            if (!(list & (1u << i))) continue;
            g->s.r[i] = bus_read32(g, a);
            g->s.now += bus_cost(g, a, 1, seq); seq = 1;
            a += 4;
        }
        g->s.now += 1;
        if (R) {
            u32 v = bus_read32(g, a);
            g->s.now += bus_cost(g, a, 1, seq);
            a += 4;
            g->s.r[13] = a;
            cpu_branch(g, v);
        } else {
            g->s.r[13] = a;
        }
    }
}

static void th_ldstm(G *g, u16 op) {
    int rb = (op >> 8) & 7;
    u32 list = op & 0xFF;
    u32 a = g->s.r[rb];
    int seq = 0;
    if (!list) {
        if (op & 0x800) {
            u32 v = bus_read32(g, a);
            g->s.r[rb] = a + 0x40;
            cpu_branch(g, v);
        } else {
            bus_write32(g, a, g->s.r[15] + 2);
            g->s.r[rb] = a + 0x40;
        }
        g->s.now += bus_cost(g, a, 1, 0);
        return;
    }
    int n = __builtin_popcount(list);
    u32 wbv = a + 4 * n;
    if (op & 0x800) {
        for (int i = 0; i < 8; i++) {
            if (!(list & (1u << i))) continue;
            g->s.r[i] = bus_read32(g, a);
            g->s.now += bus_cost(g, a, 1, seq); seq = 1;
            a += 4;
        }
        g->s.now += 1;
        if (!(list & (1u << rb))) g->s.r[rb] = wbv;
    } else {
        int first = __builtin_ctz(list);
        for (int i = 0; i < 8; i++) {
            if (!(list & (1u << i))) continue;
            u32 v = (i == rb && i != first) ? wbv : g->s.r[i];
            bus_write32(g, a, v);
            g->s.now += bus_cost(g, a, 1, seq); seq = 1;
            a += 4;
        }
        g->s.r[rb] = wbv;
    }
}

static void th_bcond(G *g, u16 op) {
    int cond = (op >> 8) & 15;
    if (cond == 14) return;
    if ((g->cond_table[cond] >> (g->s.cpsr >> 28)) & 1)
        cpu_branch(g, g->s.r[15] + (u32)((s32)(s8)(op & 0xFF) * 2));
}

static void th_swi(G *g, u16 op) {
    if (!g->real_bios) { hle_swi(g, op & 0xFF); return; }
    cpu_exception(g, 0x08, M_SVC, g->s.exec + 2);
}

static void th_b(G *g, u16 op) {
    s32 off = (s32)((u32)(op & 0x7FF) << 21) >> 20;
    cpu_branch(g, g->s.r[15] + (u32)off);
}

static void th_bl(G *g, u16 op) {
    if (!(op & 0x800)) {
        s32 off = (s32)((u32)(op & 0x7FF) << 21) >> 9;
        g->s.r[14] = g->s.r[15] + (u32)off;
    } else {
        u32 next = g->s.exec + 2;
        cpu_branch(g, g->s.r[14] + ((op & 0x7FF) << 1));
        g->s.r[14] = next | 1;
    }
}

static void th_undef(G *g, u16 op) {
    (void)op;
    if (g->real_bios) cpu_exception(g, 0x04, M_UND, g->s.exec + 2);
}

/* ─────────────────────────── tables ─────────────────────────── */

void cpu_init_tables(G *g) {
    for (int i = 0; i < 4096; i++) {
        u32 hi = (u32)i >> 4, lo = (u32)i & 15;
        arm_fn f = arm_undef;
        switch (hi >> 5) {
        case 0:
            if (lo == 9) {
                if ((hi & 0xFC) == 0x00) f = arm_mul;
                else if ((hi & 0xF8) == 0x08) f = arm_mull;
                else if ((hi & 0xFB) == 0x10) f = arm_swp;
            } else if ((lo & 9) == 9) {
                f = arm_hdt;
            } else if (hi == 0x12 && lo == 1) {
                f = arm_bx;
            } else if ((hi & 0xF9) == 0x10 && lo == 0) {
                f = (hi & 2) ? arm_msr_reg : arm_mrs;
            } else if ((hi & 0x19) == 0x10) {
                f = arm_nop;
            } else {
                f = (lo & 1) ? arm_dp_regreg : arm_dp_regimm;
            }
            break;
        case 1:
            if ((hi & 0xFB) == 0x32) f = arm_msr_imm;
            else if ((hi & 0x19) == 0x10) f = arm_nop;
            else f = arm_dp_imm;
            break;
        case 2: f = arm_sdt; break;
        case 3: f = (lo & 1) ? arm_undef : arm_sdt; break;
        case 4: f = arm_bdt; break;
        case 5: f = arm_b; break;
        case 6: f = arm_undef; break;
        default: f = ((hi & 0xF0) == 0xF0) ? arm_swi : arm_undef; break;
        }
        g->arm_table[i] = f;
    }
    for (int i = 0; i < 1024; i++) {
        u16 op = (u16)(i << 6);
        thumb_fn f = th_undef;
        if ((op & 0xF800) == 0x1800) f = th_addsub;
        else if ((op & 0xE000) == 0x0000) f = th_shift;
        else if ((op & 0xE000) == 0x2000) f = th_imm;
        else if ((op & 0xFC00) == 0x4000) f = th_alu;
        else if ((op & 0xFC00) == 0x4400) f = th_hireg;
        else if ((op & 0xF800) == 0x4800) f = th_ldr_pc;
        else if ((op & 0xF200) == 0x5000) f = th_ldst_reg;
        else if ((op & 0xF200) == 0x5200) f = th_ldst_sign;
        else if ((op & 0xE000) == 0x6000) f = th_ldst_imm;
        else if ((op & 0xF000) == 0x8000) f = th_ldst_half;
        else if ((op & 0xF000) == 0x9000) f = th_ldst_sp;
        else if ((op & 0xF000) == 0xA000) f = th_addr;
        else if ((op & 0xFF00) == 0xB000) f = th_sp;
        else if ((op & 0xF600) == 0xB400) f = th_pushpop;
        else if ((op & 0xF000) == 0xC000) f = th_ldstm;
        else if ((op & 0xFF00) == 0xDF00) f = th_swi;
        else if ((op & 0xF000) == 0xD000) f = th_bcond;
        else if ((op & 0xF800) == 0xE000) f = th_b;
        else if ((op & 0xF000) == 0xF000) f = th_bl;
        g->thumb_table[i] = f;
    }
    for (int cond = 0; cond < 16; cond++) {
        u16 m = 0;
        for (int f = 0; f < 16; f++) {
            int n = (f >> 3) & 1, z = (f >> 2) & 1, c = (f >> 1) & 1, v = f & 1, ok;
            switch (cond) {
            case 0: ok = z; break;
            case 1: ok = !z; break;
            case 2: ok = c; break;
            case 3: ok = !c; break;
            case 4: ok = n; break;
            case 5: ok = !n; break;
            case 6: ok = v; break;
            case 7: ok = !v; break;
            case 8: ok = c && !z; break;
            case 9: ok = !c || z; break;
            case 10: ok = n == v; break;
            case 11: ok = n != v; break;
            case 12: ok = !z && n == v; break;
            case 13: ok = z || n != v; break;
            case 14: ok = 1; break;
            default: ok = 0; break;
            }
            if (ok) m |= (u16)(1u << f);
        }
        g->cond_table[cond] = m;
    }
}

void cpu_reset(G *g, int skip_bios) {
    gba_state *s = &g->s;
    for (int i = 0; i < 16; i++) s->r[i] = 0;
    s->cpsr = M_SVC | 0xC0;
    s->spsr = 0;
    if (skip_bios) {
        s->r[13] = 0x03007FE0;                /* SVC */
        cpu_set_mode(g, M_IRQ);
        s->r[13] = 0x03007FA0;
        cpu_set_mode(g, M_SYS);
        s->r[13] = 0x03007F00;
        s->cpsr = M_SYS;
        s->pc = 0x08000000;
    } else {
        s->pc = 0;
    }
    s->branched = 1;
}

void cpu_run(G *g, u64 target) {
    gba_state *s = &g->s;
    while (s->now < target) {
        if (s->halted) {
            if (IO(0x200) & IO(0x202) & 0x3FFF) {
                s->halted = 0;
            } else {
                u64 t = s->next_event < target ? s->next_event : target;
                if (t > s->now) s->now = t;
                if (s->now >= s->next_event) gba_events(g);
                continue;
            }
        }
        if (s->irq_line && !(s->cpsr & 0x80)) cpu_irq(g);
        u32 addr = s->pc;
        s->exec = addr;
        /* three-stage pipeline: the two opcodes after this one are already fetched, so
         * code that overwrites them still runs the old instructions (like hardware) */
        if (s->cpsr & FT) {
            if (s->branched) {
                s->branched = 0;
                s->pf[0] = bus_fetch16(g, addr, 0);
                s->pf[1] = bus_fetch16(g, addr + 2, 1);
            }
            u16 op = (u16)s->pf[0];
            s->pf[0] = s->pf[1];
            s->pf[1] = bus_fetch16(g, addr + 4, 1);
            s->pc = addr + 2;
            s->r[15] = addr + 4;
            g->thumb_table[op >> 6](g, op);
        } else {
            if (s->branched) {
                s->branched = 0;
                s->pf[0] = bus_fetch32(g, addr, 0);
                s->pf[1] = bus_fetch32(g, addr + 4, 1);
            }
            u32 op = s->pf[0];
            s->pf[0] = s->pf[1];
            s->pf[1] = bus_fetch32(g, addr + 8, 1);
            s->pc = addr + 4;
            s->r[15] = addr + 8;
            u32 cond = op >> 28;
            if (cond == 14 || ((g->cond_table[cond] >> (s->cpsr >> 28)) & 1))
                g->arm_table[((op >> 16) & 0xFF0) | ((op >> 4) & 0xF)](g, op);
        }
        if (s->now >= s->next_event) gba_events(g);
    }
}
