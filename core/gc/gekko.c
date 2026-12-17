/* Gekko, the GameCube's CPU: a PowerPC 750CXe (32-bit, big-endian) with Nintendo's paired
 * singles. An interpreter: one switch on the primary opcode, then on the extended opcode.
 *
 * Time: every instruction costs GEKKO_CPI CPU cycles, divides and the like a bit more. The timebase
 * ticks every 12 CPU cycles and DEC counts down with it.
 *
 * Memory: effective addresses go through BATs or the hashed page table (MSR[IR]/[DR]), with a
 * small direct-mapped cache of the results (gekko.h) so the common access is one tag compare.
 * MEM1 is read through gc_ram(); the locked cache (HID2[LCE], 0xE0000000) is served from
 * cpu.lcache; everything else goes to gc_read/gc_write.
 *
 * Not modelled: little-endian mode, the caches (all coherent; dcbz zeroes memory directly),
 * the performance monitor, FP exceptions delivered as traps (FEX is computed, but no program
 * exception comes of it), FPSCR[FR]/[FI]/[UX], non-IEEE mode, precise timing, IBAT4-7. FP
 * register results are exact; fres/frsqrte return a full-precision result where the chip
 * gives a 12-bit estimate.
 *
 * Written from the PowerPC programming environments manual and the 750CL user's manual. */
#include <stdio.h>
#include <stdlib.h>
#include "gc/gc.h"
#include "gc/gekko_fpu.h"

#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

enum { XER_SO = 0x80000000u, XER_OV = 0x40000000u, XER_CA = 0x20000000u };
enum { HID2_LSQE = 0x80000000u, HID2_WPE = 0x40000000u, HID2_PSE = 0x20000000u,
       HID2_LCE = 0x10000000u };
enum { MSR_MASK = 0x0005FF77u, MSR_XLATE = MSR_IR | MSR_DR | MSR_PR };
enum { ACC_FETCH = 0, ACC_READ = 1, ACC_WRITE = 2 };
#define LC_BASE 0xE0000000u
#define LC_SIZE 0x4000u

/* ── state helpers ── */

void gekko_tlb_flush(gc *g) { memset(g->cpu.tlb_tag, 0xFF, sizeof g->cpu.tlb_tag); }

static inline u64 timebase(gc *g) { return g->cycles / 12 + g->cpu.tb_off; }

static u32 dec_value(gc *g) {
    s64 d = (s64)(g->cpu.dec_cycle - g->cycles);
    if (d < 0) d -= 11;
    return (u32)(d / 12);
}

void gekko_set_irq(gc *g, int on) {
    g->cpu.irq = on != 0;
    if (on) g->cpu.run_limit = 0;
}

void gekko_reset(gc *g) {
    gekko *c = &g->cpu;
    gekko_jit_flush(g);
    memset(c, 0, sizeof *c);
    c->msr = MSR_IP;
    c->pc = 0xFFF00100u;
    gekko_tlb_flush(g);
}

static inline void msr_set(gekko *c, u32 v) {
    v &= MSR_MASK;
    if ((v ^ c->msr) & MSR_XLATE) memset(c->tlb_tag, 0xFF, sizeof c->tlb_tag);
    c->msr = v;
    c->run_limit = 0;
}

/* ── exceptions ── */

/* Takes an exception: SRR0 = where to resume, SRR1 = the MSR's low half plus cause bits */
static void take_exc(gc *g, u32 vec, u32 srr0, u32 bits) {
    gekko *c = &g->cpu;
    c->spr[SPR_SRR0] = srr0;
    c->spr[SPR_SRR1] = (c->msr & 0xFFFFu) | bits;
    msr_set(c, c->msr & (MSR_ME | MSR_IP));
    c->pc = ((c->msr & MSR_IP) ? 0xFFF00000u : 0u) + vec;
    c->reserve = 0;
}

/* the instruction that is executing (c->pc has already moved past it) */
static inline u32 cia(const gekko *c) { return c->pc - 4; }

static void exc_program(gc *g, u32 bits) { take_exc(g, 0x700, cia(&g->cpu), bits); }
static void exc_fpu(gc *g) { take_exc(g, 0x800, cia(&g->cpu), 0); }

static void exc_dsi(gc *g, u32 ea, u32 dsisr) {
    g->cpu.spr[SPR_DAR] = ea;
    g->cpu.spr[SPR_DSISR] = dsisr;
    take_exc(g, 0x300, cia(&g->cpu), 0);
}

/* DSISR for an alignment exception: bits of the faulting instruction, as the 750 reports them */
static void exc_align(gc *g, u32 ea, u32 insn) {
    u32 op = insn >> 26, d;
    int xform = op == 31 || op == 4 || op == 63 || op == 59;
    if (xform)
        d = (((insn >> 1) & 3) << 15) | (((insn >> 6) & 1) << 14) | (((insn >> 7) & 0xF) << 10);
    else
        d = (((insn >> 26) & 1) << 14) | (((insn >> 27) & 0xF) << 10);
    d |= (((insn >> 21) & 31) << 5) | ((insn >> 16) & 31);
    g->cpu.spr[SPR_DAR] = ea;
    g->cpu.spr[SPR_DSISR] = d;
    take_exc(g, 0x600, cia(&g->cpu), 0);
}

/* ── address translation ── */

static u32 peek32(gc *g, u32 pa) {
    u8 *p = gc_ram(g, pa);
    return p ? be32(p) : gc_read(g, pa, 4);
}
static void poke32(gc *g, u32 pa, u32 v) {
    u8 *p = gc_ram(g, pa);
    if (p) wbe32(p, v); else gc_write(g, pa, v, 4);
}

/* Segment + hashed page table. Returns 0 or fault bits (DSISR / SRR1 layout). */
static u32 pt_xlate(gc *g, u32 ea, int acc, int upd, u32 *pa, int *wr_ok) {
    gekko *c = &g->cpu;
    u32 sr = c->sr[ea >> 28];
    if (sr & 0x80000000u) return acc == ACC_FETCH ? 0x10000000u : 0x80000000u;
    if (acc == ACC_FETCH && (sr & 0x10000000u)) return 0x10000000u;
    u32 vsid = sr & 0xFFFFFFu, pidx = (ea >> 12) & 0xFFFFu;
    u32 hash = (vsid & 0x7FFFFu) ^ pidx, api = (ea >> 22) & 0x3F;
    u32 sdr1 = c->spr[SPR_SDR1], hmask = ((sdr1 & 0x1FFu) << 10) | 0x3FFu;
    u32 key = (c->msr & MSR_PR) ? (sr >> 29) & 1 : (sr >> 30) & 1;
    for (u32 sec = 0; sec < 2; sec++) {
        u32 h = sec ? ~hash & 0x7FFFFu : hash;
        u32 pteg = (sdr1 & 0xFFFF0000u & ~(hmask << 6)) | ((h & hmask) << 6);
        for (u32 i = 0; i < 8; i++) {
            u32 a = pteg + i * 8, w0 = peek32(g, a);
            if (!(w0 & 0x80000000u) || ((w0 >> 7) & 0xFFFFFFu) != vsid ||
                ((w0 >> 6) & 1) != sec || (w0 & 0x3F) != api)
                continue;
            u32 w1 = peek32(g, a + 4), pp = w1 & 3;
            int rd_allowed = key ? pp != 0 : 1;
            int wr_allowed = key ? pp == 2 : pp != 3;
            if (!(acc == ACC_WRITE ? wr_allowed : rd_allowed)) return 0x08000000u;
            u32 nw = w1 | 0x100u | (acc == ACC_WRITE ? 0x80u : 0);
            if (upd && nw != w1) poke32(g, a + 4, nw);
            *pa = (w1 & 0xFFFFF000u) | (ea & 0xFFFu);
            *wr_ok = (nw & 0x80u) != 0 && wr_allowed;
            return 0;
        }
    }
    return 0x40000000u;
}

/* Effective to physical. Returns 0 or fault bits. *wr_ok: a store may use the cached result */
static u32 xlate(gc *g, u32 ea, int acc, int upd, u32 *pa, int *wr_ok) {
    gekko *c = &g->cpu;
    *wr_ok = 1;
    if (!(c->msr & (acc == ACC_FETCH ? MSR_IR : MSR_DR))) { *pa = ea; return 0; }
    int pr = (c->msr & MSR_PR) != 0;
    u32 base = acc == ACC_FETCH ? SPR_IBAT0U : SPR_IBAT0U + 8;
    for (u32 i = 0; i < 4; i++) {
        u32 u = c->spr[base + 2 * i], l = c->spr[base + 2 * i + 1];
        if (!(u & (pr ? 1u : 2u))) continue;
        u32 mask = (((u >> 2) & 0x7FFu) << 17) | 0x1FFFFu;
        if ((ea ^ u) & 0xFFFE0000u & ~mask) continue;
        u32 pp = l & 3;
        if (pp == 0 || (acc == ACC_WRITE && pp != 2)) return 0x08000000u;
        *pa = (l & 0xFFFE0000u & ~mask) | (ea & mask);
        return 0;
    }
    return pt_xlate(g, ea, acc, upd, pa, wr_ok);
}

s64 gekko_translate(gc *g, u32 ea, int data, int write) {
    u32 pa; int w;
    int acc = !data ? ACC_FETCH : write ? ACC_WRITE : ACC_READ;
    return xlate(g, ea, acc, 0, &pa, &w) ? -1 : (s64)pa;
}

static int mem_fault(gc *g, u32 ea, u32 f, int acc) {
    gekko *c = &g->cpu;
    if (acc == ACC_FETCH) take_exc(g, 0x400, c->pc, f & 0x58000000u);
    else exc_dsi(g, ea, f | (acc == ACC_WRITE ? 0x02000000u : 0));
    return 1;
}

