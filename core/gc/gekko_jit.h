/* Gekko JIT: a block-translating x86-64 recompiler for the interpreter in gekko.c.
 *
 * This file is #included by gekko.c (one translation unit, so the generated code and the
 * interpreter share the same statics). The interpreter stays the reference: every
 * instruction the JIT does not compile is run by exec_one(), the interpreter's own switch.
 *
 * Blocks: a run of instructions inside one physical page, ended by a branch (or the page's
 * end, or a length cap). Key: (physical address, effective pc). A block keeps the guest
 * registers in the gekko struct (no register caching across instructions), so exits, faults
 * and helper calls always see the architectural state.
 *
 * Time and events: g->cycles is brought up to date before anything that can look at it.
 * A block starts with a guard: if running all of it (but the last instruction) would cross
 * run_limit, it returns without executing anything and the interpreter finishes the slice,
 * so events land on the same instruction as in the interpreter.
 *
 * Faults and slow paths: loads and stores check the translation cache inline; anything else
 * (a miss, a page straddle, MMIO, locked cache, a page that holds code) re-runs the whole
 * instruction through exec_one, which raises the same exceptions with the same state.
 *
 * Invalidation: has_code[page] is set for every page that holds a block. A store into such a
 * page (the interpreter's, a block's, or any DMA through gc_dirty) drops every block in it.
 *
 * Written from the x86-64 and PowerPC 750CL manuals. Disabled with GC_JIT=0. */

#if (defined(__x86_64__) || defined(_M_X64)) && !defined(GC_NO_JIT)
#define GEKKO_JIT 1

#ifdef _WIN32
void *__stdcall VirtualAlloc(void *, size_t, unsigned long, unsigned long);
#else
#include <sys/mman.h>
#include <unistd.h>
#include <sys/syscall.h>
#endif

#define JIT_CODE_SIZE (64u << 20)
#define JBLK_MAX 40000u
#define JIT_MAXLEN 64
#define JIT_TAB_BITS 14
static inline u32 jit_hash(u32 pa, u32 epc) { return (((pa >> 2) * 0x9E3779B1u) + (epc >> 2)) >> (32 - JIT_TAB_BITS); }

typedef struct jblk {
    struct jblk *hnext, *pnext;
    u32 pa, epc, n;
    u8 *code;
    u32 *src;                                          /* verify mode: the words it was built from */
} jblk;

static int jit_state;                                  /* 0 = not tried, 1 = on, -1 = off */
static u8 *jit_wr, *jit_rx;                            /* the code buffer, written and executed through */
static size_t jit_used;
typedef struct { u8 *disp; u32 tgt, pa; } jsite;      /* a chained exit: the rel32 to patch, its target (effective, physical) */
#define JSITE_MAX (JBLK_MAX * 3u)
static jsite *jit_sites;
static u32 jit_nsite;
/* the jump cache: blocks reached by a computed or cross-page jump, looked up by the generated code itself (physical pc, effective pc) */
#define JIT_DC_BITS 14
static struct { u32 pa, epc; u8 *code; } jit_dc[1u << JIT_DC_BITS];
static inline void jit_dc_put(const jblk *b) {
    u32 i = (b->pa >> 2) & ((1u << JIT_DC_BITS) - 1);
    jit_dc[i].pa = b->pa; jit_dc[i].epc = b->epc; jit_dc[i].code = b->code;
}
static jblk *jit_pool;
static u32 jit_npool;
static jblk *jit_tab[1u << JIT_TAB_BITS];
static jblk *jit_head[MEM1_SIZE >> 12];
static u8 jit_nojit[MEM1_SIZE >> 12];
static u8 jit_pgcnt[MEM1_SIZE >> 12];
static int jit_abort;                                   /* a store hit a page of blocks while the running block was inside an interpreted instruction */
static const u8 *jit_pg;                               /* the page the running block lives in */
static const gc *jit_owner;
static int (*jit_enter)(gc *, const void *);
static int jit_stats;
static long jit_limit = -1, jit_ncomp;
static u64 jit_st_disp, jit_st_native, jit_st_fb, jit_st_int, jit_st_inval, jit_st_flush;
static u32 jit_pgmax = 8;
static int jit_chain = 1;
static int jit_fma;                                    /* the host has fused multiply-add */
static inline void jit_count_int(void) { jit_st_int += (u64)jit_stats; }

/* ── x86-64 emitter ── */

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
enum { CC_B = 2, CC_AE = 3, CC_E = 4, CC_NE = 5, CC_BE = 6, CC_A = 7, CC_S = 8, CC_NS = 9,
       CC_L = 12, CC_GE = 13, CC_LE = 14, CC_G = 15 };
#ifdef _WIN32
enum { A1 = RCX, A2 = RDX, A3 = R8, A4 = R9 };
#else
enum { A1 = RDI, A2 = RSI, A3 = RDX, A4 = RCX };
#endif

static u8 *jc;                                         /* the emit cursor */

static inline void e1(u32 b) { *jc++ = (u8)b; }
static inline void e4(u32 v) { memcpy(jc, &v, 4); jc += 4; }
static inline void e8(u64 v) { memcpy(jc, &v, 8); jc += 8; }

static void rexp(int w, int reg, int idx, int base) {
    int r = 0x40 | (w << 3) | (((reg >> 3) & 1) << 2) | ((idx >= 0 ? (idx >> 3) & 1 : 0) << 1) | ((base >> 3) & 1);
    if (r != 0x40) e1((u32)r);
}
static void eop(u32 op) {
    if (op > 0xFFFF) { e1(op >> 16); e1((op >> 8) & 0xFF); e1(op & 0xFF); }
    else if (op > 0xFF) { e1(op >> 8); e1(op & 0xFF); }
    else e1(op);
}
static void modrm_rr(int reg, int rm) { e1(0xC0 | ((reg & 7) << 3) | (rm & 7)); }
static void modrm_m(int reg, int base, int idx, int sc, s32 disp) {
    int mod = (disp == 0 && (base & 7) != 5) ? 0 : (disp >= -128 && disp <= 127) ? 1 : 2;
    if (idx >= 0 || (base & 7) == 4) {
        e1((u32)(mod << 6) | ((reg & 7) << 3) | 4);
        e1((u32)(sc << 6) | (((idx >= 0 ? idx : 4) & 7) << 3) | (base & 7));
    } else {
        e1((u32)(mod << 6) | ((reg & 7) << 3) | (base & 7));
    }
    if (mod == 1) e1((u32)disp & 0xFF); else if (mod == 2) e4((u32)disp);
}
static void x_rr(int w, u32 op, int reg, int rm) { rexp(w, reg, -1, rm); eop(op); modrm_rr(reg, rm); }
static void x_rm(int w, u32 op, int reg, int base, s32 d) { rexp(w, reg, -1, base); eop(op); modrm_m(reg, base, -1, 0, d); }
static void x_rx(int w, u32 op, int reg, int base, int idx, int sc, s32 d) { rexp(w, reg, idx, base); eop(op); modrm_m(reg, base, idx, sc, d); }

