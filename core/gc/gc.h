/* Spark Play's own Nintendo GameCube core: the machine and the contract between its parts.
 *
 *   gekko.c   the CPU (PowerPC 750 with paired singles, BATs, page tables, the locked cache)
 *   disc.c    disc images: .iso/.gcm, and .rvz/.wia (with zstd.c, our own zstd decoder)
 *   bus.c     the memory map and the processor interface: MI, PI, VI, SI, EXI, AI, DSP, DI
 *   boot.c    starting a game without the IPL ROM: what the IPL and the apploader leave
 *   gc.c      the machine: reset, the frame loop, the screen and the sound
 *
 * Memory the game sees (MEM1, ARAM, the locked cache) is kept as big-endian bytes, the way
 * the console's bus lays it out.
 *
 * Everything from the start of struct gc up to `state_end` is the console's state and
 * holds no pointers: a save state is a copy of those bytes.
 *
 * Written from public documentation: the PowerPC 750CL user's manual, YAGCD, and Dolphin's
 * written description of the WIA/RVZ format. No emulator's code is copied. */
#ifndef GC_H
#define GC_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "sparkgc.h"                                     /* (the switches' names) */

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

typedef struct gc gc;

#define MEM1_SIZE (24u << 20)
#define ARAM_SIZE (16u << 20)
#define ZL_BUSES 0x900                                  /* where the JAudio2 ucode's buses start in the DSP's memory */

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

#define RS_TAPS 32
#define RS_CUT 0.95                                      /* of 16 kHz: what the resampler lets through */
#include "gc/gekko.h"
#include "gc/disc.h"
#include "gc/gx.h"

/* PI interrupt causes (PI_INTSR / PI_INTMR bits) */
enum {
    PI_INT_GP = 1 << 0, PI_INT_RSW = 1 << 1, PI_INT_DI = 1 << 2, PI_INT_SI = 1 << 3,
    PI_INT_EXI = 1 << 4, PI_INT_AI = 1 << 5, PI_INT_DSP = 1 << 6, PI_INT_MI = 1 << 7,
    PI_INT_VI = 1 << 8, PI_INT_PE_TOKEN = 1 << 9, PI_INT_PE_FINISH = 1 << 10,
    PI_INT_CP = 1 << 11, PI_INT_DEBUG = 1 << 12, PI_INT_HSP = 1 << 13,
};

/* Scheduled events, by the CPU cycle they're due on */
#define GC_CARD_SIZE 0x200000
enum { EV_VI, EV_DI, EV_SI, EV_EXI, EV_AI, EV_DSP, EV_ARAM, EV_AIDMA, EV_COUNT };

#define VI_MAX_W 720
#define VI_MAX_H 576
#define GC_MISS_MAX 512
#define GC_HOOK_MAX 64

struct gc {
    u8 mem1[MEM1_SIZE];
    u8 aram[ARAM_SIZE];
    gekko cpu;

    struct { u32 intsr, intmr, fifo_base, fifo_end, fifo_wptr, reset; } pi;
    struct { u16 reg[0x80 / 2]; } cp;                   /* command processor (stub) */
    struct { u16 reg[0x100 / 2]; } pe;                  /* pixel engine: interrupts, token */
    struct { u16 reg[0x80 / 2]; } mi;
    struct { u16 reg[0x100 / 2]; u32 line; u32 field; u32 pal; } vi;
    struct { u32 reg[0x40 / 4]; u32 busy; } di;
    struct { u32 reg[0x40 / 4]; u8 buf[128]; } si;
    struct {
        u32 reg[3][5];
        u32 cmd[3], pos[3]; u8 have_cmd[3];             /* the device on the wire: its command */
        u8 sram[64]; u32 rtc_base;                      /* seconds since 2000 at cycle 0 */
    } exi;
    struct { u32 control, volume, samples, it, cyc_base; u32 dma_addr, dma_ctl, dma_cur;
             u32 dma_on; } ai;
    struct {
        u16 reg[0x200 / 2];
        u32 out[8]; int out_n; u8 out_intr[8];          /* (and which of them raise the interrupt once they are the next in line) */
                                /* mail for the CPU, oldest first */
        u32 in_hi;
        u64 boot_due;                                   /* when the ucode "starts" and says so */
        struct { u64 due; u32 mail; u32 intr; } rq[8]; int rq_n;  /* replies on their way */
        u32 tiny_boot;                                  /* the OS's 32-byte start-up program was handed over */
        u32 reset_pending;                              /* in reset or halted: the boot ROM hasn't run yet */
        u32 hello_armed, polls, jmode, jleft, jkey, jfirst;
        u32 card_unl;                                   /* the card has been unlocked (until power-off or a new card) */
        u32 card_pend, card_mails, card_jm, card_t;                      /* the unlock program is queued behind a running ucode / being switched in */
        u32 card_scr_on, card_scr;                      /* an unlock read is under way: the card's first scramble word */                         /* a ucode that waits to be greeted: see dsp_rd16 */
        u32 ax_next, ax_len;                            /* AX: a frame request (BABE) came, its command list's address mail is due; the list's length in words */
        u32 ax_unk;                                     /* AX commands already reported as unknown (bit per opcode) */
    } dsp;
    struct gc_zl {                                      /* the JAudio2 ucode, high level (dsp_zelda.c) */
        u32 ch_buf, res, adpcm, fxbuf, buf_l, buf_r, level, subframes, k;
        u32 mask[4]; u32 fx_pos[4];
        s16 rear[2][4]; u32 wob_to, wob_at, wob_frac, wob_fast; s16 unused[2][8];      /* (Wind Waker's) */
        u32 sync, wait5, have_cnt, n, exp, rel, w[5];
    } zl;
    struct { u8 data[32]; int n; u8 hist[8]; } wgp;     /* the write-gather pipe */
    struct gx_state gx;                                  /* the graphics chip */