static int __attribute__((noinline)) tr_miss(gc *g, u32 ea, int acc, u32 *pa) {
    gekko *c = &g->cpu;
    int wr_ok;
    u32 f = xlate(g, ea, acc, 1, pa, &wr_ok);
    if (f) return mem_fault(g, ea, f, acc);
    u32 k = (ea >> 12) & 255, page = *pa & ~0xFFFu;
    if (acc == ACC_WRITE && !wr_ok) return 0;
    c->tlb_tag[acc][k] = ea >> 12; c->tlb_pa[acc][k] = page;
    if (acc == ACC_WRITE) { c->tlb_tag[ACC_READ][k] = ea >> 12; c->tlb_pa[ACC_READ][k] = page; }
    return 0;
}

static inline int tr(gc *g, u32 ea, int acc, u32 *pa) {
    gekko *c = &g->cpu;
    u32 k = (ea >> 12) & 255;
    if (likely(c->tlb_tag[acc][k] == ea >> 12)) {
        *pa = c->tlb_pa[acc][k] | (ea & 0xFFF);
        return 0;
    }
    return tr_miss(g, ea, acc, pa);
}

/* ── memory ── */

static inline int in_lc(const gekko *c, u32 pa) {
    return (pa - LC_BASE) < LC_SIZE && (c->spr[SPR_HID2] & HID2_LCE);
}
static inline u32 rd_host(const u8 *p, int size) {
    return size == 4 ? be32(p) : size == 2 ? be16(p) : p[0];
}
static inline void wr_host(u8 *p, int size, u32 v) {
    if (size == 4) wbe32(p, v); else if (size == 2) wbe16(p, (u16)v); else p[0] = (u8)v;
}

static u32 phys_rd(gc *g, u32 pa, int size) {
    gekko *c = &g->cpu;
    if (in_lc(c, pa)) return rd_host(c->lcache + (pa & (LC_SIZE - 1)), size);
    u8 *p = gc_ram(g, pa);
    return p ? rd_host(p, size) : gc_read(g, pa, size);
}
static void jit_page_write(gc *g, u32 pa);              /* gekko_jit.h: a store hit a page that holds recompiled blocks */
static void phys_wr(gc *g, u32 pa, u32 v, int size) {
    gekko *c = &g->cpu;
    if (in_lc(c, pa)) { wr_host(c->lcache + (pa & (LC_SIZE - 1)), size, v); return; }
    u8 *p = gc_ram(g, pa);
    if (p) { g->pgstamp[pa >> 12] = g->epoch; g->tex_vgen++; if (unlikely(g->jit_code[pa >> 12])) jit_page_write(g, pa); wr_host(p, size, v); } else gc_write(g, pa, v, size);
}

static int ld(gc *g, u32 ea, int size, u32 *v);

/* The instruction cache is not modelled, except for one habit: code that zeroes the
 * line it is running from with dcbz (the SDK reboot stub does) keeps executing the old
 * line on hardware. We keep the old copy of a line zeroed close to the pc, and serve
 * fetches from it until icbi or an HID0 ICFI. */
#define STALE_MAX 8
static struct { u32 pa; u8 d[32]; } stale[STALE_MAX];
static int stale_n, stale_next;

static int st(gc *g, u32 ea, int size, u32 v);

static u32 io_ctr;                                     /* bumped when a load or store leaves the MEM1 fast path (idle-loop detection) */

static int __attribute__((noinline)) ld_slow(gc *g, u32 ea, int size, u32 *v) {
    io_ctr++;
    if (size > 1 && (ea & 0xFFFu) > 0x1000u - (u32)size) {      /* straddles a page */
        u32 acc = 0, b;
        for (int i = 0; i < size; i++) {
            if (ld(g, ea + (u32)i, 1, &b)) return 1;
            acc = acc << 8 | b;
        }
        *v = acc;
        return 0;
    }
    u32 pa;
    if (tr(g, ea, ACC_READ, &pa)) return 1;
    *v = phys_rd(g, pa, size);
    return 0;
}

static int __attribute__((noinline)) st_slow(gc *g, u32 ea, int size, u32 v) {
    io_ctr++;
    if (size > 1 && (ea & 0xFFFu) > 0x1000u - (u32)size) {
        for (int i = 0; i < size; i++)
            if (st(g, ea + (u32)i, 1, v >> (8 * (size - 1 - i)))) return 1;
        return 0;
    }
    u32 pa;
    if (tr(g, ea, ACC_WRITE, &pa)) return 1;
    phys_wr(g, pa, v, size);
    return 0;
}

static inline int ld(gc *g, u32 ea, int size, u32 *v) {
    gekko *c = &g->cpu;
    u32 k = (ea >> 12) & 255;
    if (likely(c->tlb_tag[ACC_READ][k] == ea >> 12 && (ea & 0xFFFu) <= 0x1000u - (u32)size)) {
        u32 pa = c->tlb_pa[ACC_READ][k] | (ea & 0xFFF);
        if (likely(pa < MEM1_SIZE)) { *v = rd_host(g->mem1 + pa, size); return 0; }
    }
    return ld_slow(g, ea, size, v);
}

static inline int st(gc *g, u32 ea, int size, u32 v) {
    gekko *c = &g->cpu;
    u32 k = (ea >> 12) & 255;
    if (likely(c->tlb_tag[ACC_WRITE][k] == ea >> 12 && (ea & 0xFFFu) <= 0x1000u - (u32)size)) {
        u32 pa = c->tlb_pa[ACC_WRITE][k] | (ea & 0xFFF);
        if (likely(pa < MEM1_SIZE)) { g->pgstamp[pa >> 12] = g->epoch; g->tex_vgen++; if (unlikely(g->jit_code[pa >> 12])) jit_page_write(g, pa); wr_host(g->mem1 + pa, size, v); return 0; }
    }
    return st_slow(g, ea, size, v);
}

static int ld64(gc *g, u32 ea, u64 *v) {
    u32 hi, lo;
    if (ld(g, ea, 4, &hi) || ld(g, ea + 4, 4, &lo)) return 1;
    *v = (u64)hi << 32 | lo;
    return 0;
}
static int st64(gc *g, u32 ea, u64 v) {
    return st(g, ea, 4, (u32)(v >> 32)) || st(g, ea + 4, 4, (u32)v);
}

/* ── locked cache DMA ── */

static void lc_dma(gc *g) {
    gekko *c = &g->cpu;
    u32 u = c->spr[SPR_DMAU], l = c->spr[SPR_DMAL];
    u32 len = ((u & 0x1F) << 2) | ((l >> 2) & 3);
    if (!len) len = 128;
    u32 mem = u & 0xFFFFFFE0u, lc = l & 0x3FE0u;
    int load = (l >> 4) & 1;                       /* memory -> locked cache */
    for (u32 i = 0; i < len; i++) {
        u32 ma = mem + i * 32, la = (lc + i * 32) & (LC_SIZE - 1);
        u8 *p = gc_ram(g, ma);
        if (p && gc_ram(g, ma + 31)) {
            if (load) memcpy(c->lcache + la, p, 32); else { gc_dirty(g, ma, 32); memcpy(p, c->lcache + la, 32); }
        } else {
            for (u32 w = 0; w < 32; w += 4) {
                u32 a = (ma & ~0x1Fu) == 0x0C008000u ? ma & ~3u : ma + w;
                if (load) wbe32(c->lcache + la + w, gc_read(g, a, 4));
                else gc_write(g, a, be32(c->lcache + la + w), 4);
            }
        }
    }
    c->spr[SPR_DMAL] = l & ~3u;                    /* T and F clear when it's done */
}

/* ── integer helpers ── */

static inline u32 rotl(u32 x, u32 n) { n &= 31; return n ? (x << n) | (x >> (32 - n)) : x; }
static inline u32 mask32(u32 mb, u32 me) {
    u32 a = 0xFFFFFFFFu >> mb, b = 0xFFFFFFFFu << (31 - me);
    return mb <= me ? a & b : a | b;
}
static inline void set_ov(gekko *c, int ov) {
    c->xer = (c->xer & ~XER_OV) | (ov ? XER_OV | XER_SO : 0);
}
static inline void set_ca(gekko *c, int ca) { c->xer = (c->xer & ~XER_CA) | (ca ? XER_CA : 0); }
static inline void crf_set(gekko *c, u32 n, u32 v) {
    u32 sh = 28 - 4 * n;
    c->cr = (c->cr & ~(0xFu << sh)) | (v << sh);
}
static inline u32 crf_get(const gekko *c, u32 n) { return (c->cr >> (28 - 4 * n)) & 0xF; }
static inline void rc0(gekko *c, u32 r) {
    crf_set(c, 0, (r == 0 ? 2u : (s32)r < 0 ? 8u : 4u) | (c->xer >> 31));
}
static inline u32 addx(gekko *c, u32 a, u32 b, u32 cin, int setca, int oe) {
    u64 t = (u64)a + b + cin;
    u32 r = (u32)t;
    if (setca) set_ca(c, (int)(t >> 32));
    if (oe) set_ov(c, (int)(((a ^ r) & (b ^ r)) >> 31));
    return r;
}
static inline u32 cmp_s(const gekko *c, s32 a, s32 b) {
    return (a < b ? 8u : a > b ? 4u : 2u) | (c->xer >> 31);
}
static inline u32 cmp_u(const gekko *c, u32 a, u32 b) {
    return (a < b ? 8u : a > b ? 4u : 2u) | (c->xer >> 31);
}
static int trap_cond(u32 to, u32 a, u32 b) {
    return (((s32)a < (s32)b) && (to & 0x10)) || (((s32)a > (s32)b) && (to & 8)) ||
           (a == b && (to & 4)) || (a < b && (to & 2)) || (a > b && (to & 1));
}
static inline u32 bswap16(u32 v) { return ((v & 0xFF) << 8) | ((v >> 8) & 0xFF); }

/* ── floating point ── */

static void fp_raise(gekko *c, u32 bits) {
    u32 f = c->fpscr;
    if (bits & ~f & FP_STICKY) f |= FP_FX;
    c->fpscr = fp_summary(f | bits);
}