static void mov_rm(int r, int base, s32 d) { x_rm(0, 0x8B, r, base, d); }
static void mov_mr(int base, s32 d, int r) { x_rm(0, 0x89, r, base, d); }
static void mov_rr(int d, int s) { x_rr(0, 0x89, s, d); }
static void mov_rr64(int d, int s) { x_rr(1, 0x89, s, d); }
static void mov_ri(int r, u32 v) { rexp(0, 0, -1, r); e1(0xB8 + (r & 7)); e4(v); }
static void mov_ri64(int r, u64 v) { rexp(1, 0, -1, r); e1(0xB8 + (r & 7)); e8(v); }
static void mov_mi(int base, s32 d, u32 v) { x_rm(0, 0xC7, 0, base, d); e4(v); }

/* ALU group: 0 add, 1 or, 2 adc, 3 sbb, 4 and, 5 sub, 6 xor, 7 cmp */
static void alu_ri(int n, int r, s32 v) {
    rexp(0, 0, -1, r);
    if (v >= -128 && v <= 127) { e1(0x83); modrm_rr(n, r); e1((u32)v & 0xFF); }
    else { e1(0x81); modrm_rr(n, r); e4((u32)v); }
}
static void alu_ri64(int n, int r, s32 v) {
    rexp(1, 0, -1, r);
    if (v >= -128 && v <= 127) { e1(0x83); modrm_rr(n, r); e1((u32)v & 0xFF); }
    else { e1(0x81); modrm_rr(n, r); e4((u32)v); }
}
static void alu_rr(int n, int d, int s) { x_rr(0, (u32)(n * 8 + 1), s, d); }
static void alu_rm(int n, int r, int base, s32 d) { x_rm(0, (u32)(n * 8 + 3), r, base, d); }
static void alu_mi64(int n, int base, s32 d, s32 v) {
    if (v >= -128 && v <= 127) { x_rm(1, 0x83, n, base, d); e1((u32)v & 0xFF); }
    else { x_rm(1, 0x81, n, base, d); e4((u32)v); }
}
static void shift_ri(int n, int r, int c) { if (!c) return; x_rr(0, 0xC1, n, r); e1((u32)c); }   /* 0 rol, 1 ror, 4 shl, 5 shr, 7 sar */
static void shift_cl(int n, int r) { x_rr(0, 0xD3, n, r); }
static void test_rr(int a, int b) { x_rr(0, 0x85, b, a); }
static void not_r(int r) { x_rr(0, 0xF7, 2, r); }
static void neg_r(int r) { x_rr(0, 0xF7, 3, r); }
static void bswap_r(int r) { rexp(0, 0, -1, r); e1(0x0F); e1(0xC8 + (r & 7)); }
static void setcc(int cc, int r) { x_rr(0, 0x0F90u + (u32)cc, 0, r); }                      /* r must be al/cl/dl */
static void cmov(int cc, int d, int s) { x_rr(0, 0x0F40u + (u32)cc, d, s); }
static void movzx8(int d, int s) { x_rr(0, 0x0FB6, d, s); }
static u8 *jcc(int cc) { e1(0x0F); e1(0x80 + (u32)cc); e4(0); return jc - 4; }
static u8 *jmp32(void) { e1(0xE9); e4(0); return jc - 4; }
static void patch_here(u8 *at) { s32 rel = (s32)(jc - (at + 4)); memcpy(at, &rel, 4); }
static void bt_ri(int r, int bit) { x_rr(0, 0x0FBA, 4, r); e1((u32)bit); }
static void bt_mi(int base, s32 d, int bit) { x_rm(0, 0x0FBA, 4, base, d); e1((u32)bit); }
static void ret0(void) { alu_rr(6, RAX, RAX); e1(0xC3); }                                 /* xor eax,eax; ret */

#define O_GPR(n) ((s32)(offsetof(gekko, gpr) + 4u * (n)))
#define O_CR ((s32)offsetof(gekko, cr))
#define O_XER ((s32)offsetof(gekko, xer))
#define O_LR ((s32)offsetof(gekko, lr))
#define O_CTR ((s32)offsetof(gekko, ctr))
#define O_PC ((s32)offsetof(gekko, pc))
#define O_RUNLIM ((s32)offsetof(gekko, run_limit))
#define O_CYC ((s32)offsetof(gc, cycles))

static void ldg(int reg, u32 n) { mov_rm(reg, R12, O_GPR(n)); }
static void stg(u32 n, int reg) { mov_mr(R12, O_GPR(n), reg); }

static void emit_call(const void *fn) {
    mov_ri64(RAX, (u64)(uintptr_t)fn);
#ifdef _WIN32
    e1(0x48); e1(0x83); e1(0xEC); e1(0x20);            /* sub rsp,32: the callee's shadow space */
#endif
    e1(0xFF); e1(0xD0);                                /* call rax */
#ifdef _WIN32
    e1(0x48); e1(0x83); e1(0xC4); e1(0x20);
#endif
}

/* ── the pieces of PowerPC state the templates touch ── */

/* ecx = a 4-bit value; stores it as CR field n (clobbers ecx, edx) */
static void crf_store(u32 n) {
    u32 sh = 28 - 4 * n;
    shift_ri(4, RCX, (int)sh);
    mov_rm(RDX, R12, O_CR);
    alu_ri(4, RDX, (s32)~(0xFu << sh));
    alu_rr(1, RDX, RCX);
    mov_mr(R12, O_CR, RDX);
}
/* flags from a compare are live: ecx = lt 8 / gt 4 / eq 2 | SO, stored to field n */
static void cmp_to_crf(u32 n, int cc_lt) {
    mov_ri(RCX, 4);
    mov_ri(RDX, 8);
    cmov(cc_lt, RCX, RDX);
    mov_ri(RDX, 2);
    cmov(CC_E, RCX, RDX);
    mov_rm(RDX, R12, O_XER);
    shift_ri(5, RDX, 31);
    alu_rr(1, RCX, RDX);
    crf_store(n);
}
/* eax = the result; sets CR0 from it (clobbers ecx, edx) */
static void rc0_eax(void) {
    test_rr(RAX, RAX);
    mov_ri(RCX, 4);
    mov_ri(RDX, 8);
    cmov(CC_S, RCX, RDX);
    mov_ri(RDX, 2);
    cmov(CC_E, RCX, RDX);
    mov_rm(RDX, R12, O_XER);
    shift_ri(5, RDX, 31);
    alu_rr(1, RCX, RDX);
    crf_store(0);
}
/* ecx = 0 or 1: XER[CA] = ecx (clobbers ecx, edx) */
static void ca_store(void) {
    shift_ri(4, RCX, 29);
    mov_rm(RDX, R12, O_XER);
    alu_ri(4, RDX, (s32)~XER_CA);
    alu_rr(1, RDX, RCX);
    mov_mr(R12, O_XER, RDX);
}
static void ca_from_cc(int cc) { setcc(cc, RCX); movzx8(RCX, RCX); ca_store(); }
/* CF = XER[CA] (clobbers ecx) */
static void ca_to_cf(void) { mov_rm(RCX, R12, O_XER); bt_ri(RCX, 29); }