    /* the scheduler: cycles is the CPU clock since power on */
    u64 cycles;
    u64 due[EV_COUNT];
    int frame_done;
    u32 buttons[4]; s8 stick_x[4], stick_y[4], cstick_x[4], cstick_y[4]; u8 trig_l[4], trig_r[4];
    int pads;
    u32 efb_c[GX_EFB_W * GX_EFB_H], efb_z[GX_EFB_W * GX_EFB_H];  /* the embedded framebuffer: 0xAARRGGBB, 24-bit depth */
    u16 tlut_mem[0x40000];                                /* texture palettes (TMEM, simplified) */

    /* added since the first version 5 states (sgc_state_load): an older one ends here, and these are zero */
    s16 zl_bus[0x1000 - ZL_BUSES];                        /* the JAudio2 ucode's buses, */
    u16 zl_fx[4][16];                                     /* and its FX lines' records, as of the frame's start */

    char state_end[1];

    /* ── not saved in states ── */
    gc_disc *disc;
    char game_id[7], title[65];
    u32 out[VI_MAX_W * VI_MAX_H];                        /* the screen, 0x00RRGGBB */
    int out_w, out_h;
    s16 audio[2 * 16384]; u32 audio_n;                   /* stereo samples at GC_AUDIO_RATE */
    u32 dma_heard;                      /* blocks of the sound DMA's buffer already in audio */
    s16 rs_old[2][RS_TAPS], rs_in[RS_TAPS + 16384];   /* the 32-to-48 kHz resampler's (bus.c) */
    char halt[256];                                      /* why the game stopped, or "" */
    void (*log)(void *user, const char *line);
    void *log_user;
    struct { u32 addr, n; u8 write; } miss[GC_MISS_MAX]; /* MMIO nobody implements, by address */
    int miss_n;
    u32 miss_other;                                      /* misses past the table */
    u32 wgp_bytes;                                       /* bytes the game wrote to the GX FIFO */
    int boot_method;                                     /* 1 apploader, 2 DOL loaded directly */

    /* memory card A (bus.c): 16 Mbit flash, kept by the frontend as a file */
    struct {
        u8 data[GC_CARD_SIZE];
        u8 present, dirty, irq_pend, sel;               /* sel: the card is on the wire */
        u8 cmd[8]; u32 ncmd;                            /* the command bytes so far */
        u32 pos;                                        /* bytes moved since the command, either way */
        u32 addr;
    } card;
    u64 audio_real;                                      /* samples the DSP made, before any silence */

