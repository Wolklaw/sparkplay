/* The Reality Signal Processor: scalar unit (a MIPS subset), vector unit, the SP registers
 * and the SP DMA engine. Written from the hardware's documented behaviour; it runs real
 * microcode (no HLE). See rsp.h for the state and n64.h for the bus contract. */
#include "n64/n64.h"
#include "n64/hle.h"

#define ST_HALT 0x001u
#define ST_BROKE 0x002u
#define ST_SSTEP 0x020u
#define ST_INTBREAK 0x040u
#define ST_SIG0 0x080u

#define MEMMASK 0xFFFu

/* ── tables ── */

static u16 rcp_tab[512];
static u16 rsq_tab[512];
static u8 bcast[16][8];
static int tables_ready;

static void init_tables(void) {
    if (tables_ready) return;
    rcp_tab[0] = 0xFFFF;
    for (u32 i = 1; i < 512; i++) {
        u64 a = i + 512;
        u64 b = ((u64)1 << 34) / a;
        rcp_tab[i] = (u16)((b + 1) >> 8);
    }
    /* odd entries serve inputs with an odd count of leading zeros (an even power of two), so they
       hold 1/sqrt of the halved mantissa: result = 2^31 / sqrt(input) for both parities */
    for (u32 i = 0; i < 512; i++) {
        u64 a = (i + 512) >> ((i & 1) ? 1 : 0);
        u64 b = (u64)1 << 17;
        while (a * (b + 1) * (b + 1) < ((u64)1 << 44)) b++;
        rsq_tab[i] = (u16)(b >> 1);
    }
    static const u8 q2[8] = {0, 0, 2, 2, 4, 4, 6, 6}, q3[8] = {1, 1, 3, 3, 5, 5, 7, 7};
    for (int k = 0; k < 8; k++) {
        bcast[0][k] = bcast[1][k] = (u8)k;
        bcast[2][k] = q2[k];
        bcast[3][k] = q3[k];
        for (int q = 0; q < 4; q++) {
            bcast[4 + q][k] = (u8)(q + (k >= 4 ? 4 : 0));
        }
        for (int q = 0; q < 8; q++) bcast[8 + q][k] = (u8)q;
    }
    tables_ready = 1;
}

/* ── SP registers and DMA ── */

static void sp_dma(n64 *n, u32 len, int to_rdram) {
    rsp *r = &n->sp;
    u32 length = (len & 0xFF8) + 8;
    u32 count = ((len >> 12) & 0xFF) + 1;
    u32 skip = (len >> 20) & 0xFF8;
    u8 *bank = (r->mem_addr & 0x1000) ? r->imem : r->dmem;
    u32 m = r->mem_addr & 0xFF8;
    u32 d = r->dram_addr & 0xFFFFF8;
    for (u32 c = 0; c < count; c++) {
        for (u32 k = 0; k < length; k += 8) {
            u8 *sp = bank + ((m + k) & MEMMASK);
            u32 da = d + k;
            if (da >= RDRAM_SIZE) {
                if (!to_rdram) memset(sp, 0, 8);
                continue;
            }
            if (to_rdram) { memcpy(n->rdram + da, sp, 8); rec_dirty(n, da, 8); }
            else memcpy(sp, n->rdram + da, 8);
        }
        m = (m + length) & MEMMASK;
        d = (d + length + skip) & 0xFFFFFF;
    }
    r->mem_addr = (r->mem_addr & 0x1000) | m;
    r->dram_addr = d;
    r->rd_len = r->wr_len = (skip << 20) | 0xFF8;
}

void rsp_reset(n64 *n) {
    init_tables();
    memset(&n->sp, 0, sizeof n->sp);
    memset(&n->gfx, 0, sizeof n->gfx);
    n->sp.status = ST_HALT;
}

int rsp_halted(n64 *n) { return (n->sp.status & ST_HALT) || n->gfx.busy; }

u32 rsp_reg_read(n64 *n, u32 paddr) {
    rsp *r = &n->sp;
    if (paddr == 0x04080000) return r->pc & 0xFFC;
    if (paddr >= 0x04080004 && paddr < 0x04080010) return 0;
    switch ((paddr >> 2) & 7) {
    case 0: return r->mem_addr;
    case 1: return r->dram_addr;
    case 2: return r->rd_len;
    case 3: return r->wr_len;
    case 4: return r->status;
    case 5: return 0; /* DMA_FULL */
    case 6: return 0; /* DMA_BUSY */
    default: { u32 old = r->semaphore; r->semaphore = 1; return old; }
    }
}