static void fp_apply_rn(gekko *c) { fesetround(fp_host_rm(c->fpscr & FP_RN)); }

enum { K_ADD, K_MUL, K_DIV, K_FMA };

/* The slow path for an arithmetic result that isn't finite: NaN propagation (operands in
 * the order A, B, C), the invalid-operation causes, overflow and divide by zero. */
static double __attribute__((noinline))
fp_fix(gekko *c, double r, double a, double b, double cc, int kind) {
    int an = isnan(a), bn = isnan(b), cn = isnan(cc);
    if (an || bn || cn) {
        u32 f = 0;
        if (is_snan(a) || is_snan(b) || is_snan(cc)) f = FP_VXSNAN;
        if (f) fp_raise(c, f);
        double n = an ? a : bn ? b : cc;
        return u2d(d2u(n) | 0x0008000000000000ull);
    }
    if (isnan(r)) {
        u32 f;
        switch (kind) {
        case K_MUL: f = FP_VXIMZ; break;
        case K_DIV: f = a == 0 ? FP_VXZDZ : FP_VXIDI; break;
        case K_FMA: f = ((isinf(a) && cc == 0) || (isinf(cc) && a == 0)) ? FP_VXIMZ : FP_VXISI; break;
        default: f = FP_VXISI; break;
        }
        fp_raise(c, f);
        return u2d(0x7FF8000000000000ull);
    }
    if (kind == K_DIV && b == 0 && !isinf(a)) { fp_raise(c, FP_ZX); return r; }
    if (!isinf(a) && !isinf(b) && !isinf(cc)) fp_raise(c, FP_OX | FP_XX);
    return r;
}

/* a finite result with a non-zero rounding error: XX, and UX when it is also tiny */
static void __attribute__((noinline)) fp_inexact(gekko *c, double r) {
    fp_raise(c, fabs(r) < 2.2250738585072014e-308 ? (FP_XX | FP_UX) : FP_XX);
}
static inline double f_add(gekko *c, double a, double b) {
    double r = a + b;
    if (unlikely(r - r != 0)) r = fp_fix(c, r, a, b, 0.0, K_ADD);
    else {
        double bb = r - a, err = (a - (r - bb)) + (b - bb);    /* two-sum error term */
        if (unlikely(err != 0)) fp_inexact(c, r);
    }
    return r;
}
static inline double f_sub(gekko *c, double a, double b) {
    double r = a - b;
    if (unlikely(r - r != 0)) r = fp_fix(c, r, a, b, 0.0, K_ADD);
    else {
        double nb = -b, bb = r - a, err = (a - (r - bb)) + (nb - bb);
        if (unlikely(err != 0)) fp_inexact(c, r);
    }
    return r;
}
static inline double f_mul(gekko *c, double a, double cc) {
    double r = a * cc;
    if (unlikely(r - r != 0)) r = fp_fix(c, r, a, 0.0, cc, K_MUL);
    else if (unlikely(fma(a, cc, -r) != 0 || (r == 0 && a != 0 && cc != 0))) fp_inexact(c, r);
    return r;
}
static inline double f_div(gekko *c, double a, double b) {
    double r = a / b;
    if (unlikely(r - r != 0)) r = fp_fix(c, r, a, b, 0.0, K_DIV);
    else if (unlikely(fma(-r, b, a) != 0)) fp_inexact(c, r);
    return r;
}
/* a*c + b */
static inline double f_fma(gekko *c, double a, double b, double cc) {
    double r = fma(a, cc, b);
    if (unlikely(r - r != 0)) r = fp_fix(c, r, a, b, cc, K_FMA);
    return r;
}
static inline double f_neg(double r) { return isnan(r) ? r : -r; }
static inline double f_single(gekko *c, double r) {
    double s = (double)(float)r;
    if (unlikely(s - s != 0) && r - r == 0) fp_raise(c, FP_OX | FP_XX);
    else if (unlikely(s != r) && r == r) fp_raise(c, fabs(s) < 1.17549435082228751e-38 ? (FP_XX | FP_UX) : FP_XX);
    return s;
}
static double f_sqrt(gekko *c, double a) {
    if (isnan(a)) {
        if (is_snan(a)) fp_raise(c, FP_VXSNAN);
        return u2d(d2u(a) | 0x0008000000000000ull);
    }
    if (a < 0) { fp_raise(c, FP_VXSQRT); return u2d(0x7FF8000000000000ull); }
    return sqrt(a);
}
static double f_res(gekko *c, double a) {
    if (isnan(a)) {
        if (is_snan(a)) fp_raise(c, FP_VXSNAN);
        return u2d(d2u(a) | 0x0008000000000000ull);
    }
    if (a == 0) { fp_raise(c, FP_ZX); return copysign(INFINITY, a); }
    return 1.0 / a;
}
static double f_rsqrte(gekko *c, double a) {
    if (isnan(a)) {
        if (is_snan(a)) fp_raise(c, FP_VXSNAN);
        return u2d(d2u(a) | 0x0008000000000000ull);
    }
    if (a == 0) { fp_raise(c, FP_ZX); return copysign(INFINITY, a); }
    if (a < 0) { fp_raise(c, FP_VXSQRT); return u2d(0x7FF8000000000000ull); }
    return 1.0 / sqrt(a);
}
/* FPRF from the result, FR and FI cleared */
static inline void fp_done(gekko *c, double r) {
    c->fpscr = (c->fpscr & ~(FP_FPRF | FP_FR | FP_FI)) | (fp_class(r) << 12);
}
static inline void fp_rc(gekko *c) {
    c->cr = (c->cr & ~0x0F000000u) | (((c->fpscr >> 28) & 0xF) << 24);
}

static void fcmp(gekko *c, u32 crf, double a, double b, int ordered) {
    u32 cc;
    if (isnan(a) || isnan(b)) {
        cc = 1;
        if (is_snan(a) || is_snan(b)) {
            fp_raise(c, FP_VXSNAN);
            if (ordered && !(c->fpscr & FP_VE)) fp_raise(c, FP_VXVC);
        } else if (ordered) fp_raise(c, FP_VXVC);
    } else cc = a < b ? 8 : a > b ? 4 : 2;
    c->fpscr = (c->fpscr & ~FP_FPRF) | (cc << 12);
    crf_set(c, crf, cc);
}

/* single-precision register writes: with HID2[PSE] the value goes to both halves */
static inline void wr_s(gekko *c, u32 d, double v) {
    c->ps0[d] = v;
    if (c->spr[SPR_HID2] & HID2_PSE) c->ps1[d] = v;
}

/* ── quantization (GQRs) ── */

static double dequant(u32 type, u32 scale, u32 raw) {
    double v;
    switch (type) {
    case 4: v = (double)(u8)raw; break;
    case 5: v = (double)(u16)raw; break;
    case 6: v = (double)(s8)raw; break;
    case 7: v = (double)(s16)raw; break;
    default: return f2d(raw);
    }
    int sc = (int)(scale ^ 0x20) - 0x20;
    return sc ? ldexp(v, -sc) : v;
}

static u32 quant(u32 type, u32 scale, double d) {
    if (type < 4 || type == 0) return d2f(d);
    int sc = (int)(scale ^ 0x20) - 0x20;
    if (sc) d = ldexp(d, sc);
    double lo, hi;
    switch (type) {
    case 4: lo = 0; hi = 255; break;
    case 5: lo = 0; hi = 65535; break;
    case 6: lo = -128; hi = 127; break;
    default: lo = -32768; hi = 32767; break;
    }
    if (isnan(d)) d = 0;
    if (d < lo) d = lo;
    if (d > hi) d = hi;
    return (u32)(s32)d;                        /* truncates toward zero */
}

static inline u32 q_size(u32 type) { return type >= 6 ? (type == 6 ? 1 : 2) : type >= 4 ? (type == 4 ? 1 : 2) : 4; }

static int psq_load(gc *g, u32 ea, u32 d, u32 w, u32 gi) {
    gekko *c = &g->cpu;
    u32 gqr = c->spr[SPR_GQR0 + gi], type = (gqr >> 16) & 7, scale = (gqr >> 24) & 0x3F;
    u32 sz = q_size(type), a, b = 0;
    if (ld(g, ea, (int)sz, &a)) return 1;
    if (!w && ld(g, ea + sz, (int)sz, &b)) return 1;
    c->ps0[d] = dequant(type, scale, a);
    c->ps1[d] = w ? 1.0 : dequant(type, scale, b);
    return 0;
}

static int psq_store(gc *g, u32 ea, u32 s, u32 w, u32 gi) {
    gekko *c = &g->cpu;
    u32 gqr = c->spr[SPR_GQR0 + gi], type = gqr & 7, scale = (gqr >> 8) & 0x3F;
    u32 sz = q_size(type);
    if (st(g, ea, (int)sz, quant(type, scale, c->ps0[s]))) return 1;
    if (!w && st(g, ea + sz, (int)sz, quant(type, scale, c->ps1[s]))) return 1;
    return 0;
}

/* ── SPRs ── */

static u32 spr_read(gc *g, u32 n) {
    gekko *c = &g->cpu;
    switch (n) {
    case SPR_XER: return c->xer;
    case SPR_LR: return c->lr;
    case SPR_CTR: return c->ctr;
    case SPR_DEC: return dec_value(g);
    case SPR_TBL_R: return (u32)timebase(g);
    case SPR_TBU_R: return (u32)(timebase(g) >> 32);
    case SPR_PVR: return 0x00083214u;
    default: return n < 1024 ? c->spr[n] : 0;
    }
}

