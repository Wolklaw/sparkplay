/* Differential test of the ARM11 JIT: two CPUs with the same memory and registers run the
 * same random code, one compiled and one interpreted, and must end up the same after every
 * slice: registers, flags, VFP, memory, every hook call, and the instruction count.
 *
 *   build/n3ds_jit [rounds] [seed] [first round]     (default 20000 rounds)
 *
 * The code is random with a bias toward what the JIT compiles itself (data processing,
 * loads and stores, block transfers, multiplies, branches) and toward addresses that land
 * in mapped memory, a read-only page, unmapped memory (the hooks) and page ends. */
#include "n3ds/arm11.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CODE_VA 0x00100000u
#define CODE_PAGES 4
#define DATA_VA 0x08000000u
#define DATA_PAGES 8
#define RO_PAGE 5   /* data page that reads but does not write */

typedef struct {
    arm11 cpu;
    u8 **pt, **wpt;
    u8 code[CODE_PAGES][4096];
    u8 data[DATA_PAGES][4096];
    u64 reads, writes, svcs, undefs, bkpts;
    u64 log;   /* a running hash of every hook call */
} machine;

static u64 rng;
static u32 rnd(void) {
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (u32)(rng >> 16);
}
static u32 rndn(u32 n) { return rnd() % n; }

static void mix(machine *m, u64 v) { m->log = (m->log ^ v) * 0x100000001B3ull; }

static u32 h_read(void *user, u32 a, int bytes) {
    machine *m = user;
    m->reads++;
    mix(m, (u64)a << 8 | (u64)bytes);
    u32 v = (a * 0x9E3779B1u) ^ (a >> 7) ^ 0xA5A5A5A5u;
    return bytes == 4 ? v : bytes == 2 ? v & 0xFFFF : v & 0xFF;
}

static u8 *data_page(machine *m, u32 a) {
    u32 i = (a - DATA_VA) >> 12;
    return a >= DATA_VA && i < DATA_PAGES && i != RO_PAGE ? m->data[i] : NULL;
}

static void h_write(void *user, u32 a, u32 v, int bytes) {
    machine *m = user;
    /* a writable page the JIT protected because it compiled code from it: lift it and
     * write, the way n3ds.c does, so it looks like any other write */
    if (arm11_code_written(&m->cpu, a)) {
        u8 *h = data_page(m, a);
        if (h) {
            m->wpt[a >> 12] = h;
            memcpy(h + (a & 0xFFF), &v, (size_t)bytes);
            return;
        }
    }
    m->writes++;
    mix(m, (u64)a << 32 | v);
    mix(m, (u64)bytes);
}

static void h_svc(void *user, arm11 *c, u32 imm) {
    machine *m = user;
    m->svcs++;
    mix(m, imm ^ (u64)c->r[0] << 24 ^ c->ticks << 40);
    c->r[0] ^= imm * 0x01000193u;
    if (imm & 1) c->stop = 1;
}

static void h_undef(void *user, arm11 *c, u32 addr, u32 op) {
    machine *m = user;
    m->undefs++;
    mix(m, (u64)addr << 32 | op);
    mix(m, c->ticks);
}

static void h_bkpt(void *user, arm11 *c, u32 addr) {
    machine *m = user;
    m->bkpts++;
    mix(m, addr ^ c->ticks);
    c->stop = 1;
}

static const arm11_hooks hooks = {h_read, h_write, h_svc, h_undef, h_bkpt};

static machine *machine_new(int jit) {
    machine *m = calloc(1, sizeof *m);
    m->pt = calloc(ARM_PAGES, sizeof *m->pt);
    m->wpt = calloc(ARM_PAGES, sizeof *m->wpt);
    if (!m->pt || !m->wpt) {
        fprintf(stderr, "out of memory\n");
        exit(2);
    }
    for (int i = 0; i < CODE_PAGES; i++) m->pt[(CODE_VA >> 12) + i] = m->code[i];
    for (int i = 0; i < DATA_PAGES; i++) {
        m->pt[(DATA_VA >> 12) + i] = m->data[i];
        if (i != RO_PAGE) m->wpt[(DATA_VA >> 12) + i] = m->data[i];
    }
    arm11_init(&m->cpu, m->pt, &hooks, m);
    m->cpu.wpt = m->wpt;
    if (arm11_set_jit(&m->cpu, jit) != (jit != 0)) {
        fprintf(stderr, "the JIT is not available on this host\n");
        exit(2);
    }
    return m;
}