void rsp_reg_write(n64 *n, u32 paddr, u32 v) {
    rsp *r = &n->sp;
    if (paddr == 0x04080000) {
        if (r->status & ST_HALT) { r->pc = v & 0xFFC; r->npc = (r->pc + 4) & 0xFFC; }
        return;
    }
    if (paddr >= 0x04080004 && paddr < 0x04080010) return;
    switch ((paddr >> 2) & 7) {
    case 0: r->mem_addr = v & 0x1FF8; break;
    case 1: r->dram_addr = v & 0xFFFFF8; break;
    case 2: r->rd_len = v; sp_dma(n, v, 0); break;
    case 3: r->wr_len = v; sp_dma(n, v, 1); break;
    case 4: {
        u32 s = r->status;
        int started = 0;
        if ((v & 1) && !(v & 2)) {
            started = (s & ST_HALT) != 0;
            s &= ~ST_HALT;
        }
        else if ((v & 2) && !(v & 1)) s |= ST_HALT;
        if (v & 4) s &= ~ST_BROKE;
        if ((v & 8) && !(v & 0x10)) n64_irq_clear(n, MI_INTR_SP);
        else if ((v & 0x10) && !(v & 8)) n64_irq_raise(n, MI_INTR_SP);
        if ((v & 0x20) && !(v & 0x40)) s &= ~ST_SSTEP;
        else if ((v & 0x40) && !(v & 0x20)) s |= ST_SSTEP;
        if ((v & 0x80) && !(v & 0x100)) s &= ~ST_INTBREAK;
        else if ((v & 0x100) && !(v & 0x80)) s |= ST_INTBREAK;
        for (int i = 0; i < 8; i++) {
            u32 c = 0x200u << (2 * i), st = 0x400u << (2 * i), bit = 0x80u << i;
            if ((v & c) && !(v & st)) s &= ~bit;
            else if ((v & st) && !(v & c)) s |= bit;
        }
        r->status = s;
        if (n->hle_on || n->draw_skip || n->gfx.skipped) {
            if (started && !n->gfx.busy) hle_start_task(n);
            else if (n->gfx.busy && (s & ST_SIG0)) hle_status_write(n, v);
        }
        break;
    }
    case 7:
        /* The CIC-NUS-6105 boot code leaves the RSP counting down in a loop until the CPU
         * releases the semaphore, after the CPU has loaded and checked the game. Ocarina of
         * Time and Majora's Mask later test what is left of that count: off the console's
         * timing, their microcode loader breaks the game on purpose. Spark Play doesn't time
         * the PI or the caches closely enough to land in that narrow window, so it leaves the
         * count where a console does. */
        if (n->boot_countdown && !(r->status & ST_HALT) && r->pc >= 0x1E8 && r->pc <= 0x1F8)
            r->gpr[5] = 0x4E000;
        n->boot_countdown = 0;
        r->semaphore = 0;
        break;
    default: break;
    }
}

/* ── memory helpers ── */

#define DM(a) (r->dmem[(a) & MEMMASK])

static inline u32 dm_r16(const rsp *r, u32 a) {
    return (u32)(r->dmem[a & MEMMASK] << 8 | r->dmem[(a + 1) & MEMMASK]);
}
static inline u32 dm_r32(const rsp *r, u32 a) {
    a &= MEMMASK;
    if (a <= 0xFFC) return be32(r->dmem + a);
    return (u32)(r->dmem[a] << 24 | r->dmem[(a + 1) & MEMMASK] << 16 |
                 r->dmem[(a + 2) & MEMMASK] << 8 | r->dmem[(a + 3) & MEMMASK]);
}
static inline void dm_w16(rsp *r, u32 a, u32 v) {
    r->dmem[a & MEMMASK] = (u8)(v >> 8);
    r->dmem[(a + 1) & MEMMASK] = (u8)v;
}
static inline void dm_w32(rsp *r, u32 a, u32 v) {
    a &= MEMMASK;
    if (a <= 0xFFC) { wbe32(r->dmem + a, v); return; }
    r->dmem[a] = (u8)(v >> 24);
    r->dmem[(a + 1) & MEMMASK] = (u8)(v >> 16);
    r->dmem[(a + 2) & MEMMASK] = (u8)(v >> 8);
    r->dmem[(a + 3) & MEMMASK] = (u8)v;
}

