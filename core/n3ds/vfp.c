/* ARM11 VFPv2 (VFP11): single and double precision, FPSCR short vectors.
 *
 * Arithmetic runs on the host FPU with its rounding mode and flush-to-zero set from FPSCR
 * (vfp_host_enter), so results and the inexact/overflow/underflow/divide flags come from
 * the host. What the host does differently from ARM is fixed up here:
 *   - NaN results: ARM propagates the first signalling NaN, then the first quiet NaN, and
 *     makes 0x7FC00000 (not x86's 0xFFC00000) for invalid operations; with FPSCR.DN every
 *     NaN result is that default NaN.
 *   - float to integer conversions saturate on ARM and never raise inexact on overflow.
 *   - comparisons set FPSCR's NZCV.
 *   - tininess: ARM checks for underflow before rounding, x86 after (see arith32).
 * Not modelled: the input-denormal flag (IDC). Exceptions are never trapped (the 3DS doesn't enable
 * them).
 *
 * Registers: Sd = Fd:D, Sn = Fn:N, Sm = Fm:M; Dd = Fd (VFPv2 has 16 doubles; D/N/M must
 * be 0 for double operands). */
#define ARM11_INTERNAL
#include "arm11.h"
#include <fenv.h>
#include <math.h>
#include <string.h>

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64)
#include <xmmintrin.h>
#define HAVE_MXCSR 1
#define MXCSR_FTZ_DAZ 0x8040u
#endif

#define FPSCR_DN (1u << 25)
#define FPSCR_FZ (1u << 24)
#define FPSCR_RMODE(f) (((f) >> 22) & 3)
#define FPSCR_STRIDE(f) (((f) >> 20) & 3)
#define FPSCR_LEN(f) (((f) >> 16) & 7)
#define FPSCR_WRITABLE 0xF3F79F9Fu
#define IOC 0x01u
#define DZC 0x02u
#define OFC 0x04u
#define UFC 0x08u
#define IXC 0x10u

#define DEFAULT_NAN32 0x7FC00000u
#define DEFAULT_NAN64 0x7FF8000000000000ull

typedef struct {
    fenv_t env;
    u32 mxcsr;
} host_fp;

_Static_assert(sizeof(host_fp) <= sizeof(((arm11 *)0)->host_fp), "host_fp doesn't fit");

/* ───────────────────────── host environment ───────────────────────── */

static void apply_fpscr(arm11 *c) {
    static const int modes[4] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    fesetround(modes[FPSCR_RMODE(c->fpscr)]);
#ifdef HAVE_MXCSR
    u32 m = _mm_getcsr() & ~MXCSR_FTZ_DAZ;
    if (c->fpscr & FPSCR_FZ) m |= MXCSR_FTZ_DAZ;
    _mm_setcsr(m);
#endif
    feclearexcept(FE_ALL_EXCEPT);
}

/* Move the host's sticky exception flags into FPSCR. In flush-to-zero mode a result that
 * is flushed sets only UFC on ARM, while x86 also raises inexact, so this runs after every
 * element of a VFP operation to keep the two apart. */
static void sync_flags(arm11 *c) {
#ifdef HAVE_MXCSR
    /* straight from MXCSR: fetestexcept and feclearexcept also go through the x87 state,
     * which costs far more and which nothing here uses. The host's flags are only cleared
     * when a flushed result has to be kept apart from the next one: the others map to
     * FPSCR's sticky flags the same way however often they're read. */
    u32 m = _mm_getcsr();
    if (!(m & 0x3D)) return;
    if (m & 0x01) c->fpscr |= IOC;
    if (m & 0x04) c->fpscr |= DZC;
    if (m & 0x08) c->fpscr |= OFC;
    if (m & 0x10) {
        c->fpscr |= UFC;
        if (c->fpscr & FPSCR_FZ) {
            _mm_setcsr(m & ~0x3Fu);
            return;
        }
    }
    if (m & 0x20) c->fpscr |= IXC;
#else
    int e = fetestexcept(FE_ALL_EXCEPT);
    if (!e) return;
    if (e & FE_INVALID) c->fpscr |= IOC;
    if (e & FE_DIVBYZERO) c->fpscr |= DZC;
    if (e & FE_OVERFLOW) c->fpscr |= OFC;
    if (e & FE_UNDERFLOW) c->fpscr |= UFC;
    if ((e & FE_INEXACT) && !((e & FE_UNDERFLOW) && (c->fpscr & FPSCR_FZ))) c->fpscr |= IXC;
    feclearexcept(FE_ALL_EXCEPT);
#endif
}

