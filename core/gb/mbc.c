/* Cartridge mappers: ROM only, MBC1, MBC2, MBC3 (+RTC, MBC30), MBC5. */
#include <time.h>

#include "gb_int.h"

#define S (g->s)

static const uint32_t RAM_SIZES[6] = { 0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000 };

int64_t gb_host_time(gb_core *g) { return (int64_t)time(NULL) + g->rtc_offset; }

void gb_mbc_init(gb_core *g)
{
    uint8_t type = g->rom[0x147], rs = g->rom[0x149];
    g->mbc = MBC_NONE;
    g->battery = g->has_rtc = g->rumble = 0;
    g->cram_size = rs < 6 ? RAM_SIZES[rs] : 0;
    switch (type) {
    case 0x00: break;
    case 0x08: break;
    case 0x09: g->battery = 1; break;
    case 0x01: case 0x02: g->mbc = MBC_1; break;
    case 0x03: g->mbc = MBC_1; g->battery = 1; break;
    case 0x05: g->mbc = MBC_2; break;
    case 0x06: g->mbc = MBC_2; g->battery = 1; break;
    case 0x0F: case 0x10: g->mbc = MBC_3; g->has_rtc = 1; g->battery = 1; break;
    case 0x11: case 0x12: g->mbc = MBC_3; break;
    case 0x13: g->mbc = MBC_3; g->battery = 1; break;
    case 0x19: case 0x1A: g->mbc = MBC_5; break;
    case 0x1B: g->mbc = MBC_5; g->battery = 1; break;
    case 0x1C: case 0x1D: g->mbc = MBC_5; g->rumble = 1; break;
    case 0x1E: g->mbc = MBC_5; g->rumble = 1; g->battery = 1; break;
    default: g->mbc = g->rom_len > 0x8000 ? MBC_5 : MBC_NONE; break;
    }
    if (g->mbc == MBC_2) g->cram_size = 512;
    if (g->mbc == MBC_NONE && type == 0x00) g->cram_size = 0;
    if (g->cram_size > GB_CRAM_MAX) g->cram_size = GB_CRAM_MAX;
    g->mbc30 = g->mbc == MBC_3 && (g->rom_len > 0x200000 || g->cram_size > 0x8000);
    S.rom_bank = 1;
    S.ram_bank = 0;
    S.ram_enable = 0;
    S.mbc1_bank2 = 0;
    S.mbc1_mode = 0;
}

uint8_t gb_mbc_read_rom(gb_core *g, uint16_t a)
{
    uint32_t bank;
    if (a < 0x4000) {
        bank = (g->mbc == MBC_1 && S.mbc1_mode) ? (S.mbc1_bank2 << 5) : 0;
    } else {
        switch (g->mbc) {
        case MBC_NONE: bank = 1; break;
        case MBC_1: bank = (S.mbc1_bank2 << 5) | S.rom_bank; break;
        default: bank = S.rom_bank; break;
        }
    }
    bank &= g->rom_mask;
    return g->rom[(bank << 14) | (a & 0x3FFF)];
}

/* ─── MBC3 real-time clock ─────────────────────────────────────────── */

void gb_rtc_update(gb_core *g)
{
    if (!g->has_rtc) return;
    int64_t now = gb_host_time(g);
    int64_t delta = now - S.rtc_last;
    S.rtc_last = now;
    if ((S.rtc[4] & 0x40) || delta <= 0) return;   /* halted, or the host clock went back */
    uint64_t t = (uint64_t)S.rtc[0] + (uint64_t)delta;
    S.rtc[0] = t % 60; t /= 60;
    t += S.rtc[1]; S.rtc[1] = t % 60; t /= 60;
    t += S.rtc[2]; S.rtc[2] = t % 24; t /= 24;
    uint64_t days = (uint64_t)S.rtc[3] | ((uint64_t)(S.rtc[4] & 1) << 8);
    days += t;
    if (days > 511) { S.rtc[4] |= 0x80; days %= 512; }
    S.rtc[3] = days & 0xFF;
    S.rtc[4] = (S.rtc[4] & 0xFE) | ((days >> 8) & 1);
}

static const uint8_t RTC_MASK[5] = { 0x3F, 0x3F, 0x1F, 0xFF, 0xC1 };

