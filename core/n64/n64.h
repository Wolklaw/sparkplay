/* Spark Play's own Nintendo 64 core: the machine and the contract between its parts.
 *
 *   vr4300.c  the main CPU (MIPS III, COP0 with the TLB, COP1 floating point)
 *   rsp.c     the Reality Signal Processor: scalar unit, vector unit, SP registers and DMA
 *   rdp.c     the Reality Display Processor: DP command registers and the rasterizer
 *   bus.c     the memory map, MI, VI, AI, PI (cartridge, SRAM, FlashRAM), RI, SI
 *   pif.c     the PIF: boot without the IPL ROM, joybus (controllers, EEPROM), CIC challenge
 *   n64.c     the machine: reset, the frame loop, the screen and the sound
 *
 * Memory the game sees (RDRAM, DMEM, IMEM, TMEM, the cartridge) is kept as big-endian
 * bytes, the way the console's own bus lays it out, so every part reads it the same way
 * through the helpers below.
 *
 * Everything from the start of struct n64 up to `state_end` is the console's state and
 * holds no pointers: a save state is a copy of those bytes. */
#ifndef N64_H
#define N64_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

typedef struct n64 n64;

#define RDRAM_SIZE (8u << 20)          /* with the Expansion Pak, which Majora's Mask needs */
#define CPU_HZ 93750000
#define RSP_HZ 62500000

