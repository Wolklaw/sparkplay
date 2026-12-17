/* Test harness for core/gc/gekko.c: reads the case file cases.py prints, runs each case on a
 * fresh CPU and compares what it expected.
 *
 * The bus is stubbed: MEM1 is the real thing (g->mem1), 0x08000000..0x080FFFFF is a scratch
 * "device" area behind gc_read/gc_write (so the slow path is exercised), and writes to the
 * write-gather window 0x0C008000 are only counted. Writing 0x0C00FF00 stops the run.
 *
 * Case file (hex numbers unless noted):
 *   case NAME             start a case
 *   mem ADDR W W ...      32-bit words into MEM1 (big-endian)
 *   set KEY VALUE         before the run          x KEY VALUE   check after the run
 *   stop ADDR             run until the PC is ADDR (steps one instruction at a time)
 *   steps N (decimal)     give up after N steps (default 20000)
 *   runc N (decimal)      instead: one gekko_run(g, N cycles)
 *   irqat STEP ON         set the external interrupt line before step STEP (decimal)
 *   timed                 print MIPS for this case
 *   endcase               run and check
 * KEYs: rN fN (ps0 bits) pN (ps1 bits) cr xer lr ctr fpscr msr pc srN sprN (decimal N)
 *       m32:ADDR m16:ADDR m8:ADDR (MEM1)  lc32:OFF (locked cache)  bus32:ADDR (scratch)
 *       wgn wg (write-gather count / last value)  halt  cycles  reserve  tlbhit */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <time.h>
#include "gc/gc.h"

static gc *G;
static u8 scratch[1 << 20];
static u32 wg_n, wg_last;

u32 gc_read(gc *g, u32 pa, int size) {
    if (pa >= 0x08000000u && pa < 0x08100000u) {
        const u8 *p = scratch + (pa & 0xFFFFF);
        return size == 4 ? be32(p) : size == 2 ? be16(p) : p[0];
    }
    if (pa >= 0xFFF00000u && size == 4) return 0x48000000u;   /* b . at the high vectors */
    return 0xFFFFFFFFu >> (32 - 8 * size);
}
void gc_write(gc *g, u32 pa, u32 v, int size) {
    if (pa >= 0x08000000u && pa < 0x08100000u) {
        u8 *p = scratch + (pa & 0xFFFFF);
        if (size == 4) wbe32(p, v); else if (size == 2) wbe16(p, (u16)v); else p[0] = (u8)v;
        return;
    }
    if (pa >= 0x0C008000u && pa < 0x0C008008u) { wg_n++; wg_last = v; return; }
    if (pa == 0x0C00FF00u) { snprintf(g->halt, sizeof g->halt, "stop-write"); return; }
}
void gc_irq_raise(gc *g, u32 b) { (void)b; }
void gc_irq_clear(gc *g, u32 b) { (void)b; }
void gc_log(gc *g, const char *fmt, ...) { (void)g; (void)fmt; }
void gc_stop(gc *g, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->halt, sizeof g->halt, fmt, ap);
    va_end(ap);
}

static int ncases, nfail;
static char cname[256];
static int failed_this;

