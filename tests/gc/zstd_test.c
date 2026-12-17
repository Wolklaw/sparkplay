/* Checks core/gc/zstd.c against a reference: zstd_test <compressed> <expected> [repeat]
 * decodes the first file and compares with the second. Exit 0 when identical; prints MB/s
 * of decoded output so the cross-check can double as a speed test. */
#include "gc/zstd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned char *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(sz ? sz : 1);
    if (fread(b, 1, sz, f) != (size_t)sz) { perror("read"); exit(2); }
    fclose(f); *n = sz;
    return b;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: zstd_test comp expected [repeat]\n"); return 2; }
    size_t cn, en;
    unsigned char *c = slurp(argv[1], &cn), *e = slurp(argv[2], &en);
    int reps = argc > 3 ? atoi(argv[3]) : 1;
    unsigned char *out = malloc(en + 1);
    zstd_dctx *z = zstd_dctx_new();
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int64_t got = 0;
    for (int i = 0; i < reps; i++) got = zstd_decompress(z, c, cn, out, en);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (got != (int64_t)en) { printf("FAIL %s: decoded %lld, expected %zu\n", argv[1], (long long)got, en); return 1; }
    if (memcmp(out, e, en)) { printf("FAIL %s: bytes differ\n", argv[1]); return 1; }
    double s = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("ok %zu -> %zu bytes, %.0f MB/s\n", cn, en, en * (double)reps / 1e6 / s);
    return 0;
}
