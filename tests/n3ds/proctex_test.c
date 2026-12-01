/* Renders the 3DS core's procedural texture unit with a few settings a game could use,
 * as 256x256 PPM images, to look at by eye (no game we test with uses this unit):
 *
 *   proctex_test outdir
 *
 * The registers and tables are filled the way citro3d's C3D_ProcTex functions fill
 * them. Images: rings (sqrt(u²+v²) through a colour ramp), rings_noise (the same with
 * noise), wood (rings + noise + mirrored repeat), bricks (pulse + odd shift), and
 * alpha (separate alpha function). Coordinates run from -2 to 2 across each image. */
#include "../../core/n3ds/pica.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u32 f32tof16(float f) {
    if (f == 0) return 0;
    int e;
    float m = frexpf(fabsf(f), &e);   /* f = m * 2^e, m in [0.5, 1) */
    int ex = e - 1 + 15;
    if (ex <= 0) return 0;
    if (ex > 30) ex = 30;
    u32 mant = (u32)lrintf((m * 2.0f - 1.0f) * 1024.0f) & 0x3FF;
    return (f < 0 ? 0x8000u : 0) | (u32)ex << 10 | mant;
}

/* a 128-entry table from 129 samples, like ProcTexLut_FromArray */
static void table(u32 *out, float (*fn)(float)) {
    for (int i = 0; i < 128; i++) {
        float a = fn((float)i / 128.0f), b = fn((float)(i + 1) / 128.0f);
        a = a < 0 ? 0 : a > 1 ? 1 : a, b = b < 0 ? 0 : b > 1 ? 1 : b;
        u32 cur = (u32)(0xFFF * a), next = (u32)(0xFFF * b);
        out[i] = cur | ((next - cur) & 0xFFF) << 12;
    }
}

static float ident(float x) { return x; }
static float smooth(float x) { return 3 * x * x - 2 * x * x * x; }
static float bands(float x) { return 0.5f + 0.5f * sinf(x * 6.2831853f * 4); }

/* colours plus half-step differences, like ProcTexColorLut_Write */
static void colors(n3ds_pica *p, const u32 *in, int offset, int width) {
    u32 *col = p->proc_lut[4], *dif = p->proc_lut[5];
    for (int i = 0; i < width; i++) col[offset + i] = in[i];
    for (int i = 0; i < width; i++) {
        u32 d = 0;
        if (i < width - 1)
            for (int k = 0; k < 32; k += 8) {
                s32 c = (s32)(in[i] >> k & 0xFF), n = (s32)(in[i + 1] >> k & 0xFF);
                d |= (u32)((n - c) >> 1 & 0xFF) << k;
            }
        dif[offset + i] = d;
    }
}

static void setup(n3ds_pica *p, u32 uclamp, u32 vclamp, u32 rgbf, u32 af, int sep, int noise,
                  u32 ushift, u32 vshift, int filter, int width, int offset) {
    p->regs[0x080] = 1u << 10;
    p->regs[0x0A8] = uclamp | vclamp << 3 | rgbf << 6 | af << 10 | (u32)sep << 14 | (u32)noise << 15 |
                     ushift << 16 | vshift << 18;
    p->regs[0x0AC] = (u32)filter | 0x60u << 3 | (u32)width << 11;
    p->regs[0x0AD] = (u32)offset | 0xE0C080u << 8;
    if (noise) {
        float ampl = 0.12f, freq = 0.6f, phase = 0.1f;
        u32 a = (u32)(s32)(ampl * 0x1000) & 0xFFFF;
        p->regs[0x0A9] = a | f32tof16(phase) << 16;
        p->regs[0x0AA] = a | f32tof16(phase) << 16;
        p->regs[0x0AB] = f32tof16(freq) | f32tof16(freq) << 16;
    }
}

static int render(n3ds_pica *p, const char *dir, const char *name) {
    pica_proctex *pt = calloc(1, sizeof *pt);
    pica_proctex_setup(p, pt);
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); free(pt); return 1; }
    fprintf(f, "P6\n256 256\n255\n");
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            float u = (float)x / 64.0f - 2.0f, v = (float)y / 64.0f - 2.0f;
            float d = 1.0f / 64.0f;
            float lod = pica_proctex_needs_lod(pt) ? pica_proctex_lod(pt, u, v, u + d, v, u, v + d) : 0;
            u8 c[4];
            pica_proctex_sample(pt, u, v, lod, c);
            /* alpha shown over a checkerboard */
            int bg = ((x >> 4) ^ (y >> 4)) & 1 ? 200 : 60;
            u8 o[3];
            for (int k = 0; k < 3; k++) o[k] = (u8)((c[k] * c[3] + bg * (255 - c[3])) / 255);
            fwrite(o, 1, 3, f);
        }
    fclose(f);
    free(pt);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s outdir\n", argv[0]);
        return 2;
    }
    n3ds_pica *p = calloc(1, sizeof *p);
    if (!p) return 1;
    /* a 128-entry ramp: dark brown to light tan, and blue to white for the bricks */
    u32 ramp[128], cool[128];
    for (int i = 0; i < 128; i++) {
        float t = (float)i / 127.0f;
        ramp[i] = (u32)(90 + 120 * t) | (u32)(50 + 110 * t) << 8 | (u32)(20 + 80 * t) << 16 | 0xFFu << 24;
        cool[i] = (u32)(40 + 215 * t) | (u32)(60 + 195 * t) << 8 | (u32)(160 + 95 * t) << 16 | 0xFFu << 24;
    }
    colors(p, ramp, 0, 128);
    table(p->proc_lut[0], smooth);
    int bad = 0;

    table(p->proc_lut[2], bands);
    setup(p, 1, 1, 6, 0, 0, 0, 0, 0, 1, 128, 0);
    bad |= render(p, argv[1], "rings");
    setup(p, 1, 1, 6, 0, 0, 1, 0, 0, 1, 128, 0);
    bad |= render(p, argv[1], "rings_noise");

    table(p->proc_lut[2], ident);
    setup(p, 3, 3, 6, 0, 0, 1, 0, 0, 1, 128, 0);
    bad |= render(p, argv[1], "wood");

    colors(p, cool, 0, 128);
    setup(p, 2, 2, 7, 0, 0, 0, 1, 0, 0, 128, 0);
    bad |= render(p, argv[1], "bricks");

    colors(p, ramp, 0, 128);
    table(p->proc_lut[3], smooth);
    setup(p, 1, 1, 4, 6, 1, 0, 0, 0, 1, 128, 0);
    bad |= render(p, argv[1], "alpha");
    free(p);
    return bad;
}
