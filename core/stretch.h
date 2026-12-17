/* Sound, made a little longer. When the game can't keep up, the sound card runs out of
 * samples and the sound crackles; a few periods of it played twice are much harder to
 * hear. The place to go back to is the one where the waveform fits best.
 *
 * `past` is the caller's: STRETCH_PAST stereo samples, zeros at first. `out` has room for
 * n + STRETCH_PAST. With longer == 0 the samples come out as they went in. */
#ifndef STRETCH_H
#define STRETCH_H
#include <math.h>
#include <stdint.h>
#include <string.h>

#define STRETCH_PAST 1024
#define STRETCH_LEAST 240                                /* 5 ms: as far back as it goes at least */
#define STRETCH_FADE 240

static size_t stretch(int16_t *past, const int16_t *in, size_t n, int16_t *out, int longer) {
    size_t lag = 0, total;
    if (longer && n >= STRETCH_FADE && n <= 4096) {
        static const int FIT = 480;                     /* samples compared: 10 ms, every third */
        int m = (int)n < FIT ? (int)n : FIT;
        double best = -1;
        for (size_t l = STRETCH_LEAST; l <= STRETCH_PAST; l += 2) {
            int w = m < (int)l ? m : (int)l;            /* (only what's already been played) */
            double xy = 0, yy = 1, xx = 1;
            const int16_t *y = past + 2 * (STRETCH_PAST - l);
            for (int i = 0; i < w; i += 3) {
                double a = in[2 * i] + in[2 * i + 1], b = y[2 * i] + y[2 * i + 1];
                xy += a * b; yy += b * b; xx += a * a;
            }
            double fit = xy / sqrt(xx * yy);
            if (fit > best + 1e-6) { best = fit; lag = l; }
        }
    }
    total = n + lag;
    memcpy(out, past + 2 * (STRETCH_PAST - lag), lag * 4);
    memcpy(out + 2 * lag, in, n * 4);
    if (lag)
        for (int i = 0; i < STRETCH_FADE; i++)          /* out of what would have come, into what came before */
            for (int c = 0; c < 2; c++)
                out[2 * i + c] = (int16_t)((in[2 * i + c] * (STRETCH_FADE - i) + out[2 * i + c] * i) / STRETCH_FADE);
    if (total >= STRETCH_PAST) {
        memcpy(past, out + 2 * (total - STRETCH_PAST), STRETCH_PAST * 4);
    } else {
        memmove(past, past + 2 * total, (STRETCH_PAST - total) * 4);
        memcpy(past + 2 * (STRETCH_PAST - total), out, total * 4);
    }
    return total;
}
#endif
