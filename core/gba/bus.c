/* Memory map, IO register dispatch and wait states. */
#define GBA_INTERNAL
#include "gba.h"

static inline u32 vram_off(u32 addr) {
    u32 o = addr & 0x1FFFF;
    return o >= 0x18000 ? o - 0x8000 : o;
}

static inline u32 open_bus(G *g) { return g->s.last_op; }

void bus_update_waitstates(G *g) {
    gba_state *s = &g->s;
    static const u8 nt[4] = {4, 3, 2, 8};
    u16 w = IO(0x204);
    for (int r = 0; r < 16; r++) { s->ws_n16[r] = s->ws_s16[r] = s->ws_n32[r] = s->ws_s32[r] = 1; }
    s->ws_n16[2] = s->ws_s16[2] = 3;
    s->ws_n32[2] = s->ws_s32[2] = 6;
    s->ws_n32[5] = s->ws_s32[5] = 2;
    s->ws_n32[6] = s->ws_s32[6] = 2;
    int n[3] = {1 + nt[(w >> 2) & 3], 1 + nt[(w >> 5) & 3], 1 + nt[(w >> 8) & 3]};
    int sq[3] = {1 + (((w >> 4) & 1) ? 1 : 2), 1 + (((w >> 7) & 1) ? 1 : 4), 1 + (((w >> 10) & 1) ? 1 : 8)};
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 2; k++) {
            int r = 8 + i * 2 + k;
            s->ws_n16[r] = (u8)n[i];
            s->ws_s16[r] = (u8)sq[i];
            s->ws_n32[r] = (u8)(n[i] + sq[i]);
            s->ws_s32[r] = (u8)(2 * sq[i]);
        }
    }
    int sr = 1 + nt[w & 3];
    for (int r = 0xE; r <= 0xF; r++) s->ws_n16[r] = s->ws_s16[r] = s->ws_n32[r] = s->ws_s32[r] = (u8)sr;
}

/* ───────────── IO registers ───────────── */

u16 io_read16(G *g, u32 off) {
    off &= 0x3FE;
    if (off >= 0x60 && off < 0xB0) return apu_read(g, off);
    if (off >= 0x100 && off < 0x110) {
        if ((off & 3) == 0) return timer_read(g, (int)(off - 0x100) >> 2);
        return IO(off);
    }
    if ((off >= 0x120 && off < 0x130) || off == 0x134 || (off >= 0x140 && off < 0x15A)) return sio_read(g, off);
    switch (off) {
    case 0x000: case 0x002: case 0x004: case 0x006:
    case 0x008: case 0x00A: case 0x00C: case 0x00E:
    case 0x048: case 0x04A: case 0x050: case 0x052:
        return IO(off);
    case 0x0BA: case 0x0C6: case 0x0D2: case 0x0DE:
        return IO(off) & (off == 0x0DE ? 0xFFE0 : 0xF7E0);
    case 0x130: return g->s.keys;
    case 0x132: return IO(off) & 0xC3FF;
    case 0x200: case 0x202: return IO(off) & 0x3FFF;
    case 0x204: return IO(off) & 0xDFFF;
    case 0x208: return IO(off) & 1;
    case 0x300: return IO(off) & 0x00FF;
    default: return 0;
    }
}

static void affine_latch(G *g, u32 off) {
    int bg = off >= 0x38;
    u32 base = bg ? 0x38 : 0x28;
    u32 x = IO(base) | (u32)IO(base + 2) << 16;
    u32 y = IO(base + 4) | (u32)IO(base + 6) << 16;
    if (off < base + 4) g->s.bgx[bg] = (s32)(x << 4) >> 4;
    else g->s.bgy[bg] = (s32)(y << 4) >> 4;
}

void ppu_write(G *g, u32 off, u16 v) {
    switch (off) {
    case 0x004: IO(4) = (u16)((IO(4) & 7) | (v & 0xFFB8)); return;
    case 0x006: return;
    default: break;
    }
    IO(off) = v;
    if (off >= 0x28 && off < 0x30) affine_latch(g, off);
    else if (off >= 0x38 && off < 0x40) affine_latch(g, off);
}

void gba_check_keypad(G *g) {
    u16 cnt = IO(0x132);
    if (!(cnt & 0x4000)) return;
    u16 pressed = (u16)(~g->s.keys & 0x3FF), sel = cnt & 0x3FF;
    int hit = (cnt & 0x8000) ? ((pressed & sel) == sel && sel) : (pressed & sel) != 0;
    if (hit) gba_irq(g, IRQ_KEYPAD);
}