void vfp_host_enter(arm11 *c) {
    if (c->fp_loaded) return;
    host_fp *h = (host_fp *)c->host_fp;
    fegetenv(&h->env);
#ifdef HAVE_MXCSR
    h->mxcsr = _mm_getcsr();
#endif
    apply_fpscr(c);
    c->fp_loaded = 1;
}

void vfp_host_leave(arm11 *c) {
    if (!c->fp_loaded) return;
    host_fp *h = (host_fp *)c->host_fp;
    sync_flags(c);
    fesetenv(&h->env);
#ifdef HAVE_MXCSR
    _mm_setcsr(h->mxcsr);
#endif
    c->fp_loaded = 0;
}

/* ───────────────────────── values ───────────────────────── */

static inline float f32(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static inline u32 b32(float f) { u32 v; memcpy(&v, &f, 4); return v; }
static inline double f64(u64 v) { double f; memcpy(&f, &v, 8); return f; }
static inline u64 b64(double f) { u64 v; memcpy(&v, &f, 8); return v; }

static inline int nan32(u32 v) { return (v & 0x7FFFFFFFu) > 0x7F800000u; }
static inline int snan32(u32 v) { return nan32(v) && !(v & 0x00400000u); }
static inline int nan64(u64 v) { return (v & 0x7FFFFFFFFFFFFFFFull) > 0x7FF0000000000000ull; }
static inline int snan64(u64 v) { return nan64(v) && !(v & 0x0008000000000000ull); }
static inline int denorm32(u32 v) { return (v & 0x7F800000u) == 0 && (v & 0x7FFFFFu); }
static inline int denorm64(u64 v) {
    return (v & 0x7FF0000000000000ull) == 0 && (v & 0x000FFFFFFFFFFFFFull);
}

static inline u32 quiet32(arm11 *c, u32 v) {
    if (snan32(v)) c->fpscr |= IOC;
    return (c->fpscr & FPSCR_DN) ? DEFAULT_NAN32 : v | 0x00400000u;
}

static inline u64 quiet64(arm11 *c, u64 v) {
    if (snan64(v)) c->fpscr |= IOC;
    return (c->fpscr & FPSCR_DN) ? DEFAULT_NAN64 : v | 0x0008000000000000ull;
}

/* ARM NaN priority for two operands: signalling a, signalling b, quiet a, quiet b */
static inline int nans32(arm11 *c, u32 a, u32 b, u32 *out) {
    if (snan32(a)) { *out = quiet32(c, a); return 1; }
    if (snan32(b)) { *out = quiet32(c, b); return 1; }
    if (nan32(a)) { *out = quiet32(c, a); return 1; }
    if (nan32(b)) { *out = quiet32(c, b); return 1; }
    return 0;
}

static inline int nans64(arm11 *c, u64 a, u64 b, u64 *out) {
    if (snan64(a)) { *out = quiet64(c, a); return 1; }
    if (snan64(b)) { *out = quiet64(c, b); return 1; }
    if (nan64(a)) { *out = quiet64(c, a); return 1; }
    if (nan64(b)) { *out = quiet64(c, b); return 1; }
    return 0;
}

/* A NaN the host made from non-NaN inputs is an invalid operation: ARM's default NaN */
static inline u32 fix32(u32 r) { return nan32(r) ? DEFAULT_NAN32 : r; }
static inline u64 fix64(u64 r) { return nan64(r) ? DEFAULT_NAN64 : r; }

enum { OP_ADD, OP_SUB, OP_MUL, OP_DIV };

static float calc32(int op, float x, float y) {
    switch (op) {
    case OP_ADD: return x + y;
    case OP_SUB: return x - y;
    case OP_MUL: return x * y;
    default: return x / y;
    }
}

static double calc64(int op, double x, double y) {
    switch (op) {
    case OP_ADD: return x + y;
    case OP_SUB: return x - y;
    case OP_MUL: return x * y;
    default: return x / y;
    }
}

/* Tininess. ARM detects underflow before rounding, x86 after, so they disagree only on an
 * exact result just below the smallest normal that rounds up to it: ARM sets UFC (and in
 * flush-to-zero mode returns zero), x86 sees a normal result. So when a result is exactly
 * +-smallest normal, the operation is done again rounding toward zero, which lands below
 * the smallest normal exactly when the exact value is below it. Rare, so cheap. */
#define REDO_TOWARD_ZERO(type, expr) ({                                              \
        fexcept_t saved_;                                                            \
        fegetexceptflag(&saved_, FE_ALL_EXCEPT);                                     \
        int mode_ = fegetround();                                                    \
        fesetround(FE_TOWARDZERO);                                                   \
        volatile type t_ = (expr);                                                   \
        fesetround(mode_);                                                           \
        fesetexceptflag(&saved_, FE_ALL_EXCEPT);                                     \
        (type)t_; })

