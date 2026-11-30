/* DMA channels and timers. */
#define GBA_INTERNAL
#include "gba.h"

#define NEVER UINT64_MAX

/* ───────────── DMA ───────────── */

static u32 io32(G *g, u32 off) { return IO(off) | (u32)IO(off + 2) << 16; }

static void dma_run(G *g, int ch) {
    gba_dma *d = &g->s.dma[ch];
    u16 cnt = d->cnt_h;
    int timing = (cnt >> 12) & 3;
    int sound = (ch == 1 || ch == 2) && timing == 3;
    int wide = sound || (cnt & 0x400);
    int sz = wide ? 4 : 2;
    int srcctl = (cnt >> 7) & 3, dstctl = sound ? 2 : (cnt >> 5) & 3;
    u32 count = sound ? 4 : d->count;
    int sstep = srcctl == 0 || srcctl == 3 ? sz : srcctl == 1 ? -sz : 0;
    int dstep = dstctl == 0 || dstctl == 3 ? sz : dstctl == 1 ? -sz : 0;
    u32 src = d->src, dst = d->dst;
    if (ch == 3 && (dst >> 24) == 0x0D) cart_eeprom_dma_hint(g, count);
    u64 cycles = 2;
    for (u32 i = 0; i < count; i++) {
        int seq = i != 0;
        if (wide) {
            u32 a = src & ~3u, v;
            if (a >= 0x02000000) { v = bus_read32(g, a); g->s.dma_latch = v; }
            else v = g->s.dma_latch;
            bus_write32(g, dst & ~3u, v);
            cycles += bus_cost(g, a, 1, seq) + bus_cost(g, dst, 1, seq);
        } else {
            u32 a = src & ~1u;
            u16 v;
            if (a >= 0x02000000) { v = bus_read16(g, a); g->s.dma_latch = v * 0x10001u; }
            else v = (u16)(g->s.dma_latch >> ((dst & 2) * 8));
            bus_write16(g, dst & ~1u, v);
            cycles += bus_cost(g, a, 0, seq) + bus_cost(g, dst, 0, seq);
        }
        src += (u32)sstep;
        dst += (u32)dstep;
    }
    g->s.now += cycles;
    d->src = src;
    d->dst = dst;
    if (cnt & 0x4000) gba_irq(g, (u16)(IRQ_DMA0 << ch));
    if ((cnt & 0x200) && timing != 0) {
        if (!sound) {
            u32 c = IO(0xB8 + 12 * ch) & (ch == 3 ? 0xFFFF : 0x3FFF);
            d->count = c ? c : (ch == 3 ? 0x10000 : 0x4000);
        }
        if (dstctl == 3) d->dst = io32(g, 0xB4 + 12 * ch) & (ch == 3 ? 0x0FFFFFFF : 0x07FFFFFF);
    } else {
        d->cnt_h &= 0x7FFF;
        IO(0xBA + 12 * ch) = d->cnt_h;
    }
}

void dma_write_ctrl(G *g, int ch, u16 v) {
    gba_dma *d = &g->s.dma[ch];
    u16 old = d->cnt_h;
    if (ch != 3) v &= (u16)~0x800;
    d->cnt_h = v;
    IO(0xBA + 12 * ch) = v;
    if (!(old & 0x8000) && (v & 0x8000)) {
        d->src = io32(g, 0xB0 + 12 * ch) & (ch == 0 ? 0x07FFFFFF : 0x0FFFFFFF);
        d->dst = io32(g, 0xB4 + 12 * ch) & (ch == 3 ? 0x0FFFFFFF : 0x07FFFFFF);
        u32 c = IO(0xB8 + 12 * ch) & (ch == 3 ? 0xFFFF : 0x3FFF);
        d->count = c ? c : (ch == 3 ? 0x10000 : 0x4000);
        if (((v >> 12) & 3) == 0) dma_run(g, ch);
    }
}

void dma_trigger(G *g, int timing) {
    for (int ch = 0; ch < 4; ch++) {
        u16 c = g->s.dma[ch].cnt_h;
        if (!(c & 0x8000) || ((c >> 12) & 3) != timing) continue;
        if (timing == 3 && ch != 3) continue;   /* sound DMA is requested by the FIFO */
        dma_run(g, ch);
    }
}

void dma_sound_request(G *g, int fifo) {
    for (int ch = 1; ch <= 2; ch++) {
        gba_dma *d = &g->s.dma[ch];
        if (!(d->cnt_h & 0x8000) || ((d->cnt_h >> 12) & 3) != 3) continue;
        if (io32(g, 0xB4 + 12 * ch) != 0x040000A0u + 4u * (u32)fifo) continue;
        dma_run(g, ch);
    }
}

/* ───────────── timers ───────────── */

static const int pre_shift[4] = {0, 6, 8, 10};

static int timer_free(G *g, int i) {
    u16 c = g->s.tm[i].ctrl;
    return (c & 0x80) && !(i > 0 && (c & 4));
}

static void timer_sync(G *g, int i, u64 now) {
    gba_timer *t = &g->s.tm[i];
    if (!timer_free(g, i) || now <= t->last) return;
    int sh = pre_shift[t->ctrl & 3];
    u64 ticks = (now - t->last) >> sh;
    t->counter += (u32)ticks;
    t->last += ticks << sh;
}

static void timer_schedule(G *g, int i) {
    gba_timer *t = &g->s.tm[i];
    if (!timer_free(g, i)) { g->s.ev[EV_TIMER0 + i] = NEVER; return; }
    int sh = pre_shift[t->ctrl & 3];
    u32 left = t->counter >= 0x10000 ? 0 : 0x10000 - t->counter;
    gba_schedule(g, EV_TIMER0 + i, t->last + ((u64)left << sh));
}

static void timer_overflow(G *g, int i) {
    gba_timer *t = &g->s.tm[i];
    t->counter = t->counter - 0x10000 + IO(0x100 + 4 * i);
    if (t->counter >= 0x10000) t->counter = IO(0x100 + 4 * i);
    if (t->ctrl & 0x40) gba_irq(g, (u16)(IRQ_TIMER0 << i));
    if (i < 2) apu_timer_overflow(g, i);
    if (i < 3) {
        gba_timer *n = &g->s.tm[i + 1];
        if ((n->ctrl & 0x80) && (n->ctrl & 4)) {
            if (++n->counter >= 0x10000) timer_overflow(g, i + 1);
        }
    }
}

void timer_event(G *g, int i, u64 t) {
    timer_sync(g, i, t);
    while (g->s.tm[i].counter >= 0x10000) timer_overflow(g, i);
    timer_schedule(g, i);
}

void timer_write_ctrl(G *g, int i, u16 v) {
    gba_timer *t = &g->s.tm[i];
    u64 now = g->s.now;
    timer_sync(g, i, now);
    u16 old = t->ctrl;
    v &= 0xC7;
    if (i == 0) v &= (u16)~4;
    t->ctrl = v;
    IO(0x102 + 4 * i) = v;
    if (!(old & 0x80) && (v & 0x80)) {
        t->counter = IO(0x100 + 4 * i);
        t->last = now;
    } else if (v & 0x80) {
        /* prescaler or cascade change while running */
        t->last = now;
    }
    timer_schedule(g, i);
}

u16 timer_read(G *g, int i) {
    gba_timer *t = &g->s.tm[i];
    timer_sync(g, i, g->s.now);
    u32 c = t->counter;
    if (c >= 0x10000) {
        u32 reload = IO(0x100 + 4 * i);
        u32 period = 0x10000 - reload;
        c = reload + (c - 0x10000) % period;
    }
    return (u16)c;
}