/* ── random code ── */

static u32 rcond(void) {
    u32 r = rndn(10);
    return r < 6 ? 0xE : rndn(15);
}

static u32 rreg(void) {
    u32 r = rndn(20);
    return r < 13 ? r : r < 16 ? 13 + (r - 13) : rndn(16);   /* sometimes sp, lr, pc */
}

static u32 rbase(void) {   /* base registers: mostly r0-r7, which hold addresses */
    return rndn(8) ? rndn(8) : rndn(16);
}

/* VFP: data processing, compares and conversions, loads and stores, register moves.
 * Doubles mostly keep D/N/M clear (set, they are undefined). */
static u32 gen_vfp(void) {
    u32 k = rndn(100), dbl = rndn(2);
    u32 D = dbl && rndn(8) ? 0 : rndn(2), N = dbl && rndn(8) ? 0 : rndn(2);
    u32 M = dbl && rndn(8) ? 0 : rndn(2);
    u32 regs = D << 22 | rndn(16) << 12 | dbl << 8 | M << 5 | rndn(16);
    if (k < 35) {   /* FMAC .. FDIV, and now and then the undefined ones above */
        u32 opc = rndn(16) ? rndn(9) : rndn(16);
        return 0x0E000A00u | (opc & 8) << 20 | (opc & 6) << 19 | (opc & 1) << 6 | N << 7 |
               rndn(16) << 16 | regs;
    }
    if (k < 60) {   /* FCPY FABS FNEG FSQRT, compares, conversions */
        static const u32 ext[] = {0, 1, 2, 3, 8, 9, 10, 11, 15, 16, 17, 24, 25, 26, 27};
        u32 e = rndn(24) ? ext[rndn(sizeof ext / sizeof *ext)] : rndn(32);
        return 0x0EB00A40u | (e >> 1) << 16 | (e & 1) << 7 | regs;
    }
    if (k < 78) {   /* FLDS/FSTS/FLDD/FSTD and FLDM/FSTM */
        u32 L = rndn(2), rn = rndn(10) ? rbase() : rndn(3) ? 13 : 15, P, U, W, imm;
        u32 f = rndn(5);
        if (f < 3) {
            P = 1, W = 0, U = rndn(2), imm = rndn(4) ? rndn(16) : rndn(256);
        } else {
            static const u32 puw[3][3] = {{0, 1, 0}, {0, 1, 1}, {1, 0, 1}};
            u32 m = rndn(8) ? rndn(3) : rndn(2);
            P = puw[m][0], U = puw[m][1], W = puw[m][2];
            imm = rndn(10) ? (1 + rndn(8)) << dbl : rndn(256);
            if (rndn(10) == 0) P = U = rndn(2);   /* undefined */
        }
        return 0x0C000A00u | P << 24 | U << 23 | D << 22 | W << 21 | L << 20 | rn << 16 |
               rndn(16) << 12 | dbl << 8 | imm;
    }
    if (k < 86) {   /* FMDRR/FMRRD, FMSRR/FMRRS */
        u32 rt = rndn(16) ? rreg() : 15, rt2 = rreg();
        return 0x0C400A10u | rndn(2) << 20 | rt2 << 16 | rt << 12 | dbl << 8 |
               (rndn(16) ? 0 : rndn(16)) << 4 | M << 5 | rndn(16);
    }
    if (k < 96) {   /* FMSR/FMRS, FMDLR/FMRDL/FMDHR/FMRDH */
        u32 opc = dbl ? rndn(2) : rndn(8) ? 0 : rndn(8);
        return 0x0E000A10u | opc << 21 | rndn(2) << 20 | rndn(16) << 16 | rreg() << 12 |
               dbl << 8 | N << 7;
    }
    /* FMRX FPSCR, FMSTAT, FMXR FPSCR and FPEXC (which change the rounding, the length,
     * whether the VFP is on), the other system registers */
    u32 r = rndn(8);
    if (r < 3) return 0x0EF10A10u | rreg() << 12;
    if (r < 5) return 0x0EF1FA10u;
    if (r < 7) return 0x0EE10A10u | rreg() << 12;
    if (rndn(2)) return 0x0EE80A10u | rreg() << 12;
    return 0x0EE00A10u | rndn(2) << 20 | rndn(16) << 16 | rreg() << 12;
}

