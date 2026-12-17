/* The GX command processor: the FIFO, the command parser, the BP/CP/XF register files and the
 * vertex loader. See gx.h. */
#include "gc/gc.h"
#include <math.h>

#define CP_SR 0x00
#define CP_CR 0x02

static u32 cp32(gc *g, u32 off) { return (u32)g->cp.reg[off / 2] | (u32)g->cp.reg[off / 2 + 1] << 16; }
#ifdef GX_DEBUG
#include <stdio.h>
FILE *gx_dbg_f; int gx_dbg_n, gx_dbg_limit = 1 << 30, gx_dbg_skip, gx_dbg_s0 = 1, gx_dbg_s1 = 0;
void gx_dbg_range(int a, int b) { gx_dbg_s0 = a; gx_dbg_s1 = b; }
static void gx_dbg_draw(gc *g) {
    struct gx_state *x = &g->gx;
    gx_dbg_n++;
    gx_dbg_skip = gx_dbg_n > gx_dbg_limit || (gx_dbg_n >= gx_dbg_s0 && gx_dbg_n <= gx_dbg_s1);
    if (!gx_dbg_f) return;
    u32 gm = x->bp[0];
    fprintf(gx_dbg_f, "D %d op %02X n %u gm %06X tev %u ind %u chan %u tg %u cull %u | z %X cm %04X ca %03X ac %06X pe %X fog %06X fr %06X %06X %06X %06X %06X %06X ztex %06X %06X sc %06X %06X vp", gx_dbg_n, x->draw_op, x->draw_left, gm, ((gm>>10)&15)+1, (gm>>16)&7, (gm>>4)&7, gm&15, (gm>>14)&3, x->bp[0x40], x->bp[0x41], x->bp[0x42], x->bp[0xF3], x->bp[0x43], x->bp[0xF1], x->bp[0xE8], x->bp[0xE9], x->bp[0xEA], x->bp[0xEB], x->bp[0xEC], x->bp[0xED], x->bp[0xF4], x->bp[0xF5], x->bp[0x20], x->bp[0x21]);
    for (int i = 0; i < 6; i++) { float f; memcpy(&f, &x->xfreg[0x1A + i], 4); fprintf(gx_dbg_f, " %g", (double)f); }
    fprintf(gx_dbg_f, " proj%d dual %d", x->xfreg[0x26], x->xfreg[0x12]);
    for (int i = 0; i < (int)(gm & 15); i++) fprintf(gx_dbg_f, " tg%d=%05X/%03X", i, x->xfreg[0x40 + i], x->xfreg[0x50 + i]);
    for (int i = 0; i < 2; i++) fprintf(gx_dbg_f, " lc%d=%X/%X m%08X a%08X", i, x->xfreg[0x0E + i], x->xfreg[0x10 + i], x->xfreg[0xC + i], x->xfreg[0xA + i]);
    fprintf(gx_dbg_f, "\n");
    for (u32 i = 0; i <= ((gm >> 10) & 15); i++) {
        u32 ro = x->bp[0x28 + (i >> 1)], ks = x->bp[0xF6 + (i >> 1)];
        fprintf(gx_dbg_f, "   st%u c %06X a %06X ind %06X ro %03X ks %03X\n", i, x->bp[0xC0 + 2*i], x->bp[0xC1 + 2*i], x->bp[0x10 + i], (i & 1) ? ro >> 12 : ro & 0xFFF, (i & 1) ? ks >> 14 : (ks >> 4) & 0x3FF);
    }
    for (int m = 0; m < 8; m++) {
        int b = m < 4 ? m : 0x20 + m - 4;
        u32 i0 = x->bp[0x88 + b];
        fprintf(gx_dbg_f, "   m%d %08X %ux%u f%X", m, (x->bp[0x94 + b] & 0x1FFFFF) << 5, (i0 & 0x3FF) + 1, ((i0 >> 10) & 0x3FF) + 1, (i0 >> 20) & 15);
        u32 f = (i0 >> 20) & 15, t2 = x->bp[0x98 + b];
        if (f == 8 || f == 9) { fprintf(gx_dbg_f, " tl %X:", t2); for (u32 i = 0; i < 6; i++) fprintf(gx_dbg_f, " %04X", g->tlut_mem[((t2 & 0x3FF) * 256 + i) & 0x3FFFF]); }
    }
    fprintf(gx_dbg_f, "\n   reg");
    for (int r = 0; r < 4; r++) fprintf(gx_dbg_f, " %d,%d,%d,%d", x->tevreg[r][0], x->tevreg[r][1], x->tevreg[r][2], x->tevreg[r][3]);
    fprintf(gx_dbg_f, " pz %06X pc %08X", g->efb_z[224 * GX_EFB_W + 304], g->efb_c[224 * GX_EFB_W + 304]);
    fprintf(gx_dbg_f, "\n   fog %06X %06X %06X %06X %06X proj", x->bp[0xEE], x->bp[0xEF], x->bp[0xF0], x->bp[0xF1], x->bp[0xF2]);
    for (int i = 0; i < 6; i++) { float f; memcpy(&f, &x->xfreg[0x20 + i], 4); fprintf(gx_dbg_f, " %g", (double)f); }
    u32 lm = x->xfreg[0x0E]; lm = (lm & 2) ? ((lm >> 2) & 15) | ((lm >> 11) & 15) << 4 : 0;
    for (u32 l = 0; l < 8; l++) if (lm & (1u << l)) {
        fprintf(gx_dbg_f, "\n   L%u %08X", l, x->xfmem[0x603 + l * 16]);
        for (u32 i = 4; i < 16; i++) { float f; memcpy(&f, &x->xfmem[0x600 + l * 16 + i], 4); fprintf(gx_dbg_f, " %g", (double)f); }
    }
    fprintf(gx_dbg_f, "\n   k");
    for (int r = 0; r < 4; r++) fprintf(gx_dbg_f, " %d,%d,%d,%d", x->tevk[r][0], x->tevk[r][1], x->tevk[r][2], x->tevk[r][3]);
    fprintf(gx_dbg_f, "\n");
}
void gx_dbg_open(const char *f) { if (gx_dbg_f) fclose(gx_dbg_f); gx_dbg_f = f ? fopen(f, "w") : NULL; gx_dbg_n = 0; }
void gx_dbg_setlimit(int n) { gx_dbg_limit = n; gx_dbg_n = 0; gx_dbg_skip = 0; }
#endif
static void cp32w(gc *g, u32 off, u32 v) { g->cp.reg[off / 2] = (u16)v; g->cp.reg[off / 2 + 1] = (u16)(v >> 16); }

