/* The VR4300, the N64's main CPU (vr4300.c). See n64.h for the rest of the machine. */
#ifndef N64_VR4300_H
#define N64_VR4300_H

typedef struct n64 n64;

/* COP0 register numbers */
enum {
    C0_INDEX, C0_RANDOM, C0_ENTRYLO0, C0_ENTRYLO1, C0_CONTEXT, C0_PAGEMASK, C0_WIRED,
    C0_7, C0_BADVADDR, C0_COUNT, C0_ENTRYHI, C0_COMPARE, C0_STATUS, C0_CAUSE, C0_EPC,
    C0_PRID, C0_CONFIG, C0_LLADDR, C0_WATCHLO, C0_WATCHHI, C0_XCONTEXT, C0_21, C0_22,
    C0_23, C0_24, C0_25, C0_PERR, C0_CACHEERR, C0_TAGLO, C0_TAGHI, C0_ERROREPC, C0_31,
};

/* Plain data only (no pointers): a save state is a copy of it. The fields named here are
 * the ones other parts use (pif.c sets them at boot); the rest belong to vr4300.c. */
typedef struct vr4300 {
    u64 gpr[32];
    u64 hi, lo;
    u64 pc;
    u64 cop0[32];
    u64 fpr[32];
    u32 fcr0, fcr31;
    /* vr4300.c's own state follows (plain data, saved with the rest) */
    u64 next_pc;          /* where the branch goes, while pc is on its delay slot */
    u32 in_delay;         /* pc is a delay slot; otherwise the next pc is pc + 4 */
    u32 llbit;
    u32 mode, xmode;      /* 0 kernel, 1 supervisor, 2 user; xmode: 64-bit addressing on */
    u64 cmp_cycle;        /* n->cycles when Count next equals Compare */
    u64 count_off;        /* Count = (n->cycles >> 1) + count_off */
    u64 c0latch;          /* what reserved COP0 registers read back */
    struct {
        u64 hi, vmask;    /* EntryHi (R, VPN2, ASID) and the VPN2 bits to compare */
        u32 lo0, lo1, mask, g;
    } tlb[32];
    u64 rtag[256], wtag[256];   /* software TLB: 4K page number -> physical page */
    u32 rpage[256], wpage[256];
} vr4300;

/* Cold reset: the registers as the console powers on (pif_boot then sets up the boot) */
void vr4300_reset(n64 *n);
/* Runs instructions until n->cycles reaches `until` (it may go a little past), counting
 * CPU cycles (93.75 MHz) into n->cycles. Returns early if n->halt gets set. */
void vr4300_run(n64 *n, u64 until);
/* An interrupt line from outside the CPU: 2 is the MI (n64_irq_raise does this one), 3 the
 * cartridge, 4 the reset button. Takes effect before the next instruction. */
void vr4300_set_ip(n64 *n, int line, int on);

#endif
