/* Cartridge: save type detection, SRAM, Flash 64K/128K, EEPROM 512B/8K and the
 * GPIO real-time clock (Seiko S-3511, used by Pokémon Ruby/Sapphire/Emerald). */
#define _POSIX_C_SOURCE 200809L
#define GBA_INTERNAL
#include <string.h>
#include <time.h>
#include "gba.h"

static int rom_has(const G *g, const char *str) {
    size_t n = strlen(str);
    if (g->rom_size < n) return 0;
    for (u32 i = 0; i + n <= g->rom_size; i += 4)
        if (memcmp(g->rom + i, str, n) == 0) return 1;
    return 0;
}

void cart_init(G *g) {
    gba_cart *c = &g->s.cart;
    memset(c, 0, sizeof *c);
    if (rom_has(g, "EEPROM_V")) c->type = SAVE_EEPROM;
    else if (rom_has(g, "FLASH1M_V")) c->type = SAVE_FLASH128;
    else if (rom_has(g, "FLASH512_V") || rom_has(g, "FLASH_V")) c->type = SAVE_FLASH64;
    else if (rom_has(g, "SRAM_V") || rom_has(g, "SRAM_F_V")) c->type = SAVE_SRAM;
    else c->type = SAVE_NONE;
    static const char *rtc_codes[] = {"AXV", "AXP", "BPE", "U3I", "U32", "U33"};
    for (size_t i = 0; i < sizeof rtc_codes / sizeof *rtc_codes; i++)
        if (memcmp(g->code, rtc_codes[i], 3) == 0) c->has_rtc = 1;
    if (rom_has(g, "SIIRTC_V")) c->has_rtc = 1;
    c->rtc.control = 0x40;   /* 24-hour mode */
}

size_t cart_save_bytes(const G *g) {
    switch (g->s.cart.type) {
    case SAVE_FLASH64: return 0x10000;
    case SAVE_FLASH128: return 0x20000;
    case SAVE_EEPROM: return g->s.cart.eeprom_bits == 14 ? 0x2000 : 0x200;
    default: return 0x8000;
    }
}

/* ───────────── SRAM / Flash ───────────── */

u8 cart_save_read(G *g, u32 addr) {
    gba_cart *c = &g->s.cart;
    u32 o = addr & 0xFFFF;
    switch (c->type) {
    case SAVE_SRAM: return g->s.save[o & 0x7FFF];
    case SAVE_FLASH64: case SAVE_FLASH128:
        if (c->flash_id && o < 2) {
            if (c->type == SAVE_FLASH64) return o ? 0x1B : 0x32;
            return o ? 0x13 : 0x62;
        }
        return g->s.save[(u32)c->flash_bank * 0x10000 + o];
    default: return 0xFF;
    }
}

static void flash_write(G *g, u32 o, u8 v) {
    gba_cart *c = &g->s.cart;
    u32 base = (u32)c->flash_bank * 0x10000;
    if (c->flash_write) {
        g->s.save[base + o] = v;
        c->flash_write = 0;
        c->dirty = 1;
        return;
    }
    if (c->flash_bank_next && o == 0) {
        c->flash_bank = v & 1;
        c->flash_bank_next = 0;
        return;
    }
    if (v == 0xF0 && c->flash_state != 2) { c->flash_id = 0; c->flash_state = 0; return; }
    switch (c->flash_state) {
    case 0:
        if (o == 0x5555 && v == 0xAA) c->flash_state = 1;
        return;
    case 1:
        c->flash_state = (o == 0x2AAA && v == 0x55) ? 2 : 0;
        return;
    default:
        c->flash_state = 0;
        if (o == 0x5555) {
            switch (v) {
            case 0x90: c->flash_id = 1; break;
            case 0xF0: c->flash_id = 0; break;
            case 0x80: c->flash_erase = 1; return;
            case 0x10:
                if (c->flash_erase) {
                    memset(g->s.save, 0xFF, c->type == SAVE_FLASH128 ? 0x20000 : 0x10000);
                    c->dirty = 1;
                }
                break;
            case 0xA0: c->flash_write = 1; break;
            case 0xB0: if (c->type == SAVE_FLASH128) c->flash_bank_next = 1; break;
            default: break;
            }
            c->flash_erase = 0;
        } else if (v == 0x30 && c->flash_erase) {
            memset(g->s.save + base + (o & 0xF000), 0xFF, 0x1000);
            c->flash_erase = 0;
            c->dirty = 1;
        }
        return;
    }
}

