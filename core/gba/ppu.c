/* PPU: line timing, modes 0-5, sprites, windows, mosaic and colour effects.
 * A line is drawn in one go at the start of its HBlank. */
#define GBA_INTERNAL
#include <string.h>
#include "gba.h"

#define TRANSP 0x8000

static const u8 obj_w[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
static const u8 obj_h[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};

void ppu_reset(G *g) {
    g->s.line = 0;
    g->s.in_hblank = 0;
    gba_schedule(g, EV_PPU, 960);
}

static inline u32 to_rgb(u16 c) {
    u32 r = c & 31, gg = (c >> 5) & 31, b = (c >> 10) & 31;
    r = (r << 3) | (r >> 2);
    gg = (gg << 3) | (gg >> 2);
    b = (b << 3) | (b >> 2);
    return r << 16 | gg << 8 | b;
}

static void render_text(G *g, int n, u16 *out) {
    u16 cnt = IO(0x08 + 2 * n);
    u32 charbase = ((cnt >> 2) & 3) * 0x4000;
    u32 screenbase = ((cnt >> 8) & 31) * 0x800;
    int c256 = (cnt >> 7) & 1;
    int size = cnt >> 14;
    int wmask = (size & 1) ? 511 : 255, hmask = (size & 2) ? 511 : 255;
    int hofs = IO(0x10 + 4 * n) & 0x1FF, vofs = IO(0x12 + 4 * n) & 0x1FF;
    int line = g->s.line;
    int mos = (cnt & 0x40) != 0;
    int mh = (IO(0x4C) & 15) + 1, mv = ((IO(0x4C) >> 4) & 15) + 1;
    if (mos) line -= line % mv;
    int y = (line + vofs) & hmask;
    const u8 *vram = g->s.vram;
    const u8 *pram = g->s.pram;
    for (int x = 0; x < GBA_W; x++) {
        int xs = mos ? x - x % mh : x;
        int sx = (xs + hofs) & wmask;
        int block = 0;
        if (sx >= 256) block += 1;
        if (y >= 256) block += (size == 3) ? 2 : 1;
        u32 ea = screenbase + block * 0x800 + ((y & 255) >> 3) * 64 + ((sx & 255) >> 3) * 2;
        u16 e = rd16(vram + (ea & 0xFFFF));
        int tile = e & 0x3FF;
        int px = (sx & 7) ^ ((e & 0x400) ? 7 : 0);
        int py = (y & 7) ^ ((e & 0x800) ? 7 : 0);
        u16 col = TRANSP;
        if (c256) {
            u32 a = charbase + tile * 64 + py * 8 + px;
            if (a < 0x10000) {
                u8 idx = vram[a];
                if (idx) col = rd16(pram + idx * 2);
            }
        } else {
            u32 a = charbase + tile * 32 + py * 4 + (px >> 1);
            if (a < 0x10000) {
                u8 idx = (vram[a] >> ((px & 1) * 4)) & 15;
                if (idx) col = rd16(pram + ((e >> 12) * 16 + idx) * 2);
            }
        }
        out[x] = col & 0x7FFF ? col & 0xFFFF : col;
    }
}

static void render_affine(G *g, int n, u16 *out) {
    u16 cnt = IO(0x08 + 2 * n);
    u32 charbase = ((cnt >> 2) & 3) * 0x4000;
    u32 screenbase = ((cnt >> 8) & 31) * 0x800;
    int size = 128 << (cnt >> 14);
    int wrap = (cnt >> 13) & 1;
    int k = n - 2;
    s32 pa = (s16)IO(0x20 + 0x10 * k), pc = (s16)IO(0x24 + 0x10 * k);
    s32 rx = g->s.bgx[k], ry = g->s.bgy[k];
    int mos = (cnt & 0x40) != 0;
    int mh = (IO(0x4C) & 15) + 1;
    const u8 *vram = g->s.vram;
    for (int x = 0; x < GBA_W; x++) {
        int xs = mos ? x - x % mh : x;
        s32 tx = (rx + pa * xs) >> 8, ty = (ry + pc * xs) >> 8;
        if (wrap) { tx &= size - 1; ty &= size - 1; }
        else if (tx < 0 || ty < 0 || tx >= size || ty >= size) { out[x] = TRANSP; continue; }
        u8 tile = vram[(screenbase + (ty >> 3) * (size >> 3) + (tx >> 3)) & 0xFFFF];
        u32 a = charbase + tile * 64 + (ty & 7) * 8 + (tx & 7);
        u8 idx = a < 0x10000 ? vram[a] : 0;
        out[x] = idx ? rd16(g->s.pram + idx * 2) : TRANSP;
    }
}

static void render_bitmap(G *g, int mode, u16 *out) {
    s32 pa = (s16)IO(0x20), pc = (s16)IO(0x24);
    s32 rx = g->s.bgx[0], ry = g->s.bgy[0];
    int w = mode == 5 ? 160 : 240, h = mode == 5 ? 128 : 160;
    u32 base = (mode != 3 && (IO(0) & 0x10)) ? 0xA000 : 0;
    u16 cnt = IO(0x0C);
    int mos = (cnt & 0x40) != 0;
    int mh = (IO(0x4C) & 15) + 1;
    for (int x = 0; x < GBA_W; x++) {
        int xs = mos ? x - x % mh : x;
        s32 tx = (rx + pa * xs) >> 8, ty = (ry + pc * xs) >> 8;
        if (tx < 0 || ty < 0 || tx >= w || ty >= h) { out[x] = TRANSP; continue; }
        if (mode == 4) {
            u8 idx = g->s.vram[base + ty * 240 + tx];
            out[x] = idx ? rd16(g->s.pram + idx * 2) : TRANSP;
        } else {
            out[x] = rd16(g->s.vram + base + (ty * w + tx) * 2) & 0x7FFF;
        }
    }
}

typedef struct {
    u16 col[GBA_W];
    u8 prio[GBA_W];
    u8 semi[GBA_W];
    u8 win[GBA_W];
} obj_line;

static void render_objs(G *g, obj_line *ol) {
    for (int x = 0; x < GBA_W; x++) { ol->col[x] = TRANSP; ol->prio[x] = 4; ol->semi[x] = 0; ol->win[x] = 0; }
    u16 dispcnt = IO(0);
    if (!(dispcnt & 0x1000)) return;
    int map1d = (dispcnt >> 6) & 1;
    int bitmap = (dispcnt & 7) >= 3;
    int line = g->s.line;
    int mh = ((IO(0x4C) >> 8) & 15) + 1, mv = ((IO(0x4C) >> 12) & 15) + 1;
    const u8 *oam = g->s.oam;
    const u8 *vram = g->s.vram;
    for (int i = 0; i < 128; i++) {
        u16 a0 = rd16(oam + i * 8), a1 = rd16(oam + i * 8 + 2), a2 = rd16(oam + i * 8 + 4);
        int affine = (a0 >> 8) & 1;
        if (!affine && (a0 & 0x200)) continue;
        int shape = a0 >> 14;
        if (shape == 3) continue;
        int mode = (a0 >> 10) & 3;
        if (mode == 3) continue;
        int sz = a1 >> 14;
        int w = obj_w[shape][sz], h = obj_h[shape][sz];
        int dbl = affine && (a0 & 0x200);
        int bw = dbl ? w * 2 : w, bh = dbl ? h * 2 : h;
        int y = a0 & 0xFF;
        int ly = (line - y) & 0xFF;
        if (ly >= bh) continue;
        int mosaic = (a0 >> 12) & 1;
        if (mosaic) {
            int ml = line - line % mv;
            int lym = (ml - y) & 0xFF;
            if (lym < bh) ly = lym;
        }
        int x0 = a1 & 0x1FF;
        if (x0 >= 240) x0 -= 512;
        int c256 = (a0 >> 13) & 1;
        int tile = a2 & 0x3FF;
        if (bitmap && tile < 512) continue;
        int prio = (a2 >> 10) & 3;
        int pal = a2 >> 12;
        s32 pa = 256, pb = 0, pc = 0, pd = 256;
        if (affine) {
            int m = (a1 >> 9) & 31;
            pa = (s16)rd16(oam + m * 32 + 6);
            pb = (s16)rd16(oam + m * 32 + 14);
            pc = (s16)rd16(oam + m * 32 + 22);
            pd = (s16)rd16(oam + m * 32 + 30);
        }
        int hflip = !affine && (a1 & 0x1000), vflip = !affine && (a1 & 0x2000);
        int row_tiles = map1d ? (c256 ? w / 4 : w / 8) : 32;
        for (int bx = 0; bx < bw; bx++) {
            int sx = x0 + bx;
            if (sx < 0 || sx >= GBA_W) continue;
            int tx, ty;
            if (affine) {
                int dx = bx - bw / 2, dy = ly - bh / 2;
                if (mosaic) dx = (sx - sx % mh) - x0 - bw / 2;
                tx = ((pa * dx + pb * dy) >> 8) + w / 2;
                ty = ((pc * dx + pd * dy) >> 8) + h / 2;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
            } else {
                tx = bx;
                if (mosaic) { tx = (sx - sx % mh) - x0; if (tx < 0) tx = 0; }
                ty = ly;
                if (hflip) tx = w - 1 - tx;
                if (vflip) ty = h - 1 - ty;
            }
            u16 col;
            int opaque;
            if (c256) {
                int t = (tile & ~1) + (ty >> 3) * row_tiles + (tx >> 3) * 2;
                u32 a = 0x10000 + (t & 0x3FF) * 32 + (ty & 7) * 8 + (tx & 7);
                u8 idx = vram[a];
                opaque = idx != 0;
                col = rd16(g->s.pram + 0x200 + idx * 2);
            } else {
                int t = tile + (ty >> 3) * row_tiles + (tx >> 3);
                u32 a = 0x10000 + (t & 0x3FF) * 32 + (ty & 7) * 4 + ((tx & 7) >> 1);
                u8 idx = (vram[a] >> ((tx & 1) * 4)) & 15;
                opaque = idx != 0;
                col = rd16(g->s.pram + 0x200 + (pal * 16 + idx) * 2);
            }
            if (!opaque) continue;
            if (mode == 2) { ol->win[sx] = 1; continue; }
            if (prio < ol->prio[sx]) {
                ol->col[sx] = col & 0x7FFF;
                ol->prio[sx] = (u8)prio;
                ol->semi[sx] = mode == 1;
            }
        }
    }
}

static inline int in_range(int v, int a, int b, int limit) {
    if (b > limit || a > b) {
        if (a <= b) b = limit;
        else return v >= a || v < b;
    }
    return v >= a && v < b;
}

static inline u16 blend_alpha(u16 a, u16 b, int eva, int evb) {
    int r = ((a & 31) * eva + (b & 31) * evb) >> 4;
    int gg = (((a >> 5) & 31) * eva + ((b >> 5) & 31) * evb) >> 4;
    int bl = (((a >> 10) & 31) * eva + ((b >> 10) & 31) * evb) >> 4;
    if (r > 31) r = 31;
    if (gg > 31) gg = 31;
    if (bl > 31) bl = 31;
    return (u16)(r | gg << 5 | bl << 10);
}

static inline u16 brighten(u16 a, int evy) {
    int r = a & 31, gg = (a >> 5) & 31, b = (a >> 10) & 31;
    r += ((31 - r) * evy) >> 4;
    gg += ((31 - gg) * evy) >> 4;
    b += ((31 - b) * evy) >> 4;
    return (u16)(r | gg << 5 | b << 10);
}

static inline u16 darken(u16 a, int evy) {
    int r = a & 31, gg = (a >> 5) & 31, b = (a >> 10) & 31;
    r -= (r * evy) >> 4;
    gg -= (gg * evy) >> 4;
    b -= (b * evy) >> 4;
    return (u16)(r | gg << 5 | b << 10);
}

static void render_line(G *g) {
    int line = g->s.line;
    u32 *dst = g->s.fb + line * GBA_W;
    u16 dispcnt = IO(0);
    if (dispcnt & 0x80) {
        for (int x = 0; x < GBA_W; x++) dst[x] = 0xFFFFFF;
        return;
    }
    int mode = dispcnt & 7;
    static const u8 mode_bgs[8] = {0xF, 0x7, 0xC, 0x4, 0x4, 0x4, 0, 0};
    int bgmask = (dispcnt >> 8) & mode_bgs[mode];
    u16 bg[4][GBA_W];
    for (int n = 0; n < 4; n++) {
        if (!(bgmask & (1 << n))) continue;
        if (mode == 0 || (mode == 1 && n < 2)) render_text(g, n, bg[n]);
        else if (mode <= 2) render_affine(g, n, bg[n]);
        else render_bitmap(g, mode, bg[n]);
    }
    obj_line ol;
    render_objs(g, &ol);

    /* window masks: bits 0-3 BGs, 4 OBJ, 5 effects */
    u8 winmask[GBA_W];
    int wins = (dispcnt >> 13) & 7;
    if (!wins) {
        memset(winmask, 0x3F, sizeof winmask);
    } else {
        u8 out = IO(0x4A) & 0x3F, objw = (IO(0x4A) >> 8) & 0x3F;
        u8 in0 = IO(0x48) & 0x3F, in1 = (IO(0x48) >> 8) & 0x3F;
        int w0 = (wins & 1) && in_range(line, IO(0x44) >> 8, IO(0x44) & 0xFF, 160);
        int w1 = (wins & 2) && in_range(line, IO(0x46) >> 8, IO(0x46) & 0xFF, 160);
        for (int x = 0; x < GBA_W; x++) {
            u8 m = out;
            if ((wins & 4) && ol.win[x]) m = objw;
            if (w1 && in_range(x, IO(0x42) >> 8, IO(0x42) & 0xFF, 240)) m = in1;
            if (w0 && in_range(x, IO(0x40) >> 8, IO(0x40) & 0xFF, 240)) m = in0;
            winmask[x] = m;
        }
    }

    int prio[4];
    for (int n = 0; n < 4; n++) prio[n] = IO(0x08 + 2 * n) & 3;
    /* BG drawing order: by priority, then by number */
    int order[4], no = 0;
    for (int p = 0; p < 4; p++)
        for (int n = 0; n < 4; n++)
            if ((bgmask & (1 << n)) && prio[n] == p) order[no++] = n;

    u16 bldcnt = IO(0x50);
    int bmode = (bldcnt >> 6) & 3;
    int eva = IO(0x52) & 31, evb = (IO(0x52) >> 8) & 31, evy = IO(0x54) & 31;
    if (eva > 16) eva = 16;
    if (evb > 16) evb = 16;
    if (evy > 16) evy = 16;
    u16 backdrop = rd16(g->s.pram) & 0x7FFF;

    for (int x = 0; x < GBA_W; x++) {
        u8 wm = winmask[x];
        u16 c1 = backdrop, c2 = backdrop;
        int l1 = 5, l2 = 5;   /* layer ids: 0-3 BG, 4 OBJ, 5 backdrop */
        int found = 0;
        int objp = (ol.col[x] != TRANSP && (wm & 0x10)) ? ol.prio[x] : 9;
        int oi = 0;
        /* walk layers front to back, merging OBJ in at its priority */
        for (int p = 0; p < 4 && found < 2; p++) {
            if (objp == p) {
                if (!found) { c1 = ol.col[x]; l1 = 4; } else { c2 = ol.col[x]; l2 = 4; }
                found++;
                if (found >= 2) break;
            }
            for (; oi < no && prio[order[oi]] == p; oi++) {
                int n = order[oi];
                if (!(wm & (1 << n)) || bg[n][x] == TRANSP) continue;
                if (!found) { c1 = bg[n][x]; l1 = n; } else { c2 = bg[n][x]; l2 = n; }
                found++;
                if (found >= 2) break;
            }
            if (found >= 2) break;
        }
        u16 out = c1;
        int top1 = (bldcnt >> l1) & 1, bot2 = (bldcnt >> (8 + l2)) & 1;
        if (l1 == 4 && ol.semi[x] && bot2) {
            out = blend_alpha(c1, c2, eva, evb);
        } else if ((wm & 0x20) && top1) {
            if (bmode == 1 && bot2) out = blend_alpha(c1, c2, eva, evb);
            else if (bmode == 2) out = brighten(c1, evy);
            else if (bmode == 3) out = darken(c1, evy);
        }
        dst[x] = to_rgb(out);
    }
}

void ppu_event(G *g, u64 t) {
    gba_state *s = &g->s;
    if (!s->in_hblank) {
        s->in_hblank = 1;
        IO(4) |= 2;
        if (IO(4) & 0x10) gba_irq(g, IRQ_HBLANK);
        if (s->line < GBA_H) {
            render_line(g);
            dma_trigger(g, 2);
            int mode = IO(0) & 7;
            if (mode >= 1) {
                s->bgx[0] += (s16)IO(0x22);
                s->bgy[0] += (s16)IO(0x26);
                s->bgx[1] += (s16)IO(0x32);
                s->bgy[1] += (s16)IO(0x36);
            }
        }
        if (s->line >= 2 && s->line < 162) dma_trigger(g, 3);
        gba_schedule(g, EV_PPU, t + 272);
        return;
    }
    s->in_hblank = 0;
    IO(4) &= (u16)~2;
    s->line++;
    if (s->line >= LINES) s->line = 0;
    IO(6) = (u16)s->line;
    if (s->line == GBA_H) {
        IO(4) |= 1;
        if (IO(4) & 0x08) gba_irq(g, IRQ_VBLANK);
        dma_trigger(g, 1);
        s->frame_done = 1;
        memcpy(g->out_fb, s->fb, sizeof g->out_fb);
        /* reload affine reference points for the next frame */
        for (int k = 0; k < 2; k++) {
            u32 base = k ? 0x38 : 0x28;
            u32 x = IO(base) | (u32)IO(base + 2) << 16;
            u32 y = IO(base + 4) | (u32)IO(base + 6) << 16;
            s->bgx[k] = (s32)(x << 4) >> 4;
            s->bgy[k] = (s32)(y << 4) >> 4;
        }
    } else if (s->line == LINES - 1) {
        IO(4) &= (u16)~1;
    }
    if (s->line == 162) {
        /* video capture DMA stops after the last captured line */
        gba_dma *d = &s->dma[3];
        if ((d->cnt_h & 0x8000) && ((d->cnt_h >> 12) & 3) == 3) {
            d->cnt_h &= 0x7FFF;
            IO(0xDE) = d->cnt_h;
        }
    }
    if (s->line == (IO(4) >> 8)) {
        IO(4) |= 4;
        if (IO(4) & 0x20) gba_irq(g, IRQ_VCOUNT);
    } else {
        IO(4) &= (u16)~4;
    }
    gba_schedule(g, EV_PPU, t + 960);
}
