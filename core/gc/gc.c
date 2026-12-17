/* The GameCube as a whole: power on, the event scheduler, the frame loop, the picture. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "gc/gc.h"

#define NEVER UINT64_MAX

void gc_log(gc *g, const char *fmt, ...) {
    if (!g->log) return;
    char line[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    g->log(g->log_user, line);
}

void gc_stop(gc *g, const char *fmt, ...) {
    if (g->halt[0]) return;                             /* the first reason is the cause */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->halt, sizeof g->halt, fmt, ap);
    va_end(ap);
    gc_log(g, "halt: %s", g->halt);
}

void gc_schedule(gc *g, int ev, u64 cycles_from_now) {
    g->due[ev] = g->cycles + cycles_from_now;
    g->cpu.run_limit = 0;                               /* the CPU re-checks its slice end */
}

/* Runs the CPU up to the next event (or `until`), then fires whatever is due */
static void step_to(gc *g, u64 until) {
    while (g->cycles < until && !g->halt[0]) {
        u64 next = until;
        for (int i = 0; i < EV_COUNT; i++) if (g->due[i] < next) next = g->due[i];
        if (next > g->cycles) gekko_run(g, next);
        if (g->halt[0]) return;
        for (int i = 0; i < EV_COUNT; i++) {
            if (g->due[i] <= g->cycles) {
                g->due[i] = NEVER;
                bus_event(g, i);
            }
        }
    }
}

void gc_advance(gc *g, u64 cycles) { step_to(g, g->cycles + cycles); }

void gc_power(gc *g) {
    memset(g, 0, offsetof(gc, state_end));
    g->audio_n = 0;
    memset(g->rs_old, 0, sizeof g->rs_old);
    g->dma_heard = 0;
    g->halt[0] = 0;
    g->miss_n = 0;
    g->miss_other = 0;
    g->wgp_bytes = 0;
    g->pads = 1;
    gekko_reset(g);
    bus_reset(g);
    if (gc_boot(g) < 0) return;
}

void gc_run_frame(gc *g) {
    tp_enh_frame(g);
    g->frame_done = 0;
    g->audio_n = 0;
    while (!g->frame_done && !g->halt[0]) step_to(g, g->cycles + 200000);
    bus_audio(g);
    if (g->audio_n == 0 && g->due[EV_AIDMA] == NEVER) { /* no sound DMA is running: silence, so the picture's pace still sets the audio's */
        u32 n = g->vi.pal ? 960 : 800;
        if (g->audio_n + n <= 16384) {
            memset(g->audio + 2 * g->audio_n, 0, (size_t)n * 4);
            g->audio_n += n;
        }
    }
    gc_present(g);
}

/* ── the picture: the XFB is YUYV, two pixels in four bytes ── */

static u32 yuv(int y, int u, int v) {
    int c = y - 16, d = u - 128, e = v - 128;
    int r = (298 * c + 409 * e + 128) >> 8;
    int gr = (298 * c - 100 * d - 208 * e + 128) >> 8;
    int b = (298 * c + 516 * d + 128) >> 8;
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    gr = gr < 0 ? 0 : gr > 255 ? 255 : gr;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (u32)r << 16 | (u32)gr << 8 | (u32)b;
}

static u32 vi_reg32(gc *g, u32 off) { return (u32)g->vi.reg[off / 2] << 16 | g->vi.reg[off / 2 + 1]; }

void gc_present(gc *g) {
    u32 dcr = g->vi.reg[1];
    u32 tfbl = vi_reg32(g, 0x1C);
    u32 addr = tfbl & 0xFFFFFF;
    if (tfbl & 0x10000000u) addr <<= 5;
    int stride = (g->vi.reg[0x48 / 2] & 0xFF) * 16;            /* HSW: the line stride in 16-byte units... */
    int w = ((g->vi.reg[0x48 / 2] >> 8) & 0x7F) * 16;          /* ...and the width in 16-pixel units */
    int h = ((g->vi.reg[0] >> 4) & 0x3FF) * 2;          /* VTR ACV: lines a field, so double it */
    g->vi_addr = 0;
    if (!(dcr & 1) || w <= 0 || h <= 0 || addr == 0 || addr + 64 > MEM1_SIZE) {
        g->out_w = 640;
        g->out_h = g->vi.pal ? 576 : 480;
        memset(g->out, 0, (size_t)g->out_w * (size_t)g->out_h * 4);
        return;
    }
    if (w > VI_MAX_W) w = VI_MAX_W;
    if (h > VI_MAX_H) h = VI_MAX_H;
    g->out_w = w;
    g->out_h = h;
    g->vi_addr = addr;
    if (g->gl) gx_gl_field(g);
    if (g->gl && gx_gl_has_xfb(g, addr)) return;         /* the picture is on the graphics card */
    for (int y = 0; y < h; y++) {
        u32 row = addr + (u32)y * (u32)stride;
        u32 *o = g->out + (size_t)y * (size_t)w;
        if (row + (u32)w * 2 > MEM1_SIZE) { memset(o, 0, (size_t)w * 4); continue; }
        const u8 *p = g->mem1 + row;
        for (int x = 0; x + 1 < w + 1; x += 2) {
            int y0 = p[x * 2], u = p[x * 2 + 1], y1 = p[x * 2 + 2], v = p[x * 2 + 3];
            o[x] = yuv(y0, u, v);
            if (x + 1 < w) o[x + 1] = yuv(y1, u, v);
        }
    }
}
