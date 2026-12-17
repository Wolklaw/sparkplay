/* The VR4300 (the N64's main CPU): MIPS III integer unit, COP0 with the 32-entry TLB, and
 * COP1 (vr4300_fpu.h). An interpreter: one switch on the opcode, pc/next pc in locals.
 *
 * Time: every instruction costs VR4300_HC_PER_INSN half-cycles (3 = 1.5 CPU cycles, about
 * what the real chip averages with its cache misses), multiplies, divides and FP divides cost
 * extra. n->cycles is the CPU clock; Count advances at half of it.
 *
 * Not modelled: the caches (everything behaves as coherent), the pipeline's interlocks beyond
 * the flat costs above, watchpoints, the reset/NMI/soft reset, ERL's special kuseg mapping,
 * the bus errors. 64-bit instructions are allowed in user mode even with Status.UX = 0. */
#include "n64.h"
#include "vr4300_fpu.h"
#include "vr4300_rec.h"

#define VR4300_HC_PER_INSN 3

#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

enum {
    EXC_INT = 0, EXC_MOD = 1, EXC_TLBL = 2, EXC_TLBS = 3, EXC_ADEL = 4, EXC_ADES = 5,
    EXC_IBE = 6, EXC_DBE = 7, EXC_SYS = 8, EXC_BP = 9, EXC_RI = 10, EXC_CPU = 11,
    EXC_OV = 12, EXC_TR = 13, EXC_FPE = 15,
};
/* a translation failure is code | vector << 8 (0 general, 1 TLB refill, 2 XTLB refill) */
#define XERR(code, vec) ((int)((code) | ((vec) << 8)))

#define ST_IE 1u
#define ST_EXL 2u
#define ST_ERL 4u
#define ST_BEV 0x400000u
#define ST_CU0 0x10000000u
#define ST_CU1 0x20000000u
#define VM_ALL 0xC00000FFFFFFE000ull    /* the bits of a virtual address a TLB entry compares */

/* ── mode and the software TLB ── */

static void update_mode(vr4300 *c) {
    u32 s = (u32)c->cop0[C0_STATUS];
    if (s & (ST_EXL | ST_ERL)) { c->mode = 0; c->xmode = (s >> 7) & 1; }
    else switch ((s >> 3) & 3) {
    case 0: c->mode = 0; c->xmode = (s >> 7) & 1; break;
    case 1: c->mode = 1; c->xmode = (s >> 6) & 1; break;
    default: c->mode = 2; c->xmode = (s >> 5) & 1; break;
    }
}

static void flush_tlbcache(vr4300 *c) {
    memset(c->rtag, 0xFF, sizeof c->rtag);
    memset(c->wtag, 0xFF, sizeof c->wtag);
}

static int tlb_find(const vr4300 *c, u64 v) {
    u32 asid = (u32)c->cop0[C0_ENTRYHI] & 0xFF;
    for (int i = 0; i < 32; i++) {
        if (((v ^ c->tlb[i].hi) & c->tlb[i].vmask) == 0 &&
            (c->tlb[i].g || (c->tlb[i].hi & 0xFF) == asid))
            return i;
    }
    return -1;
}

static void tlb_fault_regs(vr4300 *c, u64 v) {
    u64 *r = c->cop0;
    r[C0_BADVADDR] = v;
    r[C0_CONTEXT] = (r[C0_CONTEXT] & ~0x7FFFF0ull) | ((v >> 13) & 0x7FFFF) << 4;
    r[C0_XCONTEXT] = (r[C0_XCONTEXT] & 0xFFFFFFFE00000000ull) | (v >> 62) << 31 |
                     ((v >> 13) & 0x7FFFFFF) << 4;
    r[C0_ENTRYHI] = (v & VM_ALL) | (r[C0_ENTRYHI] & 0xFF);
}

/* Virtual to physical, the slow way. access: 0 fetch, 1 read, 2 write. Returns 0 or XERR() */
static int xlate_slow(vr4300 *c, u64 v, int access, u32 *pa) {
    int mode = (int)c->mode;
    int adel = access == 2 ? EXC_ADES : EXC_ADEL;
    if ((u64)(s64)(s32)v == v) {
        u32 a = (u32)v;
        if (a >= 0x80000000u) {
            if (a < 0xC0000000u) {                       /* kseg0, kseg1: kernel only */
                if (mode) goto adderr;
                *pa = a & 0x1FFFFFFFu;
                return 0;
            }
            if (a < 0xE0000000u ? mode > 1 : mode) goto adderr;   /* ksseg / kseg3 */
        }
    } else {
        if (!c->xmode) goto adderr;
        switch (v >> 62) {
        case 0: if (v >= (1ull << 40)) goto adderr; break;
        case 1: if (mode > 1 || v >= 0x4000010000000000ull) goto adderr; break;
        case 2:
            if (mode || ((v >> 32) & 0x07FFFFFFu)) goto adderr;
            *pa = (u32)v;
            return 0;
        default: if (mode || v > 0xC00000FF7FFFFFFFull) goto adderr; break;
        }
    }
    {   /* mapped: through the TLB */
        int xv = c->xmode ? 2 : 1;
        int i = tlb_find(c, v);
        int miss = access == 2 ? EXC_TLBS : EXC_TLBL;
        if (i < 0) {
            tlb_fault_regs(c, v);
            return XERR(miss, xv);
        }
        u32 size = (c->tlb[i].mask + 0x2000) >> 1;
        u32 lo = (v & size) ? c->tlb[i].lo1 : c->tlb[i].lo0;
        if (!(lo & 2)) { tlb_fault_regs(c, v); return XERR(miss, 0); }
        if (access == 2 && !(lo & 4)) { tlb_fault_regs(c, v); return XERR(EXC_MOD, 0); }
        u32 p = ((lo >> 6) << 12) + (u32)(v & (size - 1));
        *pa = p;
        u64 vpn = v >> 12;
        u32 k = (u32)vpn & 255;
        c->rtag[k] = vpn; c->rpage[k] = p & ~0xFFFu;
        if (lo & 4) { c->wtag[k] = vpn; c->wpage[k] = p & ~0xFFFu; }
        return 0;
    }
adderr:
    c->cop0[C0_BADVADDR] = v;
    return XERR(adel, 0);
}

