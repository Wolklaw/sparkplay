/* Spark Play 3DS core: the ARM11 MPCore CPU (ARMv6K, ARM + Thumb, VFPv2).
 *
 * Games run in user mode only: the kernel is high-level emulated in C, so there are no
 * banked registers, no privileged modes and no MMU here. SVC calls the svc hook, and
 * undefined instructions call the undef hook. Memory is a 4 KB page table of host pointers
 * (pt[addr >> 12]). A NULL page goes to the read/write hooks, which are used for MMIO and
 * for faults.
 *
 * Written from ARM's public architecture documentation; no code from other emulators. */
#ifndef N3DS_ARM11_H
#define N3DS_ARM11_H

#include <stdint.h>
#include <stddef.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

#define ARM_PAGE_BITS 12
#define ARM_PAGES (1u << (32 - ARM_PAGE_BITS))

/* CPSR bits a user-mode program can see */
#define PSR_N 0x80000000u
#define PSR_Z 0x40000000u
#define PSR_C 0x20000000u
#define PSR_V 0x10000000u
#define PSR_Q 0x08000000u
#define PSR_GE 0x000F0000u
#define PSR_E 0x00000200u
#define PSR_T 0x00000020u
#define PSR_USR 0x10u

typedef struct arm11 arm11;

typedef struct {
    u32 (*read)(void *user, u32 addr, int bytes);            /* bytes = 1, 2 or 4 */
    void (*write)(void *user, u32 addr, u32 value, int bytes);
    void (*svc)(void *user, arm11 *cpu, u32 imm);            /* imm = the SVC's 24-bit field */
    void (*undef)(void *user, arm11 *cpu, u32 addr, u32 op); /* stop the CPU or skip it */
    void (*bkpt)(void *user, arm11 *cpu, u32 addr);
} arm11_hooks;

struct arm11 {
    u32 r[16];        /* r[15] is valid only while an instruction runs (address + 8 / + 4) */
    u32 pc;           /* next instruction */
    u32 cpsr;         /* N Z C V Q GE T, mode bits always USR */
    int branched;

    /* VFP: 32 single registers, which pair up as 16 doubles (d[n] = s[2n], s[2n+1]) */
    union {
        u32 s[32];
        u64 d[16];
    } vfp;
    u32 fpscr, fpexc;

    u32 tls;          /* CP15 c13 c0 3 (read-only in user mode, set by the kernel) */
    u32 tpidrurw;     /* CP15 c13 c0 2 */

    u32 excl_addr;    /* exclusive monitor for LDREX/STREX */
    int excl_valid;

    u8 **pt;          /* ARM_PAGES entries; host memory for each 4 KB page, or NULL */
    u8 **wpt;         /* the same for writes (pt unless set apart: a page can be readable only) */
    arm11_hooks hooks;
    void *user;

    u64 ticks;        /* instructions executed (kept current while running, for hooks) */
    int stop;         /* set by a hook to leave arm11_run early (e.g. the thread waits) */

    struct arm11_jit *jit;   /* compiled code (arm11_jit.c), NULL when interpreting */
    u8 *code_pages;   /* per page: bit 0 = the JIT compiled from it, so it is write-protected;
                       * the rest counts how often its code was rewritten */
    u64 jit_end;      /* while running: ticks the slice ends at (linked blocks check it) */
    void *jit_link;   /* the jump a block left through, for jit_find to link (or NULL) */

    /* the host's floating point state, kept while the guest's is loaded (see vfp.c) */
    _Alignas(16) unsigned char host_fp[64];
    int fp_loaded;
};

void arm11_init(arm11 *c, u8 **page_table, const arm11_hooks *hooks, void *user);
void arm11_free(arm11 *c);   /* what arm11_init allocated (the JIT's memory) */
void arm11_reset(arm11 *c, u32 entry, int thumb);
/* Runs up to n instructions (fewer if a hook sets stop). Returns how many ran. */
s64 arm11_run(arm11 *c, s64 n);
void arm11_branch(arm11 *c, u32 addr);   /* addr bit 0 selects Thumb */

