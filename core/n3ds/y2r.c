/* Spark Play 3DS core: y2r:u, the YUV to RGB converter.
 *
 * Games decode video (Mobiclip and similar) to YUV on the CPU and hand the planes to
 * this hardware block to get RGB they can use as a texture. The game tells the service
 * where its Y, U and V data are and where the RGB goes (each as a DMA: unit bytes at a
 * time, skipping gap bytes after each), picks the formats and the conversion
 * coefficients, starts the conversion and waits on the transfer-end event. We convert
 * the whole image at once when it starts and signal the event right away.
 *
 * From the public description (3dbrew, "Y2R Services"):
 *   input   0 YUV 4:2:2 in three planes, 1 YUV 4:2:0 in three planes, 2 and 3 the same
 *           with 16-bit samples, 4 YUYV 4:2:2 in one stream
 *   output  0 RGBA8, 1 RGB8, 2 RGB5A1, 3 RGB565, in the GPU's texture byte order
 *   block   0 lines one after another, 1 8x8 tiles like a texture, 8 lines at a time
 *   rotation  0 none, then 90, 180 and 270 degrees clockwise. The whole picture turns, so
 *             a quarter turn sends out an image as wide as the input was tall
 *   coefficients  8 signed 8.8 values: Y, V to R, V to G, U to G, U to B, then the R, G
 *                 and B offsets (in 1/32):
 *     R = (c0 Y + c1 V + 8 c5) >> 8
 *     G = (c0 Y - c2 V - c3 U + 8 c6) >> 8
 *     B = (c0 Y + c4 U + 8 c7) >> 8 */
#include "n3ds.h"
#include "pica.h"
#include <stdlib.h>
#include <string.h>

#define MAX_W 1024
#define MAX_H 1024

/* BT.601, BT.709, and both again for video-range input (Y from 16 to 235) */
static const s16 standard[4][8] = {
    {0x100, 0x166, 0xB6, 0x58, 0x1C5, -0x166F, 0x10EE, -0x1C5B},
    {0x100, 0x193, 0x77, 0x2F, 0x1DB, -0x1933, 0xA7C, -0x1D9F},
    {0x12A, 0x198, 0xD0, 0x64, 0x204, -0x1BDE, 0x10F2, -0x229B},
    {0x12A, 0x1CA, 0x88, 0x36, 0x21C, -0x1F04, 0x99C, -0x2421},
};

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

static u8 clamp8(s32 v) { return v < 0 ? 0 : v > 255 ? 255 : (u8)v; }

/* Copies up to len bytes the game's DMA would read into host memory; returns the count */
static u32 gather(n3ds *s, const n3ds_y2r_dma *d, u8 *out, u32 len) {
    u32 total = d->size < len ? d->size : len, done = 0, va = d->addr;
    u32 unit = d->unit > 0 ? (u32)d->unit : total, gap = d->gap > 0 ? (u32)d->gap : 0;
    while (done < total) {
        u32 n = total - done < unit ? total - done : unit;
        mem_copy_in(s, out + done, va, n);
        done += n;
        va += n + gap;
    }
    return total;
}

/* The other way: writes len bytes to where the game's receiving DMA points */
static void scatter(n3ds *s, const n3ds_y2r_dma *d, const u8 *in, u32 len) {
    u32 total = d->size < len ? d->size : len, done = 0, va = d->addr;
    u32 unit = d->unit > 0 ? (u32)d->unit : total, gap = d->gap > 0 ? (u32)d->gap : 0;
    while (done < total) {
        u32 n = total - done < unit ? total - done : unit;
        mem_copy_out(s, va, in + done, n);
        done += n;
        va += n + gap;
    }
}

