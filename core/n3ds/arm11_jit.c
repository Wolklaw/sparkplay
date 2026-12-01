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
    u8 *from[4];
    int nfrom;
    u32 op;
    arm11_op fn;
    u32 pc, next, r15;
    u32 pend;
    int term;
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
    if (s->nfrom < 4) s->from[s->nfrom++] = at;
    else j->x.bad = 1;
}

static void emit_slow(J *j, slow *s) {
    X *x = &j->x;
    for (int i = 0; i < s->nfrom; i++) patch(x, s->from[i], x->p);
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

/* A load to the pc, value in reg (not RCX): interworking branch, then leave. The target
 * is looked up in the fast table on the way out; a hit jumps into its block's link entry
 * (rdx = 0: nothing to link), a miss returns to the dispatcher. */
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

/* ── ARM data processing ── */

static int arm_dp(J *j, u32 op) {
    X *x = &j->x;
    int imm = (op >> 25) & 1;
    if (!imm && (op & 0x10)) return 0;   /* register-shifted register: interpreter */
    int opc = (op >> 21) & 15, s = (op >> 20) & 1, rn = (op >> 16) & 15, rd = (op >> 12) & 15;
    int cmp = opc >= 8 && opc <= 11;
    if (cmp && !s) return 0;
    if (rd == 15 && !cmp) return 0;
    int logical = opc <= 1 || opc == 8 || opc == 9 || opc >= 12;
    int need_c = s && logical;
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
        ld_guest(j, RCX, rm);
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
    case 0x0: case 0x8: ld_guest(j, RAX, rn); alu_rr(x, ALU_AND, RAX, RCX); break;
    case 0x1: case 0x9: ld_guest(j, RAX, rn); alu_rr(x, ALU_XOR, RAX, RCX); break;
    case 0x2: case 0xA: ld_guest(j, RAX, rn); alu_rr(x, ALU_SUB, RAX, RCX); sub_like = 1; break;
    case 0x3:
        mov_rr(x, RAX, RCX);
        if (rn == 15) alu_ri(x, ALU_SUB, RAX, j->pc + 8);
        else alu_rm(x, ALU_SUB, RAX, RBX, GR(rn));
        sub_like = 1;
        break;
    case 0x4: case 0xB: ld_guest(j, RAX, rn); alu_rr(x, ALU_ADD, RAX, RCX); break;
    case 0x5:
        ld_guest(j, RAX, rn);
        bt_mi(x, RBX, OFF(cpsr), 29);
        alu_rr(x, ALU_ADC, RAX, RCX);
        break;
    case 0x6:
        ld_guest(j, RAX, rn);
        bt_mi(x, RBX, OFF(cpsr), 29);
        b1(x, 0xF5);   /* cmc: x86 borrows on CF, ARM on !C */
        alu_rr(x, ALU_SBB, RAX, RCX);
        sub_like = 1;
        break;
    case 0x7:
        mov_rr(x, RAX, RCX);
        ld_guest(j, RDX, rn);
        bt_mi(x, RBX, OFF(cpsr), 29);
        b1(x, 0xF5);
        alu_rr(x, ALU_SBB, RAX, RDX);
        sub_like = 1;
        break;
    case 0xC: ld_guest(j, RAX, rn); alu_rr(x, ALU_OR, RAX, RCX); break;
    case 0xD: mov_rr(x, RAX, RCX); break;
    case 0xE: not_r(x, RCX); ld_guest(j, RAX, rn); alu_rr(x, ALU_AND, RAX, RCX); break;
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
    if (!cmp) st32(x, RAX, RBX, GR(rd));
    patch(x, skip, x->p);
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
    if (op >> 28 == 0xF) return 0;
    u32 b74 = (op >> 4) & 15;
    switch ((op >> 25) & 7) {
    case 0:
        if ((b74 & 9) == 9) {
            if ((b74 & 6) == 0) {
                if (((op >> 20) & 0x1F) < 0x10) return arm_mul(j, op);
                return 0;
            }
            return arm_hdt(j, op);
        }
        if ((op & 0x01900000u) == 0x01000000u) {
            if ((op & 0x0FF000D0u) == 0x01200010u) return arm_bx(j, op);   /* BX, BLX */
            return 0;
        }
        return arm_dp(j, op);
    case 1:
        if ((op & 0x01900000u) == 0x01000000u) return 0;
        return arm_dp(j, op);
    case 2:
        return arm_sdt(j, op);
    case 3:
        if (b74 & 1) return 0;
        return arm_sdt(j, op);
    case 4:
        return arm_bdt(j, op);
    case 5:
        return arm_branch(j, op);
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