/* ─── Writes to 0000-7FFF: mapper registers ────────────────────────── */

void gb_mbc_write_rom(gb_core *g, uint16_t a, uint8_t v)
{
    switch (g->mbc) {
    case MBC_NONE: return;
    case MBC_1:
        if (a < 0x2000) S.ram_enable = (v & 0x0F) == 0x0A;
        else if (a < 0x4000) { S.rom_bank = v & 0x1F; if (!S.rom_bank) S.rom_bank = 1; }
        else if (a < 0x6000) S.mbc1_bank2 = v & 3;
        else S.mbc1_mode = v & 1;
        return;
    case MBC_2:
        if (a >= 0x4000) return;
        if (a & 0x100) { S.rom_bank = v & 0x0F; if (!S.rom_bank) S.rom_bank = 1; }
        else S.ram_enable = (v & 0x0F) == 0x0A;
        return;
    case MBC_3:
        if (a < 0x2000) S.ram_enable = (v & 0x0F) == 0x0A;
        else if (a < 0x4000) {
            S.rom_bank = v & (g->mbc30 ? 0xFF : 0x7F);
            if (!S.rom_bank) S.rom_bank = 1;
        } else if (a < 0x6000) S.ram_bank = v & 0x0F;
        else {
            if (S.rtc_latch_prev == 0 && v == 1 && g->has_rtc) {
                gb_rtc_update(g);
                for (int i = 0; i < 5; i++) S.rtc_latched[i] = S.rtc[i];
            }
            S.rtc_latch_prev = v;
        }
        return;
    case MBC_5:
        if (a < 0x2000) S.ram_enable = (v & 0x0F) == 0x0A;
        else if (a < 0x3000) S.rom_bank = (S.rom_bank & 0x100) | v;
        else if (a < 0x4000) S.rom_bank = (S.rom_bank & 0xFF) | ((v & 1) << 8);
        else if (a < 0x6000) S.ram_bank = v & (g->rumble ? 0x07 : 0x0F);
        return;
    }
}

/* ─── A000-BFFF: cartridge RAM / RTC ───────────────────────────────── */

static int32_t ram_offset(gb_core *g, uint16_t a)
{
    if (!g->cram_size) return -1;
    uint32_t bank;
    switch (g->mbc) {
    case MBC_NONE: bank = 0; break;
    case MBC_1: bank = S.mbc1_mode ? S.mbc1_bank2 : 0; break;
    case MBC_2: return a & 0x1FF;
    default: bank = S.ram_bank; break;
    }
    return (int32_t)(((bank << 13) | (a & 0x1FFF)) % g->cram_size);
}

uint8_t gb_mbc_read_ram(gb_core *g, uint16_t a)
{
    if (g->mbc != MBC_NONE && !S.ram_enable) return 0xFF;
    if (g->mbc == MBC_3 && S.ram_bank >= 0x08) {
        if (!g->has_rtc || S.ram_bank > 0x0C) return 0xFF;
        int r = S.ram_bank - 8;
        return S.rtc_latched[r] & RTC_MASK[r];
    }
    if (g->mbc == MBC_3 && !g->mbc30 && S.ram_bank > 3) return 0xFF;
    int32_t o = ram_offset(g, a);
    if (o < 0) return 0xFF;
    if (g->mbc == MBC_2) return S.cram[o] | 0xF0;
    return S.cram[o];
}

void gb_mbc_write_ram(gb_core *g, uint16_t a, uint8_t v)
{
    if (g->mbc != MBC_NONE && !S.ram_enable) return;
    if (g->mbc == MBC_3 && S.ram_bank >= 0x08) {
        if (!g->has_rtc || S.ram_bank > 0x0C) return;
        int r = S.ram_bank - 8;
        gb_rtc_update(g);
        S.rtc[r] = v & RTC_MASK[r];
        S.rtc_latched[r] = S.rtc[r];
        g->save_dirty = 1;
        return;
    }
    if (g->mbc == MBC_3 && !g->mbc30 && S.ram_bank > 3) return;
    int32_t o = ram_offset(g, a);
    if (o < 0) return;
    if (g->mbc == MBC_2) v &= 0x0F;
    if (S.cram[o] != v) {
        S.cram[o] = v;
        if (g->battery) g->save_dirty = 1;
    }
}
