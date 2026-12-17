/* Runs an N64 ROM with no screen through the public API and prints what the core logs:
 *
 *   build/n64_boot game.z64 [frames] [out.ppm]
 *
 * Writes the last frame to out.ppm if given. Exits 1 if the game stopped. Test ROMs that
 * report through the IS-Viewer (n64-systemtest and friends) print their results here. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "spark64.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s game.z64 [frames] [out.ppm]\n", argv[0]);
        return 2;
    }
    char err[256];
    s64_core *c = s64_open(argv[1], err, sizeof err);
    if (!c) {
        fprintf(stderr, "%s\n", err);
        return 2;
    }
    s64_set_verbose(c, 1);
    int frames = argc > 2 ? atoi(argv[2]) : 300;
    printf("%s  %s  rev %d  CIC %d  save %d\n", s64_title(c), s64_game_code(c),
           s64_rom_version(c), s64_cic(c), s64_save_type(c));
    static int16_t audio[2 * 48000];
    size_t samples = 0;
    clock_t t0 = clock();
    int f;
    for (f = 0; f < frames && !s64_halt_reason(c); f++) {
        s64_run_frame(c);
        samples += s64_audio(c, audio, 48000);
    }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    int w, h;
    const uint32_t *px = s64_screen(c, &w, &h);
    printf("%d frames in %.2fs (%.1f fps), last %dx%d, %zu audio frames\n", f, secs,
           secs > 0 ? f / secs : 0.0, w, h, samples);
    if (argc > 3) {
        FILE *o = fopen(argv[3], "wb");
        if (o) {
            fprintf(o, "P6\n%d %d\n255\n", w, h);
            for (int i = 0; i < w * h; i++) {
                unsigned char rgb[3] = { (unsigned char)(px[i] >> 16), (unsigned char)(px[i] >> 8),
                                         (unsigned char)px[i] };
                fwrite(rgb, 1, 3, o);
            }
            fclose(o);
        }
    }
    const char *why = s64_halt_reason(c);
    if (why) printf("stopped: %s\n", why);
    s64_close(c);
    return why ? 1 : 0;
}
