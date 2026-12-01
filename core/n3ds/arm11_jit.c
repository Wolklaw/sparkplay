/* ARM11 JIT: guest code to x86-64 host code (see arm11.h).
 *
 * A block is straight-line guest code from one address: it ends after the first
 * instruction that can branch, at the end of its 4 KB page, or after MAX_INSNS. Common
 * instructions (data processing, loads and stores, block transfers, multiplies, branches)
 * become host instructions that work on the registers in struct arm11; everything else
 * calls the interpreter's own handler, so both always agree. A load or store whose page is
 * missing, or which crosses a page, runs the interpreter's handler for the whole
 * instruction instead, out of line.
 *
 * The rules the interpreter keeps, kept here too:
 *  - c->ticks counts every instruction, condition failed or not, and is exact whenever a
 *    hook can see it. Compiled code adds it up lazily and settles it before every call.
 *  - c->pc is the next instruction and r[15] the current one + 8 (+ 4 in Thumb) while an
 *    interpreter handler runs. Compiled code writes both only where a handler can look.
 *  - After any handler call, stop or a branch leaves the block.
 *
 * Blocks are looked up by address and by the host page they were compiled from, so
 * remapped memory gets new code by itself. Code rewritten in place must be reported with
 * arm11_jit_flush (ldr:ro does), or found by the verify mode (SPARK_N3DS_JIT=verify, or
 * arm11_set_jit(c, 2)), which compares the guest bytes on every entry.
 *
 * Written from Intel's and AMD's public instruction set manuals and ARM's architecture
 * manual; no code from other emulators. */
#define _GNU_SOURCE
#define ARM11_INTERNAL
#include "arm11.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__x86_64__) || defined(_M_X64)

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#define CODE_SIZE (64u << 20)
#define BLOCK_ROOM (64u << 10)   /* the most one block can take */
#define TABLE_BITS 18
#define MAX_BLOCKS (1u << 17)    /* half the table, so probes stay short */
#define MAX_INSNS 64
#define MAX_SLOW (MAX_INSNS + 4)
#define FAST_BITS 12             /* the table compiled code looks branch targets up in */
/* An empty fast entry. Compiled code only looks up keys it masked (ARM: pc & ~3, Thumb:
 * pc | 1), so it never asks for a key ending in binary 10. */
#define FAST_NONE 0xFFFFFFFEu

typedef struct {
    u32 key, pad;
    const u8 *link;
} fast_entry;

struct arm11_jit {
    u8 *rw, *rx;          /* the same memory, written through rw and run through rx */
    size_t size, used;
    jit_block *blocks;
    u32 nblocks;
    u32 *table;           /* block index + 1, 0 = empty */
    int verify;
    u8 *copies;           /* verify mode: each block's guest bytes */
    u32 *gen;             /* per page: bumped when its code is rewritten */
    fast_entry *fast;     /* key -> link entry, for branches to an address in a register */
    u64 seen_flushes;     /* stat_flushes when jit_find last returned: a link is only
                           * patched in if no flush came in between */
    u64 stat_blocks, stat_native, stat_called, stat_flushes, stat_stale, stat_written;
    u64 stat_linked;
};

/* A page whose code was rewritten this often is interpreted from then on, rather than
 * compiled again after every write (code_pages counts in steps of 2) */
#define REWRITES_MAX 16

/* ───────────────────────── executable memory ───────────────────────── */

#ifdef _WIN32
static int exec_alloc(arm11_jit *j) {
    void *p = VirtualAlloc(NULL, CODE_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!p) return -1;
    j->rw = j->rx = p;
    j->size = CODE_SIZE;
    return 0;
}

static void exec_free(arm11_jit *j) {
    if (j->rw) VirtualFree(j->rw, 0, MEM_RELEASE);
}