void gx_reset(gc *g) {
    memset(&g->gx, 0, sizeof g->gx);
    g->gx.bp_mask = 0xFFFFFF;
    g->xf_dirty = 1;
    memset(g->efb_c, 0, sizeof g->efb_c);
    memset(g->efb_z, 0, sizeof g->efb_z);
    memset(g->tlut_mem, 0, sizeof g->tlut_mem);
}

/* ── the FIFO registers ── */

static u32 cp_wr_ptr(gc *g) { return (g->cp.reg[CP_CR / 2] & 0x10) ? (g->pi.fifo_wptr & 0x1FFFFFE0u) : cp32(g, 0x34); }

static void cp_irq(gc *g) {
    u32 cr = g->cp.reg[CP_CR / 2];
    if (g->gx.bp_stall && (cr & 0x20)) gc_irq_raise(g, PI_INT_CP);
    else gc_irq_clear(g, PI_INT_CP);
}

u32 gx_cp_rd16(gc *g, u32 off) {
    switch (off) {
    case CP_SR: {
        u32 wr = cp_wr_ptr(g), rd = cp32(g, 0x38);
        u32 idle = (rd == wr || g->gx.bp_stall || !(g->cp.reg[CP_CR / 2] & 1)) ? 0x0C : 0;
        return idle | (g->gx.bp_stall ? 0x10 : 0);
    }
    case 0x30: case 0x32: {
        u32 base = cp32(g, 0x20), end = cp32(g, 0x24), wr = cp_wr_ptr(g), rd = cp32(g, 0x38);
        u32 d = wr >= rd ? wr - rd : wr + (end - base + 4) - rd;
        return off == 0x30 ? (d & 0xFFFF) : (d >> 16);
    }
    case 0x34: return cp_wr_ptr(g) & 0xFFFF;
    case 0x36: return cp_wr_ptr(g) >> 16;
    default: break;
    }
    if (off >= 0x80) { gc_miss(g, 0x0C000000 + off, 0); return 0; }
    return g->cp.reg[off / 2];
}

