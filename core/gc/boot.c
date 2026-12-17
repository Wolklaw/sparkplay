/* Starting a game without the IPL ROM: this leaves the machine as the console's boot code
 * and the game's apploader would, then hands over to the game's main program (the DOL).
 *
 * Two ways in, tried in this order:
 *   1. The apploader: the disc carries a small program (disc 0x2440) that the IPL runs. It
 *      knows where the game wants its DOL and FST, and asks the IPL to copy them from the
 *      disc. We run it on the emulated CPU and answer those requests ourselves.
 *   2. Reading the DOL straight from the disc's header and placing its sections.
 * The apploader goes first because it's what every disc is built to be started by: it
 * sets the low-memory values (arena, FST) the same way the real boot does, and it copes
 * with games whose DOL has quirks (the loader places things the section table doesn't say).
 * The direct load is the backstop for when running it stalls (it needs DVD, OS and cache
 * behaviour the emulator lacks), and costs nothing since it shares the same setup.
 *
 * Layout from YAGCD: the disc header, the DOL header, and the low-memory globals ("OS
 * globals") at 0x80000000. */
#include <stdio.h>
#include <string.h>

#include "gc/gc.h"

#define SENTINEL 0x80000100u
#define REPORT_STUB 0x80000108u
#define APPLOADER_BASE 0x81200000u
#define MEM1_TOP 0x81800000u
#define BI2_ADDR 0x817FE000u

static u32 phys(u32 a) { return a & 0x01FFFFFFu; }
static void mw32(gc *g, u32 a, u32 v) { if (phys(a) + 4 <= MEM1_SIZE) wbe32(g->mem1 + phys(a), v); }
static u32 mr32(gc *g, u32 a) { return phys(a) + 4 <= MEM1_SIZE ? be32(g->mem1 + phys(a)) : 0; }

static int read_disc(gc *g, u64 off, u32 pa, u32 len) {
    if ((u64)pa + len > MEM1_SIZE) return -1;
    return disc_read(g->disc, off, g->mem1 + pa, len);
}

typedef struct { u32 fst_addr, fst_size, bi2_addr; int pal; } layout;

/* The low-memory globals the OS reads at startup */
static int setup_lowmem(gc *g, layout *L) {
    u8 hdr[0x440];
    if (disc_read(g->disc, 0, hdr, sizeof hdr) < 0) {
        snprintf(g->halt, sizeof g->halt, "Boot: can't read the disc header");
        return -1;
    }
    memset(g->mem1, 0, 0x3100);
    memcpy(g->mem1, hdr, 0x20);                         /* disc ID and magic */
    u32 fst_off = be32(hdr + 0x424), fst_size = be32(hdr + 0x428), fst_max = be32(hdr + 0x42C);
    if (fst_max < fst_size) fst_max = fst_size;
    fst_max = (fst_max + 31) & ~31u;
    L->pal = hdr[3] == 'P' || hdr[3] == 'D' || hdr[3] == 'F' || hdr[3] == 'I' || hdr[3] == 'S' ||
             hdr[3] == 'X' || hdr[3] == 'Y' || hdr[3] == 'U';
    L->bi2_addr = BI2_ADDR;
    L->fst_addr = BI2_ADDR - fst_max;
    L->fst_size = fst_size;
    if (fst_max > 0x100000 || read_disc(g, 0x440, phys(BI2_ADDR), 0x2000) < 0 ||
        read_disc(g, fst_off, phys(L->fst_addr), fst_size) < 0) {
        snprintf(g->halt, sizeof g->halt, "Boot: can't read the FST (offset %X size %X)", fst_off, fst_size);
        return -1;
    }
    mw32(g, 0x80000020, 0x0D15EA5E);                    /* boot from disc */
    mw32(g, 0x80000024, 1);                             /* version */
    mw32(g, 0x80000028, 0x01800000);                    /* MEM1 size */
    mw32(g, 0x8000002C, 0x00000003);                    /* retail console */
    mw32(g, 0x80000030, 0);                             /* arena low: the OS works it out */
    mw32(g, 0x80000034, L->fst_addr);                   /* arena high */
    mw32(g, 0x80000038, L->fst_addr);
    mw32(g, 0x8000003C, fst_max);
    mw32(g, 0x800000CC, L->pal ? 1 : 0);                /* TV mode */
    mw32(g, 0x800000D0, 0x01000000);                    /* ARAM size */
    mw32(g, 0x800000D4, 0x01800000);                    /* physical MEM1 */
    mw32(g, 0x800000E8, 0x01800000);                    /* simulated memory size */
    mw32(g, 0x800000EC, MEM1_TOP);                      /* top of usable memory */
    mw32(g, 0x800000F0, 0x01800000);
    mw32(g, 0x800000F4, L->bi2_addr);
    mw32(g, 0x800000F8, 162000000u);                    /* bus clock */
    mw32(g, 0x800000FC, 486000000u);                    /* CPU clock */
    mw32(g, 0x80000C00, 0x4C000064);                    /* system call: rfi (the apploader's cache sync) */
    mw32(g, SENTINEL, 0x48000000);                      /* b . */
    mw32(g, REPORT_STUB, 0x4E800020);                   /* blr */
    return 0;
}