static void spr_write(gc *g, u32 n, u32 v) {
    gekko *c = &g->cpu;
    switch (n) {
    case SPR_XER: c->xer = v & 0xE000007Fu; return;
    case SPR_LR: c->lr = v; return;
    case SPR_CTR: c->ctr = v; return;
    case SPR_DEC:
        c->dec_cycle = g->cycles + (u64)((s64)(s32)v * 12);
        c->dec_armed = !(v & 0x80000000u);
        c->run_limit = 0;
        return;
    case SPR_TBL_W: c->tb_off = ((timebase(g) & ~0xFFFFFFFFull) | v) - g->cycles / 12; return;
    case SPR_TBU_W: c->tb_off = ((timebase(g) & 0xFFFFFFFFull) | (u64)v << 32) - g->cycles / 12; return;
    case SPR_PVR: return;
    case SPR_HID0: if (v & 0x800u) { stale_n = 0; stale_next = 0; } c->spr[n] = v & ~0xC00u; return;     /* ICFI, DCFI clear themselves */
    case SPR_L2CR: c->spr[n] = v & ~1u; return;
    case SPR_DMAL:
        c->spr[n] = v;
        if (v & 2) lc_dma(g);
        return;
    default: break;
    }
    if (n >= 1024) return;
    c->spr[n] = v;
    if ((n >= SPR_IBAT0U && n < SPR_IBAT0U + 16) || n == SPR_SDR1) {
        memset(c->tlb_tag, 0xFF, sizeof c->tlb_tag);
        c->run_limit = 0;
    }
}

/* ── the interpreter ── */

#define RT ((insn >> 21) & 31)
#define RA ((insn >> 16) & 31)
#define RB ((insn >> 11) & 31)
#define FRC ((insn >> 6) & 31)
#define SIMM ((s32)(s16)insn)
#define EA_D ((RA ? r[RA] : 0) + (u32)SIMM)
#define EA_X ((RA ? r[RA] : 0) + r[RB])
#define EA_U (r[RA] + r[RB])
#define OE (insn & 0x400)
#define RC0(v) do { if (insn & 1) rc0(c, (v)); } while (0)
#define FPCHK do { if (unlikely(!(c->msr & MSR_FP))) { exc_fpu(g); goto next; } } while (0)
#define PSCHK do { FPCHK; if (unlikely(!(c->spr[SPR_HID2] & HID2_PSE))) { exc_program(g, 0x00080000u); goto next; } } while (0)
#define PRIV do { if (unlikely(c->msr & MSR_PR)) { exc_program(g, 0x00040000u); goto next; } } while (0)
#define F(x) do { if (x) goto next; } while (0)
#define AR(x) case (x): case (x) + 512

static void unknown(gc *g, u32 insn, u32 pc) {
    g->cpu.pc = pc;
    gc_stop(g, "Gekko: unknown instruction %08X at %08X", insn, pc);
}

/* Paired-single A-form arithmetic; returns 0 if xo isn't one */
static int ps_arith(gekko *c, u32 insn, u32 xo) {
    u32 d = RT, ra = RA, rb = RB, rcc = FRC;
    double a0 = c->ps0[ra], a1 = c->ps1[ra], b0 = c->ps0[rb], b1 = c->ps1[rb];
    double c0 = c->ps0[rcc], c1 = c->ps1[rcc], r0, r1;
    switch (xo) {
    case 18: r0 = f_div(c, a0, b0); r1 = f_div(c, a1, b1); break;
    case 20: r0 = f_sub(c, a0, b0); r1 = f_sub(c, a1, b1); break;
    case 21: r0 = f_add(c, a0, b0); r1 = f_add(c, a1, b1); break;
    case 23:
        c->ps0[d] = a0 >= 0 ? c0 : b0;
        c->ps1[d] = a1 >= 0 ? c1 : b1;
        return 1;
    case 24: r0 = f_res(c, b0); r1 = f_res(c, b1); break;
    case 25: r0 = f_mul(c, a0, c0); r1 = f_mul(c, a1, c1); break;
    case 26: r0 = f_rsqrte(c, b0); r1 = f_rsqrte(c, b1); break;
    case 28: r0 = f_fma(c, a0, -b0, c0); r1 = f_fma(c, a1, -b1, c1); break;
    case 29: r0 = f_fma(c, a0, b0, c0); r1 = f_fma(c, a1, b1, c1); break;
    case 30: r0 = f_neg(f_fma(c, a0, -b0, c0)); r1 = f_neg(f_fma(c, a1, -b1, c1)); break;
    case 31: r0 = f_neg(f_fma(c, a0, b0, c0)); r1 = f_neg(f_fma(c, a1, b1, c1)); break;
    case 10: r0 = f_add(c, a0, b1); r1 = c1; break;
    case 11: r0 = c0; r1 = f_add(c, a0, b1); break;
    case 12: r0 = f_mul(c, a0, c0); r1 = f_mul(c, a1, c0); break;
    case 13: r0 = f_mul(c, a0, c1); r1 = f_mul(c, a1, c1); break;
    case 14: r0 = f_fma(c, a0, b0, c0); r1 = f_fma(c, a1, b1, c0); break;
    case 15: r0 = f_fma(c, a0, b0, c1); r1 = f_fma(c, a1, b1, c1); break;
    default: return 0;
    }
    r0 = f_single(c, r0);
    r1 = f_single(c, r1);
    fp_done(c, r0);
    c->ps0[d] = r0;
    c->ps1[d] = r1;
    return 1;
}

/* Scalar A-form arithmetic (opcodes 59 and 63); returns 0 if xo isn't one */
static int fp_arith(gekko *c, u32 insn, u32 xo, int single) {
    u32 d = RT;
    double a = c->ps0[RA], b = c->ps0[RB], cc = c->ps0[FRC], r;
    switch (xo) {
    case 18: r = f_div(c, a, b); break;
    case 20: r = f_sub(c, a, b); break;
    case 21: r = f_add(c, a, b); break;
    case 22: r = f_sqrt(c, b); break;
    case 23:
        if (single) return 0;
        c->ps0[d] = a >= 0 ? cc : b;
        return 1;
    case 24:
        if (!single) return 0;
        r = f_res(c, b);
        break;
    case 25: r = f_mul(c, a, cc); break;
    case 26:
        if (single) return 0;
        r = f_rsqrte(c, b);
        break;
    case 28: r = f_fma(c, a, -b, cc); break;
    case 29: r = f_fma(c, a, b, cc); break;
    case 30: r = f_neg(f_fma(c, a, -b, cc)); break;
    case 31: r = f_neg(f_fma(c, a, b, cc)); break;
    default: return 0;
    }
    if (single) r = f_single(c, r);
    fp_done(c, r);
    if (single) wr_s(c, d, r); else c->ps0[d] = r;
    return 1;
}

/* ── idle loops ──
 * A short loop of loads, compares and branches that finds the same state two passes in a row
 * (same registers, nothing written, nothing read from outside MEM1) will find it again on every
 * pass until the next event, so the passes are skipped in one step: the cycle count moves on by
 * whole passes and nothing else changes. The state after the skip is the one the passes would have left. */
#define IDLE_MAX 128                                   /* longest loop, in bytes */
static struct {
    u32 T, B;                                          /* loop head, and the branch that closes it */
    int valid;                                         /* the body passed the scan */
    u32 nfail, wait;
    u32 io, vgen;
    u64 cyc;
    u32 gpr[32], cr, xer, lr, ctr;
} idl;

static int idle_op_ok(u32 insn, u32 pc, u32 T, u32 B) {
    switch (insn >> 26) {
    case 7: case 8: case 10: case 11: case 12: case 13: case 14: case 15:
    case 20: case 21: case 23: case 24: case 25: case 26: case 27: case 28: case 29:
    case 32: case 33: case 34: case 35: case 40: case 41: case 42: case 43:
        return 1;
    case 16: case 18: {
        if (insn & 3) return 0;                        /* link or absolute */
        u32 tgt = pc + (insn >> 26 == 16 ? (u32)(s32)(s16)(insn & 0xFFFC) : (u32)(((s32)(insn << 6)) >> 6) & ~3u);
        return tgt >= T && tgt <= B;
    }
    case 31:
        switch ((insn >> 1) & 0x3FF) {
        case 0: case 32: case 40: case 28: case 60: case 124: case 444: case 316: case 284: case 476: case 412:
        case 24: case 536: case 792: case 26: case 954: case 922: case 104: case 266: case 8: case 10: case 138: case 136:
        case 202: case 235: case 11: case 459: case 23: case 55: case 87: case 119: case 279: case 311: case 343: case 375:
            return 1;
        default: return 0;
        }
    default: return 0;
    }
}

static int idle_scan(const u8 *pg, u32 T, u32 B) {
    for (u32 a = T; a <= B; a += 4) if (!idle_op_ok(be32(pg + (a & 0xFFF)), a, T, B)) return 0;
    return 1;
}

static void idle_snap(gc *g) {
    gekko *c = &g->cpu;
    memcpy(idl.gpr, c->gpr, sizeof idl.gpr);
    idl.cr = c->cr; idl.xer = c->xer; idl.lr = c->lr; idl.ctr = c->ctr;
    idl.io = io_ctr; idl.vgen = g->tex_vgen; idl.cyc = g->cycles;
}

static void __attribute__((noinline)) idle_arrive(gc *g, const u8 *pg, u32 T, u32 B) {
    gekko *c = &g->cpu;
    if (idl.T != T || idl.B != B) {
        idl.T = T; idl.B = B; idl.nfail = 0; idl.wait = 0;
        idl.valid = ((T ^ B) >> 12) == 0 && idle_scan(pg, T, B);
        if (idl.valid) idle_snap(g);
        return;
    }
    if (!idl.valid) return;
    if (idl.wait) { if (--idl.wait == 0) idle_snap(g); return; }       /* back off after a change; the pass before the next compare is a fresh snapshot */
    if (idl.io == io_ctr && idl.vgen == g->tex_vgen && idl.cr == c->cr && idl.xer == c->xer && idl.lr == c->lr &&
        idl.ctr == c->ctr && !memcmp(idl.gpr, c->gpr, sizeof idl.gpr)) {
        u64 P = g->cycles - idl.cyc, lim = c->run_limit;
        if (P && P <= GEKKO_CPI * ((B - T) / 4 + 1) && g->cycles < lim) g->cycles += (lim - g->cycles) / P * P;
        idl.cyc = g->cycles;
        return;
    }
    idle_snap(g);
    idl.nfail++;
    idl.wait = (1u << (idl.nfail < 6 ? idl.nfail : 6)) - 1;
}