void io_write16(G *g, u32 off, u16 v) {
    off &= 0x3FE;
    if (off < 0x60) { ppu_write(g, off, v); return; }
    if (off < 0xB0) { apu_write(g, off, v); return; }
    if (off < 0xE0) {
        u32 rel = off - 0xB0;
        int ch = (int)(rel / 12);
        if (rel % 12 == 10) dma_write_ctrl(g, ch, v);
        else IO(off) = v;
        return;
    }
    if (off >= 0x100 && off < 0x110) {
        int i = (int)(off - 0x100) >> 2;
        if (off & 2) timer_write_ctrl(g, i, v);
        else IO(off) = v;   /* reload; picked up on next overflow/start */
        return;
    }
    if ((off >= 0x120 && off < 0x130) || off == 0x134 || (off >= 0x140 && off < 0x15A)) { sio_write(g, off, v); return; }
    switch (off) {
    case 0x130: return;
    case 0x132: IO(off) = v; gba_check_keypad(g); return;
    case 0x200: IO(off) = v; gba_update_irq(g); return;
    case 0x202: IO(off) &= (u16)~v; gba_update_irq(g); return;
    case 0x204: IO(off) = v; bus_update_waitstates(g); return;
    case 0x208: IO(off) = v & 1; gba_update_irq(g); return;
    case 0x300:
        io_write8(g, 0x300, (u8)v);
        io_write8(g, 0x301, (u8)(v >> 8));
        return;
    default:
        if (off < 0x400) IO(off) = v;
        return;
    }
}

void io_write8(G *g, u32 off, u8 v) {
    off &= 0x3FF;
    if (off >= 0xA0 && off < 0xA8) { apu_fifo_write(g, (off >= 0xA4), v, 1); return; }
    switch (off) {
    case 0x202: IO(0x202) &= (u16)~v; gba_update_irq(g); return;
    case 0x203: IO(0x202) &= (u16)~(v << 8); gba_update_irq(g); return;
    case 0x300: IO(0x300) = (u16)((IO(0x300) & 0xFF00) | (v & 1)); return;
    case 0x301:
        g->s.halted = (v & 0x80) ? 2 : 1;
        return;
    default: break;
    }
    u16 cur = IO(off & ~1u);
    u16 nv = (off & 1) ? (u16)((cur & 0x00FF) | (v << 8)) : (u16)((cur & 0xFF00) | v);
    io_write16(g, off & ~1u, nv);
}

/* ───────────── reads ───────────── */

static inline u32 rom_read16(G *g, u32 addr) {
    u32 o = addr & 0x1FFFFFE;
    if (o < g->rom_size) return rd16(g->rom + o);
    return (addr >> 1) & 0xFFFF;
}

static u32 rom_slow16(G *g, u32 addr) {
    if (cart_eeprom_addr(g, addr)) return cart_eeprom_read(g);
    if (g->s.cart.has_rtc && (addr & 0x1FFFFFF) >= 0xC4 && (addr & 0x1FFFFFF) < 0xCA) {
        u16 v;
        if (cart_gpio_read(g, addr & 0x1FFFFFE, &v)) return v;
    }
    return rom_read16(g, addr);
}

u32 bus_read32(G *g, u32 addr) {
    addr &= ~3u;
    switch (addr >> 24) {
    case 0x00:
        if (addr < 0x4000) return (g->s.exec < 0x4000) ? rd32(g->bios + addr) : g->s.bios_last;
        return open_bus(g);
    case 0x02: return rd32(g->s.ewram + (addr & 0x3FFFF));
    case 0x03: return rd32(g->s.iwram + (addr & 0x7FFF));
    case 0x04:
        if ((addr & 0xFFFFFF) < 0x400) return io_read16(g, addr) | (u32)io_read16(g, addr + 2) << 16;
        return 0;
    case 0x05: return rd32(g->s.pram + (addr & 0x3FF));
    case 0x06: return rd32(g->s.vram + vram_off(addr));
    case 0x07: return rd32(g->s.oam + (addr & 0x3FF));
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: {
        u32 o = addr & 0x1FFFFFC;
        if (o + 4 <= g->rom_size && !(g->s.cart.has_rtc && o == 0xC4) && !(g->s.cart.has_rtc && o == 0xC8))
            return rd32(g->rom + o);
        return rom_slow16(g, addr) | rom_slow16(g, addr + 2) << 16;
    }
    case 0x0D:
        return rom_slow16(g, addr) | rom_slow16(g, addr + 2) << 16;
    case 0x0E: case 0x0F:
        return cart_save_read(g, addr) * 0x01010101u;
    default: return open_bus(g);
    }
}

