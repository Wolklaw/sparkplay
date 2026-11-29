/* Internal layout of the GB core, shared by its .c files only. */
#ifndef SPARK_GB_INT_H
#define SPARK_GB_INT_H

#include "gb.h"

#define GB_W 160
#define GB_H 144
#define GB_DOTS_PER_FRAME 70224
#define GB_CLOCK 4194304
#define GB_AUDIO_CAP 8192           /* stereo frames buffered between pulls */
#define GB_CRAM_MAX 0x20000         /* 128 KiB, the largest MBC5 RAM */
#define GB_STATE_MAGIC 0x42475053u  /* "SPGB" */
#define GB_STATE_VERSION 1

enum { MBC_NONE, MBC_1, MBC_2, MBC_3, MBC_5 };

/* Interrupt bits in IF / IE */
enum { INT_VBLANK = 1, INT_STAT = 2, INT_TIMER = 4, INT_SERIAL = 8, INT_JOYPAD = 16 };

typedef struct {
    uint8_t on, dac;
    uint16_t length;
    uint8_t length_en;
    int32_t timer;          /* frequency timer, in dots */
    uint8_t pos;            /* duty step or wave position */
    uint8_t vol, env_timer, env_done;
    uint8_t sweep_on, sweep_timer, sweep_neg_used;
    uint16_t shadow;
    uint16_t lfsr;
    uint8_t wave_buf;
} gb_chan;

/* Everything a save state holds. Plain data only: memcpy'd in and out. */
typedef struct {
    /* CPU */
    uint8_t a, f, b, c, d, e, h, l;
    uint16_t sp, pc;
    uint8_t ime, ei_pending, halted, halt_bug, locked, double_speed;
    uint32_t stall;                 /* M-cycles the CPU is held (HDMA) */

    /* memory */
    uint8_t wram[0x8000];
    uint8_t vram[0x4000];
    uint8_t oam[0xA0];
    uint8_t hram[0x80];
    uint8_t io[0x80];
    uint8_t ie;
    uint8_t cram[GB_CRAM_MAX];
    uint8_t wram_bank, vram_bank;

    /* mapper */
    uint16_t rom_bank;
    uint8_t ram_bank, ram_enable, mbc1_bank2, mbc1_mode;
    uint8_t rtc[5], rtc_latched[5], rtc_latch_prev;
    int64_t rtc_last;               /* host seconds (incl. offset) the RTC was last advanced */

    /* timer */
    uint16_t div;
    uint8_t tima_pending, tima_reloaded;

    /* serial */
    uint8_t serial_active;
    uint32_t serial_count, serial_len;

    /* OAM DMA */
    uint8_t dma_active, dma_delay, dma_index, dma_block;   /* dma_block: OAM unreadable */
    uint16_t dma_src;

    /* CGB HDMA */
    uint16_t hdma_src, hdma_dst;
    uint8_t hdma_active, hdma_left;   /* blocks left - 1 */

    /* PPU */
    uint32_t dot;                   /* dot within the current line */
    uint8_t ly, mode, window_line, wy_hit, stat_line, mode3_len, line_drawn;
    uint8_t lcd_was_off, frame_done;
    uint8_t bgpal[64], objpal[64];

    /* APU */
    gb_chan ch[4];
    uint8_t fs_step, apu_on;
    uint8_t wave[16];
    int32_t acc_l, acc_r;           /* sum of mixed output over the current sample */
    uint32_t acc_n;                 /* dots summed */
    uint32_t sample_phase;          /* resampler phase, in units of 1/SC_AUDIO_RATE dots */
    int32_t hp_l, hp_r;             /* high-pass filter memory (16.16) */

    /* misc */
    uint8_t cgb;
    uint8_t keys;                   /* SC_* low byte */
    uint64_t dots;                  /* real-time dots since power on */
    uint16_t rom_check;             /* header checksum of the ROM this state belongs to */
} gb_state;

struct gb_core {
    gb_state s;
    uint8_t *rom;
    size_t rom_len;                 /* padded to a power of two, >= 32 KiB */
    uint32_t rom_mask;              /* bank count - 1 */
    uint32_t cram_size;
    uint8_t mbc, battery, has_rtc, rumble, mbc30;
    int system;
    int64_t rtc_offset;
    int save_dirty;
    char title[17];
    gb_core *peer;
    uint64_t link_goal;
    uint32_t back[GB_W * GB_H];
    uint32_t front[GB_W * GB_H];
    int16_t audio[GB_AUDIO_CAP * 2];
    size_t audio_len;
    /* debug: called with SB whenever an internal-clock transfer starts (test runner) */
    void (*serial_hook)(void *ud, uint8_t byte);
    void *serial_ud;
};

/* gb.c */
void gb_tick(gb_core *g);
uint8_t gb_bus_read(gb_core *g, uint16_t addr);
void gb_bus_write(gb_core *g, uint16_t addr, uint8_t v);

/* cpu.c */
void gb_cpu_step(gb_core *g);
void gb_cpu_reset(gb_core *g);

/* ppu.c */
void gb_ppu_step(gb_core *g, int dots);
void gb_ppu_lcdc_write(gb_core *g, uint8_t v);
void gb_ppu_update_stat(gb_core *g);
void gb_hdma_write(gb_core *g, uint8_t v);
void gb_ppu_blank(gb_core *g);

/* apu.c */
void gb_apu_step(gb_core *g, int dots);
void gb_apu_frame_seq(gb_core *g);
uint8_t gb_apu_read(gb_core *g, uint16_t addr);
void gb_apu_write(gb_core *g, uint16_t addr, uint8_t v);
void gb_apu_reset(gb_core *g);

/* mbc.c */
void gb_mbc_init(gb_core *g);
uint8_t gb_mbc_read_rom(gb_core *g, uint16_t addr);
void gb_mbc_write_rom(gb_core *g, uint16_t addr, uint8_t v);
uint8_t gb_mbc_read_ram(gb_core *g, uint16_t addr);
void gb_mbc_write_ram(gb_core *g, uint16_t addr, uint8_t v);
void gb_rtc_update(gb_core *g);
int64_t gb_host_time(gb_core *g);

#endif
