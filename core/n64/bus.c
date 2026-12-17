/* The N64's memory map and the RCP's small interfaces: MI (interrupts), VI (video), AI
 * (audio), PI (the cartridge, its SRAM or FlashRAM), RI (RDRAM setup) and SI (the PIF).
 * The RSP and RDP registers are passed on to rsp.c and rdp.c. */
#include <math.h>
#include "n64/n64.h"
#include "n64/hle.h"
#include <stdio.h>

#define NEVER UINT64_MAX

/* VI register numbers */
enum { VI_CONTROL, VI_ORIGIN, VI_WIDTH, VI_V_INTR, VI_V_CURRENT, VI_BURST, VI_V_SYNC,
       VI_H_SYNC, VI_LEAP, VI_H_START, VI_V_START, VI_V_BURST, VI_X_SCALE, VI_Y_SCALE };
/* PI register numbers */
enum { PI_DRAM_ADDR, PI_CART_ADDR, PI_RD_LEN, PI_WR_LEN, PI_STATUS };
/* RI register numbers */
enum { RI_MODE, RI_CONFIG, RI_CURRENT_LOAD, RI_SELECT, RI_REFRESH, RI_LATENCY, RI_RERROR,
       RI_WERROR };

static const u32 vi_clock[3] = { 49656530, 48681812, 48628316 };   /* PAL, NTSC, MPAL */

/* ── MI: interrupts ── */

static void mi_update(n64 *n) {
    vr4300_set_ip(n, 2, (n->mi.intr & n->mi.mask) != 0);
}

void n64_irq_raise(n64 *n, u32 bit) {
    n->mi.intr |= bit;
    mi_update(n);
}

void n64_irq_clear(n64 *n, u32 bit) {
    n->mi.intr &= ~bit;
    mi_update(n);
}

static void mi_write(n64 *n, u32 reg, u32 v) {
    switch (reg) {
    case 0:                                   /* MI_MODE */
        n->mi.mode = (n->mi.mode & ~0x7Fu) | (v & 0x7F);
        if (v & 0x0080) n->mi.mode &= ~0x080u;
        if (v & 0x0100) n->mi.mode |= 0x080;
        if (v & 0x0200) n->mi.mode &= ~0x100u;
        if (v & 0x0400) n->mi.mode |= 0x100;
        if (v & 0x0800) n64_irq_clear(n, MI_INTR_DP);
        if (v & 0x1000) n->mi.mode &= ~0x200u;
        if (v & 0x2000) n->mi.mode |= 0x200;
        break;
    case 3:                                   /* MI_MASK: a clear and a set bit per line */
        for (int i = 0; i < 6; i++) {
            if (v & (1u << (2 * i))) n->mi.mask &= ~(1u << i);
            if (v & (2u << (2 * i))) n->mi.mask |= 1u << i;
        }
        mi_update(n);
        break;
    }
}

/* ── VI: video ── */

static u32 vi_lines(n64 *n) {
    u32 sync = n->vi.reg[VI_V_SYNC] & 0x3FF;
    if (sync < 100) sync = n->tv == 0 ? 625 : 525;
    return (sync + 1) / 2;
}

u64 vi_line_cycles(n64 *n);
u64 vi_line_cycles(n64 *n) {
    /* The line rate from the VI's own clock and H_SYNC; NTSC is 15734 lines a second */
    u32 h = (n->vi.reg[VI_H_SYNC] & 0xFFF) + 1;
    if (h < 2000) h = n->tv == 0 ? 3178 : 3094;
    return (u64)((double)CPU_HZ * h / vi_clock[n->tv]);
}

static u32 vi_read(n64 *n, u32 reg) {
    if (reg == VI_V_CURRENT) {
        u32 field = (n->vi.reg[VI_CONTROL] & 0x40) ? n->vi.field : 0;
        return ((n->vi.line << 1) | field) & 0x3FF;
    }
    return reg < 14 ? n->vi.reg[reg] : 0;
}

static void vi_write(n64 *n, u32 reg, u32 v) {
    if (reg >= 14) return;
    if (reg == VI_V_CURRENT) {
        n64_irq_clear(n, MI_INTR_VI);
        return;
    }
    n->vi.reg[reg] = v;
}

