/* The GameCube's physical memory map: MEM1 at 0, and the hardware registers at 0x0C00xxxx.
 *
 *   0x0C000000 CP   command processor (stub: idle, registers read back)
 *   0x0C001000 PE   pixel engine (the draw-done and token interrupts; the rest is stored)
 *   0x0C002000 VI   video interface: line timing, retrace interrupts, the XFB addresses
 *   0x0C003000 PI   processor interface: interrupt causes and masks, the GX FIFO pointers
 *   0x0C004000 MI   memory interface (stored)
 *   0x0C005000 DSP  mailboxes (no DSP core: the AX microcode is high-level emulated in ax.c, see dsp_mail), ARAM DMA, AI DMA
 *   0x0C006000 DI   the disc drive
 *   0x0C006400 SI   controller ports
 *   0x0C006800 EXI  channel 0: memory card A, the RTC/SRAM; channels 1 and 2: nothing
 *   0x0C006C00 AI   the audio interface's stream counter
 *   0x0C008000      the write-gather pipe (the CPU's way into the GX FIFO)
 *
 * Registers in a 16-bit block (CP, PE, VI, MI, DSP) are read and written as halfwords and a
 * word access is two of them; PI, DI, SI, EXI and AI have 32-bit registers.
 * Written from YAGCD and the SDK-era public hardware notes. */
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#include "gc/gc.h"

#define NEVER UINT64_MAX
#define MMIO_BASE 0x0C000000u

/* ── helpers ── */

static u32 rd16blk(gc *g, u32 off, int size, u32 (*fn)(gc *, u32)) {
    if (size == 2) return fn(g, off & ~1u) & 0xFFFF;
    if (size == 4) return fn(g, off & ~3u) << 16 | (fn(g, (off & ~3u) + 2) & 0xFFFF);
    u32 v = fn(g, off & ~1u);
    return (off & 1) ? v & 0xFF : (v >> 8) & 0xFF;
}
static void wr16blk(gc *g, u32 off, u32 v, int size, u32 (*rd)(gc *, u32),
                    void (*fn)(gc *, u32, u32)) {
    if (size == 2) { fn(g, off & ~1u, v & 0xFFFF); return; }
    if (size == 4) { fn(g, off & ~3u, v >> 16); fn(g, (off & ~3u) + 2, v & 0xFFFF); return; }
    u32 o = rd(g, off & ~1u);
    o = (off & 1) ? (o & 0xFF00) | (v & 0xFF) : (o & 0x00FF) | (v & 0xFF) << 8;
    fn(g, off & ~1u, o);
}
static u32 rd32blk(gc *g, u32 off, int size, u32 (*fn)(gc *, u32)) {
    u32 v = fn(g, off & ~3u);
    if (size == 4) return v;
    if (size == 2) return (v >> (16 - (off & 2) * 8)) & 0xFFFF;
    return (v >> (24 - (off & 3) * 8)) & 0xFF;
}
static void wr32blk(gc *g, u32 off, u32 v, int size, u32 (*rd)(gc *, u32),
                    void (*fn)(gc *, u32, u32)) {
    if (size == 4) { fn(g, off & ~3u, v); return; }
    u32 o = rd(g, off & ~3u), sh, m;
    if (size == 2) { sh = 16 - (off & 2) * 8; m = 0xFFFF; }
    else { sh = 24 - (off & 3) * 8; m = 0xFF; }
    fn(g, off & ~3u, (o & ~(m << sh)) | (v & m) << sh);
}

void gc_miss(gc *g, u32 paddr, int write) {
    for (int i = 0; i < g->miss_n; i++)
        if (g->miss[i].addr == paddr && g->miss[i].write == write) { g->miss[i].n++; return; }
    if (g->miss_n >= GC_MISS_MAX) { g->miss_other++; return; }
    g->miss[g->miss_n].addr = paddr;
    g->miss[g->miss_n].n = 1;
    g->miss[g->miss_n].write = (u8)write;
    g->miss_n++;
    if (g->miss_n <= 48) gc_log(g, "unimplemented MMIO %s %08X (pc %08X)", write ? "write" : "read",
                                paddr, g->cpu.pc);
}

/* ── the processor interface: interrupt causes ── */

static void irq_update(gc *g) { gekko_set_irq(g, (g->pi.intsr & g->pi.intmr) != 0); }
void gc_irq_raise(gc *g, u32 bit) { g->pi.intsr |= bit; irq_update(g); }
void gc_irq_clear(gc *g, u32 bit) { g->pi.intsr &= ~bit; irq_update(g); }
static void irq_set(gc *g, u32 bit, int on) { if (on) gc_irq_raise(g, bit); else gc_irq_clear(g, bit); }

/* ── CP and PE ── */

static u32 cp_rd16(gc *g, u32 off) { return gx_cp_rd16(g, off); }
static void cp_wr16(gc *g, u32 off, u32 v) { gx_cp_wr16(g, off, v); }

static void pe_update(gc *g) {
    u32 r = g->pe.reg[5];
    irq_set(g, PI_INT_PE_TOKEN, (r & 4) && (r & 1));
    irq_set(g, PI_INT_PE_FINISH, (r & 8) && (r & 2));
}
static u32 pe_rd16(gc *g, u32 off) {
    if (off == 0x1000 + 0x0A - 0x1000 || off == 0x0A || off == 0x0E) return g->pe.reg[off / 2];
    gc_miss(g, 0x0C001000 + off, 0);
    return g->pe.reg[off / 2];
}
static void pe_wr16(gc *g, u32 off, u32 v) {
    if (off == 0x0A) {
        u32 old = g->pe.reg[5];
        u32 keep = old & (4 | 8) & ~v;                  /* the two status bits clear on a 1 */
        g->pe.reg[5] = (u16)((v & 3) | keep);
        pe_update(g);
        return;
    }
    gc_miss(g, 0x0C001000 + off, 1);
    g->pe.reg[off / 2] = (u16)v;
}

/* ── the PE's interrupts, raised by the GX's command stream ── */
void gc_pe_done(gc *g) { g->pe.reg[5] |= 8; pe_update(g); }
void gc_pe_token(gc *g, u32 token) { g->pe.reg[7] = (u16)token; g->pe.reg[5] |= 4; pe_update(g); }
static void wgp_write(gc *g, u32 val, int size) { gx_wgp_write(g, val, size); }

/* ── VI ── */

static u32 vi_rd16(gc *g, u32 off) {
    switch (off) {
    case 0x2C: return g->vi.line & 0x7FF;
    case 0x2E: {                                        /* the clock along the current line, 1..858 */
        u64 lc = g->vi.pal ? 31104 : 30888, due = g->due[EV_VI];
        u64 left = due > g->cycles ? due - g->cycles : 0;
        if (left > lc) left = lc;
        return (u32)((lc - left) / 36 + 1);
    }
    default: return g->vi.reg[off / 2];
    }
}
static void vi_irq_update(gc *g) {
    int on = 0;
    for (int i = 0; i < 4; i++) {
        u32 hi = g->vi.reg[(0x30 + i * 4) / 2];
        if ((hi & 0x8000) && (hi & 0x1000)) on = 1;
    }
    irq_set(g, PI_INT_VI, on);
}
static void vi_wr16(gc *g, u32 off, u32 v) {
    if (off >= 0x30 && off < 0x40 && !(off & 2)) {      /* DIn high half: bit 15 is the interrupt */
        u32 old = g->vi.reg[off / 2];
        g->vi.reg[off / 2] = (u16)((v & 0x7FFF) | (old & v & 0x8000));
        vi_irq_update(g);
        return;
    }
    if (off == 0x2C || off == 0x2E) return;
    g->vi.reg[off / 2] = (u16)v;
    if (off == 0x02) g->vi.pal = ((v >> 8) & 3) == 1;   /* DCR FMT: PAL50 */
}

/* A VI line is 858 (NTSC) or 864 (PAL) clocks of 13.5 MHz, so a field of 262.5 (312.5) lines lasts
 * 1/59.94 (1/50) s; the audio and every other guest timer run off the same clock */