/* Reads the planes into Y, U and V at full width (U and V repeated as needed) */
static int read_input(n3ds *s, n3ds_y2r *y, u32 w, u32 h, u8 *py, u8 *pu, u8 *pv) {
    u32 cw = w / 2, ch = h;
    switch (y->in_fmt) {
    case 1: case 3: ch = (h + 1) / 2;   /* 4:2:0 */
        /* fall through */
    case 0: case 2: {                   /* planes, 8 or 16 bits per sample */
        u32 wide = y->in_fmt >= 2 ? 2 : 1;
        u8 *raw = calloc((size_t)w * h * wide, 1), *ru = calloc((size_t)cw * ch * wide, 1),
           *rv = calloc((size_t)cw * ch * wide, 1);
        if (!raw || !ru || !rv) {
            free(raw); free(ru); free(rv);
            return 0;
        }
        gather(s, &y->in[0], raw, w * h * wide);
        gather(s, &y->in[1], ru, cw * ch * wide);
        gather(s, &y->in[2], rv, cw * ch * wide);
        for (u32 j = 0; j < h; j++) {
            u32 cj = ch == h ? j : j / 2;
            for (u32 i = 0; i < w; i++) {
                py[j * w + i] = raw[(j * w + i) * wide];   /* 16-bit samples: the low byte */
                pu[j * w + i] = ru[(cj * cw + i / 2) * wide];
                pv[j * w + i] = rv[(cj * cw + i / 2) * wide];
            }
        }
        free(raw); free(ru); free(rv);
        return 1;
    }
    case 4: {                           /* Y0 U Y1 V */
        u8 *raw = calloc((size_t)w * h * 2, 1);
        if (!raw) return 0;
        gather(s, &y->in[3], raw, w * h * 2);
        for (u32 p = 0; p < w * h; p += 2) {
            const u8 *q = raw + p * 2;
            py[p] = q[0], py[p + 1] = q[2];
            pu[p] = pu[p + 1] = q[1];
            pv[p] = pv[p + 1] = q[3];
        }
        free(raw);
        return 1;
    }
    }
    return 0;
}

