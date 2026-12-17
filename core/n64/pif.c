/* The PIF: the chip between the CPU and the controllers. Spark Play has no copy of its boot
 * ROM, so pif_boot does that ROM's work itself (the cartridge's own IPL3 boot code then runs
 * as on the console). pif_run answers the joybus commands games send through PIF RAM
 * (controllers on channels 0-3, the cartridge's EEPROM on channel 4) and the CIC-NUS-6105
 * challenge that Ocarina of Time and Majora's Mask ask at boot. */
#include "n64/n64.h"

/* ── which CIC the cartridge has, from a CRC32 of its IPL3 boot code ── */

static u32 crc32(const u8 *p, u32 len) {
    u32 c = 0xFFFFFFFF;
    for (u32 i = 0; i < len; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320 & -(c & 1));
    }
    return ~c;
}

static const struct { u32 crc; u16 cic; u8 seed; } cics[] = {
    { 0x6170A4A1, 6101, 0x3F },
    { 0x009E9EA3, 7102, 0x3F },
    { 0x90BB6CB5, 6102, 0x3F },
    { 0x0B050EE0, 6103, 0x78 },
    { 0x98BC2C86, 6105, 0x91 },
    { 0xACC8580A, 6106, 0x85 },
};

/* The CIC's number (6102 when the boot code isn't one of Nintendo's), and its seed */
int cic_detect(const u8 *rom, u32 size, u32 *seed) {
    *seed = 0x3F;
    if (size < 0x1000) return 6102;
    u32 c = crc32(rom + 0x40, 0x1000 - 0x40);
    for (size_t i = 0; i < sizeof cics / sizeof cics[0]; i++)
        if (cics[i].crc == c) {
            *seed = cics[i].seed;
            return cics[i].cic;
        }
    return 6102;
}

/* ── boot ── */

/* What the PIF ROM's IPL1 and IPL2 leave behind before jumping to the cartridge's IPL3 in
 * DMEM: its first 4 KB copied there, the registers IPL3 reads, and RDRAM already set up */
void pif_boot(n64 *n) {
    vr4300 *c = &n->cpu;
    vr4300_reset(n);
    memcpy(n->sp.dmem, n->rom, n->rom_size < 0x1000 ? n->rom_size : 0x1000);
    c->gpr[19] = 0;                                   /* s3: booting from the cartridge */
    c->gpr[20] = n->tv;                               /* s4 */
    c->gpr[21] = 0;                                   /* s5: a cold reset */
    c->gpr[22] = n->seed;                             /* s6: the CIC's seed */
    c->gpr[23] = 0;                                   /* s7 */
    c->gpr[11] = 0xFFFFFFFFA4000040ull;               /* t3: where IPL3 starts */
    c->gpr[29] = 0xFFFFFFFFA4001FF0ull;               /* sp */
    c->gpr[31] = 0xFFFFFFFFA4001550ull;               /* ra */
    c->cop0[C0_STATUS] = 0x34000000;
    c->cop0[C0_CONFIG] = 0x7006E463;
    c->cop0[C0_RANDOM] = 31;
    c->cop0[C0_PRID] = 0x0B22;
    c->cop0[C0_EPC] = c->cop0[C0_ERROREPC] = 0xFFFFFFFFFFFFFFFFull;
    c->cop0[C0_BADVADDR] = 0xFFFFFFFFFFFFFFFFull;
    c->pc = 0xFFFFFFFFA4000040ull;
    /* RI_SELECT set tells IPL3 RDRAM is already initialised; it skips that and reads the
     * memory size from where IPL2 would have put it */
    n->ri.reg[0] = 0x0E;                              /* RI_MODE */
    n->ri.reg[1] = 0x40;                              /* RI_CONFIG */
    n->ri.reg[3] = 0x14;                              /* RI_SELECT */
    n->ri.reg[4] = 0x00063634;                        /* RI_REFRESH */
    wbe32(n->rdram + 0x318, RDRAM_SIZE);
    wbe32(n->rdram + 0x3F0, RDRAM_SIZE);
    if (n->cic == 6105) {
        /* The 6105's IPL3 ends by running this wait loop IPL2 leaves in IMEM */
        static const u32 loop[8] = { 0x3C0DBFC0, 0x8DA807FC, 0x25AD07C0, 0x31080080,
                                     0x5500FFFC, 0x3C0DBFC0, 0x8DA80024, 0x3C0BB000 };
        for (int i = 0; i < 8; i++) wbe32(n->sp.imem + 4 * i, loop[i]);
    }
    n->boot_countdown = n->cic == 6105;
    memset(n->pif_ram, 0, sizeof n->pif_ram);
}