/* where sync_flags looks for them (glibc raises these two in the x87 status word) */
static void raise_tiny(void) {
#ifdef HAVE_MXCSR
    _mm_setcsr(_mm_getcsr() | 0x30u);
#else
    feraiseexcept(FE_UNDERFLOW | FE_INEXACT);
#endif
}

static u32 tiny_rounded_up32(arm11 *c, u32 r) {
    raise_tiny();   /* sync_flags: UFC, and IXC unless FZ */
    return (c->fpscr & FPSCR_FZ) ? r & 0x80000000u : r;
}

static u64 tiny_rounded_up64(arm11 *c, u64 r) {
    raise_tiny();
    return (c->fpscr & FPSCR_FZ) ? r & 0x8000000000000000ull : r;
}

static inline int min_normal32(u32 r) { return (r & 0x7FFFFFFFu) == 0x00800000u; }
static inline int min_normal64(u64 r) {
    return (r & 0x7FFFFFFFFFFFFFFFull) == 0x0010000000000000ull;
}

static u32 arith32(arm11 *c, int op, u32 a, u32 b) {
    u32 r;
    if (nans32(c, a, b, &r)) return r;
    volatile float x = f32(a), y = f32(b);
    r = fix32(b32(calc32(op, x, y)));
    if (min_normal32(r) && fabsf(REDO_TOWARD_ZERO(float, calc32(op, x, y))) < 0x1p-126f)
        r = tiny_rounded_up32(c, r);
    return r;
}

static u64 arith64(arm11 *c, int op, u64 a, u64 b) {
    u64 r;
    if (nans64(c, a, b, &r)) return r;
    volatile double x = f64(a), y = f64(b);
    r = fix64(b64(calc64(op, x, y)));
    if (min_normal64(r) && fabs(REDO_TOWARD_ZERO(double, calc64(op, x, y))) < 0x1p-1022)
        r = tiny_rounded_up64(c, r);
    return r;
}

static u32 sqrt32(arm11 *c, u32 a) {
    if (nan32(a)) return quiet32(c, a);
    return fix32(b32(__builtin_sqrtf(f32(a))));
}

static u64 sqrt64(arm11 *c, u64 a) {
    if (nan64(a)) return quiet64(c, a);
    return fix64(b64(__builtin_sqrt(f64(a))));
}

/* FCMP{E}: NZCV = 0110 equal, 1000 less, 0010 greater, 0011 unordered */
static void compare(arm11 *c, int unordered, int lt, int eq, int quiet_nan_traps, int any_snan) {
    u32 f;
    if (unordered) {
        f = 0x3;
        if (any_snan || quiet_nan_traps) c->fpscr |= IOC;
    } else if (eq) f = 0x6;
    else if (lt) f = 0x8;
    else f = 0x2;
    c->fpscr = (c->fpscr & 0x0FFFFFFFu) | (f << 28);
}

