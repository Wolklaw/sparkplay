/* PPU: mode timing, STAT interrupts, a scanline renderer, CGB palettes and HDMA. */
#include <string.h>

#include "gb_int.h"

#define S (g->s)
#define LCDC (S.io[0x40])
#define STAT (S.io[0x41])

/* Original Game Boy shades: a neutral grey with a slight green tint. */
static const uint32_t DMG_SHADES[4] = { 0xE3E8D8, 0xA4AB9A, 0x5E6556, 0x1E231C };

static uint32_t cgb_color(const uint8_t *pal, int idx)
{
    uint16_t c = pal[idx * 2] | (pal[idx * 2 + 1] << 8);
    uint32_t r = c & 0x1F, gg = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
    /* mild colour correction: the real screen is less saturated than raw RGB555 */
    uint32_t R = (r * 26 + gg * 4 + b * 2), G = (gg * 24 + b * 8), B = (r * 6 + gg * 4 + b * 22);
    R = R > 960 ? 960 : R; G = G > 960 ? 960 : G; B = B > 960 ? 960 : B;
    R = R * 255 / 960; G = G * 255 / 960; B = B * 255 / 960;
    return (R << 16) | (G << 8) | B;
}

void gb_ppu_update_stat(gb_core *g)
{
    int coinc = S.ly == S.io[0x45];
    STAT = (STAT & 0xF8) | (coinc ? 4 : 0) | (S.mode & 3);
    if (!(LCDC & 0x80)) { STAT &= 0xF8; S.stat_line = 0; return; }
    uint8_t line = ((STAT & 0x08) && S.mode == 0) ||
                   ((STAT & 0x10) && S.mode == 1) ||
                   ((STAT & 0x20) && S.mode == 2) ||
                   ((STAT & 0x40) && coinc);
    if (line && !S.stat_line) S.io[0x0F] |= INT_STAT;
    S.stat_line = line;
}

void gb_ppu_blank(gb_core *g)
{
    uint32_t c = S.cgb ? 0xFFFFFF : DMG_SHADES[0];
    for (int i = 0; i < GB_W * GB_H; i++) g->front[i] = c;
}

/* ─── HDMA ─────────────────────────────────────────────────────────── */

static void hdma_block(gb_core *g)
{
    for (int i = 0; i < 16; i++) {
        uint8_t v = gb_bus_read(g, S.hdma_src++);
        S.vram[(S.vram_bank << 13) | (S.hdma_dst & 0x1FFF)] = v;
        S.hdma_dst = (S.hdma_dst + 1) & 0x1FFF;
    }
    S.stall += S.double_speed ? 16 : 8;
}

void gb_hdma_write(gb_core *g, uint8_t v)
{
    if (S.hdma_active && !(v & 0x80)) {      /* stop a running HBlank transfer */
        S.hdma_active = 0;
        S.hdma_left = (S.hdma_left & 0x7F) | 0x80;
        return;
    }
    S.hdma_left = v & 0x7F;
    if (!(v & 0x80)) {                        /* general purpose: all at once */
        for (int n = 0; n <= (v & 0x7F); n++) hdma_block(g);
        S.hdma_left = 0x7F;
        return;
    }
    S.hdma_active = 1;
    if (!(LCDC & 0x80) || S.mode == 0) {      /* starts at once outside of drawing */
        hdma_block(g);
        if (S.hdma_left-- == 0) { S.hdma_active = 0; S.hdma_left = 0x7F; }
    }
}

static void hdma_hblank(gb_core *g)
{
    if (!S.hdma_active) return;
    hdma_block(g);
    if (S.hdma_left-- == 0) { S.hdma_active = 0; S.hdma_left = 0x7F; }
}

/* ─── Scanline renderer ────────────────────────────────────────────── */

typedef struct { uint8_t y, x, tile, attr, idx; } sprite;

