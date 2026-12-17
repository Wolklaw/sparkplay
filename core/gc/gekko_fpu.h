/* Gekko floating point: FPSCR bits and the bit-exact conversions between the register format
 * (double) and memory/quantized formats (single). Included by gekko.c only. */
#ifndef GEKKO_FPU_H
#define GEKKO_FPU_H

#include <math.h>
#include <fenv.h>

enum {
    FP_FX = 0x80000000u, FP_FEX = 0x40000000u, FP_VX = 0x20000000u, FP_OX = 0x10000000u,
    FP_UX = 0x08000000u, FP_ZX = 0x04000000u, FP_XX = 0x02000000u, FP_VXSNAN = 0x01000000u,
    FP_VXISI = 0x00800000u, FP_VXIDI = 0x00400000u, FP_VXZDZ = 0x00200000u,
    FP_VXIMZ = 0x00100000u, FP_VXVC = 0x00080000u, FP_FR = 0x00040000u, FP_FI = 0x00020000u,
    FP_FPRF = 0x0001F000u, FP_VXSOFT = 0x400, FP_VXSQRT = 0x200, FP_VXCVI = 0x100,
    FP_VE = 0x80, FP_OE = 0x40, FP_UE = 0x20, FP_ZE = 0x10, FP_XE = 8, FP_NI = 4, FP_RN = 3,
};
#define FP_VXALL (FP_VXSNAN | FP_VXISI | FP_VXIDI | FP_VXZDZ | FP_VXIMZ | FP_VXVC | \
                  FP_VXSOFT | FP_VXSQRT | FP_VXCVI)
/* the sticky exception bits mcrfs clears and mtfsb1 turns into FX */
#define FP_STICKY (FP_FX | FP_OX | FP_UX | FP_ZX | FP_XX | FP_VXALL)

static inline u64 d2u(double d) { u64 u; memcpy(&u, &d, 8); return u; }
static inline double u2d(u64 u) { double d; memcpy(&d, &u, 8); return d; }
static inline float u2f(u32 u) { float f; memcpy(&f, &u, 4); return f; }
static inline u32 f2u(float f) { u32 u; memcpy(&u, &f, 4); return u; }

/* single -> double register format; NaNs keep their payload (and signalling-ness) */
static inline double f2d(u32 f) {
    if ((f & 0x7F800000u) == 0x7F800000u && (f & 0x7FFFFFu))
        return u2d(((u64)(f >> 31) << 63) | 0x7FF0000000000000ull | ((u64)(f & 0x7FFFFFu) << 29));
    return (double)u2f(f);
}
/* double -> single bits, rounded by the host's current rounding mode */
static inline u32 d2f(double d) {
    u64 u = d2u(d);
    if (isnan(d)) {
        u32 m = (u32)((u >> 29) & 0x7FFFFFu);
        return (u32)((u >> 32) & 0x80000000u) | 0x7F800000u | (m ? m : 0x400000u);
    }
    return f2u((float)d);
}

static inline int is_snan(double d) {
    u64 u = d2u(d);
    return isnan(d) && !(u & 0x0008000000000000ull);
}

/* FPRF (C FL FG FE FU) for a result */
static inline u32 fp_class(double d) {
    u64 u = d2u(d);
    int neg = (int)(u >> 63);
    u64 e = (u >> 52) & 0x7FF, m = u & 0xFFFFFFFFFFFFFull;
    if (e == 0x7FF) return m ? 0x11 : (neg ? 0x09 : 0x05);
    if (e == 0) return m ? (neg ? 0x18 : 0x14) : (neg ? 0x12 : 0x02);
    return neg ? 0x08 : 0x04;
}

/* VX and FEX are summaries, never written directly */
static inline u32 fp_summary(u32 f) {
    f &= ~(FP_VX | FP_FEX);
    if (f & FP_VXALL) f |= FP_VX;
    if (((f & FP_VX) && (f & FP_VE)) || ((f & FP_OX) && (f & FP_OE)) ||
        ((f & FP_UX) && (f & FP_UE)) || ((f & FP_ZX) && (f & FP_ZE)) ||
        ((f & FP_XX) && (f & FP_XE)))
        f |= FP_FEX;
    return f;
}

static inline int fp_host_rm(u32 rn) {
    switch (rn & 3) {
    case 0: return FE_TONEAREST;
    case 1: return FE_TOWARDZERO;
    case 2: return FE_UPWARD;
    default: return FE_DOWNWARD;
    }
}

#endif
