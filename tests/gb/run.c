/* Headless test runner for the Game Boy core.
 *   run ROM [frames] [--dmg] [--ppm out.ppm] [--hash] [--quiet]
 * Prints serial output, then a verdict line:
 *   blargg:  memory signature at A001 (DE B0 61), status byte at A000
 *   mooneye: B C D E H L = 3 5 8 13 21 34 (pass) or 42 x6 (fail), after LD B,B
 * Exit 0 on a detected pass, 1 on fail, 2 when nothing was detected. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/gb/gb_int.h"

static char slog[8192];
static size_t slog_len;
static void on_serial(void *ud, uint8_t b)
{
    (void)ud;
    if (slog_len < sizeof slog - 1) slog[slog_len++] = (char)b;
}

static uint8_t *load(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(l);
    if (fread(b, 1, l, f) != (size_t)l) { fclose(f); free(b); return NULL; }
    fclose(f);
    *n = l;
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: run ROM [frames] [--dmg] [--ppm f] [--hash] [--quiet]\n"); return 2; }
    int frames = 3000, dmg = 0, hash = 0, quiet = 0;
    const char *ppm = NULL;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--dmg")) dmg = 1;
        else if (!strcmp(argv[i], "--hash")) hash = 1;
        else if (!strcmp(argv[i], "--quiet")) quiet = 1;
        else if (!strcmp(argv[i], "--ppm") && i + 1 < argc) ppm = argv[++i];
        else frames = atoi(argv[i]);
    }
    size_t n;
    uint8_t *rom = load(argv[1], &n);
    if (!rom) { perror(argv[1]); return 2; }
    gb_core *g = gb_create(rom, n, NULL, 0, dmg);
    if (!g) { fprintf(stderr, "not a Game Boy ROM\n"); return 2; }

    g->serial_hook = on_serial;
    char serial[8192];
    size_t sl = 0;
    int verdict = 2;
    int16_t audio[4096 * 2];
    for (int f = 0; f < frames && verdict == 2; f++) {
        gb_run_frame(g);
        while (gb_audio(g, audio, 4096)) {}
        sl = slog_len;
        memcpy(serial, slog, sl);
        serial[sl] = 0;
        if (strstr(serial, "Passed") || strstr(serial, "passed")) verdict = 0;
        else if (strstr(serial, "Failed") || strstr(serial, "failed")) verdict = 1;
        /* blargg memory protocol */
        uint8_t *c = g->s.cram;
        if (g->cram_size >= 0x2000 && c[1] == 0xDE && c[2] == 0xB0 && c[3] == 0x61 && c[0] != 0x80) {
            if (!quiet) printf("%s", (char *)c + 4);
            verdict = c[0] ? 1 : 0;
        }
        /* mooneye: LD B,B (0x40) breakpoint with the Fibonacci registers */
        gb_state *s = &g->s;
        if (s->b == 3 && s->c == 5 && s->d == 8 && s->e == 13 && s->h == 21 && s->l == 34) verdict = 0;
        if (s->b == 0x42 && s->c == 0x42 && s->d == 0x42 && s->e == 0x42 && s->h == 0x42 && s->l == 0x42) verdict = 1;
    }
    if (!quiet && sl) printf("%s\n", serial);
    int w, h;
    const uint32_t *fb = gb_framebuffer(g, &w, &h);
    if (hash) {
        uint64_t x = 1469598103934665603ULL;
        for (int i = 0; i < w * h; i++) { x ^= fb[i] & 0xFFFFFF; x *= 1099511628211ULL; }
        printf("hash %016llx\n", (unsigned long long)x);
    }
    if (ppm) {
        FILE *o = fopen(ppm, "wb");
        fprintf(o, "P6\n%d %d\n255\n", w, h);
        for (int i = 0; i < w * h; i++) {
            uint8_t px[3] = { fb[i] >> 16, fb[i] >> 8, fb[i] };
            fwrite(px, 1, 3, o);
        }
        fclose(o);
    }
    printf("%s\n", verdict == 0 ? "PASS" : verdict == 1 ? "FAIL" : "NONE");
    gb_destroy(g);
    free(rom);
    return verdict;
}