static inline int xl_r(vr4300 *c, u64 va, u32 *pa) {
    if (likely(c->mode == 0 && ((va >> 29) | 1) == 0x7FFFFFFFDull)) { *pa = (u32)va & 0x1FFFFFFFu; return 0; }
    u64 vpn = va >> 12;
    u32 k = (u32)vpn & 255;
    if (likely(c->rtag[k] == vpn)) { *pa = c->rpage[k] | ((u32)va & 0xFFF); return 0; }
    return xlate_slow(c, va, 1, pa);
}
static inline int xl_w(vr4300 *c, u64 va, u32 *pa) {
    if (likely(c->mode == 0 && ((va >> 29) | 1) == 0x7FFFFFFFDull)) { *pa = (u32)va & 0x1FFFFFFFu; return 0; }
    u64 vpn = va >> 12;
    u32 k = (u32)vpn & 255;
    if (likely(c->wtag[k] == vpn)) { *pa = c->wpage[k] | ((u32)va & 0xFFF); return 0; }
    return xlate_slow(c, va, 2, pa);
}

/* ── exceptions ── */

static u64 raise_exc(vr4300 *c, u32 code, u64 cur, int bd, int ce, int vec) {
    u64 *r = c->cop0;
    u32 st = (u32)r[C0_STATUS], ca = (u32)r[C0_CAUSE];
    u32 off = 0x180;
    if (!(st & ST_EXL)) {
        r[C0_EPC] = bd ? cur - 4 : cur;
        ca = (ca & ~0x8000007Cu) | (bd ? 0x80000000u : 0);
        if (vec == 1) off = 0; else if (vec == 2) off = 0x80;
    } else {
        ca &= ~0x7Cu;
    }
    ca |= code << 2;
    if (code == EXC_CPU) ca = (ca & ~0x30000000u) | ((u32)ce << 28);
    st |= ST_EXL;
    r[C0_STATUS] = st;
    r[C0_CAUSE] = ca;
    update_mode(c);
    return ((st & ST_BEV) ? 0xFFFFFFFFBFC00200ull : 0xFFFFFFFF80000000ull) + off;
}

/* ── the timer ── */

static void timer_recalc(n64 *n) {
    vr4300 *c = &n->cpu;
    u64 half = n->cycles >> 1;
    u32 cnt = (u32)(half + c->count_off);
    u64 delta = (u32)((u32)c->cop0[C0_COMPARE] - cnt);
    if (delta == 0) delta = 1ull << 32;
    c->cmp_cycle = (half + delta) << 1;
}

static u32 c0_random(const n64 *n) {
    u32 wired = (u32)n->cpu.cop0[C0_WIRED] & 0x3F;
    if (wired > 31) return 31;
    u32 range = 32 - wired;
    return 31 - (u32)((n->cycles * 2 / 3) % range);
}

/* ── COP0 ── */

static u64 mfc0(n64 *n, vr4300 *c, int r) {
    switch (r) {
    case C0_RANDOM: return c0_random(n);
    case C0_COUNT: return (u32)((n->cycles >> 1) + c->count_off);
    case C0_7: case C0_21: case C0_22: case C0_23: case C0_24: case C0_25: case C0_31:
        return c->c0latch;
    default: return c->cop0[r];
    }
}

static void mtc0(n64 *n, vr4300 *c, int r, u64 v) {
    u64 *r0 = c->cop0;
    c->c0latch = v;
    switch (r) {
    case C0_INDEX: r0[r] = v & 0x3F; break;
    case C0_ENTRYLO0: case C0_ENTRYLO1: r0[r] = v & 0x3FFFFFFF; break;
    case C0_CONTEXT: r0[r] = (r0[r] & 0x7FFFFF) | (v & ~0x7FFFFFull); break;
    case C0_PAGEMASK: r0[r] = v & 0x01FFE000; break;
    case C0_WIRED: r0[r] = v & 0x3F; break;
    case C0_COUNT:
        c->count_off = (u64)(u32)v - (n->cycles >> 1);
        timer_recalc(n);
        break;
    case C0_ENTRYHI:
        v &= 0xC00000FFFFFFE0FFull;
        if ((v ^ r0[r]) & 0xFF) flush_tlbcache(c);
        r0[r] = v;
        break;
    case C0_COMPARE:
        r0[r] = (u32)v;
        r0[C0_CAUSE] &= ~0x8000ull;
        timer_recalc(n);
        break;
    case C0_STATUS: {
        u32 old = (u32)r0[r], nv = (u32)v & 0xFF77FFFFu;
        r0[r] = nv;
        update_mode(c);
        if ((old ^ nv) & 0xFE) flush_tlbcache(c);
        break;
    }
    case C0_CAUSE: r0[r] = (r0[r] & ~0x300ull) | (v & 0x300); break;
    case C0_EPC: case C0_ERROREPC: r0[r] = v; break;
    case C0_CONFIG: r0[r] = (r0[r] & ~0x0F00800Full) | (v & 0x0F00800F); break;
    case C0_LLADDR: r0[r] = (u32)v; break;
    case C0_WATCHLO: r0[r] = (u32)v & ~4u; break;
    case C0_WATCHHI: r0[r] = (u32)v & 0xF; break;
    case C0_XCONTEXT: r0[r] = (r0[r] & 0x1FFFFFFFFull) | (v & 0xFFFFFFFE00000000ull); break;
    case C0_PERR: r0[r] = v & 0xFF; break;
    case C0_TAGLO: r0[r] = v & 0x0FFFFFC0; break;
    default: break;     /* Random, BadVAddr, PRId, CacheErr, TagHi and the reserved ones */
    }
}