static u32 gen_arm(u32 here, u32 code_end) {
    u32 k = rndn(160), c = rcond() << 28;
    if (k < 28) {   /* data processing, immediate or shifted register */
        u32 opc = rndn(16), s = (opc >= 8 && opc <= 11) ? 1 : rndn(2);
        u32 rd = rndn(12) ? rndn(15) : 15;
        u32 op = c | opc << 21 | s << 20 | rreg() << 16 | rd << 12;
        if (rndn(2)) return op | 1u << 25 | rndn(16) << 8 | rndn(256);
        if (rndn(3) == 0) return op | rreg() << 8 | rndn(4) << 5 | 1u << 4 | rreg();
        return op | rndn(32) << 7 | rndn(4) << 5 | rreg();
    }
    if (k < 46) {   /* LDR/STR/LDRB/STRB */
        u32 P = rndn(4) != 0, U = rndn(2), B = rndn(3) == 0, W = rndn(4) == 0, L = rndn(2);
        u32 rd = rndn(16) ? rndn(15) : 15, rn = rndn(10) ? rbase() : 15;
        u32 op = c | 1u << 26 | P << 24 | U << 23 | B << 22 | W << 21 | L << 20 | rn << 16 |
                 rd << 12;
        if (rndn(3)) {
            u32 off = rndn(4) ? rndn(64) : rndn(4096);
            return op | off;
        }
        return op | 1u << 25 | rndn(32) << 7 | rndn(4) << 5 | rndn(8);
    }
    if (k < 56) {   /* halfwords, signed, doublewords */
        u32 P = rndn(4) != 0, U = rndn(2), I = rndn(3) != 0, W = rndn(4) == 0, L = rndn(2);
        u32 sh = 1 + rndn(3), rd = rndn(16) ? rndn(14) : rndn(16), rn = rbase();
        u32 op = c | P << 24 | U << 23 | I << 22 | W << 21 | L << 20 | rn << 16 | rd << 12 |
                 1u << 7 | sh << 5 | 1u << 4;
        if (I) {
            u32 off = rndn(4) ? rndn(32) : rndn(256);
            return op | (off & 0xF0) << 4 | (off & 15);
        }
        return op | rndn(8);
    }
    if (k < 66) {   /* LDM/STM */
        u32 P = rndn(2), U = rndn(2), W = rndn(2), L = rndn(2), rn = rndn(12) ? rbase() : 13;
        u32 list = rndn(4) ? rnd() & 0x7FFF & rnd() : rnd() & 0xFFFF;
        if (L && rndn(8) == 0) list |= 0x8000;
        if (!list) list = 1u << rndn(15);
        return c | 4u << 25 | P << 24 | U << 23 | W << 21 | L << 20 | rn << 16 | list;
    }
    if (k < 72) {   /* multiplies */
        u32 sub = rndn(2) ? rndn(2) : 4 + rndn(4), S = rndn(6) == 0;
        return c | sub << 21 | S << 20 | rndn(15) << 16 | rndn(15) << 12 | rndn(15) << 8 | 9u << 4 |
               rndn(15);
    }
    if (k < 80) {   /* B/BL within the code */
        s32 d = (s32)rndn(64) - 24;
        u32 to = here + 8 + (u32)(d * 4);
        if (to < CODE_VA || to >= code_end) d = 1;
        return c | 5u << 25 | (rndn(4) == 0) << 24 | ((u32)d & 0xFFFFFF);
    }
    if (k < 84) {   /* BX/BLX to a register */
        return c | 0x012FFF10u | (rndn(2) ? 0x20 : 0) | rndn(16);
    }
    if (k < 87) return c | 0x0F000000u | rndn(8);   /* SVC */
    if (k < 89) {   /* LDREX/STREX/CLREX: they share the monitor with stores */
        u32 r = rndn(3), rn = rbase();
        if (r == 0) return c | 0x01900F9Fu | rn << 16 | rndn(13) << 12;
        if (r == 1) return c | 0x01800F90u | rn << 16 | rndn(13) << 12 | rndn(13);
        return 0xF57FF01Fu;
    }
    if (k < 95) {   /* every exclusive: word, double, byte, half */
        u32 kind = rndn(4), rn = rndn(3), L = rndn(2);
        u32 r1 = kind == 1 ? rndn(7) * 2 : rndn(13), r2 = rndn(13);
        if (rndn(16) == 0) { r1 = rndn(16); rn = rndn(16); }
        if (L) return c | 0x01900F9Fu | kind << 21 | rn << 16 | r1 << 12;
        return c | 0x01800F90u | kind << 21 | rn << 16 | r2 << 12 | r1;
    }
    if (k < 98) {   /* CP15: the thread pointers, the barriers, some others */
        u32 r = rndn(4), L = rndn(2), rd = rreg();
        if (r < 2) return c | 0x0E0D0F10u | L << 20 | rd << 12 | (2 + rndn(2)) << 5;
        if (r == 2) {
            static const u32 bar[3] = {0x0E070F95u, 0x0E070F9Au, 0x0E070FBAu};
            return c | bar[rndn(3)] | rd << 12;
        }
        return c | 0x0E000F10u | rndn(8) << 21 | L << 20 | rndn(16) << 16 | rd << 12 |
               rndn(8) << 5 | rndn(16);
    }
    if (k < 102) {   /* MSR immediate, hints */
        if (rndn(2)) return c | 0x0320F000u | rndn(6);
        return c | 0x0320F000u | rndn(2) << 22 | rndn(16) << 16 | rndn(16) << 8 | rndn(256);
    }
    if (k < 106) {   /* MRS, MSR register, CLZ */
        u32 r = rndn(3);
        if (r == 0) return c | 0x010F0000u | rndn(2) << 22 | rreg() << 12;
        if (r == 1) return c | 0x0120F000u | rndn(2) << 22 | rndn(16) << 16 | rreg();
        return c | 0x016F0F10u | rreg() << 12 | rreg();
    }
    if (k < 110) {   /* SMLAxy, SMLAWy, SMULWy, SMLALxy, SMULxy */
        return c | 0x01000080u | rndn(4) << 21 | rreg() << 16 | rreg() << 12 | rreg() << 8 |
               rndn(4) << 5 | rreg();
    }
    if (k < 118) {   /* parallel add/subtract */
        return c | 0x06000F10u | rndn(8) << 20 | rreg() << 16 | rreg() << 12 | rndn(8) << 5 |
               rreg();
    }
    if (k < 126) {   /* PKH, SSAT, USAT, SEL, extends, REV */
        u32 r = rndn(4), rd = rreg(), rm = rreg();
        if (r == 0)   /* PKH, SSAT, USAT */
            return c | 0x06800010u | (rndn(2) ? 0 : 2 + rndn(6)) << 20 | rndn(16) << 16 |
                   rd << 12 | rndn(32) << 7 | rndn(2) << 6 | rm;
        if (r == 1) {   /* extends, with or without the add */
            static const u32 ext[6] = {0x0, 0x2, 0x3, 0x4, 0x6, 0x7};
            return c | 0x06800070u | ext[rndn(6)] << 20 | (rndn(3) ? rreg() : 15) << 16 |
                   rd << 12 | rndn(4) << 10 | rm;
        }
        if (r == 2) {   /* REV, REV16, REVSH, SEL */
            static const u32 f[4] = {0x06BF0F30u, 0x06BF0FB0u, 0x06FF0FB0u, 0x06800FB0u};
            u32 i = rndn(4);
            return c | f[i] | (i == 3 ? rreg() << 16 : 0) | rd << 12 | rm;
        }
        return c | 0x06800010u | rndn(8) << 20 | (rnd() & 0x000FFFE0u) | rm;
    }
    if (k < 128) {   /* PLD */
        if (rndn(2)) return 0xF550F000u | rndn(2) << 23 | rbase() << 16 | rndn(4096);
        return 0xF750F000u | rndn(2) << 23 | rbase() << 16 | rndn(32) << 7 | rndn(4) << 5 |
               rndn(2) << 4 | rreg();
    }
    if (k < 155) return c | gen_vfp();
    return rnd();
}

