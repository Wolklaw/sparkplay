/* Gekko, the GameCube's CPU: a PowerPC 750CXe with paired singles (gekko.c). See gc.h for
 * the rest of the machine. */
#ifndef GC_GEKKO_H
#define GC_GEKKO_H

typedef struct gc gc;

/* SPR numbers the rest of the machine and the boot code touch */
enum {
    SPR_XER = 1, SPR_LR = 8, SPR_CTR = 9, SPR_DSISR = 18, SPR_DAR = 19, SPR_DEC = 22,
    SPR_SDR1 = 25, SPR_SRR0 = 26, SPR_SRR1 = 27, SPR_SPRG0 = 272,
    SPR_TBL_R = 268, SPR_TBU_R = 269, SPR_TBL_W = 284, SPR_TBU_W = 285, SPR_PVR = 287,
    SPR_IBAT0U = 528,                  /* IBAT0U, IBAT0L, IBAT1U, ... DBAT3L: 528..543 */
    SPR_GQR0 = 912,                    /* GQR0..GQR7: 912..919 */
    SPR_HID2 = 920, SPR_WPAR = 921, SPR_DMAU = 922, SPR_DMAL = 923,
    SPR_HID0 = 1008, SPR_HID1 = 1009, SPR_L2CR = 1017,
};

/* MSR bits */
enum {
    MSR_LE = 1 << 0, MSR_RI = 1 << 1, MSR_DR = 1 << 4, MSR_IR = 1 << 5, MSR_IP = 1 << 6,
    MSR_FE1 = 1 << 8, MSR_BE = 1 << 9, MSR_SE = 1 << 10, MSR_FE0 = 1 << 11, MSR_ME = 1 << 12,
    MSR_FP = 1 << 13, MSR_PR = 1 << 14, MSR_EE = 1 << 15, MSR_ILE = 1 << 16, MSR_POW = 1 << 18,
};

/* Plain data only (no pointers): a save state is a copy of it. */
typedef struct gekko {
    u32 gpr[32];
    double ps0[32], ps1[32];           /* FPRs: ps0 is the register; ps1 the paired single */
    u32 pc, msr, cr, xer, lr, ctr, fpscr;
    u32 sr[16];
    u32 spr[1024];                     /* everything else, by number (BATs, GQRs, HIDs...) */
    u64 tb_off;                        /* timebase = g->cycles / 12 + tb_off */
    u64 dec_cycle;                     /* g->cycles when DEC passes zero */
    u32 reserve, reserve_addr;         /* lwarx/stwcx. */
    u32 irq;                           /* the external interrupt line from the PI */
    u8 lcache[16384];                  /* the L1 data cache locked as scratchpad (HID2 LCE) */
    /* gekko.c's own state follows (plain data, saved with the rest) */
    u32 dec_pending;                   /* DEC went through zero and the exception isn't taken yet */
    u32 dec_armed;                     /* dec_cycle is in the future and will raise it */
    u64 run_limit;                     /* the inner loop stops at this cycle (0 = re-check now) */
    /* the translation cache: [0] fetch, [1] load, [2] store; tag = ea >> 12 (~0 = empty),
     * pa = the physical page. Emptied by every change to BATs, segments, MSR[IR,DR,PR]. */
    u32 tlb_tag[3][256], tlb_pa[3][256];
} gekko;

#define GEKKO_HZ 486000000
#define GEKKO_CPI 1                                    /* cycles an ordinary instruction costs: the 750CL finishes up to two a cycle and loses about as much to its caches */
#define BUS_HZ 162000000               /* the timebase counts at BUS_HZ / 4 */

/* Cold reset: the registers as the console powers on (boot.c then sets up the game) */
void gekko_reset(gc *g);
/* Runs instructions until g->cycles reaches `until` (it may go a little past), counting
 * CPU cycles into g->cycles. Returns early if g->halt gets set. */
void gekko_run(gc *g, u64 until);
/* The external interrupt line (the PI raises it); taken when MSR[EE] allows */
void gekko_set_irq(gc *g, int on);
/* Empties the translation cache; call it after changing BATs/segments/MSR behind the CPU's
 * back (gekko_run also does it on entry). */
void gekko_tlb_flush(gc *g);
/* Address translation for the rest of the machine (the boot code, the debugger):
 * the physical address for effective address ea, or -1 if no BAT or page maps it. */
s64 gekko_translate(gc *g, u32 ea, int data, int write);
/* Forgets every recompiled block (the CPU recompiler, gekko_jit.h): after loading a state or changing memory behind the CPU */
void gekko_jit_flush(gc *g);
/* Calls fn(user) whenever the CPU is about to run the instruction at pc (MEM1, cached). It may look at
 * and change the machine; returning 1 goes back to the caller (pc = lr) instead. 0, or -1: no room. */
int gekko_hook(gc *g, u32 pc, int (*fn)(void *user), void *user);
/* From inside a hook: runs the game's function at pc, r3 and up from args, interrupts off, everything
 * but memory put back afterwards. Returns its r3; 0 if it took implausibly long. */
u32 gekko_call(gc *g, u32 pc, const u32 *args, int n);

#endif
