/* Test harness for vr4300.c: a stub bus, and a runner for the case files cases.py writes.
 * Build: see run.sh. Writing anything to physical 0x1FFF0000 stops the run. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "n64/n64.h"

static u64 mmio[16];
static int mmio_reads, mmio_writes;

u64 n64_read(n64 *n, u32 pa, int size) {
    (void)n; (void)size;
    if (pa >= 0x04000000 && pa < 0x04000080) { mmio_reads++; return mmio[(pa >> 3) & 15]; }
    return 0;
}
void n64_write(n64 *n, u32 pa, u64 v, int size) {
    (void)size;
    if (pa == 0x1FFF0000) { n->halt[0] = 1; return; }
    if (pa >= 0x04000000 && pa < 0x04000080) { mmio_writes++; mmio[(pa >> 3) & 15] = v; }
}
void n64_irq_raise(n64 *n, u32 b) { (void)n; (void)b; }
void n64_irq_clear(n64 *n, u32 b) { (void)n; (void)b; }
void rec_dirty_range(n64 *n, u32 pa, u32 len) { (void)n; (void)pa; (void)len; }
void rec_run(n64 *n, u64 until) { (void)n; (void)until; }
int rec_hook_call(n64 *n, u64 pc) { (void)n; (void)pc; return 0; }
void n64_log(n64 *n, const char *f, ...) { (void)n; (void)f; }
void n64_stop(n64 *n, const char *f, ...) { (void)n; (void)f; }

static n64 *N;
static int failed, total;
static char name[128];
static int case_failed;

static void fail(const char *fmt, ...) {
    va_list ap;
    if (!case_failed) printf("FAIL %s\n", name);
    case_failed = 1;
    va_start(ap, fmt);
    printf("    ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

static u64 hex(const char *s) { return strtoull(s, NULL, 16); }

static void start_case(void) {
    memset(N, 0, sizeof *N);
    memset(mmio, 0, sizeof mmio);
    mmio_reads = mmio_writes = 0;
    vr4300_reset(N);
    N->cpu.cop0[C0_STATUS] = 0x30000000;      /* CU0, CU1, BEV off */
    N->cpu.fcr31 = 0;
    N->cpu.pc = 0xFFFFFFFF80001000ull;
    N->halt[0] = 0;
    /* default exception handler: k0 = Cause, k1 = EPC, gp = BadVAddr, stop */
    static const u32 h[] = { 0x401A6800, 0x401B7000, 0x401C4000, 0x3C01BFFF, 0xAC200000 };
    for (int i = 0; i < 5; i++) wbe32(N->rdram + 0x180 + 4 * i, h[i]);
    case_failed = 0;
}