static u16 gen_thumb(void) {
    u32 k = rndn(100);
    if (k < 15) return (u16)(0x6000 | rndn(0x2000));          /* LDR/STR imm */
    if (k < 25) return (u16)(0x5000 | rndn(0x1000));          /* LDR/STR reg */
    if (k < 35) return (u16)(0x0000 | rndn(0x2000));          /* shifts, add/sub */
    if (k < 45) return (u16)(0x2000 | rndn(0x2000));          /* imm8 ops */
    if (k < 55) return (u16)(0x4000 | rndn(0x400));           /* ALU */
    if (k < 60) return (u16)(0xB400 | rndn(0x200));           /* PUSH */
    if (k < 63) return (u16)(0xBC00 | rndn(0x200));           /* POP */
    if (k < 68) return (u16)(0xD000 | rndn(14) << 8 | ((rndn(32) - 12) & 0xFF));
    if (k < 72) return (u16)(0xE000 | ((rndn(48) - 16) & 0x7FF));
    if (k < 76) return (u16)(0x4700 | rndn(16) << 3);         /* BX/BLX */
    if (k < 80) return (u16)(0x8000 | rndn(0x2000));          /* halfwords, sp loads */
    if (k < 84) return (u16)(0xC000 | rndn(0x1000));          /* LDMIA/STMIA */
    return (u16)rnd();
}