/* Float (as a double, exact for singles) to a 32-bit integer, ARM style: saturating,
 * NaN gives 0, and invalid replaces inexact. rz: round toward zero, else FPSCR's mode. */
static u32 to_int(arm11 *c, double x, int is_signed, int rz) {
    if (x != x) { c->fpscr |= IOC; return 0; }
    double r = rz ? trunc(x) : nearbyint(x);
    feclearexcept(FE_ALL_EXCEPT);   /* the flags are worked out here, not by the host */
    if (is_signed) {
        if (r > 2147483647.0) { c->fpscr |= IOC; return 0x7FFFFFFFu; }
        if (r < -2147483648.0) { c->fpscr |= IOC; return 0x80000000u; }
        if (r != x) c->fpscr |= IXC;
        return (u32)(s32)r;
    }
    if (r > 4294967295.0) { c->fpscr |= IOC; return 0xFFFFFFFFu; }
    if (r < 0.0) { c->fpscr |= IOC; return 0; }
    if (r != x) c->fpscr |= IXC;
    return (u32)r;
}

/* ───────────────────────── data processing ───────────────────────── */

static int vfp_enabled(arm11 *c, u32 op) {
    if (c->fpexc & 0x40000000u) return 1;
    arm11_undefined(c, op);
    return 0;
}

/* Step a register within its short-vector bank (8 singles or 4 doubles) */
static inline int next_reg(int reg, int stride, int dbl) {
    int bank = dbl ? 3 : 7;
    return (reg & ~bank) | ((reg + stride) & bank);
}

/* The product of a multiply-accumulate. In flush-to-zero mode its flags are collected
 * before the sum runs, so that one step being flushed doesn't hide the other's inexact. */
static u32 product32(arm11 *c, u32 n, u32 m) {
    u32 p = arith32(c, OP_MUL, n, m);
    if (c->fpscr & FPSCR_FZ) sync_flags(c);
    return p;
}

static u64 product64(arm11 *c, u64 n, u64 m) {
    u64 p = arith64(c, OP_MUL, n, m);
    if (c->fpscr & FPSCR_FZ) sync_flags(c);
    return p;
}

static u32 cdp32(arm11 *c, u32 opc, u32 d, u32 n, u32 m) {
    switch (opc) {
    case 0x0: return arith32(c, OP_ADD, d, product32(c, n, m));                       /* FMACS */
    case 0x1: return arith32(c, OP_ADD, d, product32(c, n, m) ^ 0x80000000u);         /* FNMACS */
    case 0x2: return arith32(c, OP_ADD, d ^ 0x80000000u, product32(c, n, m));         /* FMSCS */
    case 0x3: return arith32(c, OP_ADD, d ^ 0x80000000u, product32(c, n, m) ^ 0x80000000u);
    case 0x4: return arith32(c, OP_MUL, n, m);
    case 0x5: return arith32(c, OP_MUL, n, m) ^ 0x80000000u;                         /* FNMULS */
    case 0x6: return arith32(c, OP_ADD, n, m);
    case 0x7: return arith32(c, OP_SUB, n, m);
    default: return arith32(c, OP_DIV, n, m);
    }
}

static u64 cdp64(arm11 *c, u32 opc, u64 d, u64 n, u64 m) {
    const u64 sign = 0x8000000000000000ull;
    switch (opc) {
    case 0x0: return arith64(c, OP_ADD, d, product64(c, n, m));
    case 0x1: return arith64(c, OP_ADD, d, product64(c, n, m) ^ sign);
    case 0x2: return arith64(c, OP_ADD, d ^ sign, product64(c, n, m));
    case 0x3: return arith64(c, OP_ADD, d ^ sign, product64(c, n, m) ^ sign);
    case 0x4: return arith64(c, OP_MUL, n, m);
    case 0x5: return arith64(c, OP_MUL, n, m) ^ sign;
    case 0x6: return arith64(c, OP_ADD, n, m);
    case 0x7: return arith64(c, OP_SUB, n, m);
    default: return arith64(c, OP_DIV, n, m);
    }
}