static void tlb_write(vr4300 *c, u32 i) {
    u64 *r = c->cop0;
    u32 mask = (u32)r[C0_PAGEMASK];
    i &= 31;
    c->tlb[i].mask = mask;
    c->tlb[i].vmask = VM_ALL & ~(u64)mask;
    c->tlb[i].hi = r[C0_ENTRYHI] & (c->tlb[i].vmask | 0xFF);
    c->tlb[i].lo0 = (u32)r[C0_ENTRYLO0];
    c->tlb[i].lo1 = (u32)r[C0_ENTRYLO1];
    c->tlb[i].g = (u32)(r[C0_ENTRYLO0] & r[C0_ENTRYLO1] & 1);
    flush_tlbcache(c);
}

static void tlb_read(vr4300 *c, u32 i) {
    u64 *r = c->cop0;
    i &= 31;
    r[C0_PAGEMASK] = c->tlb[i].mask;
    r[C0_ENTRYHI] = c->tlb[i].hi & ~(u64)(c->tlb[i].g ? 0 : 0);
    r[C0_ENTRYLO0] = (c->tlb[i].lo0 & ~1u) | c->tlb[i].g;
    r[C0_ENTRYLO1] = (c->tlb[i].lo1 & ~1u) | c->tlb[i].g;
}

/* ── the machine ── */

void vr4300_reset(n64 *n) {
    vr4300 *c = &n->cpu;
    memset(c, 0, sizeof *c);
    c->pc = 0xFFFFFFFFBFC00000ull;
    c->cop0[C0_RANDOM] = 31;
    c->cop0[C0_STATUS] = ST_ERL | ST_BEV;
    c->cop0[C0_PRID] = 0x0B22;
    c->cop0[C0_CONFIG] = 0x7006E463;
    c->cop0[C0_CONTEXT] = 0;
    c->fcr0 = 0x0A00;
    for (int i = 0; i < 32; i++) { c->tlb[i].hi = 0x8000000000000000ull; c->tlb[i].vmask = VM_ALL; }
    c->count_off = (u64)0 - (n->cycles >> 1);
    update_mode(c);
    flush_tlbcache(c);
    timer_recalc(n);
}

void vr4300_set_ip(n64 *n, int line, int on) {
    u64 bit = 1ull << (8 + line);
    if (on) n->cpu.cop0[C0_CAUSE] |= bit; else n->cpu.cop0[C0_CAUSE] &= ~bit;
}

/* Instruction fetch off the fast path. Returns 0 or XERR(); *page is the RDRAM page the
 * instruction came from (so the loop can fetch from it directly), or NULL */
static int fetch_slow(n64 *n, vr4300 *c, u64 pc, u32 *insn, const u8 **page) {
    u32 pa;
    *page = NULL;
    if (pc & 3) { c->cop0[C0_BADVADDR] = pc; return XERR(EXC_ADEL, 0); }
    int e;
    u64 vpn = pc >> 12;
    u32 k = (u32)vpn & 255;
    if (c->mode == 0 && ((pc >> 29) | 1) == 0x7FFFFFFFDull) { pa = (u32)pc & 0x1FFFFFFFu; e = 0; }
    else if (c->rtag[k] == vpn) { pa = c->rpage[k] | ((u32)pc & 0xFFF); e = 0; }
    else e = xlate_slow(c, pc, 0, &pa);
    if (e) return e;
    const u8 *p = n64_ram(n, pa);
    if (p) { *insn = be32(p); *page = n->rdram + (pa & ~0xFFFu); }
    else *insn = (u32)n64_read(n, pa, 4);
    return 0;
}

static inline u64 phys_read(n64 *n, u32 pa, int size) {
    u8 *p = n64_ram(n, pa);
    if (p) {
        switch (size) {
        case 1: return *p;
        case 2: return be16(p);
        case 4: return be32(p);
        default: return be64(p);
        }
    }
    return n64_read(n, pa, size);
}
static inline void phys_write(n64 *n, u32 pa, u64 v, int size) {
    u8 *p = n64_ram(n, pa);
    if (p) {
        rec_dirty(n, pa, (u32)size);
        switch (size) {
        case 1: *p = (u8)v; break;
        case 2: wbe16(p, (u16)v); break;
        case 4: wbe32(p, (u32)v); break;
        default: wbe64(p, v); break;
        }
    } else {
        n64_write(n, pa, v, size);
    }
}

#define RS ((insn >> 21) & 31)
#define RT ((insn >> 16) & 31)
#define RD ((insn >> 11) & 31)
#define SA ((insn >> 6) & 31)
#define SIMM ((s64)(s16)insn)
#define UIMM ((u64)(u16)insn)
#define SE32(x) ((u64)(s64)(s32)(u32)(x))
#define EA (R[RS] + SIMM)

/* The interpreter has three faces, all this one function (inlined with a constant mode, so
 * the plain one pays for nothing the others need):
 *  RM_PLAIN: runs until `until`, taking interrupts between any two instructions.
 *  RM_BLOCK: runs from cpu.pc to the next block boundary and takes no interrupt on the way.
 *            A boundary is the end of a branch's delay slot, an untaken likely branch, an
 *            exception or ERET, MTC0/DMTC0, or the next instruction starting a 4 KB page.
 *            Returns the instruction count. rec.c takes interrupts and Count/Compare between
 *            blocks, in the interpreter and in translated code alike, so the two agree.
 *  RM_STEP:  runs the one instruction `sinsn` at `scur` (bd: in a delay slot) with the
 *            half-cycle count *shc, for translated code. Returns bit 0: it set cpu.pc (an
 *            exception or ERET), bit 1: a block boundary follows it. */
enum { RM_PLAIN, RM_BLOCK, RM_STEP };