/* Values that find the edges: zeros, denormals, the smallest normal and its neighbours,
 * infinities, quiet and signalling NaNs, the integer limits, small integers, the largest
 * finite, values whose products underflow or overflow */
static int near_tiny;   /* this round: values whose results land around the smallest normal */

static u32 fp_single(void) {
    static const u32 t[] = {0x00800000u, 0x80800000u, 0x3F7FFFFFu, 0x3F800001u, 0x007FFFFFu,
        0x3F000000u, 0x00800001u, 0x3F800000u, 0x00FFFFFFu, 0x3EFFFFFFu};
    if (near_tiny && rndn(4)) return t[rndn(sizeof t / sizeof *t)];
    static const u32 v[] = {0, 0x80000000u, 1, 0x807FFFFFu, 0x007FFFFFu, 0x00800000u,
        0x80800000u, 0x00800001u, 0x00400000u, 0x3F800000u, 0xBF800000u, 0x3F000000u,
        0x3FC00000u, 0x40400000u, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFC00001u,
        0x7F800001u, 0xFFA00000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x4F000000u, 0xCF000000u,
        0x4EFFFFFFu, 0x4F800000u, 0x4F7FFFFFu, 0xCF000001u, 0x1F800000u, 0x20000000u,
        0x1FFFFFFFu, 0x5F800000u, 0x3F7FFFFFu, 0x3EAAAAABu, 0xBF000000u, 0x3F000001u,
        0x4B000000u, 0x4AFFFFFFu, 0x3F800001u, 0x34000000u, 0x3F7FFFFEu, 0x007FFFFEu,
        0x33800000u};
    u32 r = rndn(8);
    if (r < 4) return v[rndn(sizeof v / sizeof *v)];
    if (r < 6) {   /* a small whole or half number */
        float f = (float)((s32)rndn(64) - 32) * (rndn(2) ? 1.0f : 0.5f);
        u32 b;
        memcpy(&b, &f, 4);
        return b;
    }
    if (r == 6) return v[rndn(sizeof v / sizeof *v)] + rndn(5) - 2;
    return rnd();
}

