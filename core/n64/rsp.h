/* The Reality Signal Processor (rsp.c): its scalar unit, vector unit, the SP registers and
 * the SP DMA engine. See n64.h for the rest of the machine. */
#ifndef N64_RSP_H
#define N64_RSP_H

typedef struct n64 n64;

/* Plain data only (no pointers): a save state is a copy of it. dmem and imem are big-endian
 * bytes; bus.c reads and writes them directly for the CPU. */
typedef struct rsp {
    u8 dmem[4096];
    u8 imem[4096];
    /* rsp.c's own state follows */
    u32 gpr[32];
    u32 pc;                 /* 12-bit byte address of the next instruction to fetch */
    u32 npc;                /* the one after it (a branch rewrites this: delay slot) */
    /* vector unit: lane 0 is the first (most significant) 16 bits of the 128-bit register */
    u16 vr[32][8] __attribute__((aligned(16)));
    s64 acc[8];             /* 48-bit accumulators, kept sign-extended */
    u16 vco;                /* bits 0-7 carry, bits 8-15 not-equal */
    u16 vcc;                /* bits 0-7 compare/less-equal, bits 8-15 greater-equal */
    u16 vce;                /* 8 bits */
    u16 div_in, div_out;
    u8 div_dp;              /* VRCPH/VRSQH loaded the high half */
    /* SP registers */
    u32 mem_addr;           /* bit 12 selects IMEM */
    u32 dram_addr;
    u32 rd_len, wr_len;
    u32 status;             /* the read value of SP_STATUS */
    u32 semaphore;
} rsp;

void rsp_reset(n64 *n);
/* Runs up to `cycles` RSP cycles (62.5 MHz) unless the RSP is halted. */
void rsp_run(n64 *n, int cycles);
/* 1 while SP_STATUS has HALT set */
int rsp_halted(n64 *n);
/* The SP registers: paddr is 0x04040000..0x0404001C (MEM_ADDR, DRAM_ADDR, RD_LEN, WR_LEN,
 * STATUS, DMA_FULL, DMA_BUSY, SEMAPHORE) or 0x04080000 (PC). The RSP's own COP0 registers
 * 0..7 are these same eight. */
u32 rsp_reg_read(n64 *n, u32 paddr);
void rsp_reg_write(n64 *n, u32 paddr, u32 val);

#endif