static inline __attribute__((always_inline))
u64 run_impl(n64 *n, u64 until, const int mode, u32 sinsn, u64 scur, int sbd, s64 *shc) {
    vr4300 *c = &n->cpu;
    u64 *R = c->gpr;
    u64 pc = c->pc, npc;
    int delay = (int)c->in_delay;
    npc = delay ? c->next_pc : pc + 4;
    u64 ftag = ~0ull;
    const u8 *fpage = NULL;
    s64 hc = 0, lim = 0;
    int ev = 0;
    u64 ninsn = 0;

    if (mode == RM_PLAIN) {
        fp_set_round(c);
        feclearexcept(FE_ALL_EXCEPT);
    } else if (mode == RM_STEP) {
        pc = scur; npc = scur + 4; delay = sbd; hc = *shc;
    } else {
        hc = (s64)n->rec.hrem;
    }

/* hc counts half-cycles since n->cycles was last brought up to date */
#define SYNC() do { s64 d_ = hc >> 1; n->cycles += (u64)d_; hc -= d_ * 2; lim -= d_ * 2; } while (0)
#define CHKHALT() do { if (mode == RM_PLAIN && unlikely(n->halt[0])) lim = hc; } while (0)
#define BOUND() do { if (mode == RM_PLAIN) lim = hc; else ev |= 2; } while (0)
#define EXC(code, vec, ce) do { pc = raise_exc(c, (code), cur, bd, (ce), (vec)); npc = pc + 4; \
    delay = 0; ftag = ~0ull; ev |= 3; goto tail; } while (0)
#define EXC_X(e) EXC((e) & 0xFF, (e) >> 8, 0)
#define EXC_AD(va, code) do { c->cop0[C0_BADVADDR] = (va); EXC((code), 0, 0); } while (0)

#define MEM_R(va, res, BYTES, RDX) do { u32 pa_; int e_ = xl_r(c, (va), &pa_); \
    if (unlikely(e_)) EXC_X(e_); \
    const u8 *p_ = n64_ram(n, pa_); \
    if (likely(p_)) { res = (RDX); } \
    else { SYNC(); res = n64_read(n, pa_, BYTES); CHKHALT(); } } while (0)
#define MEM_W(va, val, BYTES, WRX) do { u32 pa_; int e_ = xl_w(c, (va), &pa_); \
    if (unlikely(e_)) EXC_X(e_); \
    u8 *p_ = n64_ram(n, pa_); \
    if (likely(p_)) { WRX; if (mode != RM_PLAIN) rec_dirty(n, pa_, BYTES); } \
    else { SYNC(); n64_write(n, pa_, (val), BYTES); CHKHALT(); } } while (0)
/* read-modify-write of the aligned word/doubleword around va (SWL, SDR, ...) */
#define MEM_RMW(va, BYTES, NEW) do { u32 pa_; int e_ = xl_w(c, (va), &pa_); \
    if (unlikely(e_)) EXC_X(e_); \
    pa_ &= ~(u32)(BYTES - 1); SYNC(); \
    u64 m_ = phys_read(n, pa_, BYTES); m_ = (NEW); phys_write(n, pa_, m_, BYTES); CHKHALT(); } while (0)