static u64 fp_double(void) {
    static const u64 t[] = {0x0010000000000000ull, 0x8010000000000000ull,
        0x3FEFFFFFFFFFFFFFull, 0x3FF0000000000001ull, 0x000FFFFFFFFFFFFFull,
        0x3FE0000000000000ull, 0x0010000000000001ull, 0x3FF0000000000000ull,
        0x001FFFFFFFFFFFFFull, 0x3FDFFFFFFFFFFFFFull};
    if (near_tiny && rndn(4)) return t[rndn(sizeof t / sizeof *t)];
    static const u64 v[] = {0, 0x8000000000000000ull, 1, 0x000FFFFFFFFFFFFFull,
        0x0010000000000000ull, 0x8010000000000000ull, 0x0010000000000001ull,
        0x3FF0000000000000ull, 0xBFF0000000000000ull, 0x3FE0000000000000ull,
        0x7FF0000000000000ull, 0xFFF0000000000000ull, 0x7FF8000000000000ull,
        0x7FF0000000000001ull, 0xFFF4000000000000ull, 0x7FEFFFFFFFFFFFFFull,
        0x41E0000000000000ull, 0xC1E0000000000000ull, 0x41DFFFFFFFC00000ull,
        0x41EFFFFFFFE00000ull, 0x41F0000000000000ull, 0xC1E0000000200000ull,
        0x3810000000000000ull, 0x380FFFFFF0000000ull, 0x380FFFFFE0000000ull,
        0x36A0000000000000ull, 0x47EFFFFFE0000000ull, 0x47EFFFFFF0000000ull,
        0x47F0000000000000ull, 0x2000000000000000ull, 0x5FF0000000000000ull,
        0x3FF0000000000001ull, 0x3FD5555555555555ull, 0x3FF8000000000000ull,
        0x3FE0000000000001ull, 0x4330000000000000ull, 0x3FEFFFFFFFFFFFFFull,
        0x3FF0000000000002ull, 0x000FFFFFFFFFFFFEull, 0x3CA0000000000000ull};
    u32 r = rndn(8);
    if (r < 4) return v[rndn(sizeof v / sizeof *v)];
    if (r < 6) {
        double f = (double)((s32)rndn(64) - 32) * (rndn(2) ? 1.0 : 0.5);
        u64 b;
        memcpy(&b, &f, 8);
        return b;
    }
    if (r == 6) return v[rndn(sizeof v / sizeof *v)] + rndn(5) - 2;
    return (u64)rnd() << 32 | rnd();
}

/* ── one round ── */

