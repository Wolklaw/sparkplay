/* What the translated code (tools/n64rec output) and rec.c use of the CPU. The translation
 * keeps the VR4300's ALU, branches and delay slots as C; everything with a side effect
 * beyond the registers (memory, COP0, COP1, the TLB, multiply and divide, every exception)
 * goes back through vr4300_rec_step, which is the interpreter's own code for one
 * instruction, so there is one definition of what they do. */
#ifndef N64_VR4300_REC_H
#define N64_VR4300_REC_H

#include "n64.h"

#define REC_VERSION 4
#define REC_MAGIC 0x4E36345Au            /* "N64Z" */

/* in n->rec.pgs[page]: low bits are the page's state (rec.c), this one marks a page that
 * holds a hook (the interpreter's fetch loop then doesn't keep it on its fast path) */
#define PG_HOOK 0x80

/* What the translation calls (the one function pointer it needs, so a static link works too) */
typedef struct rec_api {
    u32 version;
    /* Runs one non-branch instruction at `cur` (bd: it is in a delay slot) with the half-cycle
     * count *hc, exactly as the interpreter would. Returns bit 0 if it raised an exception or
     * returned from one (cpu.pc is set and the block must stop), bit 1 if a block boundary
     * follows it (MTC0: the block ends at the next instruction), else 0. */
    int (*step)(n64 *n, u32 insn, u64 cur, int bd, s64 *hc);
    /* a store from translated code into RDRAM (rec_dirty_range) */
    void (*dirty)(n64 *n, u32 pa, u32 len);
    /* Runs the interpreter from cpu.pc to the next block boundary, as vr4300_rec_block: for a
     * block that stops in front of a branch it can't translate, so the boundaries stay the
     * interpreter's. */
    void (*block)(n64 *n);
} rec_api;

typedef void (*rec_fn)(n64 *n);

/* One translated block: the guest code at `vaddr` (kseg0), `len` bytes up to the end of its
 * delay slot, `ninsn` instructions, and the FNV-1a 64 hash of those bytes */
typedef struct rec_block {
    u32 vaddr;
    u16 len, ninsn;
    rec_fn fn;
    u64 hash;
} rec_block;

/* The translated code in one 4 KB page of RDRAM: bytes [lo, hi) of the page and their hash.
 * A page is trusted until something writes into [lo, hi), then compared again. */
typedef struct rec_page {
    u32 vaddr;                          /* of the page */
    u16 lo, hi;
    u64 hash;
} rec_page;

/* ── overlays ──
 * The game loads actors, game states and more as overlay files and patches them for where they
 * landed. The translation of one is made at its link address, and every address it uses is
 * the link address plus d, where d is how far the loader moved it (n->rec.ovl_d). */
typedef struct rec_reloc {
    u32 off;                            /* byte offset in the text */
    u32 kind;                           /* 0 jal target, 1 lui (hi16), 2 low 16 bits */
    u32 a0;                             /* hi and lo: the address the lui/lo pair makes at link time */
} rec_reloc;

typedef struct rec_ovl {
    u32 vram, size;                     /* link address, text bytes */
    const u32 *text;                    /* the linked text as words */
    u32 nreloc;
    const rec_reloc *relocs;            /* sorted by off */
    u32 first, nblocks;                 /* its blocks in rec_info.oblocks, sorted by link address */
} rec_ovl;

/* A word of the game's own data (in the code segment) that holds where overlay `ovl` is loaded */
typedef struct rec_slot {
    u32 addr;
    u32 ovl;
} rec_slot;

typedef struct rec_info {
    u32 magic, version;
    u32 crc1, crc2;                     /* the ROM header's, which this was made from */
    u32 nblocks, npages;
    const rec_block *blocks;            /* sorted by vaddr */
    const rec_page *pages;              /* sorted by vaddr */
    u32 novl, nslots;
    u32 ovl_min;                        /* overlays load above this (the end of the code segment) */
    const rec_ovl *ovls;
    const rec_slot *slots;
    const rec_block *oblocks;           /* the overlays' blocks, at link addresses, vram-hash 0 */
} rec_info;

/* The one symbol a translation exports. */
int rec_module_init(const rec_api *api, const rec_info **info);

static inline u64 rec_fnv(const u8 *p, u32 n) {
    u64 h = 0xCBF29CE484222325ull;
    for (u32 i = 0; i < n; i++) { h ^= p[i]; h *= 0x100000001B3ull; }
    return h;
}

/* ── in vr4300.c ── */
int vr4300_rec_step(n64 *n, u32 insn, u64 cur, int bd, s64 *hc);
/* Runs the interpreter from cpu.pc to the end of the block (a branch and its delay slot,
 * an untaken likely branch, an exception, ERET, MTC0, the start of a 4 KB page).
 * Returns the instruction count. */
u64 vr4300_rec_block(n64 *n);
/* Count/Compare and interrupts, which the block modes take only between blocks */
void vr4300_rec_boundary(n64 *n);
void vr4300_rec_begin(n64 *n);          /* FPU rounding mode in; the host's FP flags clear */
void vr4300_rec_end(n64 *n);