void gx_cp_wr16(gc *g, u32 off, u32 v) {
    if (off >= 0x80) { gc_miss(g, 0x0C000000 + off, 1); return; }
    g->cp.reg[off / 2] = (u16)v;
    if (off == CP_CR) {
        if (!(v & 2)) g->gx.bp_stall = 0;
        cp_irq(g);
        gx_pump(g);
    } else if (off == 0x36) {
        gx_pump(g);
    }
}

/* ── BP, CP and XF registers ── */

static void tlut_load(gc *g, u32 data) {
    u32 src = (g->gx.bp[0x64] & 0x1FFFFF) << 5, off = (data & 0x3FF) * 256, cnt = ((data >> 10) & 0x7FF) * 16;
#ifdef GX_DEBUG
    if (gx_dbg_f) fprintf(gx_dbg_f, "TLUT src %08X off %X n %u\n", src, off, cnt);
#endif
    if (src + cnt * 2 > MEM1_SIZE) return;    /* (the top bits of the address are left over from a pointer) */
    for (u32 i = 0; i < cnt && off + i < 0x40000; i++) g->tlut_mem[off + i] = be16(g->mem1 + src + i * 2);
}

static void bp_write(gc *g, u32 reg, u32 data) {
    struct gx_state *x = &g->gx;
    if (reg == 0xFE) { x->bp_mask = data; return; }
    u32 m = x->bp_mask;
    x->bp_mask = 0xFFFFFF;
    u32 v = (x->bp[reg] & ~m) | (data & m);
    v &= 0xFFFFFF;
    if (x->bp[reg] != v || (reg >= 0x64 && reg <= 0x66) || (reg >= 0xE0 && reg <= 0xE7)) {
        x->bp[reg] = v;
        g->gx_dirty |= gx_gl_cat[reg];
        if (gx_gl_cat[reg]) g->gx_gen++;
    }
    switch (reg) {
    case 0x45: if (v & 2) gc_pe_done(g); break;
    case 0x47: case 0x48:
        if (g->gl) gx_gl_sync(g);
        gc_pe_token(g, v & 0xFFFF); break;
    case 0x52:
#ifdef GX_DEBUG
        if (gx_dbg_f) fprintf(gx_dbg_f, "COPY ctl %05X dst %08X src %06X dim %06X stride %X ys %X gam/filt %06X %06X clr %04X %04X pe %X n %d zclr %06X zm %X cm %X pz %06X pc %08X\n", v, x->bp[0x4B] << 5, x->bp[0x49], x->bp[0x4A], x->bp[0x4D], x->bp[0x4E], x->bp[0x53], x->bp[0x54], x->bp[0x4F], x->bp[0x50], x->bp[0x43], gx_dbg_n, x->bp[0x51], x->bp[0x40], x->bp[0x41], (g->efb_z[224 * GX_EFB_W + 304]), g->efb_c[224 * GX_EFB_W + 304]);
        if (gx_dbg_f && gx_dbg_n > gx_dbg_limit) break;
#endif
        gx_efb_copy(g, v);
#ifdef GX_DEBUG
        if (v & 0x4000) { gx_dbg_n = 0; gx_dbg_skip = 0; }
#endif
        break;
    case 0x65: tlut_load(g, v); break;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: case 0xE6: case 0xE7: {
        int r = (reg - 0xE0) >> 1;
        s16 (*bank)[4] = (v & 0x800000) ? x->tevk : x->tevreg;
        s16 a = (s16)(((v >> 0) & 0x7FF) << 5) >> 5, b = (s16)(((v >> 12) & 0x7FF) << 5) >> 5;
        if (reg & 1) { bank[r][2] = a; bank[r][1] = b; } else { bank[r][0] = a; bank[r][3] = b; }
        break;
    }
    default: break;
    }
}