/* ── the CIC-NUS-6105 challenge ── */

static void cic_6105(const u8 *chl, u8 *rsp, int len) {
    static const u8 lut0[16] = { 0x4, 0x7, 0xA, 0x7, 0xE, 0x5, 0xE, 0x1,
                                 0xC, 0xF, 0x8, 0xF, 0x6, 0x3, 0x6, 0x9 };
    static const u8 lut1[16] = { 0x4, 0x1, 0xA, 0x7, 0xE, 0x5, 0xE, 0x1,
                                 0xC, 0x9, 0x8, 0x5, 0x6, 0x3, 0xC, 0x9 };
    u8 key = 0xB;
    const u8 *lut = lut0;
    for (int i = 0; i < len; i++) {
        rsp[i] = (u8)((key + 5 * chl[i]) & 0xF);
        key = lut[rsp[i]];
        int sgn = (rsp[i] >> 3) & 1;
        int mag = (sgn ? ~rsp[i] : rsp[i]) & 7;
        int mod = (mag % 3 == 1) ? sgn : 1 - sgn;
        if (lut == lut1 && (rsp[i] == 0x1 || rsp[i] == 0x9)) mod = 1;
        if (lut == lut1 && (rsp[i] == 0xB || rsp[i] == 0xE)) mod = 0;
        lut = mod ? lut1 : lut0;
    }
}

static void challenge(n64 *n) {
    u8 chl[30], rsp[30];
    for (int i = 0; i < 15; i++) {
        chl[2 * i] = n->pif_ram[0x30 + i] >> 4;
        chl[2 * i + 1] = n->pif_ram[0x30 + i] & 0xF;
    }
    cic_6105(chl, rsp, 30);
    for (int i = 0; i < 15; i++) n->pif_ram[0x30 + i] = (u8)(rsp[2 * i] << 4 | rsp[2 * i + 1]);
}

/* ── joybus ── */

static int eeprom_size(n64 *n) {
    return n->save_type == SAVE_EEPROM_16K ? 2048 : n->save_type == SAVE_EEPROM_4K ? 512 : 0;
}

/* ── the Rumble Pak ── */

/* The CRC a pak sends after a block of 32 bytes: polynomial 0x85, fed one zero byte past the
 * data */
static u8 pak_crc(const u8 *d) {
    u8 crc = 0;
    for (int i = 0; i <= 32; i++)
        for (int m = 0x80; m; m >>= 1) {
            u8 tap = (crc & 0x80) ? 0x85 : 0;
            crc = (u8)(crc << 1 | (i < 32 && (d[i] & m) ? 1 : 0));
            crc ^= tap;
        }
    return crc;
}

static void motor_set(n64 *n, int ch, int on) {
    if (n->motor[ch].on == on) return;
    if (n->motor[ch].on) n->motor[ch].on_cycles += n->cycles - n->motor[ch].since;
    n->motor[ch].on = (u8)on;
    n->motor[ch].since = n->cycles;
}

/* How much of the time since the last call the motor ran, 0 to 1000 */
int pif_motor(n64 *n, int ch) {
    if (ch < 0 || ch > 3) return 0;
    if (n->motor[ch].on) {
        n->motor[ch].on_cycles += n->cycles - n->motor[ch].since;
        n->motor[ch].since = n->cycles;
    }
    u64 span = n->cycles - n->motor[ch].mark, on = n->motor[ch].on_cycles;
    n->motor[ch].mark = n->cycles;
    n->motor[ch].on_cycles = 0;
    if (!span) return n->motor[ch].on ? 1000 : 0;
    return on >= span ? 1000 : (int)(on * 1000 / span);
}

/* A pak read (0x02) or write (0x03). The Rumble Pak answers 0x80 across 0x8000-0x8FFF, which is
 * how a game tells it from other paks, and runs its motor while 0xC000-0xCFFF holds 1 */
