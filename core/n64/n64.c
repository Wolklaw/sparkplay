/* The machine: power on, the frame loop that shares time between the CPU, the RSP and the
 * bus's events, and which save chip a cartridge has. */
#include <stdarg.h>
#include <stdio.h>

#include "n64/n64.h"

#define NEVER UINT64_MAX
/* The most CPU cycles run before the RSP gets its share; small enough that a game waiting
 * on the RSP doesn't wait long, big enough to keep the loop cheap */
#define SLICE 1500

void n64_schedule(n64 *n, int ev, u64 cycles_from_now) {
    (*n64_due(n, ev)) = n->cycles + cycles_from_now;
}

void n64_log(n64 *n, const char *fmt, ...) {
    if (!n->log) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    n->log(n->log_user, line);
}

void n64_stop(n64 *n, const char *fmt, ...) {
    if (n->halt[0]) return;                             /* keep the first reason */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(n->halt, sizeof n->halt, fmt, ap);
    va_end(ap);
    if (!n->halt[0]) snprintf(n->halt, sizeof n->halt, "The game stopped.");
    n64_log(n, "stopped: %s", n->halt);
}

/* ── save chips ── */

/* Cartridges by the two letters of their game code (header bytes 0x3C-0x3D). Games not
 * listed get a 4 Kbit EEPROM, the most common chip. */
static const struct { char code[3]; u8 type; } saves[] = {
    /* SRAM, 256 Kbit */
    { "ZL", SAVE_SRAM },        /* The Legend of Zelda: Ocarina of Time (and Master Quest) */
    { "AL", SAVE_SRAM },        /* Super Smash Bros. */
    { "FZ", SAVE_SRAM },        /* F-Zero X */
    { "YW", SAVE_SRAM },        /* Harvest Moon 64 */
    { "OB", SAVE_SRAM },        /* Ogre Battle 64 */
    { "TE", SAVE_SRAM },        /* 1080 Snowboarding */
    { "MF", SAVE_SRAM },        /* Mario Golf */
    { "KA", SAVE_SRAM },        /* Fighters Destiny */
    /* FlashRAM, 1 Mbit */
    { "ZS", SAVE_FLASH },       /* The Legend of Zelda: Majora's Mask */
    { "MQ", SAVE_FLASH },       /* Paper Mario */
    { "PF", SAVE_FLASH },       /* Pokemon Snap */
    { "CP", SAVE_FLASH },       /* Pokemon Stadium */
    { "CZ", SAVE_FLASH },       /* Pokemon Stadium 2 */
    { "AF", SAVE_FLASH },       /* Animal Forest */
    { "W4", SAVE_FLASH },       /* WWF No Mercy */
    /* EEPROM, 16 Kbit */
    { "YS", SAVE_EEPROM_16K },  /* Yoshi's Story */
    { "B7", SAVE_EEPROM_16K },  /* Banjo-Tooie */
    { "PD", SAVE_EEPROM_16K },  /* Perfect Dark */
    { "DO", SAVE_EEPROM_16K },  /* Donkey Kong 64 */
    { "JF", SAVE_EEPROM_16K },  /* Jet Force Gemini */
    { "FU", SAVE_EEPROM_16K },  /* Conker's Bad Fur Day */
    { "MV", SAVE_EEPROM_16K },  /* Mario Party 3 */
    { "EP", SAVE_EEPROM_16K },  /* Star Wars Episode I: Racer */
};

int n64_save_type_for(const u8 *rom, u32 size) {
    if (size < 0x40) return SAVE_NONE;
    /* Homebrew built with libdragon or for the EverDrive says itself: "ED" then the chip */
    if (rom[0x3C] == 'E' && rom[0x3D] == 'D') {
        switch (rom[0x3F] >> 4) {
        case 1: return SAVE_EEPROM_4K;
        case 2: return SAVE_EEPROM_16K;
        case 3: case 4: return SAVE_SRAM;
        case 5: case 6: return SAVE_FLASH;
        default: return SAVE_NONE;
        }
    }
    for (size_t i = 0; i < sizeof saves / sizeof saves[0]; i++)
        if (rom[0x3C] == (u8)saves[i].code[0] && rom[0x3D] == (u8)saves[i].code[1])
            return saves[i].type;
    return SAVE_EEPROM_4K;
}

/* ── power and the frame loop ── */

/* Power on: everything the console holds starts clear except the save chip (and the
 * controller paks), which the caller has already filled from the save file */
void n64_power(n64 *n) {
    memset(n->rdram, 0, sizeof n->rdram);
    rec_dirty_all(n);
    memset(n->pif_ram, 0, sizeof n->pif_ram);
    n->cycles = 0;
    memset(n->motor, 0, sizeof n->motor);
    n->rsp_frac = 0;
    n->frame_done = 0;
    n->halt[0] = 0;
    n->audio_n = 0;
    n->cic = (u32)cic_detect(n->rom, n->rom_size, &n->seed);
    u8 region = n->rom_size > 0x3E ? n->rom[0x3E] : 'E';
    switch (region) {
    case 'D': case 'F': case 'I': case 'P': case 'S': case 'U': case 'X': case 'Y':
        n->tv = 0;
        break;
    case 'B':
        n->tv = 2;
        break;
    default:
        n->tv = 1;
    }
    bus_reset(n);
    rsp_reset(n);
    rdp_reset(n);
    pif_boot(n);
    n->out_w = 320;
    n->out_h = n->tv == 0 ? 288 : 240;
    memset(n->out, 0, sizeof n->out);
}

static u64 next_event(n64 *n) {
    u64 t = NEVER;
    for (int i = 0; i < EV_COUNT; i++)
        if ((*n64_due(n, i)) < t) t = (*n64_due(n, i));
    return t;
}

void n64_run_frame(n64 *n) {
    n->frame_done = 0;
    while (!n->frame_done && !n->halt[0]) {
        u64 start = n->cycles, until = n->cycles + SLICE, next = next_event(n);
        if (next < until) until = next;
        if (until > n->cycles) vr4300_run(n, until);
        if (n->halt[0]) break;
        /* The RSP runs at two thirds of the CPU's clock */
        if (!rsp_halted(n)) {
            u64 owed = (n->cycles - start) * 2 + n->rsp_frac;
            n->rsp_frac = (u32)(owed % 3);
            rsp_run(n, (int)(owed / 3));
        } else {
            n->rsp_frac = 0;
        }
        for (int i = 0; i < EV_COUNT; i++)
            if ((*n64_due(n, i)) <= n->cycles) {
                (*n64_due(n, i)) = NEVER;
                bus_event(n, i);
            }
    }
}
