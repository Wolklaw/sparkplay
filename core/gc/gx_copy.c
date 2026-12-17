/* EFB copies: to the XFB (YUYV) and to textures, plus the EFB clear. */
#include "gc/gc.h"

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void yuv_pair(u32 p0, u32 p1, u8 *o) {
    int r0 = (p0 >> 16) & 255, g0 = (p0 >> 8) & 255, b0 = p0 & 255;
    int r1 = (p1 >> 16) & 255, g1 = (p1 >> 8) & 255, b1 = p1 & 255;
    int y0 = 16 + (66 * r0 + 129 * g0 + 25 * b0) / 256, y1 = 16 + (66 * r1 + 129 * g1 + 25 * b1) / 256;
    int r = (r0 + r1) / 2, gg = (g0 + g1) / 2, b = (b0 + b1) / 2;
    int u = 128 + (-38 * r - 74 * gg + 112 * b) / 256, v = 128 + (112 * r - 94 * gg - 18 * b) / 256;
    o[0] = (u8)clampi(y0, 0, 255); o[1] = (u8)clampi(u, 0, 255);
    o[2] = (u8)clampi(y1, 0, 255); o[3] = (u8)clampi(v, 0, 255);
}

void gx_efb_clear(gc *g) {
    struct gx_state *x = &g->gx;
    u32 ca = x->bp[0x4F], cb = x->bp[0x50], z = x->bp[0x51] & 0xFFFFFF;
    u32 col = (ca & 0xFF00) << 16 | (ca & 0xFF) << 16 | (cb & 0xFF00) | (cb & 0xFF);
    u32 cm = x->bp[0x41];
    u32 keep = 0;
    if (!((cm >> 3) & 1)) keep |= 0x00FFFFFFu;
    if (!((cm >> 4) & 1)) keep |= 0xFF000000u;
    int zu = (x->bp[0x40] >> 4) & 1;
    /* the rectangle that was copied, no more */
    int x0 = (int)(x->bp[0x49] & 0x3FF), y0 = (int)((x->bp[0x49] >> 10) & 0x3FF);
    int x1 = x0 + (int)(x->bp[0x4A] & 0x3FF) + 1, y1 = y0 + (int)((x->bp[0x4A] >> 10) & 0x3FF) + 1;
    if (x1 > GX_EFB_W) x1 = GX_EFB_W;
    if (y1 > GX_EFB_H) y1 = GX_EFB_H;
    for (int py = y0; py < y1; py++)
        for (int i = py * GX_EFB_W + x0; i < py * GX_EFB_W + x1; i++) {
            g->efb_c[i] = (g->efb_c[i] & keep) | (col & ~keep);
            if (zu) g->efb_z[i] = z;
        }
}

static u32 src_px(gc *g, int x, int y, int depth, int force_a) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= GX_EFB_W) x = GX_EFB_W - 1;
    if (y >= GX_EFB_H) y = GX_EFB_H - 1;
    if (depth) return g->efb_z[y * GX_EFB_W + x] & 0xFFFFFF;
    u32 p = g->efb_c[y * GX_EFB_W + x];
    return force_a ? p | 0xFF000000u : p;
}

static u32 src_avg(gc *g, int x, int y, int force_a) {
    u32 s[4] = { src_px(g, x, y, 0, force_a), src_px(g, x + 1, y, 0, force_a), src_px(g, x, y + 1, 0, force_a), src_px(g, x + 1, y + 1, 0, force_a) };
    u32 o = 0;
    for (int sh = 0; sh < 32; sh += 8) o |= (((s[0] >> sh & 255) + (s[1] >> sh & 255) + (s[2] >> sh & 255) + (s[3] >> sh & 255) + 2) / 4) << sh;
    return o;
}

