/* The VR4300's COP1 (floating point unit). Included by vr4300.c only.
 *
 * Register file: with Status.FR = 0 a double lives in an even/odd pair (the even register's
 * 64 bits hold it, the odd register is its upper half); with FR = 1 every register is 64 bits.
 *
 * FCR31 flags are kept lazily: the host's sticky flags are merged in when the game reads
 * FCR31. Cause bits are worked out per operation for Invalid (a NaN made from numbers) and
 * Divide-by-zero; with the Inexact/Underflow/Overflow/Divide-by-zero enables on, the host
 * flags are read per operation instead. NaN inputs just propagate (no signalling NaN trap).
 * Needs -frounding-math -ffp-contract=off for the rounding mode to mean anything. */
#ifndef VR4300_FPU_H
#define VR4300_FPU_H

#include <fenv.h>
#include <float.h>
#include <math.h>

enum {
    FP_I = 1u << 12, FP_U = 1u << 13, FP_O = 1u << 14, FP_Z = 1u << 15, FP_V = 1u << 16,
    FP_E = 1u << 17,
};
#define FCR31_C (1u << 23)
#define FCR31_FS (1u << 24)
#define FCR31_MASK 0x0183FFFFu

static inline int fp_fr(const vr4300 *c) { return (int)((c->cop0[C0_STATUS] >> 26) & 1); }

static inline u32 fget32(const vr4300 *c, int f) {
    if (fp_fr(c) || !(f & 1)) return (u32)c->fpr[f];
    return (u32)(c->fpr[f & ~1] >> 32);
}
static inline void fset32(vr4300 *c, int f, u32 v) {
    if (fp_fr(c) || !(f & 1)) c->fpr[f] = (c->fpr[f] & ~0xFFFFFFFFull) | v;
    else c->fpr[f & ~1] = (c->fpr[f & ~1] & 0xFFFFFFFFull) | (u64)v << 32;
}
static inline u64 fget64(const vr4300 *c, int f) { return fp_fr(c) ? c->fpr[f] : c->fpr[f & ~1]; }
static inline void fset64(vr4300 *c, int f, u64 v) {
    if (fp_fr(c)) c->fpr[f] = v; else c->fpr[f & ~1] = v;
}

static inline float f_s(const vr4300 *c, int f) { u32 v = fget32(c, f); float x; memcpy(&x, &v, 4); return x; }
static inline void set_s(vr4300 *c, int f, float x) { u32 v; memcpy(&v, &x, 4); fset32(c, f, v); }
static inline double f_d(const vr4300 *c, int f) { u64 v = fget64(c, f); double x; memcpy(&x, &v, 8); return x; }
static inline void set_d(vr4300 *c, int f, double x) { u64 v; memcpy(&v, &x, 8); fset64(c, f, v); }
static inline float nan_s(void) { u32 v = 0x7FBFFFFFu; float x; memcpy(&x, &v, 4); return x; }
static inline double nan_d(void) { u64 v = 0x7FF7FFFFFFFFFFFFull; double x; memcpy(&x, &v, 8); return x; }

static void fp_set_round(const vr4300 *c) {
    static const int rm[4] = { FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD };
    fesetround(rm[c->fcr31 & 3]);
}

/* Records an operation's cause bits. Returns 1 if it traps (then nothing may be written) */
static inline int fp_fin(vr4300 *c, u32 cause) {
    u32 f = (c->fcr31 & ~(0x3Fu << 12)) | cause;
    u32 en = (f >> 7) & 0x1F;
    int exc = (cause & FP_E) || (((cause >> 12) & 0x1F) & en);
    if (!exc) f |= ((cause >> 12) & 0x1F) << 2;
    c->fcr31 = f;
    return exc;
}

static u32 fp_host_cause(void) {
    int fe = fetestexcept(FE_ALL_EXCEPT);
    u32 r = 0;
#ifdef FE_INEXACT
    if (fe & FE_INEXACT) r |= FP_I;
#endif
#ifdef FE_UNDERFLOW
    if (fe & FE_UNDERFLOW) r |= FP_U;
#endif
#ifdef FE_OVERFLOW
    if (fe & FE_OVERFLOW) r |= FP_O;
#endif
#ifdef FE_DIVBYZERO
    if (fe & FE_DIVBYZERO) r |= FP_Z;
#endif
    return r;
}