static void pak_rw(n64 *n, int ch, const u8 *tx, int ntx, u8 *rx, int nrx) {
    u16 addr = (u16)((ntx >= 3 ? tx[1] << 8 | tx[2] : 0) & 0xFFE0);
    if (tx[0] == 0x02) {
        if (nrx < 33) { if (nrx) memset(rx, 0, (size_t)nrx); return; }
        memset(rx, addr >= 0x8000 && addr < 0x9000 ? 0x80 : 0x00, 32);
        rx[32] = pak_crc(rx);
        return;
    }
    if (ntx < 35 || nrx < 1) return;
    if (addr >= 0xC000) motor_set(n, ch, tx[3 + 31] & 1);
    rx[0] = pak_crc(tx + 3);
}

/* One command on one channel; returns 0, or -1 when nothing answers there */
static int command(n64 *n, int ch, const u8 *tx, int ntx, u8 *rx, int nrx) {
    if (ntx < 1) return -1;
    u8 cmd = tx[0];
    if (ch < 4) {
        if (!(n->pads & (1 << ch))) return -1;
        switch (cmd) {
        case 0x00: case 0xFF:                            /* what's there: a controller */
            if (nrx >= 3) { rx[0] = 0x05; rx[1] = 0x00; rx[2] = n->rumble_pak ? 0x01 : 0x00; }
            return 0;
        case 0x01:                                       /* buttons and stick */
            if (nrx >= 4) {
                wbe16(rx, (u16)n->buttons[ch]);
                rx[2] = (u8)n->stick_x[ch];
                rx[3] = (u8)n->stick_y[ch];
            }
            return 0;
        case 0x02: case 0x03:                            /* the pak slot */
            if (n->rumble_pak) { pak_rw(n, ch, tx, ntx, rx, nrx); return 0; }
            if (nrx >= 1) memset(rx, 0, (size_t)nrx);       /* nothing in it */
            if (nrx >= 1) rx[nrx - 1] = 0xFF;            /* a CRC that doesn't match */
            return 0;
        }
        return -1;
    }
    if (ch == 4) {
        int size = eeprom_size(n);
        if (!size) return -1;
        switch (cmd) {
        case 0x00: case 0xFF:
            if (nrx >= 3) { rx[0] = 0x00; rx[1] = size == 2048 ? 0xC0 : 0x80; rx[2] = 0x00; }
            return 0;
        case 0x04:                                       /* read an 8-byte block */
            if (ntx >= 2 && nrx >= 8) memcpy(rx, n->eeprom + (tx[1] * 8) % size, 8);
            return 0;
        case 0x05:                                       /* write an 8-byte block */
            if (ntx >= 10) {
                memcpy(n->eeprom + (tx[1] * 8) % size, tx + 2, 8);
                n->save_dirty = 1;
            }
            if (nrx >= 1) rx[0] = 0;
            return 0;
        }
        return -1;
    }
    return -1;
}

static void joybus(n64 *n) {
    u8 *ram = n->pif_ram;
    int ch = 0, i = 0;
    while (i < 0x3F && ch < 6) {
        u8 t = ram[i];
        if (t == 0xFE) break;                            /* the end of the commands */
        if (t == 0xFF || t == 0xFD) { i++; continue; }   /* padding */
        if (t == 0x00) { ch++; i++; continue; }          /* this channel sits out */
        int ntx = t & 0x3F;
        if (i + 1 >= 0x3F) break;
        int nrx = ram[i + 1] & 0x3F;
        if (i + 2 + ntx + nrx > 0x3F) break;
        u8 *tx = ram + i + 2, *rx = tx + ntx;
        if (command(n, ch, tx, ntx, rx, nrx) < 0) ram[i + 1] |= 0x80;
        i += 2 + ntx + nrx;
        ch++;
    }
}

void pif_run(n64 *n) {
    u8 c = n->pif_ram[0x3F];
    if (c & 0x01) {
        joybus(n);
        n->pif_ram[0x3F] &= ~0x01;
    }
    if (c & 0x02) {
        challenge(n);
        n->pif_ram[0x3F] = 0;
        return;
    }
    if (c & 0x40) memset(n->pif_ram, 0, 0x3F);
    /* 0x08: the boot is over; 0x10: lock the PIF ROM; 0x20: check the CIC's checksum */
    n->pif_ram[0x3F] &= ~0x78;
}