static void exec_sync(arm11_jit *j, void *p, size_t n) {
    (void)j;
    FlushInstructionCache(GetCurrentProcess(), p, n);
}
#else
static int exec_alloc(arm11_jit *j) {
    void *p = mmap(NULL, CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p != MAP_FAILED) {
        j->rw = j->rx = p;
        j->size = CODE_SIZE;
        return 0;
    }
#ifdef __linux__
    /* No writable and executable memory (a hardened policy): one file mapped twice */
    int fd = memfd_create("spark-n3ds-jit", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, CODE_SIZE)) {
        close(fd);
        return -1;
    }
    void *rw = mmap(NULL, CODE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    void *rx = mmap(NULL, CODE_SIZE, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
    close(fd);
    if (rw == MAP_FAILED || rx == MAP_FAILED) {
        if (rw != MAP_FAILED) munmap(rw, CODE_SIZE);
        if (rx != MAP_FAILED) munmap(rx, CODE_SIZE);
        return -1;
    }
    j->rw = rw;
    j->rx = rx;
    j->size = CODE_SIZE;
    return 0;
#else
    return -1;
#endif
}

static void exec_free(arm11_jit *j) {
    if (j->rw) munmap(j->rw, j->size);
    if (j->rx && j->rx != j->rw) munmap(j->rx, j->size);
}

static void exec_sync(arm11_jit *j, void *p, size_t n) {
    (void)j; (void)p; (void)n;   /* x86 keeps instruction fetch coherent with stores */
}
#endif

/* ───────────────────────── x86-64 encoding ───────────────────────── */

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
enum { CC_O, CC_NO, CC_C, CC_NC, CC_Z, CC_NZ, CC_BE, CC_A, CC_S, CC_NS, CC_P, CC_NP,
       CC_L, CC_GE, CC_LE, CC_G };
enum { ALU_ADD, ALU_OR, ALU_ADC, ALU_SBB, ALU_AND, ALU_SUB, ALU_XOR, ALU_CMP };
enum { SH_ROL, SH_ROR, SH_RCL, SH_RCR, SH_SHL, SH_SHR, SH_SAL, SH_SAR };

#ifdef _WIN32
#define ARG0 RCX
#define ARG1 RDX
#else
#define ARG0 RDI
#define ARG1 RSI
#endif

typedef struct {
    u8 *p, *start, *end;
    int bad;
} X;

static inline void b1(X *x, u32 v) {
    if (x->p < x->end) *x->p++ = (u8)v;
    else x->bad = 1;
}

static void b4(X *x, u32 v) {
    b1(x, v); b1(x, v >> 8); b1(x, v >> 16); b1(x, v >> 24);
}

static void opcode(X *x, u32 opc, int n) {
    for (int i = n - 1; i >= 0; i--) b1(x, opc >> (8 * i));
}

/* reg, [base + index*2^sc + disp]; index < 0 for none */
static void em_mem(X *x, int w, int p66, u32 opc, int n, int reg, int base, int index, int sc,
                   s32 disp) {
    if (p66) b1(x, 0x66);
    u32 rex = 0x40 | (w ? 8 : 0) | ((reg & 8) ? 4 : 0) | (index >= 0 && (index & 8) ? 2 : 0) |
              ((base & 8) ? 1 : 0);
    if (rex != 0x40) b1(x, rex);
    opcode(x, opc, n);
    int mod = (disp == 0 && (base & 7) != 5) ? 0 : (disp >= -128 && disp <= 127) ? 1 : 2;
    if (index >= 0 || (base & 7) == 4) {
        b1(x, (u32)(mod << 6 | (reg & 7) << 3 | 4));
        b1(x, (u32)(sc << 6 | ((index >= 0 ? index : 4) & 7) << 3 | (base & 7)));
    } else {
        b1(x, (u32)(mod << 6 | (reg & 7) << 3 | (base & 7)));
    }
    if (mod == 1) b1(x, (u32)disp);
    else if (mod == 2) b4(x, (u32)disp);
}

/* reg, rm (both registers) */
static void em_rr(X *x, int w, int p66, u32 opc, int n, int reg, int rm) {
    if (p66) b1(x, 0x66);
    u32 rex = 0x40 | (w ? 8 : 0) | ((reg & 8) ? 4 : 0) | ((rm & 8) ? 1 : 0);
    if (rex != 0x40) b1(x, rex);
    opcode(x, opc, n);
    b1(x, (u32)(0xC0 | (reg & 7) << 3 | (rm & 7)));
}

#define OFF(f) ((s32)offsetof(arm11, f))
#define GR(n) (OFF(r) + 4 * (n))

static void mov_ri(X *x, int r, u32 imm) {
    if (r & 8) b1(x, 0x41);
    b1(x, 0xB8 + (r & 7));
    b4(x, imm);
}

static void mov_ri64(X *x, int r, u64 imm) {
    b1(x, 0x48 | ((r & 8) ? 1 : 0));
    b1(x, 0xB8 + (r & 7));
    b4(x, (u32)imm);
    b4(x, (u32)(imm >> 32));
}

static void ld32(X *x, int r, int base, s32 disp) { em_mem(x, 0, 0, 0x8B, 1, r, base, -1, 0, disp); }
static void st32(X *x, int r, int base, s32 disp) { em_mem(x, 0, 0, 0x89, 1, r, base, -1, 0, disp); }
static void ld64(X *x, int r, int base, s32 disp) { em_mem(x, 1, 0, 0x8B, 1, r, base, -1, 0, disp); }

static void st_imm(X *x, int base, s32 disp, u32 imm) {
    em_mem(x, 0, 0, 0xC7, 1, 0, base, -1, 0, disp);
    b4(x, imm);
}

static void mov_rr(X *x, int dst, int src) { em_rr(x, 0, 0, 0x89, 1, src, dst); }
static void mov_rr64(X *x, int dst, int src) { em_rr(x, 1, 0, 0x89, 1, src, dst); }

/* dst op= src */
static void alu_rr(X *x, int alu, int dst, int src) { em_rr(x, 0, 0, (u32)(alu * 8 + 1), 1, src, dst); }

/* dst op= [base + disp] */
static void alu_rm(X *x, int alu, int dst, int base, s32 disp) {
    em_mem(x, 0, 0, (u32)(alu * 8 + 3), 1, dst, base, -1, 0, disp);
}

static void alu_ri(X *x, int alu, int dst, u32 imm) {
    if ((s32)imm >= -128 && (s32)imm <= 127) {
        em_rr(x, 0, 0, 0x83, 1, alu, dst);
        b1(x, imm);
    } else {
        em_rr(x, 0, 0, 0x81, 1, alu, dst);
        b4(x, imm);
    }
}

static void alu_mi(X *x, int w, int alu, int base, s32 disp, u32 imm) {
    if ((s32)imm >= -128 && (s32)imm <= 127) {
        em_mem(x, w, 0, 0x83, 1, alu, base, -1, 0, disp);
        b1(x, imm);
    } else {
        em_mem(x, w, 0, 0x81, 1, alu, base, -1, 0, disp);
        b4(x, imm);
    }
}

static void test_ri(X *x, int r, u32 imm) {
    em_rr(x, 0, 0, 0xF7, 1, 0, r);
    b4(x, imm);
}

static void test_rr(X *x, int a, int b) { em_rr(x, 0, 0, 0x85, 1, b, a); }

static void shift_ri(X *x, int kind, int r, u32 n) {
    if (n == 1) em_rr(x, 0, 0, 0xD1, 1, kind, r);
    else {
        em_rr(x, 0, 0, 0xC1, 1, kind, r);
        b1(x, n);
    }
}

static void shift64_ri(X *x, int kind, int r, u32 n) {
    em_rr(x, 1, 0, 0xC1, 1, kind, r);
    b1(x, n);
}

static void not_r(X *x, int r) { em_rr(x, 0, 0, 0xF7, 1, 2, r); }

static void setcc(X *x, int cc, int r8) {
    /* only registers 0-3 and 8-15 here: 4-7 would need a REX to mean spl..dil */
    em_rr(x, 0, 0, 0x0F90u | (u32)cc, 2, 0, r8);
}

static void movzx8(X *x, int dst, int src8) { em_rr(x, 0, 0, 0x0FB6, 2, dst, src8); }

static void bt_mi(X *x, int base, s32 disp, u32 bit) {
    em_mem(x, 0, 0, 0x0FBA, 2, 4, base, -1, 0, disp);
    b1(x, bit);
}

static void bt_ri(X *x, int r, u32 bit) {
    em_rr(x, 0, 0, 0x0FBA, 2, 4, r);
    b1(x, bit);
}

static void lea32(X *x, int dst, int base, s32 disp) { em_mem(x, 0, 0, 0x8D, 1, dst, base, -1, 0, disp); }

/* jumps forward, patched later; returns where the rel32 is */
static u8 *jcc32(X *x, int cc) {
    b1(x, 0x0F);
    b1(x, 0x80u | (u32)cc);
    u8 *at = x->p;
    b4(x, 0);
    return at;
}

static u8 *jmp32(X *x) {
    b1(x, 0xE9);
    u8 *at = x->p;
    b4(x, 0);
    return at;
}

static void patch(X *x, u8 *at, const u8 *to) {
    if (!at || x->bad) return;
    s32 rel = (s32)(to - (at + 4));
    memcpy(at, &rel, 4);
}

static void call_abs(X *x, const void *fn) {
    mov_ri64(x, RAX, (u64)(uintptr_t)fn);
    b1(x, 0xFF);
    b1(x, 0xD0);
}

static void epilogue(X *x) {
    b1(x, 0x48); b1(x, 0x83); b1(x, 0xC4); b1(x, 0x20);   /* add rsp, 32 */
    b1(x, 0x5B);                                            /* pop rbx */
    b1(x, 0xC3);                                            /* ret */
}

/* ───────────────────────── block compiler ───────────────────────── */

typedef struct {
    u8 *from[10];
    int nfrom;
    u32 op;
    arm11_op fn;
    u32 pc, next, r15;
    u32 pend;
    int term;
    int fpclear;   /* clears the host's floating-point flags first (VFP) */
    u8 *join;
} slow;

typedef struct {
    X x;
    arm11 *c;
    arm11_jit *j;
    u32 pc, next;
    int thumb;
    u32 pend;              /* instructions done but not yet added to ticks */
    u8 *exit1[MAX_INSNS * 2 + MAX_SLOW];
    int nexit1;
    slow slows[MAX_SLOW];
    int nslow;
    u32 nnative, ncalled;
    int vfp_on, vec_off;   /* already checked in this block: VFP enabled, FPSCR.LEN == 0 */
} J;

static void flush_ticks(J *j, u32 n) {
    if (n) alu_mi(&j->x, 1, ALU_ADD, RBX, OFF(ticks), n);
}

/* leave the block: add n ticks */
static void leave(J *j, u32 n) {
    flush_ticks(j, n);
    epilogue(&j->x);
}

static void st64(X *x, int r, int base, s32 disp) { em_mem(x, 1, 0, 0x89, 1, r, base, -1, 0, disp); }

/* Leave the block for a guest address known now, n instructions done. The jmp in it
 * goes to the next line until jit_find links it: then it goes straight into the next
 * block's link entry, which returns here-less to the dispatcher if it can't run. */
static void link_exit(J *j, u32 to, u32 n) {
    X *x = &j->x;
    flush_ticks(j, n);
    st_imm(x, RBX, OFF(pc), to);
    if (!j->j->verify) {   /* verify mode compares guest bytes on every entry */
        b1(x, 0x48); b1(x, 0x8D); b1(x, 0x15); b4(x, 1);   /* lea rdx, [rip + 1]: the rel32 */
        b1(x, 0xE9); b4(x, 0);                              /* jmp (patched later) */
        st64(x, RDX, RBX, OFF(jit_link));
    }
    epilogue(x);
}

static void to_exit1(J *j, int cc) {
    u8 *at = cc < 0 ? jmp32(&j->x) : jcc32(&j->x, cc);
    if (j->nexit1 < (int)(sizeof j->exit1 / sizeof j->exit1[0])) j->exit1[j->nexit1++] = at;
    else j->x.bad = 1;
}

static int cond_holds(u32 cond, u32 nzcv) {
    u32 n = nzcv >> 3, z = (nzcv >> 2) & 1, cf = (nzcv >> 1) & 1, v = nzcv & 1;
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

/* Jumps away when the condition fails; returns the jump to patch (NULL for always) */
static u8 *cond_skip(J *j, u32 cond) {
    X *x = &j->x;
    if (cond >= 0xE) return NULL;
    if (cond <= 7) {   /* one flag: EQ NE CS CC MI PL VS VC */
        static const u8 bit[4] = {30, 29, 31, 28};
        bt_mi(x, RBX, OFF(cpsr), bit[cond >> 1]);
        return jcc32(x, (cond & 1) ? CC_C : CC_NC);
    }
    u32 mask = 0;
    for (u32 v = 0; v < 16; v++) mask |= (u32)cond_holds(cond, v) << v;
    ld32(x, RAX, RBX, OFF(cpsr));
    shift_ri(x, SH_SHR, RAX, 28);
    mov_ri(x, RCX, mask);
    em_rr(x, 0, 0, 0x0FA3, 2, RAX, RCX);   /* bt ecx, eax */
    return jcc32(x, CC_NC);
}

static void call_handler(J *j, arm11_op fn, u32 op) {
    X *x = &j->x;
    mov_rr64(x, ARG0, RBX);
    mov_ri(x, ARG1, op);
    call_abs(x, (const void *)fn);
}

/* An instruction through the interpreter. term: it ends the block. */
static void emit_called(J *j, u32 op, int term) {
    X *x = &j->x;
    flush_ticks(j, j->pend);
    j->pend = 0;
    u8 *skip = j->thumb ? NULL : cond_skip(j, op >> 28);
    st_imm(x, RBX, GR(15), j->pc + (j->thumb ? 4 : 8));
    st_imm(x, RBX, OFF(pc), j->next);
    call_handler(j, j->thumb ? arm11_thumb_op(op) : arm11_arm_op(op), op);
    if (term) {
        to_exit1(j, -1);
    } else {
        alu_mi(x, 0, ALU_CMP, RBX, OFF(stop), 0);
        to_exit1(j, CC_NZ);
        alu_mi(x, 0, ALU_CMP, RBX, OFF(branched), 0);
        to_exit1(j, CC_NZ);
    }
    patch(x, skip, x->p);
    j->pend = 1;
    j->ncalled++;
    j->vfp_on = j->vec_off = 0;   /* it may have changed FPEXC or FPSCR */
}

/* The out-of-line way for a native instruction: the interpreter does all of it */
static slow *new_slow(J *j, u32 op, int term) {
    if (j->nslow >= MAX_SLOW) {
        j->x.bad = 1;
        return &j->slows[0];
    }
    slow *s = &j->slows[j->nslow++];
    memset(s, 0, sizeof *s);
    s->op = op;
    s->fn = j->thumb ? arm11_thumb_op(op) : arm11_arm_op(op);
    s->pc = j->pc;
    s->next = j->next;
    s->r15 = j->pc + (j->thumb ? 4 : 8);
    s->pend = j->pend;
    s->term = term;
    return s;
}

static void slow_from(J *j, slow *s, int cc) {
    u8 *at = jcc32(&j->x, cc);
    if (s->nfrom < (int)(sizeof s->from / sizeof s->from[0])) s->from[s->nfrom++] = at;
    else j->x.bad = 1;
}

static void emit_slow(J *j, slow *s) {
    X *x = &j->x;
    for (int i = 0; i < s->nfrom; i++) patch(x, s->from[i], x->p);
    if (s->fpclear) {
        em_mem(x, 0, 0, 0x0FAE, 2, 3, RSP, -1, 0, 0);    /* stmxcsr [rsp] */
        alu_mi(x, 0, ALU_AND, RSP, 0, ~0x3Fu);
        em_mem(x, 0, 0, 0x0FAE, 2, 2, RSP, -1, 0, 0);    /* ldmxcsr [rsp] */
    }
    st_imm(x, RBX, GR(15), s->r15);
    st_imm(x, RBX, OFF(pc), s->next);
    flush_ticks(j, s->pend);
    call_handler(j, s->fn, s->op);
    if (s->term) {
        to_exit1(j, -1);
        return;
    }
    alu_mi(x, 0, ALU_CMP, RBX, OFF(stop), 0);
    to_exit1(j, CC_NZ);
    alu_mi(x, 0, ALU_CMP, RBX, OFF(branched), 0);   /* a store rewrote compiled code */
    to_exit1(j, CC_NZ);
    if (s->pend) alu_mi(x, 1, ALU_SUB, RBX, OFF(ticks), s->pend);
    patch(x, jmp32(x), s->join);
}

/* eax = guest address; leaves rcx = host page, rdx = offset in it. size: bytes touched. */
static void fast_addr(J *j, slow *s, int write, u32 size) {
    X *x = &j->x;
    mov_rr(x, RDX, RAX);
    shift_ri(x, SH_SHR, RDX, 12);
    ld64(x, RCX, RBX, write ? OFF(wpt) : OFF(pt));
    em_mem(x, 1, 0, 0x8B, 1, RCX, RCX, RDX, 3, 0);   /* mov rcx, [rcx + rdx*8] */
    em_rr(x, 1, 0, 0x85, 1, RCX, RCX);               /* test rcx, rcx */
    slow_from(j, s, CC_Z);
    mov_rr(x, RDX, RAX);
    alu_ri(x, ALU_AND, RDX, 0xFFF);
    if (size > 1) {
        alu_ri(x, ALU_CMP, RDX, 0x1000 - size);
        slow_from(j, s, CC_A);
    }
}

/* [rcx + rdx + disp] */
static void ld_host(J *j, int r, int size, int sign, s32 disp) {
    X *x = &j->x;
    u32 opc = size == 4 ? 0x8B : size == 2 ? (sign ? 0x0FBF : 0x0FB7) : (sign ? 0x0FBE : 0x0FB6);
    em_mem(x, 0, 0, opc, size == 4 ? 1 : 2, r, RCX, RDX, 0, disp);
}

static void st_host(J *j, int r, int size, s32 disp) {
    X *x = &j->x;
    if (size == 4) em_mem(x, 0, 0, 0x89, 1, r, RCX, RDX, 0, disp);
    else if (size == 2) em_mem(x, 0, 1, 0x89, 1, r, RCX, RDX, 0, disp);
    else em_mem(x, 0, 0, 0x88, 1, r, RCX, RDX, 0, disp);   /* r is 0-3 or 8-15 */
}

/* A store to [eax .. eax + bytes) clears the exclusive monitor if it covers its granule */
static void excl_touch_range(J *j, u32 bytes) {
    X *x = &j->x;
    alu_mi(x, 0, ALU_CMP, RBX, OFF(excl_valid), 0);
    u8 *none = jcc32(x, CC_Z);
    ld32(x, RDX, RBX, OFF(excl_addr));
    alu_ri(x, ALU_AND, RDX, ~7u);
    mov_rr(x, RCX, RAX);
    alu_ri(x, ALU_AND, RCX, ~7u);
    alu_rr(x, ALU_SUB, RDX, RCX);           /* granule distance from the first one */
    mov_rr(x, RCX, RAX);
    alu_ri(x, ALU_AND, RCX, 7);
    alu_ri(x, ALU_ADD, RCX, bytes);         /* the granules touched end before this */
    alu_rr(x, ALU_CMP, RDX, RCX);
    u8 *miss = jcc32(x, CC_NC);
    st_imm(x, RBX, OFF(excl_valid), 0);
    patch(x, none, x->p);
    patch(x, miss, x->p);
}

/* loads guest register n (the pc reads as pc + 8) */
static void ld_guest(J *j, int r, int n) {
    if (n == 15) mov_ri(&j->x, r, j->pc + 8);
    else ld32(&j->x, r, RBX, GR(n));
}

/* Leave for the guest address in reg (not RCX), its block key in ecx. The target is looked
 * up in the fast table on the way out; a hit jumps into its block's link entry (rdx = 0:
 * nothing to link), a miss returns to the dispatcher. */
static void branch_out(J *j, int reg) {
    X *x = &j->x;
    st32(x, reg, RBX, OFF(pc));
    flush_ticks(j, j->pend + 1);
    if (!j->j->verify) {
        em_rr(x, 0, 0, 0x69, 1, RAX, RCX);   /* imul eax, ecx, golden */
        b4(x, 0x9E3779B1u);
        shift_ri(x, SH_SHR, RAX, 32 - FAST_BITS);
        shift64_ri(x, SH_SHL, RAX, 4);
        mov_ri64(x, RDX, (u64)(uintptr_t)j->j->fast);
        em_rr(x, 1, 0, 0x01, 1, RAX, RDX);   /* add rdx, rax */
        em_mem(x, 0, 0, 0x3B, 1, RCX, RDX, -1, 0, 0);   /* cmp ecx, [rdx] */
        u8 *miss = jcc32(x, CC_NZ);
        ld64(x, RAX, RDX, 8);
        alu_rr(x, ALU_XOR, RDX, RDX);
        b1(x, 0xFF); b1(x, 0xE0);            /* jmp rax */
        patch(x, miss, x->p);
    }
    epilogue(x);
}

/* A load to the pc, value in reg (not RCX): interworking branch, then leave */
static void branch_to(J *j, int reg) {
    X *x = &j->x;
    if (reg == RCX) x->bad = 1;
    test_ri(x, reg, 1);
    u8 *arm = jcc32(x, CC_Z);
    alu_mi(x, 0, ALU_OR, RBX, OFF(cpsr), PSR_T);
    alu_ri(x, ALU_AND, reg, ~1u);
    mov_rr(x, RCX, reg);
    alu_ri(x, ALU_OR, RCX, 1);        /* the key: Thumb */
    u8 *done = jmp32(x);
    patch(x, arm, x->p);
    alu_mi(x, 0, ALU_AND, RBX, OFF(cpsr), ~PSR_T);
    alu_ri(x, ALU_AND, reg, ~3u);
    mov_rr(x, RCX, reg);              /* the key: ARM */
    patch(x, done, x->p);
    branch_out(j, reg);
}

/* loads guest register n, the pc reading as pcv */
static void ld_pcv(J *j, int r, int n, u32 pcv) {
    if (n == 15) mov_ri(&j->x, r, pcv);
    else ld32(&j->x, r, RBX, GR(n));
}

/* ── ARM data processing ── */

static int arm_dp(J *j, u32 op) {
    X *x = &j->x;
    int imm = (op >> 25) & 1, regsh = !imm && (op & 0x10);
    int opc = (op >> 21) & 15, rn = (op >> 16) & 15, rd = (op >> 12) & 15;
    int cmp = opc >= 8 && opc <= 11;
    if (cmp && !(op & (1u << 20))) return 0;
    if (regsh && ((op >> 8) & 15) == 15) return 0;
    int logical = opc <= 1 || opc == 8 || opc == 9 || opc >= 12;
    /* flags: logical ops writing the pc leave them alone (the interpreter's choice) */
    int s = ((op >> 20) & 1) && (cmp || !logical || rd != 15);
    int need_c = s && logical;
    u32 pcv = j->pc + (regsh ? 12 : 8);   /* a register-shifted operand reads the pc 4 later */
    int shc = 0;   /* 0: C unchanged, 1: C = shc_val, 2: C in r8b */
    u32 shc_val = 0;
    u8 *skip = cond_skip(j, op >> 28);

    /* operand 2 into ecx */
    if (imm) {
        u32 rot = ((op >> 8) & 15) * 2, v = op & 0xFF;
        if (rot) v = (v >> rot) | (v << (32 - rot));
        mov_ri(x, RCX, v);
        if (rot) { shc = 1; shc_val = v >> 31; }
    } else {
        int rm = op & 15, type = (op >> 5) & 3;
        u32 amt = (op >> 7) & 31;
        if (regsh) {
            em_mem(x, 0, 0, 0x0FB6, 2, RCX, RBX, -1, 0, GR((op >> 8) & 15));   /* movzx ecx, Rs.b */
            ld_pcv(j, RDX, rm, pcv);
            if (need_c) { bt_mi(x, RBX, OFF(cpsr), 29); setcc(x, CC_C, R8); }
            static const int kind[4] = {SH_SHL, SH_SHR, SH_SAR, SH_ROR};
            test_rr(x, RCX, RCX);
            u8 *z = jcc32(x, CC_Z), *big = NULL, *rz = NULL;
            if (type == 3) {
                alu_ri(x, ALU_AND, RCX, 31);
                rz = jcc32(x, CC_Z);
            } else {
                alu_ri(x, ALU_CMP, RCX, 32);
                big = jcc32(x, CC_NC);
            }
            em_rr(x, 0, 0, 0xD3, 1, kind[type], RDX);   /* shift edx, cl */
            if (need_c) setcc(x, CC_C, R8);
            u8 *done = jmp32(x);
            if (type == 3) {   /* ROR by a multiple of 32: C = bit 31 */
                patch(x, rz, x->p);
                if (need_c) { bt_ri(x, RDX, 31); setcc(x, CC_C, R8); }
            } else {
                patch(x, big, x->p);
                if (type == 2) {
                    if (need_c) { bt_ri(x, RDX, 31); setcc(x, CC_C, R8); }
                    shift_ri(x, SH_SAR, RDX, 31);
                } else {
                    if (need_c) {   /* exactly 32: the last bit out, otherwise 0 */
                        setcc(x, CC_Z, R8);
                        if (type == 1) shift_ri(x, SH_SHR, RDX, 31);
                        em_rr(x, 0, 0, 0x20, 1, RDX, R8);   /* and r8b, dl */
                    }
                    alu_rr(x, ALU_XOR, RDX, RDX);
                }
            }
            patch(x, z, x->p);
            patch(x, done, x->p);
            mov_rr(x, RCX, RDX);
            if (need_c) shc = 2;
            goto op2_done;
        }
        ld_pcv(j, RCX, rm, pcv);
        if (type == 0) {
            if (amt) {
                shift_ri(x, SH_SHL, RCX, amt);
                if (need_c) { setcc(x, CC_C, R8); shc = 2; }
            }
        } else if (type == 1) {
            if (amt) shift_ri(x, SH_SHR, RCX, amt);
            else {   /* LSR #32 */
                bt_ri(x, RCX, 31);
                mov_ri(x, RCX, 0);
            }
            if (need_c) { setcc(x, CC_C, R8); shc = 2; }
        } else if (type == 2) {
            if (amt) shift_ri(x, SH_SAR, RCX, amt);
            else {   /* ASR #32 */
                bt_ri(x, RCX, 31);
                shift_ri(x, SH_SAR, RCX, 31);   /* CF = bit 30 now: set it after */
                if (need_c) { setcc(x, CC_S, R8); shc = 2; }   /* sar leaves SF = bit 31 */
                goto op2_done;
            }
            if (need_c) { setcc(x, CC_C, R8); shc = 2; }
        } else {
            if (amt) shift_ri(x, SH_ROR, RCX, amt);
            else {   /* RRX */
                bt_mi(x, RBX, OFF(cpsr), 29);
                shift_ri(x, SH_RCR, RCX, 1);
            }
            if (need_c) { setcc(x, CC_C, R8); shc = 2; }
        }
    }
op2_done:;
    int sub_like = 0;
    switch (opc) {
    case 0x0: case 0x8: ld_pcv(j, RAX, rn, pcv); alu_rr(x, ALU_AND, RAX, RCX); break;
    case 0x1: case 0x9: ld_pcv(j, RAX, rn, pcv); alu_rr(x, ALU_XOR, RAX, RCX); break;
    case 0x2: case 0xA: ld_pcv(j, RAX, rn, pcv); alu_rr(x, ALU_SUB, RAX, RCX); sub_like = 1; break;
    case 0x3:
        mov_rr(x, RAX, RCX);
        if (rn == 15) alu_ri(x, ALU_SUB, RAX, pcv);
        else alu_rm(x, ALU_SUB, RAX, RBX, GR(rn));
        sub_like = 1;
        break;
    case 0x4: case 0xB: ld_pcv(j, RAX, rn, pcv); alu_rr(x, ALU_ADD, RAX, RCX); break;
    case 0x5:
        ld_pcv(j, RAX, rn, pcv);
        bt_mi(x, RBX, OFF(cpsr), 29);
        alu_rr(x, ALU_ADC, RAX, RCX);
        break;
    case 0x6:
        ld_pcv(j, RAX, rn, pcv);
        bt_mi(x, RBX, OFF(cpsr), 29);
        b1(x, 0xF5);   /* cmc: x86 borrows on CF, ARM on !C */
        alu_rr(x, ALU_SBB, RAX, RCX);
        sub_like = 1;
        break;
    case 0x7:
        mov_rr(x, RAX, RCX);
        ld_pcv(j, RDX, rn, pcv);
        bt_mi(x, RBX, OFF(cpsr), 29);
        b1(x, 0xF5);
        alu_rr(x, ALU_SBB, RAX, RDX);
        sub_like = 1;
        break;
    case 0xC: ld_pcv(j, RAX, rn, pcv); alu_rr(x, ALU_OR, RAX, RCX); break;
    case 0xD: mov_rr(x, RAX, RCX); break;
    case 0xE: not_r(x, RCX); ld_pcv(j, RAX, rn, pcv); alu_rr(x, ALU_AND, RAX, RCX); break;
    default: mov_rr(x, RAX, RCX); not_r(x, RAX); break;
    }
    if (s) {
        u32 keep;
        if (!logical) {
            setcc(x, sub_like ? CC_NC : CC_C, R8);
            setcc(x, CC_O, R9);
            keep = 0x0FFFFFFF;
        } else {
            keep = shc ? 0x1FFFFFFF : 0x3FFFFFFF;
        }
        ld32(x, RDX, RBX, OFF(cpsr));
        alu_ri(x, ALU_AND, RDX, keep);
        if (!logical || shc == 2) {
            movzx8(x, RCX, R8);
            shift_ri(x, SH_SHL, RCX, 29);
            alu_rr(x, ALU_OR, RDX, RCX);
        } else if (shc == 1 && shc_val) {
            alu_ri(x, ALU_OR, RDX, PSR_C);
        }
        if (!logical) {
            movzx8(x, RCX, R9);
            shift_ri(x, SH_SHL, RCX, 28);
            alu_rr(x, ALU_OR, RDX, RCX);
        }
        mov_rr(x, RCX, RAX);
        alu_ri(x, ALU_AND, RCX, PSR_N);
        alu_rr(x, ALU_OR, RDX, RCX);
        test_rr(x, RAX, RAX);
        setcc(x, CC_Z, RCX);
        movzx8(x, RCX, RCX);
        shift_ri(x, SH_SHL, RCX, 30);
        alu_rr(x, ALU_OR, RDX, RCX);
        st32(x, RDX, RBX, OFF(cpsr));
    }
    if (rd == 15 && !cmp) {   /* a branch within ARM state */
        alu_ri(x, ALU_AND, RAX, ~3u);
        mov_rr(x, RCX, RAX);
        branch_out(j, RAX);
    } else if (!cmp) {
        st32(x, RAX, RBX, GR(rd));
    }
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* ── ARM loads and stores ── */

/* LDR/STR/LDRB/STRB */
static int arm_sdt(J *j, u32 op) {
    X *x = &j->x;
    int reg = (op >> 25) & 1;
    int P = (op >> 24) & 1, U = (op >> 23) & 1, B = (op >> 22) & 1, W = (op >> 21) & 1;
    int L = (op >> 20) & 1, rn = (op >> 16) & 15, rd = (op >> 12) & 15;
    int wb = !P || W;
    if (wb && rn == 15) return 0;
    if (reg && ((op >> 5) & 3) == 3 && ((op >> 7) & 31) == 0) return 0;   /* RRX */
    int term = L && rd == 15;
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, term);

    /* r10 = base +/- offset, eax = the address */
    if (reg) {
        int rm = op & 15, type = (op >> 5) & 3;
        u32 amt = (op >> 7) & 31;
        ld_guest(j, RCX, rm);
        if (type == 0) { if (amt) shift_ri(x, SH_SHL, RCX, amt); }
        else if (type == 1) { if (amt) shift_ri(x, SH_SHR, RCX, amt); else mov_ri(x, RCX, 0); }
        else if (type == 2) shift_ri(x, SH_SAR, RCX, amt ? amt : 31);
        else shift_ri(x, SH_ROR, RCX, amt);
        ld_guest(j, RAX, rn);
        mov_rr(x, R10, RAX);
        alu_rr(x, U ? ALU_ADD : ALU_SUB, R10, RCX);
        if (P) mov_rr(x, RAX, R10);
    } else {
        u32 off = op & 0xFFF;
        if (rn == 15) {
            mov_ri(x, RAX, j->pc + 8 + (P ? (U ? off : 0u - off) : 0));
        } else {
            ld_guest(j, RAX, rn);
            if (wb) lea32(x, R10, RAX, U ? (s32)off : -(s32)off);
            if (P && off) {
                if (wb) mov_rr(x, RAX, R10);
                else lea32(x, RAX, RAX, U ? (s32)off : -(s32)off);
            }
        }
    }
    int size = B ? 1 : 4;
    fast_addr(j, s, !L, (u32)size);
    if (L) {
        ld_host(j, R11, size, 0, 0);
        if (wb && rn != rd) st32(x, R10, RBX, GR(rn));
        if (term) {
            s->join = NULL;
            branch_to(j, R11);
            patch(x, skip, x->p);
            j->nnative++;
            return 1;
        }
        st32(x, R11, RBX, GR(rd));
    } else {
        ld_guest(j, R11, rd);
        st_host(j, R11, size, 0);
        excl_touch_range(j, 1);
        if (wb) st32(x, R10, RBX, GR(rn));
    }
    s->join = x->p;
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* LDRH/STRH/LDRSB/LDRSH/LDRD/STRD */
static int arm_hdt(J *j, u32 op) {
    X *x = &j->x;
    int P = (op >> 24) & 1, U = (op >> 23) & 1, I = (op >> 22) & 1, W = (op >> 21) & 1;
    int L = (op >> 20) & 1, rn = (op >> 16) & 15, rd = (op >> 12) & 15, sh = (op >> 5) & 3;
    int wb = !P || W;
    if (wb && rn == 15) return 0;
    if (L && rd == 15) return 0;
    int dword = !L && sh >= 2;
    if (dword && (rd & 14) == 14) return 0;   /* LDRD/STRD of r14-r15 */
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, 0);

    if (I) {
        u32 off = ((op >> 4) & 0xF0) | (op & 15);
        ld_guest(j, RAX, rn);
        if (wb) lea32(x, R10, RAX, U ? (s32)off : -(s32)off);
        if (P && off) {
            if (wb) mov_rr(x, RAX, R10);
            else lea32(x, RAX, RAX, U ? (s32)off : -(s32)off);
        }
    } else {
        ld_guest(j, RCX, op & 15);
        ld_guest(j, RAX, rn);
        mov_rr(x, R10, RAX);
        alu_rr(x, U ? ALU_ADD : ALU_SUB, R10, RCX);
        if (P) mov_rr(x, RAX, R10);
    }
    if (dword) {
        alu_ri(x, ALU_AND, RAX, ~3u);
        fast_addr(j, s, sh == 3, 8);
        int r0 = rd & 14;
        if (sh == 2) {   /* LDRD */
            ld_host(j, R11, 4, 0, 0);
            ld_host(j, R9, 4, 0, 4);
            if (wb) st32(x, R10, RBX, GR(rn));
            st32(x, R11, RBX, GR(r0));
            st32(x, R9, RBX, GR(r0 + 1));
        } else {         /* STRD */
            ld_guest(j, R11, r0);
            st_host(j, R11, 4, 0);
            ld_guest(j, R11, r0 + 1);
            st_host(j, R11, 4, 4);
            excl_touch_range(j, 8);
            if (wb) st32(x, R10, RBX, GR(rn));
        }
    } else if (L) {
        int size = sh == 2 ? 1 : 2;
        fast_addr(j, s, 0, (u32)size);
        ld_host(j, R11, size, sh != 1, 0);
        if (wb && rn != rd) st32(x, R10, RBX, GR(rn));
        st32(x, R11, RBX, GR(rd));
    } else {   /* STRH */
        fast_addr(j, s, 1, 2);
        ld_guest(j, R11, rd);
        st_host(j, R11, 2, 0);
        excl_touch_range(j, 1);
        if (wb) st32(x, R10, RBX, GR(rn));
    }
    s->join = x->p;
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* LDM/STM */
static int arm_bdt(J *j, u32 op) {
    X *x = &j->x;
    int P = (op >> 24) & 1, U = (op >> 23) & 1, W = (op >> 21) & 1, L = (op >> 20) & 1;
    int rn = (op >> 16) & 15;
    u32 list = op & 0xFFFF;
    if (rn == 15 || !list) return 0;
    u32 n = (u32)__builtin_popcount(list);
    int term = L && (list & 0x8000);
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, term);

    ld_guest(j, RAX, rn);
    if (W) lea32(x, R10, RAX, U ? (s32)(4 * n) : -(s32)(4 * n));
    s32 first = U ? (P ? 4 : 0) : -(s32)(4 * n) + (P ? 0 : 4);
    if (first) lea32(x, RAX, RAX, first);
    alu_ri(x, ALU_AND, RAX, ~3u);
    fast_addr(j, s, !L, 4 * n);
    s32 off = 0;
    if (L) {
        if (W) st32(x, R10, RBX, GR(rn));
        for (int i = 0; i < 15; i++) {
            if (!(list & (1u << i))) continue;
            ld_host(j, R11, 4, 0, off);
            st32(x, R11, RBX, GR(i));
            off += 4;
        }
        if (term) {
            ld_host(j, R11, 4, 0, off);
            s->join = NULL;
            branch_to(j, R11);
            patch(x, skip, x->p);
            j->nnative++;
            return 1;
        }
    } else {
        for (int i = 0; i < 16; i++) {
            if (!(list & (1u << i))) continue;
            ld_guest(j, R11, i);
            st_host(j, R11, 4, off);
            off += 4;
        }
        excl_touch_range(j, 4 * n);
        if (W) st32(x, R10, RBX, GR(rn));
    }
    s->join = x->p;
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* ── ARM multiplies ── */

static int arm_mul(J *j, u32 op) {
    X *x = &j->x;
    int rd = (op >> 16) & 15, rn = (op >> 12) & 15, rs = (op >> 8) & 15, rm = op & 15;
    u32 sub = (op >> 21) & 7;
    if (op & (1u << 20)) return 0;   /* flag-setting forms: interpreter */
    if (rd == 15 || rm == 15 || rs == 15) return 0;
    if (sub == 2 || sub == 3) return 0;
    if (sub >= 4 && rn == 15) return 0;
    if (sub == 1 && rn == 15) return 0;
    u8 *skip = cond_skip(j, op >> 28);
    if (sub <= 1) {
        ld32(x, RAX, RBX, GR(rm));
        em_mem(x, 0, 0, 0x0FAF, 2, RAX, RBX, -1, 0, GR(rs));   /* imul eax, [rs] */
        if (sub) alu_rm(x, ALU_ADD, RAX, RBX, GR(rn));
        st32(x, RAX, RBX, GR(rd));
    } else {
        if (sub & 2) {   /* signed */
            em_mem(x, 1, 0, 0x63, 1, RAX, RBX, -1, 0, GR(rm));   /* movsxd rax, [rm] */
            em_mem(x, 1, 0, 0x63, 1, RCX, RBX, -1, 0, GR(rs));
        } else {
            ld32(x, RAX, RBX, GR(rm));
            ld32(x, RCX, RBX, GR(rs));
        }
        em_rr(x, 1, 0, 0x0FAF, 2, RAX, RCX);   /* imul rax, rcx: the low 64 bits are right */
        if (sub & 1) {
            ld32(x, RDX, RBX, GR(rd));
            shift64_ri(x, SH_SHL, RDX, 32);
            ld32(x, RCX, RBX, GR(rn));
            em_rr(x, 1, 0, 0x09, 1, RCX, RDX);   /* or rdx, rcx */
            em_rr(x, 1, 0, 0x01, 1, RDX, RAX);   /* add rax, rdx */
        }
        st32(x, RAX, RBX, GR(rn));
        shift64_ri(x, SH_SHR, RAX, 32);
        st32(x, RAX, RBX, GR(rd));
    }
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* ── ARM branches ── */

static int arm_branch(J *j, u32 op) {
    X *x = &j->x;
    u8 *skip = cond_skip(j, op >> 28);
    u32 target = j->pc + 8 + (u32)((s32)(op << 8) >> 6);
    if (op & (1u << 24)) st_imm(x, RBX, GR(14), j->pc + 4);
    link_exit(j, target & ~3u, j->pend + 1);
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

static int arm_bx(J *j, u32 op) {
    X *x = &j->x;
    u8 *skip = cond_skip(j, op >> 28);
    ld_guest(j, RAX, op & 15);
    if ((op & 0xF0) == 0x30) st_imm(x, RBX, GR(14), j->pc + 4);   /* BLX */
    branch_to(j, RAX);
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* ── SSE2 (xmm0-xmm5 only: the rest are callee-saved on Windows) ── */

static void sse(X *x, u32 opc, int dst, int src) { em_rr(x, 0, 1, 0x0F00u | opc, 2, dst, src); }

/* shift by an immediate: opc 0x71 words, 0x72 dwords; ext 2 logical right, 4 arithmetic
 * right, 6 left */
static void sse_sh(X *x, u32 opc, int ext, int xr, u32 n) {
    em_rr(x, 0, 1, 0x0F00u | opc, 2, ext, xr);
    b1(x, n);
}

static void movd_xr(X *x, int xr, int r) { em_rr(x, 0, 1, 0x0F6E, 2, xr, r); }
static void movd_rx(X *x, int r, int xr) { em_rr(x, 0, 1, 0x0F7E, 2, xr, r); }

static void or_q(X *x) { alu_mi(x, 0, ALU_OR, RBX, OFF(cpsr), PSR_Q); }

static void bswap(X *x, int r) {
    if (r & 8) b1(x, 0x41);
    b1(x, 0x0F);
    b1(x, 0xC8 + (u32)(r & 7));
}

/* ── ARM exclusives ── */

static int arm_excl(J *j, u32 op) {
    X *x = &j->x;
    int rn = (op >> 16) & 15, rd = (op >> 12) & 15, rt = op & 15;
    int load = (op >> 20) & 1, kind = (op >> 21) & 3;   /* 0 word, 1 double, 2 byte, 3 half */
    int pair = load ? rd : rt;
    if (rn == 15 || rd == 15 || (!load && rt == 15) || (kind == 1 && ((pair & 1) || pair == 14)))
        return 0;
    static const u32 size[4] = {4, 8, 1, 2}, mask[4] = {~3u, ~7u, ~0u, ~1u};
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, 0);
    ld32(x, RAX, RBX, GR(rn));
    if (load) {
        mov_rr(x, R10, RAX);
        if (kind != 2) alu_ri(x, ALU_AND, RAX, mask[kind]);
        fast_addr(j, s, 0, size[kind]);
        st32(x, R10, RBX, OFF(excl_addr));
        st_imm(x, RBX, OFF(excl_valid), 1);
        ld_host(j, R11, kind == 1 ? 4 : (int)size[kind], 0, 0);
        if (kind == 1) ld_host(j, R9, 4, 0, 4);
        st32(x, R11, RBX, GR(rd));
        if (kind == 1) st32(x, R9, RBX, GR(rd + 1));
        s->join = x->p;
    } else {
        alu_mi(x, 0, ALU_CMP, RBX, OFF(excl_valid), 0);
        u8 *f1 = jcc32(x, CC_Z);
        mov_rr(x, RDX, RAX);
        alu_rm(x, ALU_XOR, RDX, RBX, OFF(excl_addr));
        test_ri(x, RDX, ~7u);
        u8 *f2 = jcc32(x, CC_NZ);
        if (kind != 2) alu_ri(x, ALU_AND, RAX, mask[kind]);
        fast_addr(j, s, 1, size[kind]);
        st_imm(x, RBX, OFF(excl_valid), 0);
        ld32(x, R11, RBX, GR(rt));
        st_host(j, R11, kind == 1 ? 4 : (int)size[kind], 0);
        if (kind == 1) {
            ld32(x, R11, RBX, GR(rt + 1));
            st_host(j, R11, 4, 4);
        }
        st_imm(x, RBX, GR(rd), 0);
        u8 *done = jmp32(x);
        patch(x, f1, x->p);
        patch(x, f2, x->p);
        st_imm(x, RBX, OFF(excl_valid), 0);
        st_imm(x, RBX, GR(rd), 1);
        patch(x, done, x->p);
        s->join = x->p;
    }
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* ── ARM status register, misc space ── */

static u32 msr_mask(u32 op) {
    if (op & (1u << 22)) return 0;   /* SPSR: none in user mode */
    return ((op & (1u << 19)) ? 0xF8000000u : 0) | ((op & (1u << 18)) ? PSR_GE : 0);
}

/* MSR immediate and the hints (NOP, SEV; YIELD/WFE/WFI give the slice back: interpreter) */
static int arm_msr_imm(J *j, u32 op) {
    X *x = &j->x;
    if (!(op & (1u << 22)) && ((op >> 16) & 15) == 0) {
        u32 h = op & 0xFF;
        if (h >= 1 && h <= 3) return 0;
        j->nnative++;
        return 1;
    }
    u32 mask = msr_mask(op), rot = ((op >> 8) & 15) * 2, v = op & 0xFF;
    if (rot) v = (v >> rot) | (v << (32 - rot));
    if (mask) {
        u8 *skip = cond_skip(j, op >> 28);
        alu_mi(x, 0, ALU_AND, RBX, OFF(cpsr), ~mask);
        if (v & mask) alu_mi(x, 0, ALU_OR, RBX, OFF(cpsr), v & mask);
        patch(x, skip, x->p);
    }
    j->nnative++;
    return 1;
}

/* SMLAxy, SMLAWy/SMULWy, SMLALxy, SMULxy */
static int arm_smulxy(J *j, u32 op) {
    X *x = &j->x;
    int rd = (op >> 16) & 15, rn = (op >> 12) & 15, rs = (op >> 8) & 15, rm = op & 15;
    int hx = (op >> 5) & 1, hy = (op >> 6) & 1, sub = (op >> 21) & 3;
    int acc = sub == 0 || sub == 2 || (sub == 1 && !hx);
    if (rd == 15 || rs == 15 || rm == 15 || (acc && rn == 15)) return 0;
    u8 *skip = cond_skip(j, op >> 28);
    if (sub == 1) {
        em_mem(x, 1, 0, 0x63, 1, RAX, RBX, -1, 0, GR(rm));                 /* movsxd rax, [rm] */
        em_mem(x, 1, 0, 0x0FBF, 2, RCX, RBX, -1, 0, GR(rs) + 2 * hy);      /* movsx rcx, word */
        em_rr(x, 1, 0, 0x0FAF, 2, RAX, RCX);                               /* imul rax, rcx */
        shift64_ri(x, SH_SAR, RAX, 16);
    } else {
        em_mem(x, 0, 0, 0x0FBF, 2, RAX, RBX, -1, 0, GR(rm) + 2 * hx);
        em_mem(x, 0, 0, 0x0FBF, 2, RCX, RBX, -1, 0, GR(rs) + 2 * hy);
        em_rr(x, 0, 0, 0x0FAF, 2, RAX, RCX);
    }
    if (sub == 2) {   /* SMLALxy: RdHi = rd, RdLo = rn */
        em_rr(x, 1, 0, 0x63, 1, RAX, RAX);       /* movsxd rax, eax */
        ld32(x, RDX, RBX, GR(rd));
        shift64_ri(x, SH_SHL, RDX, 32);
        ld32(x, RCX, RBX, GR(rn));
        em_rr(x, 1, 0, 0x09, 1, RCX, RDX);       /* or rdx, rcx */
        em_rr(x, 1, 0, 0x01, 1, RDX, RAX);       /* add rax, rdx */
        st32(x, RAX, RBX, GR(rn));
        shift64_ri(x, SH_SHR, RAX, 32);
    } else if (acc) {
        alu_rm(x, ALU_ADD, RAX, RBX, GR(rn));
        u8 *no = jcc32(x, CC_NO);
        or_q(x);
        patch(x, no, x->p);
    }
    st32(x, RAX, RBX, GR(rd));
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

static int arm_misc(J *j, u32 op) {
    X *x = &j->x;
    u32 b74 = (op >> 4) & 15, sub = (op >> 21) & 3;
    int rd = (op >> 12) & 15, rm = op & 15;
    if (b74 & 8) return arm_smulxy(j, op);
    if ((op & 0x0FF000D0u) == 0x01200010u) return arm_bx(j, op);   /* BX, BLX */
    if (b74 == 0 && !(sub & 1)) {   /* MRS */
        if (rd == 15) return 0;
        u8 *skip = cond_skip(j, op >> 28);
        ld32(x, RAX, RBX, OFF(cpsr));
        alu_ri(x, ALU_AND, RAX, ~0x1Fu);
        alu_ri(x, ALU_OR, RAX, PSR_USR);
        st32(x, RAX, RBX, GR(rd));
        patch(x, skip, x->p);
        j->nnative++;
        return 1;
    }
    if (b74 == 0) {                 /* MSR register */
        u32 mask = msr_mask(op);
        if (mask) {
            u8 *skip = cond_skip(j, op >> 28);
            ld_guest(j, RAX, rm);
            alu_ri(x, ALU_AND, RAX, mask);
            ld32(x, RDX, RBX, OFF(cpsr));
            alu_ri(x, ALU_AND, RDX, ~mask);
            alu_rr(x, ALU_OR, RDX, RAX);
            st32(x, RDX, RBX, OFF(cpsr));
            patch(x, skip, x->p);
        }
        j->nnative++;
        return 1;
    }
    if (b74 == 1 && sub == 3) {     /* CLZ */
        if (rd == 15 || rm == 15) return 0;
        u8 *skip = cond_skip(j, op >> 28);
        ld32(x, RCX, RBX, GR(rm));
        em_rr(x, 0, 0, 0x0FBD, 2, RDX, RCX);   /* bsr edx, ecx: ZF when zero */
        mov_ri(x, RAX, 63);
        em_rr(x, 0, 0, 0x0F44, 2, RDX, RAX);   /* cmovz edx, eax */
        alu_ri(x, ALU_XOR, RDX, 31);
        st32(x, RDX, RBX, GR(rd));
        patch(x, skip, x->p);
        j->nnative++;
        return 1;
    }
    return 0;
}

/* ── ARM media ── */

/* parallel add/subtract. kind: 1 S, 2 Q, 3 SH, 5 U, 6 UQ, 7 UH. Lanes are widened (bytes to
 * words, halfwords to dwords) so every result is exact, then narrowed. */
static int arm_parallel(J *j, u32 op) {
    X *x = &j->x;
    int rd = (op >> 12) & 15, rn = (op >> 16) & 15, rm = op & 15;
    int kind = (op >> 20) & 7, fn = (op >> 5) & 7;
    if (kind == 0 || kind == 4 || fn == 5 || fn == 6 || rd == 15) return 0;
    int sgn = kind < 4, w8 = fn >= 4;
    u8 *skip = cond_skip(j, op >> 28);
    ld_guest(j, RAX, rn);
    ld_guest(j, RCX, rm);
    if (fn == 1 || fn == 2) shift_ri(x, SH_ROR, RCX, 16);   /* ASX, SAX: halves swapped */
    movd_xr(x, 0, RAX);
    movd_xr(x, 1, RCX);
    u32 unpk = w8 ? 0x60 : 0x61;   /* punpcklbw / punpcklwd */
    if (sgn) {
        sse(x, unpk, 0, 0);
        sse(x, unpk, 1, 1);
        sse_sh(x, w8 ? 0x71 : 0x72, 4, 0, w8 ? 8 : 16);
        sse_sh(x, w8 ? 0x71 : 0x72, 4, 1, w8 ? 8 : 16);
    } else {
        sse(x, 0xEF, 5, 5);        /* pxor: zero */
        sse(x, unpk, 0, 5);
        sse(x, unpk, 1, 5);
    }
    if (w8) {
        sse(x, fn == 4 ? 0xFD : 0xF9, 0, 1);   /* paddw / psubw */
    } else if (fn == 0) {
        sse(x, 0xFE, 0, 1);                    /* paddd */
    } else if (fn == 3) {
        sse(x, 0xFA, 0, 1);                    /* psubd */
    } else {
        sse(x, 0x6F, 2, 0);                    /* movdqa xmm2, xmm0 */
        sse(x, 0xFE, 2, 1);                    /* sums */
        sse(x, 0xFA, 0, 1);                    /* differences */
        sse(x, 0x62, 0, 2);                    /* punpckldq: d0 s0 d1 s1 */
        sse(x, 0x70, 0, 0);                    /* pshufd: ASX d0 s1, SAX s0 d1 */
        b1(x, fn == 1 ? 0x0C : 0x09);
    }
    if (kind == 1 || kind == 5) {   /* GE */
        if (w8) {
            int uadd = !sgn && fn == 4;   /* GE = carry out (bit 8); otherwise r >= 0 */
            sse(x, 0x6F, 2, 0);
            if (uadd) sse_sh(x, 0x71, 6, 2, 7);
            sse_sh(x, 0x71, 4, 2, 15);
            sse(x, 0x63, 2, 2);                        /* packsswb */
            em_rr(x, 0, 1, 0x0FD7, 2, RDX, 2);         /* pmovmskb edx, xmm2 */
            alu_ri(x, ALU_AND, RDX, 15);
            if (!uadd) alu_ri(x, ALU_XOR, RDX, 15);
        } else {
            em_rr(x, 1, 1, 0x0F7E, 2, 0, RDX);         /* movq rdx, xmm0 */
            for (int i = 0; i < 2; i++) {
                int add = fn == 0 || (fn == 1 && i == 1) || (fn == 2 && i == 0);
                int carry = !sgn && add;
                em_rr(x, 1, 0, 0x0FBA, 2, 4, RDX);     /* bt rdx, bit */
                b1(x, (u32)((carry ? 16 : 31) + 32 * i));
                setcc(x, carry ? CC_C : CC_NC, i ? R9 : R8);
            }
            movzx8(x, R8, R8);
            movzx8(x, R9, R9);
            em_mem(x, 0, 0, 0x8D, 1, RDX, R8, R9, 2, 0);    /* lea edx, [r8 + r9*4] */
            em_mem(x, 0, 0, 0x8D, 1, RDX, RDX, RDX, 1, 0);  /* lea edx, [rdx + rdx*2] */
        }
        alu_mi(x, 0, ALU_AND, RBX, OFF(cpsr), ~PSR_GE);
        shift_ri(x, SH_SHL, RDX, 16);
        em_mem(x, 0, 0, 0x09, 1, RDX, RBX, -1, 0, OFF(cpsr));   /* or [cpsr], edx */
    }
    if (w8) {
        if (kind == 3 || kind == 7) sse_sh(x, 0x71, 4, 0, 1);
        if (kind == 2) {
            sse(x, 0x63, 0, 0);            /* packsswb */
        } else if (kind == 6) {
            sse(x, 0x67, 0, 0);            /* packuswb */
        } else {
            sse_sh(x, 0x71, 6, 0, 8);
            sse_sh(x, 0x71, 2, 0, 8);
            sse(x, 0x67, 0, 0);
        }
    } else {
        if (kind == 3 || kind == 7) sse_sh(x, 0x72, 4, 0, 1);
        if (kind == 2) {
            sse(x, 0x6B, 0, 0);            /* packssdw */
        } else if (kind == 6) {            /* no packusdw in SSE2: bias by -32768 */
            sse(x, 0x76, 3, 3);            /* pcmpeqd */
            sse_sh(x, 0x72, 6, 3, 15);
            sse(x, 0xFE, 0, 3);
            sse(x, 0x6B, 0, 0);
            sse(x, 0x75, 3, 3);            /* pcmpeqw */
            sse_sh(x, 0x71, 6, 3, 15);
            sse(x, 0xEF, 0, 3);
        } else {
            sse_sh(x, 0x72, 6, 0, 16);
            sse_sh(x, 0x72, 4, 0, 16);
            sse(x, 0x6B, 0, 0);
        }
    }
    movd_rx(x, RAX, 0);
    st32(x, RAX, RBX, GR(rd));
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* PKH, SSAT/USAT, SEL, extends, REV (bits 24-23 = 01) */
static int arm_pack_sat(J *j, u32 op) {
    X *x = &j->x;
    int rd = (op >> 12) & 15, rn = (op >> 16) & 15, rm = op & 15;
    u32 o1 = (op >> 20) & 7, o2 = (op >> 5) & 7, amt = (op >> 7) & 31;
    if (rd == 15) return 0;
    u32 sel = o1 << 3 | o2;
    int pkh = o1 == 0 && !(o2 & 1), sat = (o1 & 2) && !(o2 & 1);
    if (!pkh && !sat) {
        switch (sel) {
        case 0x05: case 0x03: case 0x13: case 0x19: case 0x1B: case 0x1D: case 0x23:
        case 0x33: case 0x3B: case 0x3D: break;
        default: return 0;   /* SSAT16, USAT16, undefined */
        }
    }
    u8 *skip = cond_skip(j, op >> 28);
    if (pkh || sat) {
        ld_guest(j, RCX, rm);
        if (op & (1u << 6)) shift_ri(x, SH_SAR, RCX, amt ? amt : 31);
        else if (amt) shift_ri(x, SH_SHL, RCX, amt);
    }
    if (pkh) {
        ld_guest(j, RAX, rn);
        if (op & (1u << 6)) {   /* PKHTB */
            alu_ri(x, ALU_AND, RAX, 0xFFFF0000u);
            em_rr(x, 0, 0, 0x0FB7, 2, RCX, RCX);   /* movzx ecx, cx */
        } else {
            em_rr(x, 0, 0, 0x0FB7, 2, RAX, RAX);
            alu_ri(x, ALU_AND, RCX, 0xFFFF0000u);
        }
        alu_rr(x, ALU_OR, RAX, RCX);
    } else if (sat) {
        int bits = (int)((op >> 16) & 31);
        if (o1 & 4) {   /* USAT: 0 .. 2^bits - 1 */
            u32 hi = (u32)(((u64)1 << bits) - 1);
            test_rr(x, RCX, RCX);
            u8 *pos = jcc32(x, CC_NS);
            alu_rr(x, ALU_XOR, RCX, RCX);
            or_q(x);
            u8 *d1 = jmp32(x);
            patch(x, pos, x->p);
            alu_ri(x, ALU_CMP, RCX, hi);
            u8 *ok = jcc32(x, CC_BE);
            mov_ri(x, RCX, hi);
            or_q(x);
            patch(x, d1, x->p);
            patch(x, ok, x->p);
        } else if (bits + 1 < 32) {   /* SSAT: bits + 1 wide */
            u32 hi = (1u << bits) - 1, lo = 0u - (1u << bits);
            alu_ri(x, ALU_CMP, RCX, hi);
            u8 *le = jcc32(x, CC_LE);
            mov_ri(x, RCX, hi);
            or_q(x);
            u8 *d1 = jmp32(x);
            patch(x, le, x->p);
            alu_ri(x, ALU_CMP, RCX, lo);
            u8 *ge = jcc32(x, CC_GE);
            mov_ri(x, RCX, lo);
            or_q(x);
            patch(x, d1, x->p);
            patch(x, ge, x->p);
        }
        mov_rr(x, RAX, RCX);
    } else if (sel == 0x05) {   /* SEL */
        ld32(x, RDX, RBX, OFF(cpsr));
        shift_ri(x, SH_SHR, RDX, 16);
        alu_ri(x, ALU_AND, RDX, 15);
        em_rr(x, 0, 0, 0x69, 1, RDX, RDX);   /* imul edx, edx: GE bit i to bit 8i */
        b4(x, 0x00204081u);
        alu_ri(x, ALU_AND, RDX, 0x01010101u);
        em_rr(x, 0, 0, 0x69, 1, RDX, RDX);
        b4(x, 0xFF);
        ld_guest(j, RAX, rn);
        ld_guest(j, RCX, rm);
        alu_rr(x, ALU_XOR, RAX, RCX);
        alu_rr(x, ALU_AND, RAX, RDX);
        alu_rr(x, ALU_XOR, RAX, RCX);
    } else if (sel == 0x19 || sel == 0x1D || sel == 0x3D) {   /* REV, REV16, REVSH */
        ld_guest(j, RAX, rm);
        bswap(x, RAX);
        if (sel == 0x1D) shift_ri(x, SH_ROR, RAX, 16);
        if (sel == 0x3D) shift_ri(x, SH_SAR, RAX, 16);
    } else {   /* extends, with an add unless rn is the pc */
        u32 rot = ((op >> 10) & 3) * 8;
        ld_guest(j, RCX, rm);
        if (rot) shift_ri(x, SH_ROR, RCX, rot);
        if (sel == 0x03 || sel == 0x23) {   /* SXTB16, UXTB16: per halfword */
            movd_xr(x, 0, RCX);
            sse_sh(x, 0x71, 6, 0, 8);
            sse_sh(x, 0x71, sel == 0x03 ? 4 : 2, 0, 8);
            if (rn != 15) {
                em_mem(x, 0, 1, 0x0F6E, 2, 1, RBX, -1, 0, GR(rn));   /* movd xmm1, [rn] */
                sse(x, 0xFD, 0, 1);                                   /* paddw */
            }
            movd_rx(x, RAX, 0);
        } else {
            u32 ext = sel == 0x13 ? 0x0FBE : sel == 0x1B ? 0x0FBF : sel == 0x33 ? 0x0FB6 : 0x0FB7;
            em_rr(x, 0, 0, ext, 2, RAX, RCX);
            if (rn != 15) alu_rm(x, ALU_ADD, RAX, RBX, GR(rn));
        }
    }
    st32(x, RAX, RBX, GR(rd));
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* ── CP15 from user mode: the thread pointers and the barriers ── */

static int arm_cp15(J *j, u32 op) {
    X *x = &j->x;
    int load = (op >> 20) & 1, rd = (op >> 12) & 15;
    u32 crn = (op >> 16) & 15, crm = op & 15, op1 = (op >> 21) & 7, op2 = (op >> 5) & 7;
    if (op1 == 0 && crn == 7 && !load &&
        ((crm == 5 && op2 == 4) || (crm == 10 && (op2 == 4 || op2 == 5)))) {
        j->nnative++;   /* prefetch flush, DSB, DMB: nothing to do */
        return 1;
    }
    if (op1 != 0 || crn != 13 || crm != 0) return 0;
    if (!(op2 == 3 && load) && op2 != 2) return 0;
    if (load && rd == 15) return 0;
    u8 *skip = cond_skip(j, op >> 28);
    if (load) {
        ld32(x, RAX, RBX, op2 == 3 ? OFF(tls) : OFF(tpidrurw));
        st32(x, RAX, RBX, GR(rd));
    } else {
        ld_guest(j, RAX, rd);
        st32(x, RAX, RBX, OFF(tpidrurw));
    }
    patch(x, skip, x->p);
    j->nnative++;
    return 1;
}

/* ── VFP ──
 * The host's SSE does the arithmetic under the guest's rounding mode and flush-to-zero,
 * which vfp_host_enter loaded for the whole run, as the interpreter (vfp.c) does. What
 * x86 does differently from ARM is left to the interpreter: an operation goes the slow
 * way on a NaN result, a result of exactly the smallest normal (tininess), an underflow
 * in flush-to-zero mode, an out-of-range conversion, a short vector or a disabled VFP.
 * Nothing is written before every check has passed, so the slow way can redo all of it.
 * Each operation's exception flags go into FPSCR straight after it, as sync_flags does:
 * so the host's sticky flags only ever hold flags FPSCR already has, and taking them
 * again (here or in the interpreter) changes nothing. The way to the interpreter clears
 * what the host raised for the operation, which in flush-to-zero mode would otherwise
 * turn the interpreter's flags for it into the wrong ones. */

#define VS(n) (OFF(vfp) + 4 * (s32)(n))

static s32 vreg(int dbl, int n) { return dbl ? VS(2 * n) : VS(n); }

/* F3 (single) or F2 (double) 0F opc: reg, [rbx + disp]. w: a 64-bit integer operand */
static void sse_m(X *x, int dbl, u32 opc, int w, int reg, s32 disp) {
    b1(x, dbl ? 0xF2 : 0xF3);
    em_mem(x, w, 0, 0x0F00u | opc, 2, reg, RBX, -1, 0, disp);
}

static void sse_r(X *x, int dbl, u32 opc, int w, int reg, int rm) {
    b1(x, dbl ? 0xF2 : 0xF3);
    em_rr(x, w, 0, 0x0F00u | opc, 2, reg, rm);
}

/* movd/movq between an integer register and an xmm register */
static void movx_rx(X *x, int dbl, int r, int xr) { em_rr(x, dbl, 1, 0x0F7E, 2, xr, r); }
static void movx_xr(X *x, int dbl, int xr, int r) { em_rr(x, dbl, 1, 0x0F6E, 2, xr, r); }

static void ldv(X *x, int dbl, int r, s32 disp) { em_mem(x, dbl, 0, 0x8B, 1, r, RBX, -1, 0, disp); }
static void stv(X *x, int dbl, int r, s32 disp) { em_mem(x, dbl, 0, 0x89, 1, r, RBX, -1, 0, disp); }

static void sign_flip(X *x, int dbl, int r) {
    if (dbl) {
        em_rr(x, 1, 0, 0x0FBA, 2, 7, r);   /* btc r, 63 */
        b1(x, 63);
    } else {
        alu_ri(x, ALU_XOR, r, 0x80000000u);
    }
}

/* VFP enabled, and for data processing no short vector (FPSCR.LEN): once a block, while
 * nothing called since can have changed FPEXC or FPSCR. So that later instructions can
 * count on it, a failed check runs the instruction through the interpreter and ends the
 * block; and a check in a conditional instruction may not have run, so only an
 * unconditional one counts. */
static void vfp_guard(J *j, u32 op, int vec) {
    X *x = &j->x;
    int always = op >> 28 >= 0xE, on = !j->vfp_on, len = vec && !j->vec_off;
    if (!on && !len) return;
    slow *g = new_slow(j, op, 1);
    if (on) {
        bt_mi(x, RBX, OFF(fpexc), 30);
        slow_from(j, g, CC_NC);
        if (always) j->vfp_on = 1;
    }
    if (len) {
        em_mem(x, 0, 0, 0xF7, 1, 0, RBX, -1, 0, OFF(fpscr));   /* test [fpscr], LEN */
        b4(x, 0x70000);
        slow_from(j, g, CC_NZ);
        if (always) j->vec_off = 1;
    }
}

/* MXCSR to [rsp] (free between calls); uf: an underflow is possible, which in
 * flush-to-zero mode goes slow (the interpreter keeps a flushed result's flags apart) */
static void fp_flags_read(J *j, slow *s, int uf) {
    X *x = &j->x;
    em_mem(x, 0, 0, 0x0FAE, 2, 3, RSP, -1, 0, 0);   /* stmxcsr [rsp] */
    if (!uf) return;
    em_mem(x, 0, 0, 0xF6, 1, 0, RSP, -1, 0, 0);     /* test byte [rsp], UE */
    b1(x, 0x10);
    u8 *ok = jcc32(x, CC_Z);
    bt_mi(x, RBX, OFF(fpscr), 24);
    slow_from(j, s, CC_C);
    patch(x, ok, x->p);
}

/* the flags read into FPSCR: IE IOC, ZE DZC, OE OFC, UE UFC, PE IXC (DE has none) */
static void fp_flags_map(J *j) {
    X *x = &j->x;
    ld32(x, RAX, RSP, 0);
    mov_rr(x, RCX, RAX);
    alu_ri(x, ALU_AND, RCX, 1);
    shift_ri(x, SH_SHR, RAX, 1);
    alu_ri(x, ALU_AND, RAX, 0x1E);
    alu_rr(x, ALU_OR, RAX, RCX);
    em_mem(x, 0, 0, 0x09, 1, RAX, RBX, -1, 0, OFF(fpscr));   /* or [fpscr], eax */
}

/* the result in eax/rax: a NaN goes slow, and with tiny so does +-the smallest normal */
static void fp_check(J *j, slow *s, int dbl, int tiny) {
    X *x = &j->x;
    if (dbl) {
        em_mem(x, 1, 0, 0x8D, 1, RCX, RAX, RAX, 0, 0);   /* lea rcx, [rax + rax] */
        mov_ri64(x, RDX, 0xFFE0000000000000ull);
        em_rr(x, 1, 0, 0x39, 1, RDX, RCX);               /* cmp rcx, rdx */
        slow_from(j, s, CC_A);
        if (tiny) {
            mov_ri64(x, RDX, 0x0020000000000000ull);
            em_rr(x, 1, 0, 0x39, 1, RDX, RCX);
            slow_from(j, s, CC_Z);
        }
    } else {
        em_mem(x, 0, 0, 0x8D, 1, RCX, RAX, RAX, 0, 0);   /* lea ecx, [rax + rax] */
        alu_ri(x, ALU_CMP, RCX, 0xFF000000u);
        slow_from(j, s, CC_A);
        if (tiny) {
            alu_ri(x, ALU_CMP, RCX, 0x01000000u);
            slow_from(j, s, CC_Z);
        }
    }
}

static int vfp_end(J *j, slow *s, u8 *skip) {
    s->join = j->x.p;
    patch(&j->x, skip, j->x.p);
    j->nnative++;
    return 1;
}

/* FLDS/FSTS/FLDD/FSTD, FLDM/FSTM */
static int arm_vfp_ldst(J *j, u32 op) {
    X *x = &j->x;
    int dbl = (op >> 8) & 1;
    int P = (op >> 24) & 1, U = (op >> 23) & 1, W = (op >> 21) & 1, L = (op >> 20) & 1;
    int rn = (op >> 16) & 15;
    u32 imm = op & 0xFF, D = (op >> 22) & 1, Fd = (op >> 12) & 15;
    if (dbl && D) return 0;
    int first = dbl ? (int)Fd * 2 : (int)(Fd << 1 | D);
    u32 words;
    s32 at, wb = 0;   /* the address and the written-back base, from the base */
    if (P && !W) {
        words = dbl ? 2 : 1;
        at = U ? (s32)(imm * 4) : -(s32)(imm * 4);
    } else {
        if (P == U) return 0;
        words = dbl ? imm & ~1u : imm;
        if (words == 0 || first + (int)words > 32) return 0;
        at = P ? -(s32)(imm * 4) : 0;
        wb = W && rn != 15;
    }
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, 0);
    vfp_guard(j, op, 0);
    if (rn == 15) {
        mov_ri(x, RAX, ((j->pc + 8) & ~3u) + (u32)at);
    } else {
        ld_guest(j, RAX, rn);
        if (wb) lea32(x, R10, RAX, U ? (s32)(imm * 4) : -(s32)(imm * 4));
        if (at) lea32(x, RAX, RAX, at);
    }
    fast_addr(j, s, !L, words * 4);
    for (u32 i = 0; i < words;) {
        int two = words - i >= 2;
        s32 host = (s32)(4 * i), reg = VS(first + (int)i);
        if (L) {
            em_mem(x, two, 0, 0x8B, 1, R11, RCX, RDX, 0, host);
            stv(x, two, R11, reg);
        } else {
            ldv(x, two, R11, reg);
            em_mem(x, two, 0, 0x89, 1, R11, RCX, RDX, 0, host);
        }
        i += two ? 2 : 1;
    }
    /* VFP stores leave the exclusive monitor alone, as in vfp.c (ARMv6 lets either be) */
    if (wb) st32(x, R10, RBX, GR(rn));
    return vfp_end(j, s, skip);
}

/* FMDRR/FMRRD, FMSRR/FMRRS */
static int arm_vfp_two_reg(J *j, u32 op) {
    X *x = &j->x;
    int dbl = (op >> 8) & 1, L = (op >> 20) & 1;
    int rt = (op >> 12) & 15, rt2 = (op >> 16) & 15;
    u32 Fm = op & 15, M = (op >> 5) & 1;
    if ((op & 0xD0) != 0x10 || rt == 15 || rt2 == 15) return 0;
    if (dbl && M) return 0;
    int lo = dbl ? (int)Fm * 2 : (int)(Fm << 1 | M);
    if (lo == 31) return 0;
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, 0);
    vfp_guard(j, op, 0);
    if (L) {
        ld32(x, RAX, RBX, VS(lo));
        ld32(x, RCX, RBX, VS(lo + 1));
        st32(x, RAX, RBX, GR(rt));
        st32(x, RCX, RBX, GR(rt2));
    } else {
        ld32(x, RAX, RBX, GR(rt));
        ld32(x, RCX, RBX, GR(rt2));
        st32(x, RAX, RBX, VS(lo));
        st32(x, RCX, RBX, VS(lo + 1));
    }
    return vfp_end(j, s, skip);
}

/* FMSR/FMRS, FMDLR/FMRDL/FMDHR/FMRDH, FMRX FPSCR, FMSTAT (FMXR and FPEXC are called) */
static int arm_vfp_xfer(J *j, u32 op) {
    X *x = &j->x;
    int dbl = (op >> 8) & 1, L = (op >> 20) & 1, rd = (op >> 12) & 15;
    u32 opc = (op >> 21) & 7, Fn = (op >> 16) & 15, N = (op >> 7) & 1;
    int reg = -1;
    if (!dbl && opc == 7) {
        if (!L || Fn != 1) return 0;
    } else if (!dbl && opc == 0) {
        reg = (int)(Fn << 1 | N);
    } else if (dbl && opc <= 1 && !N) {
        reg = (int)(Fn * 2 + opc);
    } else {
        return 0;
    }
    if (reg >= 0 && L && rd == 15) return 0;
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, 0);
    vfp_guard(j, op, 0);
    if (reg < 0) {   /* FMRX FPSCR: every flag so far is in it already */
        ld32(x, RAX, RBX, OFF(fpscr));
        if (rd == 15) {   /* FMSTAT */
            alu_ri(x, ALU_AND, RAX, 0xF0000000u);
            ld32(x, RCX, RBX, OFF(cpsr));
            alu_ri(x, ALU_AND, RCX, 0x0FFFFFFFu);
            alu_rr(x, ALU_OR, RCX, RAX);
            st32(x, RCX, RBX, OFF(cpsr));
        } else {
            st32(x, RAX, RBX, GR(rd));
        }
    } else if (L) {
        ld32(x, RAX, RBX, VS(reg));
        st32(x, RAX, RBX, GR(rd));
    } else {
        ld_guest(j, RAX, rd);
        st32(x, RAX, RBX, VS(reg));
    }
    return vfp_end(j, s, skip);
}

/* compares and conversions */
static int vfp_scalar(J *j, u32 op, u32 ext, int dbl) {
    X *x = &j->x;
    u32 Fd = (op >> 12) & 15, Fm = op & 15, D = (op >> 22) & 1, M = (op >> 5) & 1;
    int sd = (int)(Fd << 1 | D), sm = (int)(Fm << 1 | M);
    switch (ext) {
    case 0x08: case 0x09: case 0x0A: case 0x0B:
        if (dbl && (D || (!(ext & 2) && M))) return 0;
        break;
    case 0x0F:
        if (dbl ? M : D) return 0;
        break;
    case 0x10: case 0x11:
        if (dbl && D) return 0;
        break;
    case 0x18: case 0x19: case 0x1A: case 0x1B:
        if (dbl && M) return 0;
        break;
    default:
        return 0;
    }
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, 0);
    s->fpclear = 1;
    vfp_guard(j, op, 0);
    s32 dd = dbl ? VS(2 * Fd) : VS(sd), mm = dbl ? VS(2 * Fm) : VS(sm);
    if (ext <= 0x0B) {   /* FCMP{E}{Z}: unordered goes slow; NZCV = 0110 eq, 1000 lt, 0010 gt */
        sse_m(x, dbl, 0x10, 0, 0, dd);
        if (ext & 2) {
            sse(x, 0xEF, 1, 1);                        /* pxor xmm1, xmm1 */
            em_rr(x, 0, dbl, 0x0F2E, 2, 0, 1);         /* ucomis xmm0, xmm1 */
        } else {
            em_mem(x, 0, dbl, 0x0F2E, 2, 0, RBX, -1, 0, mm);
        }
        slow_from(j, s, CC_P);
        setcc(x, CC_C, RCX);
        setcc(x, CC_Z, RDX);
        movzx8(x, RCX, RCX);
        movzx8(x, RDX, RDX);
        em_mem(x, 0, 0, 0x8D, 1, RAX, RCX, RCX, 1, 0);   /* lea eax, [rcx + rcx*2] */
        alu_rr(x, ALU_ADD, RAX, RAX);
        em_mem(x, 0, 0, 0x8D, 1, RAX, RAX, RDX, 2, 2);   /* lea eax, [rax + rdx*4 + 2] */
        shift_ri(x, SH_SHL, RAX, 28);
        ld32(x, RCX, RBX, OFF(fpscr));
        alu_ri(x, ALU_AND, RCX, 0x0FFFFFFFu);
        alu_rr(x, ALU_OR, RCX, RAX);
        st32(x, RCX, RBX, OFF(fpscr));
    } else if (ext == 0x0F) {
        if (dbl) {   /* FCVTSD: double to single */
            sse_m(x, 1, 0x5A, 0, 0, mm);
            fp_flags_read(j, s, 1);
            movx_rx(x, 0, RAX, 0);
            fp_check(j, s, 0, 1);
            st32(x, RAX, RBX, VS(sd));
            fp_flags_map(j);
        } else {     /* FCVTDS: single to double, exact */
            sse_m(x, 0, 0x5A, 0, 0, mm);
            movx_rx(x, 1, RAX, 0);
            fp_check(j, s, 1, 0);
            st64(x, RAX, RBX, VS(2 * Fd));
        }
    } else if (ext <= 0x11) {   /* FUITO, FSITO */
        if (ext & 1) {
            sse_m(x, dbl, 0x2A, 0, 0, VS(sm));            /* cvtsi2s xmm0, dword [Sm] */
        } else {
            ld32(x, RAX, RBX, VS(sm));
            sse_r(x, dbl, 0x2A, 1, 0, RAX);               /* cvtsi2s xmm0, rax */
        }
        movx_rx(x, dbl, RAX, 0);
        if (dbl) {   /* exact */
            st64(x, RAX, RBX, VS(2 * Fd));
        } else {
            fp_flags_read(j, s, 0);
            st32(x, RAX, RBX, VS(sd));
            fp_flags_map(j);
        }
    } else {   /* FTOUI, FTOUIZ, FTOSI, FTOSIZ: out of range (and NaN) goes slow */
        sse_m(x, dbl, (ext & 1) ? 0x2C : 0x2D, 1, RAX, mm);   /* cvt(t)s2si rax */
        if (ext & 2) {
            em_rr(x, 1, 0, 0x63, 1, RCX, RAX);           /* movsxd rcx, eax */
            em_rr(x, 1, 0, 0x39, 1, RAX, RCX);           /* cmp rcx, rax */
            slow_from(j, s, CC_NZ);
        } else {
            mov_rr64(x, RCX, RAX);
            shift64_ri(x, SH_SHR, RCX, 32);
            slow_from(j, s, CC_NZ);
        }
        fp_flags_read(j, s, 0);
        st32(x, RAX, RBX, VS(sd));
        fp_flags_map(j);
    }
    return vfp_end(j, s, skip);
}

/* data processing: FMAC FNMAC FMSC FNMSC FMUL FNMUL FADD FSUB FDIV, FCPY FABS FNEG FSQRT */
static int arm_vfp_cdp(J *j, u32 op) {
    X *x = &j->x;
    int dbl = (op >> 8) & 1;
    u32 opc = ((op >> 20) & 8) | ((op >> 19) & 4) | ((op >> 19) & 2) | ((op >> 6) & 1);
    u32 Fd = (op >> 12) & 15, Fn = (op >> 16) & 15, Fm = op & 15;
    u32 D = (op >> 22) & 1, N = (op >> 7) & 1, M = (op >> 5) & 1;
    u32 ext = Fn << 1 | N;
    if (opc == 0xF && ext > 3) return vfp_scalar(j, op, ext, dbl);
    if (opc > 8 && opc != 0xF) return 0;
    if (dbl && (D || M || (opc != 0xF && N))) return 0;
    int d = dbl ? (int)Fd : (int)(Fd << 1 | D);
    int n = dbl ? (int)Fn : (int)(Fn << 1 | N);
    int m = dbl ? (int)Fm : (int)(Fm << 1 | M);
    s32 dd = vreg(dbl, d), nn = vreg(dbl, n), mm = vreg(dbl, m);
    u8 *skip = cond_skip(j, op >> 28);
    slow *s = new_slow(j, op, 0);
    s->fpclear = 1;
    vfp_guard(j, op, d >= (dbl ? 4 : 8));

    if (opc == 0xF) {
        if (ext == 3) {   /* FSQRT */
            sse_m(x, dbl, 0x51, 0, 0, mm);
            fp_flags_read(j, s, 1);
            movx_rx(x, dbl, RAX, 0);
            fp_check(j, s, dbl, 0);
            stv(x, dbl, RAX, dd);
            fp_flags_map(j);
        } else {          /* FCPY, FABS, FNEG: bits only */
            ldv(x, dbl, RAX, mm);
            if (ext == 1) {
                if (dbl) {
                    em_rr(x, 1, 0, 0x0FBA, 2, 6, RAX);   /* btr rax, 63 */
                    b1(x, 63);
                } else {
                    alu_ri(x, ALU_AND, RAX, 0x7FFFFFFFu);
                }
            } else if (ext == 2) {
                sign_flip(x, dbl, RAX);
            }
            stv(x, dbl, RAX, dd);
        }
        return vfp_end(j, s, skip);
    }

    static const u8 arith[9] = {0x59, 0x59, 0x59, 0x59, 0x59, 0x59, 0x58, 0x5C, 0x5E};
    sse_m(x, dbl, 0x10, 0, 0, nn);            /* movs xmm0, [n] */
    sse_m(x, dbl, arith[opc], 0, 0, mm);      /* op xmm0, [m] */
    if (opc <= 3) {   /* multiply-accumulate: the product is checked like any result */
        movx_rx(x, dbl, RAX, 0);
        fp_check(j, s, dbl, 1);
        if (opc & 1) {
            sign_flip(x, dbl, RAX);
            movx_xr(x, dbl, 0, RAX);
        }
        if (opc & 2) {
            ldv(x, dbl, RAX, dd);
            sign_flip(x, dbl, RAX);
            movx_xr(x, dbl, 1, RAX);
        } else {
            sse_m(x, dbl, 0x10, 0, 1, dd);    /* movs xmm1, [d] */
        }
        sse_r(x, dbl, 0x58, 0, 1, 0);         /* adds xmm1, xmm0 */
        fp_flags_read(j, s, 1);
        movx_rx(x, dbl, RAX, 1);
    } else {
        fp_flags_read(j, s, 1);
        movx_rx(x, dbl, RAX, 0);
    }
    fp_check(j, s, dbl, 1);
    if (opc == 5) sign_flip(x, dbl, RAX);     /* FNMUL */
    stv(x, dbl, RAX, dd);
    fp_flags_map(j);
    return vfp_end(j, s, skip);
}

/* ── what ends a block ── */

static int arm_ends_block(u32 op) {
    u32 b74 = (op >> 4) & 15;
    int rn = (op >> 16) & 15, rd = (op >> 12) & 15;
    int P = (op >> 24) & 1, W = (op >> 21) & 1, L = (op >> 20) & 1;
    if (op >> 28 == 0xF) {
        if ((op & 0x0E000000u) == 0x0A000000u) return 1;   /* BLX imm */
        if ((op & 0x0D70F000u) == 0x0550F000u && !((op & 0x02000010u) == 0x02000010u))
            return 0;                                       /* PLD */
        if (op == 0xF57FF01Fu) return 0;                    /* CLREX */
        if ((op & 0x0FF10020u) == 0x01000000u) return 0;    /* CPS */
        return 1;
    }
    switch ((op >> 25) & 7) {
    case 0:
        if ((b74 & 9) == 9) {
            if ((b74 & 6) == 0) return 0;   /* multiplies, swaps, exclusives */
            if (L) return rd == 15 || ((!P || W) && rn == 15);
            if ((b74 & 6) != 2 && (rd & 14) == 14) return 1;   /* LDRD to r15 */
            return (!P || W) && rn == 15;
        }
        if ((op & 0x01900000u) == 0x01000000u) {   /* misc space */
            u32 sub = (op >> 21) & 3;
            if (b74 & 8) return 0;
            switch (b74 & 7) {
            case 0: case 5: return 0;
            case 1: return sub != 3;   /* BX (CLZ is 3) */
            default: return 1;         /* BXJ, BLX, BKPT, undefined */
            }
        }
        return rd == 15 && !(((op >> 21) & 15) >= 8 && ((op >> 21) & 15) <= 11);
    case 1:
        if ((op & 0x01B00000u) == 0x01000000u) return 1;   /* undefined */
        if ((op & 0x01B00000u) == 0x01200000u) return 0;   /* MSR, hints */
        return rd == 15 && !(((op >> 21) & 15) >= 8 && ((op >> 21) & 15) <= 11);
    case 2:
    case 3:
        if (((op >> 25) & 7) == 3 && (b74 & 1)) return 0;   /* media */
        return (L && rd == 15) || ((!P || W) && rn == 15);
    case 4:
        return (L && (op & 0x8000)) || (W && rn == 15);
    case 5:
        return 1;
    case 6:
        return 0;
    default:
        return (op >> 24) & 1;   /* SVC */
    }
}

static int thumb_ends_block(u32 op) {
    switch (op >> 13) {
    case 2:
        if ((op >> 10) == 0x11) {
            u32 o = (op >> 8) & 3, rd = (op & 7) | ((op >> 4) & 8);
            return o == 3 || (o != 1 && rd == 15);
        }
        return 0;
    case 5:
        if (op & 0x1000) {
            u32 sub = (op >> 8) & 15;
            return sub == 0xD || sub == 0xE;   /* POP {.., pc}, BKPT */
        }
        return 0;
    case 6:
        return (op >> 12) & 1;   /* conditional branch, SVC, undefined */
    case 7:
        return ((op >> 11) & 3) != 2;   /* B, BL/BLX suffix (the prefix only sets lr) */
    default:
        return 0;
    }
}

static int arm_native(J *j, u32 op) {
    if (op >> 28 == 0xF) {
        if ((op & 0x0D70F000u) == 0x0550F000u && !((op & 0x02000010u) == 0x02000010u)) {
            j->nnative++;   /* PLD */
            return 1;
        }
        if (op == 0xF57FF01Fu) {   /* CLREX */
            st_imm(&j->x, RBX, OFF(excl_valid), 0);
            j->nnative++;
            return 1;
        }
        return 0;
    }
    u32 b74 = (op >> 4) & 15;
    switch ((op >> 25) & 7) {
    case 0:
        if ((b74 & 9) == 9) {
            if ((b74 & 6) == 0) {
                u32 hi = (op >> 20) & 0x1F;
                if (hi < 0x10) return arm_mul(j, op);
                if (hi >= 0x18 && b74 == 9) return arm_excl(j, op);
                return 0;
            }
            return arm_hdt(j, op);
        }
        if ((op & 0x01900000u) == 0x01000000u) return arm_misc(j, op);
        return arm_dp(j, op);
    case 1:
        if ((op & 0x01B00000u) == 0x01000000u) return 0;
        if ((op & 0x01B00000u) == 0x01200000u) return arm_msr_imm(j, op);
        return arm_dp(j, op);
    case 2:
        return arm_sdt(j, op);
    case 3:
        if (b74 & 1) {
            switch ((op >> 23) & 3) {
            case 0: return arm_parallel(j, op);
            case 1: return arm_pack_sat(j, op);
            default: return 0;
            }
        }
        return arm_sdt(j, op);
    case 4:
        return arm_bdt(j, op);
    case 5:
        return arm_branch(j, op);
    case 6:
        if (((op >> 8) & 14) != 10) return 0;
        return ((op >> 21) & 15) == 2 ? arm_vfp_two_reg(j, op) : arm_vfp_ldst(j, op);
    case 7:
        if ((op >> 24) & 1) return 0;
        if ((op & 0x10) && ((op >> 8) & 15) == 15) return arm_cp15(j, op);
        if (((op >> 8) & 14) == 10) return (op & 0x10) ? arm_vfp_xfer(j, op) : arm_vfp_cdp(j, op);
        return 0;
    default:
        return 0;
    }
}

static int native_off(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("SPARK_N3DS_JIT_NATIVE");
        v = e && e[0] == '0';
    }
    return v;
}

/* Compiles the block at pc into the code buffer; NULL if it didn't fit */
static jit_block *compile(arm11 *c, arm11_jit *jt, u32 pc, int thumb, const u8 *host) {
    J *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    j->c = c;
    j->j = jt;
    j->thumb = thumb;
    j->x.start = j->x.p = jt->rw + jt->used;
    j->x.end = jt->rw + jt->size;
    X *x = &j->x;

    b1(x, 0x53);                                          /* push rbx */
    b1(x, 0x48); b1(x, 0x83); b1(x, 0xEC); b1(x, 0x20);   /* sub rsp, 32 */
    mov_rr64(x, RBX, ARG0);
    u8 *body = x->p;
    st_imm(x, RBX, OFF(branched), 0);

    u32 n = 0, a = pc;
    int ended = 0;
    while (n < MAX_INSNS && !ended && !x->bad) {
        u32 op;
        j->pc = a;
        if (thumb) {
            u16 h;
            memcpy(&h, host + (a & 0xFFF), 2);
            op = h;
            j->next = a + 2;
            ended = thumb_ends_block(op);
            emit_called(j, op, ended);
        } else {
            memcpy(&op, host + (a & 0xFFF), 4);
            j->next = a + 4;
            ended = arm_ends_block(op);
            u32 before = j->pend;
            if (!native_off() && arm_native(j, op)) j->pend = before + 1;
            else emit_called(j, op, ended);
        }
        n++;
        a = j->next;
        if ((a & 0xFFF) == 0) break;   /* the page ends */
    }
    /* falling off the end */
    u32 page = pc >> ARM_PAGE_BITS;
    u8 *link = NULL;
    if (!x->bad) {
        link_exit(j, a, j->pend);
        for (int i = 0; i < j->nslow; i++) emit_slow(j, &j->slows[i]);
        if (j->nexit1) {
            for (int i = 0; i < j->nexit1; i++) patch(x, j->exit1[i], x->p);
            leave(j, 1);
        }
        /* The link entry: another block jumps here with its frame set up, rdx = its jump.
         * It may run only if the slice has room for all of it and the page still holds
         * the code it was compiled from; if not, back to the dispatcher (which links the
         * jump again to whatever it finds). */
        link = x->p;
        ld64(x, RAX, RBX, OFF(ticks));
        b1(x, 0x48); b1(x, 0x05); b4(x, n);                       /* add rax, n */
        em_mem(x, 1, 0, 0x3B, 1, RAX, RBX, -1, 0, OFF(jit_end));  /* cmp rax, [jit_end] */
        u8 *f1 = jcc32(x, CC_A);
        ld64(x, RAX, RBX, OFF(pt));
        ld64(x, RAX, RAX, (s32)(page * 8));
        mov_ri64(x, RCX, (u64)(uintptr_t)host);
        em_rr(x, 1, 0, 0x39, 1, RCX, RAX);                         /* cmp rax, rcx */
        u8 *f2 = jcc32(x, CC_NZ);
        mov_ri64(x, RAX, (u64)(uintptr_t)&jt->gen[page]);
        alu_mi(x, 0, ALU_CMP, RAX, 0, jt->gen[page]);
        u8 *f3 = jcc32(x, CC_NZ);
        patch(x, jmp32(x), body);
        patch(x, f1, x->p);
        patch(x, f2, x->p);
        patch(x, f3, x->p);
        st64(x, RDX, RBX, OFF(jit_link));
        epilogue(x);
    }
    if (x->bad || jt->nblocks >= MAX_BLOCKS) {
        free(j);
        return NULL;
    }
    size_t len = (size_t)(x->p - x->start);
    jit_block *b = &jt->blocks[jt->nblocks++];
    b->fn = (void (*)(arm11 *))(void *)(jt->rx + jt->used);
    b->host = host;
    b->key = pc | (u32)thumb;
    b->n = n;
    b->gen = jt->gen[page];
    b->link = jt->rx + (link - jt->rw);
    exec_sync(jt, jt->rx + jt->used, len);
    jt->used = (jt->used + len + 15) & ~(size_t)15;
    if (jt->copies) {
        memcpy(jt->copies + (size_t)(b - jt->blocks) * MAX_INSNS * 4, host + (pc & 0xFFF), a - pc);
    }
    if (!(c->code_pages[page] & 1)) {   /* from now on, writes there go to the hook */
        c->code_pages[page] |= 1;
        c->wpt[page] = NULL;
    }
    jt->stat_blocks++;
    jt->stat_native += j->nnative;
    jt->stat_called += j->ncalled;
    free(j);
    return b;
}

/* ───────────────────────── cache ───────────────────────── */

static inline u32 slot_of(u32 key) { return (key * 0x9E3779B1u) >> (32 - TABLE_BITS); }

static u32 block_bytes(const jit_block *b) { return b->n * ((b->key & 1) ? 2 : 4); }

static int stats_on(void) {
    const char *e = getenv("SPARK_N3DS_JIT_STATS");
    return e && e[0] == '1';
}

arm11_jit *jit_new(void) {
    arm11_jit *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    j->blocks = calloc(MAX_BLOCKS, sizeof *j->blocks);
    j->table = calloc((size_t)1 << TABLE_BITS, sizeof *j->table);
    j->gen = calloc(ARM_PAGES, sizeof *j->gen);
    j->fast = calloc((size_t)1 << FAST_BITS, sizeof *j->fast);
    if (!j->blocks || !j->table || !j->gen || !j->fast || exec_alloc(j)) {
        jit_free(j);
        return NULL;
    }
    for (u32 i = 0; i < 1u << FAST_BITS; i++) j->fast[i].key = FAST_NONE;
    return j;
}

int jit_set_verify(arm11_jit *j, int on) {
    if (!j) return 0;
    if (on && !j->copies) {
        j->copies = malloc((size_t)MAX_BLOCKS * MAX_INSNS * 4);
        if (!j->copies) return 0;
        jit_clear(j);   /* blocks from before have no copies */
    } else if (!on && j->copies) {
        free(j->copies);
        j->copies = NULL;
    }
    j->verify = on && j->copies;
    return j->verify;
}

void jit_free(arm11_jit *j) {
    if (!j) return;
    if (stats_on())
        fprintf(stderr, "n3ds jit: %llu blocks, %llu native + %llu called instructions, "
                "%llu flushes, %llu stale, %llu code writes, %llu links, %llu KB code now\n",
                (unsigned long long)j->stat_blocks, (unsigned long long)j->stat_native,
                (unsigned long long)j->stat_called, (unsigned long long)j->stat_flushes,
                (unsigned long long)j->stat_stale, (unsigned long long)j->stat_written,
                (unsigned long long)j->stat_linked,
                (unsigned long long)(j->used >> 10));
    exec_free(j);
    free(j->gen);
    free(j->fast);
    free(j->blocks);
    free(j->table);
    free(j->copies);
    free(j);
}

void jit_clear(arm11_jit *j) {
    if (!j) return;
    j->used = 0;
    j->nblocks = 0;
    memset(j->table, 0, ((size_t)1 << TABLE_BITS) * sizeof *j->table);
    for (u32 i = 0; i < 1u << FAST_BITS; i++) j->fast[i].key = FAST_NONE;
    j->stat_flushes++;
}

void jit_page_written(arm11_jit *j, u32 page) {
    j->gen[page]++;
    j->stat_written++;
}

/* Points the jump a block left through (link_exit) at b's link entry */
static const jit_block *linked(arm11_jit *j, u8 *site, const jit_block *b) {
    if (site && b && j->stat_flushes == j->seen_flushes) {
        s32 rel = (s32)(b->link - (site + 4));
        memcpy(j->rw + (site - j->rx), &rel, 4);
        exec_sync(j, site, 4);
        j->stat_linked++;
    }
    if (b && !j->verify && b->key != FAST_NONE) {
        fast_entry *f = &j->fast[(b->key * 0x9E3779B1u) >> (32 - FAST_BITS)];
        f->key = b->key;
        f->link = b->link;
    }
    j->seen_flushes = j->stat_flushes;
    return b;
}

static const jit_block *lookup(arm11 *c, u32 pc, int thumb);

const jit_block *jit_find(arm11 *c, u32 pc, int thumb) {
    /* a block left through a jump to pc since the last call: link it to pc's block,
     * unless the code was flushed meanwhile (the jump may be gone) */
    u8 *site = c->jit_link;
    c->jit_link = NULL;
    arm11_jit *j = c->jit;
    if (j->stat_flushes != j->seen_flushes) site = NULL;
    return linked(j, site, lookup(c, pc, thumb));
}

static const jit_block *lookup(arm11 *c, u32 pc, int thumb) {
    arm11_jit *j = c->jit;
    u32 page = pc >> ARM_PAGE_BITS;
    const u8 *host = c->pt[page];
    if (!host) return NULL;   /* MMIO or a page the GPU is still writing: interpret */
    u32 key = pc | (u32)thumb, mask = (1u << TABLE_BITS) - 1;
    u32 h = slot_of(key);
    for (;;) {
        u32 i = j->table[h];
        if (!i) break;
        jit_block *b = &j->blocks[i - 1];
        if (b->key == key) {
            if (b->host == host && b->gen == j->gen[page] &&
                (!j->verify ||
                 !memcmp(j->copies + (size_t)(i - 1) * MAX_INSNS * 4, host + (pc & 0xFFF),
                         block_bytes(b))))
                return b;
            j->stat_stale++;
            break;   /* recompile into this slot */
        }
        h = (h + 1) & mask;
    }
    if (c->code_pages[page] >= 2 * REWRITES_MAX) return NULL;   /* keeps changing */
    if (j->nblocks >= MAX_BLOCKS || j->used + BLOCK_ROOM > j->size) {
        jit_clear(j);
        h = slot_of(key);
    }
    jit_block *b = compile(c, j, pc, thumb, host);
    if (!b) return NULL;
    j->table[h] = (u32)(b - j->blocks) + 1;
    return b;
}

#else /* no JIT for this host: the interpreter does everything */

arm11_jit *jit_new(void) { return NULL; }
void jit_free(arm11_jit *j) { (void)j; }
void jit_clear(arm11_jit *j) { (void)j; }
int jit_set_verify(arm11_jit *j, int on) { (void)j; (void)on; return 0; }
void jit_page_written(arm11_jit *j, u32 page) { (void)j; (void)page; }
const jit_block *jit_find(arm11 *c, u32 pc, int thumb) {
    (void)c; (void)pc; (void)thumb;
    return NULL;
}

#endif