/* FCPY, FABS, FNEG, FSQRT: the extension ops that take part in short vectors */
static u32 unary32(arm11 *c, u32 ext, u32 m) {
    switch (ext) {
    case 0: return m;
    case 1: return m & 0x7FFFFFFFu;
    case 2: return m ^ 0x80000000u;
    default: return sqrt32(c, m);
    }
}

static u64 unary64(arm11 *c, u32 ext, u64 m) {
    switch (ext) {
    case 0: return m;
    case 1: return m & 0x7FFFFFFFFFFFFFFFull;
    case 2: return m ^ 0x8000000000000000ull;
    default: return sqrt64(c, m);
    }
}

/* Extension ops that are always scalar: compares and conversions */
static void ext_scalar(arm11 *c, u32 op, u32 ext, int dbl) {
    u32 Fd = (op >> 12) & 15, Fm = op & 15, D = (op >> 22) & 1, M = (op >> 5) & 1;
    int sd = (int)(Fd << 1 | D), sm = (int)(Fm << 1 | M);
    int fz = (c->fpscr & FPSCR_FZ) != 0;
    switch (ext) {
    case 0x08: case 0x09: case 0x0A: case 0x0B: {   /* FCMP, FCMPE, FCMPZ, FCMPEZ */
        int signal = ext & 1, zero = ext & 2;
        if (dbl) {
            if (D || (!zero && M)) break;
            u64 a = c->vfp.d[Fd], b = zero ? 0 : c->vfp.d[Fm];
            if (fz && denorm64(a)) a &= 0x8000000000000000ull;
            if (fz && denorm64(b)) b &= 0x8000000000000000ull;
            int un = nan64(a) || nan64(b);
            double x = f64(a), y = f64(b);
            compare(c, un, !un && x < y, !un && x == y, signal, snan64(a) || snan64(b));
        } else {
            u32 a = c->vfp.s[sd], b = zero ? 0 : c->vfp.s[sm];
            if (fz && denorm32(a)) a &= 0x80000000u;
            if (fz && denorm32(b)) b &= 0x80000000u;
            int un = nan32(a) || nan32(b);
            float x = f32(a), y = f32(b);
            compare(c, un, !un && x < y, !un && x == y, signal, snan32(a) || snan32(b));
        }
        return;
    }
    case 0x0F:   /* FCVTDS (cp10: single to double), FCVTSD (cp11: double to single) */
        if (dbl) {
            if (M) break;
            u64 v = c->vfp.d[Fm];
            u32 r;
            if (nan64(v)) {
                u64 q = quiet64(c, v);
                r = (c->fpscr & FPSCR_DN) ? DEFAULT_NAN32
                                          : (u32)(q >> 32 & 0x80000000u) | 0x7FC00000u |
                                                (u32)((q >> 29) & 0x003FFFFFu);
            } else {
                if (fz && denorm64(v)) v &= 0x8000000000000000ull;
                volatile double x = f64(v);
                r = b32((float)x);
                if (min_normal32(r) && fabsf(REDO_TOWARD_ZERO(float, (float)x)) < 0x1p-126f)
                    r = tiny_rounded_up32(c, r);
            }
            c->vfp.s[sd] = r;
        } else {
            if (D) break;
            u32 v = c->vfp.s[sm];
            u64 r;
            if (nan32(v)) {
                u32 q = quiet32(c, v);
                r = (c->fpscr & FPSCR_DN) ? DEFAULT_NAN64
                                          : (u64)(q & 0x80000000u) << 32 | 0x7FF8000000000000ull |
                                                (u64)(q & 0x003FFFFFu) << 29;
            } else {
                if (fz && denorm32(v)) v &= 0x80000000u;
                r = b64((double)f32(v));
            }
            c->vfp.d[Fd] = r;
        }
        return;
    case 0x10: case 0x11: {   /* FUITO, FSITO: integer in Sm */
        u32 v = c->vfp.s[sm];
        if (dbl) {
            if (D) break;
            c->vfp.d[Fd] = b64((ext & 1) ? (double)(s32)v : (double)v);
        } else {
            c->vfp.s[sd] = b32((ext & 1) ? (float)(s32)v : (float)v);
        }
        return;
    }
    case 0x18: case 0x19: case 0x1A: case 0x1B: {   /* FTOUI, FTOUIZ, FTOSI, FTOSIZ */
        double x;
        if (dbl) {
            if (M) break;
            u64 v = c->vfp.d[Fm];
            if (fz && denorm64(v)) v &= 0x8000000000000000ull;
            x = f64(v);
        } else {
            u32 v = c->vfp.s[sm];
            if (fz && denorm32(v)) v &= 0x80000000u;
            x = f32(v);
        }
        c->vfp.s[sd] = to_int(c, x, (ext & 2) != 0, ext & 1);
        return;
    }
    default:
        break;
    }
    arm11_undefined(c, op);
}

