/* RDP tests: build command lists in C, run them through rdp.c, check pixels, write PPMs.
 * Build and run with run.sh. Output images go to the current directory (out_*.ppm). */
#include <stdio.h>
#include <stdlib.h>
#include "n64/n64.h"

static int irqs, fails;
void n64_irq_raise(n64 *n, u32 b) { (void)n; if (b == MI_INTR_DP) irqs++; }

#define W 64
#define H 48
#define FB 0x100000u
#define ZB 0x200000u
#define TX 0x300000u

static n64 *N;
static u32 cl[4096]; static int cln;
static void put(u32 a, u32 b) { cl[cln++] = a; cl[cln++] = b; }
static void run(int xbus) {
    if (xbus) {
        for (int i = 0; i < cln; i++) wbe32(N->sp.dmem + i * 4, cl[i]);
        rdp_reg_write(N, 0x0410000C, 2);
        rdp_reg_write(N, 0x04100000, 0);
        rdp_reg_write(N, 0x04100004, (u32)cln * 4);
        rdp_reg_write(N, 0x0410000C, 1);
    } else {
        for (int i = 0; i < cln; i++) wbe32(N->rdram + 0x10000 + i * 4, cl[i]);
        rdp_reg_write(N, 0x04100000, 0x10000);
        /* split the END write in the middle of a command to test the partial buffer */
        rdp_reg_write(N, 0x04100004, 0x10000 + 12);
        rdp_reg_write(N, 0x04100004, 0x10000 + (u32)cln * 4);
    }
    cln = 0;
}
static u16 px16(int x, int y) { return be16(N->rdram + FB + (y * W + x) * 2); }
static void check(const char *name, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", name); if (!ok) fails++; }
static void rgb(u16 p, int *r, int *g, int *b) { *r = (p >> 11) * 255 / 31; *g = ((p >> 6) & 31) * 255 / 31; *b = ((p >> 1) & 31) * 255 / 31; }
static int near_(u16 p, int r, int g, int b, int t) {
    int R, G, B; rgb(p, &R, &G, &B);
    return abs(R - r) <= t && abs(G - g) <= t && abs(B - b) <= t;
}
static void ppm(const char *f) {
    FILE *o = fopen(f, "wb"); fprintf(o, "P6\n%d %d\n255\n", W * 4, H * 4);
    for (int y = 0; y < H * 4; y++) for (int x = 0; x < W * 4; x++) {
        int r, g, b; rgb(px16(x / 4, y / 4), &r, &g, &b); fputc(r, o); fputc(g, o); fputc(b, o);
    }
    fclose(o);
}
static void setup(void) {
    rdp_reset(N);
    memset(N->rdram + FB, 0, W * H * 2); memset(N->rdram + ZB, 0xFF, W * H * 2);
    put(0x3F000000 | (2u << 19) | (W - 1), FB);           /* color image: RGBA 16-bit */
    put(0x3E000000, ZB);
    put(0x2D000000, (W << 14) | (H << 2));                /* scissor */
}

/* SET_OTHER_MODES: cycle type, extra bits in w0 and w1 */
static void other(int cyc, u32 w0x, u32 w1) { put(0xEF000000u | ((u32)cyc << 20) | (3u << 6) | w0x, w1); }
#define M_Z_CMP (1u << 4)
#define M_Z_UPD (1u << 5)
#define M_BILERP (1u << 13)
/* blender: pass the pixel colour through (m1a=0 in both cycles) */
static void combine(int a0, int b0, int c0, int d0, int A0, int B0, int C0, int D0,
                    int a1, int b1, int c1, int d1, int A1, int B1, int C1, int D1) {
    u32 w0 = (u32)a0 << 20 | (u32)c0 << 15 | (u32)A0 << 12 | (u32)C0 << 9 | (u32)a1 << 5 | (u32)c1;
    u32 w1 = (u32)b0 << 28 | (u32)b1 << 24 | (u32)A1 << 21 | (u32)C1 << 18 | (u32)d0 << 15 |
             (u32)B0 << 12 | (u32)D0 << 9 | (u32)d1 << 6 | (u32)B1 << 3 | (u32)D1;
    put(0x3C000000 | w0, w1);
}
/* "output = source" in both cycles */
static void combine_simple(int a, int b, int c, int d, int A, int B, int C, int D) {
    combine(a, b, c, d, A, B, C, D, a, b, c, d, A, B, C, D);
}
static void set_prim(u32 rgba) { put(0x3A000000, rgba); }
static void set_env(u32 rgba) { put(0x3B000000, rgba); }

/* 16.16 attribute block (r,g,b,a): base, d/dx, d/de, d/dy */
static void attr(const s32 base[4], const s32 dx[4], const s32 de[4], const s32 dy[4]) {
    u32 wd[16] = { 0 };
    static const int io[4] = { 0, 2, 8, 10 }, fo[4] = { 4, 6, 12, 14 };
    const s32 *q[4] = { base, dx, de, dy };
    for (int j = 0; j < 4; j++)
        for (int c = 0; c < 4; c++) {
            u32 ip = ((u32)q[j][c] >> 16) & 0xFFFF, fp = (u32)q[j][c] & 0xFFFF;
            wd[io[j] + (c >> 1)] |= (c & 1) ? ip : ip << 16;
            wd[fo[j] + (c >> 1)] |= (c & 1) ? fp : fp << 16;
        }
    for (int k = 0; k < 16; k += 2) put(wd[k], wd[k + 1]);
}

/* A triangle with apex (ax, y0) and a flat bottom at y1 spanning bl..br (pixels).
 * flags bit 2 = shade, bit 0 = z. Shade base is at the apex; gradients per pixel. */
static void tri(int flags, int ax, int y0, int y1, int bl, int br,
                const s32 sb[4], const s32 sdx[4], const s32 sdy[4], s32 z, s32 zdx, s32 zdy) {
    int h = y1 - y0;
    s32 dxh = (s32)((double)(br - ax) / h * 65536), dxm = (s32)((double)(bl - ax) / h * 65536);
    put(0x08000000 | (u32)flags << 24 | (u32)(y1 * 4), ((u32)(y1 * 4) << 16) | (u32)(y0 * 4));
    put((u32)(ax << 16), (u32)dxm);                       /* XL, DXLDy (unused here) */
    put((u32)(ax << 16), (u32)dxh);                       /* XH, DXHDy: the right edge is major */
    put((u32)(ax << 16), (u32)dxm);                       /* XM, DXMDy: the left edge */
    if (flags & 4) {
        s32 de[4];
        for (int c = 0; c < 4; c++) de[c] = (s32)(sdy[c] + (double)sdx[c] * dxh / 65536.0);
        attr(sb, sdx, de, sdy);
    }
    if (flags & 1) {
        put((u32)z, (u32)zdx);
        put((u32)(zdy + (s32)((double)zdx * dxh / 65536.0)), (u32)zdy);
    }
}

int main(void) {
    N = calloc(1, sizeof *N);
    if (!N) return 1;

    /* 1. fill rectangle, via the RSP's XBUS path */
    setup();
    other(3, 0, 0); put(0x37000000, 0xF801F801);
    put(0x36000000 | ((19 * 4) << 12) | (9 * 4), ((5 * 4) << 12) | (4 * 4));
    put(0x29000000, 0);
    run(1);
    check("fill rect inside", px16(10, 6) == 0xF801 && px16(19, 9) == 0xF801);
    check("fill rect outside", px16(2, 2) == 0 && px16(30, 6) == 0 && px16(10, 10) == 0);
    check("sync full raises DP interrupt", irqs == 1);
    ppm("out_fill.ppm");

    /* 2. shaded triangle */
    setup();
    other(0, 0, 0);
    combine_simple(0, 0, 0, 4, 7, 7, 7, 6);               /* rgb = shade, alpha = 1 */
    {
        s32 b[4] = { 128 << 16, 128 << 16, 128 << 16, 255 << 16 };
        s32 dx[4] = { 4 << 16, 0, -(4 << 16), 0 }, dy[4] = { 0, 4 << 16, 0, 0 };
        tri(4, 32, 4, 40, 8, 56, b, dx, dy, 0, 0, 0);
    }
    put(0x29000000, 0);
    run(0);
    check("shaded centre", near_(px16(32, 20), 128, 192, 128, 12));
    check("shaded right of centre", near_(px16(40, 20), 160, 192, 96, 14));
    check("shaded left of centre", near_(px16(24, 20), 96, 192, 160, 14));
    check("shaded outside", px16(4, 20) == 0 && px16(60, 20) == 0 && px16(32, 2) == 0);
    ppm("out_tri.ppm");

    /* 3. textured rectangle from a loaded 8x8 checkerboard */
    setup();
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++)
        wbe16(N->rdram + TX + (y * 8 + x) * 2, ((x ^ y) & 1) ? 0x003F : 0xF801);
    other(0, 0, 0);
    combine_simple(0, 0, 0, 1, 7, 7, 7, 1);               /* rgb = texel0, alpha = texel0 */
    put(0x3D000000 | (2u << 19) | 7, TX);                 /* texture image: 16-bit, width 8 */
    put(0x35000000 | (2u << 19) | (2u << 9), 7u << 24);   /* tile 7 for loading */
    put(0x33000000, (7u << 24) | (63u << 12) | 1024);     /* load block, 64 texels */
    put(0x35000000 | (2u << 19) | (2u << 9), 0);          /* tile 0 */
    put(0x32000000, (0u << 24) | ((7 * 4) << 12) | (7 * 4));
    put(0x24000000 | ((18 * 4) << 12) | (18 * 4), ((10 * 4) << 12) | (10 * 4));
    put(0, 0x04000400);                                   /* s=t=0, 1 texel per pixel */
    run(0);
    check("texrect texel (0,0) red", near_(px16(10, 10), 255, 0, 0, 8));
    check("texrect texel (1,0) blue", near_(px16(11, 10), 0, 0, 255, 8));
    check("texrect texel (1,1) red", near_(px16(11, 11), 255, 0, 0, 8));
    check("texrect texel (7,7) red", near_(px16(17, 17), 255, 0, 0, 8));
    check("texrect outside", px16(9, 10) == 0 && px16(19, 12) == 0);
    /* a 2x scale: s steps 0.5 texel per pixel */
    put(0x24000000 | ((50 * 4) << 12) | (30 * 4), ((34 * 4) << 12) | (14 * 4));
    put(0, 0x02000200);
    run(0);
    check("texrect 2x: 2 pixels per texel", px16(34, 14) == px16(35, 14) && px16(36, 14) == px16(37, 14) &&
          px16(34, 14) != px16(36, 14));
    ppm("out_tex.ppm");

    /* 4. z buffer: a near triangle drawn first must not be overwritten by a far one */
    setup();
    other(0, 0, M_Z_CMP | M_Z_UPD);
    combine_simple(0, 0, 0, 4, 7, 7, 7, 6);
    {
        s32 red[4] = { 255 << 16, 0, 0, 255 << 16 }, blue[4] = { 0, 0, 255 << 16, 255 << 16 }, z0[4] = { 0 };
        tri(5, 24, 6, 40, 4, 44, red, z0, z0, 0x100 << 13, 0, 0);       /* near */
        tri(5, 40, 6, 40, 20, 60, blue, z0, z0, 0x8000 << 13, 0, 0);    /* far, overlapping */
        tri(5, 40, 8, 38, 36, 44, blue, z0, z0, 0x80 << 13, 0, 0);      /* nearer than red: wins */
    }
    run(0);
    check("z: near stays in front of far", near_(px16(26, 30), 255, 0, 0, 8));
    check("z: far shows where near is absent", near_(px16(50, 38), 0, 0, 255, 8));
    check("z: nearest wins", near_(px16(40, 30), 0, 0, 255, 8));
    ppm("out_z.ppm");

    /* 5. two-cycle combine: (texel0 * prim) * env, and a fill-colour fallback */
    setup();
    other(1, 0, 0);
    /* cycle 0: (T0 - 0) * PRIM + 0 ; cycle 1: (COMBINED - 0) * ENV + 0; alpha = 1 */
    combine(1, 15, 3, 7, 7, 7, 7, 6,   0, 15, 5, 7, 7, 7, 7, 6);
    set_prim(0x808080FF); set_env(0x80FF40FF);
    put(0x3D000000 | (2u << 19) | 7, TX);
    for (int i = 0; i < 64; i++) wbe16(N->rdram + TX + i * 2, 0xFFFF);
    put(0x35000000 | (2u << 19) | (2u << 9), 7u << 24);
    put(0x33000000, (7u << 24) | (63u << 12) | 1024);
    put(0x35000000 | (2u << 19) | (2u << 9), 0);
    put(0x32000000, ((7 * 4) << 12) | (7 * 4));
    put(0x24000000 | ((18 * 4) << 12) | (18 * 4), ((10 * 4) << 12) | (10 * 4));
    put(0, 0x04000400);
    run(0);
    /* white * 128/255 * (128,255,64)/255 -> (64,128,32) */
    check("two-cycle chained combine", near_(px16(12, 12), 64, 128, 32, 14));
    ppm("out_2cyc.ppm");

    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