/* One instruction, exactly as the interpreter runs it (the JIT calls it for what it does not compile). */
static inline __attribute__((always_inline)) void exec_one(gc *g, u32 insn, u32 pc, u32 pg_tag, const u8 *pg) {
    gekko *c = &g->cpu;
    u32 *r = c->gpr;
    g->cycles += GEKKO_CPI;
    c->pc = pc + 4;

    switch (insn >> 26) {
    case 3: {                                          /* twi */
        if (trap_cond(RT, r[RA], (u32)SIMM)) exc_program(g, 0x00020000u);
        break;
    }
    case 7: r[RT] = (u32)((s32)r[RA] * SIMM); break;   /* mulli */
    case 8: r[RT] = addx(c, ~r[RA], (u32)SIMM, 1, 1, 0); break;  /* subfic */
    case 10: crf_set(c, (insn >> 23) & 7, cmp_u(c, r[RA], insn & 0xFFFF)); break;
    case 11: crf_set(c, (insn >> 23) & 7, cmp_s(c, (s32)r[RA], SIMM)); break;
    case 12: r[RT] = addx(c, r[RA], (u32)SIMM, 0, 1, 0); break;      /* addic */
    case 13: { u32 v = addx(c, r[RA], (u32)SIMM, 0, 1, 0); r[RT] = v; rc0(c, v); break; }
    case 14: r[RT] = (RA ? r[RA] : 0) + (u32)SIMM; break;
    case 15: r[RT] = (RA ? r[RA] : 0) + (insn << 16); break;
    case 16: {                                         /* bc */
        u32 bo = RT;
        if (!(bo & 4)) c->ctr--;
        int ok = ((bo & 4) || ((c->ctr != 0) == !(bo & 2))) &&
                 ((bo & 0x10) || (((c->cr >> (31 - RA)) & 1) == ((bo >> 3) & 1)));
        if (insn & 1) c->lr = pc + 4;
        if (!ok && pc == idl.B) idl.T = ~0u;           /* the loop was left */
        if (ok) {
            u32 d = (u32)(s32)(s16)(insn & 0xFFFC);
            c->pc = (insn & 2) ? d : pc + d;
            if (unlikely(c->pc <= pc) && pc - c->pc <= IDLE_MAX && (bo & 4) && !(insn & 3) && (pc >> 12) == pg_tag && !stale_n)
                idle_arrive(g, pg, c->pc, pc);
        }
        break;
    }
    case 17: take_exc(g, 0xC00, c->pc, 0); break;      /* sc */
    case 18: {                                         /* b */
        u32 d = (u32)(((s32)(insn << 6)) >> 6) & ~3u;
        if (insn & 1) c->lr = pc + 4;
        c->pc = (insn & 2) ? d : pc + d;
        if (unlikely(c->pc <= pc) && pc - c->pc <= IDLE_MAX && !(insn & 3) && (pc >> 12) == pg_tag && !stale_n)
            idle_arrive(g, pg, c->pc, pc);
        break;
    }
    case 19:
        switch ((insn >> 1) & 0x3FF) {
        case 0: crf_set(c, (insn >> 23) & 7, crf_get(c, (insn >> 18) & 7)); break;   /* mcrf */
        case 16: case 528: {                           /* bclr, bcctr */
            int isctr = ((insn >> 1) & 0x3FF) == 528;
            u32 bo = RT, target = (isctr ? c->ctr : c->lr) & ~3u;
            if (!isctr && !(bo & 4)) c->ctr--;
            int ok = (isctr || (bo & 4) || ((c->ctr != 0) == !(bo & 2))) &&
                     ((bo & 0x10) || (((c->cr >> (31 - RA)) & 1) == ((bo >> 3) & 1)));
            if (insn & 1) c->lr = pc + 4;
            if (ok) c->pc = target;
            break;
        }
        case 50:                                       /* rfi */
            PRIV;
            msr_set(c, c->spr[SPR_SRR1] & 0xFF77u);
            c->pc = c->spr[SPR_SRR0] & ~3u;
            break;
        case 150: break;                               /* isync */
        case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449: {
            u32 xo = (insn >> 1) & 0x3FF;
            u32 a = (c->cr >> (31 - RA)) & 1, b = (c->cr >> (31 - RB)) & 1, v;
            switch (xo) {
            case 33: v = !(a | b); break;
            case 129: v = a & !b; break;
            case 193: v = a ^ b; break;
            case 225: v = !(a & b); break;
            case 257: v = a & b; break;
            case 289: v = !(a ^ b); break;
            case 417: v = a | !b; break;
            default: v = a | b; break;
            }
            u32 bit = 31 - RT;
            c->cr = (c->cr & ~(1u << bit)) | (v << bit);
            break;
        }
        default: unknown(g, insn, pc); break;
        }
        break;
    case 20: {                                         /* rlwimi */
        u32 m = mask32((insn >> 6) & 31, (insn >> 1) & 31);
        u32 v = (rotl(r[RT], RB) & m) | (r[RA] & ~m);
        r[RA] = v; RC0(v);
        break;
    }
    case 21: {                                         /* rlwinm */
        u32 v = rotl(r[RT], RB) & mask32((insn >> 6) & 31, (insn >> 1) & 31);
        r[RA] = v; RC0(v);
        break;
    }
    case 23: {                                         /* rlwnm */
        u32 v = rotl(r[RT], r[RB]) & mask32((insn >> 6) & 31, (insn >> 1) & 31);
        r[RA] = v; RC0(v);
        break;
    }
    case 24: r[RA] = r[RT] | (insn & 0xFFFF); break;
    case 25: r[RA] = r[RT] | (insn << 16); break;
    case 26: r[RA] = r[RT] ^ (insn & 0xFFFF); break;
    case 27: r[RA] = r[RT] ^ (insn << 16); break;
    case 28: { u32 v = r[RT] & (insn & 0xFFFF); r[RA] = v; rc0(c, v); break; }
    case 29: { u32 v = r[RT] & (insn << 16); r[RA] = v; rc0(c, v); break; }

    case 32: { u32 v; F(ld(g, EA_D, 4, &v)); r[RT] = v; break; }
    case 33: { u32 ea = r[RA] + (u32)SIMM, v; F(ld(g, ea, 4, &v)); r[RT] = v; r[RA] = ea; break; }
    case 34: { u32 v; F(ld(g, EA_D, 1, &v)); r[RT] = v; break; }
    case 35: { u32 ea = r[RA] + (u32)SIMM, v; F(ld(g, ea, 1, &v)); r[RT] = v; r[RA] = ea; break; }
    case 36: F(st(g, EA_D, 4, r[RT])); break;
    case 37: { u32 ea = r[RA] + (u32)SIMM; F(st(g, ea, 4, r[RT])); r[RA] = ea; break; }
    case 38: F(st(g, EA_D, 1, r[RT])); break;
    case 39: { u32 ea = r[RA] + (u32)SIMM; F(st(g, ea, 1, r[RT])); r[RA] = ea; break; }
    case 40: { u32 v; F(ld(g, EA_D, 2, &v)); r[RT] = v; break; }
    case 41: { u32 ea = r[RA] + (u32)SIMM, v; F(ld(g, ea, 2, &v)); r[RT] = v; r[RA] = ea; break; }
    case 42: { u32 v; F(ld(g, EA_D, 2, &v)); r[RT] = (u32)(s32)(s16)v; break; }
    case 43: { u32 ea = r[RA] + (u32)SIMM, v; F(ld(g, ea, 2, &v)); r[RT] = (u32)(s32)(s16)v; r[RA] = ea; break; }
    case 44: F(st(g, EA_D, 2, r[RT])); break;
    case 45: { u32 ea = r[RA] + (u32)SIMM; F(st(g, ea, 2, r[RT])); r[RA] = ea; break; }
    case 46: {                                         /* lmw */
        u32 ea = EA_D;
        if (ea & 3) { exc_align(g, ea, insn); break; }
        for (u32 i = RT; i < 32; i++, ea += 4) {
            u32 v;
            F(ld(g, ea, 4, &v));
            r[i] = v;
        }
        g->cycles += 32 - RT;
        break;
    }
    case 47: {                                         /* stmw */
        u32 ea = EA_D;
        if (ea & 3) { exc_align(g, ea, insn); break; }
        for (u32 i = RT; i < 32; i++, ea += 4) F(st(g, ea, 4, r[i]));
        g->cycles += 32 - RT;
        break;
    }

    case 48: case 49: {                                /* lfs, lfsu */
        FPCHK;
        u32 ea = (insn >> 26) == 49 ? r[RA] + (u32)SIMM : EA_D, v;
        F(ld(g, ea, 4, &v));
        wr_s(c, RT, f2d(v));
        if ((insn >> 26) == 49) r[RA] = ea;
        break;
    }
    case 50: case 51: {                                /* lfd, lfdu */
        FPCHK;
        u32 ea = (insn >> 26) == 51 ? r[RA] + (u32)SIMM : EA_D;
        u64 v;
        F(ld64(g, ea, &v));
        c->ps0[RT] = u2d(v);
        if ((insn >> 26) == 51) r[RA] = ea;
        break;
    }
    case 52: case 53: {                                /* stfs, stfsu */
        FPCHK;
        u32 ea = (insn >> 26) == 53 ? r[RA] + (u32)SIMM : EA_D;
        F(st(g, ea, 4, d2f(c->ps0[RT])));
        if ((insn >> 26) == 53) r[RA] = ea;
        break;
    }
    case 54: case 55: {                                /* stfd, stfdu */
        FPCHK;
        u32 ea = (insn >> 26) == 55 ? r[RA] + (u32)SIMM : EA_D;
        F(st64(g, ea, d2u(c->ps0[RT])));
        if ((insn >> 26) == 55) r[RA] = ea;
        break;
    }
    case 56: case 57: {                                /* psq_l, psq_lu */
        PSCHK;
        u32 ea = (insn >> 26) == 57 ? r[RA] : (RA ? r[RA] : 0);
        s32 dd = (s32)(insn << 20) >> 20;
        ea += (u32)dd;
        F(psq_load(g, ea, RT, (insn >> 15) & 1, (insn >> 12) & 7));
        if ((insn >> 26) == 57) r[RA] = ea;
        break;
    }
    case 60: case 61: {                                /* psq_st, psq_stu */
        PSCHK;
        u32 ea = (insn >> 26) == 61 ? r[RA] : (RA ? r[RA] : 0);
        s32 dd = (s32)(insn << 20) >> 20;
        ea += (u32)dd;
        F(psq_store(g, ea, RT, (insn >> 15) & 1, (insn >> 12) & 7));
        if ((insn >> 26) == 61) r[RA] = ea;
        break;
    }

    case 4: {                                          /* paired singles */
        if (((insn >> 1) & 0x3FF) == 1014) {           /* dcbz_l: not an FP instruction */
            u32 ea = EA_X & ~31u, pa;
            F(tr(g, ea, ACC_WRITE, &pa));
            if (in_lc(c, pa)) memset(c->lcache + (pa & (LC_SIZE - 1)), 0, 32);
            else for (u32 i = 0; i < 32; i += 4) F(st(g, ea + i, 4, 0));
            break;
        }
        PSCHK;
        u32 xo5 = (insn >> 1) & 0x1F, d = RT, ra = RA, rb = RB;
        if (ps_arith(c, insn, xo5)) { if (insn & 1) fp_rc(c); break; }
        u32 x6 = (insn >> 1) & 0x3F;                   /* the indexed psq forms carry W and I inside the 10-bit field */
        switch ((x6 == 6 || x6 == 7 || x6 == 38 || x6 == 39) ? x6 : (insn >> 1) & 0x3FF) {
        case 0: case 32: case 64: case 96: {           /* ps_cmpu0/o0/u1/o1 */
            u32 xo = (insn >> 1) & 0x3FF, h = xo >= 64;
            fcmp(c, (insn >> 23) & 7, h ? c->ps1[ra] : c->ps0[ra],
                 h ? c->ps1[rb] : c->ps0[rb], (xo & 32) != 0);
            break;
        }
        case 40: c->ps0[d] = u2d(d2u(c->ps0[rb]) ^ (1ull << 63)); c->ps1[d] = u2d(d2u(c->ps1[rb]) ^ (1ull << 63)); if (insn & 1) fp_rc(c); break;
        case 72: { double a = c->ps0[rb], b = c->ps1[rb]; c->ps0[d] = a; c->ps1[d] = b; if (insn & 1) fp_rc(c); break; }
        case 136: c->ps0[d] = u2d(d2u(c->ps0[rb]) | (1ull << 63)); c->ps1[d] = u2d(d2u(c->ps1[rb]) | (1ull << 63)); if (insn & 1) fp_rc(c); break;
        case 264: c->ps0[d] = u2d(d2u(c->ps0[rb]) & ~(1ull << 63)); c->ps1[d] = u2d(d2u(c->ps1[rb]) & ~(1ull << 63)); if (insn & 1) fp_rc(c); break;
        case 528: case 560: case 592: case 624: {
            u32 xo = (insn >> 1) & 0x3FF;
            double x = (xo & 64) ? c->ps1[ra] : c->ps0[ra];
            double y = (xo & 32) ? c->ps1[rb] : c->ps0[rb];
            c->ps0[d] = x; c->ps1[d] = y;
            if (insn & 1) fp_rc(c);
            break;
        }
        case 6: case 38: {                             /* psq_lx, psq_lux */
            u32 ea = x6 == 38 ? EA_U : EA_X;
            F(psq_load(g, ea, d, (insn >> 10) & 1, (insn >> 7) & 7));
            if (x6 == 38) r[ra] = ea;
            break;
        }
        case 7: case 39: {                             /* psq_stx, psq_stux */
            u32 ea = x6 == 39 ? EA_U : EA_X;
            F(psq_store(g, ea, d, (insn >> 10) & 1, (insn >> 7) & 7));
            if (x6 == 39) r[ra] = ea;
            break;
        }
        default: unknown(g, insn, pc); break;
        }
        break;
    }

    case 59: case 63: {
        FPCHK;
        int single = (insn >> 26) == 59;
        u32 xo5 = (insn >> 1) & 0x1F, d = RT;
        if (fp_arith(c, insn, xo5, single)) { if (insn & 1) fp_rc(c); break; }
        if (single) { unknown(g, insn, pc); break; }
        switch ((insn >> 1) & 0x3FF) {
        case 0: case 32: fcmp(c, (insn >> 23) & 7, c->ps0[RA], c->ps0[RB], (insn & 0x40) != 0); break;
        case 12: {                                     /* frsp */
            double v = c->ps0[RB];
            if (isnan(v)) {
                if (is_snan(v)) fp_raise(c, FP_VXSNAN);
                v = u2d(d2u(v) | 0x0008000000000000ull);
            }
            v = f_single(c, v);
            fp_done(c, v);
            wr_s(c, d, v);
            if (insn & 1) fp_rc(c);
            break;
        }
        case 14: case 15: {                            /* fctiw, fctiwz */
            double x = c->ps0[RB];
            u32 res;
            if (isnan(x)) {
                fp_raise(c, FP_VXCVI | (is_snan(x) ? FP_VXSNAN : 0));
                res = 0x80000000u;
            } else {
                double v;
                u32 rn = ((insn >> 1) & 0x3FF) == 15 ? 1 : c->fpscr & FP_RN;
                switch (rn) {
                case 1: v = trunc(x); break;
                case 2: v = ceil(x); break;
                case 3: v = floor(x); break;
                default: {
                    double fl = floor(x), df = x - fl;
                    v = df < 0.5 ? fl : df > 0.5 ? fl + 1 : (fmod(fl, 2.0) == 0 ? fl : fl + 1);
                    break;
                }
                }
                if (v >= 2147483648.0) { fp_raise(c, FP_VXCVI); res = 0x7FFFFFFFu; }
                else if (v < -2147483648.0) { fp_raise(c, FP_VXCVI); res = 0x80000000u; }
                else { res = (u32)(s32)v; if (v != x) fp_raise(c, FP_XX); }
            }
            c->ps0[d] = u2d(0xFFF8000000000000ull | res);
            if (insn & 1) fp_rc(c);
            break;
        }
        case 38: case 70: {                            /* mtfsb1, mtfsb0 */
            u32 b = 1u << (31 - RT), f = c->fpscr;
            if (((insn >> 1) & 0x3FF) == 38) {
                if (b & ~f & FP_STICKY) f |= FP_FX;
                f |= b;
            } else f &= ~b;
            c->fpscr = fp_summary(f);
            fp_apply_rn(c);
            if (insn & 1) fp_rc(c);
            break;
        }
        case 40: c->ps0[d] = u2d(d2u(c->ps0[RB]) ^ (1ull << 63)); if (insn & 1) fp_rc(c); break;
        case 64: {                                     /* mcrfs */
            u32 s = (insn >> 18) & 7, sh = 28 - 4 * s;
            crf_set(c, (insn >> 23) & 7, (c->fpscr >> sh) & 0xF);
            c->fpscr = fp_summary(c->fpscr & ~(FP_STICKY & (0xFu << sh)));
            break;
        }
        case 72: c->ps0[d] = c->ps0[RB]; if (insn & 1) fp_rc(c); break;
        case 134: {                                    /* mtfsfi */
            u32 n = (insn >> 23) & 7, sh = 28 - 4 * n, imm = (insn >> 12) & 0xF;
            c->fpscr = fp_summary((c->fpscr & ~(0xFu << sh)) | (imm << sh));
            fp_apply_rn(c);
            if (insn & 1) fp_rc(c);
            break;
        }
        case 136: c->ps0[d] = u2d(d2u(c->ps0[RB]) | (1ull << 63)); if (insn & 1) fp_rc(c); break;
        case 264: c->ps0[d] = u2d(d2u(c->ps0[RB]) & ~(1ull << 63)); if (insn & 1) fp_rc(c); break;
        case 583: c->ps0[d] = u2d(0xFFF8000000000000ull | c->fpscr); if (insn & 1) fp_rc(c); break;
        case 711: {                                    /* mtfsf */
            u32 fm = (insn >> 17) & 0xFF, m = 0, v = (u32)d2u(c->ps0[RB]);
            for (u32 i = 0; i < 8; i++) if (fm & (0x80u >> i)) m |= 0xFu << (28 - 4 * i);
            c->fpscr = fp_summary((c->fpscr & ~m) | (v & m));
            fp_apply_rn(c);
            if (insn & 1) fp_rc(c);
            break;
        }
        default: unknown(g, insn, pc); break;
        }
        break;
    }

    case 31:
        switch ((insn >> 1) & 0x3FF) {
        case 0: crf_set(c, (insn >> 23) & 7, cmp_s(c, (s32)r[RA], (s32)r[RB])); break;
        case 32: crf_set(c, (insn >> 23) & 7, cmp_u(c, r[RA], r[RB])); break;
        case 4:                                        /* tw */
            if (trap_cond(RT, r[RA], r[RB])) exc_program(g, 0x00020000u);
            break;
        AR(8): { u32 v = addx(c, ~r[RA], r[RB], 1, 1, OE); r[RT] = v; RC0(v); break; }
        AR(10): { u32 v = addx(c, r[RA], r[RB], 0, 1, OE); r[RT] = v; RC0(v); break; }
        case 11: { u32 v = (u32)(((u64)r[RA] * r[RB]) >> 32); r[RT] = v; RC0(v); break; }
        case 75: { u32 v = (u32)((u64)((s64)(s32)r[RA] * (s32)r[RB]) >> 32); r[RT] = v; RC0(v); break; }
        AR(40): { u32 v = addx(c, ~r[RA], r[RB], 1, 0, OE); r[RT] = v; RC0(v); break; }
        AR(104): { u32 v = addx(c, ~r[RA], 0, 1, 0, OE); r[RT] = v; RC0(v); break; }
        AR(136): { u32 v = addx(c, ~r[RA], r[RB], (c->xer >> 29) & 1, 1, OE); r[RT] = v; RC0(v); break; }
        AR(138): { u32 v = addx(c, r[RA], r[RB], (c->xer >> 29) & 1, 1, OE); r[RT] = v; RC0(v); break; }
        AR(200): { u32 v = addx(c, ~r[RA], 0, (c->xer >> 29) & 1, 1, OE); r[RT] = v; RC0(v); break; }
        AR(202): { u32 v = addx(c, r[RA], 0, (c->xer >> 29) & 1, 1, OE); r[RT] = v; RC0(v); break; }
        AR(232): { u32 v = addx(c, ~r[RA], 0xFFFFFFFFu, (c->xer >> 29) & 1, 1, OE); r[RT] = v; RC0(v); break; }
        AR(234): { u32 v = addx(c, r[RA], 0xFFFFFFFFu, (c->xer >> 29) & 1, 1, OE); r[RT] = v; RC0(v); break; }
        AR(235): {                                     /* mullw */
            s64 p = (s64)(s32)r[RA] * (s32)r[RB];
            u32 v = (u32)p;
            if (OE) set_ov(c, p != (s64)(s32)v);
            r[RT] = v; RC0(v);
            g->cycles += 3;
            break;
        }
        AR(266): { u32 v = addx(c, r[RA], r[RB], 0, 0, OE); r[RT] = v; RC0(v); break; }
        AR(459): {                                     /* divwu */
            u32 a = r[RA], b = r[RB], v = b ? a / b : 0;
            if (OE) set_ov(c, b == 0);
            r[RT] = v; RC0(v);
            g->cycles += 18;
            break;
        }
        AR(491): {                                     /* divw */
            s32 a = (s32)r[RA], b = (s32)r[RB];
            int bad = b == 0 || (a == INT32_MIN && b == -1);
            u32 v = bad ? (a < 0 ? 0xFFFFFFFFu : 0) : (u32)(a / b);
            if (OE) set_ov(c, bad);
            r[RT] = v; RC0(v);
            g->cycles += 18;
            break;
        }
        case 19: r[RT] = c->cr; break;                 /* mfcr */
        case 144: {                                    /* mtcrf */
            u32 fxm = (insn >> 12) & 0xFF, m = 0;
            for (u32 i = 0; i < 8; i++) if (fxm & (0x80u >> i)) m |= 0xFu << (28 - 4 * i);
            c->cr = (c->cr & ~m) | (r[RT] & m);
            break;
        }
        case 512: {                                    /* mcrxr */
            crf_set(c, (insn >> 23) & 7, c->xer >> 28);
            c->xer &= 0x0FFFFFFFu;
            break;
        }
        case 20: {                                     /* lwarx */
            u32 ea = EA_X, v;
            if (ea & 3) { exc_align(g, ea, insn); break; }
            F(ld(g, ea, 4, &v));
            r[RT] = v; c->reserve = 1; c->reserve_addr = ea;
            break;
        }
        case 150: {                                    /* stwcx. */
            u32 ea = EA_X, ok;
            if (ea & 3) { exc_align(g, ea, insn); break; }
            ok = c->reserve && c->reserve_addr == ea;
            if (ok) F(st(g, ea, 4, r[RT]));
            c->reserve = 0;
            crf_set(c, 0, (ok ? 2u : 0) | (c->xer >> 31));
            break;
        }
        case 23: { u32 v; F(ld(g, EA_X, 4, &v)); r[RT] = v; break; }
        case 55: { u32 ea = EA_U, v; F(ld(g, ea, 4, &v)); r[RT] = v; r[RA] = ea; break; }
        case 87: { u32 v; F(ld(g, EA_X, 1, &v)); r[RT] = v; break; }
        case 119: { u32 ea = EA_U, v; F(ld(g, ea, 1, &v)); r[RT] = v; r[RA] = ea; break; }
        case 279: { u32 v; F(ld(g, EA_X, 2, &v)); r[RT] = v; break; }
        case 311: { u32 ea = EA_U, v; F(ld(g, ea, 2, &v)); r[RT] = v; r[RA] = ea; break; }
        case 343: { u32 v; F(ld(g, EA_X, 2, &v)); r[RT] = (u32)(s32)(s16)v; break; }
        case 375: { u32 ea = EA_U, v; F(ld(g, ea, 2, &v)); r[RT] = (u32)(s32)(s16)v; r[RA] = ea; break; }
        case 151: F(st(g, EA_X, 4, r[RT])); break;
        case 183: { u32 ea = EA_U; F(st(g, ea, 4, r[RT])); r[RA] = ea; break; }
        case 215: F(st(g, EA_X, 1, r[RT])); break;
        case 247: { u32 ea = EA_U; F(st(g, ea, 1, r[RT])); r[RA] = ea; break; }
        case 407: F(st(g, EA_X, 2, r[RT])); break;
        case 439: { u32 ea = EA_U; F(st(g, ea, 2, r[RT])); r[RA] = ea; break; }
        case 534: { u32 v; F(ld(g, EA_X, 4, &v)); r[RT] = __builtin_bswap32(v); break; }
        case 790: { u32 v; F(ld(g, EA_X, 2, &v)); r[RT] = bswap16(v); break; }
        case 662: F(st(g, EA_X, 4, __builtin_bswap32(r[RT]))); break;
        case 918: F(st(g, EA_X, 2, bswap16(r[RT]))); break;
        case 597: case 533: {                          /* lswi, lswx */
            u32 ea, n;
            if (((insn >> 1) & 0x3FF) == 597) { ea = RA ? r[RA] : 0; n = RB ? RB : 32; }
            else { ea = EA_X; n = c->xer & 0x7F; }
            u32 reg = RT, sh = 24;
            if (n) r[reg] = 0;
            for (u32 i = 0; i < n; i++) {
                u32 b;
                F(ld(g, ea + i, 1, &b));
                r[reg] = (r[reg] & ~(0xFFu << sh)) | (b << sh);
                if (sh == 0) { sh = 24; reg = (reg + 1) & 31; if (i + 1 < n) r[reg] = 0; }
                else sh -= 8;
            }
            g->cycles += n;
            break;
        }
        case 725: case 661: {                          /* stswi, stswx */
            u32 ea, n;
            if (((insn >> 1) & 0x3FF) == 725) { ea = RA ? r[RA] : 0; n = RB ? RB : 32; }
            else { ea = EA_X; n = c->xer & 0x7F; }
            u32 reg = RT, sh = 24;
            for (u32 i = 0; i < n; i++) {
                F(st(g, ea + i, 1, r[reg] >> sh));
                if (sh == 0) { sh = 24; reg = (reg + 1) & 31; } else sh -= 8;
            }
            g->cycles += n;
            break;
        }
        case 24: { u32 n = r[RB] & 0x3F, v = n > 31 ? 0 : r[RT] << n; r[RA] = v; RC0(v); break; }
        case 536: { u32 n = r[RB] & 0x3F, v = n > 31 ? 0 : r[RT] >> n; r[RA] = v; RC0(v); break; }
        case 792: case 824: {                          /* sraw, srawi */
            u32 s = r[RT], n = ((insn >> 1) & 0x3FF) == 824 ? RB : r[RB] & 0x3F, v;
            int ca;
            if (n > 31) { v = (s32)s < 0 ? 0xFFFFFFFFu : 0; ca = (s32)s < 0; }
            else { v = (u32)((s32)s >> n); ca = (s32)s < 0 && (s & ((1u << n) - 1)) != 0; }
            set_ca(c, ca);
            r[RA] = v; RC0(v);
            break;
        }
        case 26: { u32 s = r[RT], v = s ? (u32)__builtin_clz(s) : 32; r[RA] = v; RC0(v); break; }
        case 28: { u32 v = r[RT] & r[RB]; r[RA] = v; RC0(v); break; }
        case 60: { u32 v = r[RT] & ~r[RB]; r[RA] = v; RC0(v); break; }
        case 124: { u32 v = ~(r[RT] | r[RB]); r[RA] = v; RC0(v); break; }
        case 284: { u32 v = ~(r[RT] ^ r[RB]); r[RA] = v; RC0(v); break; }
        case 316: { u32 v = r[RT] ^ r[RB]; r[RA] = v; RC0(v); break; }
        case 412: { u32 v = r[RT] | ~r[RB]; r[RA] = v; RC0(v); break; }
        case 444: { u32 v = r[RT] | r[RB]; r[RA] = v; RC0(v); break; }
        case 476: { u32 v = ~(r[RT] & r[RB]); r[RA] = v; RC0(v); break; }
        case 922: { u32 v = (u32)(s32)(s16)r[RT]; r[RA] = v; RC0(v); break; }
        case 954: { u32 v = (u32)(s32)(s8)r[RT]; r[RA] = v; RC0(v); break; }

        case 83: PRIV; r[RT] = c->msr; break;          /* mfmsr */
        case 146:                                      /* mtmsr */
            PRIV;
            msr_set(c, r[RT]);
            break;
        case 339: {                                    /* mfspr */
            u32 n = ((insn >> 16) & 0x1F) | ((insn >> 6) & 0x3E0);
            if ((n & 0x10) && (c->msr & MSR_PR)) { exc_program(g, 0x00040000u); break; }
            r[RT] = spr_read(g, n);
            break;
        }
        case 467: {                                    /* mtspr */
            u32 n = ((insn >> 16) & 0x1F) | ((insn >> 6) & 0x3E0);
            if ((n & 0x10) && (c->msr & MSR_PR)) { exc_program(g, 0x00040000u); break; }
            spr_write(g, n, r[RT]);
            break;
        }
        case 371: {                                    /* mftb */
            u32 n = ((insn >> 16) & 0x1F) | ((insn >> 6) & 0x3E0);
            r[RT] = n == SPR_TBU_R ? (u32)(timebase(g) >> 32) : (u32)timebase(g);
            break;
        }
        case 595: PRIV; r[RT] = c->sr[(insn >> 16) & 15]; break;           /* mfsr */
        case 659: PRIV; r[RT] = c->sr[r[RB] >> 28]; break;                 /* mfsrin */
        case 210: PRIV; c->sr[(insn >> 16) & 15] = r[RT]; gekko_tlb_flush(g); c->run_limit = 0; break;
        case 242: PRIV; c->sr[r[RB] >> 28] = r[RT]; gekko_tlb_flush(g); c->run_limit = 0; break;
        case 306: PRIV; gekko_tlb_flush(g); c->run_limit = 0; break;       /* tlbie */
        case 370: PRIV; gekko_tlb_flush(g); c->run_limit = 0; break;       /* tlbia */
        case 566: case 598: case 854: break;                               /* tlbsync, sync, eieio */
        case 54: case 86: case 246: case 278: break;                       /* dcbst dcbf dcbtst dcbt */
        case 982: stale_n = 0; stale_next = 0; break;                      /* icbi */
        case 470: PRIV; break;                                             /* dcbi */
        case 1014: {                                                       /* dcbz */
            u32 ea = EA_X & ~31u;
            if (ea - (c->pc & ~31u) + 256u < 512u) {           /* zeroing the code it runs from */
                u32 pa;
                if (!tr(g, ea, ACC_FETCH, &pa)) {
                    u8 *p = gc_ram(g, pa & ~31u);
                    if (p) {
                        int k = stale_n < STALE_MAX ? stale_n++ : (stale_next++ % STALE_MAX);
                        stale[k].pa = pa & ~31u;
                        memcpy(stale[k].d, p, 32);
                    }
                }
            }
            for (u32 i = 0; i < 32; i += 4) F(st(g, ea + i, 4, 0));
            break;
        }

        case 535: case 567: case 599: case 631: {      /* lfsx lfsux lfdx lfdux */
            FPCHK;
            u32 xo = (insn >> 1) & 0x3FF, upd = xo == 567 || xo == 631;
            u32 ea = upd ? EA_U : EA_X;
            if (xo == 535 || xo == 567) {
                u32 v;
                F(ld(g, ea, 4, &v));
                wr_s(c, RT, f2d(v));
            } else {
                u64 v;
                F(ld64(g, ea, &v));
                c->ps0[RT] = u2d(v);
            }
            if (upd) r[RA] = ea;
            break;
        }
        case 663: case 695: case 727: case 759: case 983: {   /* stfsx stfsux stfdx stfdux stfiwx */
            FPCHK;
            u32 xo = (insn >> 1) & 0x3FF, upd = xo == 695 || xo == 759;
            u32 ea = upd ? EA_U : EA_X;
            if (xo == 663 || xo == 695) F(st(g, ea, 4, d2f(c->ps0[RT])));
            else if (xo == 983) F(st(g, ea, 4, (u32)d2u(c->ps0[RT])));
            else F(st64(g, ea, d2u(c->ps0[RT])));
            if (upd) r[RA] = ea;
            break;
        }
        default: unknown(g, insn, pc); break;
        }
        break;

    default: unknown(g, insn, pc); break;
    }
next:;
}