static void setup_cpu(gc *g) {
    gekko *c = &g->cpu;
    c->msr = MSR_FP | MSR_ME | MSR_IR | MSR_DR | MSR_RI;
    c->spr[SPR_HID0] = 0x0011C464;
    c->spr[SPR_HID2] = 0xE0000000;
    c->spr[SPR_IBAT0U] = 0x80001FFF; c->spr[SPR_IBAT0U + 1] = 0x00000002;
    c->spr[SPR_IBAT0U + 8] = 0x80001FFF; c->spr[SPR_IBAT0U + 9] = 0x00000002;   /* DBAT0 */
    c->spr[SPR_IBAT0U + 10] = 0xC0001FFF; c->spr[SPR_IBAT0U + 11] = 0x0000002A; /* DBAT1: uncached */
    for (int i = 0; i < 16; i++) c->sr[i] = 0;
    c->gpr[1] = 0x816FFFF0u;
    c->gpr[2] = 0;
    c->gpr[13] = 0;
    gekko_tlb_flush(g);
}

/* Runs a function of the game's on the CPU until it returns; r3 is its result */
static int call(gc *g, u32 fn, u32 a, u32 b, u32 c, u32 *ret) {
    gekko *cpu = &g->cpu;
    cpu->pc = fn;
    cpu->lr = SENTINEL;
    cpu->gpr[1] = 0x811FF000u;
    cpu->gpr[3] = a; cpu->gpr[4] = b; cpu->gpr[5] = c;
    u64 limit = g->cycles + 400000000ull;
    while (cpu->pc != SENTINEL && !g->halt[0] && g->cycles < limit) gc_advance(g, 20000);
    if (g->halt[0] || cpu->pc != SENTINEL) {
        gc_log(g, "Boot: call %08X stuck at pc %08X lr %08X srr0 %08X srr1 %08X", fn, cpu->pc, cpu->lr,
               cpu->spr[SPR_SRR0], cpu->spr[SPR_SRR1]);
        return -1;
    }
    if (ret) *ret = cpu->gpr[3];
    return 0;
}