/* ── block compiler ── */

typedef struct {
    u8 *at[16]; int n;                                 /* the jumps that come here */
    u32 insn, pc, pb, pa_, sa;                         /* the instruction; pending cycles before and after it; static cost after it */
    u8 *resume;
    u8 *wgp; int wsize, upd;                           /* a store: the jump taken when the page isn't memory, its size, the register it updates (-1 none) */
} jstub;

static struct {
    jstub st[JIT_MAXLEN + 4];
    int nst;
    u32 page_off;                                      /* pa & ~0xFFF, for lea of the page pointer */
    u32 slast, sa;                                     /* static cycles before the block's last instruction; after the current one */
    u32 epc;                                           /* the block's effective start */
    gc *g;
    int fpok; u32 gqrok;                               /* checked already in this block: MSR[FP] and HID2[PSE]; which halves of which GQRs */
    struct { u8 *disp; u32 tgt; } lk[8]; int nlk;      /* exits to a fixed pc in the same page: jumps that get chained */
} jx;

static int jit_cost(u32 insn) {
    int c = GEKKO_CPI;
    u32 op = insn >> 26;
    if (op == 46 || op == 47) c += 32 - (int)((insn >> 21) & 31);
    else if (op == 31) {
        u32 xo = ((insn >> 1) & 0x3FF) & 0x1FF;
        if (xo == 235) c += 3;
        else if (xo == 459 || xo == 491) c += 18;
        else if (((insn >> 1) & 0x3FF) == 597 || ((insn >> 1) & 0x3FF) == 725) c += ((insn >> 11) & 31) ? (int)((insn >> 11) & 31) : 32;
    }
    return c;
}

static int jit_is_branch(u32 insn) {
    u32 op = insn >> 26;
    if (op == 16 || op == 18) return 1;
    if (op == 19) { u32 xo = (insn >> 1) & 0x3FF; return xo == 16 || xo == 528 || xo == 50; }
    return op == 17;
}

static void emit_flush(u32 pend) { if (pend) alu_mi64(0, RBX, O_CYC, (s32)pend); }

/* leave to the pc in eax: straight into its block if the jump cache knows it (same translation, same block), else back to the dispatcher */
static void emit_lookup_exit(void) {
    u8 *miss[5]; int nm = 0;
    mov_mr(R12, O_PC, RAX);
    mov_rr(RCX, RAX);
    shift_ri(5, RCX, 12);
    movzx8(RDX, RCX);
    x_rx(0, 0x3B, RCX, R12, RDX, 2, (s32)(offsetof(gekko, tlb_tag) + ACC_FETCH * 1024u));
    miss[nm++] = jcc(CC_NE);
    x_rx(0, 0x8B, RDX, R12, RDX, 2, (s32)(offsetof(gekko, tlb_pa) + ACC_FETCH * 1024u));
    mov_rr(R8, RAX);
    alu_ri(4, R8, 0xFFF);
    alu_rr(1, RDX, R8);                                /* edx = pa */
    alu_ri(7, RDX, (s32)MEM1_SIZE);
    miss[nm++] = jcc(CC_AE);
    mov_rr(R8, RDX);
    shift_ri(5, R8, 2);
    alu_ri(4, R8, (1 << JIT_DC_BITS) - 1);
    shift_ri(4, R8, 4);
    mov_ri64(R9, (u64)(uintptr_t)jit_dc);
    x_rx(0, 0x3B, RDX, R9, R8, 0, 0);                  /* cmp edx,[dc.pa] */
    miss[nm++] = jcc(CC_NE);
    x_rx(0, 0x3B, RAX, R9, R8, 0, 4);                  /* cmp eax,[dc.epc] */
    miss[nm++] = jcc(CC_NE);
    x_rx(0, 0xFF, 4, R9, R8, 0, 8);                    /* jmp [dc.code] */
    for (int i = 0; i < nm; i++) patch_here(miss[i]);
    ret0();
}

/* the end of a block that goes to a fixed pc: a jump to the next block when it is in this page (patched once that block exists),
 * otherwise back to the dispatcher */
static void emit_chain(u32 tgt) {
    if (jit_chain && ((tgt ^ jx.epc) >> 12) == 0 && !(tgt & 3) && jx.nlk < 8) {
        jx.lk[jx.nlk].disp = jmp32();
        jx.lk[jx.nlk++].tgt = tgt;
    } else { mov_ri(RAX, tgt); emit_lookup_exit(); }
}

/* leave the block: c->pc = pc (an immediate), cycles brought up to date */
static void emit_exit_pc(u32 pend, u32 pc) {
    emit_flush(pend);
    mov_mi(R12, O_PC, pc);
    emit_chain(pc);
}

/* a call to the interpreter for one instruction; the cycles before it must be flushed */
static int jit_interp_fn(gc *g, u32 insn, u32 pc, u32 need);
static void emit_interp_call(u32 insn, u32 pc, u32 need) {
    mov_rr64(A1, RBX);
    mov_ri(A2, insn);
    mov_ri(A3, pc);
    mov_ri(A4, need | jx.page_off);                    /* the page the block lives in rides along with the count (need < 4096) */
    emit_call((const void *)jit_interp_fn);
}

static jstub *stub_new(u32 insn, u32 pc, u32 pb, u32 pa_) {
    jstub *s = &jx.st[jx.nst++];
    s->n = 0; s->insn = insn; s->pc = pc; s->pb = pb; s->pa_ = pa_; s->sa = jx.sa; s->resume = NULL; s->wgp = NULL; s->upd = -1;
    return s;
}
static void stub_jcc(jstub *s, int cc) { s->at[s->n++] = jcc(cc); }

/* the instruction by the interpreter, inline (the cycles before it are flushed here, so the pending count restarts at 0) */
static void emit_fallback(u32 insn, u32 pc, u32 pb, int ends) {
    emit_flush(pb);
    emit_interp_call(insn, pc, jx.slast - jx.sa);
    test_rr(RAX, RAX);
    if (ends) { ret0(); return; }
    u8 *j = jcc(CC_NE);
    ret0();
    patch_here(j);
}

#include "gc/gekko_jfp.h"

static void emit_stubs(void) {
    for (int i = 0; i < jx.nst; i++) {
        jstub *s = &jx.st[i];
        if (s->wgp) emit_wgp_path(s);
        for (int k = 0; k < s->n; k++) patch_here(s->at[k]);
        emit_flush(s->pb);
        emit_interp_call(s->insn, s->pc, jx.slast - s->sa);
        test_rr(RAX, RAX);
        u8 *j = jcc(CC_NE);
        ret0();
        patch_here(j);
        alu_mi64(5, RBX, O_CYC, (s32)s->pa_);
        u8 *b = jmp32();
        s32 rel = (s32)(s->resume - (b + 4)); memcpy(b, &rel, 4);
    }
    jx.nst = 0;
}