static void encode(const n3ds_y2r *y, u8 *p, u8 r, u8 g, u8 b) {
    switch (y->out_fmt) {
    case 0: p[0] = (u8)y->alpha, p[1] = b, p[2] = g, p[3] = r; break;   /* ABGR in memory */
    case 1: p[0] = b, p[1] = g, p[2] = r; break;
    case 2: {
        u16 v = (u16)((r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | (y->alpha >> 7 & 1));
        p[0] = (u8)v, p[1] = (u8)(v >> 8);
        break;
    }
    default: {
        u16 v = (u16)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        p[0] = (u8)v, p[1] = (u8)(v >> 8);
        break;
    }
    }
}

static void convert(n3ds *s) {
    n3ds_y2r *y = &s->y2r;
    u32 w = y->width, h = y->lines;
    if (!w || w > MAX_W || (w & 7) || !h || h > MAX_H) {
        n3ds_log(s, "y2r: can't convert %ux%u", w, h);
        return;
    }
    u32 bpp = y->out_fmt == 0 ? 4 : y->out_fmt == 1 ? 3 : 2;
    u32 rot = y->rotation & 3, quarter = rot & 1;
    u32 ow = quarter ? h : w, oh = quarter ? w : h;          /* the picture sent out */
    if (y->block) ow = (ow + 7) & ~7u, oh = (oh + 7) & ~7u;  /* tiles: whole 8x8 blocks */
    u8 *py = calloc((size_t)w * h, 3), *pu = py + (size_t)w * h, *pv = pu + (size_t)w * h;
    u8 *out = calloc((size_t)ow * oh, bpp);
    if (!py || !out || !read_input(s, y, w, h, py, pu, pv)) {
        free(py); free(out);
        return;
    }
    const s16 *c = y->coef;
    for (u32 j = 0; j < h; j++) {
        for (u32 i = 0; i < w; i++) {
            s32 Y = py[j * w + i], U = pu[j * w + i], V = pv[j * w + i];
            u8 r = clamp8((c[0] * Y + c[1] * V + 8 * c[5]) >> 8);
            u8 g = clamp8((c[0] * Y - c[2] * V - c[3] * U + 8 * c[6]) >> 8);
            u8 b = clamp8((c[0] * Y + c[4] * U + 8 * c[7]) >> 8);
            u32 x = rot == 0 ? i : rot == 1 ? h - 1 - j : rot == 2 ? w - 1 - i : j;
            u32 z = rot == 0 ? j : rot == 1 ? i : rot == 2 ? h - 1 - j : w - 1 - i;
            u32 at = y->block ? ((z & ~7u) * ow + (x & ~7u) * 8 + pica_morton(x & 7, z & 7))
                              : z * ow + x;
            encode(y, out + at * bpp, r, g, b);
        }
    }
    scatter(s, &y->out, out, ow * oh * bpp);
    free(py);
    free(out);
}

static void reset(n3ds_y2r *y) {
    u16 ev = y->end_event;
    memset(y, 0, sizeof *y);
    y->end_event = ev;
    y->ready = 1;
    y->alpha = 0xFF;
    memcpy(y->coef, standard[0], sizeof y->coef);
}

static void set_dma(n3ds_y2r_dma *d, const u32 *cmd) {
    d->addr = cmd[1];
    d->size = cmd[2];
    d->unit = (s16)cmd[3];
    d->gap = (s16)cmd[4];
}

void y2r_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    n3ds_y2r *y = &s->y2r;
    u32 id = cmd[0] >> 16;
    if (!y->ready) reset(y);
    switch (id) {
    case 0x0001: y->in_fmt = (u8)(cmd[1] > 4 ? 0 : cmd[1]); break;
    case 0x0003: y->out_fmt = (u8)(cmd[1] & 3); break;
    case 0x0005: y->rotation = (u8)(cmd[1] & 3); break;
    case 0x0007: y->block = (u8)(cmd[1] & 1); break;
    case 0x0009: case 0x000B: break;        /* spatial and temporal dithering: not done */
    case 0x000D: y->end_irq = (u8)(cmd[1] & 1); break;
    case 0x0010: case 0x0011: case 0x0012: case 0x0013:   /* SetSendingY, U, V, YUYV */
        set_dma(&y->in[id - 0x0010], cmd);
        break;
    case 0x0018: set_dma(&y->out, cmd); break;            /* SetReceiving */
    case 0x001A: y->width = (u16)cmd[1]; break;
    case 0x001C: y->lines = (u16)cmd[1]; break;
    case 0x001E:                                          /* SetCoefficient */
        for (int k = 0; k < 8; k++) y->coef[k] = (s16)(cmd[1 + k / 2] >> (k & 1) * 16);
        break;
    case 0x0020: memcpy(y->coef, standard[cmd[1] & 3], sizeof y->coef); break;
    case 0x0022: y->alpha = (u16)cmd[1]; break;
    case 0x0024:                                          /* SetDitheringWeightParams */
        for (int k = 0; k < 8; k++) y->dither[k] = (u16)cmd[1 + k];
        break;
    case 0x0026:                                          /* StartConversion */
        convert(s);
        if (y->end_irq && y->end_event) kernel_signal_event(s, y->end_event);
        break;
    case 0x0027: case 0x002C: break;                      /* StopConversion, DriverFinalize */
    case 0x0029: {                                        /* SetPackageParameter */
        if (s->trace) n3ds_log(s, "y2r: package %08x %08x %08x %08x", cmd[0], cmd[1], cmd[2], cmd[3]);
        y->in_fmt = (u8)(cmd[1] & 0xFF) > 4 ? 0 : (u8)(cmd[1] & 0xFF);
        y->out_fmt = (u8)(cmd[1] >> 8 & 3);
        y->rotation = (u8)(cmd[1] >> 16 & 3);
        y->block = (u8)(cmd[1] >> 24 & 1);
        y->width = (u16)cmd[2];
        y->lines = (u16)(cmd[2] >> 16);
        memcpy(y->coef, standard[cmd[3] & 3], sizeof y->coef);
        y->alpha = (u16)(cmd[3] >> 16);
        break;
    }
    case 0x002B: reset(y); break;                         /* DriverInitialize */

    case 0x0002: case 0x0004: case 0x0006: case 0x0008: case 0x000E:
    case 0x001B: case 0x001D: case 0x0023: {              /* the getters */
        u32 v = id == 0x0002 ? y->in_fmt : id == 0x0004 ? y->out_fmt : id == 0x0006 ? y->rotation
              : id == 0x0008 ? y->block : id == 0x000E ? y->end_irq : id == 0x001B ? y->width
              : id == 0x001D ? y->lines : y->alpha;
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = v;
        return;
    }
    case 0x000A: case 0x000C: case 0x0028: case 0x002A:   /* dithering off, never busy */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    case 0x0014: case 0x0015: case 0x0016: case 0x0017: case 0x0019:   /* all finished */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 1;
        return;
    case 0x000F: {                                        /* GetTransferEndEvent */
        if (!y->end_event) {
            int o = kernel_new_event(s, RESET_ONESHOT);
            if (o > 0) y->end_event = (u16)o;
        }
        u32 handle = y->end_event ? kernel_handle_to(s, y->end_event) : 0;
        reply(cmd, id, 1, 2, handle ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = 0;   /* copy one handle */
        cmd[3] = handle;
        return;
    }
    case 0x001F: case 0x0021: {                           /* GetCoefficient, GetStandardCoefficientParams */
        const s16 *c = id == 0x001F ? y->coef : standard[cmd[1] & 3];
        reply(cmd, id, 5, 0, R_OK);
        for (int k = 0; k < 4; k++) cmd[2 + k] = (u16)c[2 * k] | (u32)(u16)c[2 * k + 1] << 16;
        return;
    }
    case 0x0025:                                          /* GetDitheringWeightParams */
        reply(cmd, id, 9, 0, R_OK);
        for (int k = 0; k < 8; k++) cmd[2 + k] = y->dither[k];
        return;
    default:
        ipc_stub(s, ses, cmd);
        return;
    }
    reply(cmd, id, 1, 0, R_OK);
}