/* ── host hooks (gekko.h) ── the recompiler never builds a block that holds a hooked address, so the
 * CPU always comes through run_inner there. */
static int call_done;
static const struct gc_hook *hook_at(gc *g, u32 pc) {
    if (!g->hook_pg[(pc & (MEM1_SIZE - 1)) >> 12]) return NULL;
    for (int i = 0; i < g->nhook; i++) if (g->hook[i].pc == pc) return &g->hook[i];
    return NULL;
}
static const struct gc_hook *hook_next(gc *g, const struct gc_hook *h) {
    for (u32 pc = h->pc; ++h < g->hook + g->nhook;) if (h->pc == pc) return h;
    return NULL;
}
int gekko_hook(gc *g, u32 pc, int (*fn)(void *user), void *user) {
    if (g->nhook >= GC_HOOK_MAX || (pc >> 25) != 0x80000000u >> 25 || (pc & 3)) return -1;
    g->hook[g->nhook++] = (struct gc_hook){pc, fn, user};
    g->hook_pg[(pc & (MEM1_SIZE - 1)) >> 12] = 1;
    gekko_jit_flush(g);
    return 0;
}

#include "gc/gekko_jit.h"

/* The inner loop; `jit` is a constant so the interpreter-only copy carries no recompiler code. Returns 1 if the machine halted, 2 when gekko_call's function came back. */
static inline __attribute__((always_inline)) int run_inner(gc *g, gekko *c, const int jit) {
    u32 pg_tag = ~0u;
        u8 *pg = NULL;
        while (likely(g->cycles < c->run_limit)) {
            if (unlikely(g->halt[0])) return 1;
            if (jit && !stale_n && jit_step(g)) continue;
            u32 pc = c->pc, insn;
            if (likely((pc >> 12) == pg_tag) && likely(!stale_n)) {
                insn = be32(pg + (pc & 0xFFF));
            } else {
                u32 pa;
                if (tr(g, pc, ACC_FETCH, &pa)) continue;
                if (stale_n) {
                    int hit = -1;
                    for (int i = 0; i < stale_n; i++) if (stale[i].pa == (pa & ~31u)) hit = i;
                    if (hit >= 0) { insn = be32(stale[hit].d + (pa & 31)); goto have_insn; }
                }
                u8 *p = gc_ram(g, pa);
                if (p) { pg = p - (pa & 0xFFF); pg_tag = pc >> 12; insn = be32(p); }
                else insn = gc_read(g, pa, 4);
            }
            have_insn:
            if (unlikely(g->nhook)) {
                int skip = 0;
                for (const struct gc_hook *h = hook_at(g, pc); h && !skip; h = hook_next(g, h)) skip = h->fn(h->user);
                if (call_done) { call_done = 0; return 2; }
                if (skip) { c->pc = c->lr & ~3u; continue; }
            }
            if (jit) jit_count_int();
            exec_one(g, insn, pc, pg_tag, pg);
        }
    return 0;
}

