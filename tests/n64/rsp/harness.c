/* RSP test harness: harness imem.bin dmem.bin out.bin
 * Loads IMEM and DMEM, clears HALT, runs until the RSP halts (or 1M cycles), writes DMEM. */
#include <stdio.h>
#include <stdlib.h>
#include "n64/n64.h"
#include "n64/rsp.h"
#include "n64/rdp.h"

/* rsp.c calls into the GPU path; this harness runs the RSP alone, so those hooks do nothing. */
int hle_start_task(n64 *n) { (void)n; return 0; }
void hle_status_write(n64 *n, u32 value) { (void)n; (void)value; }

void n64_irq_raise(n64 *n, u32 b) { (void)n; (void)b; }
void n64_irq_clear(n64 *n, u32 b) { (void)n; (void)b; }
void rec_dirty_range(n64 *n, u32 pa, u32 len) { (void)n; (void)pa; (void)len; }
u32 rdp_reg_read(n64 *n, u32 p) { (void)n; return p; }
void rdp_reg_write(n64 *n, u32 p, u32 v) { (void)n; (void)p; (void)v; }

static size_t slurp(const char *f, void *dst, size_t max) {
    FILE *fp = fopen(f, "rb");
    if (!fp) { perror(f); exit(2); }
    size_t r = fread(dst, 1, max, fp);
    fclose(fp);
    return r;
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    n64 *n = calloc(1, sizeof *n);
    rsp_reset(n);
    slurp(argv[1], n->sp.imem, 4096);
    slurp(argv[2], n->sp.dmem, 4096);
    rsp_reg_write(n, 0x04040010, 0x00000025); /* clear halt, broke, sstep */
    for (int i = 0; i < 1000 && !rsp_halted(n); i++) rsp_run(n, 1000);
    FILE *fp = fopen(argv[3], "wb");
    fwrite(n->sp.dmem, 1, 4096, fp);
    fclose(fp);
    return rsp_halted(n) ? 0 : 1;
}