static void setup(machine *a, machine *b, int thumb) {
    u32 code_end = CODE_VA + CODE_PAGES * 4096;
    for (u32 va = CODE_VA; va < code_end;) {
        if (thumb) {
            u16 h = gen_thumb();
            if ((h >> 11) == 0x1E && rndn(2)) {   /* BL pairs */
                memcpy(&a->code[0][0] + (va - CODE_VA), &h, 2);
                va += 2;
                if (va >= code_end) break;
                h = (u16)(0xF800 | rndn(0x800));
            }
            memcpy(&a->code[0][0] + (va - CODE_VA), &h, 2);
            va += 2;
        } else {
            u32 op = gen_arm(va, code_end);
            memcpy(&a->code[0][0] + (va - CODE_VA), &op, 4);
            va += 4;
        }
    }
    u8 *d = &a->data[0][0];
    for (u32 i = 0; i < sizeof a->data; i++) d[i] = (u8)rnd();
    arm11 *c = &a->cpu;
    for (int i = 0; i < 15; i++) {
        u32 r = rndn(10);
        if (i < 8 && r < 7) {   /* an address in the data pages, often near a page end */
            u32 pg = rndn(DATA_PAGES), off = rndn(3) ? rndn(4096) : 4096 - rndn(80);
            c->r[i] = DATA_VA + pg * 4096 + (rndn(4) ? off & ~3u : off);
        } else if (r < 8) {
            c->r[i] = rndn(64);
        } else {
            c->r[i] = rnd();
        }
    }
    c->r[13] = DATA_VA + 4096 * (1 + rndn(DATA_PAGES - 2)) + rndn(1024) * 4;
    c->cpsr = (rnd() & 0xF8000000u) | (rnd() & PSR_GE) | PSR_USR | (thumb ? PSR_T : 0);
    near_tiny = rndn(6) == 0;
    for (int i = 0; i < 16; i++) {
        if (rndn(2)) {
            c->vfp.d[i] = fp_double();
        } else {
            c->vfp.s[2 * i] = fp_single();
            c->vfp.s[2 * i + 1] = fp_single();
        }
    }
    /* rounding, flush-to-zero, default NaN, sometimes a short vector, some flags */
    c->fpscr = (rnd() & 0xF0000000u) | rndn(4) << 22 | rndn(2) << 24 | rndn(2) << 25 |
               (rndn(8) ? 0 : rndn(8) << 16 | rndn(4) << 20) | (rnd() & rnd() & 0x9Fu);
    c->fpexc = rndn(16) ? 0x40000000u : 0;
    c->excl_valid = rndn(2);
    c->excl_addr = c->r[rndn(8)] & ~7u;
    c->tls = rnd();
    c->tpidrurw = rnd();
    u32 start = CODE_VA + rndn(CODE_PAGES * 4096 / 4) * 4;
    if (rndn(4) == 0) start = CODE_VA + 4096 - 4 * (1 + rndn(4));
    c->pc = start;
    c->ticks = rnd();

    /* copy everything into b, but keep b's own page tables and JIT */
    struct arm11_jit *bj = b->cpu.jit;
    u8 *bcode = b->cpu.code_pages;
    u8 **bpt = b->pt, **bwpt = b->wpt;
    memcpy(b->code, a->code, sizeof a->code);
    memcpy(b->data, a->data, sizeof a->data);
    b->cpu = a->cpu;
    b->cpu.pt = bpt;
    b->cpu.wpt = bwpt;
    b->cpu.user = b;
    b->cpu.jit = bj;
    b->cpu.code_pages = bcode;
    /* no code compiled yet, so nothing protected */
    if (bcode) {
        for (int i = 0; i < CODE_PAGES; i++) bcode[(CODE_VA >> 12) + i] = 0;
        for (int i = 0; i < DATA_PAGES; i++) {
            bcode[(DATA_VA >> 12) + i] = 0;
            bwpt[(DATA_VA >> 12) + i] = i == RO_PAGE ? NULL : b->data[i];
        }
    }
    a->reads = a->writes = a->svcs = a->undefs = a->bkpts = a->log = 0;
    b->reads = b->writes = b->svcs = b->undefs = b->bkpts = b->log = 0;
}