u16 bus_read16(G *g, u32 addr) {
    u32 a = addr & ~1u;
    switch (addr >> 24) {
    case 0x00:
        if (a < 0x4000) return (u16)((g->s.exec < 0x4000) ? rd16(g->bios + a) : g->s.bios_last >> ((a & 2) * 8));
        return (u16)(open_bus(g) >> ((a & 2) * 8));
    case 0x02: return rd16(g->s.ewram + (a & 0x3FFFF));
    case 0x03: return rd16(g->s.iwram + (a & 0x7FFF));
    case 0x04:
        if ((a & 0xFFFFFF) < 0x400) return io_read16(g, a);
        return 0;
    case 0x05: return rd16(g->s.pram + (a & 0x3FF));
    case 0x06: return rd16(g->s.vram + vram_off(a));
    case 0x07: return rd16(g->s.oam + (a & 0x3FF));
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
        return (u16)rom_slow16(g, a);
    case 0x0E: case 0x0F:
        return (u16)(cart_save_read(g, addr) * 0x0101u);
    default: return (u16)(open_bus(g) >> ((a & 2) * 8));
    }
}

u8 bus_read8(G *g, u32 addr) {
    switch (addr >> 24) {
    case 0x00:
        if (addr < 0x4000) return (g->s.exec < 0x4000) ? g->bios[addr] : (u8)(g->s.bios_last >> ((addr & 3) * 8));
        return (u8)(open_bus(g) >> ((addr & 3) * 8));
    case 0x02: return g->s.ewram[addr & 0x3FFFF];
    case 0x03: return g->s.iwram[addr & 0x7FFF];
    case 0x04:
        if ((addr & 0xFFFFFF) < 0x400) return (u8)(io_read16(g, addr & ~1u) >> ((addr & 1) * 8));
        return 0;
    case 0x05: return g->s.pram[addr & 0x3FF];
    case 0x06: return g->s.vram[vram_off(addr)];
    case 0x07: return g->s.oam[addr & 0x3FF];
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
        return (u8)(rom_slow16(g, addr & ~1u) >> ((addr & 1) * 8));
    case 0x0E: case 0x0F:
        return cart_save_read(g, addr);
    default: return (u8)(open_bus(g) >> ((addr & 3) * 8));
    }
}

u32 bus_peek32(G *g, u32 addr) {
    u32 save_exec = g->s.exec;
    g->s.exec = 0;
    u32 v = ((addr >> 24) == 0x0D || (addr >> 24) == 0x04) ? 0 : bus_read32(g, addr);
    g->s.exec = save_exec;
    return v;
}

/* ───────────── writes ───────────── */

static void rom_write16(G *g, u32 addr, u16 v) {
    if (cart_eeprom_addr(g, addr)) { cart_eeprom_write(g, v); return; }
    if (g->s.cart.has_rtc) cart_gpio_write(g, addr & 0x1FFFFFE, v);
}

void bus_write32(G *g, u32 addr, u32 v) {
    if ((addr >> 25) == 7) {   /* SRAM/Flash: 8-bit bus, sees the unaligned address */
        cart_save_write(g, addr, (u8)(v >> ((addr & 3) * 8)));
        return;
    }
    addr &= ~3u;
    switch (addr >> 24) {
    case 0x02: wr32(g->s.ewram + (addr & 0x3FFFF), v); return;
    case 0x03: wr32(g->s.iwram + (addr & 0x7FFF), v); return;
    case 0x04: {
        u32 o = addr & 0xFFFFFF;
        if (o >= 0xA0 && o < 0xA8) { apu_fifo_write(g, o >= 0xA4, v, 4); return; }
        if (o < 0x400) { io_write16(g, o, (u16)v); io_write16(g, o + 2, (u16)(v >> 16)); }
        return;
    }
    case 0x05: wr32(g->s.pram + (addr & 0x3FF), v); return;
    case 0x06: wr32(g->s.vram + vram_off(addr), v); return;
    case 0x07: wr32(g->s.oam + (addr & 0x3FF), v); return;
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
        rom_write16(g, addr, (u16)v);
        rom_write16(g, addr + 2, (u16)(v >> 16));
        return;
    case 0x0E: case 0x0F:
        cart_save_write(g, addr, (u8)(v >> ((addr & 3) * 8)));
        return;
    default: return;
    }
}

