/* The Reality Display Processor (rdp.c): the DP command registers and the rasterizer that
 * draws into RDRAM. See n64.h for the rest of the machine. */
#ifndef N64_RDP_H
#define N64_RDP_H

typedef struct n64 n64;

/* A texture tile descriptor (SET_TILE / SET_TILE_SIZE) */
typedef struct rdp_tile {
    u8 fmt, siz, pal;
    u8 ct, mt, cs, ms;
    u8 mask_t, mask_s, shift_t, shift_s;
    u16 line, tmem;               /* in 64-bit words */
    u16 sl, tl, sh, th;           /* 10.2 */
} rdp_tile;

/* SET_OTHER_MODES, split into fields (derived, kept so the pixel code doesn't re-decode) */
typedef struct rdp_modes {
    u8 cycle;                     /* 0 one-cycle, 1 two-cycle, 2 copy, 3 fill */
    u8 persp, detail, sharpen, lod_en, tlut_en, tlut_ia, bilerp, key_en;
    u8 rgb_dither, alpha_dither;
    u8 bm[2][4];                  /* blender: m1a, m1b, m2a, m2b per cycle */
    u8 force_blend, alpha_cvg_sel, cvg_x_alpha, z_mode, cvg_dest, color_on_cvg;
    u8 image_read, z_upd, z_cmp, aa_en, z_src, dither_alpha, alpha_cmp;
    /* derived from the combiner + modes */
    u8 stage;                     /* combiner/blender slot used in one-cycle mode */
    u8 need_t0, need_t1, need_lod;
} rdp_modes;

/* Plain data only (no pointers): a save state is a copy of it. */
typedef struct rdp {
    u8 tmem[4096];

    /* DPC registers */
    u32 dpc_start, dpc_end, dpc_current;
    u32 start_pending;            /* what a write to DPC_START latched */
    u8 xbus, freeze, flush, start_valid, end_valid, pending_run;
    u32 clock, bufbusy, pipebusy, tmem_cnt;
    u32 dps[4];

    /* the partial command (64-bit words, as 32-bit halves) */
    u32 cb[48];
    int cb_n;

    /* images */
    u8 ci_fmt, ci_siz; u16 ci_w; u32 ci_addr;
    u32 z_addr;
    u8 ti_fmt, ti_siz; u16 ti_w; u32 ti_addr;

    /* scissor (10.2) */
    int sc_xh, sc_yh, sc_xl, sc_yl; u8 sc_f, sc_o;

    u32 fill;
    u8 fog[4], blend[4], prim[4], env[4];
    u8 prim_lod_frac, prim_min_lod;
    u16 prim_z, prim_dz;
    s16 convert[6];
    u8 key_center[3], key_scale[3]; u16 key_width[3];

    rdp_tile tiles[8];

    u32 om0, om1;                 /* SET_OTHER_MODES words */
    u32 cc0, cc1;                 /* SET_COMBINE_MODE words */
    rdp_modes m;
    u8 cc_ix[2][2][4][3];         /* [cycle][rgb/alpha][a,b,c,d][channel] -> index into cc_v */
    s32 cc_v[40];                 /* the combiner's inputs */
    u32 noise;
} rdp;

void rdp_reset(n64 *n);
/* The DP registers: paddr is 0x04100000..0x0410001C (DPC_START, END, CURRENT, STATUS,
 * CLOCK, BUFBUSY, PIPEBUSY, TMEM) or 0x04200000..0x0420000C (DPS). The RSP's own COP0
 * registers 8..15 are DPC_START..DPC_TMEM. Writing DPC_END runs the commands up to it. */
u32 rdp_reg_read(n64 *n, u32 paddr);
void rdp_reg_write(n64 *n, u32 paddr, u32 val);

#endif
