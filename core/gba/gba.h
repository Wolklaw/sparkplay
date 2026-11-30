/* Spark Play: Game Boy Advance core. Public API = spark_core.h with gba_ names;
 * everything below the public block is internal to core/gba/. */
#ifndef SPARK_GBA_H
#define SPARK_GBA_H

#include <stddef.h>
#include <stdint.h>
#include "../spark_core.h"

typedef struct gba_core gba_core;

int gba_detect(const uint8_t *rom, size_t len);
gba_core *gba_create(const uint8_t *rom, size_t rom_len, const uint8_t *bios, size_t bios_len,
                     int force_dmg);
void gba_destroy(gba_core *c);
int gba_system(const gba_core *c);
const char *gba_title(const gba_core *c);
void gba_reset(gba_core *c);
void gba_set_keys(gba_core *c, uint32_t pressed);
void gba_run_frame(gba_core *c);
const uint32_t *gba_framebuffer(const gba_core *c, int *w, int *h);
size_t gba_audio(gba_core *c, int16_t *out, size_t max_frames);
size_t gba_save_size(const gba_core *c);
size_t gba_save_get(const gba_core *c, uint8_t *out, size_t max);
int gba_save_put(gba_core *c, const uint8_t *data, size_t len);
int gba_save_dirty(gba_core *c);
size_t gba_state_size(const gba_core *c);
size_t gba_state_save(const gba_core *c, uint8_t *out, size_t max);
int gba_state_load(gba_core *c, const uint8_t *data, size_t len);
void gba_set_rtc_offset(gba_core *c, int64_t seconds);
int gba_link(gba_core **cores, int n);
void gba_unlink(gba_core *c);
void gba_run_frame_linked(gba_core **cores, int n);

#ifdef GBA_INTERNAL
/* ───────────────────────── internal ───────────────────────── */
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

#define GBA_W 240
#define GBA_H 160
#define CYCLES_PER_LINE 1232
#define LINES 228
#define CYCLES_PER_FRAME (CYCLES_PER_LINE * LINES)
#define GBA_CLOCK 16777216

enum { EV_PPU, EV_TIMER0, EV_TIMER1, EV_TIMER2, EV_TIMER3, EV_APU, EV_SIO, EV_COUNT };

/* CPU modes (cpsr low 5 bits) and their bank index */
enum { M_USR = 0x10, M_FIQ = 0x11, M_IRQ = 0x12, M_SVC = 0x13, M_ABT = 0x17, M_UND = 0x1B,
       M_SYS = 0x1F };

enum { IRQ_VBLANK = 1, IRQ_HBLANK = 2, IRQ_VCOUNT = 4, IRQ_TIMER0 = 8, IRQ_SERIAL = 0x80,
       IRQ_DMA0 = 0x100, IRQ_KEYPAD = 0x1000, IRQ_GAMEPAK = 0x2000 };

enum { SAVE_NONE, SAVE_SRAM, SAVE_FLASH64, SAVE_FLASH128, SAVE_EEPROM };

typedef struct {
    u32 src, dst, count;      /* internal latched registers */
    u32 sad, dad;             /* programmed */
    u16 cnt_l, cnt_h;
} gba_dma;

typedef struct {
    u32 counter;              /* may briefly equal 0x10000 */
    u64 last;                 /* time of last sync (prescaler aligned) */
    u16 reload, ctrl;
} gba_timer;

typedef struct {
    int on, dac;
    int len, len_en;
    int vol, env_init, env_dir, env_period, env_timer;
    int duty, pos;
    s32 timer;
    int freq;
    /* ch1 sweep */
    int sw_period, sw_dir, sw_shift, sw_timer, sw_en, sw_shadow;
    /* ch3 */
    int w_shift, w_force75;
    /* ch4 */
    u16 lfsr; int width7, div_r, shift_s;
} gba_psg;

typedef struct {
    gba_psg ch[4];
    int seq_step;
    u32 seq_counter;
    u8 wave[2][16];
    s8 fifo[2][32];
    int fifo_r[2], fifo_w[2], fifo_n[2];
    s8 ds_sample[2];
    /* resampler / filter */
    s32 prev_l, prev_r, cur_l, cur_r;
    u32 frac;                  /* 16.16 position between prev and cur */
    float hp_xl, hp_yl, hp_xr, hp_yr;
} gba_apu;

typedef struct {
    u8 pins, dir, ctrl;        /* GPIO data/direction/read-enable */
    int step, bits_read, bytes_left, active;
    u8 bits, command, control;
    u8 time[7];
} gba_rtc;

typedef struct {
    int type;
    int flash_state, flash_id, flash_erase, flash_write, flash_bank_next, flash_bank;
    int eeprom_bits;           /* address bits: 6 or 14; 0 = unknown */
    int ee_state, ee_count, ee_cmd;
    u32 ee_addr;
    u64 ee_buf;
    int ee_read_pos;
    int has_rtc;
    gba_rtc rtc;
    int dirty;
} gba_cart;