void cart_save_write(G *g, u32 addr, u8 v) {
    gba_cart *c = &g->s.cart;
    u32 o = addr & 0xFFFF;
    if (c->type == SAVE_NONE) c->type = (o == 0x5555 && v == 0xAA) ? SAVE_FLASH64 : SAVE_SRAM;
    switch (c->type) {
    case SAVE_SRAM:
        if (g->s.save[o & 0x7FFF] != v) { g->s.save[o & 0x7FFF] = v; c->dirty = 1; }
        return;
    case SAVE_FLASH64: case SAVE_FLASH128:
        flash_write(g, o, v);
        return;
    default: return;
    }
}

/* ───────────── EEPROM (serial, accessed by DMA3 through 0x0D) ───────────── */

int cart_eeprom_addr(G *g, u32 addr) {
    if (g->s.cart.type != SAVE_EEPROM || (addr >> 24) != 0x0D) return 0;
    if (g->rom_size > 0x1000000) return (addr & 0xFFFFFF) >= 0xFFFF00;
    return 1;
}

void cart_eeprom_dma_hint(G *g, u32 count) {
    gba_cart *c = &g->s.cart;
    if (c->type == SAVE_NONE) c->type = SAVE_EEPROM;
    if (c->type != SAVE_EEPROM) return;
    if (count == 9 || count == 73) c->eeprom_bits = 6;
    else if (count == 17 || count == 81) c->eeprom_bits = 14;
}

/* ee_state: 0 receiving a command, 2 read data pending */
void cart_eeprom_write(G *g, u16 v) {
    gba_cart *c = &g->s.cart;
    int bit = v & 1;
    int ab = c->eeprom_bits ? c->eeprom_bits : 6;
    if (c->ee_state == 2) { c->ee_state = 0; c->ee_count = 0; }
    int i = c->ee_count++;
    if (i == 0) {
        if (!bit) { c->ee_count = 0; return; }   /* commands start with a 1 */
        c->ee_cmd = 1; c->ee_addr = 0; c->ee_buf = 0;
        return;
    }
    if (i == 1) { c->ee_cmd = 2 | bit; return; }
    if (i < 2 + ab) { c->ee_addr = (c->ee_addr << 1) | (u32)bit; return; }
    if (c->ee_cmd == 3) {
        /* read request: this is the stop bit */
        c->ee_addr &= 0x3FF;
        c->ee_state = 2;
        c->ee_read_pos = 0;
        c->ee_count = 0;
        return;
    }
    if (c->ee_cmd == 2) {
        if (i < 2 + ab + 64) { c->ee_buf = (c->ee_buf << 1) | (u64)bit; return; }
        u32 a = (c->ee_addr & 0x3FF) * 8;
        if (ab == 6) a &= 0x1FF;
        for (int k = 0; k < 8; k++) g->s.save[a + k] = (u8)(c->ee_buf >> (56 - 8 * k));
        c->dirty = 1;
        c->ee_count = 0;
        return;
    }
    c->ee_count = 0;
}

u16 cart_eeprom_read(G *g) {
    gba_cart *c = &g->s.cart;
    if (c->ee_state != 2) return 1;
    int p = c->ee_read_pos++;
    if (p < 4) return 0;
    int d = p - 4;
    if (d >= 63) c->ee_state = 0;
    u32 a = (c->ee_addr & 0x3FF) * 8;
    if ((c->eeprom_bits ? c->eeprom_bits : 6) == 6) a &= 0x1FF;
    return (g->s.save[a + (u32)(d >> 3)] >> (7 - (d & 7))) & 1;
}

/* ───────────── GPIO + RTC ───────────── */

static const int RTC_BYTES[8] = {0, 0, 7, 0, 1, 0, 3, 0};

static u8 bcd(int v) { return (u8)(((v / 10) % 10) << 4 | (v % 10)); }