#define BR_TARGET (cur + 4 + ((u64)SIMM << 2))
#define BRANCH(cond) do { if (cond) npc = BR_TARGET; delay = 1; } while (0)
#define BRANCH_L(cond) do { if (cond) { npc = BR_TARGET; delay = 1; } else { pc = npc; npc = pc + 4; ev |= 2; } } while (0)
#define BRANCH_LINK(cond) do { int t_ = (cond); R[31] = cur + 8; BRANCH(t_); } while (0)
#define BRANCH_LINK_L(cond) do { int t_ = (cond); R[31] = cur + 8; BRANCH_L(t_); } while (0)
#define TRAP(cond) do { if (cond) EXC(EXC_TR, 0, 0); } while (0)

    for (;;) {
        if (mode == RM_PLAIN) {
            if (!(n->cycles < until && !n->halt[0])) break;
            while (n->cycles >= c->cmp_cycle) {
                c->cop0[C0_CAUSE] |= 0x8000;
                c->cmp_cycle += 1ull << 33;
            }
            u64 limit = until < c->cmp_cycle ? until : c->cmp_cycle;
            lim = (s64)(limit - n->cycles) * 2;
            hc = 0;
        } else {
            lim = INT64_MAX;
        }

        while (hc < lim) {
            u64 cur = pc;
            u32 insn;
            int bd = delay;
            u32 st = (u32)c->cop0[C0_STATUS];
            delay = 0;

            if (mode == RM_PLAIN && unlikely((c->cop0[C0_CAUSE] & st & 0xFF00) && (st & (ST_IE | ST_EXL | ST_ERL)) == ST_IE)) {
                pc = raise_exc(c, EXC_INT, cur, bd, 0, 0);
                npc = pc + 4;
                ftag = ~0ull;
                hc += VR4300_HC_PER_INSN;
                continue;
            }

            if (mode == RM_STEP) {
                insn = sinsn;
            } else if (likely((cur & ~0xFFFull) == ftag)) {
                insn = be32(fpage + (cur & 0xFFF));
            } else {
                SYNC();
                /* a hook sees the guest arrive at its address, here, on the way in */
                if (unlikely(n->rec.hooks_on) && !bd && rec_hook_call(n, cur)) {
                    pc = c->pc; npc = pc + 4; ftag = ~0ull;
                    if (mode != RM_PLAIN) goto out;
                    continue;
                }
                int e = fetch_slow(n, c, cur, &insn, &fpage);
                if (unlikely(e)) EXC_X(e);
                ftag = fpage ? (cur & ~0xFFFull) : ~0ull;
                /* pages that hold a hook never go on the fast path, so every fetch in them gets here */
                if (unlikely(n->rec.hooks_on) && fpage && (n->rec.pgs[(u32)(fpage - n->rdram) >> 12] & PG_HOOK)) ftag = ~0ull;
                CHKHALT();
            }
            pc = npc;
            npc = pc + 4;

            switch (insn >> 26) {
            case 0x00:
                switch (insn & 63) {
                case 0x00: R[RD] = SE32(R[RT] << SA); break;
                case 0x02: R[RD] = SE32((u32)R[RT] >> SA); break;
                case 0x03: R[RD] = (u64)(s64)(s32)(u32)((s64)R[RT] >> SA); break;   /* the VR4300 shifts all 64 bits */
                case 0x04: R[RD] = SE32(R[RT] << (R[RS] & 31)); break;
                case 0x06: R[RD] = SE32((u32)R[RT] >> (R[RS] & 31)); break;
                case 0x07: R[RD] = (u64)(s64)(s32)(u32)((s64)R[RT] >> (R[RS] & 31)); break;
                case 0x08: npc = R[RS]; delay = 1; break;
                case 0x09: { u64 t = R[RS]; R[RD] = cur + 8; npc = t; delay = 1; break; }
                case 0x0C: EXC(EXC_SYS, 0, 0);
                case 0x0D: EXC(EXC_BP, 0, 0);
                case 0x0F: break;
                case 0x10: R[RD] = c->hi; break;
                case 0x11: c->hi = R[RS]; break;
                case 0x12: R[RD] = c->lo; break;
                case 0x13: c->lo = R[RS]; break;
                case 0x14: R[RD] = R[RT] << (R[RS] & 63); break;
                case 0x16: R[RD] = R[RT] >> (R[RS] & 63); break;
                case 0x17: R[RD] = (u64)((s64)R[RT] >> (R[RS] & 63)); break;
                case 0x18: {
                    s64 p = (s64)(s32)R[RS] * (s64)(s32)R[RT];
                    c->lo = SE32(p); c->hi = SE32(p >> 32); hc += 4; break;
                }
                case 0x19: {
                    u64 p = (u64)(u32)R[RS] * (u64)(u32)R[RT];
                    c->lo = SE32(p); c->hi = SE32(p >> 32); hc += 4; break;
                }
                case 0x1A: {
                    s32 a = (s32)R[RS], b = (s32)R[RT];
                    if (b == 0) { c->lo = a < 0 ? 1 : ~0ull; c->hi = (u64)(s64)a; }
                    else if (a == INT32_MIN && b == -1) { c->lo = SE32(a); c->hi = 0; }
                    else { c->lo = SE32(a / b); c->hi = SE32(a % b); }
                    hc += 68; break;
                }
                case 0x1B: {
                    u32 a = (u32)R[RS], b = (u32)R[RT];
                    if (b == 0) { c->lo = ~0ull; c->hi = SE32(a); }
                    else { c->lo = SE32(a / b); c->hi = SE32(a % b); }
                    hc += 68; break;
                }
                case 0x1C: {
                    __int128 p = (__int128)(s64)R[RS] * (s64)R[RT];
                    c->lo = (u64)p; c->hi = (u64)(p >> 64); hc += 10; break;
                }
                case 0x1D: {
                    unsigned __int128 p = (unsigned __int128)R[RS] * R[RT];
                    c->lo = (u64)p; c->hi = (u64)(p >> 64); hc += 10; break;
                }
                case 0x1E: {
                    s64 a = (s64)R[RS], b = (s64)R[RT];
                    if (b == 0) { c->lo = a < 0 ? 1 : ~0ull; c->hi = (u64)a; }
                    else if (a == INT64_MIN && b == -1) { c->lo = (u64)a; c->hi = 0; }
                    else { c->lo = (u64)(a / b); c->hi = (u64)(a % b); }
                    hc += 136; break;
                }
                case 0x1F: {
                    u64 a = R[RS], b = R[RT];
                    if (b == 0) { c->lo = ~0ull; c->hi = a; }
                    else { c->lo = a / b; c->hi = a % b; }
                    hc += 136; break;
                }
                case 0x20: { s32 r; if (__builtin_add_overflow((s32)R[RS], (s32)R[RT], &r)) EXC(EXC_OV, 0, 0); R[RD] = (u64)(s64)r; break; }
                case 0x21: R[RD] = SE32(R[RS] + R[RT]); break;
                case 0x22: { s32 r; if (__builtin_sub_overflow((s32)R[RS], (s32)R[RT], &r)) EXC(EXC_OV, 0, 0); R[RD] = (u64)(s64)r; break; }
                case 0x23: R[RD] = SE32(R[RS] - R[RT]); break;
                case 0x24: R[RD] = R[RS] & R[RT]; break;
                case 0x25: R[RD] = R[RS] | R[RT]; break;
                case 0x26: R[RD] = R[RS] ^ R[RT]; break;
                case 0x27: R[RD] = ~(R[RS] | R[RT]); break;
                case 0x2A: R[RD] = (s64)R[RS] < (s64)R[RT]; break;
                case 0x2B: R[RD] = R[RS] < R[RT]; break;
                case 0x2C: { s64 r; if (__builtin_add_overflow((s64)R[RS], (s64)R[RT], &r)) EXC(EXC_OV, 0, 0); R[RD] = (u64)r; break; }
                case 0x2D: R[RD] = R[RS] + R[RT]; break;
                case 0x2E: { s64 r; if (__builtin_sub_overflow((s64)R[RS], (s64)R[RT], &r)) EXC(EXC_OV, 0, 0); R[RD] = (u64)r; break; }
                case 0x2F: R[RD] = R[RS] - R[RT]; break;
                case 0x30: TRAP((s64)R[RS] >= (s64)R[RT]); break;
                case 0x31: TRAP(R[RS] >= R[RT]); break;
                case 0x32: TRAP((s64)R[RS] < (s64)R[RT]); break;
                case 0x33: TRAP(R[RS] < R[RT]); break;
                case 0x34: TRAP(R[RS] == R[RT]); break;
                case 0x36: TRAP(R[RS] != R[RT]); break;
                case 0x38: R[RD] = R[RT] << SA; break;
                case 0x3A: R[RD] = R[RT] >> SA; break;
                case 0x3B: R[RD] = (u64)((s64)R[RT] >> SA); break;
                case 0x3C: R[RD] = R[RT] << (SA + 32); break;
                case 0x3E: R[RD] = R[RT] >> (SA + 32); break;
                case 0x3F: R[RD] = (u64)((s64)R[RT] >> (SA + 32)); break;
                default: EXC(EXC_RI, 0, 0);
                }
                break;

            case 0x01:
                switch (RT) {
                case 0x00: BRANCH((s64)R[RS] < 0); break;
                case 0x01: BRANCH((s64)R[RS] >= 0); break;
                case 0x02: BRANCH_L((s64)R[RS] < 0); break;
                case 0x03: BRANCH_L((s64)R[RS] >= 0); break;
                case 0x08: TRAP((s64)R[RS] >= SIMM); break;
                case 0x09: TRAP(R[RS] >= (u64)SIMM); break;
                case 0x0A: TRAP((s64)R[RS] < SIMM); break;
                case 0x0B: TRAP(R[RS] < (u64)SIMM); break;
                case 0x0C: TRAP((s64)R[RS] == SIMM); break;
                case 0x0E: TRAP((s64)R[RS] != SIMM); break;
                case 0x10: BRANCH_LINK((s64)R[RS] < 0); break;
                case 0x11: BRANCH_LINK((s64)R[RS] >= 0); break;
                case 0x12: BRANCH_LINK_L((s64)R[RS] < 0); break;
                case 0x13: BRANCH_LINK_L((s64)R[RS] >= 0); break;
                default: EXC(EXC_RI, 0, 0);
                }
                break;

            case 0x02: npc = ((cur + 4) & ~0x0FFFFFFFull) | ((u64)(insn & 0x3FFFFFF) << 2); delay = 1; break;
            case 0x03: R[31] = cur + 8; npc = ((cur + 4) & ~0x0FFFFFFFull) | ((u64)(insn & 0x3FFFFFF) << 2); delay = 1; break;
            case 0x04: BRANCH(R[RS] == R[RT]); break;
            case 0x05: BRANCH(R[RS] != R[RT]); break;
            case 0x06: BRANCH((s64)R[RS] <= 0); break;
            case 0x07: BRANCH((s64)R[RS] > 0); break;
            case 0x08: { s32 r; if (__builtin_add_overflow((s32)R[RS], (s32)SIMM, &r)) EXC(EXC_OV, 0, 0); R[RT] = (u64)(s64)r; break; }
            case 0x09: R[RT] = SE32(R[RS] + SIMM); break;
            case 0x0A: R[RT] = (s64)R[RS] < SIMM; break;
            case 0x0B: R[RT] = R[RS] < (u64)SIMM; break;
            case 0x0C: R[RT] = R[RS] & UIMM; break;
            case 0x0D: R[RT] = R[RS] | UIMM; break;
            case 0x0E: R[RT] = R[RS] ^ UIMM; break;
            case 0x0F: R[RT] = SE32(UIMM << 16); break;

            case 0x10:
                if (unlikely(c->mode != 0 && !(st & ST_CU0))) EXC(EXC_CPU, 0, 0);
                switch (RS) {
                case 0x00: SYNC(); { u64 v = SE32(mfc0(n, c, RD)); R[RT] = v; } break;
                case 0x01: SYNC(); R[RT] = mfc0(n, c, RD); break;
                case 0x04: SYNC(); mtc0(n, c, RD, SE32(R[RT])); ftag = ~0ull; BOUND(); break;
                case 0x05: SYNC(); mtc0(n, c, RD, R[RT]); ftag = ~0ull; BOUND(); break;
                case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17:
                case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
                    switch (insn & 63) {
                    case 0x01: tlb_read(c, (u32)c->cop0[C0_INDEX]); ftag = ~0ull; break;
                    case 0x02: tlb_write(c, (u32)c->cop0[C0_INDEX]); ftag = ~0ull; break;
                    case 0x06: SYNC(); tlb_write(c, c0_random(n)); ftag = ~0ull; break;
                    case 0x08: {
                        int i = tlb_find(c, c->cop0[C0_ENTRYHI]);
                        c->cop0[C0_INDEX] = i < 0 ? 0x80000000u : (u32)i;
                        break;
                    }
                    case 0x18: {
                        u32 s = st;
                        if (s & ST_ERL) { pc = c->cop0[C0_ERROREPC]; s &= ~ST_ERL; }
                        else { pc = c->cop0[C0_EPC]; s &= ~ST_EXL; }
                        c->cop0[C0_STATUS] = s;
                        c->llbit = 0;
                        update_mode(c);
                        if (c->mode != 0) flush_tlbcache(c);
                        npc = pc + 4; delay = 0; ftag = ~0ull; ev |= 3;
                        break;
                    }
                    default: EXC(EXC_RI, 0, 0);
                    }
                    break;
                default: EXC(EXC_RI, 0, 0);
                }
                break;

            case 0x11:
                if (unlikely(!(st & ST_CU1))) EXC(EXC_CPU, 0, 1);
                switch (RS) {
                case 0x00: R[RT] = SE32(fget32(c, RD)); break;
                case 0x01: R[RT] = fget64(c, RD); break;
                case 0x02: R[RT] = SE32(RD == 31 ? fcr31_read(c) : RD == 0 ? c->fcr0 : 0); break;
                case 0x04: fset32(c, RD, (u32)R[RT]); break;
                case 0x05: fset64(c, RD, R[RT]); break;
                case 0x06: if (RD == 31 && fcr31_write(c, (u32)R[RT])) EXC(EXC_FPE, 0, 0); break;
                case 0x08: {
                    int t = (c->fcr31 & FCR31_C) != 0;
                    switch (RT & 3) {
                    case 0: BRANCH(!t); break;
                    case 1: BRANCH(t); break;
                    case 2: BRANCH_L(!t); break;
                    default: BRANCH_L(t); break;
                    }
                    break;
                }
                case 0x10: case 0x11: case 0x14: case 0x15: {
                    s64 x = 0;
                    if (fpu_exec(c, insn, &x)) EXC(EXC_FPE, 0, 0);
                    hc += x;
                    break;
                }
                default: EXC(EXC_RI, 0, 0);
                }
                break;

            case 0x12: EXC(EXC_CPU, 0, 2);

            case 0x14: BRANCH_L(R[RS] == R[RT]); break;
            case 0x15: BRANCH_L(R[RS] != R[RT]); break;
            case 0x16: BRANCH_L((s64)R[RS] <= 0); break;
            case 0x17: BRANCH_L((s64)R[RS] > 0); break;
            case 0x18: { s64 r; if (__builtin_add_overflow((s64)R[RS], SIMM, &r)) EXC(EXC_OV, 0, 0); R[RT] = (u64)r; break; }
            case 0x19: R[RT] = R[RS] + SIMM; break;

            case 0x1A: {    /* LDL */
                u64 va = EA, w;
                MEM_R(va & ~7ull, w, 8, be64(p_));
                u32 sh = (u32)(va & 7) * 8;
                R[RT] = (R[RT] & ~(~0ull << sh)) | (w << sh);
                break;
            }
            case 0x1B: {    /* LDR */
                u64 va = EA, w;
                MEM_R(va & ~7ull, w, 8, be64(p_));
                u32 sh = (u32)(7 - (va & 7)) * 8;
                R[RT] = (R[RT] & ~(~0ull >> sh)) | (w >> sh);
                break;
            }

            case 0x20: { u64 va = EA, v; MEM_R(va, v, 1, *p_); R[RT] = (u64)(s64)(s8)v; break; }
            case 0x21: {
                u64 va = EA, v;
                if (unlikely(va & 1)) EXC_AD(va, EXC_ADEL);
                MEM_R(va, v, 2, be16(p_)); R[RT] = (u64)(s64)(s16)v; break;
            }
            case 0x22: {    /* LWL */
                u64 va = EA, w;
                MEM_R(va & ~3ull, w, 4, be32(p_));
                u32 sh = (u32)(va & 3) * 8;
                R[RT] = SE32(((u32)R[RT] & ~(0xFFFFFFFFu << sh)) | ((u32)w << sh));
                break;
            }
            case 0x23: {
                u64 va = EA, v;
                if (unlikely(va & 3)) EXC_AD(va, EXC_ADEL);
                MEM_R(va, v, 4, be32(p_)); R[RT] = SE32(v); break;
            }
            case 0x24: { u64 va = EA, v; MEM_R(va, v, 1, *p_); R[RT] = v; break; }
            case 0x25: {
                u64 va = EA, v;
                if (unlikely(va & 1)) EXC_AD(va, EXC_ADEL);
                MEM_R(va, v, 2, be16(p_)); R[RT] = v; break;
            }
            case 0x26: {    /* LWR */
                u64 va = EA, w;
                MEM_R(va & ~3ull, w, 4, be32(p_));
                u32 sh = (u32)(3 - (va & 3)) * 8;
                R[RT] = SE32(((u32)R[RT] & ~(0xFFFFFFFFu >> sh)) | ((u32)w >> sh));
                break;
            }
            case 0x27: {
                u64 va = EA, v;
                if (unlikely(va & 3)) EXC_AD(va, EXC_ADEL);
                MEM_R(va, v, 4, be32(p_)); R[RT] = v; break;
            }
            case 0x28: { u64 va = EA; MEM_W(va, R[RT], 1, *p_ = (u8)R[RT]); break; }
            case 0x29: {
                u64 va = EA;
                if (unlikely(va & 1)) EXC_AD(va, EXC_ADES);
                MEM_W(va, R[RT], 2, wbe16(p_, (u16)R[RT])); break;
            }
            case 0x2A: {    /* SWL */
                u64 va = EA; u32 sh = (u32)(va & 3) * 8; u32 t = (u32)R[RT];
                MEM_RMW(va, 4, ((u32)m_ & ~(0xFFFFFFFFu >> sh)) | (t >> sh));
                break;
            }
            case 0x2B: {
                u64 va = EA;
                if (unlikely(va & 3)) EXC_AD(va, EXC_ADES);
                MEM_W(va, R[RT], 4, wbe32(p_, (u32)R[RT])); break;
            }
            case 0x2C: {    /* SDL */
                u64 va = EA; u32 sh = (u32)(va & 7) * 8; u64 t = R[RT];
                MEM_RMW(va, 8, (m_ & ~(~0ull >> sh)) | (t >> sh));
                break;
            }
            case 0x2D: {    /* SDR */
                u64 va = EA; u32 sh = (u32)(7 - (va & 7)) * 8; u64 t = R[RT];
                MEM_RMW(va, 8, (m_ & ~(~0ull << sh)) | (t << sh));
                break;
            }
            case 0x2E: {    /* SWR */
                u64 va = EA; u32 sh = (u32)(3 - (va & 3)) * 8; u32 t = (u32)R[RT];
                MEM_RMW(va, 4, ((u32)m_ & ~(0xFFFFFFFFu << sh)) | (t << sh));
                break;
            }
            case 0x2F: break;   /* CACHE: the caches aren't modelled */

            case 0x30: case 0x34: {     /* LL, LLD */
                u64 va = EA, v;
                u32 sz = (insn >> 26) == 0x30 ? 4 : 8;
                if (unlikely(va & (sz - 1))) EXC_AD(va, EXC_ADEL);
                u32 pa;
                int e = xl_r(c, va, &pa);
                if (unlikely(e)) EXC_X(e);
                SYNC();
                v = phys_read(n, pa, (int)sz);
                CHKHALT();
                R[RT] = sz == 4 ? SE32(v) : v;
                c->llbit = 1;
                c->cop0[C0_LLADDR] = pa >> 4;
                break;
            }
            case 0x38: case 0x3C: {     /* SC, SCD */
                u64 va = EA;
                u32 sz = (insn >> 26) == 0x38 ? 4 : 8;
                if (unlikely(va & (sz - 1))) EXC_AD(va, EXC_ADES);
                u32 pa;
                int e = xl_w(c, va, &pa);
                if (unlikely(e)) EXC_X(e);
                if (c->llbit) {
                    SYNC();
                    phys_write(n, pa, R[RT], (int)sz);
                    CHKHALT();
                    R[RT] = 1;
                } else {
                    R[RT] = 0;
                }
                break;
            }
            case 0x37: {
                u64 va = EA, v;
                if (unlikely(va & 7)) EXC_AD(va, EXC_ADEL);
                MEM_R(va, v, 8, be64(p_)); R[RT] = v; break;
            }
            case 0x3F: {
                u64 va = EA;
                if (unlikely(va & 7)) EXC_AD(va, EXC_ADES);
                MEM_W(va, R[RT], 8, wbe64(p_, R[RT])); break;
            }

            case 0x31: {    /* LWC1 */
                u64 va = EA, v;
                if (unlikely(!(st & ST_CU1))) EXC(EXC_CPU, 0, 1);
                if (unlikely(va & 3)) EXC_AD(va, EXC_ADEL);
                MEM_R(va, v, 4, be32(p_)); fset32(c, RT, (u32)v); break;
            }
            case 0x35: {    /* LDC1 */
                u64 va = EA, v;
                if (unlikely(!(st & ST_CU1))) EXC(EXC_CPU, 0, 1);
                if (unlikely(va & 7)) EXC_AD(va, EXC_ADEL);
                MEM_R(va, v, 8, be64(p_)); fset64(c, RT, v); break;
            }
            case 0x39: {    /* SWC1 */
                u64 va = EA;
                if (unlikely(!(st & ST_CU1))) EXC(EXC_CPU, 0, 1);
                if (unlikely(va & 3)) EXC_AD(va, EXC_ADES);
                u32 fv = fget32(c, RT);
                MEM_W(va, fv, 4, wbe32(p_, fv)); break;
            }
            case 0x3D: {    /* SDC1 */
                u64 va = EA;
                if (unlikely(!(st & ST_CU1))) EXC(EXC_CPU, 0, 1);
                if (unlikely(va & 7)) EXC_AD(va, EXC_ADES);
                u64 fv = fget64(c, RT);
                MEM_W(va, fv, 8, wbe64(p_, fv)); break;
            }

            default: EXC(EXC_RI, 0, 0);
            }

tail:
            hc += VR4300_HC_PER_INSN;
            R[0] = 0;
            if (mode != RM_PLAIN) {
                ninsn++;
                if (mode == RM_STEP) goto out;
                if (ev || (bd && !delay) || (!delay && !(pc & 0xFFF))) goto out;
            }
        }
        if (mode != RM_PLAIN) break;
        SYNC();
    }