void vfp_cdp(arm11 *c, u32 op) {
    if (!vfp_enabled(c, op)) return;
    int dbl = (op >> 8) & 1;
    u32 opc = ((op >> 20) & 8) | ((op >> 19) & 4) | ((op >> 19) & 2) | ((op >> 6) & 1);
    u32 Fd = (op >> 12) & 15, Fn = (op >> 16) & 15, Fm = op & 15;
    u32 D = (op >> 22) & 1, N = (op >> 7) & 1, M = (op >> 5) & 1;
    u32 ext = Fn << 1 | N;

    if (opc == 0xF && ext > 3) { ext_scalar(c, op, ext, dbl); sync_flags(c); return; }
    if (opc > 8 && opc != 0xF) { arm11_undefined(c, op); return; }

    int d, n, m;
    if (dbl) {
        if (D || M || (opc != 0xF && N)) { arm11_undefined(c, op); return; }
        d = (int)Fd; n = (int)Fn; m = (int)Fm;
    } else {
        d = (int)(Fd << 1 | D); n = (int)(Fn << 1 | N); m = (int)(Fm << 1 | M);
    }

    /* Short vectors: LEN > 0 and Fd outside bank 0. Fm in bank 0 stays put (scalar). */
    int bank0 = dbl ? 4 : 8;
    int len = 1, stride = FPSCR_STRIDE(c->fpscr) == 3 ? 2 : 1;
    if (FPSCR_LEN(c->fpscr) && d >= bank0) len = (int)FPSCR_LEN(c->fpscr) + 1;
    int m_scalar = m < bank0;

    for (int i = 0; i < len; i++) {
        if (dbl) {
            u64 r = opc == 0xF ? unary64(c, ext, c->vfp.d[m])
                               : cdp64(c, opc, c->vfp.d[d], c->vfp.d[n], c->vfp.d[m]);
            c->vfp.d[d] = r;
        } else {
            u32 r = opc == 0xF ? unary32(c, ext, c->vfp.s[m])
                               : cdp32(c, opc, c->vfp.s[d], c->vfp.s[n], c->vfp.s[m]);
            c->vfp.s[d] = r;
        }
        sync_flags(c);
        d = next_reg(d, stride, dbl);
        n = next_reg(n, stride, dbl);
        if (!m_scalar) m = next_reg(m, stride, dbl);
    }
}

/* ───────────────────────── loads, stores, transfers ───────────────────────── */