static int run_apploader(gc *g, u32 *entry) {
    u8 h[0x20];
    if (disc_read(g->disc, 0x2440, h, sizeof h) < 0) return -1;
    u32 ent = be32(h + 0x10), size = be32(h + 0x14), trailer = be32(h + 0x18);
    if (!size || size + trailer > 0x400000 || ent < APPLOADER_BASE || ent >= APPLOADER_BASE + 0x400000) {
        gc_log(g, "Boot: apploader header looks wrong (entry %08X size %X)", ent, size);
        return -1;
    }
    if (read_disc(g, 0x2460, phys(APPLOADER_BASE), size + trailer) < 0) return -1;

    const u32 S = 0x811FF800u;                          /* scratch for pointers and results */
    u32 r;
    if (call(g, ent, S, S + 4, S + 8, &r) < 0) { gc_log(g, "Boot: apploader entry didn't return"); return -1; }
    u32 f_init = mr32(g, S), f_main = mr32(g, S + 4), f_close = mr32(g, S + 8);
    gc_log(g, "Boot: apploader init %08X main %08X close %08X", f_init, f_main, f_close);
    if (call(g, f_init, REPORT_STUB, 0, 0, NULL) < 0) { gc_log(g, "Boot: apploader init didn't return"); return -1; }

    int reqs = 0;
    for (;;) {
        mw32(g, S + 16, 0); mw32(g, S + 20, 0); mw32(g, S + 24, 0);
        if (call(g, f_main, S + 16, S + 20, S + 24, &r) < 0) { gc_log(g, "Boot: apploader main stalled"); return -1; }
        if (!r) break;
        u32 dst = mr32(g, S + 16), len = mr32(g, S + 20), off = mr32(g, S + 24);
        if (phys(dst) + (u64)len > MEM1_SIZE || dst < 0x80000000u) {
            gc_log(g, "Boot: apploader asked for %X bytes to %08X", len, dst);
            return -1;
        }
        if (disc_read(g->disc, off, g->mem1 + phys(dst), len) < 0) return -1;
        reqs++;
        if (reqs > 4096) return -1;
    }
    if (call(g, f_close, 0, 0, 0, &r) < 0) { gc_log(g, "Boot: apploader close didn't return"); return -1; }
    if (r < 0x80000000u || phys(r) >= MEM1_SIZE) { gc_log(g, "Boot: apploader returned entry %08X", r); return -1; }
    *entry = r;
    gc_log(g, "Boot: apploader done after %d reads, entry %08X", reqs, r);
    return 0;
}

static int load_dol(gc *g, u32 *entry) {
    u8 w[4], d[0x100];
    if (disc_read(g->disc, 0x420, w, 4) < 0) return -1;
    u32 dol = be32(w);
    if (!dol || disc_read(g->disc, dol, d, sizeof d) < 0) return -1;
    for (int i = 0; i < 18; i++) {                      /* 7 text, then 11 data sections */
        u32 off = be32(d + i * 4), addr = be32(d + 0x48 + i * 4), size = be32(d + 0x90 + i * 4);
        if (!size) continue;
        if (phys(addr) + (u64)size > MEM1_SIZE || addr < 0x80000000u) {
            snprintf(g->halt, sizeof g->halt, "Boot: DOL section %d at %08X size %X doesn't fit", i, addr, size);
            return -1;
        }
        if (disc_read(g->disc, (u64)dol + off, g->mem1 + phys(addr), size) < 0) {
            snprintf(g->halt, sizeof g->halt, "Boot: can't read DOL section %d", i);
            return -1;
        }
    }
    u32 bss = be32(d + 0xD8), bsz = be32(d + 0xDC);
    if (bsz && phys(bss) + (u64)bsz <= MEM1_SIZE && bss >= 0x80000000u) memset(g->mem1 + phys(bss), 0, bsz);
    *entry = be32(d + 0xE0);
    return 0;
}

int gc_boot(gc *g) {
    layout L;
    u32 entry = 0;
    if (!g->disc) { snprintf(g->halt, sizeof g->halt, "Boot: no disc"); return -1; }
    if (setup_lowmem(g, &L) < 0) return -1;
    setup_cpu(g);
    g->boot_method = 0;
    if (run_apploader(g, &entry) < 0 || g->halt[0]) {
        gc_log(g, "Boot: the apploader didn't finish; loading the DOL directly");
        g->halt[0] = 0;
        memset(g->mem1, 0, MEM1_SIZE);
        gekko_reset(g);
        bus_reset(g);
        if (setup_lowmem(g, &L) < 0) return -1;
        setup_cpu(g);
        if (load_dol(g, &entry) < 0) return -1;
        g->boot_method = 2;
    } else {
        g->boot_method = 1;
    }
    /* what the IPL leaves for the game */
    g->due[EV_DI] = g->due[EV_SI] = g->due[EV_EXI] = g->due[EV_AI] = g->due[EV_DSP] = UINT64_MAX;
    g->cpu.pc = entry;
    g->cpu.lr = 0;
    g->cpu.gpr[1] = 0x816FFFF0u;
    g->cpu.gpr[3] = g->cpu.gpr[4] = g->cpu.gpr[5] = 0;
    setup_cpu(g);
    g->cpu.pc = entry;
    mw32(g, SENTINEL, 0x48000000);
    gc_log(g, "Boot: starting at %08X (%s)", entry, g->boot_method == 1 ? "apploader" : "direct DOL");
    return 0;
}