static inline u8 vget8(const u16 *v, unsigned b) {
    return (b & 1) ? (u8)v[b >> 1] : (u8)(v[b >> 1] >> 8);
}
static inline void vset8(u16 *v, unsigned b, u8 x) {
    u16 *p = &v[b >> 1];
    *p = (b & 1) ? (u16)((*p & 0xFF00) | x) : (u16)((*p & 0x00FF) | (x << 8));
}

/* ── vector loads and stores (LWC2 / SWC2) ── */

static const u8 ls_shift[16] = {0, 1, 2, 3, 4, 4, 3, 3, 4, 4, 4, 4, 0, 0, 0, 0};

static void vec_load(rsp *r, u32 i) {
    u32 base = (i >> 21) & 31, vt = (i >> 16) & 31, op = (i >> 11) & 31, e = (i >> 7) & 15;
    s32 off = ((s32)(i & 0x7F) << 25) >> 25;
    if (op > 11) return;
    u32 addr = (r->gpr[base] + (u32)(off * (1 << ls_shift[op]))) & MEMMASK;
    u16 *v = r->vr[vt];
    u32 idx = addr & 7, b8 = addr & ~7u;
    switch (op) {
    case 0: vset8(v, e, DM(addr)); break;                       /* LBV */
    case 1: case 2: case 3: {                                   /* LSV LLV LDV */
        u32 cnt = 2u << (op - 1);
        for (u32 k = 0; k < cnt && e + k < 16; k++) vset8(v, e + k, DM(addr + k));
        break;
    }
    case 4: {                                                   /* LQV */
        if (e == 0 && (addr & 15) == 0) {
            for (int k = 0; k < 8; k++) v[k] = (u16)(DM(addr + 2 * k) << 8 | DM(addr + 2 * k + 1));
        } else {
            u32 cnt = 16 - (addr & 15);
            for (u32 k = 0; k < cnt && e + k < 16; k++) vset8(v, e + k, DM(addr + k));
        }
        break;
    }
    case 5: {                                                   /* LRV */
        u32 ofs = addr & 15, blk = addr & ~15u;
        for (u32 k = 0; k < ofs; k++) {
            u32 b = e + 16 - ofs + k;
            if (b > 15) break;
            vset8(v, b, DM(blk + k));
        }
        break;
    }
    case 6: {                         /* LPV */
        for (u32 k = 0; k < 8; k++)
        v[k] = (u16)(DM(b8 + ((idx + 16 - e + k) & 15)) << 8);
        break;
    }
    case 7: {                         /* LUV */
        for (u32 k = 0; k < 8; k++)
        v[k] = (u16)(DM(b8 + ((idx + 16 - e + k) & 15)) << 7);
        break;
    }
    case 8: {                         /* LHV */
        for (u32 k = 0; k < 8; k++)
        v[k] = (u16)(DM(b8 + ((idx + 16 - e + 2 * k) & 15)) << 7);
        break;
    }
    case 9: {                                                   /* LFV */
        u16 tmp[8];
        for (u32 k = 0; k < 4; k++) {
            tmp[k] = (u16)(DM(b8 + ((idx + 16 - e + k * 4) & 15)) << 7);
            tmp[k + 4] = (u16)(DM(b8 + ((idx + 16 - e + 8 + k * 4) & 15)) << 7);
        }
        u32 start = e >> 1, end = start + 4;
        if (end > 8) end = 8;
        for (u32 k = start; k < end; k++) v[k] = tmp[k];
        break;
    }
    case 10:                                                    /* LWV */
        for (u32 k = 0; k < 16; k++) vset8(v, (e + k) & 15, DM(b8 + ((idx + k) & 15)));
        break;
    case 11: {                                                  /* LTV */
        u32 begin = addr & ~7u;
        u32 a = begin + ((e + (addr & 8)) & 15);
        u32 vtbase = vt & ~7u, vtoff = e >> 1;
        for (u32 k = 0; k < 8; k++) {
            u16 *dv = r->vr[vtbase + vtoff];
            dv[k] = (u16)(DM(a) << 8);
            a++; if (a == begin + 16) a = begin;
            dv[k] |= DM(a);
            a++; if (a == begin + 16) a = begin;
            vtoff = (vtoff + 1) & 7;
        }
        break;
    }
    }
}