/* The JIT turns guest code into host code on x86-64 hosts; elsewhere, or when
 * SPARK_N3DS_JIT=0, everything is interpreted. Both give the same results, instruction
 * for instruction. Compiled code is found by address and notices remapped memory by
 * itself.
 *
 * Code the guest rewrites is caught by write protection: the JIT clears the wpt entry of
 * every page it compiles from, and whoever rebuilds wpt entries must keep them clear while
 * arm11_code_page says so. A guest write there then reaches the write hook, which calls
 * arm11_code_written before doing the write: that drops the page's compiled code, lifts
 * the protection (the hook puts the wpt entry back) and ends the running block after the
 * current instruction. Code that host code rewrites in place, without going through wpt,
 * must be reported with arm11_jit_flush. */
int arm11_set_jit(arm11 *c, int on);   /* 2: also check guest bytes on every entry.
                                          * Returns 1 if compiled code is in use */
void arm11_jit_flush(arm11 *c);
static inline int arm11_code_page(const arm11 *c, u32 page) {
    return c->code_pages && (c->code_pages[page] & 1);
}
int arm11_code_written(arm11 *c, u32 addr);   /* 1 if compiled code came from its page */

/* The host floating point environment follows FPSCR (rounding, flush to zero) while
 * guest instructions run. arm11_run sets it up and puts the host's back on return, and
 * the SVC hook is called with the host's own, so HLE code does ordinary C math. */

/* Memory helpers for hooks and HLE code (go through the page table) */
u32 arm11_read32(arm11 *c, u32 a);
u16 arm11_read16(arm11 *c, u32 a);
u8 arm11_read8(arm11 *c, u32 a);
void arm11_write32(arm11 *c, u32 a, u32 v);
void arm11_write16(arm11 *c, u32 a, u16 v);
void arm11_write8(arm11 *c, u32 a, u8 v);

#ifdef ARM11_INTERNAL
/* vfp.c */
void vfp_cdp(arm11 *c, u32 op);          /* data processing, cp10/cp11 */
void vfp_ldst(arm11 *c, u32 op);         /* FLDS/FSTS/FLDD/FSTD/FLDM/FSTM */
void vfp_reg_transfer(arm11 *c, u32 op); /* FMSR/FMRS/FMDLR/.../FMXR/FMRX/FMSTAT */
void vfp_two_reg(arm11 *c, u32 op);      /* FMDRR/FMRRD/FMSRR/FMRRS */
void vfp_host_enter(arm11 *c);         /* load FPSCR's rounding and flush-to-zero */
void vfp_host_leave(arm11 *c);         /* collect exception flags, restore the host's */
void arm11_undefined(arm11 *c, u32 op);

/* The interpreter's handler for an instruction (ARM: condition checked by the caller,
 * except for the 0xF space, which the handler owns) */
typedef void (*arm11_op)(arm11 *c, u32 op);
arm11_op arm11_arm_op(u32 op);
arm11_op arm11_thumb_op(u32 op);

/* arm11_jit.c */
typedef struct arm11_jit arm11_jit;
typedef struct {
    void (*fn)(arm11 *c);
    const u8 *host;   /* the host page it was compiled from */
    u32 key;          /* address | 1 for Thumb */
    u32 n;            /* instructions */
    u32 gen;          /* the page's generation when compiled (see jit_page_written) */
    const u8 *link;   /* where other blocks jump in directly (it checks page, gen, ticks) */
} jit_block;
arm11_jit *jit_new(void);
void jit_free(arm11_jit *j);
void jit_clear(arm11_jit *j);
const jit_block *jit_find(arm11 *c, u32 pc, int thumb);   /* NULL: interpret this one */
int jit_set_verify(arm11_jit *j, int on);
void jit_page_written(arm11_jit *j, u32 page);   /* drops the page's blocks */
#endif

#endif