static void cp_reg_write(gc *g, u32 reg, u32 v) {
    struct gx_state *x = &g->gx;
    if (reg == 0x30) x->cp_mtxa = v;
    else if (reg == 0x40) x->cp_mtxb = v;
    else if (reg == 0x50) x->cp_vcd_lo = v;
    else if (reg == 0x60) x->cp_vcd_hi = v;
    else if (reg >= 0x70 && reg < 0x98 && (reg & 0xF) < 8) x->cp_vat[(reg >> 4) - 7][reg & 7] = v;
    else if (reg >= 0xA0 && reg < 0xB0) x->cp_base[reg - 0xA0] = v & 0x1FFFFFFF;
    else if (reg >= 0xB0 && reg < 0xC0) x->cp_stride[reg - 0xB0] = v & 0xFF;
}

static void xf_write(gc *g, u32 addr, u32 v) {
    if (addr < 0x800) {
        if (addr >= 0x500 && g->gx.xfmem[addr] != v) g->xf_dirty = 1;
        g->gx.xfmem[addr] = v;
    } else if (addr >= 0x1000 && addr < 0x1060) {
        u32 r = addr - 0x1000;
        if (g->gx.xfreg[r] == v) return;
        if (r >= 0x1A && r <= 0x1F) g->gx_dirty |= GX_D_UNI;
        g->gx.xfreg[r] = v;
        g->xf_dirty = 1;
    }
}

/* ── the vertex loader ── */

enum { A_POS, A_NRM, A_CLR0, A_CLR1, A_TEX0 };

static inline u32 vcd_mode(const struct gx_state *x, int what) {   /* what: 0 pos 1 nrm 2 c0 3 c1 */
    return (x->cp_vcd_lo >> (9 + what * 2)) & 3;
}
static inline u32 vcd_tex(const struct gx_state *x, int n) { return (x->cp_vcd_hi >> (n * 2)) & 3; }

static int comp_size(u32 fmt) { return fmt == 0 || fmt == 1 ? 1 : fmt == 4 ? 4 : 2; }

static int clr_size(u32 fmt) {
    static const u8 sz[8] = {2, 3, 4, 2, 3, 4, 4, 4};
    return sz[fmt & 7];
}

struct vlay {
    u32 vat0, vat1, vat2;
    u32 pmi, tmi, pos, nrm, clr[2], tex[8];     /* modes */
    int size;
    u32 lo, hi;                                 /* the VCD it was made from */
    int nstep;
    struct vstep { u8 mode, arr, fmt, n, skip, dsize, cs; float scale; u16 dst; } st[12];   /* each attribute: where it goes (n floats; 0 = a colour) */
};

static u32 tex_vat(const struct vlay *L, int n, int *cnt, int *fmt, int *shift) {
    u32 w;
    switch (n) {
    case 0: *cnt = (L->vat0 >> 21) & 1; *fmt = (L->vat0 >> 22) & 7; *shift = (L->vat0 >> 25) & 31; return 0;
    case 1: w = L->vat1; *cnt = w & 1; *fmt = (w >> 1) & 7; *shift = (w >> 4) & 31; return 0;
    case 2: w = L->vat1; *cnt = (w >> 9) & 1; *fmt = (w >> 10) & 7; *shift = (w >> 13) & 31; return 0;
    case 3: w = L->vat1; *cnt = (w >> 18) & 1; *fmt = (w >> 19) & 7; *shift = (w >> 22) & 31; return 0;
    case 4: *cnt = (L->vat1 >> 27) & 1; *fmt = (L->vat1 >> 28) & 7; *shift = L->vat2 & 31; return 0;
    case 5: w = L->vat2; *cnt = (w >> 5) & 1; *fmt = (w >> 6) & 7; *shift = (w >> 9) & 31; return 0;
    case 6: w = L->vat2; *cnt = (w >> 14) & 1; *fmt = (w >> 15) & 7; *shift = (w >> 18) & 31; return 0;
    default: w = L->vat2; *cnt = (w >> 23) & 1; *fmt = (w >> 24) & 7; *shift = (w >> 27) & 31; return 0;
    }
}

static int nrm_comps(const struct vlay *L) { return ((L->vat0 >> 9) & 1) ? 9 : 3; }