/* the not-taken side of a conditional branch at pc: the idle detector forgets its loop if this closes it */
static void emit_idl_reset(u32 pc) {
    x_rm(0, 0x81, 7, R15, 4); e4(pc);                  /* cmp dword [idl.B], pc */
    u8 *j = jcc(CC_NE);
    mov_mi(R15, 0, 0xFFFFFFFFu);                       /* idl.T = ~0 */
    patch_here(j);
}

static void emit_branch(u32 insn, u32 pc, u32 pa_total) {
    u32 op = insn >> 26, bo = (insn >> 21) & 31, bi = (insn >> 16) & 31;
    int lk = insn & 1;
    u8 *nt[2]; int nn = 0;
    int cond = 0;
    if (op == 18) {
        u32 d = (u32)(((s32)(insn << 6)) >> 6) & ~3u;
        u32 tgt = (insn & 2) ? d : pc + d;
        if (lk) mov_mi(R12, O_LR, pc + 4);
        emit_flush(pa_total);
        mov_mi(R12, O_PC, tgt);
        if (tgt <= pc && pc - tgt <= IDLE_MAX && !(insn & 3)) {
            mov_rr64(A1, RBX);
            x_rm(1, 0x8D, A2, R13, (s32)jx.page_off);          /* lea a2,[r13+page] */
            mov_ri(A3, tgt);
            mov_ri(A4, pc);
            emit_call((const void *)idle_arrive);
        }
        emit_chain(tgt);
        return;
    }
    int isctr = 0, isreg = 0;
    if (op == 19) { isctr = ((insn >> 1) & 0x3FF) == 528; isreg = 1; }
    if (isreg) {                                       /* bclr, bcctr: the target is read before LK writes LR */
        mov_rm(RAX, R12, isctr ? O_CTR : O_LR);
        alu_ri(4, RAX, -4);
        mov_rr(R11, RAX);
    }
    if (!isctr && !(bo & 4)) {
        mov_rm(RAX, R12, O_CTR);
        alu_ri(5, RAX, 1);
        mov_mr(R12, O_CTR, RAX);
        cond = 1;
    }
    if (lk) mov_mi(R12, O_LR, pc + 4);
    if (!isctr && !(bo & 4)) nt[nn++] = jcc((bo & 2) ? CC_NE : CC_E);
    if (!(bo & 0x10)) {
        bt_mi(R12, O_CR, (int)(31 - bi));
        nt[nn++] = jcc(((bo >> 3) & 1) ? 3 /* jae = jnc */ : 2 /* jb = jc */);
    }
    (void)cond;
    /* taken */
    if (isreg) {
        emit_flush(pa_total);
        mov_rr(RAX, R11);
        emit_lookup_exit();
    } else {
        u32 d = (u32)(s32)(s16)(insn & 0xFFFC);
        u32 tgt = (insn & 2) ? d : pc + d;
        emit_flush(pa_total);
        mov_mi(R12, O_PC, tgt);
        if (tgt <= pc && pc - tgt <= IDLE_MAX && (bo & 4) && !(insn & 3)) {
            mov_rr64(A1, RBX);
            x_rm(1, 0x8D, A2, R13, (s32)jx.page_off);
            mov_ri(A3, tgt);
            mov_ri(A4, pc);
            emit_call((const void *)idle_arrive);
        }
        emit_chain(tgt);
    }
    if (nn) {
        for (int i = 0; i < nn; i++) patch_here(nt[i]);
        if (op == 16) emit_idl_reset(pc);
        emit_exit_pc(pa_total, pc + 4);
    } else {
        /* always taken: nothing falls through */
    }
}

