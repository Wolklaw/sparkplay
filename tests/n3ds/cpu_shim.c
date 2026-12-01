/* A test harness around core/n3ds/arm11 for tests/n3ds/diff_cpu.py: 1 MB of RAM at
 * 0x00100000, everything else unmapped (reads give 0 and count a fault). */
#include "n3ds/arm11.h"
#include <stdlib.h>
#include <string.h>

#define BASE 0x00100000u
#define SIZE 0x00100000u

typedef struct {
    arm11 cpu;
    u8 *pt[ARM_PAGES];
    u8 mem[SIZE];
    int faults, svcs, undefs, bkpts;
    u32 last_svc;
} T;

static u32 rd(void *u, u32 a, int n) { ((T *)u)->faults++; return 0; }
static void wr(void *u, u32 a, u32 v, int n) { ((T *)u)->faults++; }
static void svc(void *u, arm11 *c, u32 imm) { T *t = u; t->svcs++; t->last_svc = imm; }
static void undef(void *u, arm11 *c, u32 addr, u32 op) { ((T *)u)->undefs++; }
static void bkpt(void *u, arm11 *c, u32 addr) { ((T *)u)->bkpts++; }

T *t_new(void) {
    T *t = calloc(1, sizeof *t);
    for (u32 i = 0; i < SIZE >> ARM_PAGE_BITS; i++) t->pt[(BASE >> ARM_PAGE_BITS) + i] = t->mem + (i << ARM_PAGE_BITS);
    arm11_hooks h = {rd, wr, svc, undef, bkpt};
    arm11_init(&t->cpu, t->pt, &h, t);
    return t;
}

void t_free(T *t) { free(t); }
u8 *t_mem(T *t) { return t->mem; }

/* state: r0-r15 (r15 = next pc), cpsr, fpscr, fpexc, s0-s31: 51 words */
void t_set(T *t, const u32 *s) {
    arm11 *c = &t->cpu;
    memcpy(c->r, s, 15 * 4);
    c->cpsr = (s[16] & 0xF80F0020u) | PSR_USR;
    c->pc = s[15];
    c->fpscr = s[17];
    c->fpexc = s[18];
    memcpy(c->vfp.s, s + 19, 32 * 4);
    c->excl_valid = 0;
    t->faults = t->svcs = t->undefs = t->bkpts = 0;
}

void t_get(T *t, u32 *s) {
    arm11 *c = &t->cpu;
    memcpy(s, c->r, 15 * 4);
    s[15] = c->pc;
    s[16] = c->cpsr;
    s[17] = c->fpscr;
    s[18] = c->fpexc;
    memcpy(s + 19, c->vfp.s, 32 * 4);
}

/* status: faults, svcs, undefs, bkpts, last svc */
void t_status(T *t, u32 *o) {
    o[0] = (u32)t->faults; o[1] = (u32)t->svcs; o[2] = (u32)t->undefs; o[3] = (u32)t->bkpts;
    o[4] = t->last_svc;
}

long long t_run(T *t, long long n) { return arm11_run(&t->cpu, n); }