static void vlay_make(const struct gx_state *x, u32 vat, struct vlay *L) {
    L->vat0 = x->cp_vat[0][vat]; L->vat1 = x->cp_vat[1][vat]; L->vat2 = x->cp_vat[2][vat];
    L->pmi = x->cp_vcd_lo & 1;
    L->tmi = (x->cp_vcd_lo >> 1) & 0xFF;
    L->pos = vcd_mode(x, 0); L->nrm = vcd_mode(x, 1); L->clr[0] = vcd_mode(x, 2); L->clr[1] = vcd_mode(x, 3);
    int sz = (int)L->pmi;
    for (int n = 0; n < 8; n++) sz += (L->tmi >> n) & 1;
    /* position */
    int pc = (L->vat0 & 1) ? 3 : 2, pf = (L->vat0 >> 1) & 7;
    sz += L->pos == 1 ? pc * comp_size(pf) : L->pos == 2 ? 1 : L->pos == 3 ? 2 : 0;
    /* normal */
    int nf = (L->vat0 >> 10) & 7, nc = nrm_comps(L);
    if (L->nrm == 1) sz += nc * comp_size(nf);
    else if (L->nrm == 2 || L->nrm == 3) {
        int is = L->nrm == 2 ? 1 : 2;
        sz += (nc == 9 && (L->vat0 >> 31)) ? 3 * is : is;
    }
    for (int c = 0; c < 2; c++) {
        int cf = c ? (L->vat0 >> 18) & 7 : (L->vat0 >> 14) & 7;
        sz += L->clr[c] == 1 ? clr_size(cf) : L->clr[c] == 2 ? 1 : L->clr[c] == 3 ? 2 : 0;
    }
    for (int n = 0; n < 8; n++) {
        L->tex[n] = vcd_tex(x, n);
        int cnt, fmt, sh;
        tex_vat(L, n, &cnt, &fmt, &sh);
        int tc = cnt ? 2 : 1;
        sz += L->tex[n] == 1 ? tc * comp_size(fmt) : L->tex[n] == 2 ? 1 : L->tex[n] == 3 ? 2 : 0;
    }
    L->size = sz;
    L->lo = x->cp_vcd_lo; L->hi = x->cp_vcd_hi;

    struct vstep *t = L->st;
    if (L->pos) {
        int sh = (L->vat0 >> 4) & 31;
        *t++ = (struct vstep){ (u8)L->pos, A_POS, (u8)pf, (u8)pc, 0, (u8)(pc * comp_size(pf)), (u8)comp_size(pf), pf == 4 ? 1.0f : 1.0f / (float)(1u << sh), offsetof(struct gx_vin, pos) };
    }
    if (L->nrm) {
        int is = L->nrm == 2 ? 1 : 2;                  /* of three indices the first is the normal's */
        *t++ = (struct vstep){ (u8)L->nrm, A_NRM, (u8)nf, 3, (u8)(L->nrm != 1 && nc == 9 && (L->vat0 >> 31) ? 2 * is : 0), (u8)(nc * comp_size(nf)), (u8)comp_size(nf),
                               nf == 4 ? 1.0f : nf < 2 ? 1.0f / 64.0f : 1.0f / 16384.0f, offsetof(struct gx_vin, nrm) };
    }
    for (int c = 0; c < 2; c++) {
        u32 cf = c ? (L->vat0 >> 18) & 7 : (L->vat0 >> 14) & 7;
        if (L->clr[c]) *t++ = (struct vstep){ (u8)L->clr[c], (u8)(A_CLR0 + c), (u8)cf, 0, 0, (u8)clr_size(cf), 0, 1, (u16)offsetof(struct gx_vin, col[c]) };
    }
    for (int n = 0; n < 8; n++) {
        int cnt, fmt, sh;
        if (!L->tex[n]) continue;
        tex_vat(L, n, &cnt, &fmt, &sh);
        *t++ = (struct vstep){ (u8)L->tex[n], (u8)(A_TEX0 + n), (u8)fmt, (u8)(cnt ? 2 : 1), 0, (u8)((cnt ? 2 : 1) * comp_size(fmt)), (u8)comp_size(fmt),
                               fmt == 4 ? 1.0f : 1.0f / (float)(1u << sh), (u16)offsetof(struct gx_vin, tex[n]) };
    }
    L->nstep = (int)(t - L->st);
}

/* the layout for a vertex format, kept until its registers change */
static const struct vlay *vlay_get(const struct gx_state *x, u32 vat) {
    static struct vlay keep[8];
    struct vlay *L = &keep[vat];
    if (!L->size || L->lo != x->cp_vcd_lo || L->hi != x->cp_vcd_hi || L->vat0 != x->cp_vat[0][vat]
        || L->vat1 != x->cp_vat[1][vat] || L->vat2 != x->cp_vat[2][vat]) vlay_make(x, vat, L);
    return L;
}