/* ── big-endian access to byte arrays ── */
static inline u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static inline u32 be32(const u8 *p) {
    u32 v; memcpy(&v, p, 4); return __builtin_bswap32(v);
}
static inline u64 be64(const u8 *p) {
    u64 v; memcpy(&v, p, 8); return __builtin_bswap64(v);
}
static inline void wbe16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static inline void wbe32(u8 *p, u32 v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static inline void wbe64(u8 *p, u64 v) { v = __builtin_bswap64(v); memcpy(p, &v, 8); }

#include "n64/vr4300.h"
#include "n64/rsp.h"
#include "n64/rdp.h"

/* MI interrupt lines (MI_INTR bits) */
enum { MI_INTR_SP = 1, MI_INTR_SI = 2, MI_INTR_AI = 4, MI_INTR_VI = 8, MI_INTR_PI = 16,
       MI_INTR_DP = 32 };

/* Controller buttons, in the order the joybus status reply packs them (high bit first) */
enum {
    N64_A = 1 << 15, N64_B = 1 << 14, N64_Z = 1 << 13, N64_START = 1 << 12,
    N64_DUP = 1 << 11, N64_DDOWN = 1 << 10, N64_DLEFT = 1 << 9, N64_DRIGHT = 1 << 8,
    N64_L = 1 << 5, N64_R = 1 << 4,
    N64_CUP = 1 << 3, N64_CDOWN = 1 << 2, N64_CLEFT = 1 << 1, N64_CRIGHT = 1 << 0,
};

/* Save chips a cartridge can have */
enum { SAVE_NONE, SAVE_EEPROM_4K, SAVE_EEPROM_16K, SAVE_SRAM, SAVE_FLASH };
#define EEPROM_MAX 2048
#define SRAM_SIZE 0x8000
#define FLASH_SIZE 0x20000
#define MEMPAK_SIZE 0x8000

/* Scheduled events, by the CPU cycle they're due on */
enum { EV_VI, EV_AI, EV_PI_DMA, EV_SI_DMA, EV_GFX, EV_COUNT };

typedef struct hle hle;

#define VI_MAX_W 640
#define VI_MAX_H 576

struct n64 {
    u8 rdram[RDRAM_SIZE];
    vr4300 cpu;
    rsp sp;
    rdp dp;

    struct { u32 mode, version, intr, mask; } mi;
    struct { u32 reg[14]; u32 line; u32 field; } vi;     /* VI_STATUS .. VI_Y_SCALE */
    struct {
        u32 dram_addr, len, control, status, dacrate, bitrate;
        u32 fifo_addr[2], fifo_len[2]; int fifo_n;      /* buffers queued, the first plays */
        double pos;                                     /* resampler phase */
        s16 last[2];                                    /* the previous buffer's last frame */
        u32 left_cycles;                                /* until the playing buffer ends */
    } ai;
    struct { u32 reg[13]; } pi;                          /* PI_DRAM_ADDR .. PI_BSD_DOM2_RLS */
    struct { u32 reg[8]; } ri;
    struct { u32 dram_addr, status; int dma_to_pif; } si;

    /* PIF */
    u8 pif_ram[64];
    u32 buttons[4]; s8 stick_x[4], stick_y[4];
    int pads;                                            /* bit per plugged-in controller */
    u8 mempak[4][MEMPAK_SIZE];

    /* the cartridge's save chip */
    int save_type;
    u8 eeprom[EEPROM_MAX];
    u8 sram[SRAM_SIZE];
    u8 flash[FLASH_SIZE];
    struct { u32 status_hi, status_lo; int mode; u32 offset; u8 page[128]; } fl;
    int save_dirty;

    /* the scheduler: cycles is the CPU clock since power on */
    u64 cycles;
    u64 due[EV_COUNT - 1];                               /* EV_GFX's is due_gfx, at the end */
    u32 cic, seed, tv;                                   /* tv: 0 PAL, 1 NTSC, 2 MPAL */
    int frame_done;
    u32 rsp_frac;                                        /* CPU cycles owed to the RSP, x2 */
    int boot_countdown;                                  /* see rsp_reg_write, SP_SEMAPHORE */

    char state_end[1];

    /* ── not saved in states ── */
    const u8 *rom;                                        /* big-endian, as the console sees it */
    u32 rom_size;
    u32 out[VI_MAX_W * VI_MAX_H];                        /* the screen, 0x00RRGGBB */
    int out_w, out_h;
    s16 audio[2 * 16384]; u32 audio_n;                   /* stereo samples at AUDIO_RATE */
    char halt[256];                                      /* why the game stopped, or "" */
    u8 isv[0x10000];                                     /* IS-Viewer debug text from homebrew */
    void (*log)(void *user, const char *line);
    void *log_user;

    /* the translation, the hooks and their bookkeeping (rec.c). Not saved: the CPU's
     * state is the same with or without it */
    struct n64_rec {
        int mode;                   /* 0 interpreter, 1 same, stopping at block boundaries, 2 translated */
        int hooks_on;
        int track;                  /* pgs is live: stores into code pages must mark them */
        u32 hrem;                   /* half-cycle left over from the last block (mode 1 and 2) */
        u8 pgs[RDRAM_SIZE >> 12];   /* per RDRAM page, see rec.c */
        void *mod, *hk;
        u64 native_insns, interp_insns, hook_calls, native_cycles, interp_cycles;
        u64 ovl_d;                  /* where the overlay block that is running was moved to */
        u64 ovl_insns, ovl_regs, ovl_fails, ovl_unregs;
    } rec;

    /* Last on purpose: translations built earlier index the fields above by offset. Not saved in
     * states (a state loaded mid-task drops the task). */
    /* A graphics task that the high-level path (hle.h) is running in place of the RSP and the
     * RDP: while busy the RSP counts as running but isn't. Unused when the path is off. */
    struct {
        u8 busy;                  /* until EV_GFX fires */
        u8 rendered;              /* the task's display list is drawn and it hasn't ended */
        u8 yield_pending;         /* EV_GFX will end it as a yield, not a finish */
        u8 skipped;               /* the task wasn't drawn (draw_skip) */
        u8 sound;                 /* what is busy is a skipped sound task, not a graphics one */
        u32 task;                 /* the task's display list address, to know a resume */
        u64 remain;               /* CPU cycles of work left (a yielded task keeps them) */
        u64 since;                /* when it last started or resumed */
    } gfx;
    u64 due_gfx;
    hle *hle;                    /* the high-level graphics (hle.h), or NULL */
    int hle_on;                  /* use it for the graphics tasks it knows */
    /* what the VI shows this field (set by vi_frame), so a host can present the GPU's own image of it */
    struct { u32 origin, stride, type; int w, h, valid; u64 fields; } scan;   /* fields: VI fields so far */
    /* A Rumble Pak in each controller (pif.c), when the host turns it on. Not saved: games
     * set the motor again every frame they want it */
    int rumble_pak;
    struct { u8 on; u64 since, on_cycles, mark; } motor[4];
    /* A cutscene is being run through (oot_enh.c): graphics tasks hle.h knows and sound tasks end
     * without being run, whichever the renderer. The picture and the sound wait. Set by the host */
    int draw_skip;
};

#define N64_AUDIO_RATE 48000

static inline u64 *n64_due(n64 *n, int ev) { return ev == EV_GFX ? &n->due_gfx : &n->due[ev]; }

/* ── the bus (bus.c): physical addresses, sizes 1, 2, 4 or 8 bytes ── */
u64 n64_read(n64 *n, u32 paddr, int size);
void n64_write(n64 *n, u32 paddr, u64 val, int size);
/* For the CPU's fast path: a pointer into RDRAM for paddr, or NULL if it isn't RDRAM */
static inline u8 *n64_ram(n64 *n, u32 paddr) {
    return paddr < RDRAM_SIZE ? n->rdram + paddr : NULL;
}

/* rec.c: marks RDRAM that the CPU or a DMA wrote, so translated code is checked again before it
 * runs. Costs one test when no translation is in use. */
void rec_dirty_range(n64 *n, u32 pa, u32 len);
void rec_dirty_all(n64 *n);
static inline void rec_dirty(n64 *n, u32 pa, u32 len) {
    if (__builtin_expect(n->rec.track, 0)) rec_dirty_range(n, pa, len);
}
void rec_run(n64 *n, u64 until);                         /* vr4300_run, when rec.mode is set */
int rec_hook_call(n64 *n, u64 pc);                       /* 1 if a hook took over (it set cpu.pc) */

/* MI interrupts (bus.c); these update the CPU's IP2 line */
void n64_irq_raise(n64 *n, u32 mi_bit);
void n64_irq_clear(n64 *n, u32 mi_bit);

/* Logging and stopping (n64.c) */
void n64_log(n64 *n, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void n64_stop(n64 *n, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* bus.c */
void bus_reset(n64 *n);
void bus_event(n64 *n, int ev);
void vi_frame(n64 *n);                                  /* copies the framebuffer to out */

/* pif.c */
void pif_boot(n64 *n);                                  /* the IPL1/IPL2 work, done for it */
void pif_run(n64 *n);                                   /* after the CPU wrote PIF RAM */
int pif_motor(n64 *n, int ch);                           /* Rumble Pak motor time since the last call, 0-1000 */
int cic_detect(const u8 *rom, u32 size, u32 *seed);

/* n64.c */
void n64_schedule(n64 *n, int ev, u64 cycles_from_now);
int n64_save_type_for(const u8 *rom, u32 size);         /* from the header's game code */
void n64_power(n64 *n);                                 /* power on (rom, save_type set) */
void n64_run_frame(n64 *n);                             /* until the VI ends a field */

#endif