out:
    if (mode == RM_STEP) {
        *shc = hc;
        if (ev & 1) { c->pc = pc; c->next_pc = npc; c->in_delay = 0; }
        return (u64)ev;
    }
    if (mode == RM_BLOCK) {
        s64 d = hc >> 1;
        n->cycles += (u64)d;
        n->rec.hrem = (u32)(hc - d * 2);
        n->rec.interp_cycles += (u64)d;
    }
    c->pc = pc;
    c->in_delay = (u32)delay;
    c->next_pc = npc;
    if (mode == RM_PLAIN) {
        fcr31_read(c);      /* the host's sticky flags go into FCR31 */
        feclearexcept(FE_ALL_EXCEPT);
        fesetround(FE_TONEAREST);
    }
    return ninsn;
}

void vr4300_run(n64 *n, u64 until) {
    if (unlikely(n->rec.mode)) { rec_run(n, until); return; }
    run_impl(n, until, RM_PLAIN, 0, 0, 0, NULL);
}

int vr4300_rec_step(n64 *n, u32 insn, u64 cur, int bd, s64 *hc) {
    return (int)run_impl(n, 0, RM_STEP, insn, cur, bd, hc);
}

u64 vr4300_rec_block(n64 *n) {
    return run_impl(n, 0, RM_BLOCK, 0, 0, 0, NULL);
}