static u64 vi_line_cycles(gc *g) { return g->vi.pal ? 31104 : 30888; }
static u32 vi_field_lines(gc *g, u32 field) {
    return g->vi.pal ? (field ? 312 : 313) : (field ? 262 : 263);
}

static void si_poll(gc *g);

static void vi_event(gc *g) {
    g->vi.line++;
    if (g->vi.line > vi_field_lines(g, g->vi.field)) {
        g->vi.field ^= 1;
        g->vi.line = 1;
        g->frame_done = 1;
        si_poll(g);
    }
    for (int i = 0; i < 4; i++) {
        u32 hi = g->vi.reg[(0x30 + i * 4) / 2];
        if ((hi & 0x1000) && (hi & 0x1FF) == g->vi.line) g->vi.reg[(0x30 + i * 4) / 2] |= 0x8000;
    }
    vi_irq_update(g);
    gc_schedule(g, EV_VI, vi_line_cycles(g));
}

/* ── PI ── */

static u32 pi_rd(gc *g, u32 off) {
    switch (off) {
    case 0x00: return g->pi.intsr | 0x10000;            /* bit 16: the reset button isn't down */
    case 0x04: return g->pi.intmr;
    case 0x0C: return g->pi.fifo_base;
    case 0x10: return g->pi.fifo_end;
    case 0x14: return g->pi.fifo_wptr;
    case 0x24: return g->pi.reset;
    case 0x2C: return 0x246500B1;                       /* the Flipper revision */
    default: gc_miss(g, 0x0C003000 + off, 0); return 0;
    }
}
static void pi_wr(gc *g, u32 off, u32 v) {
    switch (off) {
    case 0x00: g->pi.intsr &= ~(v & (PI_INT_RSW | PI_INT_DEBUG | PI_INT_HSP)); irq_update(g); break;
    case 0x04: g->pi.intmr = v & 0x3FFF; irq_update(g); break;
    case 0x0C: g->pi.fifo_base = v; break;
    case 0x10: g->pi.fifo_end = v; break;
    case 0x14: g->pi.fifo_wptr = v; break;
    case 0x24:
        g->pi.reset = v;
        gc_log(g, "PI reset register written: %08X (pc %08X)", v, g->cpu.pc);
        break;
    default: gc_miss(g, 0x0C003000 + off, 1); break;
    }
}

/* ── MI ── */

static u32 mi_rd16(gc *g, u32 off) { return g->mi.reg[off / 2]; }
static void mi_wr16(gc *g, u32 off, u32 v) { g->mi.reg[off / 2] = (u16)v; }

/* ── DI: the disc drive ── */

static void di_irq(gc *g) {
    u32 s = g->di.reg[0], c = g->di.reg[1];
    int on = ((s & 4) && (s & 2)) || ((s & 0x10) && (s & 8)) || ((s & 0x40) && (s & 0x20)) ||
             ((c & 2) && (c & 4));
    irq_set(g, PI_INT_DI, on);
}

static u32 di_rd(gc *g, u32 off) {
    u32 i = off / 4;
    if (i >= 10) { gc_miss(g, 0x0C006000 + off, 0); return 0; }
    return g->di.reg[i];
}

static void di_start(gc *g) {
    u32 *r = g->di.reg;
    u32 cmd = r[2] >> 24, mar = r[5] & 0x03FFFFFFu, len = r[6];
    int dma = (r[7] >> 1) & 1;
    u64 cycles = 20000;
    int err = 0;
    if (getenv("GC_TRACE_DI")) gc_log(g, "DI cmd %08X %08X %08X mar %08X len %X cr %X", r[2], r[3], r[4], mar, len, r[7]);
    switch (cmd) {
    case 0xA8: {                                        /* read */
        u64 off = (u64)r[3] << 2;
        u32 n = len ? len : r[4];
        if (!dma) {                                     /* up to 4 bytes into IMMBUF */
            u8 t[4] = { 0 };
            if (disc_read(g->disc, off, t, n > 4 ? 4 : n) < 0) err = 1;
            r[8] = be32(t);
            break;
        }
        if (n > r[4] && r[4]) n = r[4];
        if ((u64)mar + n > MEM1_SIZE || !g->disc || disc_read(g->disc, off, g->mem1 + mar, n) < 0) {
            err = 1;
            gc_log(g, "DI read of %X bytes at disc %llX to %08X failed", n, (unsigned long long)off, mar);
            break;
        }
        gc_dirty(g, mar, n);
        r[5] = mar + n;
        r[6] = 0;
        cycles = 150000 + (u64)n * 54;                  /* about 9 MB/s after the seek */
        break;
    }
    case 0x12: {                                        /* drive inquiry */
        u8 t[32] = { 0 };
        wbe32(t + 4, 0x20020402u);                      /* release date */
        u32 n = len < 32 ? len : 32;
        if ((u64)mar + n <= MEM1_SIZE) memcpy(g->mem1 + mar, t, n);
        r[5] = mar + n;
        r[6] = 0;
        break;
    }
    case 0xE0: r[8] = 0; break;                         /* request error: none */
    case 0xAB: cycles = 150000; break;                  /* seek */
    case 0xE1: case 0xE2: case 0xE3: case 0xE4: r[8] = 0; break;
    default: gc_log(g, "DI: command %08X not implemented", r[2]); break;
    }
    if (err) {
        r[8] = 0x00030200;                              /* a read error */
        r[0] |= 4;                                      /* DEINT */
        r[6] = 0;
        di_irq(g);
    }
    g->di.busy = 1;
    gc_schedule(g, EV_DI, cycles);
}

static void di_wr(gc *g, u32 off, u32 v) {
    u32 i = off / 4, *r = g->di.reg;
    switch (i) {
    case 0: r[0] = (r[0] & ~0x2Au & ~0x54u) | (v & 0x2A) | (r[0] & 0x54 & ~v); di_irq(g); break;
    case 1: r[1] = (r[1] & ~0x4u & ~0x2u) | (v & 4) | (r[1] & 2 & ~v); di_irq(g); break;
    case 2: case 3: case 4: case 5: case 6: case 8: case 9: r[i] = v; break;
    case 7:
        if (g->di.busy) break;
        r[7] = v & 7;
        if (v & 1) di_start(g);
        break;
    default: gc_miss(g, 0x0C006000 + off, 1); break;
    }
}

static void di_event(gc *g) {
    g->di.busy = 0;
    g->di.reg[7] &= ~1u;
    g->di.reg[0] |= 0x10;                               /* TCINT */
    di_irq(g);
}

/* ── SI: the controller ports ── */

static u32 si_status(gc *g) {
    u32 s = g->si.reg[14];
    return s;
}
static void si_irq(gc *g) {
    u32 c = g->si.reg[13], s = g->si.reg[14];
    int rd = (s & 0x20202020u) != 0;
    int on = ((c & 0x80000000u) && (c & 0x40000000u)) || (rd && (c & 0x08000000u));
    irq_set(g, PI_INT_SI, on);
}

static u32 si_rd(gc *g, u32 off) {
    if (off >= 0x80 && off < 0x100) return be32(g->si.buf + (off - 0x80));
    u32 i = off / 4;
    if (i >= 16) { gc_miss(g, 0x0C006400 + off, 0); return 0; }
    if (i == 13) {
        u32 c = g->si.reg[13];
        if (g->si.reg[14] & 0x20202020u) c |= 0x10000000u;
        return c;
    }
    if (i == 14) return si_status(g);
    if (i < 12 && (i % 3) == 1) {                       /* reading INBUFH takes the data */
        int ch = (int)(i / 3);
        g->si.reg[14] &= ~(0x20u << (24 - 8 * ch));
        si_irq(g);
    }
    return g->si.reg[i];
}