/* Compiles one instruction natively, or returns 0 (the caller emits an interpreter call) */
static int emit_native(u32 insn, u32 pc, u32 pb, u32 pa_) {
    u32 op = insn >> 26;
    u32 rt = (insn >> 21) & 31, ra = (insn >> 16) & 31, rb = (insn >> 11) & 31;
    s32 simm = (s16)insn;
    u32 uimm = insn & 0xFFFF;
    int rc = insn & 1;
    if (emit_fp(insn, pc, pb, pa_)) return 1;
    switch (op) {
    case 7: ldg(RAX, ra); x_rr(0, 0x69, RAX, RAX); e4((u32)simm); stg(rt, RAX); return 1;
    case 8:                                                     /* subfic */
        mov_ri(RAX, (u32)simm); alu_rm(5, RAX, R12, O_GPR(ra)); stg(rt, RAX); ca_from_cc(CC_AE); return 1;
    case 10: ldg(RAX, ra); alu_ri(7, RAX, (s32)uimm); cmp_to_crf((insn >> 23) & 7, CC_B); return 1;
    case 11: ldg(RAX, ra); alu_ri(7, RAX, simm); cmp_to_crf((insn >> 23) & 7, CC_L); return 1;
    case 12: case 13:
        ldg(RAX, ra); alu_ri(0, RAX, simm); setcc(CC_B, RCX); stg(rt, RAX);
        movzx8(RCX, RCX); ca_store();
        if (op == 13) rc0_eax();
        return 1;
    case 14: if (ra) { ldg(RAX, ra); if (simm) alu_ri(0, RAX, simm); } else mov_ri(RAX, (u32)simm); stg(rt, RAX); return 1;
    case 15: { u32 v = insn << 16; if (ra) { ldg(RAX, ra); if (v) alu_ri(0, RAX, (s32)v); } else mov_ri(RAX, v); stg(rt, RAX); return 1; }
    case 16: case 18: emit_branch(insn, pc, pb + (u32)jit_cost(insn)); return 2;
    case 20: {
        u32 m = mask32((insn >> 6) & 31, (insn >> 1) & 31);
        ldg(RAX, rt); shift_ri(0, RAX, (int)rb); alu_ri(4, RAX, (s32)m);
        ldg(RCX, ra); alu_ri(4, RCX, (s32)~m); alu_rr(1, RAX, RCX); stg(ra, RAX);
        if (rc) rc0_eax();
        return 1;
    }
    case 21: {
        u32 m = mask32((insn >> 6) & 31, (insn >> 1) & 31);
        ldg(RAX, rt); shift_ri(0, RAX, (int)rb);
        if (m != 0xFFFFFFFFu) alu_ri(4, RAX, (s32)m);
        stg(ra, RAX);
        if (rc) rc0_eax();
        return 1;
    }
    case 23: {
        u32 m = mask32((insn >> 6) & 31, (insn >> 1) & 31);
        ldg(RCX, rb); ldg(RAX, rt); shift_cl(0, RAX);
        if (m != 0xFFFFFFFFu) alu_ri(4, RAX, (s32)m);
        stg(ra, RAX);
        if (rc) rc0_eax();
        return 1;
    }
    case 24: if (!(rt == ra && uimm == 0)) { ldg(RAX, rt); if (uimm) alu_ri(1, RAX, (s32)uimm); stg(ra, RAX); } return 1;
    case 25: ldg(RAX, rt); alu_ri(1, RAX, (s32)(uimm << 16)); stg(ra, RAX); return 1;
    case 26: ldg(RAX, rt); if (uimm) alu_ri(6, RAX, (s32)uimm); stg(ra, RAX); return 1;
    case 27: ldg(RAX, rt); alu_ri(6, RAX, (s32)(uimm << 16)); stg(ra, RAX); return 1;
    case 28: ldg(RAX, rt); alu_ri(4, RAX, (s32)uimm); stg(ra, RAX); rc0_eax(); return 1;
    case 29: ldg(RAX, rt); alu_ri(4, RAX, (s32)(uimm << 16)); stg(ra, RAX); rc0_eax(); return 1;
    case 32: emit_mem(insn, pc, pb, pa_, 0, 4, 0, 0, 0, 0); return 1;
    case 33: emit_mem(insn, pc, pb, pa_, 0, 4, 0, 0, 1, 0); return 1;
    case 34: emit_mem(insn, pc, pb, pa_, 0, 1, 0, 0, 0, 0); return 1;
    case 35: emit_mem(insn, pc, pb, pa_, 0, 1, 0, 0, 1, 0); return 1;
    case 36: emit_mem(insn, pc, pb, pa_, 1, 4, 0, 0, 0, 0); return 1;
    case 37: emit_mem(insn, pc, pb, pa_, 1, 4, 0, 0, 1, 0); return 1;
    case 38: emit_mem(insn, pc, pb, pa_, 1, 1, 0, 0, 0, 0); return 1;
    case 39: emit_mem(insn, pc, pb, pa_, 1, 1, 0, 0, 1, 0); return 1;
    case 40: emit_mem(insn, pc, pb, pa_, 0, 2, 0, 0, 0, 0); return 1;
    case 41: emit_mem(insn, pc, pb, pa_, 0, 2, 0, 0, 1, 0); return 1;
    case 42: emit_mem(insn, pc, pb, pa_, 0, 2, 1, 0, 0, 0); return 1;
    case 43: emit_mem(insn, pc, pb, pa_, 0, 2, 1, 0, 1, 0); return 1;
    case 44: emit_mem(insn, pc, pb, pa_, 1, 2, 0, 0, 0, 0); return 1;
    case 45: emit_mem(insn, pc, pb, pa_, 1, 2, 0, 0, 1, 0); return 1;
    case 19:
        switch ((insn >> 1) & 0x3FF) {
        case 16: case 528: emit_branch(insn, pc, pb + (u32)jit_cost(insn)); return 2;
        case 150: return 1;                                     /* isync */
        case 0:                                                 /* mcrf */
            mov_rm(RCX, R12, O_CR); shift_ri(5, RCX, (int)(28 - 4 * ((insn >> 18) & 7))); alu_ri(4, RCX, 0xF);
            crf_store((insn >> 23) & 7);
            return 1;
        case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449: {
            u32 xo = (insn >> 1) & 0x3FF;
            mov_rm(RAX, R12, O_CR); mov_rr(RCX, RAX);
            shift_ri(5, RAX, (int)(31 - ra)); shift_ri(5, RCX, (int)(31 - rb));
            switch (xo) {
            case 33: alu_rr(1, RAX, RCX); not_r(RAX); break;              /* crnor */
            case 129: not_r(RCX); alu_rr(4, RAX, RCX); break;             /* crandc */
            case 193: alu_rr(6, RAX, RCX); break;                         /* crxor */
            case 225: alu_rr(4, RAX, RCX); not_r(RAX); break;             /* crnand */
            case 257: alu_rr(4, RAX, RCX); break;                         /* crand */
            case 289: alu_rr(6, RAX, RCX); not_r(RAX); break;             /* creqv */
            case 417: not_r(RCX); alu_rr(1, RAX, RCX); break;             /* crorc */
            default: alu_rr(1, RAX, RCX); break;                          /* cror */
            }
            alu_ri(4, RAX, 1); shift_ri(4, RAX, (int)(31 - rt));
            mov_rm(RCX, R12, O_CR); alu_ri(4, RCX, (s32)~(1u << (31 - rt))); alu_rr(1, RCX, RAX); mov_mr(R12, O_CR, RCX);
            return 1;
        }
        default: return 0;
        }
    case 31: {
        u32 xo = (insn >> 1) & 0x3FF;
        int oe = (insn & 0x400) != 0;
        switch (xo) {
        case 0: ldg(RAX, ra); alu_rm(7, RAX, R12, O_GPR(rb)); cmp_to_crf((insn >> 23) & 7, CC_L); return 1;
        case 32: ldg(RAX, ra); alu_rm(7, RAX, R12, O_GPR(rb)); cmp_to_crf((insn >> 23) & 7, CC_B); return 1;
        case 266: if (oe) return 0; ldg(RAX, ra); alu_rm(0, RAX, R12, O_GPR(rb)); stg(rt, RAX); if (rc) rc0_eax(); return 1;
        case 40: if (oe) return 0; ldg(RAX, rb); alu_rm(5, RAX, R12, O_GPR(ra)); stg(rt, RAX); if (rc) rc0_eax(); return 1;
        case 8: if (oe) return 0; ldg(RAX, rb); alu_rm(5, RAX, R12, O_GPR(ra)); stg(rt, RAX); ca_from_cc(CC_AE); if (rc) rc0_eax(); return 1;
        case 10: if (oe) return 0; ldg(RAX, ra); alu_rm(0, RAX, R12, O_GPR(rb)); stg(rt, RAX); ca_from_cc(CC_B); if (rc) rc0_eax(); return 1;
        case 138: if (oe) return 0; ldg(RAX, ra); ca_to_cf(); alu_rm(2, RAX, R12, O_GPR(rb)); stg(rt, RAX); ca_from_cc(CC_B); if (rc) rc0_eax(); return 1;
        case 136: if (oe) return 0; ldg(RAX, ra); not_r(RAX); ca_to_cf(); alu_rm(2, RAX, R12, O_GPR(rb)); stg(rt, RAX); ca_from_cc(CC_B); if (rc) rc0_eax(); return 1;
        case 104: if (oe) return 0; ldg(RAX, ra); neg_r(RAX); stg(rt, RAX); if (rc) rc0_eax(); return 1;
        case 202: if (oe) return 0; ldg(RAX, ra); ca_to_cf(); alu_ri(2, RAX, 0); stg(rt, RAX); ca_from_cc(CC_B); if (rc) rc0_eax(); return 1;
        case 200: if (oe) return 0; ldg(RAX, ra); not_r(RAX); ca_to_cf(); alu_ri(2, RAX, 0); stg(rt, RAX); ca_from_cc(CC_B); if (rc) rc0_eax(); return 1;
        case 234: if (oe) return 0; ldg(RAX, ra); ca_to_cf(); alu_ri(2, RAX, -1); stg(rt, RAX); ca_from_cc(CC_B); if (rc) rc0_eax(); return 1;
        case 232: if (oe) return 0; ldg(RAX, ra); not_r(RAX); ca_to_cf(); alu_ri(2, RAX, -1); stg(rt, RAX); ca_from_cc(CC_B); if (rc) rc0_eax(); return 1;
        case 235: if (oe) return 0; ldg(RAX, ra); x_rm(0, 0x0FAF, RAX, R12, O_GPR(rb)); stg(rt, RAX); if (rc) rc0_eax(); return 1;
        case 75: case 11:
            ldg(RAX, ra); ldg(RCX, rb); x_rr(0, 0xF7, xo == 75 ? 5 : 4, RCX); mov_rr(RAX, RDX); stg(rt, RAX); if (rc) rc0_eax(); return 1;
        case 28: ldg(RAX, rt); alu_rm(4, RAX, R12, O_GPR(rb)); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 60: ldg(RAX, rb); not_r(RAX); alu_rm(4, RAX, R12, O_GPR(rt)); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 124: ldg(RAX, rt); alu_rm(1, RAX, R12, O_GPR(rb)); not_r(RAX); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 284: ldg(RAX, rt); alu_rm(6, RAX, R12, O_GPR(rb)); not_r(RAX); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 316: ldg(RAX, rt); alu_rm(6, RAX, R12, O_GPR(rb)); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 412: ldg(RAX, rb); not_r(RAX); alu_rm(1, RAX, R12, O_GPR(rt)); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 444: ldg(RAX, rt); alu_rm(1, RAX, R12, O_GPR(rb)); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 476: ldg(RAX, rt); alu_rm(4, RAX, R12, O_GPR(rb)); not_r(RAX); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 24: case 536:
            ldg(RCX, rb); ldg(RAX, rt); shift_cl(xo == 24 ? 4 : 5, RAX);
            mov_ri(RDX, 0); x_rr(0, 0xF7, 0, RCX); e4(0x20); cmov(CC_NE, RAX, RDX);
            stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 824:                                               /* srawi */
            ldg(RAX, rt); mov_rr(RDX, RAX); mov_rr(RCX, RAX);
            shift_ri(7, RAX, (int)rb);
            if (rb) {
                alu_ri(4, RCX, (s32)((1u << rb) - 1)); neg_r(RCX); x_rr(0, 0x19, RCX, RCX);   /* sbb ecx,ecx */
                shift_ri(5, RDX, 31); alu_rr(4, RCX, RDX);
            } else mov_ri(RCX, 0);
            stg(ra, RAX);
            alu_ri(4, RCX, 1); ca_store();
            if (rc) rc0_eax();
            return 1;
        case 26:
            ldg(RCX, rt); x_rr(0, 0x0FBD, RAX, RCX); mov_ri(RDX, 63); cmov(CC_E, RAX, RDX); alu_ri(6, RAX, 31);
            stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 922: x_rm(0, 0x0FBF, RAX, R12, O_GPR(rt)); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 954: x_rm(0, 0x0FBE, RAX, R12, O_GPR(rt)); stg(ra, RAX); if (rc) rc0_eax(); return 1;
        case 19: mov_rm(RAX, R12, O_CR); stg(rt, RAX); return 1;
        case 144: {
            u32 fxm = (insn >> 12) & 0xFF, m = 0;
            for (u32 i = 0; i < 8; i++) if (fxm & (0x80u >> i)) m |= 0xFu << (28 - 4 * i);
            ldg(RAX, rt);
            if (m == 0xFFFFFFFFu) mov_mr(R12, O_CR, RAX);
            else if (m) { alu_ri(4, RAX, (s32)m); mov_rm(RCX, R12, O_CR); alu_ri(4, RCX, (s32)~m); alu_rr(1, RAX, RCX); mov_mr(R12, O_CR, RAX); }
            return 1;
        }
        case 339: {
            u32 n = ((insn >> 16) & 0x1F) | ((insn >> 6) & 0x3E0);
            if (n == SPR_XER) mov_rm(RAX, R12, O_XER);
            else if (n == SPR_LR) mov_rm(RAX, R12, O_LR);
            else if (n == SPR_CTR) mov_rm(RAX, R12, O_CTR);
            else return 0;
            stg(rt, RAX);
            return 1;
        }
        case 467: {
            u32 n = ((insn >> 16) & 0x1F) | ((insn >> 6) & 0x3E0);
            if (n != SPR_XER && n != SPR_LR && n != SPR_CTR) return 0;
            ldg(RAX, rt);
            if (n == SPR_XER) { alu_ri(4, RAX, (s32)0xE000007Fu); mov_mr(R12, O_XER, RAX); }
            else mov_mr(R12, n == SPR_LR ? O_LR : O_CTR, RAX);
            return 1;
        }
        case 566: case 598: case 854: case 54: case 86: case 246: case 278: return 1;
        case 23: emit_mem(insn, pc, pb, pa_, 0, 4, 0, 0, 0, 1); return 1;
        case 55: emit_mem(insn, pc, pb, pa_, 0, 4, 0, 0, 1, 1); return 1;
        case 87: emit_mem(insn, pc, pb, pa_, 0, 1, 0, 0, 0, 1); return 1;
        case 119: emit_mem(insn, pc, pb, pa_, 0, 1, 0, 0, 1, 1); return 1;
        case 279: emit_mem(insn, pc, pb, pa_, 0, 2, 0, 0, 0, 1); return 1;
        case 311: emit_mem(insn, pc, pb, pa_, 0, 2, 0, 0, 1, 1); return 1;
        case 343: emit_mem(insn, pc, pb, pa_, 0, 2, 1, 0, 0, 1); return 1;
        case 375: emit_mem(insn, pc, pb, pa_, 0, 2, 1, 0, 1, 1); return 1;
        case 151: emit_mem(insn, pc, pb, pa_, 1, 4, 0, 0, 0, 1); return 1;
        case 183: emit_mem(insn, pc, pb, pa_, 1, 4, 0, 0, 1, 1); return 1;
        case 215: emit_mem(insn, pc, pb, pa_, 1, 1, 0, 0, 0, 1); return 1;
        case 247: emit_mem(insn, pc, pb, pa_, 1, 1, 0, 0, 1, 1); return 1;
        case 407: emit_mem(insn, pc, pb, pa_, 1, 2, 0, 0, 0, 1); return 1;
        case 439: emit_mem(insn, pc, pb, pa_, 1, 2, 0, 0, 1, 1); return 1;
        case 534: emit_mem(insn, pc, pb, pa_, 0, 4, 0, 1, 0, 1); return 1;
        case 790: emit_mem(insn, pc, pb, pa_, 0, 2, 0, 1, 0, 1); return 1;
        case 662: emit_mem(insn, pc, pb, pa_, 1, 4, 0, 1, 0, 1); return 1;
        case 918: emit_mem(insn, pc, pb, pa_, 1, 2, 0, 1, 0, 1); return 1;
        default: return 0;
        }
    }
    default: return 0;
    }
}