/* FLDS/FSTS/FLDD/FSTD and FLDM/FSTM (IA with optional writeback, DB with writeback) */
void vfp_ldst(arm11 *c, u32 op) {
    if (!vfp_enabled(c, op)) return;
    int dbl = (op >> 8) & 1;
    int P = (op >> 24) & 1, U = (op >> 23) & 1, W = (op >> 21) & 1, L = (op >> 20) & 1;
    int rn = (op >> 16) & 15;
    u32 imm = op & 0xFF, D = (op >> 22) & 1, Fd = (op >> 12) & 15;
    if (dbl && D) { arm11_undefined(c, op); return; }
    int first = dbl ? (int)Fd * 2 : (int)(Fd << 1 | D);
    u32 base = rn == 15 ? (c->r[15] & ~3u) : c->r[rn];

    if (P && !W) {   /* single register */
        u32 a = U ? base + imm * 4 : base - imm * 4;
        int words = dbl ? 2 : 1;
        for (int i = 0; i < words; i++) {
            if (L) c->vfp.s[first + i] = arm11_read32(c, a + 4u * i);
            else arm11_write32(c, a + 4u * i, c->vfp.s[first + i]);
        }
        return;
    }
    if (P == U) { arm11_undefined(c, op); return; }
    /* FLDMX/FSTMX (odd count on cp11) move imm-1 words but write back imm */
    u32 words = dbl ? imm & ~1u : imm;
    if (words == 0 || first + (int)words > 32) { arm11_undefined(c, op); return; }
    u32 a = P ? base - imm * 4 : base;
    for (u32 i = 0; i < words; i++) {
        if (L) c->vfp.s[first + i] = arm11_read32(c, a + 4 * i);
        else arm11_write32(c, a + 4 * i, c->vfp.s[first + i]);
    }
    if (W && rn != 15) c->r[rn] = U ? base + imm * 4 : base - imm * 4;
}

/* FMSR/FMRS, FMDLR/FMRDL/FMDHR/FMRDH, FMXR/FMRX (FPSID, FPSCR, FPEXC), FMSTAT */
void vfp_reg_transfer(arm11 *c, u32 op) {
    int dbl = (op >> 8) & 1, L = (op >> 20) & 1, rd = (op >> 12) & 15;
    u32 opc = (op >> 21) & 7, Fn = (op >> 16) & 15, N = (op >> 7) & 1;

    if (!dbl && opc == 7) {   /* system registers; FPEXC works with the VFP disabled */
        if (Fn != 8 && !vfp_enabled(c, op)) return;
        if (L) {
            u32 v;
            switch (Fn) {
            case 0: v = 0x410120B4u; break;   /* FPSID: ARM, VFPv2, VFP11 */
            case 1:
                if (c->fp_loaded) sync_flags(c);
                v = c->fpscr;
                if (rd == 15) {   /* FMSTAT */
                    c->cpsr = (c->cpsr & 0x0FFFFFFFu) | (v & 0xF0000000u);
                    return;
                }
                break;
            case 8: v = c->fpexc; break;
            default: arm11_undefined(c, op); return;
            }
            c->r[rd] = v;
        } else {
            u32 v = c->r[rd];
            switch (Fn) {
            case 0: break;
            case 1:
                c->fpscr = v & FPSCR_WRITABLE;
                if (c->fp_loaded) apply_fpscr(c);
                break;
            case 8: c->fpexc = v & 0xC0000000u; break;
            default: arm11_undefined(c, op); return;
            }
        }
        return;
    }
    if (!vfp_enabled(c, op)) return;
    u32 *reg;
    if (!dbl && opc == 0) reg = &c->vfp.s[Fn << 1 | N];
    else if (dbl && opc <= 1 && !N) reg = &c->vfp.s[Fn * 2 + opc];
    else { arm11_undefined(c, op); return; }
    if (L) c->r[rd] = *reg;
    else *reg = c->r[rd];
}

/* FMDRR/FMRRD (cp11: Dm), FMSRR/FMRRS (cp10: Sm, Sm+1) */
void vfp_two_reg(arm11 *c, u32 op) {
    if (!vfp_enabled(c, op)) return;
    int dbl = (op >> 8) & 1, L = (op >> 20) & 1;
    int rt = (op >> 12) & 15, rt2 = (op >> 16) & 15;
    u32 Fm = op & 15, M = (op >> 5) & 1;
    if ((op & 0xD0) != 0x10) { arm11_undefined(c, op); return; }
    int lo;
    if (dbl) {
        if (M) { arm11_undefined(c, op); return; }
        lo = (int)Fm * 2;
    } else {
        lo = (int)(Fm << 1 | M);
        if (lo == 31) { arm11_undefined(c, op); return; }
    }
    if (L) {
        c->r[rt] = c->vfp.s[lo];
        c->r[rt2] = c->vfp.s[lo + 1];
    } else {
        c->vfp.s[lo] = c->r[rt];
        c->vfp.s[lo + 1] = c->r[rt2];
    }
}