static int same(const machine *a, const machine *b, char *why, size_t n) {
    const arm11 *x = &a->cpu, *y = &b->cpu;
    for (int i = 0; i < 15; i++)
        if (x->r[i] != y->r[i]) {
            snprintf(why, n, "r%d %08x vs %08x", i, x->r[i], y->r[i]);
            return 0;
        }
#define CHK(f, fmt)                                                                          \
    if (x->f != y->f) {                                                                      \
        snprintf(why, n, #f " " fmt " vs " fmt, x->f, y->f);                                 \
        return 0;                                                                            \
    }
    CHK(pc, "%08x")
    CHK(cpsr, "%08x")
    CHK(fpscr, "%08x")
    CHK(excl_valid, "%d")
    CHK(stop, "%d")
    CHK(tpidrurw, "%08x")
#undef CHK
    if (x->ticks != y->ticks) {
        snprintf(why, n, "ticks %llu vs %llu", (unsigned long long)x->ticks,
                 (unsigned long long)y->ticks);
        return 0;
    }
    if (x->excl_valid && x->excl_addr != y->excl_addr) {
        snprintf(why, n, "excl_addr %08x vs %08x", x->excl_addr, y->excl_addr);
        return 0;
    }
    for (int i = 0; i < 32; i++)
        if (x->vfp.s[i] != y->vfp.s[i]) {
            snprintf(why, n, "s%d %08x vs %08x", i, x->vfp.s[i], y->vfp.s[i]);
            return 0;
        }
    if (memcmp(a->data, b->data, sizeof a->data)) {
        snprintf(why, n, "data memory");
        return 0;
    }
    if (a->reads != b->reads || a->writes != b->writes || a->svcs != b->svcs ||
        a->undefs != b->undefs || a->bkpts != b->bkpts || a->log != b->log) {
        snprintf(why, n, "hooks: reads %llu/%llu writes %llu/%llu svcs %llu/%llu undefs "
                 "%llu/%llu bkpts %llu/%llu", (unsigned long long)a->reads,
                 (unsigned long long)b->reads, (unsigned long long)a->writes,
                 (unsigned long long)b->writes, (unsigned long long)a->svcs,
                 (unsigned long long)b->svcs, (unsigned long long)a->undefs,
                 (unsigned long long)b->undefs, (unsigned long long)a->bkpts,
                 (unsigned long long)b->bkpts);
        return 0;
    }
    return 1;
}

static int fetch(const machine *m, u32 va, int thumb, u32 *op) {
    const u8 *h = m->pt[va >> 12];
    if (!h) return 0;
    *op = 0;
    memcpy(op, h + (va & 0xFFF), thumb ? 2 : 4);
    return 1;
}

/* The interpreter's way through the slice, one instruction at a time from the snapshot */
static void trace(machine *m, const machine *saved, s64 n) {
    *m = *saved;
    m->cpu.stop = 0;
    for (s64 i = 0; i < n && !m->cpu.stop; i++) {
        int t = (m->cpu.cpsr & PSR_T) != 0;
        u32 pc = m->cpu.pc, op = 0;
        int ok = fetch(m, pc, t, &op);
        fprintf(stderr, "  %08x: %0*x%s  r0-3 %08x %08x %08x %08x cpsr %08x fpscr %08x\n", pc,
                t ? 4 : 8, op, ok ? "" : " (unmapped)", m->cpu.r[0], m->cpu.r[1], m->cpu.r[2],
                m->cpu.r[3], m->cpu.cpsr, m->cpu.fpscr);
        if (getenv("JT_VFP"))
            for (int i = 0; i < 32; i += 8)
                fprintf(stderr, "      s%-2d %08x %08x %08x %08x %08x %08x %08x %08x\n", i,
                        m->cpu.vfp.s[i], m->cpu.vfp.s[i + 1], m->cpu.vfp.s[i + 2],
                        m->cpu.vfp.s[i + 3], m->cpu.vfp.s[i + 4], m->cpu.vfp.s[i + 5],
                        m->cpu.vfp.s[i + 6], m->cpu.vfp.s[i + 7]);
        arm11_run(&m->cpu, 1);
    }
}

int main(int argc, char **argv) {
    long rounds = argc > 1 ? atol(argv[1]) : 20000;
    u64 seed = argc > 2 ? strtoull(argv[2], NULL, 0) : 0x5EED5EEDull;
    long first = argc > 3 ? atol(argv[3]) : 0;
    static machine saved;
    machine *jit = machine_new(1), *ref = machine_new(0);
    u64 total = 0;
    for (long r = first; r < rounds; r++) {
        rng = seed * 0x9E3779B97F4A7C15ull + (u64)r * 0xD1B54A32D192ED03ull + 1;
        for (int i = 0; i < 4; i++) rnd();
        int thumb = rndn(4) == 0;
        setup(ref, jit, thumb);
        arm11_jit_flush(&jit->cpu);   /* new code in the same pages */
        for (int slice = 0; slice < 12; slice++) {
            s64 n = rndn(4) ? 1 + rndn(300) : 1 + rndn(8);
            u32 pc0 = ref->cpu.pc;
            int t0 = (ref->cpu.cpsr & PSR_T) != 0;
            saved = *ref;
            s64 ra = arm11_run(&ref->cpu, n), rb = arm11_run(&jit->cpu, n);
            total += (u64)ra;
            char why[256];
            if (ra != rb) snprintf(why, sizeof why, "ran %lld vs %lld", (long long)ra, (long long)rb);
            if (ra != rb || !same(ref, jit, why, sizeof why)) {
                fprintf(stderr, "round %ld (seed %llu) slice %d (%lld from %08x, %s): "
                        "interpreter vs JIT: %s\n", r, (unsigned long long)seed, slice,
                        (long long)n, pc0, t0 ? "Thumb" : "ARM", why);
                trace(ref, &saved, n);
                return 1;
            }
        }
    }
    printf("jit_test: %ld rounds, %llu instructions, interpreter and JIT agree\n", rounds,
           (unsigned long long)total);
    arm11_free(&jit->cpu);
    arm11_free(&ref->cpu);
    return 0;
}