static void si_wr(gc *g, u32 off, u32 v) {
    if (off >= 0x80 && off < 0x100) { wbe32(g->si.buf + (off - 0x80), v); return; }
    u32 i = off / 4;
    if (i >= 16) { gc_miss(g, 0x0C006400 + off, 1); return; }
    switch (i) {
    case 13: {
        u32 old = g->si.reg[13];
        u32 keep = old & 0x80000000u & ~v;               /* TCINT clears on a 1 */
        g->si.reg[13] = (v & 0x7FFFFFFEu & ~0x30000000u) | keep | (old & 0x20000000u & ~0);
        si_irq(g);
        if (v & 1) {
            g->si.reg[13] |= 1;
            gc_schedule(g, EV_SI, 3000);
        }
        break;
    }
    case 14:
        g->si.reg[14] = (g->si.reg[14] & ~(v & 0x0F0F0F0Fu)) ;   /* error bits clear on a 1 */
        g->si.reg[14] = g->si.reg[14] & ~0u;
        si_irq(g);
        break;
    default: g->si.reg[i] = v; break;
    }
}

static int pad_present(gc *g, int ch) { return (g->pads >> ch) & 1; }

/* The 8 bytes of a controller's status, as INBUFH and INBUFL carry them */
static void pad_status(gc *g, int ch, u8 *o) {
    u32 b = g->buttons[ch];
    o[0] = (u8)((b >> 8) & 0x1F);
    o[1] = (u8)(0x80 | (b & 0x7F));
    o[2] = (u8)(g->stick_x[ch] + 128);
    o[3] = (u8)(g->stick_y[ch] + 128);
    int cx = g->cstick_x[ch], cy = g->cstick_y[ch];
    if (!ch && g->cam_on) {                             /* the stick is the camera's: up and down aren't the game's */
        if (g->tp[TP_CAM_X] >= 0) cx = -cx;             /* right turns the view right, which the game has the other way round */
        cy = 0;
    }
    if (!ch && g->look) { cx = 0; cy = 100 * g->look; }
    o[4] = (u8)((cx > 127 ? 127 : cx) + 128);
    o[5] = (u8)(cy + 128);
    o[6] = g->trig_l[ch];
    o[7] = g->trig_r[ch];
}

/* At each field the SI reads the controllers that polling is switched on for */
static void si_poll(gc *g) {
    u32 poll = g->si.reg[12];
    int any = 0;
    for (int ch = 0; ch < 4; ch++) {
        if (!(poll & (0x80u >> ch))) continue;
        u32 sh = 24 - 8 * (u32)ch;
        if (pad_present(g, ch)) {
            u8 s[8];
            pad_status(g, ch, s);
            g->si.reg[ch * 3 + 1] = be32(s);
            g->si.reg[ch * 3 + 2] = be32(s + 4);
            g->si.reg[14] |= 0x20u << sh;
            g->si.reg[14] &= ~(0x08u << sh);
            any = 1;
        } else {
            g->si.reg[ch * 3 + 1] = 0x80000000u;
            g->si.reg[ch * 3 + 2] = 0;
            g->si.reg[14] |= 0x08u << sh;
        }
    }
    if (any) si_irq(g);
}

static void si_event(gc *g) {
    u32 c = g->si.reg[13];
    int ch = (int)((c >> 1) & 3);
    u32 outlen = (c >> 16) & 0x7F, inlen = (c >> 8) & 0x7F;
    if (!outlen) outlen = 128;
    if (!inlen) inlen = 128;
    u8 cmd = g->si.buf[0], rsp[16] = { 0 };
    u32 n = 0;
    int ok = pad_present(g, ch);
    if (ok) {
        switch (cmd) {
        case 0x00: case 0xFF: rsp[0] = 0x09; rsp[1] = 0x00; rsp[2] = 0x03; n = 3; break;
        case 0x40: pad_status(g, ch, rsp); n = 8; break;
        case 0x41: case 0x42: pad_status(g, ch, rsp); n = 10; break;
        default: gc_log(g, "SI: controller command %02X ignored", cmd); n = inlen < 8 ? inlen : 8; break;
        }
        if (n > inlen) n = inlen;
        memset(g->si.buf, 0, 128);
        memcpy(g->si.buf, rsp, n);
        g->si.reg[13] &= ~0x20000000u;
        g->si.reg[14] &= ~(0x08u << (24 - 8 * ch));
    } else {
        g->si.reg[13] |= 0x20000000u;                   /* COMERR */
        g->si.reg[14] |= 0x08u << (24 - 8 * ch);        /* NOREP */
    }
    (void)outlen;
    g->si.reg[13] &= ~1u;
    g->si.reg[13] |= 0x80000000u;                       /* TCINT */
    si_irq(g);
}

/* ── EXI ── */

static void exi_irq(gc *g) {
    int on = 0;
    for (int ch = 0; ch < 3; ch++) {
        u32 c = g->exi.reg[ch][0];
        if (((c & 2) && (c & 1)) || ((c & 8) && (c & 4)) || ((c & 0x800) && (c & 0x400))) on = 1;
    }
    irq_set(g, PI_INT_EXI, on);
}

static u32 exi_rd(gc *g, u32 off) {
    u32 ch = off / 0x14, r = (off % 0x14) / 4;
    if (ch >= 3 || (off % 0x14) >= 0x14) { gc_miss(g, 0x0C006800 + off, 0); return 0; }
    u32 v = g->exi.reg[ch][r];
    if (ch == 0 && r == 0 && g->card.present) v |= 0x1000;      /* EXT: a card is in slot A */
    return v;
}

static u32 rtc_now(gc *g) { return g->exi.rtc_base + (u32)(g->cycles / GEKKO_HZ); }

/* The byte the RTC/SRAM device gives at `pos` after its command, or takes */
static u8 rtc_byte_read(gc *g, u32 cmd, u32 pos) {
    u32 a = (cmd & 0x7FFFFFC0u) >> 6;
    if (a == 0x800000) {
        u32 t = rtc_now(g);
        return pos < 4 ? (u8)(t >> (24 - 8 * pos)) : 0;
    }
    if (a >= 0x800004 && a < 0x800004 + 64) {
        u32 i = a - 0x800004 + pos;
        return i < 64 ? g->exi.sram[i] : 0;
    }
    return 0;
}
static void rtc_byte_write(gc *g, u32 cmd, u32 pos, u8 b) {
    u32 a = (cmd & 0x7FFFFFC0u) >> 6;
    if (a == 0x800000) {
        if (pos < 4) {
            u32 t = rtc_now(g);
            t = (t & ~(0xFFu << (24 - 8 * pos))) | (u32)b << (24 - 8 * pos);
            g->exi.rtc_base = t - (u32)(g->cycles / GEKKO_HZ);
        }
    } else if (a >= 0x800004 && a < 0x800004 + 64) {
        u32 i = a - 0x800004 + pos;
        if (i < 64) g->exi.sram[i] = b;
    }
}

/* ── the memory card on channel 0, device 0: a byte stream after chip select ──
 * Commands (first byte): 00 id, 83 status, 89 clear status, 81 interrupt control, 52 read,
 * F2 page program, F1 sector erase, F4 chip erase. Reads and programs carry a 4-byte address,
 * a = b1<<17 | b2<<9 | b3<<7 | b4. A read then has 4 dummy bytes before its data. */
#define CARD_SECTOR 0x2000u

static u32 card_addr(const u8 *b) { return ((u32)b[1] << 17 | (u32)b[2] << 9 | (u32)(b[3] & 3) << 7 | (b[4] & 0x7F)) & (GC_CARD_SIZE - 1); }

static u32 card_hdr(u8 c0) { return c0 == 0x52 || c0 == 0xF2 ? 5 : c0 == 0xF1 || c0 == 0xF4 ? 3 : c0 == 0x00 || c0 == 0x83 || c0 == 0x81 ? 2 : 1; }

/* The unlock handshake. The console reads once from an address that encodes a random start value
 * (past the end of the flash), then reads 20 bytes from address 0: the card's secret, masked by a
 * shift-register sequence both sides derive from that start value and the length of the first read.
 * The first three words are the flash ID; the console keeps them in its SRAM. */
const u8 gc_card_flash_id[12] = { 'S','p','a','r','k','P','l','a','y',0x47,0x43,0x01 };