static int scan_oam(gb_core *g, sprite *out)
{
    int h = (LCDC & 4) ? 16 : 8, n = 0;
    for (int i = 0; i < 40 && n < 10; i++) {
        const uint8_t *o = &S.oam[i * 4];
        int top = o[0] - 16;
        if (S.ly >= top && S.ly < top + h) {
            out[n].y = o[0]; out[n].x = o[1]; out[n].tile = o[2]; out[n].attr = o[3]; out[n].idx = i;
            n++;
        }
    }
    return n;
}

static void render_line(gb_core *g)
{
    uint32_t *dst = &g->back[S.ly * GB_W];
    uint8_t bg_idx[GB_W], bg_prio[GB_W];
    int cgb = S.cgb;
    int bg_on = cgb || (LCDC & 1);

    /* background and window */
    int win = (LCDC & 0x20) && S.wy_hit && S.io[0x4B] <= 166 && (cgb || (LCDC & 1));
    int wx = S.io[0x4B] - 7;
    int win_used = 0;
    for (int x = 0; x < GB_W; x++) {
        if (!bg_on) { bg_idx[x] = 0; bg_prio[x] = 0; dst[x] = DMG_SHADES[0]; continue; }
        int in_win = win && x >= wx;
        uint16_t map;
        int px, py;
        if (in_win) {
            map = (LCDC & 0x40) ? 0x1C00 : 0x1800;
            px = x - wx;
            py = S.window_line;
            win_used = 1;
        } else {
            map = (LCDC & 0x08) ? 0x1C00 : 0x1800;
            px = (x + S.io[0x43]) & 0xFF;
            py = (S.ly + S.io[0x42]) & 0xFF;
        }
        uint16_t maddr = map + ((py >> 3) << 5) + (px >> 3);
        uint8_t tile = S.vram[maddr];
        uint8_t attr = cgb ? S.vram[0x2000 + maddr] : 0;
        int row = py & 7, col = px & 7;
        if (attr & 0x40) row = 7 - row;
        if (attr & 0x20) col = 7 - col;
        uint16_t taddr = (LCDC & 0x10) ? tile * 16 : 0x1000 + (int8_t)tile * 16;
        taddr += row * 2 + ((attr & 0x08) ? 0x2000 : 0);
        uint8_t lo = S.vram[taddr], hi = S.vram[taddr + 1];
        int c = ((lo >> (7 - col)) & 1) | (((hi >> (7 - col)) & 1) << 1);
        bg_idx[x] = c;
        bg_prio[x] = (attr & 0x80) ? 1 : 0;
        if (cgb) dst[x] = cgb_color(S.bgpal, (attr & 7) * 4 + c);
        else dst[x] = DMG_SHADES[(S.io[0x47] >> (c * 2)) & 3];
    }
    if (win_used) S.window_line++;

    /* sprites */
    if (!(LCDC & 2)) return;
    sprite spr[10];
    int n = scan_oam(g, spr);
    if (!cgb || (S.io[0x6C] & 1)) {
        /* DMG priority: lower X first, then OAM order (stable insertion sort) */
        for (int i = 1; i < n; i++) {
            sprite t = spr[i];
            int j = i - 1;
            while (j >= 0 && spr[j].x > t.x) { spr[j + 1] = spr[j]; j--; }
            spr[j + 1] = t;
        }
    }
    int h = (LCDC & 4) ? 16 : 8;
    uint8_t drawn[GB_W];
    memset(drawn, 0, sizeof drawn);
    for (int i = 0; i < n; i++) {
        const sprite *s = &spr[i];
        int row = S.ly - (s->y - 16);
        if (s->attr & 0x40) row = h - 1 - row;
        uint8_t tile = h == 16 ? (s->tile & 0xFE) : s->tile;
        uint16_t taddr = tile * 16 + row * 2;
        if (cgb && (s->attr & 0x08)) taddr += 0x2000;
        uint8_t lo = S.vram[taddr], hi = S.vram[taddr + 1];
        for (int p = 0; p < 8; p++) {
            int x = s->x - 8 + p;
            if (x < 0 || x >= GB_W || drawn[x]) continue;
            int bit = (s->attr & 0x20) ? p : 7 - p;
            int c = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
            if (!c) continue;
            drawn[x] = 1;   /* the highest-priority opaque sprite owns the pixel */
            if (cgb) {
                if ((LCDC & 1) && bg_idx[x] && (bg_prio[x] || (s->attr & 0x80))) continue;
                dst[x] = cgb_color(S.objpal, (s->attr & 7) * 4 + c);
            } else {
                if ((s->attr & 0x80) && bg_idx[x]) continue;
                uint8_t pal = (s->attr & 0x10) ? S.io[0x49] : S.io[0x48];
                dst[x] = DMG_SHADES[(pal >> (c * 2)) & 3];
            }
        }
    }
}