static void rd_color(const u8 *p, u32 fmt, float *c) {
    u32 v;
    switch (fmt) {
    case 0: v = be16(p); c[0] = (float)(((v >> 11) & 31) * 255 / 31); c[1] = (float)(((v >> 5) & 63) * 255 / 63);
            c[2] = (float)((v & 31) * 255 / 31); c[3] = 255; break;
    case 1: case 2: c[0] = p[0]; c[1] = p[1]; c[2] = p[2]; c[3] = 255; break;
    case 3: v = be16(p); c[0] = (float)(((v >> 12) & 15) * 17); c[1] = (float)(((v >> 8) & 15) * 17);
            c[2] = (float)(((v >> 4) & 15) * 17); c[3] = (float)((v & 15) * 17); break;
    case 4: v = (u32)p[0] << 16 | p[1] << 8 | p[2];
            c[0] = (float)(((v >> 18) & 63) * 255 / 63); c[1] = (float)(((v >> 12) & 63) * 255 / 63);
            c[2] = (float)(((v >> 6) & 63) * 255 / 63); c[3] = (float)((v & 63) * 255 / 63); break;
    default: c[0] = p[0]; c[1] = p[1]; c[2] = p[2]; c[3] = p[3]; break;
    }
}

static void prim_vertex(gc *g, const struct gx_vert *v);

/* Decode one vertex at p (L describes the layout, v comes with what an absent attribute has) */
static inline void load_vertex(gc *g, const struct vlay *L, const u8 *p, struct gx_vin *v) {
    const struct gx_state *x = &g->gx;
    if (L->pmi) v->pmi = *p++;
    if (L->tmi) for (int n = 0; n < 8; n++) if ((L->tmi >> n) & 1) v->tmi[n] = *p++;
    for (const struct vstep *t = L->st, *e = t + L->nstep; t < e; t++) {
        const u8 *d = p;
        float *o = (float *)((u8 *)v + t->dst);
        if (t->mode == 1) p += t->dsize;
        else {
            u32 idx = t->mode == 2 ? p[0] : be16(p);
            p += t->mode - 1 + t->skip;
            u32 a = x->cp_base[t->arr] + idx * x->cp_stride[t->arr];
            if (a + 64 > MEM1_SIZE) continue;
            d = g->mem1 + a;
        }
        if (!t->n) { rd_color(d, t->fmt, o); continue; }
        u32 w;
        switch (t->fmt) {
        case 0: for (int i = 0; i < t->n; i++) o[i] = (float)d[i] * t->scale; break;
        case 1: for (int i = 0; i < t->n; i++) o[i] = (float)(s8)d[i] * t->scale; break;
        case 2: for (int i = 0; i < t->n; i++) o[i] = (float)be16(d + 2 * i) * t->scale; break;
        case 3: for (int i = 0; i < t->n; i++) o[i] = (float)(s16)be16(d + 2 * i) * t->scale; break;
        case 4: for (int i = 0; i < t->n; i++) { w = be32(d + 4 * i); memcpy(&o[i], &w, 4); } break;
        default: for (int i = 0; i < t->n; i++) { w = be32(d + t->cs * i); memcpy(&o[i], &w, 4); } break;
        }
    }
    struct gx_vert out;
    gx_xf_vertex(g, v, &out);
    if (g->gl) gx_gl_vert(g, &out); else prim_vertex(g, &out);
}

/* ── primitive assembly ── */

static void tri(gc *g, const struct gx_vert *a, const struct gx_vert *b, const struct gx_vert *c) {
#ifdef GX_DEBUG
    if (gx_dbg_skip) return;
#endif
    struct gx_vert t[3] = {*a, *b, *c};
    g->gx.tris++;
    gx_draw_prim(g, 0x90, t, 3);
}