void gekko_run(gc *g, u64 until) {
    gekko *c = &g->cpu;
    int host_rm = fegetround();
    fp_apply_rn(c);
    gekko_tlb_flush(g);
    idl.T = ~0u;
    const int jit_on = jit_enabled(g);

    while (g->cycles < until && !g->halt[0]) {
        /* interrupts, in priority order */
        if (c->dec_armed && g->cycles >= c->dec_cycle) { c->dec_armed = 0; c->dec_pending = 1; }
        if (c->msr & MSR_EE) {
            if (c->irq) take_exc(g, 0x500, c->pc, 0);
            else if (c->dec_pending) { c->dec_pending = 0; take_exc(g, 0x900, c->pc, 0); }
        }
        c->run_limit = until;
        if (c->dec_armed && c->dec_cycle < until) c->run_limit = c->dec_cycle;
        if (unlikely(c->msr & MSR_POW)) {          /* napping until the next interrupt */
            g->cycles = c->run_limit > g->cycles ? c->run_limit : g->cycles + 1;
            continue;
        }

        switch (jit_on ? run_inner(g, c, 1) : run_inner(g, c, 0)) { case 1: goto out; case 2: call_done = 1; goto out; }
    }
out:
    if (fegetround() != host_rm) fesetround(host_rm);
}