static void vec_store(rsp *r, u32 i) {
    u32 base = (i >> 21) & 31, vt = (i >> 16) & 31, op = (i >> 11) & 31, e = (i >> 7) & 15;
    s32 off = ((s32)(i & 0x7F) << 25) >> 25;
    if (op > 11) return;
    u32 addr = (r->gpr[base] + (u32)(off * (1 << ls_shift[op]))) & MEMMASK;
    const u16 *v = r->vr[vt];
    u32 idx = addr & 7, b8 = addr & ~7u;
    switch (op) {
    case 0: DM(addr) = vget8(v, e); break;                      /* SBV */
    case 1: case 2: case 3: {                                   /* SSV SLV SDV */
        u32 cnt = 2u << (op - 1);
        for (u32 k = 0; k < cnt; k++) DM(addr + k) = vget8(v, (e + k) & 15);
        break;
    }
    case 4: {                                                   /* SQV */
        if (e == 0 && (addr & 15) == 0) {
            for (int k = 0; k < 8; k++) {
                DM(addr + 2 * k) = (u8)(v[k] >> 8);
                DM(addr + 2 * k + 1) = (u8)v[k];
            }
        } else {
            u32 cnt = 16 - (addr & 15);
            for (u32 k = 0; k < cnt; k++) DM(addr + k) = vget8(v, (e + k) & 15);
        }
        break;
    }
    case 5: {                                                   /* SRV */
        u32 ofs = addr & 15, blk = addr & ~15u;
        for (u32 k = 0; k < ofs; k++) DM(blk + k) = vget8(v, (k + 16 - ofs + e) & 15);
        break;
    }
    case 6:                                                     /* SPV */
        for (u32 k = 0; k < 8; k++) {
            u32 o = (e + k) & 15;
            DM(addr + k) = o < 8 ? (u8)(v[o] >> 8) : (u8)(v[o & 7] >> 7);
        }
        break;
    case 7:                                                     /* SUV */
        for (u32 k = 0; k < 8; k++) {
            u32 o = (e + k) & 15;
            DM(addr + k) = o < 8 ? (u8)(v[o] >> 7) : (u8)(v[o & 7] >> 8);
        }
        break;
    case 8:                                                     /* SHV */
        for (u32 k = 0; k < 8; k++) {
            u32 b0 = vget8(v, (e + 2 * k) & 15), b1 = vget8(v, (e + 2 * k + 1) & 15);
            DM(b8 + ((idx + 2 * k) & 15)) = (u8)((b0 << 1) | (b1 >> 7));
        }
        break;
    case 9: {                                                   /* SFV */
        u32 start = e >> 1, p = idx;
        for (u32 k = start; k < start + 4; k++) {
            DM(b8 + (p & 15)) = (u8)(v[k & 7] >> 7);
            p += 4;
        }
        break;
    }
    case 10:                                                    /* SWV */
        for (u32 k = 0; k < 16; k++) DM(b8 + ((idx + k) & 15)) = vget8(v, (e + k) & 15);
        break;
    case 11: {                                                  /* STV */
        u32 start = vt & ~7u;
        u32 element = 16 - (e & ~1u);
        u32 bse = idx - (e & ~1u);
        for (u32 k = 0; k < 8; k++) {
            const u16 *sv = r->vr[start + k];
            DM(b8 + (bse & 15)) = vget8(sv, element & 15);
            bse++; element++;
            DM(b8 + (bse & 15)) = vget8(sv, element & 15);
            bse++; element++;
        }
        break;
    }
    }
}

/* ── vector computational ops ── */

