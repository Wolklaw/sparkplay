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
    u8 *in = mem_host_gpu(s, c[1], iw * ih * ib), *out = mem_host_gpu(s, c[2], ow * oh * ob);
    if (!in || !out) {
        n3ds_log(s, "gpu: display transfer %08x -> %08x outside memory", c[1], c[2]);
        return;
    }
    int flip = flags & 1, to_tiled = flags >> 1 & 1, scale = flags >> 24 & 3;
    pica_xfer_job j = {.in = in, .out = out, .iw = iw, .ih = ih, .ow = ow, .oh = oh,
                       .ifmt = ifmt, .ofmt = ofmt, .ib = ib, .ob = ob, .flip = flip, .tiled = to_tiled};
    /* a transfer onto itself must run in order, on one thread */
    int solo = in < out + ow * oh * ob && out < in + iw * ih * ib;
    if (flags & 8) {   /* raw copy: bytes as they are */
        j.raw = iw * ih * ib < ow * oh * ob ? iw * ih * ib : ow * oh * ob;
        pica_queue_xfer(s, &j, solo);
        return;
    }
    u32 sx = scale ? 2 : 1, sy = scale == 2 ? 2 : 1;
    if (to_tiled) sx = sy = 1;
    /* the output size is given before downscaling */
    j.ow = ow /= sx, j.oh = oh /= sy;
    j.sx = sx, j.sy = sy;
    j.w = iw / sx < ow ? iw / sx : ow, j.h = ih / sy < oh ? ih / sy : oh;
    pica_queue_xfer(s, &j, solo);
}

/* One thread's share of a display transfer: a run of rows, or of bytes for a raw copy */
void pica_xfer_part(const pica_xfer_job *j, int part, int parts) {
    if (j->raw) {
        u32 a = (u32)((u64)j->raw * (u32)part / (u32)parts), b = (u32)((u64)j->raw * (u32)(part + 1) / (u32)parts);
        if (parts == 1) memmove(j->out, j->in, j->raw);
        else memcpy(j->out + a, j->in + a, b - a);
        return;
    }
    u32 sx = j->sx, sy = j->sy, iw = j->iw, ow = j->ow, ib = j->ib, ob = j->ob;
    u32 y0 = 0, y1 = j->h;
    if (!j->bands)
        y0 = (u32)((u64)j->h * (u32)part / (u32)parts), y1 = (u32)((u64)j->h * (u32)(part + 1) / (u32)parts);
    for (u32 y = y0; y < y1; y++) {
        if (j->bands && pica_band_of(j->band0 + (y * sy >> 3), j->bands, parts) != part) continue;
        u32 oy = j->flip ? j->h - 1 - y : y;
        for (u32 x = 0; x < j->w; x++) {
            u32 acc[4] = {0};
            for (u32 dy = 0; dy < sy; dy++)
                for (u32 dx = 0; dx < sx; dx++) {
                    u32 ix = x * sx + dx, iy = y * sy + dy;
                    u32 off = j->tiled ? (iy * iw + ix) * ib : tiled_offset(ix, iy, iw, ib);
                    u8 px[4];
                    pica_decode_color(j->ifmt, j->in + off, px);
                    for (int k = 0; k < 4; k++) acc[k] += px[k];
                }
            u8 px[4];
            for (int k = 0; k < 4; k++) px[k] = (u8)(acc[k] / (sx * sy));
            u32 off = j->tiled ? tiled_offset(x, oy, ow, ob) : (oy * ow + x) * ob;
            pica_encode_color(j->ofmt, j->out + off, px);
        }
    }
}

/* GX command 2, MemoryFill: fills [start, end) with a 16-, 24- or 32-bit value */
void pica_memory_fill(n3ds *s, u32 start, u32 value, u32 end, u32 control) {
    if (!start || end <= start || end - start > 0x01000000u) return;
    u8 *p = mem_host_gpu(s, start, end - start);
    if (!p) return;
    pica_fill_job f = {.p = p, .n = end - start, .value = value, .width = control >> 8 & 3};
    pica_queue_fill(s, &f);
}

static void fill_range(const pica_fill_job *f, u32 a, u32 b) {
    u8 *p = f->p;
    u32 value = f->value;
    if (f->width == 1) {
        for (u32 i = a; i + 3 <= b; i += 3) {
            p[i] = (u8)value;
            p[i + 1] = (u8)(value >> 8);
            p[i + 2] = (u8)(value >> 16);
        }
    } else if (f->width == 0) {
        for (u32 i = a; i + 2 <= b; i += 2) {
            p[i] = (u8)value;
            p[i + 1] = (u8)(value >> 8);
        }
    } else {
        for (u32 i = a; i + 4 <= b; i += 4) memcpy(p + i, &value, 4);
    }
}

/* One thread's share of a fill: a run of whole values (12 bytes is a multiple of each),
 * or the render target's tile rows that thread draws */
void pica_fill_part(const pica_fill_job *f, int part, int parts) {
    if (f->bands) {
        for (u32 m = 0; m < f->bands; m++)
            if (pica_band_of(m, f->bands, parts) == part) fill_range(f, m * f->row, (m + 1) * f->row);
        return;
    }
    u32 units = f->n / 12;
    u32 a = (u32)((u64)units * (u32)part / (u32)parts) * 12;
    u32 b = part == parts - 1 ? f->n : (u32)((u64)units * (u32)(part + 1) / (u32)parts) * 12;
    fill_range(f, a, b);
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
        if (mem_move(s, op, ip, n) < n) {
            n3ds_log(s, "gpu: texture copy %08x -> %08x outside memory", c[1], c[2]);
            return;
        }
        done += n, ip += n, op += n, il += n, ol += n;
        if (il == iw) ip += ig, il = 0;
        if (ol == ow) op += og, ol = 0;
    }
}

/* Columns x0..x1 of a framebuffer (stored column by column, bottom row first) as RGB rows
 * from the top left of a picture cols wide */
void pica_screen_cols(const u8 *src, u32 fmt, u32 stride, u32 cols, u32 x0, u32 x1, u8 *rgb) {
    u32 bpp = pica_color_bytes(fmt);
    for (u32 x = x0; x < x1; x++) {
        const u8 *col = src + x * stride;
        for (u32 y = 0; y < 240; y++) {
            u8 px[4];
            pica_decode_color(fmt, col + (239 - y) * bpp, px);
            u8 *o = rgb + (y * cols + x) * 3;
            o[0] = px[0], o[1] = px[1], o[2] = px[2];
        }
    }
}

/* Where a screen's picture is now: its memory, format, stride and width; NULL if none */
const u8 *pica_screen_source(n3ds *s, int screen, u32 *fmt, u32 *stride, u32 *cols) {
    const u32 *fb = s->gsp.fb[screen & 1];
    *cols = screen ? 320 : 400, *fmt = fb[4] & 7, *stride = fb[3];
    if (!fb[1] || *fmt > CF_RGBA4) return NULL;
    u32 bpp = pica_color_bytes(*fmt);
    if (*stride < 240 * bpp) *stride = 240 * bpp;
    return mem_host_gpu(s, fb[1], *stride * (*cols - 1) + 240 * bpp);
}
