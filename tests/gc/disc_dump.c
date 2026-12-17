/* Reads a GameCube disc image through core/gc/disc.c.
 *   disc_dump image                 game ID, title, and a look at the DOL and the file table
 *   disc_dump image offset len      writes that range of the disc to stdout (numbers may be 0x..)
 *   disc_dump --sha1 image          SHA-1 and CRC32 of the whole disc, as Redump lists them
 * The hash mode reads the disc front to back and reports MB/s on stderr. */
#include "gc/disc.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* ── SHA-1 and CRC32 ── */
typedef struct { uint32_t h[5]; uint64_t n; uint8_t buf[64]; } sha1;
static uint32_t rol(uint32_t v, int r) { return v << r | v >> (32 - r); }
static void sha1_block(sha1 *s, const uint8_t *p) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = be32(p + 4 * i);
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha1_init(sha1 *s) {
    static const uint32_t i[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    memcpy(s->h, i, sizeof i); s->n = 0;
}
static void sha1_add(sha1 *s, const uint8_t *p, size_t n) {
    while (n) {
        size_t k = s->n % 64, take = 64 - k < n ? 64 - k : n;
        memcpy(s->buf + k, p, take);
        s->n += take; p += take; n -= take;
        if (s->n % 64 == 0) sha1_block(s, s->buf);
    }
}
static void sha1_end(sha1 *s, char *hex) {
    uint64_t bits = s->n * 8;
    uint8_t pad = 0x80, z = 0, len[8];
    sha1_add(s, &pad, 1);
    while (s->n % 64 != 56) sha1_add(s, &z, 1);
    for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha1_add(s, len, 8);
    for (int i = 0; i < 5; i++) sprintf(hex + 8 * i, "%08x", s->h[i]);
}
static uint32_t crc_tab[256];
static uint32_t crc32_add(uint32_t c, const uint8_t *p, size_t n) {
    if (!crc_tab[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v >> 1 ^ (0xEDB88320 & -(v & 1));
            crc_tab[i] = v;
        }
    while (n--) c = crc_tab[(c ^ *p++) & 255] ^ c >> 8;
    return c;
}

static int hash_all(gc_disc *d) {
    static uint8_t buf[1 << 20];
    sha1 s; sha1_init(&s);
    uint32_t crc = 0xFFFFFFFF;
    uint64_t size = disc_size(d);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (uint64_t off = 0; off < size;) {
        uint32_t n = size - off < sizeof buf ? (uint32_t)(size - off) : (uint32_t)sizeof buf;
        if (disc_read(d, off, buf, n)) { fprintf(stderr, "read failed at 0x%" PRIx64 "\n", off); return 1; }
        sha1_add(&s, buf, n); crc = crc32_add(crc, buf, n);
        off += n;
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    char hex[41];
    sha1_end(&s, hex);
    double secs = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("size  %" PRIu64 "\ncrc32 %08x\nsha1  %s\n", size, ~crc, hex);
    fprintf(stderr, "%.1f s, %.0f MB/s\n", secs, size / 1e6 / secs);
    return 0;
}

static int info(gc_disc *d) {
    uint8_t h[0x440];
    if (disc_read(d, 0, h, sizeof h)) { fprintf(stderr, "can't read the header\n"); return 1; }
    char title[65] = { 0 };
    memcpy(title, h + 0x20, 64);
    printf("id      %.6s  disc %d  version %d\ntitle   %s\nsize    %" PRIu64 "\n", h, h[6], h[7], title, disc_size(d));
    uint32_t dol = be32(h + 0x420), fst = be32(h + 0x424), fsz = be32(h + 0x428);
    printf("dol     0x%x\nfst     0x%x  (%u bytes)\n", dol, fst, fsz);
    if (!fsz || fsz > (16u << 20) || fst > disc_size(d)) { printf("fst looks wrong\n"); return 1; }
    uint8_t *t = malloc(fsz);
    if (disc_read(d, fst, t, fsz)) { fprintf(stderr, "can't read the FST\n"); return 1; }
    uint32_t n = be32(t + 8);
    printf("entries %u\n", n);
    if (n * 12 > fsz) { printf("fst looks wrong\n"); return 1; }
    const char *names = (const char *)t + n * 12;
    uint32_t files = 0;
    for (uint32_t i = 1; i < n; i++) {
        if (t[i * 12]) continue;
        uint32_t off = be32(t + i * 12 + 4), len = be32(t + i * 12 + 8), no = be32(t + i * 12) & 0xFFFFFF;
        if ((uint64_t)off + len > disc_size(d)) { printf("file %u runs off the disc\n", i); return 1; }
        files++;
        if (files <= 3) printf("file    %-24s 0x%08x %u\n", names + no, off, len);
    }
    printf("files   %u, all inside the disc\n", files);
    return 0;
}

int main(int argc, char **argv) {
    int sum = argc > 1 && !strcmp(argv[1], "--sha1");
    if (argc < 2 + sum) { fprintf(stderr, "usage: disc_dump [--sha1] image [offset len]\n"); return 2; }
    char err[200];
    gc_disc *d = disc_open(argv[1 + sum], err, sizeof err);
    if (!d) { fprintf(stderr, "%s\n", err); return 1; }
    int rc;
    if (sum) rc = hash_all(d);
    else if (argc >= 4) {
        uint64_t off = strtoull(argv[2], NULL, 0), len = strtoull(argv[3], NULL, 0);
        uint8_t *b = malloc(len ? len : 1);
        rc = disc_read(d, off, b, (uint32_t)len);
        if (rc) fprintf(stderr, "read failed\n"); else fwrite(b, 1, len, stdout);
        free(b);
    } else rc = info(d);
    disc_close(d);
    return rc ? 1 : 0;
}