static u32 fcr31_read(vr4300 *c) {
    c->fcr31 |= (fp_host_cause() >> 12) << 2;
    return c->fcr31;
}
/* CTC1 to FCR31. Returns 1 if the new cause/enable bits raise an exception */
static int fcr31_write(vr4300 *c, u32 v) {
    c->fcr31 = v & FCR31_MASK;
    feclearexcept(FE_ALL_EXCEPT);
    fp_set_round(c);
    u32 cause = (c->fcr31 >> 12) & 0x3F, en = (c->fcr31 >> 7) & 0x1F;
    return (cause & 0x20) || ((cause & 0x1F) & en);
}

static double fp_rne(double x) {
    double f = floor(x), d = x - f;
    if (d < 0.5) return f;
    if (d > 0.5) return f + 1.0;
    return fmod(f, 2.0) == 0.0 ? f : f + 1.0;
}

/* mode: 0 round, 1 trunc, 2 ceil, 3 floor, else the FCR31 rounding mode */
static u32 fp_to_int(double x, int mode, int is64, s64 *out) {
    if (x != x || isinf(x)) return FP_E;
    double r;
    switch (mode) {
    case 0: r = fp_rne(x); break;
    case 1: r = trunc(x); break;
    case 2: r = ceil(x); break;
    case 3: r = floor(x); break;
    default: r = rint(x); break;
    }
    if (is64) {
        if (!(r >= -9223372036854775808.0 && r < 9223372036854775808.0)) return FP_E;
        *out = (s64)r;
    } else {
        if (!(r >= -2147483648.0 && r <= 2147483647.0)) return FP_E;
        *out = (s32)r;
    }
    return r != x ? FP_I : 0;
}