/* Everything a save state needs. POD, no pointers. */
typedef struct {
    /* CPU */
    u32 r[16];
    u32 cpsr, spsr;
    u32 bank_fiq[5], bank_usr[5];          /* r8-r12 */
    u32 bank_sp[6], bank_lr[6], bank_spsr[6];
    u32 pc;                                /* address of the next instruction */
    u32 exec;                              /* address of the instruction executing */
    int branched;
    int halted;                            /* 0 run, 1 halt, 2 stop */
    int irq_line;
    u32 bios_last;
    u32 last_op;                           /* open-bus value: last fetched opcode */
    u32 pf[2];                             /* prefetched opcodes: [0] decode, [1] fetch */
    u64 now;
    u64 ev[EV_COUNT];
    u64 next_event;

    /* memory */
    u8 ewram[0x40000];
    u8 iwram[0x8000];
    u8 pram[0x400];
    u8 vram[0x18000];
    u8 oam[0x400];
    u16 io[0x200];
    u32 dma_latch;

    /* wait states, from WAITCNT */
    u8 ws_n16[16], ws_s16[16], ws_n32[16], ws_s32[16];

    /* PPU */
    int line, in_hblank;
    s32 bgx[2], bgy[2];                    /* internal affine reference points (BG2, BG3) */
    int frame_done;
    u32 fb[GBA_W * GBA_H];

    gba_timer tm[4];
    gba_dma dma[4];
    gba_apu apu;
    gba_cart cart;

    /* SIO */
    int sio_active;
    u16 sio_latch[4];
    u32 sio_normal_in;

    u16 keys;                              /* KEYINPUT value (active low) */
    s64 rtc_offset;
    u8 save[0x20000];                      /* keep last: reset clears everything before it */
} gba_state;

struct gba_core;
typedef void (*arm_fn)(struct gba_core *, u32);
typedef void (*thumb_fn)(struct gba_core *, u16);

struct gba_core {
    gba_state s;
    u8 *rom;
    u32 rom_size;
    u8 bios[0x4000];
    int real_bios;
    char title[16];
    char code[5];
    /* decode tables */
    arm_fn arm_table[4096];
    thumb_fn thumb_table[1024];
    u16 cond_table[16];
    s16 sine[256];                          /* Q14 sin table for BIOS affine SWIs */
    u32 out_fb[GBA_W * GBA_H];             /* finished frame, copied at VBlank */
    /* audio out ring (not part of state) */
    int16_t audio[8192 * 2];
    u32 audio_r, audio_w;
    /* link */
    struct gba_core *peers[4];
    int link_n, link_index;
};

typedef struct gba_core G;

/* gba.c */
void gba_schedule(G *g, int ev, u64 when);
void gba_irq(G *g, u16 bits);
void gba_update_irq(G *g);
void gba_run_until(G *g, u64 target);
void gba_events(G *g);
void gba_check_keypad(G *g);

/* cpu.c */
void cpu_init_tables(G *g);
void cpu_reset(G *g, int skip_bios);
void cpu_set_mode(G *g, u32 mode);
void cpu_run(G *g, u64 target);
void cpu_branch(G *g, u32 addr);

/* bus.c */
u32 bus_read32(G *g, u32 addr);
u16 bus_read16(G *g, u32 addr);
u8 bus_read8(G *g, u32 addr);
void bus_write32(G *g, u32 addr, u32 v);
void bus_write16(G *g, u32 addr, u16 v);
void bus_write8(G *g, u32 addr, u8 v);
u32 bus_fetch32(G *g, u32 addr, int seq);
u16 bus_fetch16(G *g, u32 addr, int seq);
u32 bus_peek32(G *g, u32 addr);   /* no side effects, no cycles */
void bus_update_waitstates(G *g);
u16 io_read16(G *g, u32 off);
void io_write16(G *g, u32 off, u16 v);
void io_write8(G *g, u32 off, u8 v);
/* cycle cost of a data access */
static inline int bus_cost(G *g, u32 addr, int wide, int seq) {
    u32 r = (addr >> 24) & 15;
    if (addr >> 28) return 1;
    return wide ? (seq ? g->s.ws_s32[r] : g->s.ws_n32[r]) : (seq ? g->s.ws_s16[r] : g->s.ws_n16[r]);
}

/* ppu.c */
void ppu_reset(G *g);
void ppu_event(G *g, u64 t);
void ppu_write(G *g, u32 off, u16 v);

/* dma.c (DMA + timers) */
void dma_write_ctrl(G *g, int ch, u16 v);
void dma_trigger(G *g, int timing);   /* 1 vblank, 2 hblank, 3 special (video capture) */
void dma_sound_request(G *g, int fifo);
void timer_write_ctrl(G *g, int i, u16 v);
u16 timer_read(G *g, int i);
void timer_event(G *g, int i, u64 t);

/* apu.c */
void apu_reset(G *g);
void apu_event(G *g, u64 t);
void apu_write(G *g, u32 off, u16 v);
u16 apu_read(G *g, u32 off);
void apu_fifo_write(G *g, int fifo, u32 v, int bytes);
void apu_timer_overflow(G *g, int timer);

/* cart.c */
void cart_init(G *g);
u8 cart_save_read(G *g, u32 addr);
void cart_save_write(G *g, u32 addr, u8 v);
int cart_eeprom_addr(G *g, u32 addr);
u16 cart_eeprom_read(G *g);
void cart_eeprom_write(G *g, u16 v);
void cart_eeprom_dma_hint(G *g, u32 count);
int cart_gpio_read(G *g, u32 addr, u16 *out);
void cart_gpio_write(G *g, u32 addr, u16 v);
size_t cart_save_bytes(const G *g);

/* bios_hle.c */
void hle_install(G *g);
void hle_swi(G *g, u32 num);

/* sio.c */
void sio_write(G *g, u32 off, u16 v);
u16 sio_read(G *g, u32 off);
void sio_event(G *g, u64 t);

/* little-endian helpers */
static inline u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static inline u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static inline void wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static inline void wr32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static inline u32 ror32(u32 v, unsigned n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }

#define IO(off) (g->s.io[(off) >> 1])
#endif /* GBA_INTERNAL */

#endif