static u32 scr_exnor_first(u32 d, u32 n) { while (n--) { u32 w = ~(d ^ (d >> 7) ^ (d >> 15) ^ (d >> 23)); d = (d >> 1) | ((w << 30) & 0x40000000u); } return d; }
static u32 scr_step(u32 d) {
    for (int i = 0; i < 32; i++) { u32 w = ~(d ^ (d << 7) ^ (d << 15) ^ (d << 23)); d = (d << 1) | ((w >> 30) & 2u); }
    u32 w1 = ~(d ^ (d << 7) ^ (d << 15) ^ (d << 23));
    return d | ((w1 >> 31) & 1u);
}
static u32 scr_bitrev(u32 d) {
    u32 w = 0, k = 0, j = 1;
    for (u32 i = 0; i < 32; i++) {
        if (i > 15) { if (i == 31) w |= (d >> 31) & 1u; else { w |= (d & (1u << i)) >> j; j += 2; } }
        else { w |= (d & (1u << i)) << (31 - i - k); k++; }
    }
    return w;
}
static u8 card_unlock_byte(gc *g, u32 i) {
    u32 plain[5] = { 0, 0, 0, 0, 0 }, scr = g->dsp.card_scr, word;
    for (int k = 0; k < 3; k++) plain[k] = (u32)gc_card_flash_id[4 * k] << 24 | gc_card_flash_id[4 * k + 1] << 16 | gc_card_flash_id[4 * k + 2] << 8 | gc_card_flash_id[4 * k + 3];
    for (u32 k = 0; k < i / 4; k++) scr = scr_step(scr);
    word = plain[i / 4] ^ scr;
    return (u8)(word >> (24 - 8 * (i & 3)));
}


static void card_select(gc *g) { g->card.ncmd = 0; g->card.pos = 0; g->card.sel = 1; }

static void card_deselect(gc *g) {
    u8 *c = g->card.cmd;
    u32 n = g->card.ncmd;
    if (!g->card.sel) return;
    g->card.sel = 0;
    gc_log(g, "card: cmd %02X %02X %02X %02X %02X (%u header, %u bytes moved)", c[0], c[1], c[2], c[3], c[4], n, g->card.pos);
    int done = 0;
    int was_scr = g->dsp.card_scr_on;
    g->dsp.card_scr_on = 0;
    if (was_scr && n >= 5 && c[0] == 0x52 && !c[1] && !c[2] && !c[3] && !c[4] && g->card.pos >= 29)
        { g->dsp.card_pend = 1; g->dsp.card_t = (u32)g->cycles; }   /* the reply is read: the unlock program is queued next */
    if (n >= 5 && c[0] == 0x52 && !g->dsp.card_unl && (c[1] & 3) == 3 && c[2] == 0xFF && g->card.pos >= 9) {
        u32 init = (u32)(c[1] & 3) << 29 | (u32)c[2] << 21 | (u32)(c[3] & 3) << 19 | (u32)(c[4] & 0x7F) << 12;
        u32 dummy = g->card.pos - 9;
        u32 wk = scr_exnor_first(init, dummy * 8 + 1);
        u32 wk1 = ~(wk ^ (wk >> 7) ^ (wk >> 15) ^ (wk >> 23));
        g->dsp.card_scr = scr_bitrev(wk | ((wk1 << 31) & 0x80000000u));
        g->dsp.card_scr_on = 1;
    }
    if (n >= 1 && c[0] == 0xF1 && n >= 3) {             /* erase the 8 KB sector */
        u32 a = (((u32)c[1] << 17) | ((u32)c[2] << 9)) & (GC_CARD_SIZE - 1) & ~(CARD_SECTOR - 1);
        memset(g->card.data + a, 0xFF, CARD_SECTOR);
        done = 1;
    } else if (n >= 1 && c[0] == 0xF4) {
        memset(g->card.data, 0xFF, GC_CARD_SIZE);
        done = 1;
    } else if (n >= 1 && c[0] == 0xF2) done = 1;
    if (done) {
        g->card.dirty = 1;
        g->card.irq_pend = 1;
        gc_schedule(g, EV_EXI, 20000);                  /* the card says it's finished */
    }
}

static void card_out(gc *g, u8 b) {                     /* a byte from the CPU */
    if (g->card.pos == g->card.ncmd && (g->card.ncmd == 0 || g->card.ncmd < card_hdr(g->card.cmd[0]))) { g->card.cmd[g->card.ncmd++] = b; g->card.pos++; return; }
    u8 *c = g->card.cmd;
    if (c[0] == 0xF2 && g->card.ncmd >= 5) {            /* page program: bytes land in the 128-byte page */
        u32 a = card_addr(c), k = g->card.pos - 5;
        g->card.data[(a & ~127u) + ((a + k) & 127u)] = b;
        g->card.dirty = 1;
    }
    g->card.pos++;
}


static u8 card_in(gc *g) {                              /* a byte to the CPU */
    u8 *c = g->card.cmd;
    u32 p = g->card.pos++;
    if (g->card.ncmd == 0) return 0;
    switch (c[0]) {
    case 0x00: return p >= 2 && p - 2 < 4 ? (u8)(0x00000010u >> (24 - 8 * (p - 2))) : 0;
    case 0x83: return g->dsp.card_unl ? 0x40 : 0x00;     /* 0x40: unlocked; 0x18 would be a program or erase error */
    case 0x85: return 0;                                /* vendor ID: not a 0xEC part, so 128-byte pages */
    case 0x52:
        if (g->card.ncmd < 5 || p < 9) return 0xFF;
        if (g->dsp.card_scr_on && card_addr(c) == 0 && p - 9 < 20) return card_unlock_byte(g, p - 9);
        return g->card.data[(card_addr(c) + (p - 9)) & (GC_CARD_SIZE - 1)];
    default: return 0;
    }
}

/* One byte moving between the CPU and the device selected on channel ch */
static u8 exi_dev_in(gc *g, int ch, int dev) {
    if (ch == 0 && dev == 0 && g->card.present) return card_in(g);
    if (ch == 0 && dev == 1 && g->exi.have_cmd[0]) return rtc_byte_read(g, g->exi.cmd[0], g->exi.pos[0]++);
    return 0;
}

static void exi_transfer(gc *g, int ch) {
    u32 *r = g->exi.reg[ch];
    u32 cr = r[3];
    int rw = (cr >> 2) & 3, dev = -1;
    u32 cs = (r[0] >> 7) & 7;
    if (cs == 1) dev = 0; else if (cs == 2) dev = 1; else if (cs == 4) dev = 2;
    if (getenv("GC_TRACE_EXI")) gc_log(g, "EXI ch%d dev%d cr %X data %08X mar %08X len %X pc %08X", ch, dev, cr, r[4], r[1], r[2], g->cpu.pc);
    int is_rtc = ch == 0 && dev == 1;
    if (cr & 2) {                                       /* DMA */
        u32 mar = r[1] & 0x03FFFFE0u, len = r[2];
        if ((u64)mar + len > MEM1_SIZE) len = 0;
        if (rw != 1) gc_dirty(g, mar, len);
        for (u32 i = 0; i < len; i++) {
            if (rw == 1) {                              /* memory -> device */
                u8 b = g->mem1[mar + i];
                if (ch == 0 && dev == 0 && g->card.present) card_out(g, b);
                if (is_rtc && g->exi.have_cmd[0]) {
                    if (g->exi.cmd[0] >> 31) rtc_byte_write(g, g->exi.cmd[0], g->exi.pos[0], b);
                    g->exi.pos[0]++;
                }
            } else {
                g->mem1[mar + i] = exi_dev_in(g, ch, dev);
            }
        }
    } else {
        u32 n = ((cr >> 4) & 3) + 1;
        if (rw & 1) {                                   /* the CPU's bytes go out */
            u32 d = r[4];
            if (ch == 0 && dev == 0 && g->card.present) {
                for (u32 i = 0; i < n; i++) card_out(g, (u8)(d >> (24 - 8 * i)));
            } else if (is_rtc && !g->exi.have_cmd[0]) {
                g->exi.cmd[0] = n == 4 ? d : d & 0xFFFF0000u;
                g->exi.have_cmd[0] = 1;
                g->exi.pos[0] = 0;
            } else if (is_rtc) {
                for (u32 i = 0; i < n; i++) {
                    if (g->exi.cmd[0] >> 31) rtc_byte_write(g, g->exi.cmd[0], g->exi.pos[0], (u8)(d >> (24 - 8 * i)));
                    g->exi.pos[0]++;
                }
            }
        }
        if (rw == 0 || rw == 2) {                       /* and the device's come in */
            u32 d = 0;
            for (u32 i = 0; i < n; i++) d |= (u32)exi_dev_in(g, ch, dev) << (24 - 8 * i);
            r[4] = d;
        }
    }
    r[3] &= ~1u;
    r[0] |= 8;                                          /* TCINT */
    exi_irq(g);
}