#define FP_FMT(SFX, T, MINN, SQRTF, NANF, GET, SET, BGET, BSET, SIGN)                          \
static u32 fp_arith_##SFX(vr4300 *c, int op, T a, T b, T *res) {                              \
    u32 cause = 0;                                                                              \
    T r;                                                                                        \
    int precise = (c->fcr31 & 0x780) != 0;                                                      \
    if (precise) feclearexcept(FE_ALL_EXCEPT);                                                  \
    switch (op) {                                                                               \
    case 0: r = a + b; break;                                                                   \
    case 1: r = a - b; break;                                                                   \
    case 2: r = a * b; break;                                                                   \
    case 3: r = a / b; break;                                                                   \
    default: r = SQRTF(a); break;                                                               \
    }                                                                                           \
    if (a != a || b != b) {                                                                     \
        /* a NaN went in: it comes out */                                                       \
    } else if (r != r) {                                                                        \
        cause |= FP_V;                                                                          \
        r = NANF();                                                                             \
    } else if (op == 3 && b == 0 && a != 0 && !isinf(a)) {                                      \
        cause |= FP_Z;                                                                          \
    }                                                                                           \
    if (precise) cause |= fp_host_cause();                                                      \
    if (r != 0 && fabs(r) < MINN) {                                                             \
        if (c->fcr31 & FCR31_FS) { r = copysign((T)0, r); cause |= FP_U | FP_I; }               \
        else cause |= FP_E;                                                                     \
    }                                                                                           \
    *res = r;                                                                                   \
    return cause;                                                                               \
}                                                                                               \
/* returns 1 if it traps; *extra gets the extra half-cycles the operation takes */              \
static int fp_op_##SFX(vr4300 *c, u32 insn, int isd, s64 *extra) {                              \
    int fs = (insn >> 11) & 31, ft = (insn >> 16) & 31, fd = (insn >> 6) & 31, fn = insn & 63;  \
    u32 cause = 0;                                                                              \
    if (fn <= 4) {                                                                              \
        T a = GET(c, fs), b = fn == 4 ? (T)0 : GET(c, ft), r;                                   \
        cause = fp_arith_##SFX(c, fn, a, b, &r);                                                \
        if (fp_fin(c, cause)) return 1;                                                         \
        SET(c, fd, r);                                                                          \
        *extra += fn == 2 ? (isd ? 6 : 4) : fn >= 3 ? (isd ? 100 : 48) : 0;                     \
        return 0;                                                                               \
    }                                                                                           \
    switch (fn) {                                                                               \
    case 5: if (fp_fin(c, 0)) return 1; BSET(c, fd, BGET(c, fs) & ~(SIGN)); return 0;           \
    case 6: BSET(c, fd, BGET(c, fs)); return 0;                                                 \
    case 7: if (fp_fin(c, 0)) return 1; BSET(c, fd, BGET(c, fs) ^ (SIGN)); return 0;            \
    case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15:                       \
    case 36: case 37: {                                                                         \
        int is64 = (fn >= 8 && fn <= 11) || fn == 37;                                           \
        int mode = fn >= 36 ? 4 : (int)(fn & 3);                                                \
        s64 out;                                                                                \
        cause = fp_to_int((double)GET(c, fs), mode, is64, &out);                                \
        if (fp_fin(c, cause)) return 1;                                                         \
        if (is64) fset64(c, fd, (u64)out); else fset32(c, fd, (u32)out);                        \
        return 0;                                                                               \
    }                                                                                           \
    case 32: case 33:                                                                           \
        if ((fn == 32) == !isd) { fp_fin(c, FP_E); return 1; }                                  \
        if (isd) {                                                                              \
            float r = (float)f_d(c, fs);                                                        \
            if (r != 0 && fabsf(r) < FLT_MIN) {                                                 \
                if (c->fcr31 & FCR31_FS) { r = copysignf(0.0f, r); cause |= FP_U | FP_I; }      \
                else cause |= FP_E;                                                             \
            }                                                                                   \
            if (fp_fin(c, cause)) return 1;                                                     \
            set_s(c, fd, r);                                                                    \
        } else {                                                                                \
            if (fp_fin(c, 0)) return 1;                                                         \
            set_d(c, fd, (double)f_s(c, fs));                                                   \
        }                                                                                       \
        return 0;                                                                               \
    default:                                                                                    \
        if (fn >= 48) {                                                                         \
            T a = GET(c, fs), b = GET(c, ft);                                                   \
            int un = (a != a) || (b != b);                                                      \
            if (un && (fn & 8)) cause |= FP_V;                                                  \
            int res = ((fn & 1) && un) || ((fn & 2) && a == b) || ((fn & 4) && a < b);          \
            if (fp_fin(c, cause)) return 1;                                                     \
            c->fcr31 = res ? c->fcr31 | FCR31_C : c->fcr31 & ~FCR31_C;                          \
            return 0;                                                                           \
        }                                                                                       \
        fp_fin(c, FP_E);                                                                        \
        return 1;                                                                               \
    }                                                                                           \
}

FP_FMT(s, float, FLT_MIN, sqrtf, nan_s, f_s, set_s, fget32, fset32, 0x80000000u)
FP_FMT(d, double, DBL_MIN, sqrt, nan_d, f_d, set_d, fget64, fset64, 0x8000000000000000ull)

/* fmt W (is64 = 0) and L (is64 = 1): only CVT.S and CVT.D exist */
static int fp_op_int(vr4300 *c, u32 insn, int is64) {
    int fs = (insn >> 11) & 31, fd = (insn >> 6) & 31, fn = insn & 63;
    if (fn != 32 && fn != 33) { fp_fin(c, FP_E); return 1; }
    s64 v = is64 ? (s64)fget64(c, fs) : (s64)(s32)fget32(c, fs);
    if (fp_fin(c, 0)) return 1;
    if (fn == 32) set_s(c, fd, (float)v); else set_d(c, fd, (double)v);
    return 0;
}

/* COP1 compute instruction (fmt 16, 17, 20, 21). Returns 1 if it raises the FPE exception */
static int fpu_exec(vr4300 *c, u32 insn, s64 *extra) {
    switch ((insn >> 21) & 31) {
    case 16: return fp_op_s(c, insn, 0, extra);
    case 17: return fp_op_d(c, insn, 1, extra);
    case 20: return fp_op_int(c, insn, 0);
    case 21: return fp_op_int(c, insn, 1);
    default: fp_fin(c, FP_E); return 1;
    }
}

#endif
