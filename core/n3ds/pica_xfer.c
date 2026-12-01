/* Spark Play 3DS core: the GPU's transfer engine and the screens.
 *
 * The GPU draws into tiled buffers: 8x8 pixel tiles, pixels inside a tile in Z order.
 * The screens read plain rows. A display transfer converts between the two (and between
 * colour formats, optionally halving the size for anti-aliasing); a texture copy moves
 * bytes with gaps between lines (3dbrew, "GPU/External Registers", "GSP Shared Memory").
 *
 * The screens are 240 pixels tall, stored sideways: each column of the picture is one
 * line in memory, starting at the bottom of the screen. */
#include "pica.h"
#include <string.h>

/* Colour formats shared by framebuffers and transfers */
enum { CF_RGBA8, CF_RGB8, CF_RGB565, CF_RGB5A1, CF_RGBA4 };

u32 pica_color_bytes(u32 fmt) {
    switch (fmt) {
    case CF_RGBA8: return 4;
    case CF_RGB8: return 3;
    default: return 2;
    }
}

static u8 x5(u32 v) { return (u8)(v << 3 | v >> 2); }
static u8 x6(u32 v) { return (u8)(v << 2 | v >> 4); }
static u8 x4(u32 v) { return (u8)(v * 0x11); }

void pica_decode_color(u32 fmt, const u8 *p, u8 c[4]) {
    u32 v;
    switch (fmt) {
    case CF_RGBA8:   /* stored as the word 0xRRGGBBAA */
        c[0] = p[3], c[1] = p[2], c[2] = p[1], c[3] = p[0];
        return;
    case CF_RGB8:
        c[0] = p[2], c[1] = p[1], c[2] = p[0], c[3] = 255;
        return;
    case CF_RGB565:
        v = (u32)p[0] | (u32)p[1] << 8;
        c[0] = x5(v >> 11), c[1] = x6(v >> 5 & 0x3F), c[2] = x5(v & 0x1F), c[3] = 255;
        return;
    case CF_RGB5A1:
        v = (u32)p[0] | (u32)p[1] << 8;
        c[0] = x5(v >> 11), c[1] = x5(v >> 6 & 0x1F), c[2] = x5(v >> 1 & 0x1F);
        c[3] = v & 1 ? 255 : 0;
        return;
    case CF_RGBA4:
        v = (u32)p[0] | (u32)p[1] << 8;
        c[0] = x4(v >> 12), c[1] = x4(v >> 8 & 0xF), c[2] = x4(v >> 4 & 0xF), c[3] = x4(v & 0xF);
        return;
    }
    c[0] = c[1] = c[2] = 0, c[3] = 255;
}