static inline s64 sext48(s64 v) { return (s64)((u64)v << 16) >> 16; }
static inline u16 clamp_s(s64 v) { return (u16)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
/* the "low" clamp used by VMUDN/VMADN/VMUDL/VMADL: acc_l unless the accumulator overflowed
 * a signed 32-bit (acc_h:acc_m) range */
static inline u16 clamp_lo(s64 acc) {
    s64 m = acc >> 16;
    if (m >= -32768 && m <= 32767) return (u16)acc;
    return m < 0 ? 0 : 0xFFFF;
}
static inline u16 clamp_u(s64 acc) {
    s64 m = acc >> 16;
    return m < 0 ? 0 : m > 0x7FFF ? 0xFFFF : (u16)m;
}

static u32 rcp_calc(s32 input, int rsq) {
    s32 mask = input >> 31;
    s32 data = input ^ mask;
    if (input > -32768) data -= mask;
    if (data == 0) return 0x7FFFFFFFu;
    if (input == -32768) return 0xFFFF0000u;
    u32 shift = (u32)__builtin_clz((u32)data);
    u32 index = (((u32)data << shift) & 0x7FC00000u) >> 22;
    u32 result;
    if (rsq) {
        result = rsq_tab[(index & 0x1FE) | (shift & 1)];
        result = (0x10000u | result) << 14;
        result >>= (31 - shift) >> 1;
    } else {
        result = rcp_tab[index];
        result = (0x10000u | result) << 14;
        result >>= 31 - shift;
    }
    return result ^ (u32)mask;
}

static void vec_op(rsp *r, u32 i) {
    u32 funct = i & 63, e = (i >> 21) & 15, vt = (i >> 16) & 31, vsr = (i >> 11) & 31,
        vdr = (i >> 6) & 31;
    const u16 *S = r->vr[vsr];
    u16 T[8], res[8];
    if (e < 2) memcpy(T, r->vr[vt], 16);
    else for (int k = 0; k < 8; k++) T[k] = r->vr[vt][bcast[e][k]];
    s64 *acc = r->acc;

#define L for (int k = 0; k < 8; k++)
#define SS ((s32)(s16)S[k])
#define TS ((s32)(s16)T[k])
#define SU ((u32)S[k])
#define TU ((u32)T[k])
#define SETL L acc[k] = (acc[k] & ~(s64)0xFFFF) | res[k]

    switch (funct) {
    case 0x00: L { s64 p = (s64)SS * TS * 2 + 0x8000; acc[k] = p; res[k] = clamp_s(p >> 16); } break;
    case 0x01: L { s64 p = (s64)SS * TS * 2 + 0x8000; acc[k] = p; res[k] = clamp_u(p); } break;
    case 0x02: L {                                                       /* VRNDP */
        s64 p = TS; if (vsr & 1) p *= 65536;
        if (acc[k] >= 0) acc[k] = sext48(acc[k] + p);
        res[k] = clamp_s(acc[k] >> 16);
    } break;
    case 0x0A: L {                                                       /* VRNDN */
        s64 p = TS; if (vsr & 1) p *= 65536;
        if (acc[k] < 0) acc[k] = sext48(acc[k] + p);
        res[k] = clamp_s(acc[k] >> 16);
    } break;
    case 0x03: L {                                                       /* VMULQ */
        s32 p = SS * TS; if (p < 0) p += 31;
        acc[k] = (s64)p * 65536;
        res[k] = clamp_s(p >> 1) & 0xFFF0;
    } break;
    case 0x04: L { u32 p = SU * TU; acc[k] = p >> 16; res[k] = clamp_lo(acc[k]); } break;
    case 0x05: L { s64 p = (s64)SS * (s64)TU; acc[k] = p; res[k] = clamp_s(p >> 16); } break;
    case 0x06: L { s64 p = (s64)SU * (s64)TS; acc[k] = p; res[k] = clamp_lo(p); } break;
    case 0x07: L { s64 p = (s64)SS * TS; acc[k] = p * 65536; res[k] = clamp_s(p); } break;
    case 0x08: L { acc[k] = sext48(acc[k] + (s64)SS * TS * 2); res[k] = clamp_s(acc[k] >> 16); } break;
    case 0x09: L { acc[k] = sext48(acc[k] + (s64)SS * TS * 2); res[k] = clamp_u(acc[k]); } break;
    case 0x0B: L {                                                       /* VMACQ */
        s32 p = (s32)(acc[k] >> 16);
        if (p < 0 && !(p & 0x20)) p += 32;
        else if (p >= 32 && !(p & 0x20)) p -= 32;
        acc[k] = sext48(((s64)p << 16) | (acc[k] & 0xFFFF));
        res[k] = clamp_s(p >> 1) & 0xFFF0;
    } break;
    case 0x0C: L { acc[k] = sext48(acc[k] + (s64)((SU * TU) >> 16)); res[k] = clamp_lo(acc[k]); } break;
    case 0x0D: L { acc[k] = sext48(acc[k] + (s64)SS * (s64)TU); res[k] = clamp_s(acc[k] >> 16); } break;
    case 0x0E: L { acc[k] = sext48(acc[k] + (s64)SU * (s64)TS); res[k] = clamp_lo(acc[k]); } break;
    case 0x0F: L { acc[k] = sext48(acc[k] + (s64)SS * TS * 65536); res[k] = clamp_s(acc[k] >> 16); } break;
    case 0x10: {                                                         /* VADD */
        L { s32 v = SS + TS + ((r->vco >> k) & 1); res[k] = (u16)v; T[k] = clamp_s(v); }
        SETL; memcpy(res, T, 16); r->vco = 0;
    } break;
    case 0x11: {                                                         /* VSUB */
        L { s32 v = SS - TS - ((r->vco >> k) & 1); res[k] = (u16)v; T[k] = clamp_s(v); }
        SETL; memcpy(res, T, 16); r->vco = 0;
    } break;
    case 0x13: {                                                         /* VABS */
        L {
            s32 v = SS < 0 ? -TS : SS == 0 ? 0 : TS;
            res[k] = (u16)v; T[k] = clamp_s(v);
        }
        SETL; memcpy(res, T, 16);
    } break;
    case 0x14: {                                                         /* VADDC */
        u16 co = 0;
        L { u32 v = SU + TU; res[k] = (u16)v; co |= (u16)(((v >> 16) & 1) << k); }
        SETL; r->vco = co;
    } break;
    case 0x15: {                                                         /* VSUBC */
        u16 co = 0;
        L { s32 v = (s32)SU - (s32)TU; res[k] = (u16)v; co |= (u16)((v < 0) << k) | (u16)((v != 0) << (k + 8)); }
        SETL; r->vco = co;
    } break;
    case 0x1D: {                                                         /* VSAR */
        for (int k = 0; k < 8; k++) {
            s64 a = acc[k];
            res[k] = e == 8 ? (u16)(a >> 32) : e == 9 ? (u16)(a >> 16) : e == 10 ? (u16)a : 0;
        }
    } break;
    case 0x20: case 0x21: case 0x22: case 0x23: {                        /* VLT VEQ VNE VGE */
        u16 cc = 0;
        L {
            int eq = S[k] == T[k], ne = (r->vco >> (k + 8)) & 1, co = (r->vco >> k) & 1, c;
            if (funct == 0x20) c = (SS < TS) || (eq && ne && co);
            else if (funct == 0x21) c = eq && !ne;
            else if (funct == 0x22) c = !eq || ne;
            else c = (SS > TS) || (eq && !(ne && co));
            cc |= (u16)(c << k);
            res[k] = c ? S[k] : T[k];
        }
        SETL; r->vcc = cc; r->vco = 0;
    } break;
    case 0x24: {                                                         /* VCL */
        u16 le_m = r->vcc & 0xFF, ge_m = r->vcc >> 8;
        L {
            int carry = (r->vco >> k) & 1, ne = (r->vco >> (k + 8)) & 1;
            int ce = (r->vce >> k) & 1, le = (le_m >> k) & 1, ge = (ge_m >> k) & 1;
            if (carry) {
                if (!ne) {
                    u32 sum = SU + TU;
                    int lz = (sum & 0xFFFF) == 0, uz = (sum >> 16) == 0;
                    le = ce ? (lz | uz) : (lz & uz);
                }
                res[k] = le ? (u16)(-TS) : S[k];
            } else {
                if (!ne) ge = SU >= TU;
                res[k] = ge ? T[k] : S[k];
            }
            le_m = (u16)((le_m & ~(1 << k)) | (le << k));
            ge_m = (u16)((ge_m & ~(1 << k)) | (ge << k));
        }
        SETL; r->vcc = (u16)(le_m | (ge_m << 8)); r->vco = 0; r->vce = 0;
    } break;
    case 0x25: {                                                         /* VCH */
        u16 co = 0, ne_m = 0, le_m = 0, ge_m = 0, ce_m = 0;
        L {
            s32 s = SS, t = TS;
            int carry = (s ^ t) < 0, ne, ce, le, ge;
            if (carry) {
                s32 sum = s + t;
                ne = sum != 0; ce = sum == -1; le = sum <= 0; ge = t < 0;
                res[k] = le ? (u16)(-t) : S[k];
            } else {
                s32 diff = s - t;
                ne = diff != 0; ce = 0; le = t < 0; ge = diff >= 0;
                res[k] = ge ? T[k] : S[k];
            }
            co |= (u16)(carry << k); ne_m |= (u16)(ne << k); ce_m |= (u16)(ce << k);
            le_m |= (u16)(le << k); ge_m |= (u16)(ge << k);
        }
        SETL; r->vco = (u16)(co | (ne_m << 8)); r->vcc = (u16)(le_m | (ge_m << 8)); r->vce = ce_m;
    } break;
    case 0x26: {                                                         /* VCR */
        u16 le_m = 0, ge_m = 0;
        L {
            s32 s = SS, t = TS;
            int le, ge;
            if ((s ^ t) < 0) {
                ge = t < 0; le = (s + t + 1) <= 0;
                res[k] = le ? (u16)~T[k] : S[k];
            } else {
                le = t < 0; ge = (s - t) >= 0;
                res[k] = ge ? T[k] : S[k];
            }
            le_m |= (u16)(le << k); ge_m |= (u16)(ge << k);
        }
        SETL; r->vcc = (u16)(le_m | (ge_m << 8)); r->vco = 0; r->vce = 0;
    } break;
    case 0x27: L { res[k] = ((r->vcc >> k) & 1) ? S[k] : T[k]; } SETL; break;
    case 0x28: L res[k] = S[k] & T[k]; SETL; break;
    case 0x29: L res[k] = (u16)~(S[k] & T[k]); SETL; break;
    case 0x2A: L res[k] = S[k] | T[k]; SETL; break;
    case 0x2B: L res[k] = (u16)~(S[k] | T[k]); SETL; break;
    case 0x2C: L res[k] = S[k] ^ T[k]; SETL; break;
    case 0x2D: L res[k] = (u16)~(S[k] ^ T[k]); SETL; break;
    case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: {
        /* VRCP VRCPL VRCPH VMOV VRSQ VRSQL VRSQH: one lane of vd (index vs field) */
        u32 de = vsr & 7;
        memcpy(res, r->vr[vdr], 16);
        s32 in = (s16)T[de];
        switch (funct) {
        case 0x30: case 0x31: case 0x34: case 0x35: {
            if ((funct == 0x31 || funct == 0x35) && r->div_dp) in = (s32)((u32)r->div_in << 16 | T[de]);
            u32 out = rcp_calc(in, funct >= 0x34);
            r->div_dp = 0;
            r->div_out = (u16)(out >> 16);
            res[de] = (u16)out;
        } break;
        case 0x32: case 0x36:
            r->div_in = T[de]; r->div_dp = 1; res[de] = r->div_out; break;
        default: res[de] = T[de]; break;
        }
        L acc[k] = (acc[k] & ~(s64)0xFFFF) | T[k];
    } break;
    default:                                                             /* VNOP and unused */
        return;
    }
    memcpy(r->vr[vdr], res, 16);
#undef L
}

/* ── the scalar core ── */

static u32 cop0_read(n64 *n, u32 reg) {
    if (reg < 8) return rsp_reg_read(n, 0x04040000u + reg * 4);
    if (reg < 16) return rdp_reg_read(n, 0x04100000u + (reg - 8) * 4);
    return 0;
}
static void cop0_write(n64 *n, u32 reg, u32 v) {
    if (reg < 8) rsp_reg_write(n, 0x04040000u + reg * 4, v);
    else if (reg < 16) rdp_reg_write(n, 0x04100000u + (reg - 8) * 4, v);
}

static void step(n64 *n) {
    rsp *r = &n->sp;
    u32 cur = r->pc;
    u32 i = be32(r->imem + cur);
    r->pc = r->npc;
    r->npc = (r->npc + 4) & 0xFFC;

    u32 rs = (i >> 21) & 31, rt = (i >> 16) & 31, rd = (i >> 11) & 31, sa = (i >> 6) & 31;
    s32 simm = (s16)i;
    u32 imm = i & 0xFFFF;
    u32 *g = r->gpr;
    u32 a, b;
#define BR(c) do { if (c) r->npc = (cur + 4 + ((u32)simm << 2)) & 0xFFC; } while (0)
#define W(reg, val) do { u32 w_ = (val); if (reg) g[reg] = w_; } while (0)

    switch (i >> 26) {
    case 0x00:
        a = g[rs]; b = g[rt];
        switch (i & 63) {
        case 0x00: W(rd, b << sa); break;
        case 0x02: W(rd, b >> sa); break;
        case 0x03: W(rd, (u32)((s32)b >> sa)); break;
        case 0x04: W(rd, b << (a & 31)); break;
        case 0x06: W(rd, b >> (a & 31)); break;
        case 0x07: W(rd, (u32)((s32)b >> (a & 31))); break;
        case 0x08: r->npc = a & 0xFFC; break;
        case 0x09: r->npc = a & 0xFFC; W(rd, (cur + 8) & 0xFFC); break;
        case 0x0D:
            r->status |= ST_HALT | ST_BROKE;
            if (r->status & ST_INTBREAK) n64_irq_raise(n, MI_INTR_SP);
            break;
        case 0x20: case 0x21: W(rd, a + b); break;
        case 0x22: case 0x23: W(rd, a - b); break;
        case 0x24: W(rd, a & b); break;
        case 0x25: W(rd, a | b); break;
        case 0x26: W(rd, a ^ b); break;
        case 0x27: W(rd, ~(a | b)); break;
        case 0x2A: W(rd, (s32)a < (s32)b); break;
        case 0x2B: W(rd, a < b); break;
        default: break;
        }
        break;
    case 0x01:
        a = g[rs];
        switch (rt) {
        case 0x00: BR((s32)a < 0); break;
        case 0x01: BR((s32)a >= 0); break;
        case 0x10: g[31] = (cur + 8) & 0xFFC; BR((s32)a < 0); break;
        case 0x11: g[31] = (cur + 8) & 0xFFC; BR((s32)a >= 0); break;
        default: break;
        }
        break;
    case 0x02: r->npc = (i << 2) & 0xFFC; break;
    case 0x03: r->npc = (i << 2) & 0xFFC; g[31] = (cur + 8) & 0xFFC; break;
    case 0x04: BR(g[rs] == g[rt]); break;
    case 0x05: BR(g[rs] != g[rt]); break;
    case 0x06: BR((s32)g[rs] <= 0); break;
    case 0x07: BR((s32)g[rs] > 0); break;
    case 0x08: case 0x09: W(rt, g[rs] + (u32)simm); break;
    case 0x0A: W(rt, (s32)g[rs] < simm); break;
    case 0x0B: W(rt, g[rs] < (u32)simm); break;
    case 0x0C: W(rt, g[rs] & imm); break;
    case 0x0D: W(rt, g[rs] | imm); break;
    case 0x0E: W(rt, g[rs] ^ imm); break;
    case 0x0F: W(rt, imm << 16); break;
    case 0x10:
        if (rs == 0) W(rt, cop0_read(n, rd));
        else if (rs == 4) cop0_write(n, rd, g[rt]);
        break;
    case 0x12:
        if (i & 0x02000000u) { vec_op(r, i); break; }
        {
            u32 e = (i >> 7) & 15;
            switch (rs) {
            case 0: {                                           /* MFC2 */
                const u16 *v = r->vr[rd];
                W(rt, (u32)(s32)(s16)(vget8(v, e) << 8 | vget8(v, (e + 1) & 15)));
                break;
            }
            case 2: {                                           /* CFC2 */
                u32 c = rd & 3;
                W(rt, c == 0 ? (u32)(s32)(s16)r->vco : c == 1 ? (u32)(s32)(s16)r->vcc
                                                              : (u32)(r->vce & 0xFF));
                break;
            }
            case 4: {                                           /* MTC2 */
                u16 *v = r->vr[rd];
                u32 x = g[rt];
                vset8(v, e, (u8)(x >> 8));
                if (e != 15) vset8(v, e + 1, (u8)x);
                break;
            }
            case 6: {                                           /* CTC2 */
                u32 c = rd & 3, x = g[rt];
                if (c == 0) r->vco = (u16)x;
                else if (c == 1) r->vcc = (u16)x;
                else r->vce = (u16)(x & 0xFF);
                break;
            }
            default: break;
            }
        }
        break;
    case 0x20: W(rt, (u32)(s32)(s8)DM(g[rs] + (u32)simm)); break;
    case 0x21: W(rt, (u32)(s32)(s16)dm_r16(r, g[rs] + (u32)simm)); break;
    case 0x23: case 0x27: W(rt, dm_r32(r, g[rs] + (u32)simm)); break;
    case 0x24: W(rt, DM(g[rs] + (u32)simm)); break;
    case 0x25: W(rt, dm_r16(r, g[rs] + (u32)simm)); break;
    case 0x28: DM(g[rs] + (u32)simm) = (u8)g[rt]; break;
    case 0x29: dm_w16(r, g[rs] + (u32)simm, g[rt]); break;
    case 0x2B: dm_w32(r, g[rs] + (u32)simm, g[rt]); break;
    case 0x32: vec_load(r, i); break;
    case 0x3A: vec_store(r, i); break;
    default: break;
    }
#undef BR
#undef W
}

void rsp_run(n64 *n, int cycles) {
    rsp *r = &n->sp;
    while (cycles > 0 && !(r->status & ST_HALT)) {
        step(n);
        cycles--;
        if (r->status & ST_SSTEP) r->status |= ST_HALT;
    }
}