static void prim_vertex(gc *g, const struct gx_vert *v) {
    struct gx_state *x = &g->gx;
    u32 op = x->draw_op & 0xF8;
    u32 n = x->strip_n++;
#ifdef GX_DEBUG
    if (gx_dbg_f && n < 4) fprintf(gx_dbg_f, "   v %g %g %g %g c %g %g %g %g\n", (double)v->x, (double)v->y, (double)v->z, (double)v->w, (double)v->c[0][0], (double)v->c[0][1], (double)v->c[0][2], (double)v->c[0][3]);
#endif
    switch (op) {
    case 0x80: case 0x88:                               /* quads */
        x->pv[x->pv_n++] = *v;
        if (x->pv_n == 4) { tri(g, &x->pv[0], &x->pv[1], &x->pv[2]); tri(g, &x->pv[0], &x->pv[2], &x->pv[3]); x->pv_n = 0; }
        break;
    case 0x90:
        x->pv[x->pv_n++] = *v;
        if (x->pv_n == 3) { tri(g, &x->pv[0], &x->pv[1], &x->pv[2]); x->pv_n = 0; }
        break;
    case 0x98:                                          /* strip */
        if (n < 2) { x->pv[n] = *v; break; }
        if (n & 1) tri(g, &x->pv[1], &x->pv[0], v); else tri(g, &x->pv[0], &x->pv[1], v);
        x->pv[0] = x->pv[1]; x->pv[1] = *v;
        break;
    case 0xA0:                                          /* fan */
        if (n < 2) { x->pv[n] = *v; break; }
        tri(g, &x->pv[0], &x->pv[1], v);
        x->pv[1] = *v;
        break;
    case 0xA8:                                          /* lines */
        x->pv[x->pv_n++] = *v;
        if (x->pv_n == 2) { gx_draw_prim(g, 0xA8, x->pv, 2); x->pv_n = 0; }
        break;
    case 0xB0:                                          /* line strip */
        if (n < 1) { x->pv[0] = *v; break; }
        x->pv[1] = *v;
        gx_draw_prim(g, 0xA8, x->pv, 2);
        x->pv[0] = *v;
        break;
    case 0xB8: gx_draw_prim(g, 0xB8, v, 1); break;
    default: break;
    }
}

/* ── the command parser ── */

/* Parses one command from p; returns the bytes used, or 0 if more are needed */
static u32 try_cmd(gc *g, const u8 *p, u32 n) {
    struct gx_state *x = &g->gx;
    if (!n) return 0;
    if (x->draw_left) {
        const struct vlay *L = vlay_get(x, x->draw_op & 7);
        u32 vs = (u32)L->size;
        if (vs == 0) { x->draw_left = 0; if (g->gl) gx_gl_end(g); return try_cmd(g, p, n); }
        if (n < vs) return 0;
        u32 used = 0;
        struct gx_vin v;
        memset(&v, 0, sizeof v);
        v.nrm[2] = 1;
        for (int i = 0; i < 4; i++) v.col[0][i] = v.col[1][i] = 255;
        v.pmi = x->cp_mtxa & 0x3F;
        for (int i = 0; i < 8; i++) v.tmi[i] = i < 4 ? (x->cp_mtxa >> (6 + 6 * i)) & 0x3F : (x->cp_mtxb >> (6 * (i - 4))) & 0x3F;
        while (x->draw_left && n - used >= vs) {
            load_vertex(g, L, p + used, &v);
            x->draw_left--;
            used += vs;
        }
        if (!x->draw_left && g->gl) gx_gl_end(g);
        return used;
    }
    u8 op = p[0];
    if (op >= 0x80) {
        if (n < 3) return 0;
        x->draw_op = op;
        x->draw_left = be16(p + 1);
#ifdef GX_DEBUG
        gx_dbg_draw(g);
#endif
        x->pv_n = 0;
        x->strip_n = 0;
        g->dl_draw++;
        if (g->gl) { gx_gl_begin(g, op, x->draw_left); if (!x->draw_left) gx_gl_end(g); }
        return 3;
    }
    switch (op) {
    case 0x00: case 0x44: return 1;
    case 0x08:
        if (n < 6) return 0;
        cp_reg_write(g, p[1], be32(p + 2));
        return 6;
    case 0x10: {
        if (n < 5) return 0;
        u32 h = be32(p + 1), cnt = (h >> 16) + 1, addr = h & 0xFFFF;
        if (n < 5 + cnt * 4) return 0;
        for (u32 i = 0; i < cnt; i++) xf_write(g, addr + i, be32(p + 5 + i * 4));
        return 5 + cnt * 4;
    }
    case 0x20: case 0x28: case 0x30: case 0x38: {
        if (n < 5) return 0;
        u32 h = be32(p + 1), idx = h >> 16, len = ((h >> 12) & 15) + 1, addr = h & 0xFFF;
        int arr = 12 + ((op - 0x20) >> 3);
        u32 a = x->cp_base[arr] + idx * x->cp_stride[arr];
        if (a + len * 4 <= MEM1_SIZE)
            for (u32 i = 0; i < len; i++) xf_write(g, addr + i, be32(g->mem1 + a + i * 4));
        return 5;
    }
    case 0x40: {
        if (n < 9) return 0;
        u32 a = be32(p + 1) & 0x1FFFFFFF, sz = be32(p + 5);
        if (x->dl_depth < 4 && a + sz <= MEM1_SIZE) {
            if (!x->dl_depth) { g->dl_addr = a; g->dl_draw = 0; }
            x->dl_depth++;
            gx_run_stream(g, g->mem1 + a, sz);
            x->dl_depth--;
            if (!x->dl_depth) g->dl_addr = 0;
        }
        return 9;
    }
    case 0x61:
        if (n < 5) return 0;
        bp_write(g, p[1], be32(p + 1) & 0xFFFFFF);
        return 5;
    default: return 1;                                  /* unknown: skip a byte */
    }
}