    /* the rasterizer's caches (gx_raster.c) */
    u32 epoch;                                           /* bumped when a texture is decoded */
    u32 pgstamp[MEM1_SIZE >> 12];                        /* per 4 KB page: the epoch of the last write to it */
    u32 gx_gen, rc_gen, tex_clock, tex_vgen, tex_seen, rc_gen_tex;             /* register-write generation; draw setup built at rc_gen */
    int rc_ok;
    struct gx_texent texc[GX_TEXC];
    u16 texhint[4096];                                   /* where in texc a texture was last found, by a hash of its key */
    void *gl;                                            /* gx_gl.c, when the graphics card draws */
    u32 xf_dirty;                                        /* gx_xf.c has to look at its registers again */
    u32 gx_dirty;                                        /* GX_D_*: what changed since gx_gl.c last looked */
    u32 vi_addr;                                         /* the XFB address being shown, 0 for a blank screen */
    _Alignas(16) u8 rcbuf[4096];                         /* the cached draw setup (struct rctx) */
    void *rpool; int rpool_tried;                        /* the rasterizer's helper threads (not state) */
    size_t tex_bytes;                                    /* decoded texture memory held by texc (not state) */
    u32 dl_addr, dl_draw;                                /* the display list being run, and how many draws it has had */
    u8 wide_want, wide;                                  /* 16:9: asked for; the game's camera is wide (tp_enh.c) */
    u16 half_w;                                          /* ...half the width of its picture */
    u32 wide_photo;                                      /* ...where it keeps the address of a photo being taken, or 0 */
    int tp[TP_OPTS];                                     /* Twilight Princess's switches (tp_extra.h) */
    u8 cam_on;                                           /* ...the right stick turns its camera now */
    signed char look;                                    /* ...C up (1) or down (-1) held for the player */
    u32 cam_n, cam_idle, cam_ride;
    u8 form, form_held;                                  /* ...Down pressed a moment ago, to change to a wolf or back; held */
    u8 link_hooked, boots, boots_held, boots_on, boots_x[2];  /* ...the iron boots' button */
    u8 as_skip; u32 as_key, as_due, as_rest, autosaves;  /* ...autosave; how many it has made */
    struct gc_hook { u32 pc; int (*fn)(void *user); void *user; } hook[GC_HOOK_MAX];
    int nhook;                                           /* calls out to the host when the CPU gets to an address (gekko_hook) */
    u8 hook_pg[MEM1_SIZE >> 12];
    u8 jit_code[MEM1_SIZE >> 12];                        /* per 4 KB page: the CPU recompiler holds blocks built from it (gekko_jit.h) */
};

#define GC_AUDIO_RATE 48000

/* ── the bus (bus.c): physical addresses, sizes 1, 2 or 4 bytes ── */
u32 gc_read(gc *g, u32 paddr, int size);
void gc_write(gc *g, u32 paddr, u32 val, int size);
/* For the CPU's fast path: a pointer into MEM1 for paddr, or NULL if it isn't MEM1 */
static inline u8 *gc_ram(gc *g, u32 paddr) {
    return paddr < MEM1_SIZE ? g->mem1 + paddr : NULL;
}

void gekko_jit_dirty_page(gc *g, u32 page);              /* gekko.c: drop the recompiled blocks of a page */

/* Tell the texture cache that bytes of MEM1 changed (CPU stores, DMA, EFB copies) */
static inline void gc_dirty(gc *g, u32 paddr, u32 n) {
    if (paddr >= MEM1_SIZE || !n) return;
    g->tex_vgen++;
    u32 a = paddr >> 12, b = (paddr + n - 1) >> 12;
    if (b >= (MEM1_SIZE >> 12)) b = (MEM1_SIZE >> 12) - 1;
    for (; a <= b; a++) { g->pgstamp[a] = g->epoch; if (g->jit_code[a]) gekko_jit_dirty_page(g, a); }
}

int tp_enh_view(gc *g, float v[12]);                     /* its camera's matrix, or 0 */
void tp_enh_frame(gc *g);                                /* tp_enh.c: changes to Twilight Princess and The Wind Waker, before each field */

/* PI interrupts (bus.c); these update the CPU's external interrupt line */
void bus_card_inserted(gc *g);
extern const u8 gc_card_flash_id[12];                    /* the card's flash ID: what the unlock hands the console */
void gc_irq_raise(gc *g, u32 pi_bit);
void gc_irq_clear(gc *g, u32 pi_bit);

/* Logging and stopping (gc.c) */
void gc_log(gc *g, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void gc_stop(gc *g, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* bus.c */
void bus_reset(gc *g);
void bus_event(gc *g, int ev);

/* ax.c: the AX audio microcode, run as code on the CPU instead of on the DSP. Runs the command
 * list at addr (len words) in MEM1: mixes every voice into the buffers the list names. */
void ax_frame(gc *g, u32 addr, u32 len);
void zl_reset(gc *g);
void zl_resume(gc *g);
int zl_mail(gc *g, u32 m);
void bus_dsp_reply(gc *g, u32 mail, u64 delay, u32 intr);
void bus_audio(gc *g);                 /* queue the sound played so far */
void bus_audio_loaded(gc *g);          /* after a state load: what its sound DMA had played */

/* boot.c: loads the game's main program and leaves the machine as the IPL would.
 * Returns 0, or -1 with g->halt set. */
int gc_boot(gc *g);

/* An access to a register nobody implements (counted by address; the first is logged) */
void gc_miss(gc *g, u32 paddr, int write);

/* gc.c */
/* Runs the machine for about `cycles` CPU cycles, events and all (boot.c uses it to run the
 * apploader); a frame ending is noted in frame_done but doesn't stop it. */
void gc_advance(gc *g, u64 cycles);
/* Turns the XFB the VI is showing into g->out */
void gc_present(gc *g);
void gc_schedule(gc *g, int ev, u64 cycles_from_now);
void gc_power(gc *g);                                    /* power on (disc set) */
void gc_run_frame(gc *g);                                /* until the VI ends a field */

#endif