static void rtc_update_clock(G *g) {
    gba_rtc *r = &g->s.cart.rtc;
    time_t t = time(NULL) + (time_t)g->s.rtc_offset;
    struct tm tm;
    if (!localtime_r(&t, &tm)) memset(&tm, 0, sizeof tm);
    r->time[0] = bcd(tm.tm_year >= 100 ? tm.tm_year - 100 : 0);
    r->time[1] = bcd(tm.tm_mon + 1);
    r->time[2] = bcd(tm.tm_mday);
    r->time[3] = bcd(tm.tm_wday);
    if (r->control & 0x40) r->time[4] = bcd(tm.tm_hour);
    else r->time[4] = (u8)(bcd(tm.tm_hour % 12) | (tm.tm_hour >= 12 ? 0x80 : 0));
    r->time[5] = bcd(tm.tm_min);
    r->time[6] = bcd(tm.tm_sec);
}

static void rtc_output_pins(gba_rtc *r, u8 pins) {
    r->pins = (u8)((r->pins & r->dir) | (pins & ~r->dir & 0xF));
}

static void rtc_process_byte(G *g) {
    gba_rtc *r = &g->s.cart.rtc;
    r->bytes_left--;
    if (!r->active) {
        u8 cmd = r->bits;
        if ((cmd & 0xF) == 6) {
            int op = (cmd >> 4) & 7;
            r->command = cmd;
            r->bytes_left = RTC_BYTES[op];
            r->active = r->bytes_left > 0;
            if (op == 0) r->control = 0;
            else if (op == 2 || op == 6) rtc_update_clock(g);
        }
    } else if (((r->command >> 4) & 7) == 4) {
        r->control = r->bits;
    }
    r->bits = 0;
    r->bits_read = 0;
    if (r->bytes_left <= 0) { r->active = 0; r->command = 0; }
}

static int rtc_output(gba_rtc *r) {
    if (!r->active) return 0;
    u8 b = 0;
    switch ((r->command >> 4) & 7) {
    case 4: b = r->control; break;
    case 2: case 6: b = r->time[7 - r->bytes_left]; break;
    default: break;
    }
    return (b >> r->bits_read) & 1;
}

/* pins: bit 0 SCK, bit 1 SIO, bit 2 CS */
static void rtc_read_pins(G *g) {
    gba_rtc *r = &g->s.cart.rtc;
    u8 p = r->pins;
    switch (r->step) {
    case 0:
        if ((p & 5) == 1) r->step = 1;
        break;
    case 1:
        if ((p & 5) == 5) r->step = 2;
        else if ((p & 5) != 1) r->step = 0;
        break;
    default:
        if (!(p & 1)) {
            r->bits = (u8)((r->bits & ~(1 << r->bits_read)) | (((p & 2) >> 1) << r->bits_read));
        } else if (p & 4) {
            if (!(r->command & 0x80)) {
                if (++r->bits_read == 8) rtc_process_byte(g);
            } else {
                rtc_output_pins(r, (u8)(5 | (rtc_output(r) << 1)));
                if (++r->bits_read == 8) {
                    if (--r->bytes_left <= 0) { r->active = 0; r->command = 0; }
                    r->bits_read = 0;
                }
            }
        } else {
            r->bits_read = 0;
            r->bytes_left = 0;
            r->active = 0;
            r->command = 0;
            r->step = p & 1;
            rtc_output_pins(r, 1);
        }
        break;
    }
}

int cart_gpio_read(G *g, u32 addr, u16 *out) {
    gba_rtc *r = &g->s.cart.rtc;
    if (!g->s.cart.has_rtc || !(r->ctrl & 1)) return 0;
    switch (addr & 0xFFFFFF) {
    case 0xC4: *out = r->pins & 0xF; return 1;
    case 0xC6: *out = r->dir & 0xF; return 1;
    case 0xC8: *out = r->ctrl & 1; return 1;
    default: return 0;
    }
}

void cart_gpio_write(G *g, u32 addr, u16 v) {
    gba_rtc *r = &g->s.cart.rtc;
    switch (addr & 0xFFFFFF) {
    case 0xC4:
        r->pins = (u8)((r->pins & ~r->dir) | (v & r->dir & 0xF));
        rtc_read_pins(g);
        break;
    case 0xC6: r->dir = (u8)(v & 0xF); break;
    case 0xC8: r->ctrl = (u8)(v & 1); break;
    default: break;
    }
}