/* A line has gone by: the VI interrupt on its line, and the end of the field */
static void vi_line(n64 *n) {
    n->vi.line++;
    if (n->vi.line >= vi_lines(n)) {
        n->vi.line = 0;
        n->vi.field ^= 1;
        vi_frame(n);
        n->frame_done = 1;
    }
    if (n->vi.line == ((n->vi.reg[VI_V_INTR] & 0x3FF) >> 1))
        n64_irq_raise(n, MI_INTR_VI);
    n64_schedule(n, EV_VI, vi_line_cycles(n));
}

static inline u32 rgb5551(u16 p) {
    u32 r = (p >> 11) & 31, g = (p >> 6) & 31, b = (p >> 1) & 31;
    return (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
}

/* The picture the VI shows this field, from the framebuffer in RDRAM into n->out at the
 * framebuffer's own resolution (the frontend scales it to 4:3) */
void vi_frame(n64 *n) {
    u32 *r = n->vi.reg;
    u32 type = r[VI_CONTROL] & 3;
    u32 hs = (r[VI_H_START] >> 16) & 0x3FF, he = r[VI_H_START] & 0x3FF;
    u32 vs = (r[VI_V_START] >> 16) & 0x3FF, ve = r[VI_V_START] & 0x3FF;
    u32 xs = r[VI_X_SCALE] & 0xFFF, ys = r[VI_Y_SCALE] & 0xFFF;
    u32 width = r[VI_WIDTH] & 0xFFF;
    int w = he > hs ? (int)(((he - hs) * xs + 512) >> 10) : 0;
    int h = ve > vs ? (int)((((ve - vs) >> 1) * ys + 512) >> 10) : 0;
    n->scan.valid = 0;
    n->scan.fields++;
    if (type < 2 || w <= 0 || h <= 0 || width == 0) {
        n->out_w = 320;
        n->out_h = n->tv == 0 ? 288 : 240;
        memset(n->out, 0, sizeof n->out[0] * (size_t)n->out_w * (size_t)n->out_h);
        return;
    }
    if (w > (int)width) w = (int)width;
    if (w > VI_MAX_W) w = VI_MAX_W;
    if (h > VI_MAX_H) h = VI_MAX_H;
    n->out_w = w;
    n->out_h = h;
    u32 origin = r[VI_ORIGIN] & 0xFFFFFF;
    n->scan.origin = origin; n->scan.stride = width; n->scan.type = type;
    n->scan.w = w; n->scan.h = h; n->scan.valid = 1;
    if (type == 2) {
        for (int y = 0; y < h; y++) {
            u32 row = origin + (u32)y * width * 2;
            u32 *o = n->out + y * w;
            for (int x = 0; x < w; x++)
                o[x] = rgb5551(be16(n->rdram + ((row + (u32)x * 2) & (RDRAM_SIZE - 2))));
        }
    } else {
        for (int y = 0; y < h; y++) {
            u32 row = origin + (u32)y * width * 4;
            u32 *o = n->out + y * w;
            for (int x = 0; x < w; x++)
                o[x] = be32(n->rdram + ((row + (u32)x * 4) & (RDRAM_SIZE - 4))) >> 8;
        }
    }
}

/* ── AI: audio ── */

static u32 ai_freq(n64 *n) {
    return vi_clock[n->tv] / ((n->ai.dacrate & 0x3FFF) + 1);
}

/* Resamples the buffer that starts playing into n->audio and schedules its end */
static void ai_start(n64 *n) {
    u32 addr = n->ai.fifo_addr[0] & 0xFFFFF8, len = n->ai.fifo_len[0];
    u32 freq = ai_freq(n);
    if (freq < 4000) freq = 4000;
    u32 frames = len / 4;
    double step = (double)freq / N64_AUDIO_RATE;
    /* pos counts source frames from this buffer's start; frame -1 is the previous buffer's
     * last, so the sound blends across buffers instead of clicking at every boundary */
    double pos = n->ai.pos;
    u32 cap = sizeof n->audio / sizeof n->audio[0] / 2;
    s16 prev[2] = { n->ai.last[0], n->ai.last[1] };
    while (pos < (double)frames - 1) {
        int i = (int)floor(pos);
        double t = pos - i;
        s16 a[2], b[2];
        if (i < 0) {
            a[0] = prev[0], a[1] = prev[1];
        } else {
            const u8 *p = n->rdram + ((addr + (u32)i * 4) & (RDRAM_SIZE - 4));
            a[0] = (s16)be16(p), a[1] = (s16)be16(p + 2);
        }
        const u8 *q = n->rdram + ((addr + (u32)(i + 1) * 4) & (RDRAM_SIZE - 4));
        b[0] = (s16)be16(q), b[1] = (s16)be16(q + 2);
        if (n->audio_n < cap) {
            n->audio[2 * n->audio_n] = (s16)lrint(a[0] + (b[0] - a[0]) * t);
            n->audio[2 * n->audio_n + 1] = (s16)lrint(a[1] + (b[1] - a[1]) * t);
            n->audio_n++;
        }
        pos += step;
    }
    if (frames) {
        const u8 *z = n->rdram + ((addr + (frames - 1) * 4) & (RDRAM_SIZE - 4));
        n->ai.last[0] = (s16)be16(z), n->ai.last[1] = (s16)be16(z + 2);
    }
    n->ai.pos = pos - frames;
    u64 cycles = (u64)frames * CPU_HZ / freq;
    if (cycles < 64) cycles = 64;
    n->ai.left_cycles = (u32)cycles;
    n64_schedule(n, EV_AI, cycles);
    n64_irq_raise(n, MI_INTR_AI);
}

static void ai_write(n64 *n, u32 reg, u32 v) {
    switch (reg) {
    case 0: n->ai.dram_addr = v & 0xFFFFF8; break;
    case 1:
        n->ai.len = v & 0x3FFF8;
        if (!n->ai.len || n->ai.fifo_n >= 2) break;
        n->ai.fifo_addr[n->ai.fifo_n] = n->ai.dram_addr;
        n->ai.fifo_len[n->ai.fifo_n] = n->ai.len;
        if (++n->ai.fifo_n == 1) ai_start(n);
        break;
    case 2: n->ai.control = v & 1; break;
    case 3: n64_irq_clear(n, MI_INTR_AI); break;
    case 4: n->ai.dacrate = v & 0x3FFF; break;
    case 5: n->ai.bitrate = v & 0xF; break;
    }
}

static u32 ai_read(n64 *n, u32 reg) {
    switch (reg) {
    case 1:
        if (!n->ai.fifo_n || (*n64_due(n, EV_AI)) == NEVER || !n->ai.left_cycles) return 0;
        {
            u64 left = (*n64_due(n, EV_AI)) > n->cycles ? (*n64_due(n, EV_AI)) - n->cycles : 0;
            return (u32)((u64)n->ai.fifo_len[0] * left / n->ai.left_cycles) & 0x3FFF8;
        }
    case 3: {
        u32 s = 0x00100000 | 0x02000000;             /* the DAC is on and counting */
        if (n->ai.fifo_n >= 2) s |= 0x80000001;
        if (n->ai.fifo_n >= 1) s |= 0x40000000;
        return s;
    }
    default: return n->ai.len;
    }
}

/* ── PI: the cartridge ── */

static u32 open_bus(u32 paddr) {
    return (paddr & 0xFFFF) << 16 | (paddr & 0xFFFF);
}

/* FlashRAM commands, written to 0x08010000. libultra erases with 4B (sector) or 3C (chip)
 * then 78, and programs with B4, the page by DMA, then A5; some code ends either with D2
 * instead, so both orders work here. */
static void flash_do(n64 *n) {
    if (n->fl.mode == 1) memset(n->flash + n->fl.offset, 0xFF, 0x4000);
    else if (n->fl.mode == 2) memset(n->flash, 0xFF, FLASH_SIZE);
    else if (n->fl.mode == 3) memcpy(n->flash + n->fl.offset, n->fl.page, 128);
    else return;
    n->save_dirty = 1;
    n->fl.mode = 0;
}

static void flash_command(n64 *n, u32 v) {
    switch (v >> 24) {
    case 0x4B:                                 /* erase the 16 KB sector holding this page */
        n->fl.mode = 1;
        n->fl.offset = (((v & 0xFFFF) * 128) % FLASH_SIZE) & ~0x3FFFu;
        break;
    case 0x3C: n->fl.mode = 2; break;          /* erase the whole chip */
    case 0x78:
        n->fl.status_hi = 0x11118008;
        n->fl.status_lo = 0x00C2001E;
        flash_do(n);
        break;
    case 0xA5:                                 /* program the page buffer into this page */
        n->fl.offset = ((v & 0xFFFF) * 128) % FLASH_SIZE;
        n->fl.status_hi = 0x11118004;
        n->fl.status_lo = 0x00C2001E;
        if (n->fl.mode == 3) flash_do(n);
        break;
    case 0xB4: n->fl.mode = 3; break;          /* the next DMA loads the page buffer */
    case 0xD2: flash_do(n); break;
    case 0xE1:                                 /* status */
        n->fl.mode = 4;
        n->fl.status_hi = 0x11118001;
        n->fl.status_lo = 0x00C2001E;
        break;
    case 0xF0:                                 /* read */
        n->fl.mode = 5;
        n->fl.status_hi = 0x11118004;
        n->fl.status_lo = 0x00C2001E;
        break;
    }
}

/* A byte from the cartridge's buses at a PI address */
static u8 cart_byte(n64 *n, u32 a) {
    if (a >= 0x10000000 && a < 0x1FC00000) {
        u32 o = a - 0x10000000;
        return o < n->rom_size ? n->rom[o] : (u8)(open_bus(a & ~3u) >> (8 * (3 - (a & 3))));
    }
    if (a >= 0x08000000 && a < 0x10000000) {
        if (n->save_type == SAVE_SRAM) return n->sram[(a - 0x08000000) & (SRAM_SIZE - 1)];
        if (n->save_type == SAVE_FLASH) {
            if (n->fl.mode == 4 || n->fl.mode == 0) {
                u32 o = a & 7;
                u32 w = o < 4 ? n->fl.status_hi : n->fl.status_lo;
                return (u8)(w >> (8 * (3 - (o & 3))));
            }
            return n->flash[(((a - 0x08000000) & 0xFFFF) * 2) % FLASH_SIZE];
        }
        return 0xFF;
    }
    return (u8)(open_bus(a & ~3u) >> (8 * (3 - (a & 3))));
}

/* A DMA's RDRAM address wraps at the end of RDRAM (and an address past it lands low), so the
 * pages marked as written for the translated code must wrap the same way. */
static void dirty_wrapped(n64 *n, u32 dram, u32 len) {
    if (len >= RDRAM_SIZE) { rec_dirty(n, 0, RDRAM_SIZE); return; }
    u32 d = dram & (RDRAM_SIZE - 1);
    if (d + len <= RDRAM_SIZE) rec_dirty(n, d, len);
    else { rec_dirty(n, d, RDRAM_SIZE - d); rec_dirty(n, 0, d + len - RDRAM_SIZE); }
}

static void pi_dma(n64 *n, int to_ram) {
    u32 *r = n->pi.reg;
    u32 dram = r[PI_DRAM_ADDR] & 0xFFFFFE, cart = r[PI_CART_ADDR] & 0xFFFFFFFE;
    u32 len = ((to_ram ? r[PI_WR_LEN] : r[PI_RD_LEN]) & 0xFFFFFF) + 1;
    if (to_ram) {
        int flash_read = n->save_type == SAVE_FLASH && cart >= 0x08000000 && cart < 0x10000000;
        for (u32 i = 0; i < len; i++) {
            u8 b;
            if (flash_read && n->fl.mode == 5)
                b = n->flash[((((cart - 0x08000000) & 0xFFFF) * 2) + i) % FLASH_SIZE];
            else
                b = cart_byte(n, cart + i);
            n->rdram[(dram + i) & (RDRAM_SIZE - 1)] = b;
        }
        dirty_wrapped(n, dram, len);
    } else if (cart >= 0x08000000 && cart < 0x10000000) {
        if (n->save_type == SAVE_SRAM) {
            for (u32 i = 0; i < len; i++)
                n->sram[(cart - 0x08000000 + i) & (SRAM_SIZE - 1)] =
                    n->rdram[(dram + i) & (RDRAM_SIZE - 1)];
            n->save_dirty = 1;
        } else if (n->save_type == SAVE_FLASH) {
            for (u32 i = 0; i < len && i < 128; i++)
                n->fl.page[i] = n->rdram[(dram + i) & (RDRAM_SIZE - 1)];
        }
    }
    r[PI_DRAM_ADDR] = (dram + len + 7) & 0xFFFFF8;
    r[PI_CART_ADDR] = (cart + len + 1) & ~1u;
    r[PI_STATUS] |= 1;
    n64_schedule(n, EV_PI_DMA, 100 + (u64)len * 63 / 25);
}

static void pi_write(n64 *n, u32 reg, u32 v) {
    switch (reg) {
    case PI_DRAM_ADDR: n->pi.reg[reg] = v & 0xFFFFFE; break;
    case PI_CART_ADDR: n->pi.reg[reg] = v & 0xFFFFFFFE; break;
    case PI_RD_LEN: n->pi.reg[reg] = v; pi_dma(n, 0); break;
    case PI_WR_LEN: n->pi.reg[reg] = v; pi_dma(n, 1); break;
    case PI_STATUS:
        if (v & 2) n64_irq_clear(n, MI_INTR_PI);
        if (v & 1) { n->pi.reg[PI_STATUS] &= ~1u; (*n64_due(n, EV_PI_DMA)) = NEVER; }
        break;
    default:
        if (reg < 13) n->pi.reg[reg] = v & 0xFF;
    }
}

static u32 pi_read(n64 *n, u32 reg) {
    if (reg == PI_STATUS)
        return (n->pi.reg[PI_STATUS] & 1) | ((n->mi.intr & MI_INTR_PI) ? 8 : 0);
    if (reg == PI_RD_LEN || reg == PI_WR_LEN) return 0x7F;
    return reg < 13 ? n->pi.reg[reg] : 0;
}

/* ── SI: the PIF ── */

static void si_dma(n64 *n, int to_pif) {
    u32 dram = n->si.dram_addr & 0xFFFFF8;
    if (to_pif) {
        for (int i = 0; i < 64; i++) n->pif_ram[i] = n->rdram[(dram + i) & (RDRAM_SIZE - 1)];
        pif_run(n);
    } else {
        for (int i = 0; i < 64; i++) n->rdram[(dram + i) & (RDRAM_SIZE - 1)] = n->pif_ram[i];
        dirty_wrapped(n, dram, 64);
    }
    n->si.status |= 1;
    n64_schedule(n, EV_SI_DMA, 6000);
}

static void si_write(n64 *n, u32 reg, u32 v) {
    switch (reg) {
    case 0: n->si.dram_addr = v & 0xFFFFFF; break;
    case 1: si_dma(n, 0); break;              /* PIF_AD_RD64B: PIF RAM to RDRAM */
    case 4: si_dma(n, 1); break;              /* PIF_AD_WR64B: RDRAM to PIF RAM */
    case 6: n64_irq_clear(n, MI_INTR_SI); n->si.status &= ~0x1000u; break;
    }
}

static u32 si_read(n64 *n, u32 reg) {
    if (reg == 0) return n->si.dram_addr;
    if (reg == 6) return (n->si.status & 3) | ((n->mi.intr & MI_INTR_SI) ? 0x1000 : 0);
    return 0;
}

/* ── events ── */

void bus_event(n64 *n, int ev) {
    switch (ev) {
    case EV_VI: vi_line(n); break;
    case EV_AI:
        if (n->ai.fifo_n > 0) {
            n->ai.fifo_addr[0] = n->ai.fifo_addr[1];
            n->ai.fifo_len[0] = n->ai.fifo_len[1];
            n->ai.fifo_n--;
        }
        n->ai.left_cycles = 0;
        if (n->ai.fifo_n) ai_start(n);
        break;
    case EV_PI_DMA:
        n->pi.reg[PI_STATUS] &= ~1u;
        n64_irq_raise(n, MI_INTR_PI);
        break;
    case EV_SI_DMA:
        n->si.status &= ~1u;
        n64_irq_raise(n, MI_INTR_SI);
        break;
    case EV_GFX: hle_complete(n); break;
    }
}

void bus_reset(n64 *n) {
    memset(&n->mi, 0, sizeof n->mi);
    memset(&n->vi, 0, sizeof n->vi);
    memset(&n->ai, 0, sizeof n->ai);
    memset(&n->pi, 0, sizeof n->pi);
    memset(&n->ri, 0, sizeof n->ri);
    memset(&n->si, 0, sizeof n->si);
    memset(&n->fl, 0, sizeof n->fl);
    n->mi.version = 0x02020102;
    for (int i = 0; i < EV_COUNT; i++) (*n64_due(n, i)) = NEVER;
    n64_schedule(n, EV_VI, vi_line_cycles(n));
}

/* ── the memory map ── */

static u32 reg_read(n64 *n, u32 a) {
    u32 reg = (a & 0xFFFFF) >> 2;
    switch (a >> 20) {
    case 0x040:
        if (a >= 0x04040000 && a < 0x04080000) return rsp_reg_read(n, 0x04040000 | (a & 0x1C));
        if (a >= 0x04080000 && a < 0x040C0000) return (a & 0xF) ? 0 : rsp_reg_read(n, 0x04080000);
        return 0;
    case 0x041: return rdp_reg_read(n, 0x04100000 | (a & 0x1C));
    case 0x042: return rdp_reg_read(n, 0x04200000 | (a & 0xC));
    case 0x043:
        switch (reg & 3) {
        case 0: return n->mi.mode;
        case 1: return n->mi.version;
        case 2: return n->mi.intr;
        default: return n->mi.mask;
        }
    case 0x044: return vi_read(n, reg);
    case 0x045: return ai_read(n, reg & 7);
    case 0x046: return pi_read(n, reg);
    case 0x047: return reg < 8 ? n->ri.reg[reg] : 0;
    case 0x048: return si_read(n, reg);
    }
    return 0;
}

static void reg_write(n64 *n, u32 a, u32 v) {
    u32 reg = (a & 0xFFFFF) >> 2;
    switch (a >> 20) {
    case 0x040:
        if (a >= 0x04040000 && a < 0x04080000) rsp_reg_write(n, 0x04040000 | (a & 0x1C), v);
        else if (a >= 0x04080000 && a < 0x040C0000 && !(a & 0xF))
            rsp_reg_write(n, 0x04080000, v);
        break;
    case 0x041: rdp_reg_write(n, 0x04100000 | (a & 0x1C), v); break;
    case 0x042: rdp_reg_write(n, 0x04200000 | (a & 0xC), v); break;
    case 0x043: mi_write(n, reg & 3, v); break;
    case 0x044: vi_write(n, reg, v); break;
    case 0x045: ai_write(n, reg & 7, v); break;
    case 0x046: pi_write(n, reg, v); break;
    case 0x047: if (reg < 8) n->ri.reg[reg] = v; break;
    case 0x048: si_write(n, reg, v); break;
    }
}

/* A 32-bit word at an aligned physical address */
static u32 read32(n64 *n, u32 a) {
    if (a < RDRAM_SIZE) return be32(n->rdram + a);
    if (a < 0x04000000) return 0;                                   /* RDRAM registers */
    if (a < 0x04040000) return be32((a & 0x1000 ? n->sp.imem : n->sp.dmem) + (a & 0xFFC));
    if (a < 0x04900000) return reg_read(n, a);
    if (a >= 0x10000000 && a < 0x1FC00000) {
        u32 o = a - 0x10000000;
        if (o + 4 <= n->rom_size) return be32(n->rom + o);
        return open_bus(a);
    }
    if (a >= 0x08000000 && a < 0x10000000) {
        if (n->save_type == SAVE_FLASH) return a & 4 ? n->fl.status_lo : n->fl.status_hi;
        if (n->save_type == SAVE_SRAM) return be32(n->sram + ((a - 0x08000000) & (SRAM_SIZE - 4)));
        return open_bus(a);
    }
    if (a >= 0x1FC00000 && a < 0x1FC007C0) return 0;               /* PIF ROM, locked */
    if (a >= 0x1FC007C0 && a < 0x1FC00800) return be32(n->pif_ram + (a & 0x3C));
    if (a >= 0x05000000 && a < 0x08000000) return open_bus(a);
    return 0;
}

static void isv_write(n64 *n, u32 a, u32 v) {
    u32 o = a - 0x13FF0000;
    if (o == 0x14) {                          /* the length of the text at 0x20 */
        u32 len = v < sizeof n->isv - 0x20 ? v : (u32)sizeof n->isv - 0x20;
        if (len && n->log) {
            char line[512];
            u32 k = 0;
            for (u32 i = 0; i < len; i++) {
                char c = (char)n->isv[0x20 + i];
                if (c == '\n' || k == sizeof line - 1) {
                    line[k] = 0;
                    n->log(n->log_user, line);
                    k = 0;
                    if (c == '\n') continue;
                }
                line[k++] = c;
            }
            if (k) { line[k] = 0; n->log(n->log_user, line); }
        }
        return;
    }
    if (o + 4 <= sizeof n->isv) wbe32(n->isv + o, v);
}

static void write32(n64 *n, u32 a, u32 v) {
    if (a < RDRAM_SIZE) { wbe32(n->rdram + a, v); return; }
    if (a < 0x04000000) return;
    if (a < 0x04040000) {
        wbe32((a & 0x1000 ? n->sp.imem : n->sp.dmem) + (a & 0xFFC), v);
        return;
    }
    if (a < 0x04900000) { reg_write(n, a, v); return; }
    if (a >= 0x13FF0000 && a < 0x14000000) { isv_write(n, a, v); return; }
    if (a >= 0x08000000 && a < 0x10000000) {
        if (n->save_type == SAVE_FLASH) {
            if (a >= 0x08010000) flash_command(n, v);
        } else if (n->save_type == SAVE_SRAM) {
            wbe32(n->sram + ((a - 0x08000000) & (SRAM_SIZE - 4)), v);
            n->save_dirty = 1;
        }
        return;
    }
    if (a >= 0x1FC007C0 && a < 0x1FC00800) {
        wbe32(n->pif_ram + (a & 0x3C), v);
        pif_run(n);
    }
}

u64 n64_read(n64 *n, u32 a, int size) {
    a &= 0x1FFFFFFF;
    /* DMEM and IMEM take any size directly */
    if (a >= 0x04000000 && a < 0x04040000) {
        const u8 *m = (a & 0x1000 ? n->sp.imem : n->sp.dmem);
        u32 o = a & 0xFFF;
        u64 v = 0;
        for (int i = 0; i < size; i++) v = v << 8 | m[(o + i) & 0xFFF];
        return v;
    }
    if (a >= 0x10000000 && a < 0x1FC00000 && size < 4) {
        u64 v = 0;
        for (int i = 0; i < size; i++) v = v << 8 | cart_byte(n, a + i);
        return v;
    }
    switch (size) {
    case 8: return (u64)read32(n, a & ~7u) << 32 | read32(n, (a & ~7u) + 4);
    case 4: return read32(n, a & ~3u);
    case 2: return (read32(n, a & ~3u) >> (8 * (2 - (a & 2)))) & 0xFFFF;
    default: return (read32(n, a & ~3u) >> (8 * (3 - (a & 3)))) & 0xFF;
    }
}

void n64_write(n64 *n, u32 a, u64 v, int size) {
    a &= 0x1FFFFFFF;
    if (a < RDRAM_SIZE) {
        u8 *p = n->rdram + a;
        switch (size) {
        case 8: if (a + 8 <= RDRAM_SIZE) wbe64(p, v); return;
        case 4: wbe32(p, (u32)v); return;
        case 2: wbe16(p, (u16)v); return;
        default: *p = (u8)v; return;
        }
    }
    if (a >= 0x04000000 && a < 0x04040000) {
        u8 *m = (a & 0x1000 ? n->sp.imem : n->sp.dmem);
        u32 o = a & 0xFFF;
        for (int i = size - 1; i >= 0; i--, v >>= 8) m[(o + i) & 0xFFF] = (u8)v;
        return;
    }
    if (a >= 0x1FC007C0 && a < 0x1FC00800 && size < 4) {
        u32 o = a & 0x3F;
        for (int i = size - 1; i >= 0; i--, v >>= 8) n->pif_ram[(o + i) & 0x3F] = (u8)v;
        pif_run(n);
        return;
    }
    switch (size) {
    case 8: write32(n, a & ~7u, (u32)(v >> 32)); return;
    case 4: write32(n, a & ~3u, (u32)v); return;
    /* Narrow writes to registers put the value in its byte lane of the word */
    case 2: write32(n, a & ~3u, (u32)(v & 0xFFFF) << (8 * (2 - (a & 2)))); return;
    default: write32(n, a & ~3u, (u32)(v & 0xFF) << (8 * (3 - (a & 3)))); return;
    }
}