static void exi_wr(gc *g, u32 off, u32 v) {
    u32 ch = off / 0x14, i = (off % 0x14) / 4;
    if (ch >= 3) { gc_miss(g, 0x0C006800 + off, 1); return; }
    u32 *r = g->exi.reg[ch];
    switch (i) {
    case 0: {
        u32 old = r[0];
        u32 w1c = 0x2 | 0x8 | 0x800;
        u32 keep = old & w1c & ~v;
        r[0] = (v & 0x3FF5u & ~0u) | keep | (old & 0x1000);
        r[0] = (r[0] & ~0x1000u) | (old & 0x1000u);
        if (ch == 0 && ((old >> 7) & 7) != ((r[0] >> 7) & 7)) {
            if (((old >> 7) & 7) == 1) card_deselect(g);
            if (((r[0] >> 7) & 7) == 1) card_select(g);
        }
        if (((old >> 7) & 7) != ((r[0] >> 7) & 7)) {    /* a different chip select: a new command */
            g->exi.have_cmd[ch] = 0;
            g->exi.pos[ch] = 0;
        }
        exi_irq(g);
        break;
    }
    case 1: r[1] = v; break;
    case 2: r[2] = v; break;
    case 3:
        r[3] = v & 0x3F;
        if (v & 1) exi_transfer(g, (int)ch);
        break;
    case 4: r[4] = v; break;
    default: gc_miss(g, 0x0C006800 + off, 1); break;
    }
}

/* ── AI: the stream counter, and the DSP's sample DMA ── */

static u32 ai_rate(gc *g) { return (g->ai.control & 2) ? 48000 : 32000; }
static u32 ai_dma_rate(gc *g) { return (g->ai.control & 0x40) ? 32000 : 48000; }   /* the other way around from the stream's */
static u32 ai_count(gc *g) {
    if (!(g->ai.control & 1)) return g->ai.samples;
    return g->ai.samples + (u32)((g->cycles - g->ai.cyc_base) * ai_rate(g) / GEKKO_HZ);
}
static void ai_irq(gc *g) { irq_set(g, PI_INT_AI, (g->ai.control & 8) && (g->ai.control & 4)); }
static void ai_arm(gc *g) {
    if ((g->ai.control & 1) && (g->ai.control & 0x10)) {
        u32 delta = g->ai.it - ai_count(g);
        gc_schedule(g, EV_AI, (u64)delta * GEKKO_HZ / ai_rate(g) + 1);
    } else {
        g->due[EV_AI] = NEVER;
    }
}

static u32 ai_rd(gc *g, u32 off) {
    switch (off) {
    case 0x00: return g->ai.control;
    case 0x04: return g->ai.volume;
    case 0x08: return ai_count(g);
    case 0x0C: return g->ai.it;
    default: gc_miss(g, 0x0C006C00 + off, 0); return 0;
    }
}
static void ai_wr(gc *g, u32 off, u32 v) {
    switch (off) {
    case 0x00: {
        u32 old = g->ai.control;
        g->ai.samples = ai_count(g);                    /* bank what's counted so far */
        g->ai.cyc_base = g->cycles;
        u32 keep = old & 8 & ~v;
        g->ai.control = (v & 0x57) | keep;              /* PSTAT AFR INTMSK . INTVLD . DSPSR */
        if (v & 0x20) { g->ai.samples = 0; g->ai.cyc_base = g->cycles; }
        ai_irq(g);
        ai_arm(g);
        break;
    }
    case 0x04: g->ai.volume = v; break;
    case 0x08: break;
    case 0x0C: g->ai.it = v; ai_arm(g); break;
    default: gc_miss(g, 0x0C006C00 + off, 1); break;
    }
}

/* ── DSP ── */

static void dsp_irq(gc *g) {
    u32 c = g->dsp.reg[5];
    irq_set(g, PI_INT_DSP, ((c & 8) && (c & 0x10)) || ((c & 0x20) && (c & 0x40)) ||
                           ((c & 0x80) && (c & 0x100)));
}

/* A mail for the CPU, with the DSP interrupt that says it's there */
static void dsp_post(gc *g, u32 mail, int intr) {
    if (getenv("GC_TRACE_DSP")) gc_log(g, "DSP: mail to CPU %08X intr %d", mail, intr);
    if (g->dsp.out_n < 8) { g->dsp.out_intr[g->dsp.out_n] = (u8)(intr && g->dsp.out_n && (g->dsp.jmode || g->dsp.card_jm)); g->dsp.out[g->dsp.out_n++] = mail; }
    if (intr) { g->dsp.reg[5] |= 0x80; dsp_irq(g); }
}

static void dsp_resched(gc *g) {
    u64 t = g->dsp.boot_due ? g->dsp.boot_due : NEVER;
    for (int i = 0; i < g->dsp.rq_n; i++) if (g->dsp.rq[i].due < t) t = g->dsp.rq[i].due;
    if (t == NEVER) g->due[EV_DSP] = NEVER;
    else g->due[EV_DSP] = t > g->cycles ? t : g->cycles + 1;
}
static void dsp_reply2(gc *g, u32 mail, u64 delay, u32 intr) {
    if (g->dsp.rq_n >= 8) return;
    g->dsp.rq[g->dsp.rq_n].intr = intr;
    g->dsp.rq[g->dsp.rq_n].due = g->cycles + delay;
    g->dsp.rq[g->dsp.rq_n].mail = mail;
    g->dsp.rq_n++;
    dsp_resched(g);
}
static void dsp_reply(gc *g, u32 mail, u64 delay) { dsp_reply2(g, mail, delay, 1); }
void bus_dsp_reply(gc *g, u32 mail, u64 delay, u32 intr) { dsp_reply2(g, mail, delay, intr); }

/* The DSP isn't emulated. What its microcode does for the CPU is faked from the mails the
 * games' libraries are known to exchange:
 *   reset            the boot ROM says 0x8071FEED
 *   0x80F3xxxx ...   the CPU hands over the ucode (address, length, ...): taken in, and once
 *                    the mails stop the "ucode" announces itself with 0xDCD10000
 *   0xCDD1xxxx       task control (resume/yield/...): answered with the matching 0xDCD1 mail
 *   0xBABExxxx       the AX audio frame request: answered with 0xDCD10001
 * Anything else is logged and ignored. */