/* ── for the generated code ── */
extern const rec_api *rec_api_p;
#define RSE32(x) ((u64)(s64)(s32)(u32)(x))
#define RB_UNLIKELY(x) __builtin_expect(!!(x), 0)
/* an overlay's block: its addresses are link addresses, d moves them to where it was loaded */
#define RBO_BEGIN() RB_BEGIN(); u64 d = n->rec.ovl_d; u32 d32 = (u32)d; (void)d; (void)d32
#define OA(x) ((u64)(x) + d)
#define RB_BEGIN() vr4300 *c = &n->cpu; u64 *R = c->gpr; s64 hc = (s64)n->rec.hrem; (void)c; (void)R
/* bring n->cycles up to date and keep the odd half-cycle for the next block */
#define RB_SYNC() do { s64 d_ = hc >> 1; n->cycles += (u64)d_; n->rec.hrem = (u32)(hc - d_ * 2); } while (0)
#define RB_XIT() do { RB_SYNC(); return; } while (0)
#define RB_FIN(p) do { u64 p_ = (p); RB_SYNC(); c->pc = p_; c->next_pc = p_ + 4; c->in_delay = 0; return; } while (0)
/* the rest of the block, from `p` on, in the interpreter (a branch the translation can't take) */
#define RB_INTERP(k, p) do { u64 p_ = (p); hc += (k); RB_SYNC(); c->pc = p_; c->next_pc = p_ + 4; c->in_delay = 0; \
    rec_api_p->block(n); return; } while (0)
/* an instruction the translation leaves to the interpreter. `k` is the cost of the plain
 * instructions before it, since the last one of these. */
#define RB_STEP(k, insn, cur) do { hc += (k); if (rec_api_p->step(n, (insn), (cur), 0, &hc) & 1) RB_XIT(); } while (0)
/* ... and one that ends the block (MTC0) */
#define RB_STEPB(k, insn, cur) do { int r_; hc += (k); r_ = rec_api_p->step(n, (insn), (cur), 0, &hc); \
    if (r_ & 1) RB_XIT(); RB_FIN((cur) + 4); } while (0)
/* in a delay slot */
#define RB_STEPD(k, insn, cur) do { hc += (k); if (rec_api_p->step(n, (insn), (cur), 1, &hc) & 1) RB_XIT(); } while (0)

/* Loads and stores that stay in RDRAM through kseg0/kseg1 (the block runs in kernel mode) are
 * done in place, for 3 half-cycles like any instruction; anything else (an unaligned address,
 * the TLB, another device, an exception) goes through RB_STEP, so it behaves as it does there. */
#define RB_RAMVA(va, al, pa) ((((va) >> 29) | 1) == 0x7FFFFFFFDull && !((u32)(va) & (al)) && \
    ((pa) = (u32)(va) & 0x1FFFFFFFu) < RDRAM_SIZE)
#define RB_LD(k, rt, rs, off, al, insn, cur, RDX) do { u64 va_ = R[rs] + (u64)(s64)(off); u32 pa_; \
    if (RB_UNLIKELY(!RB_RAMVA(va_, al, pa_))) RB_STEP(k, insn, cur); \
    else { const u8 *p_ = n->rdram + pa_; hc += (k) + 3; if (rt) R[rt] = (RDX); } } while (0)
#define RB_ST(k, rt, rs, off, al, bytes, insn, cur, WRX) do { u64 va_ = R[rs] + (u64)(s64)(off); u32 pa_; \
    if (RB_UNLIKELY(!RB_RAMVA(va_, al, pa_))) RB_STEP(k, insn, cur); \
    else { u8 *p_ = n->rdram + pa_; hc += (k) + 3; WRX; if (RB_UNLIKELY(n->rec.track)) rec_api_p->dirty(n, pa_, bytes); } } while (0)
#define RB_LB(k, rt, rs, off, insn, cur)  RB_LD(k, rt, rs, off, 0, insn, cur, (u64)(s64)(s8)p_[0])
#define RB_LBU(k, rt, rs, off, insn, cur) RB_LD(k, rt, rs, off, 0, insn, cur, (u64)p_[0])
#define RB_LH(k, rt, rs, off, insn, cur)  RB_LD(k, rt, rs, off, 1, insn, cur, (u64)(s64)(s16)be16(p_))
#define RB_LHU(k, rt, rs, off, insn, cur) RB_LD(k, rt, rs, off, 1, insn, cur, (u64)be16(p_))
#define RB_LW(k, rt, rs, off, insn, cur)  RB_LD(k, rt, rs, off, 3, insn, cur, RSE32(be32(p_)))
#define RB_LWU(k, rt, rs, off, insn, cur) RB_LD(k, rt, rs, off, 3, insn, cur, (u64)be32(p_))
#define RB_LD64(k, rt, rs, off, insn, cur) RB_LD(k, rt, rs, off, 7, insn, cur, be64(p_))
#define RB_SB(k, rt, rs, off, insn, cur)  RB_ST(k, rt, rs, off, 0, 1, insn, cur, p_[0] = (u8)R[rt])
#define RB_SH(k, rt, rs, off, insn, cur)  RB_ST(k, rt, rs, off, 1, 2, insn, cur, wbe16(p_, (u16)R[rt]))
#define RB_SW(k, rt, rs, off, insn, cur)  RB_ST(k, rt, rs, off, 3, 4, insn, cur, wbe32(p_, (u32)R[rt]))
#define RB_SD(k, rt, rs, off, insn, cur)  RB_ST(k, rt, rs, off, 7, 8, insn, cur, wbe64(p_, R[rt]))

#endif