void gx_run_stream(gc *g, const u8 *p, u32 n) {
    struct gx_state *x = &g->gx;
    u8 tmp[GX_ACC_MAX + 64];
    if (x->dl_depth == 0 && x->acc_n) {                 /* finish what the last chunk started */
        if (n > 64) n = 64;
        memcpy(tmp, x->acc, x->acc_n);
        memcpy(tmp + x->acc_n, p, n);
        n += x->acc_n;
        p = tmp;
        x->acc_n = 0;
    }
    u32 used = 0;
    while (used < n) {
        u32 u = try_cmd(g, p + used, n - used);
        if (!u) break;
        used += u;
    }
    if (used < n && x->dl_depth == 0) {
        u32 left = n - used;
        if (left > GX_ACC_MAX) left = GX_ACC_MAX;
        memcpy(x->acc, p + used, left);
        x->acc_n = left;
    }
}

/* ── the FIFO ── */

void gx_pump(gc *g) {
    struct gx_state *x = &g->gx;
    u32 cr = g->cp.reg[CP_CR / 2];
    if (!(cr & 1) || x->bp_stall) return;
    u32 base = cp32(g, 0x20), end = cp32(g, 0x24);
    if (end <= base) return;
    u32 wr = cp_wr_ptr(g), rd = cp32(g, 0x38), bp = cp32(g, 0x3C);
    u32 last = end & ~31u;
    int guard = 0;
    while (rd != wr && guard++ < (1 << 22)) {
        if ((cr & 2) && rd == bp) { x->bp_stall = 1; break; }
        if (rd + 32 <= MEM1_SIZE) gx_run_stream(g, g->mem1 + rd, 32);
        rd += 32;
        if (rd > last) rd = base;
    }
    cp32w(g, 0x38, rd);
    cp_irq(g);
}

void gx_wgp_write(gc *g, u32 val, int size) {
    g->wgp_bytes += (u32)size;
    for (int i = size - 1; i >= 0; i--) {
        g->wgp.data[g->wgp.n++] = (u8)(val >> (i * 8));
        if (g->wgp.n < 32) continue;
        g->wgp.n = 0;
        if (g->pi.fifo_end > g->pi.fifo_base) {
            u32 base = g->pi.fifo_base & 0x1FFFFFE0u, end = g->pi.fifo_end & 0x1FFFFFE0u;
            u32 w = g->pi.fifo_wptr, wrap = w & 0x20000000u, a = w & 0x1FFFFFE0u;
            if (a + 32 <= MEM1_SIZE) memcpy(g->mem1 + a, g->wgp.data, 32);
            a += 32;
            if (a > end) { a = base; wrap ^= 0x20000000u; }
            g->pi.fifo_wptr = wrap | a;
            gx_pump(g);
        } else {
            gx_run_stream(g, g->wgp.data, 32);
        }
    }
}