/* the unlock program is queued within a few thousand instructions of the card's reply being read */
#define CARD_QUEUE_WAIT 300000u
static void dsp_mail(gc *g, u32 m) {
    u32 hi = m >> 16;
    if (getenv("GC_TRACE_DSP")) gc_log(g, "DSP: CPU mail %08X (pc %08X lr %08X)", m, g->cpu.pc, g->cpu.lr);
    g->dsp.polls = 0;
    if (g->dsp.jmode && hi != 0x80F3) {
        /* the game's own ucode: a command is a word count, then that many words (the first
         * names the command). Once they've all come the DSP asks for the task's attention
         * (0xDCD10004) and says which command is done (0xF355 and the command's tag). */
        if (zl_mail(g, m)) {
            /* the library is switching to another program (the card unlock): CDD10001 and 10 more mails */
            g->dsp.card_jm = 1; g->dsp.jmode = 0;
            g->dsp.card_pend = 2; g->dsp.card_mails = 1;
        }
        return;
    }
    if (g->dsp.card_pend == 4) {
        /* the task library switching back to the ucode it paused: the same 11 mails */
        if (++g->dsp.card_mails == 11) { g->dsp.card_pend = 0; g->dsp.jkey = 0; g->dsp.jmode = g->dsp.card_jm; g->dsp.card_jm = 0; g->dsp.jleft = 0;
            if (g->dsp.jmode) { zl_resume(g); dsp_reply(g, 0xDCD10001u, 4000); } }
        return;
    }
    if (g->dsp.card_pend == 2) {
        /* the task library is switching from the running ucode to the unlock program: a yield
         * request, then 10 mails describing the two programs. Once they're in, the new one says hello. */
        if (++g->dsp.card_mails == 11) { g->dsp.card_pend = 3; dsp_reply(g, 0xDCD10000u, 8000); }
        return;
    }
    if (hi == 0xBABE && g->dsp.card_pend == 1 && (u32)g->cycles - g->dsp.card_t > CARD_QUEUE_WAIT) {
        /* a ucode is running (the games' audio) and the unlock program waits behind it: the ucode
         * yields at the end of its frame. Its address mail follows this one, so don't count it. */
        g->dsp.card_pend = 2;
        g->dsp.card_mails = 0xFFFFFFFFu;
        dsp_reply(g, 0xDCD10002u, 4000);
        return;
    }
    if (g->dsp.ax_next) {
        /* the second mail of an AX frame: where the command list is */
        g->dsp.ax_next = 0;
        ax_frame(g, m, g->dsp.ax_len);
        return;
    }
    if (hi == 0x80F3) {
        g->dsp.jmode = 0;
        g->dsp.hello_armed = 0;
        g->dsp.boot_due = g->cycles + 8000;
        dsp_resched(g);
    } else if (hi == 0xCDD1 && g->dsp.jkey == 0xCA4Du) {
        g->dsp.jkey = 0;                               /* the task library's tidy-up after the unlock program: no task is running, nothing to answer */
    } else if (hi == 0xCDD1) {
        u32 c = m & 0xFFFF;
        dsp_reply(g, 0xDCD10000u | (c == 1 ? 3 : c), 4000);
    } else if (hi == 0xBABE) {
        g->dsp.ax_next = 1;
        g->dsp.ax_len = m & 0xFFFF;
        dsp_reply(g, 0xDCD10001u, 4000);
    } else if (m == 0xFF000000u) {
        g->dsp.jkey = 0xFF000000u;                     /* the card unlock program: its work area address follows */
    } else if (g->dsp.jkey == 0xFF000000u) {
        g->dsp.jkey = 0xCA4Du;
        g->dsp.card_unl = 1;
        g->dsp.card_mails = 0;
        g->dsp.card_pend = g->dsp.card_pend == 3 ? 4 : 0;   /* 4: the library hands the DSP back to the paused ucode */
        dsp_reply(g, 0xDCD10003u, 20000);              /* and it says it's done */
    } else {
        if (getenv("GC_TRACE_DSP")) gc_log(g, "DSP: mail %08X ignored", m);
    }
}

/* Resetting the DSP: its boot ROM runs once it's let go of (HALT clear), and says 0x8071FEED */
static void dsp_reset(gc *g) {
    g->dsp.out_n = 0;
    g->dsp.rq_n = 0;
    g->dsp.boot_due = 0;
    g->dsp.reset_pending = 1;
    dsp_resched(g);
}
static void dsp_run_check(gc *g) {
    if (g->dsp.reset_pending && !(g->dsp.reg[5] & 4)) {
        g->dsp.reset_pending = 0;
        dsp_post(g, g->dsp.tiny_boot ? 0x80544348u : 0x8071FEEDu, 0);
        g->dsp.tiny_boot = 0;
    }
}

static u32 dsp_rd16(gc *g, u32 off) {
    switch (off) {
    case 0x00: return g->dsp.in_hi & 0x7FFF;
    case 0x02: return g->dsp.reg[1];
    case 0x04:
        if (!g->dsp.out_n && g->dsp.hello_armed && !g->dsp.rq_n && ++g->dsp.polls > 2000) {
            /* A ucode that says hello once it's running (the games' own audio code, not AX):
             * a game still polling an empty mailbox gets the greeting */
            g->dsp.hello_armed = 0;
            g->dsp.jmode = 1;
            g->dsp.jleft = 0;
            zl_reset(g);
            dsp_post(g, 0xF355FF00u, 0);
        }
        return g->dsp.out_n ? (0x8000 | (g->dsp.out[0] >> 16)) : 0;
    case 0x06: {
        if (!g->dsp.out_n) return 0;
        u32 lo = g->dsp.out[0] & 0xFFFF;
        if (getenv("GC_TRACE_DSP")) gc_log(g, "DSP: CPU read mail %08X (pc %08X lr %08X)", g->dsp.out[0], g->cpu.pc, g->cpu.lr);
        memmove(g->dsp.out, g->dsp.out + 1, (size_t)(g->dsp.out_n - 1) * 4);
        memmove(g->dsp.out_intr, g->dsp.out_intr + 1, (size_t)(g->dsp.out_n - 1));
        g->dsp.out_n--;
        if (g->dsp.out_n && g->dsp.out_intr[0]) { g->dsp.out_intr[0] = 0; g->dsp.reg[5] |= 0x80; dsp_irq(g); }   /* a mail that came in behind another one: its interrupt comes now */
        if (!g->dsp.out_n) { g->dsp.reg[5] &= ~0x80u; dsp_irq(g); }   /* a mail the CPU polled for has been seen: no interrupt left over */
        return lo;
    }
    case 0x16: return g->dsp.reg[0x16 / 2] | 1;         /* the ARAM controller has finished starting up */
    case 0x36: return g->ai.dma_ctl;
    case 0x3A: {                                        /* blocks left in the current buffer */
        if (!g->ai.dma_on || g->due[EV_AIDMA] == NEVER) return 0;
        u32 blocks = g->ai.dma_cur;
        u64 total = (u64)blocks * 8 * GEKKO_HZ / ai_dma_rate(g);
        u64 left = g->due[EV_AIDMA] > g->cycles ? g->due[EV_AIDMA] - g->cycles : 0;
        return (u32)(total ? left * blocks / total : 0) & 0x7FFF;
    }
    default: return g->dsp.reg[off / 2];
    }
}

static void aram_dma(gc *g) {
    u32 mem = ((u32)g->dsp.reg[0x20 / 2] << 16 | g->dsp.reg[0x22 / 2]) & 0x03FFFFFFu;
    u32 ar = ((u32)g->dsp.reg[0x24 / 2] << 16 | g->dsp.reg[0x26 / 2]) & 0x03FFFFFFu;
    u32 ctl = (u32)g->dsp.reg[0x28 / 2] << 16 | g->dsp.reg[0x2A / 2];
    u32 len = ctl & 0x7FFFFFFFu, to_mem = ctl >> 31;
    if (getenv("GC_TRACE_AR")) gc_log(g, "AR: %s mem %08X aram %08X len %X pc %08X", to_mem ? "ARAM->RAM" : "RAM->ARAM", mem, ar, len, g->cpu.pc);
    if (to_mem) gc_dirty(g, mem, len);
    /* 32 bytes into the start of ARAM: the OS's tiny start-up program for the DSP
     * (__OSInitAudioSystem). The DSP's boot ROM would run it and greet with 0x80544348
     * instead of 0x8071FEED; the code isn't run, the greeting is faked. */
    if (!to_mem && ar == 0 && len == 0x20) g->dsp.tiny_boot = 1;
    for (u32 i = 0; i < len; i++) {
        u32 m = mem + i, a = ar + i;
        int mok = m < MEM1_SIZE, aok = a < ARAM_SIZE;
        if (to_mem) g->mem1[m < MEM1_SIZE ? m : 0] = mok ? (aok ? g->aram[a] : 0) : g->mem1[0];
        else if (mok && aok) g->aram[a] = g->mem1[m];
    }
    g->dsp.reg[5] |= 0x200;                             /* DSPDMA: busy */
    g->dsp.reg[0x2A / 2] = 0;
    g->dsp.reg[0x28 / 2] &= 0x8000;
    gc_schedule(g, EV_ARAM, 800 + (u64)len / 2);
}