static void fail(const char *fmt, ...) {
    va_list ap;
    if (!failed_this) { printf("FAIL %s\n", cname); failed_this = 1; nfail++; }
    printf("    ");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

/* 0 = ok, 1 = read ok. Accessor for a KEY: returns the value; *wide: 64-bit */
static int get(const char *k, u64 *v) {
    gekko *c = &G->cpu;
    u32 n;
    if (sscanf(k, "spr%u", &n) == 1 && !strncmp(k, "spr", 3)) { *v = c->spr[n]; return 1; }
    if (k[0] == 'r' && k[1] >= '0' && k[1] <= '9') { *v = c->gpr[atoi(k + 1)]; return 1; }
    if (k[0] == 'f' && k[1] >= '0' && k[1] <= '9') { memcpy(v, &c->ps0[atoi(k + 1)], 8); return 1; }
    if (k[0] == 'p' && k[1] >= '0' && k[1] <= '9') { memcpy(v, &c->ps1[atoi(k + 1)], 8); return 1; }
    if (!strncmp(k, "sr", 2) && k[2] >= '0' && k[2] <= '9') { *v = c->sr[atoi(k + 2)]; return 1; }
    if (!strcmp(k, "cr")) { *v = c->cr; return 1; }
    if (!strcmp(k, "xer")) { *v = c->xer; return 1; }
    if (!strcmp(k, "lr")) { *v = c->lr; return 1; }
    if (!strcmp(k, "ctr")) { *v = c->ctr; return 1; }
    if (!strcmp(k, "fpscr")) { *v = c->fpscr; return 1; }
    if (!strcmp(k, "msr")) { *v = c->msr; return 1; }
    if (!strcmp(k, "pc")) { *v = c->pc; return 1; }
    if (!strcmp(k, "wgn")) { *v = wg_n; return 1; }
    if (!strcmp(k, "wg")) { *v = wg_last; return 1; }
    if (!strcmp(k, "halt")) { *v = G->halt[0] != 0; return 1; }
    if (!strcmp(k, "cycles")) { *v = G->cycles; return 1; }
    if (!strcmp(k, "reserve")) { *v = c->reserve; return 1; }
    if (!strncmp(k, "m32:", 4)) { *v = be32(G->mem1 + strtoul(k + 4, 0, 16)); return 1; }
    if (!strncmp(k, "m16:", 4)) { *v = be16(G->mem1 + strtoul(k + 4, 0, 16)); return 1; }
    if (!strncmp(k, "m8:", 3)) { *v = G->mem1[strtoul(k + 3, 0, 16)]; return 1; }
    if (!strncmp(k, "lc32:", 5)) { *v = be32(c->lcache + strtoul(k + 5, 0, 16)); return 1; }
    if (!strncmp(k, "bus32:", 6)) { *v = be32(scratch + (strtoul(k + 6, 0, 16) & 0xFFFFF)); return 1; }
    return 0;
}

static int put(const char *k, u64 v) {
    gekko *c = &G->cpu;
    u32 n;
    if (!strncmp(k, "spr", 3) && sscanf(k + 3, "%u", &n) == 1) { c->spr[n] = (u32)v; return 1; }
    if (k[0] == 'r' && k[1] >= '0' && k[1] <= '9') { c->gpr[atoi(k + 1)] = (u32)v; return 1; }
    if (k[0] == 'f' && k[1] >= '0' && k[1] <= '9') { memcpy(&c->ps0[atoi(k + 1)], &v, 8); return 1; }
    if (k[0] == 'p' && k[1] >= '0' && k[1] <= '9') { memcpy(&c->ps1[atoi(k + 1)], &v, 8); return 1; }
    if (!strncmp(k, "sr", 2) && k[2] >= '0' && k[2] <= '9') { c->sr[atoi(k + 2)] = (u32)v; return 1; }
    if (!strcmp(k, "cr")) { c->cr = (u32)v; return 1; }
    if (!strcmp(k, "xer")) { c->xer = (u32)v; return 1; }
    if (!strcmp(k, "lr")) { c->lr = (u32)v; return 1; }
    if (!strcmp(k, "ctr")) { c->ctr = (u32)v; return 1; }
    if (!strcmp(k, "fpscr")) { c->fpscr = (u32)v; return 1; }
    if (!strcmp(k, "msr")) { c->msr = (u32)v; return 1; }
    if (!strcmp(k, "pc")) { c->pc = (u32)v; return 1; }
    if (!strcmp(k, "cycles")) { G->cycles = v; return 1; }
    if (!strncmp(k, "m32:", 4)) { wbe32(G->mem1 + strtoul(k + 4, 0, 16), (u32)v); return 1; }
    if (!strncmp(k, "m16:", 4)) { wbe16(G->mem1 + strtoul(k + 4, 0, 16), (u16)v); return 1; }
    if (!strncmp(k, "m8:", 3)) { G->mem1[strtoul(k + 3, 0, 16)] = (u8)v; return 1; }
    if (!strncmp(k, "lc32:", 5)) { wbe32(c->lcache + strtoul(k + 5, 0, 16), (u32)v); return 1; }
    if (!strncmp(k, "bus32:", 6)) { wbe32(scratch + (strtoul(k + 6, 0, 16) & 0xFFFFF), (u32)v); return 1; }
    return 0;
}

typedef struct { char key[48]; u64 v; } kv;
#define MAXKV 64
static kv sets[MAXKV], exps[MAXKV];
static int nsets, nexps;
static u32 stop_pc;
static long steps_max;
static long runc;
static long irq_step;
static int irq_on, timed;

static void reset_case(void) {
    memset(G->mem1, 0, 4u << 20);
    memset(scratch, 0, sizeof scratch);
    memset(G->halt, 0, sizeof G->halt);
    G->cycles = 0;
    gekko_reset(G);
    G->cpu.msr = 0;
    G->cpu.pc = 0x1000;
    wg_n = wg_last = 0;
    nsets = nexps = 0;
    stop_pc = 0;
    steps_max = 20000;
    runc = 0;
    irq_step = -1;
    timed = 0;
}

static void run_case(void) {
    for (int i = 0; i < nsets; i++)
        if (!put(sets[i].key, sets[i].v)) fail("bad set key %s", sets[i].key);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    long steps = 0;
    /* JIT_DIFF=1: run the case stepwise (interpreter) to learn its cycle count, then restore
     * the start state and run it again in one gekko_run so the recompiler executes it; the
     * second run is the one checked against the expectations. */
    static u8 *snap_mem; static gekko snap_cpu; static u8 snap_scr[sizeof scratch];
    int jd = getenv("JIT_DIFF") && !runc && irq_step < 0;
    u64 snap_cycles = 0; u32 snap_wn = 0, snap_wl = 0;
    if (jd) {
        if (!snap_mem) snap_mem = malloc(4u << 20);
        memcpy(snap_mem, G->mem1, 4u << 20); memcpy(snap_scr, scratch, sizeof scratch);
        snap_cpu = G->cpu; snap_cycles = G->cycles; snap_wn = wg_n; snap_wl = wg_last;
    }
    if (runc) {
        gekko_run(G, (u64)runc);
    } else {
        while (G->cpu.pc != stop_pc && !G->halt[0]) {
            if (steps == irq_step) gekko_set_irq(G, irq_on);
            if (steps++ >= steps_max) { fail("ran %ld steps without reaching the stop address (pc=%08X)", steps_max, G->cpu.pc); break; }
            gekko_run(G, G->cycles + 1);
        }
    }
    if (jd) {
        u64 n = G->cycles;
        char h[sizeof G->halt]; memcpy(h, G->halt, sizeof h);
        memcpy(G->mem1, snap_mem, 4u << 20); memcpy(scratch, snap_scr, sizeof scratch);
        G->cpu = snap_cpu; G->cycles = snap_cycles; wg_n = snap_wn; wg_last = snap_wl;
        memset(G->halt, 0, sizeof G->halt);
        gekko_jit_flush(G);
        gekko_run(G, n);
        if (G->cycles != n) fail("JIT run ended at cycle %llu, interpreter at %llu", (unsigned long long)G->cycles, (unsigned long long)n);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (timed) {
        double s = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
        printf("bench %s: %.1f M cycles/s of CPU time, %.1f MIPS (%llu cycles, %.3f s)\n", cname,
               (double)G->cycles / s / 1e6, (double)(G->cycles / GEKKO_CPI) / s / 1e6,
               (unsigned long long)G->cycles, s);
    }
    for (int i = 0; i < nexps; i++) {
        u64 v;
        if (!get(exps[i].key, &v)) { fail("bad key %s", exps[i].key); continue; }
        if (v != exps[i].v) fail("%s: got %llX, want %llX", exps[i].key, (unsigned long long)v, (unsigned long long)exps[i].v);
    }
    if (G->halt[0] && strcmp(G->halt, "stop-write") != 0) {
        int expect_halt = 0;
        for (int i = 0; i < nexps; i++) if (!strcmp(exps[i].key, "halt") && exps[i].v) expect_halt = 1;
        if (!expect_halt) fail("unexpected stop: %s", G->halt);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: harness cases.txt\n"); return 2; }
    FILE *f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 2; }
    G = calloc(1, sizeof *G);
    char line[4096];
    int in_case = 0;
    while (fgets(line, sizeof line, f)) {
        char *tok = strtok(line, " \t\r\n");
        if (!tok) continue;
        if (!strcmp(tok, "case")) {
            char *nm = strtok(NULL, "\r\n");
            snprintf(cname, sizeof cname, "%s", nm ? nm : "?");
            reset_case();
            failed_this = 0;
            in_case = 1;
        } else if (!in_case) {
            continue;
        } else if (!strcmp(tok, "mem")) {
            u32 a = (u32)strtoul(strtok(NULL, " \t\r\n"), 0, 16);
            char *w;
            while ((w = strtok(NULL, " \t\r\n"))) { wbe32(G->mem1 + a, (u32)strtoul(w, 0, 16)); a += 4; }
        } else if (!strcmp(tok, "set") || !strcmp(tok, "x")) {
            char *k = strtok(NULL, " \t\r\n"), *v = strtok(NULL, " \t\r\n");
            kv *e = !strcmp(tok, "set") ? &sets[nsets++] : &exps[nexps++];
            snprintf(e->key, sizeof e->key, "%s", k);
            e->v = strtoull(v, 0, 16);
        } else if (!strcmp(tok, "stop")) stop_pc = (u32)strtoul(strtok(NULL, " \t\r\n"), 0, 16);
        else if (!strcmp(tok, "steps")) steps_max = atol(strtok(NULL, " \t\r\n"));
        else if (!strcmp(tok, "runc")) runc = atol(strtok(NULL, " \t\r\n"));
        else if (!strcmp(tok, "irqat")) {
            irq_step = atol(strtok(NULL, " \t\r\n"));
            irq_on = atoi(strtok(NULL, " \t\r\n"));
        } else if (!strcmp(tok, "timed")) timed = 1;
        else if (!strcmp(tok, "endcase")) {
            ncases++;
            run_case();
            in_case = 0;
        } else {
            fprintf(stderr, "unknown directive %s\n", tok);
            return 2;
        }
    }
    printf("%d cases, %d failed\n", ncases, nfail);
    return nfail != 0;
}