void pica_encode_color(u32 fmt, u8 *p, const u8 c[4]) {
    u32 v;
    switch (fmt) {
    case CF_RGBA8:
        p[0] = c[3], p[1] = c[2], p[2] = c[1], p[3] = c[0];
        return;
    case CF_RGB8:
        p[0] = c[2], p[1] = c[1], p[2] = c[0];
        return;
    case CF_RGB565:
        v = (u32)(c[0] >> 3) << 11 | (u32)(c[1] >> 2) << 5 | c[2] >> 3;
        break;
    case CF_RGB5A1:
        v = (u32)(c[0] >> 3) << 11 | (u32)(c[1] >> 3) << 6 | (u32)(c[2] >> 3) << 1 | c[3] >> 7;
        break;
    case CF_RGBA4:
        v = (u32)(c[0] >> 4) << 12 | (u32)(c[1] >> 4) << 8 | (u32)(c[2] >> 4) << 4 | c[3] >> 4;
        break;
    default:
        return;
    }
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

/* Byte offset of pixel (x, y) in a tiled buffer `width` pixels wide */
static u32 tiled_offset(u32 x, u32 y, u32 width, u32 bpp) {
    u32 tile = (y >> 3) * (width >> 3) + (x >> 3);
    return (tile * 64 + pica_morton(x & 7, y & 7)) * bpp;
}

/* GX command 3, DisplayTransfer: input, output, input size, output size, flags.
 * Sizes are width | height << 16. Flags: bit 0 flip vertically, bit 1 the output is tiled
 * (input linear), bit 3 copy raw, bits 8-10 input format, 12-14 output format, bits
 * 24-25 downscale (1 = halve the width, 2 = halve both). */
void pica_display_transfer(n3ds *s, const u32 *c) {
    u32 iw = c[3] & 0xFFFF, ih = c[3] >> 16, ow = c[4] & 0xFFFF, oh = c[4] >> 16;
    u32 flags = c[5];
    u32 ifmt = flags >> 8 & 7, ofmt = flags >> 12 & 7;
    if (ifmt > CF_RGBA4 || ofmt > CF_RGBA4 || !iw || !ih || !ow || !oh) return;
    u32 ib = pica_color_bytes(ifmt), ob = pica_color_bytes(ofmt);
    u8 *in = mem_host(s, c[1], iw * ih * ib), *out = mem_host(s, c[2], ow * oh * ob);
    if (!in || !out) {
        n3ds_log(s, "gpu: display transfer %08x -> %08x outside memory", c[1], c[2]);
        return;
    }
    int flip = flags & 1, to_tiled = flags >> 1 & 1, scale = flags >> 24 & 3;
    if (flags & 8) {   /* raw copy: bytes as they are */
        u32 n = iw * ih * ib < ow * oh * ob ? iw * ih * ib : ow * oh * ob;
        memmove(out, in, n);
        return;
    }
    u32 sx = scale ? 2 : 1, sy = scale == 2 ? 2 : 1;
    if (to_tiled) sx = sy = 1;
    /* the output size is given before downscaling */
    ow /= sx, oh /= sy;
    u32 w = iw / sx < ow ? iw / sx : ow, h = ih / sy < oh ? ih / sy : oh;
    for (u32 y = 0; y < h; y++) {
        u32 oy = flip ? h - 1 - y : y;
        for (u32 x = 0; x < w; x++) {
            u32 acc[4] = {0};
            for (u32 dy = 0; dy < sy; dy++)
                for (u32 dx = 0; dx < sx; dx++) {
                    u32 ix = x * sx + dx, iy = y * sy + dy;
                    u32 off = to_tiled ? (iy * iw + ix) * ib : tiled_offset(ix, iy, iw, ib);
                    u8 px[4];
                    pica_decode_color(ifmt, in + off, px);
                    for (int k = 0; k < 4; k++) acc[k] += px[k];
                }
            u8 px[4];
            for (int k = 0; k < 4; k++) px[k] = (u8)(acc[k] / (sx * sy));
            u32 off = to_tiled ? tiled_offset(x, oy, ow, ob) : (oy * ow + x) * ob;
            pica_encode_color(ofmt, out + off, px);
        }
    }
}

/* GX command 4, TextureCopy: input, output, size in bytes, input line width | gap << 16,
 * output line width | gap << 16 (both in 16-byte units), flags */
void pica_texture_copy(n3ds *s, const u32 *c) {
    u32 size = c[3];
    u32 iw = (c[4] & 0xFFFF) * 16, ig = (c[4] >> 16) * 16;
    u32 ow = (c[5] & 0xFFFF) * 16, og = (c[5] >> 16) * 16;
    if (!iw) iw = size, ig = 0;
    if (!ow) ow = size, og = 0;
    u32 ip = c[1], op = c[2], done = 0, il = 0, ol = 0;
    while (done < size) {
        u32 n = size - done;
        if (n > iw - il) n = iw - il;
        if (n > ow - ol) n = ow - ol;
        u8 *a = mem_host(s, ip, n), *b = mem_host(s, op, n);
        if (!a || !b) {
            n3ds_log(s, "gpu: texture copy %08x -> %08x outside memory", c[1], c[2]);
            return;
        }
        memmove(b, a, n);
        done += n, ip += n, op += n, il += n, ol += n;
        if (il == iw) ip += ig, il = 0;
        if (ol == ow) op += og, ol = 0;
    }
}

/* The picture on a screen (0 = top, 400x240; 1 = bottom, 320x240) as RGB rows from the
 * top left. Returns 0 if the game hasn't shown anything there yet. */
int n3ds_screen(n3ds *s, int screen, u8 *rgb) {
    const u32 *fb = s->gsp.fb[screen & 1];
    u32 cols = screen ? 320 : 400, fmt = fb[4] & 7, stride = fb[3];
    if (!fb[1] || fmt > CF_RGBA4) return 0;
    u32 bpp = pica_color_bytes(fmt);
    if (stride < 240 * bpp) stride = 240 * bpp;
    u8 *src = mem_host(s, fb[1], stride * (cols - 1) + 240 * bpp);
    if (!src) return 0;
    for (u32 x = 0; x < cols; x++) {
        const u8 *col = src + x * stride;
        for (u32 y = 0; y < 240; y++) {
            u8 px[4];
            pica_decode_color(fmt, col + (239 - y) * bpp, px);
            u8 *o = rgb + (y * cols + x) * 3;
            o[0] = px[0], o[1] = px[1], o[2] = px[2];
        }
    }
    return 1;
}