void bus_write16(G *g, u32 addr, u16 v) {
    u32 a = addr & ~1u;
    switch (addr >> 24) {
    case 0x02: wr16(g->s.ewram + (a & 0x3FFFF), v); return;
    case 0x03: wr16(g->s.iwram + (a & 0x7FFF), v); return;
    case 0x04: {
        u32 o = a & 0xFFFFFF;
        if (o >= 0xA0 && o < 0xA8) { apu_fifo_write(g, o >= 0xA4, v, 2); return; }
        if (o < 0x400) io_write16(g, o, v);
        return;
    }
    case 0x05: wr16(g->s.pram + (a & 0x3FF), v); return;
    case 0x06: wr16(g->s.vram + vram_off(a), v); return;
    case 0x07: wr16(g->s.oam + (a & 0x3FF), v); return;
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
        rom_write16(g, a, v);
        return;
    case 0x0E: case 0x0F:
        cart_save_write(g, addr, (u8)(v >> ((addr & 1) * 8)));
        return;
    default: return;
    }
}

void bus_write8(G *g, u32 addr, u8 v) {
    switch (addr >> 24) {
    case 0x02: g->s.ewram[addr & 0x3FFFF] = v; return;
    case 0x03: g->s.iwram[addr & 0x7FFF] = v; return;
    case 0x04:
        if ((addr & 0xFFFFFF) < 0x400) io_write8(g, addr & 0xFFFFFF, v);
        return;
    case 0x05: wr16(g->s.pram + (addr & 0x3FE), (u16)(v * 0x101)); return;
    case 0x06: {
        u32 o = vram_off(addr);
        u32 limit = (IO(0) & 7) >= 3 ? 0x14000 : 0x10000;
        if (o < limit) wr16(g->s.vram + (o & ~1u), (u16)(v * 0x101));
        return;
    }
    case 0x07: return;
    case 0x0E: case 0x0F:
        cart_save_write(g, addr, v);
        return;
    default: return;
    }
}

/* ───────────── instruction fetch ───────────── */

static inline int fetch_cost(G *g, u32 r, int wide, int seq) {
    if (seq && r >= 8 && r <= 0xD && (IO(0x204) & 0x4000)) return wide ? 2 : 1;
    return wide ? (seq ? g->s.ws_s32[r] : g->s.ws_n32[r]) : (seq ? g->s.ws_s16[r] : g->s.ws_n16[r]);
}

u32 bus_fetch32(G *g, u32 addr, int seq) {
    u32 v, r = addr >> 24;
    switch (r) {
    case 0x00:
        if (addr < 0x4000) {
            v = rd32(g->bios + addr);
            g->s.bios_last = v;
        } else v = open_bus(g);
        g->s.now += 1;
        break;
    case 0x03: v = rd32(g->s.iwram + (addr & 0x7FFC)); g->s.now += 1; break;
    case 0x02: v = rd32(g->s.ewram + (addr & 0x3FFFC)); g->s.now += 6; break;
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: {
        u32 o = addr & 0x1FFFFFC;
        v = (o + 4 <= g->rom_size) ? rd32(g->rom + o) : bus_read32(g, addr);
        g->s.now += fetch_cost(g, r, 1, seq);
        break;
    }
    default:
        v = bus_read32(g, addr);
        g->s.now += r < 16 ? fetch_cost(g, r, 1, seq) : 1;
        break;
    }
    g->s.last_op = v;
    return v;
}

u16 bus_fetch16(G *g, u32 addr, int seq) {
    u32 v, r = addr >> 24;
    switch (r) {
    case 0x00:
        if (addr < 0x4000) {
            v = rd16(g->bios + addr);
            g->s.bios_last = rd32(g->bios + (addr & 0x3FFC));
        } else v = open_bus(g) >> ((addr & 2) * 8);
        g->s.now += 1;
        break;
    case 0x03: v = rd16(g->s.iwram + (addr & 0x7FFE)); g->s.now += 1; break;
    case 0x02: v = rd16(g->s.ewram + (addr & 0x3FFFE)); g->s.now += 3; break;
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: {
        u32 o = addr & 0x1FFFFFE;
        v = (o + 2 <= g->rom_size) ? rd16(g->rom + o) : bus_read16(g, addr);
        g->s.now += fetch_cost(g, r, 0, seq);
        break;
    }
    default:
        v = bus_read16(g, addr);
        g->s.now += r < 16 ? fetch_cost(g, r, 0, seq) : 1;
        break;
    }
    g->s.last_op = v | v << 16;
    return (u16)v;
}