static void aidma_start(gc *g) {
    g->ai.dma_addr = ((u32)g->dsp.reg[0x30 / 2] << 16 | g->dsp.reg[0x32 / 2]) & 0x03FFFFE0u;
    g->ai.dma_cur = g->ai.dma_ctl & 0x7FFF;
    g->dma_heard = 0;
    if (!g->ai.dma_cur) { g->due[EV_AIDMA] = NEVER; return; }
    if (getenv("GC_TRACE_AR")) gc_log(g, "AIDMA: addr %08X len %X blocks, ctl %04X", g->ai.dma_addr, g->ai.dma_cur, g->ai.control);
    gc_schedule(g, EV_AIDMA, (u64)g->ai.dma_cur * 8 * GEKKO_HZ / ai_dma_rate(g));
}

/* 32 kHz to 48 kHz: a windowed sinc, two samples in for three out. rs_fir[phase] reads
 * RS_TAPS samples in a row; buffers are whole blocks, so each one starts at phase 0. */
static s32 rs_fir[3][RS_TAPS];
static void rs_make(void) {
    if (rs_fir[0][RS_TAPS / 2 - 1]) return;
    for (int ph = 0; ph < 3; ph++) {
        double w[RS_TAPS], sum = 0;
        for (int k = 0; k < RS_TAPS; k++) {
            double x = k - (RS_TAPS / 2 - 1) - ph * 2 % 3 / 3.0, t = x / (RS_TAPS / 2);
            double win = fabs(t) >= 1 ? 0 : 0.42 + 0.5 * cos(M_PI * t) + 0.08 * cos(2 * M_PI * t);
            double s = fabs(x) < 1e-9 ? RS_CUT : sin(M_PI * x * RS_CUT) / (M_PI * x);
            sum += w[k] = s * win;
        }
        for (int k = 0; k < RS_TAPS; k++) rs_fir[ph][k] = (s32)lrint(w[k] / sum * 16384);
    }
}

static void aidma_audio(gc *g, u32 upto);

/* The blocks of the buffer played by now */
static u32 aidma_played(gc *g) {
    u64 all = (u64)g->ai.dma_cur * 8 * GEKKO_HZ / ai_dma_rate(g), left;
    if (g->due[EV_AIDMA] == NEVER) return g->dma_heard;
    left = g->due[EV_AIDMA] > g->cycles ? g->due[EV_AIDMA] - g->cycles : 0;
    return left >= all ? 0 : (u32)(g->ai.dma_cur * (all - left) / all);
}
void bus_audio_loaded(gc *g) { g->dma_heard = 0; g->dma_heard = aidma_played(g); }
void bus_audio(gc *g) { aidma_audio(g, aidma_played(g)); }

