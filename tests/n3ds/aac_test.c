/* Decodes an ADTS AAC file with the 3DS core's decoder and writes raw 16-bit stereo
 * (interleaved, little-endian) for comparison with another decoder's output.
 *
 *   aac_test in.aac out.raw */
#include "../../core/n3ds/aac.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s in.aac out.raw\n", argv[0]);
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *data = malloc(size > 0 ? (size_t)size : 1);
    if (!data || fread(data, 1, (size_t)size, f) != (size_t)size) { fclose(f); return 1; }
    fclose(f);
    FILE *o = fopen(argv[2], "wb");
    if (!o) { perror(argv[2]); return 1; }
    aac_dec *d = aac_new();
    static s16 l[4 * AAC_FRAME], r[4 * AAC_FRAME], out[8 * AAC_FRAME];
    long pos = 0, frames = 0, bad = 0;
    aac_info info = {0};
    while (pos + 7 <= size) {
        int n = aac_decode_adts(d, data + pos, (u32)(size - pos), l, r, 4 * AAC_FRAME, &info);
        if (info.frame_bytes < 7) break;
        if (n < 0) {
            bad++;
            n = AAC_FRAME;   /* keep the timeline: silence for a frame that failed */
            for (int i = 0; i < n; i++) l[i] = r[i] = 0;
        }
        for (int i = 0; i < n; i++) {
            out[2 * i] = l[i];
            out[2 * i + 1] = r[i];
        }
        fwrite(out, 4, (size_t)n, o);
        pos += info.frame_bytes;
        frames++;
    }
    fclose(o);
    aac_free(d);
    fprintf(stderr, "%ld frames, %ld failed, %d Hz, %d channels\n", frames, bad, info.sample_rate,
            info.channels);
    free(data);
    return bad ? 1 : 0;
}