static void end_case(u64 cycles) {
    vr4300_run(N, cycles);
    if (N->cycles >= cycles && !N->halt[0]) fail("did not stop (pc %016llx)", (unsigned long long)N->cpu.pc);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    FILE *f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 2; }
    N = calloc(1, sizeof *N);
    static char line[65536];
    u64 cycles = 200000;
    int active = 0;
    while (fgets(line, sizeof line, f)) {
        static char *tok[4096];
        int nt = 0;
        for (char *p = strtok(line, " \t\r\n"); p && nt < 4096; p = strtok(NULL, " \t\r\n")) tok[nt++] = p;
        if (!nt) continue;
        const char *t = tok[0];
        if (!strcmp(t, "case")) {
            snprintf(name, sizeof name, "%s", tok[1]);
            start_case(); cycles = 200000; active = 1; total++;
        } else if (!strcmp(t, "code")) {
            for (int i = 1; i < nt; i++) wbe32(N->rdram + 0x1000 + 4 * (i - 1), (u32)hex(tok[i]));
        } else if (!strcmp(t, "handler")) {
            for (int i = 1; i < nt; i++) wbe32(N->rdram + 0x180 + 4 * (i - 1), (u32)hex(tok[i]));
        } else if (!strcmp(t, "at")) {      /* at PHYS WORDS...: more code or data */
            u32 a = (u32)hex(tok[1]);
            for (int i = 2; i < nt; i++) wbe32(N->rdram + a + 4 * (i - 2), (u32)hex(tok[i]));
        } else if (!strcmp(t, "cycles")) cycles = (u64)atoll(tok[1]);
        else if (!strcmp(t, "reg")) N->cpu.gpr[atoi(tok[1])] = hex(tok[2]);
        else if (!strcmp(t, "c0")) N->cpu.cop0[atoi(tok[1])] = hex(tok[2]);
        else if (!strcmp(t, "fpr")) N->cpu.fpr[atoi(tok[1])] = hex(tok[2]);
        else if (!strcmp(t, "fcr31")) N->cpu.fcr31 = (u32)hex(tok[1]);
        else if (!strcmp(t, "ip")) vr4300_set_ip(N, atoi(tok[1]), atoi(tok[2]));
        else if (!strcmp(t, "tlb")) {   /* tlb I HI MASK LO0 LO1: written through COP0 state */
            int i = atoi(tok[1]);
            N->cpu.cop0[C0_ENTRYHI] = hex(tok[2]);
            N->cpu.cop0[C0_PAGEMASK] = hex(tok[3]);
            N->cpu.cop0[C0_ENTRYLO0] = hex(tok[4]);
            N->cpu.cop0[C0_ENTRYLO1] = hex(tok[5]);
            N->cpu.cop0[C0_INDEX] = (u64)i;
            /* run a one-instruction program: TLBWI */
            u64 pc = N->cpu.pc; u32 sv = be32(N->rdram + 0x2000);
            wbe32(N->rdram + 0x2000, 0x42000002);
            N->cpu.pc = 0xFFFFFFFF80002000ull; N->cpu.in_delay = 0;
            u64 c0 = N->cycles; vr4300_run(N, c0 + 1);
            wbe32(N->rdram + 0x2000, sv);
            N->cpu.pc = pc; N->cpu.in_delay = 0;
            N->cpu.cop0[C0_ENTRYHI] = 0;
            N->cpu.cop0[C0_PAGEMASK] = 0; N->cpu.cop0[C0_ENTRYLO0] = N->cpu.cop0[C0_ENTRYLO1] = 0;
        } else if (!strcmp(t, "run")) {
            end_case(cycles);
        } else if (!strcmp(t, "xreg")) {
            u64 g = N->cpu.gpr[atoi(tok[1])], e = hex(tok[2]);
            if (g != e) fail("r%s = %016llx, want %016llx", tok[1], (unsigned long long)g, (unsigned long long)e);
        } else if (!strcmp(t, "xhi") || !strcmp(t, "xlo")) {
            u64 g = t[1] == 'h' ? N->cpu.hi : N->cpu.lo, e = hex(tok[1]);
            if (g != e) fail("%s = %016llx, want %016llx", t + 1, (unsigned long long)g, (unsigned long long)e);
        } else if (!strcmp(t, "xc0")) {
            u64 g = N->cpu.cop0[atoi(tok[1])], e = hex(tok[2]), m = nt > 3 ? hex(tok[3]) : ~0ull;
            if ((g & m) != (e & m)) fail("c0[%s] = %016llx, want %016llx (mask %llx)", tok[1], (unsigned long long)g, (unsigned long long)e, (unsigned long long)m);
        } else if (!strcmp(t, "xfpr")) {
            u64 g = N->cpu.fpr[atoi(tok[1])], e = hex(tok[2]);
            if (g != e) fail("f%s = %016llx, want %016llx", tok[1], (unsigned long long)g, (unsigned long long)e);
        } else if (!strcmp(t, "xfcr31")) {
            u32 g = N->cpu.fcr31, e = (u32)hex(tok[1]), m = nt > 2 ? (u32)hex(tok[2]) : ~0u;
            if ((g & m) != (e & m)) fail("fcr31 = %08x, want %08x", g, e);
        } else if (!strcmp(t, "xmem")) {   /* xmem PHYS SIZE VAL */
            u32 a = (u32)hex(tok[1]); int sz = atoi(tok[2]); u64 g = 0, e = hex(tok[3]);
            for (int i = 0; i < sz; i++) g = g << 8 | N->rdram[a + i];
            if (g != e) fail("mem[%x] = %llx, want %llx", a, (unsigned long long)g, (unsigned long long)e);
        } else if (!strcmp(t, "xmmio")) {  /* xmmio READS WRITES */
            if (mmio_reads != atoi(tok[1]) || mmio_writes != atoi(tok[2])) fail("mmio %d/%d, want %s/%s", mmio_reads, mmio_writes, tok[1], tok[2]);
        } else if (!strcmp(t, "xpc")) {
            u64 e = hex(tok[1]);
            if (N->cpu.pc != e) fail("pc = %016llx, want %016llx", (unsigned long long)N->cpu.pc, (unsigned long long)e);
        } else if (!strcmp(t, "xcycles")) {
            u64 lo = (u64)atoll(tok[1]), hi = (u64)atoll(tok[2]);
            if (N->cycles < lo || N->cycles > hi) fail("cycles = %llu, want %llu..%llu", (unsigned long long)N->cycles, (unsigned long long)lo, (unsigned long long)hi);
        } else if (!strcmp(t, "endcase")) {
            if (case_failed) failed++;
            active = 0;
        }
    }
    (void)active;
    printf("%d cases, %d failed\n", total, failed);
    return failed != 0;
}