/* The buffer being played, up to there: resampled to 48 kHz and queued as the game's sound */
static void aidma_audio(gc *g, u32 upto) {
    if (upto <= g->dma_heard) return;
    u32 addr = g->ai.dma_addr + g->dma_heard * 32, frames = (upto - g->dma_heard) * 8;
    g->dma_heard = upto;
    if ((u64)addr + frames * 4 > MEM1_SIZE) return;
    const u8 *p = g->mem1 + addr;
    int r48 = ai_dma_rate(g) == 48000;
    u32 out_n = r48 ? frames : frames * 3 / 2;
    if (g->audio_n + out_n > 16384) return;
    s16 *o = g->audio + 2 * g->audio_n;
    if (r48) {
        for (u32 j = 0; j < 2 * frames; j++) o[j] = (s16)be16(p + j * 2);
    } else {
        rs_make();
        for (int c = 0; c < 2; c++) {
            s16 *in = g->rs_in;                         /* the end of the buffer before, then this one */
            memcpy(in, g->rs_old[c], sizeof g->rs_old[c]);
            for (u32 j = 0; j < frames; j++) in[RS_TAPS + j] = (s16)be16(p + j * 4 + c * 2);
            for (u32 j = 0; j < out_n; j++) {
                const s16 *x = in + 1 + j * 2 / 3;
                const s32 *f = rs_fir[j % 3];
                s32 v = 8192;
                for (int k = 0; k < RS_TAPS; k++) v += x[k] * f[k];
                v >>= 14;
                o[2 * j + c] = (s16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
            memcpy(g->rs_old[c], in + frames, sizeof g->rs_old[c]);
        }
    }
    for (u32 j = 0; j < 2 * out_n; j++) if (o[j]) { g->audio_real += out_n; break; }   /* silence doesn't count */
    g->audio_n += out_n;
}

static void dsp_wr16(gc *g, u32 off, u32 v) {
    switch (off) {
    case 0x00: g->dsp.in_hi = v; break;
    case 0x02: {                                        /* the mail is complete: the DSP takes it */
        u32 m = (g->dsp.in_hi & 0xFFFF) << 16 | v;
        g->dsp.reg[1] = (u16)v;
        dsp_mail(g, m);
        break;
    }
    case 0x0A: {
        u32 old = g->dsp.reg[5];
        u32 keep = old & (8 | 0x20 | 0x80) & ~v;        /* the three interrupt flags clear on a 1 */
        u32 mine = old & 0x200;                         /* busy is the DMA's own */
        g->dsp.reg[5] = (u16)((v & ~(8u | 0x20 | 0x80 | 0x200 | 1 | 2)) | keep | mine);
        if (v & 1) dsp_reset(g);                        /* RESET: the boot ROM runs */
        dsp_run_check(g);
        dsp_irq(g);
        break;
    }
    case 0x2A:
        g->dsp.reg[0x2A / 2] = (u16)v;
        aram_dma(g);
        break;
    case 0x30: case 0x32: case 0x12: case 0x16: case 0x1A: case 0x20: case 0x22: case 0x24:
    case 0x26: case 0x28:
        g->dsp.reg[off / 2] = (u16)v;
        break;
    case 0x36: {
        u32 was = g->ai.dma_ctl & 0x8000;
        g->ai.dma_ctl = v;
        if ((v & 0x8000) && !was) { g->ai.dma_on = 1; aidma_start(g); }
        else if (!(v & 0x8000)) { bus_audio(g); g->ai.dma_on = 0; g->due[EV_AIDMA] = NEVER; }
        break;
    }
    default:
        gc_miss(g, 0x0C005000 + off, 1);
        g->dsp.reg[off / 2] = (u16)v;
        break;
    }
}

/* ── the memory map ── */

u32 gc_read(gc *g, u32 pa, int size) {
    if (pa < MEM1_SIZE) {
        const u8 *p = g->mem1 + pa;
        if (pa + (u32)size > MEM1_SIZE) return 0;
        return size == 4 ? be32(p) : size == 2 ? be16(p) : p[0];
    }
    if (pa >= 0x0C000000u && pa < 0x0C010000u) {
        u32 off = pa & 0xFFFF;
        switch (off >> 12) {
        case 0:
            if (off < 0x80) return rd16blk(g, off, size, cp_rd16);
            break;
        case 1: return rd16blk(g, off & 0xFFF, size, pe_rd16);
        case 2: if ((off & 0xFFF) < 0x100) return rd16blk(g, off & 0xFFF, size, vi_rd16); break;
        case 3: return rd32blk(g, off & 0xFFF, size, pi_rd);
        case 4: if ((off & 0xFFF) < 0x80) return rd16blk(g, off & 0xFFF, size, mi_rd16); break;
        case 5: if ((off & 0xFFF) < 0x200) return rd16blk(g, off & 0xFFF, size, dsp_rd16); break;
        case 6:
            if (off < 0x6400) return rd32blk(g, off - 0x6000, size, di_rd);
            if (off < 0x6800) return rd32blk(g, off - 0x6400, size, si_rd);
            if (off < 0x6C00) return rd32blk(g, off - 0x6800, size, exi_rd);
            return rd32blk(g, off - 0x6C00, size, ai_rd);
        case 8: return 0;
        default: break;
        }
    }
    if (pa >= 0x08000000u && pa < 0x0C000000u) {            /* the EFB: one pixel's colour or depth */
        u32 x = (pa >> 2) & 0x3FF, y = (pa >> 12) & 0x3FF, what = (pa >> 22) & 3;
        if (x >= GX_EFB_W || y >= GX_EFB_H || what > 1) return 0;
        if (g->gl) return what ? gx_gl_peek_z(g, x, y) : gx_gl_peek_c(g, x, y);
        return what ? g->efb_z[y * GX_EFB_W + x] & 0xFFFFFF : g->efb_c[y * GX_EFB_W + x];
    }
    gc_miss(g, pa, 0);
    return 0;
}

void gc_write(gc *g, u32 pa, u32 v, int size) {
    if (pa < MEM1_SIZE) {
        if (pa + (u32)size > MEM1_SIZE) return;
        u8 *p = g->mem1 + pa;
        g->pgstamp[pa >> 12] = g->epoch; g->tex_vgen++;
        if (size == 4) wbe32(p, v); else if (size == 2) wbe16(p, (u16)v); else p[0] = (u8)v;
        return;
    }
    if (pa >= 0x0C000000u && pa < 0x0C010000u) {
        u32 off = pa & 0xFFFF;
        switch (off >> 12) {
        case 0:
            if (off < 0x80) { wr16blk(g, off, v, size, cp_rd16, cp_wr16); return; }
            break;
        case 1: wr16blk(g, off & 0xFFF, v, size, pe_rd16, pe_wr16); return;
        case 2:
            if ((off & 0xFFF) < 0x100) { wr16blk(g, off & 0xFFF, v, size, vi_rd16, vi_wr16); return; }
            break;
        case 3: wr32blk(g, off & 0xFFF, v, size, pi_rd, pi_wr); return;
        case 4:
            if ((off & 0xFFF) < 0x80) { wr16blk(g, off & 0xFFF, v, size, mi_rd16, mi_wr16); return; }
            break;
        case 5:
            if ((off & 0xFFF) < 0x200) { wr16blk(g, off & 0xFFF, v, size, dsp_rd16, dsp_wr16); return; }
            break;
        case 6:
            if (off < 0x6400) wr32blk(g, off - 0x6000, v, size, di_rd, di_wr);
            else if (off < 0x6800) wr32blk(g, off - 0x6400, v, size, si_rd, si_wr);
            else if (off < 0x6C00) wr32blk(g, off - 0x6800, v, size, exi_rd, exi_wr);
            else wr32blk(g, off - 0x6C00, v, size, ai_rd, ai_wr);
            return;
        case 8: wgp_write(g, v, size); return;
        default: break;
        }
    }
    if (pa >= 0x08000000u && pa < 0x0C000000u) return;
    gc_miss(g, pa, 1);
}

/* ── reset and events ── */

static void sram_init(gc *g) {
    u8 *s = g->exi.sram;
    memset(s, 0, 64);
    s[0x12] = 0;                                        /* English */
    s[0x13] = 0x04;                                     /* stereo */
    u16 a = 0, b = 0;
    for (int i = 0x0C; i < 0x14; i += 2) {
        u16 w = be16(s + i);
        a = (u16)(a + w);
        b = (u16)(b + (w ^ 0xFFFF));
    }
    wbe16(s + 0, a);
    wbe16(s + 2, b);
    s[0x3A] = s[0x3B] = 0xFF;                           /* the flash-ID check bytes: the IDs are zero, so the check is its complement */
}

/* Now, in the player's own time zone, as seconds since the start of 2000 */
static u32 local_time(void) {
    time_t t = time(NULL);
    struct tm u = *gmtime(&t);
    u.tm_isdst = -1;
    return (u32)((s64)t + (s64)(t - mktime(&u)) - 946684800);
}

void bus_reset(gc *g) {
    memset(&g->pi, 0, sizeof g->pi);
    memset(&g->cp, 0, sizeof g->cp);
    memset(&g->pe, 0, sizeof g->pe);
    memset(&g->mi, 0, sizeof g->mi);
    memset(&g->vi, 0, sizeof g->vi);
    memset(&g->di, 0, sizeof g->di);
    memset(&g->si, 0, sizeof g->si);
    memset(&g->exi, 0, sizeof g->exi);
    g->card.sel = 0; g->card.irq_pend = 0; g->card.ncmd = g->card.pos = 0;
    memset(&g->ai, 0, sizeof g->ai);
    memset(&g->dsp, 0, sizeof g->dsp);
    memset(&g->wgp, 0, sizeof g->wgp);
    gx_reset(g);
    g->due[EV_VI] = g->due[EV_DI] = g->due[EV_SI] = g->due[EV_EXI] = g->due[EV_AI] =
        g->due[EV_DSP] = g->due[EV_ARAM] = g->due[EV_AIDMA] = NEVER;
    sram_init(g);
    g->exi.rtc_base = local_time();
    g->cpu.tb_off = (u64)g->exi.rtc_base * (BUS_HZ / 4);  /* as the console's menu leaves it: OSGetTime counts from here */
    g->vi.pal = g->game_id[3] == 'P' || g->game_id[3] == 'D' || g->game_id[3] == 'F' ||
                g->game_id[3] == 'I' || g->game_id[3] == 'S' || g->game_id[3] == 'X' ||
                g->game_id[3] == 'Y' || g->game_id[3] == 'U';
    g->dsp.reg[5] = 4;                                  /* halted until the game starts it */
    g->dsp.reset_pending = 1;
    g->vi.line = 1;
    g->di.reg[1] = 0;                                   /* the lid is shut */
    gc_schedule(g, EV_VI, vi_line_cycles(g));
}

/* A card went into slot A: EXT is set, and EXTINT with it */
void bus_card_inserted(gc *g) {
    g->exi.reg[0][0] |= 0x800;
    exi_irq(g);
}

void bus_event(gc *g, int ev) {
    switch (ev) {
    case EV_VI: vi_event(g); break;
    case EV_DI: di_event(g); break;
    case EV_SI: si_event(g); break;
    case EV_EXI:
        if (g->card.irq_pend) {                         /* the card's EXIINT on channel 0 */
            g->card.irq_pend = 0;
            g->exi.reg[0][0] |= 2;
            exi_irq(g);
        }
        break;
    case EV_AI:
        g->ai.control |= 8;
        ai_irq(g);
        break;
    case EV_DSP: {
        if (g->dsp.boot_due && g->dsp.boot_due <= g->cycles) {
            g->dsp.boot_due = 0;
            dsp_post(g, 0xDCD10000u, 1);
            g->dsp.hello_armed = 1;
        }
        for (int i = 0; i < g->dsp.rq_n;) {
            if (g->dsp.rq[i].due <= g->cycles) {
                dsp_post(g, g->dsp.rq[i].mail, (int)g->dsp.rq[i].intr);
                memmove(&g->dsp.rq[i], &g->dsp.rq[i + 1], (size_t)(g->dsp.rq_n - i - 1) * sizeof g->dsp.rq[0]);
                g->dsp.rq_n--;
            } else {
                i++;
            }
        }
        dsp_resched(g);
        break;
    }
    case EV_ARAM:
        g->dsp.reg[5] &= ~0x200u;
        g->dsp.reg[5] |= 0x20;                          /* ARINT */
        dsp_irq(g);
        break;
    case EV_AIDMA:
        g->dsp.reg[5] |= 8;                             /* AIDINT */
        aidma_audio(g, g->ai.dma_cur);
        dsp_irq(g);
        if (g->ai.dma_on) aidma_start(g);
        break;
    default: break;
    }
}