void gx_efb_copy(gc *g, u32 ctrl) {
    if (g->gl) { gx_gl_copy(g, ctrl); return; }
    struct gx_state *x = &g->gx;
    int sx = (int)(x->bp[0x49] & 0x3FF), sy = (int)((x->bp[0x49] >> 10) & 0x3FF);
    int w = (int)(x->bp[0x4A] & 0x3FF) + 1, h = (int)((x->bp[0x4A] >> 10) & 0x3FF) + 1;
    u32 dst = (x->bp[0x4B] & 0x1FFFFF) << 5;
    u32 stride = (x->bp[0x4D] & 0x3FF) * 32;
    int ysc = (int)(x->bp[0x4E] & 0x1FF);
    int pfmt = x->bp[0x43] & 7, depth = pfmt == 3, force_a = pfmt == 0;
    x->copies++;
    if (ctrl & 0x4000) {                                /* to the XFB */
        if (!ysc) ysc = 256;
        int dh = h * 256 / ysc;
        for (int dy = 0; dy < dh; dy++) {
            int row = sy + dy * ysc / 256;
            u32 a = dst + (u32)dy * stride;
            if (a + (u32)w * 2 > MEM1_SIZE) break;
            gc_dirty(g, a, (u32)w * 2);
            for (int px = 0; px + 1 < w; px += 2)
                yuv_pair(src_px(g, sx + px, row, 0, 1), src_px(g, sx + px + 1, row, 0, 1), g->mem1 + a + (u32)px * 2);
        }
        x->frames_drawn++;
    } else if (dst && stride) {                         /* to a texture */
        u32 fmt = ((ctrl >> 4) & 7) | (((ctrl >> 3) & 1) << 3);
        int inten = (ctrl >> 15) & 1 & !depth;
        int bw = 4, bh = 4, by = 32;
        switch (fmt) {
        case 0: bw = 8; bh = 8; break;                                  /* 4 bits a texel */
        case 1: case 2: case 7: case 8: case 9: case 0xA: bw = 8; break; /* 8 */
        case 6: by = 64; break;                                         /* 32 */
        default: break;                                                 /* 16 */
        }
        int half = (ctrl >> 9) & 1;                     /* the mipmap copy: half size, a 2x2 average of the source */
        if (half) { w = (w + 1) / 2; h = (h + 1) / 2; }
        int bx = (w + bw - 1) / bw, byn = (h + bh - 1) / bh;
        /* Destination: block rows are stride apart; one block row of bx blocks is bx*by bytes */
        for (int j = 0; j < byn; j++) for (int i = 0; i < bx; i++) {
            u32 a = dst + (u32)j * stride + (u32)i * (u32)by;
            if (a + (u32)by > MEM1_SIZE) continue;
            u8 *o = g->mem1 + a;
            gc_dirty(g, a, (u32)by);
            for (int py = 0; py < bh; py++) for (int pxx = 0; pxx < bw; pxx++) {
                int tx = i * bw + pxx, ty = j * bh + py;
                u32 p;
                if (half && !depth) p = src_avg(g, sx + tx * 2, sy + ty * 2, force_a);
                else p = src_px(g, sx + (half ? tx * 2 : tx), sy + (half ? ty * 2 : ty), depth, force_a);
                /* a depth copy sees the 24 bits as red (the high byte), green and blue */
                int r = (p >> 16) & 255, gg = (p >> 8) & 255, b = p & 255, al = depth ? 255 : p >> 24;
                if (inten) {                            /* Y, U, V in place of red, green, blue */
                    int yy = 16 + ((66 * r + 129 * gg + 25 * b + 128) >> 8);
                    int u = 128 + ((-38 * r - 74 * gg + 112 * b + 128) >> 8), v = 128 + ((112 * r - 94 * gg - 18 * b + 128) >> 8);
                    r = yy; gg = clampi(u, 0, 255); b = clampi(v, 0, 255);
                }
                int k = py * bw + pxx;
                switch (fmt) {
                case 0: o[k >> 1] = (u8)((k & 1) ? ((o[k >> 1] & 0xF0) | (r >> 4)) : (r & 0xF0) | (o[k >> 1] & 15)); break;
                case 1: case 8: o[k] = (u8)r; break;
                case 2: o[k] = (u8)((al & 0xF0) | (r >> 4)); break;
                case 3: o[k * 2] = (u8)al; o[k * 2 + 1] = (u8)r; break;
                case 4: wbe16(o + k * 2, (u16)((r >> 3) << 11 | (gg >> 2) << 5 | (b >> 3))); break;
                case 5:
                    if (al >= 0xE0) wbe16(o + k * 2, (u16)(0x8000 | (r >> 3) << 10 | (gg >> 3) << 5 | (b >> 3)));
                    else wbe16(o + k * 2, (u16)((al >> 5) << 12 | (r >> 4) << 8 | (gg >> 4) << 4 | (b >> 4)));
                    break;
                case 6: o[k * 2] = (u8)al; o[k * 2 + 1] = (u8)r; o[32 + k * 2] = (u8)gg; o[32 + k * 2 + 1] = (u8)b; break;
                case 7: o[k] = (u8)al; break;
                case 9: o[k] = (u8)gg; break;
                case 0xA: o[k] = (u8)b; break;
                case 0xB: o[k * 2] = (u8)gg; o[k * 2 + 1] = (u8)r; break;
                case 0xC: o[k * 2] = (u8)b; o[k * 2 + 1] = (u8)gg; break;
                default: break;
                }
            }
        }
    }
    if (ctrl & 0x800) gx_efb_clear(g);
}
