/* Serial port: multiplayer (up to 4 GBAs) and normal (8/32-bit) link modes.
 * Linked cores share nothing but pointers in g->peers; the parent's start bit
 * latches every player's SIOMLT_SEND at once, then each core finishes the
 * transfer on its own clock (gba_run_frame_linked keeps the clocks close). */
#define GBA_INTERNAL
#include "gba.h"

#define NEVER UINT64_MAX

static const u32 multi_cycles[4][4] = {
    {38326, 73003, 107680, 142356},   /* 9600 bps */
    {9582, 18251, 26920, 35589},      /* 38400 */
    {6388, 12167, 17946, 23726},      /* 57600 */
    {3194, 6075, 8973, 11863},        /* 115200 */
};

static int sio_mode(G *g) {
    u16 rcnt = IO(0x134), cnt = IO(0x128);
    if (rcnt & 0x8000) return (rcnt & 0x4000) ? 4 : 3;   /* JOY bus / general purpose */
    switch ((cnt >> 12) & 3) {
    case 0: return 0;   /* normal 8-bit */
    case 1: return 1;   /* normal 32-bit */
    case 2: return 2;   /* multiplayer */
    default: return 5;  /* UART: unsupported */
    }
}

static int linked(G *g) { return g->link_n >= 2; }

static G *peer(G *g, int i) { return linked(g) && i < g->link_n ? g->peers[i] : NULL; }

static void multi_start(G *g) {
    int n = linked(g) ? g->link_n : 1;
    u16 vals[4] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
    vals[0] = IO(0x12A);
    for (int i = 1; i < n; i++) {
        G *p = peer(g, i);
        if (p && sio_mode(p) == 2) vals[i] = p->s.io[0x12A >> 1];
    }
    u32 dur = multi_cycles[IO(0x128) & 3][n - 1];
    for (int i = 0; i < n; i++) {
        G *p = i == 0 ? g : peer(g, i);
        if (!p) continue;
        if (i > 0 && sio_mode(p) != 2) continue;
        for (int k = 0; k < 4; k++) {
            p->s.sio_latch[k] = vals[k];
            p->s.io[(0x120 >> 1) + k] = 0xFFFF;
        }
        p->s.sio_active = 1;
        p->s.io[0x128 >> 1] |= 0x80;
        p->s.ev[EV_SIO] = NEVER;
        gba_schedule(p, EV_SIO, p->s.now + dur);
    }
}

static void normal_start(G *g) {
    u16 cnt = IO(0x128);
    int bits = (cnt & 0x1000) ? 32 : 8;
    if (!(cnt & 1)) return;   /* external clock: wait for the peer to drive it */
    G *p = linked(g) ? peer(g, g->link_index ^ 1) : NULL;
    u32 in = bits == 32 ? 0xFFFFFFFFu : 0xFF;
    if (p && sio_mode(p) <= 1) {
        in = bits == 32 ? (u32)p->s.io[0x120 >> 1] | (u32)p->s.io[0x122 >> 1] << 16
                        : p->s.io[0x12A >> 1] & 0xFF;
        u32 out = bits == 32 ? (u32)IO(0x120) | (u32)IO(0x122) << 16 : IO(0x12A) & 0xFF;
        p->s.sio_normal_in = out;
    }
    g->s.sio_normal_in = in;
    g->s.sio_active = 1;
    g->s.ev[EV_SIO] = NEVER;
    gba_schedule(g, EV_SIO, g->s.now + (u64)bits * ((cnt & 2) ? 8 : 64));
}

static void normal_finish(G *g, u32 in) {
    u16 cnt = IO(0x128);
    if (cnt & 0x1000) { IO(0x120) = (u16)in; IO(0x122) = (u16)(in >> 16); }
    else IO(0x12A) = (u16)((IO(0x12A) & 0xFF00) | (in & 0xFF));
    IO(0x128) = (u16)(cnt & ~0x80);
    if (cnt & 0x4000) gba_irq(g, IRQ_SERIAL);
}

void sio_event(G *g, u64 t) {
    (void)t;
    if (!g->s.sio_active) return;
    g->s.sio_active = 0;
    int mode = sio_mode(g);
    if (mode == 2) {
        for (int k = 0; k < 4; k++) g->s.io[(0x120 >> 1) + k] = g->s.sio_latch[k];
        IO(0x128) = (u16)(IO(0x128) & ~0x80);
        if (IO(0x128) & 0x4000) gba_irq(g, IRQ_SERIAL);
    } else if (mode <= 1) {
        normal_finish(g, g->s.sio_normal_in);
        G *p = linked(g) ? peer(g, g->link_index ^ 1) : NULL;
        if (p && sio_mode(p) <= 1 && (p->s.io[0x128 >> 1] & 0x81) == 0x80)
            normal_finish(p, p->s.sio_normal_in);
    } else {
        IO(0x128) = (u16)(IO(0x128) & ~0x80);
    }
}

void sio_write(G *g, u32 off, u16 v) {
    if (off == 0x128) {
        u16 old = IO(0x128);
        int mode;
        IO(0x128) = v;
        mode = sio_mode(g);
        if (mode == 2) {
            /* bits 2-5 are read-only status; busy bit 7 only settable by the parent */
            v = (u16)((v & ~0x3C) | (old & 0x3C));
            if (g->s.sio_active) v |= 0x80;
            IO(0x128) = v;
            if (!(old & 0x80) && (v & 0x80) && !g->s.sio_active) {
                if (linked(g) && g->link_index != 0) { IO(0x128) &= (u16)~0x80; return; }
                multi_start(g);
            }
        } else if (mode <= 1) {
            if (!(old & 0x80) && (v & 0x80) && !g->s.sio_active) normal_start(g);
        } else if (v & 0x80) {
            IO(0x128) = (u16)(v & ~0x80);
        }
        return;
    }
    if (off == 0x134) { IO(0x134) = (u16)(v & 0xC1FF); return; }
    if (off >= 0x120 && off < 0x128 && sio_mode(g) == 2) return;   /* SIOMULTI0-3 read-only */
    IO(off) = v;
}

u16 sio_read(G *g, u32 off) {
    if (off == 0x128) {
        u16 v = IO(0x128);
        if (sio_mode(g) == 2) {
            v &= (u16)~0x3C;
            if (linked(g)) {
                v |= 1 << 3;                                    /* SD: all GBAs ready */
                if (g->link_index != 0) v |= 1 << 2;            /* SI: child */
                v |= (u16)((g->link_index & 3) << 4);
            }
        }
        return v;
    }
    if (off == 0x134) return IO(0x134);
    return IO(off);
}