static int mode3_length(gb_core *g)
{
    sprite spr[10];
    int n = (LCDC & 2) ? scan_oam(g, spr) : 0;
    int len = 172 + (S.io[0x43] & 7) + n * 6;
    return len > 289 ? 289 : len;
}

/* ─── Timing ───────────────────────────────────────────────────────── */

void gb_ppu_lcdc_write(gb_core *g, uint8_t v)
{
    uint8_t old = LCDC;
    LCDC = v;
    if ((old & 0x80) && !(v & 0x80)) {        /* LCD off */
        S.ly = 0;
        S.dot = 0;
        S.mode = 0;
        S.window_line = 0;
        S.wy_hit = 0;
        STAT &= 0xF8;
        S.stat_line = 0;
        S.lcd_was_off = 1;
    } else if (!(old & 0x80) && (v & 0x80)) { /* LCD on: line 0 starts (mode 0, no OAM scan) */
        S.ly = 0;
        S.dot = 4;
        S.mode = 0;
        S.line_drawn = 0;
        S.mode3_len = 0;
        S.wy_hit = S.io[0x4A] == 0;
        gb_ppu_update_stat(g);
    }
}

static void enter_line(gb_core *g)
{
    if (S.ly < 144) {
        if (S.ly == S.io[0x4A]) S.wy_hit = 1;
        S.mode = 2;
        S.line_drawn = 0;
    } else if (S.ly == 144) {
        S.mode = 1;
        S.io[0x0F] |= INT_VBLANK;
        if (S.lcd_was_off) {
            /* the first frame after switching the LCD on is not shown */
            S.lcd_was_off = 0;
        } else {
            memcpy(g->front, g->back, sizeof g->front);
        }
        S.frame_done = 1;
        /* the mode 2 STAT source also fires at the start of VBlank */
        if ((STAT & 0x20) && !S.stat_line) {
            S.io[0x0F] |= INT_STAT;
        }
    }
    gb_ppu_update_stat(g);
}

void gb_ppu_step(gb_core *g, int dots)
{
    if (!(LCDC & 0x80)) return;
    while (dots > 0) {
        /* run to the next event on this line */
        uint32_t next;
        if (S.ly < 144) {
            if (S.mode == 2) next = 80;
            else if (S.mode == 3) next = 80 + S.mode3_len;
            else next = 456;
            if (S.mode == 0 && S.dot < 80 && !S.line_drawn) next = 80;   /* first line after LCD on */
        } else {
            next = 456;
        }
        uint32_t step = next - S.dot;
        if (step > (uint32_t)dots) step = dots;
        S.dot += step;
        dots -= step;
        if (S.dot < next) break;

        if (S.ly < 144 && S.dot < 456) {
            if (S.mode == 2 || (S.mode == 0 && S.dot == 80 && !S.line_drawn)) {
                S.mode = 3;
                S.mode3_len = mode3_length(g);
                render_line(g);
                S.line_drawn = 1;
                gb_ppu_update_stat(g);
            } else if (S.mode == 3) {
                S.mode = 0;
                gb_ppu_update_stat(g);
                hdma_hblank(g);
            }
            continue;
        }
        /* end of line */
        S.dot = 0;
        S.ly++;
        if (S.ly == 154) {
            S.ly = 0;
            S.window_line = 0;
            S.wy_hit = 0;
        }
        enter_line(g);
    }
}