/* Count/Compare and interrupts, taken between blocks */
void vr4300_rec_boundary(n64 *n) {
    vr4300 *c = &n->cpu;
    while (n->cycles >= c->cmp_cycle) {
        c->cop0[C0_CAUSE] |= 0x8000;
        c->cmp_cycle += 1ull << 33;
    }
    u32 st = (u32)c->cop0[C0_STATUS];
    if (unlikely((c->cop0[C0_CAUSE] & st & 0xFF00) && (st & (ST_IE | ST_EXL | ST_ERL)) == ST_IE)) {
        u64 cur = c->pc;
        int bd = (int)c->in_delay;
        u64 pc = raise_exc(c, EXC_INT, cur, bd, 0, 0);
        c->pc = pc; c->next_pc = pc + 4; c->in_delay = 0;
        s64 hc = (s64)n->rec.hrem + VR4300_HC_PER_INSN;
        s64 d = hc >> 1;
        n->cycles += (u64)d;
        n->rec.hrem = (u32)(hc - d * 2);
        n->rec.interp_cycles += (u64)d;
    }
}

void vr4300_rec_begin(n64 *n) { fp_set_round(&n->cpu); feclearexcept(FE_ALL_EXCEPT); }
void vr4300_rec_end(n64 *n) {
    fcr31_read(&n->cpu);
    feclearexcept(FE_ALL_EXCEPT);
    fesetround(FE_TONEAREST);
}
