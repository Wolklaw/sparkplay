/* Headless GBA test runner.
 *   run ROM [-b bios.bin] [-n frames] [-o out.ppm] [-k keys@frame ...] [-q]
 * Runs N frames, prints an FNV-1a hash of the last frame, r12 (jsmolka tests leave the
 * failed test number there, 0 = all passed), and the measured emulation speed. */
#define _POSIX_C_SOURCE 200809L
#define GBA_INTERNAL
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../core/gba/gba.h"

static uint8_t *load(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(l ? (size_t)l : 1);
    if (fread(b, 1, (size_t)l, f) != (size_t)l) { fclose(f); free(b); return NULL; }
    fclose(f);
    *n = (size_t)l;
    return b;
}

static double secs(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv) {
    const char *romp = NULL, *biosp = NULL, *outp = NULL;
    int frames = 300, quiet = 0, nk = 0;
    struct { int frame; uint32_t keys; } kev[32];
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-b") && i + 1 < argc) biosp = argv[++i];
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "-q")) quiet = 1;
        else if (!strcmp(argv[i], "-k") && i + 1 < argc && nk < 32) {
            /* -k 0x8@120 : hold START from frame 120 (until the next -k) */
            char *at = strchr(argv[++i], '@');
            kev[nk].keys = (uint32_t)strtoul(argv[i], NULL, 0);
            kev[nk].frame = at ? atoi(at + 1) : 0;
            nk++;
        } else romp = argv[i];
    }
    if (!romp) { fprintf(stderr, "usage: run ROM [-b bios] [-n frames] [-o out.ppm] [-k keys@frame] [-q]\n"); return 2; }
    size_t rn, bn = 0;
    uint8_t *rom = load(romp, &rn), *bios = NULL;
    if (!rom) { perror(romp); return 2; }
    if (biosp && !(bios = load(biosp, &bn))) { perror(biosp); return 2; }
    if (!gba_detect(rom, rn)) { fprintf(stderr, "not a GBA ROM\n"); return 2; }
    gba_core *c = gba_create(rom, rn, bios, bn, 0);
    if (!c) { fprintf(stderr, "create failed\n"); return 2; }

    int16_t audio[4096 * 2];
    size_t samples = 0;
    double t0 = secs();
    for (int f = 0; f < frames; f++) {
        for (int k = 0; k < nk; k++) if (kev[k].frame == f) gba_set_keys(c, kev[k].keys);
        gba_run_frame(c);
        size_t got;
        while ((got = gba_audio(c, audio, 4096)) > 0) samples += got;
    }
    double dt = secs() - t0;

    int w, h;
    const uint32_t *fb = gba_framebuffer(c, &w, &h);
    uint32_t hash = 2166136261u;
    for (int i = 0; i < w * h; i++) { hash ^= fb[i]; hash *= 16777619u; }
    if (outp) {
        FILE *o = fopen(outp, "wb");
        if (o) {
            fprintf(o, "P6\n%d %d\n255\n", w, h);
            for (int i = 0; i < w * h; i++) {
                uint8_t px[3] = {(uint8_t)(fb[i] >> 16), (uint8_t)(fb[i] >> 8), (uint8_t)fb[i]};
                fwrite(px, 1, 3, o);
            }
            fclose(o);
        }
    }
    if (!quiet) {
        printf("title    %s\n", gba_title(c));
        printf("hash     %08x\n", hash);
        printf("r12      %u\n", c->s.r[12]);
        printf("pc       %08x  cpsr %08x  halted %d\n", c->s.pc, c->s.cpsr, c->s.halted);
        printf("audio    %zu frames (%.0f/s emulated)\n", samples, samples / (frames / 59.7275));
        printf("speed    %.0f fps (%.1fx)\n", frames / dt, frames / dt / 59.7275);
    } else {
        printf("%08x %u\n", hash, c->s.r[12]);
    }
    gba_destroy(c);
    free(rom);
    free(bios);
    return 0;
}