/* ── the code buffer, the trampoline, the cache ── */

static void jit_icache(void *p, size_t n) {
#ifdef _WIN32
    extern int __stdcall FlushInstructionCache(void *, void *, size_t);
    extern void *__stdcall GetCurrentProcess(void);
    FlushInstructionCache(GetCurrentProcess(), p, n);
#else
    (void)p; (void)n;                                  /* x86 keeps its instruction cache coherent */
#endif
}

static int jit_alloc(void) {
#ifdef _WIN32
    void *p = VirtualAlloc(NULL, JIT_CODE_SIZE, 0x3000 /* MEM_RESERVE|MEM_COMMIT */, 0x40 /* PAGE_EXECUTE_READWRITE */);
    if (!p) return 0;
    jit_wr = jit_rx = p;
    return 1;
#else
    void *p = mmap(NULL, JIT_CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p != MAP_FAILED) { jit_wr = jit_rx = p; return 1; }
    /* a kernel that refuses writable+executable memory: map one file twice */
    int fd = (int)syscall(SYS_memfd_create, "gekko-jit", 1u /* MFD_CLOEXEC */);
    if (fd < 0) return 0;
    if (ftruncate(fd, (off_t)JIT_CODE_SIZE) < 0) { close(fd); return 0; }
    void *w = mmap(NULL, JIT_CODE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    void *x = mmap(NULL, JIT_CODE_SIZE, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
    close(fd);
    if (w == MAP_FAILED || x == MAP_FAILED) return 0;
    jit_wr = w; jit_rx = x;
    return 1;
#endif
}

static void jit_make_enter(gc *g) {
    (void)g;
    u8 *start = jc = jit_wr + jit_used;
    e1(0x55);                                          /* push rbp */
    e1(0x53);                                          /* push rbx */
    e1(0x41); e1(0x54); e1(0x41); e1(0x55); e1(0x41); e1(0x56); e1(0x41); e1(0x57);   /* push r12..r15 */
    mov_rr64(RBX, A1);
    x_rm(1, 0x8D, R12, RBX, (s32)offsetof(gc, cpu));
    x_rm(1, 0x8D, R13, RBX, (s32)offsetof(gc, mem1));
    x_rm(1, 0x8D, R14, RBX, (s32)offsetof(gc, jit_code));
    mov_ri64(R15, (u64)(uintptr_t)&idl);
    mov_ri64(RBP, (u64)(uintptr_t)jit_dc);
    e1(0xFF); modrm_rr(2, A2);                         /* call A2: six pushes, so the blocks are entered with rsp = 8 mod 16, like any function */
    e1(0x41); e1(0x5F); e1(0x41); e1(0x5E); e1(0x41); e1(0x5D); e1(0x41); e1(0x5C);   /* pop r15..r12 */
    e1(0x5B);                                          /* pop rbx */
    e1(0x5D);                                          /* pop rbp */
    e1(0xC3);
    jit_enter = (int (*)(gc *, const void *))(void *)(jit_rx + (start - jit_wr));
    jit_used = (size_t)(jc - jit_wr);
    jit_used = (jit_used + 15) & ~(size_t)15;
}

static void jit_flush_all(gc *g) {
    if (jit_state != 1) return;
    memset(jit_tab, 0, sizeof jit_tab);
    memset(jit_head, 0, sizeof jit_head);
    memset(jit_nojit, 0, sizeof jit_nojit);
    memset(jit_pgcnt, 0, sizeof jit_pgcnt);
    memset(g->jit_code, 0, sizeof g->jit_code);
    memset(jit_dc, 0xFF, sizeof jit_dc);
    jit_npool = 0;
    jit_nsite = 0;
    jit_used = 0;
    jit_make_enter(g);
    jit_owner = g;
    jit_st_flush++;
}

static void jit_stats_print(void) {
    u64 tot = jit_st_native + jit_st_fb + jit_st_int;
    fprintf(stderr, "jit: blocks compiled %ld, native insns %llu, fallback insns in blocks %llu, interpreted %llu (%.1f%% native), invalidations %llu, flushes %llu, dispatches %llu\n",
            jit_ncomp, (unsigned long long)jit_st_native, (unsigned long long)jit_st_fb, (unsigned long long)jit_st_int,
            tot ? 100.0 * (double)jit_st_native / (double)tot : 0.0, (unsigned long long)jit_st_inval, (unsigned long long)jit_st_flush, (unsigned long long)jit_st_disp);
}

static void jit_init(gc *g) {
    const char *e = getenv("GC_JIT");
    jit_state = -1;
    if (e && e[0] == '0') return;
    if (!jit_alloc()) return;
    jit_pool = calloc(JBLK_MAX, sizeof(jblk));
    jit_sites = calloc(JSITE_MAX, sizeof(jsite));
    if (!jit_pool || !jit_sites) return;
    const char *l = getenv("GC_JIT_LIMIT");
    if (l) jit_limit = atol(l);
    if (getenv("GC_JIT_NOCHAIN")) jit_chain = 0;
    if (getenv("GC_JIT_STATS")) { jit_stats = 1; atexit(jit_stats_print); }
    jit_fma = __builtin_cpu_supports("fma");
    jit_state = 1;
    jit_flush_all(g);
}

void gekko_jit_flush(gc *g) { if (jit_state == 1) jit_flush_all(g); else memset(g->jit_code, 0, sizeof g->jit_code); }

static void jit_unlink_page(gc *g, u32 pg) {
    jblk *b = jit_head[pg];
    jit_head[pg] = NULL;
    for (; b; b = b->pnext) {
        u32 di = (b->pa >> 2) & ((1u << JIT_DC_BITS) - 1);
        if (jit_dc[di].code == b->code) jit_dc[di].pa = ~0u;
        jblk **pp = &jit_tab[jit_hash(b->pa, b->epc)];
        while (*pp && *pp != b) pp = &(*pp)->hnext;
        if (*pp) *pp = b->hnext;
    }
    g->jit_code[pg] = 0;
}

/* a store (or DMA) hit a page that holds blocks: drop them all. The block that is running keeps its code (nothing
 * is overwritten until the next flush) but must stop: jit_abort tells it so after the instruction that did it. */
void gekko_jit_dirty_page(gc *g, u32 pg) {
    if (jit_state != 1 || pg >= (MEM1_SIZE >> 12)) { g->jit_code[pg < (MEM1_SIZE >> 12) ? pg : 0] = 0; return; }
    jit_unlink_page(g, pg);
    jit_abort = 1;
    jit_st_inval++;
    if (++jit_pgcnt[pg] > jit_pgmax) jit_nojit[pg] = 1;
}
static void jit_page_write(gc *g, u32 pa) { gekko_jit_dirty_page(g, pa >> 12); }

static int __attribute__((noinline)) jit_interp_fn(gc *g, u32 insn, u32 pc, u32 need_pg) {
    gekko *c = &g->cpu;
    u32 need = need_pg & 0xFFF;
    jit_abort = 0;
    exec_one(g, insn, pc, pc >> 12, g->mem1 + (need_pg & ~0xFFFu));
    jit_st_fb++;
    return !jit_abort && c->pc == pc + 4 && !g->halt[0] && !stale_n && g->cycles + need < c->run_limit;
}

static jblk *jit_compile(gc *g, u32 pa, u32 epc) {
    if (jit_limit >= 0 && jit_ncomp >= jit_limit) return NULL;
    if (jit_npool >= JBLK_MAX || jit_nsite + 8 > JSITE_MAX || jit_used + (192u << 10) > JIT_CODE_SIZE) jit_flush_all(g);
    u32 pg = pa >> 12, off = pa & 0xFFF;
    const u8 *page = g->mem1 + (pa & ~0xFFFu);
    u32 insns[JIT_MAXLEN], n = 0, S[JIT_MAXLEN + 1];
    while (n < JIT_MAXLEN && off + 4 * n < 0x1000) {
        if (g->nhook && hook_at(g, epc + 4 * n)) { if (!n) return NULL; break; }
        u32 insn = be32(page + off + 4 * n);
        insns[n++] = insn;
        if (jit_is_branch(insn)) break;
    }
    S[0] = 0;
    for (u32 i = 0; i < n; i++) S[i + 1] = S[i] + (u32)jit_cost(insns[i]);
    jblk *b = &jit_pool[jit_npool++];
    jc = jit_wr + jit_used;
    u8 *start = jc;
    jx.nst = 0;
    jx.page_off = pa & ~0xFFFu;
    jx.slast = S[n - 1];
    jx.epc = epc;
    jx.nlk = 0;
    jx.g = g; jx.fpok = 0; jx.gqrok = 0;
    {                                                  /* the guard: all but the last instruction must start before run_limit */
        x_rm(1, 0x8B, RAX, RBX, O_CYC);
        if (jx.slast) alu_ri64(0, RAX, (s32)jx.slast);
        x_rm(1, 0x3B, RAX, R12, O_RUNLIM);
        u8 *j = jcc(CC_B);
        mov_ri(RAX, 1);
        e1(0xC3);
        patch_here(j);
    }
    u8 *statp = NULL;
    if (jit_stats) {                                   /* instructions run natively, counted per block entry (patched once the fallbacks are known) */
        mov_ri64(RAX, (u64)(uintptr_t)&jit_st_native);
        x_rm(1, 0x81, 0, RAX, 0); statp = jc; e4(0);
    }
    int nfb = 0;
    u32 pend = 0;
    int ended = 0;
    for (u32 i = 0; i < n; i++) {
        u32 insn = insns[i], pc = epc + 4 * i, cost = (u32)jit_cost(insn);
        jx.sa = S[i + 1];
        int r = emit_native(insn, pc, pend, pend + cost);
        if (r == 2) { ended = 1; break; }
        if (r == 1) { pend += cost; continue; }
        int ends = jit_is_branch(insn);
        emit_fallback(insn, pc, pend, ends);
        nfb++;
        pend = 0;
        if (insn >> 26 == 31) { jx.fpok = 0; jx.gqrok = 0; }   /* mtmsr, mtspr */
        if (ends) { ended = 1; break; }
    }
    if (!ended) emit_exit_pc(pend, epc + 4 * n);
    emit_stubs();
    for (int k = 0; k < jx.nlk; k++) {                 /* each chained exit starts out as a return to the dispatcher naming it */
        u32 id = jit_nsite++;
        jit_sites[id].disp = jx.lk[k].disp; jit_sites[id].tgt = jx.lk[k].tgt;
        jit_sites[id].pa = (pa & ~0xFFFu) | (jx.lk[k].tgt & 0xFFF);
        patch_here(jx.lk[k].disp);
        e1(0xB8); e4(id + 2);                          /* mov eax, id+2 */
        e1(0xC3);
    }
    if (statp) { u32 v = n - (u32)nfb; memcpy(statp, &v, 4); }
    jit_used = (size_t)(jc - jit_wr);
    jit_used = (jit_used + 15) & ~(size_t)15;
    jit_icache(start, (size_t)(jc - start));
    b->pa = pa; b->epc = epc; b->n = n;
    b->code = jit_rx + (start - jit_wr);
    u32 h = jit_hash(pa, epc);
    b->hnext = jit_tab[h]; jit_tab[h] = b;
    b->pnext = jit_head[pg]; jit_head[pg] = b;
    g->jit_code[pg] = 1;
    jit_ncomp++;
    return b;
}

/* Runs one block at the cpu's pc if there is one (compiling it first). Returns 0 if the caller must interpret one instruction. */
static int jit_enabled(gc *g) {
    if (jit_state == 0) jit_init(g);
    if (jit_state != 1) return 0;
    if (jit_owner != g) jit_flush_all(g);
    return 1;
}
static inline jblk *jit_find(u32 pa, u32 epc) {
    jblk *b = jit_tab[jit_hash(pa, epc)];
    while (b && (b->pa != pa || b->epc != epc)) b = b->hnext;
    return b;
}
static __attribute__((noinline)) int jit_step(gc *g) {
    gekko *c = &g->cpu;
    u32 pc = c->pc, k = (pc >> 12) & 255;
    if (c->tlb_tag[ACC_FETCH][k] != pc >> 12 || (pc & 3)) return 0;
    u32 pa = c->tlb_pa[ACC_FETCH][k] | (pc & 0xFFF);
    if (pa >= MEM1_SIZE || jit_nojit[pa >> 12]) return 0;
    jblk *b = jit_find(pa, pc);
    if (!b) { b = jit_compile(g, pa, pc); if (!b) return 0; }
    jit_dc_put(b);
    jit_pg = g->mem1 + (pa & ~0xFFFu);
    jit_st_disp += (u64)jit_stats;
    u64 c0 = g->cycles;
    int r = jit_enter(g, b->code);
    if (r == 1) return g->cycles != c0;           /* a guard stopped it: if nothing ran, the interpreter takes this instruction */
    /* a chained exit that has not been linked yet: find or build its target, patch the jump, go on */
    u64 fl = jit_st_flush;
    while (r >= 2) {
        jsite *st = &jit_sites[r - 2];
        u32 pg = st->pa >> 12;
        if (!g->jit_code[pg] || jit_nojit[pg]) return 1;
        jblk *t = jit_find(st->pa, st->tgt);
        if (!t) { t = jit_compile(g, st->pa, st->tgt); if (!t || jit_st_flush != fl) return 1; st = &jit_sites[r - 2]; }
        s32 rel = (s32)(t->code - (jit_rx + (st->disp - jit_wr) + 4));
        memcpy(st->disp, &rel, 4);
        jit_dc_put(t);
        r = jit_enter(g, t->code);
    }
    return 1;
}

#else  /* no JIT on this host: the interpreter runs everything */
#define GEKKO_JIT 0
static inline int jit_step(gc *g) { (void)g; return 0; }
static inline int jit_enabled(gc *g) { (void)g; return 0; }
static inline void jit_count_int(void) {}
static inline void jit_page_write(gc *g, u32 pa) { (void)g; (void)pa; }
void gekko_jit_flush(gc *g) { (void)g; }
void gekko_jit_dirty_page(gc *g, u32 pg) { (void)g; (void)pg; }
#endif