#define CALL_BACK 0x80002FF0u                          /* where a called function returns to: nothing is there */
static int call_back(void *user) { (void)user; call_done = 1; return 0; }
u32 gekko_call(gc *g, u32 pc, const u32 *args, int n) {
    gekko *c = &g->cpu;
    static struct { u32 gpr[32]; double ps0[32], ps1[32]; u32 pc, msr, cr, xer, lr, ctr, fpscr, spr[1024]; } k;
    static int depth;
    if (depth) return 0;
    if (!hook_at(g, CALL_BACK) && gekko_hook(g, CALL_BACK, call_back, NULL)) return 0;
    depth = 1;
    u64 limit = c->run_limit;
    memcpy(k.gpr, c->gpr, sizeof k.gpr); memcpy(k.ps0, c->ps0, sizeof k.ps0); memcpy(k.ps1, c->ps1, sizeof k.ps1);
    memcpy(k.spr, c->spr, sizeof k.spr);
    k.pc = c->pc; k.msr = c->msr; k.cr = c->cr; k.xer = c->xer; k.lr = c->lr; k.ctr = c->ctr; k.fpscr = c->fpscr;
    for (int i = 0; i < n && i < 8; i++) c->gpr[3 + i] = args[i];
    c->gpr[1] -= 0x100;                                /* clear of whatever the hooked function keeps below its stack */
    c->msr = (c->msr & ~(u32)MSR_EE) | MSR_FP;
    c->lr = CALL_BACK;
    c->pc = pc;
    u64 c0 = g->cycles;
    gekko_run(g, g->cycles + GEKKO_HZ / 60);
    u32 r = call_done ? c->gpr[3] : 0;
    if (!call_done) gc_log(g, "a call to %08X didn't come back", pc);
    call_done = 0;
    g->cycles = c0;
    memcpy(c->gpr, k.gpr, sizeof k.gpr); memcpy(c->ps0, k.ps0, sizeof k.ps0); memcpy(c->ps1, k.ps1, sizeof k.ps1);
    memcpy(c->spr, k.spr, sizeof k.spr);
    c->pc = k.pc; c->msr = k.msr; c->cr = k.cr; c->xer = k.xer; c->lr = k.lr; c->ctr = k.ctr; c->fpscr = k.fpscr;
    c->run_limit = limit;
    fp_apply_rn(c);
    depth = 0;
    return r;
}
