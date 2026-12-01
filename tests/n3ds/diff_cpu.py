#!/usr/bin/env python3
"""Differential test of the 3DS ARM11 core (core/n3ds/arm11.c, vfp.c) against Unicorn.

Random instructions from every encoding class run one at a time on both, from the same
registers, flags, VFP state and memory; then everything is compared. Unicorn is only the
oracle here, it isn't part of Spark Play.

    python3 -m venv ~/.cache/sparkplay-oracle
    ~/.cache/sparkplay-oracle/bin/pip install unicorn capstone
    make -C . n3ds-shim
    ~/.cache/sparkplay-oracle/bin/python tests/n3ds/diff_cpu.py [-n 2000] [-s SEED] [-c CLASS] [-v]

Exits 1 if anything differs.
"""
import argparse
import ctypes
import os
import random
import sys

from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_INTR, UC_ERR_FETCH_UNMAPPED, \
    UC_ERR_INSN_INVALID
from unicorn import arm_const as A

try:
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB
except ImportError:  # only for printing mismatches
    Cs = None

HERE = os.path.dirname(os.path.abspath(__file__))
SHIM = os.path.join(HERE, "..", "..", "build", "n3ds_cpu_shim.so")

BASE, SIZE = 0x00100000, 0x00100000
CODE = 0x00100000
DATA = 0x00180000
WIN_LO, WIN_HI = DATA - 0x8000, DATA + 0x8000   # every generated access lands in here
NWORDS = 51  # r0-r15, cpsr, fpscr, fpexc, s0-s31
CPSR_MASK = 0xF80F0020
FPSCR_CMP = ~0x80 & 0xFFFFFFFF   # IDC isn't modelled
FPSCR_WRITABLE = 0xF3F79F9F
VECTORS = False

rng = random.Random()


# ───────────────────────── the two CPUs ─────────────────────────

class Ours:
    def __init__(self):
        lib = ctypes.CDLL(SHIM)
        lib.t_new.restype = ctypes.c_void_p
        lib.t_mem.restype = ctypes.c_void_p
        lib.t_mem.argtypes = [ctypes.c_void_p]
        lib.t_set.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32)]
        lib.t_get.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32)]
        lib.t_status.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32)]
        lib.t_run.argtypes = [ctypes.c_void_p, ctypes.c_longlong]
        lib.t_run.restype = ctypes.c_longlong
        self.lib = lib
        self.t = lib.t_new()
        self.mem = lib.t_mem(self.t)

    def write(self, addr, data):
        ctypes.memmove(self.mem + addr - BASE, data, len(data))

    def read(self, addr, n):
        return ctypes.string_at(self.mem + addr - BASE, n)

    def run(self, state, count):
        buf = (ctypes.c_uint32 * NWORDS)(*state)
        self.lib.t_set(self.t, buf)
        self.lib.t_run(self.t, count)
        self.lib.t_get(self.t, buf)
        st = (ctypes.c_uint32 * 5)()
        self.lib.t_status(self.t, st)
        return list(buf), {"faults": st[0], "svc": st[1], "undef": st[2], "bkpt": st[3],
                           "svc_imm": st[4]}


class Ref:
    def __init__(self):
        uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        uc.ctl_set_cpu_model(A.UC_CPU_ARM_11MPCORE)
        uc.mem_map(BASE, SIZE)
        uc.hook_add(UC_HOOK_INTR, self._intr)
        self.uc = uc
        self.intr = None
        self.R = [getattr(A, f"UC_ARM_REG_R{i}") for i in range(13)] + [A.UC_ARM_REG_SP, A.UC_ARM_REG_LR]
        self.S = [getattr(A, f"UC_ARM_REG_S{i}") for i in range(32)]

    def _intr(self, uc, intno, user):
        self.intr = intno
        uc.emu_stop()

    def write(self, addr, data):
        self.uc.mem_write(addr, bytes(data))
        if addr < CODE + 0x1000 and addr + len(data) > CODE:
            self.uc.ctl_remove_cache(CODE, CODE + 0x1000)   # the old code's translation

    def read(self, addr, n):
        return bytes(self.uc.mem_read(addr, n))

    def run(self, state, count):
        uc = self.uc
        self.intr = None
        thumb = bool(state[16] & 0x20)
        uc.reg_write(A.UC_ARM_REG_CPSR, (state[16] & CPSR_MASK & ~0x20) | 0x10)
        for i, r in enumerate(self.R):
            uc.reg_write(r, state[i])
        uc.reg_write(A.UC_ARM_REG_FPEXC, state[18])
        uc.reg_write(A.UC_ARM_REG_FPSCR, state[17])
        for i, r in enumerate(self.S):
            uc.reg_write(r, state[19 + i])
        err = None
        try:
            uc.emu_start(state[15] | (1 if thumb else 0), 0xFFFFFFFF, count=count)
        except UcError as e:
            err = e
        out = [uc.reg_read(r) for r in self.R]
        out.append(uc.reg_read(A.UC_ARM_REG_PC))
        out.append(uc.reg_read(A.UC_ARM_REG_CPSR))
        out.append(uc.reg_read(A.UC_ARM_REG_FPSCR))
        out.append(uc.reg_read(A.UC_ARM_REG_FPEXC))
        out += [uc.reg_read(r) for r in self.S]
        return out, {"intr": self.intr, "err": err}


# ───────────────────────── random values ─────────────────────────

INTS = [0, 1, 2, 0x7F, 0x80, 0xFF, 0x7FFF, 0x8000, 0xFFFF, 0x10000, 0x7FFFFFFF, 0x80000000,
        0xFFFFFFFF, 0xFFFFFFFE, 0x80000001, 31, 32, 33]
F32 = [0, 0x80000000, 0x3F800000, 0xBF800000, 0x7F800000, 0xFF800000, 0x7FC00000, 0xFFC00001,
       0x7FA00000, 0xFF800001, 0x00000001, 0x807FFFFF, 0x00800000, 0x7F7FFFFF, 0x4B000000,
       0x4F000000, 0x4F800000, 0xCF000000, 0x3F000000, 0x3FC00000, 0x40490FDB]
F64 = [0, 1 << 63, 0x3FF0000000000000, 0xBFF0000000000000, 0x7FF0000000000000,
       0xFFF0000000000000, 0x7FF8000000000000, 0x7FF4000000000000, 0xFFF8000000000123,
       0x0000000000000001, 0x800FFFFFFFFFFFFF, 0x0010000000000000, 0x7FEFFFFFFFFFFFFF,
       0x41E0000000000000, 0x41F0000000000000, 0xC1E0000000000000, 0x3FE0000000000000,
       0x3FE0000000000001, 0x41DFFFFFFFC00000, 0x400921FB54442D18, 0x3810000000000000,
       0x380FFFFFFFFFFFFF, 0x47EFFFFFE0000000]


def rint():
    k = rng.random()
    if k < 0.3:
        return rng.choice(INTS)
    if k < 0.45:
        return rng.randrange(0, 64)
    return rng.getrandbits(32)


def rf32():
    k = rng.random()
    if k < 0.35:
        return rng.choice(F32)
    if k < 0.75:   # ordinary numbers near 1
        return (rng.getrandbits(1) << 31) | ((rng.randrange(110, 145)) << 23) | rng.getrandbits(23)
    return rng.getrandbits(32)


def rf64():
    k = rng.random()
    if k < 0.35:
        return rng.choice(F64)
    if k < 0.75:
        return (rng.getrandbits(1) << 63) | (rng.randrange(1000, 1050) << 52) | rng.getrandbits(52)
    return rng.getrandbits(64)


def rfpscr(vector=False, dbl=False):
    f = rng.getrandbits(4) << 28 | rng.choice([0, 0, 0x1F]) & rng.getrandbits(5)
    f |= rng.getrandbits(2) << 22            # rounding mode
    if rng.random() < 0.3:
        f |= 1 << 24                         # FZ
    if rng.random() < 0.3:
        f |= 1 << 25                         # DN
    # Unicorn's short vectors (QEMU 5) are wrong: STRIDE=0b11 steps by 4, and double vectors
    # re-read results, so vector mode is checked against the ARM ARM in tests/n3ds/vfp_vec.py
    if vector and VECTORS and rng.random() < 0.6:
        bank = 4 if dbl else 8
        stride = rng.choice([1, 2])
        length = rng.randrange(2, bank // stride + 1)
        f |= (length - 1) << 16 | (3 if stride == 2 else 0) << 20
    return f


def reg(*no):
    return rng.choice([r for r in range(15) if r not in no])


def cond():
    return 0xE if rng.random() < 0.6 else rng.randrange(15)


def base_addr(align=4, strict=False):
    a = DATA + rng.randrange(-0x200, 0x200)
    if strict or rng.random() < 0.85:
        a &= ~(align - 1)
    return a


# ───────────────────────── ARM generators ─────────────────────────
# Each returns (words, {reg: value} overrides, extra) with only defined (non-UNPREDICTABLE)
# encodings.

def g_dp_imm():
    opc = rng.randrange(16)
    s = 1 if 8 <= opc <= 11 else rng.getrandbits(1)
    rn = 0 if opc in (13, 15) else reg()
    rd = 0 if 8 <= opc <= 11 else reg()
    return [cond() << 28 | 1 << 25 | opc << 21 | s << 20 | rn << 16 | rd << 12 | rng.getrandbits(12)], {}


def g_dp_shimm():
    opc = rng.randrange(16)
    s = 1 if 8 <= opc <= 11 else rng.getrandbits(1)
    rn = 0 if opc in (13, 15) else reg()
    rd = 0 if 8 <= opc <= 11 else reg()
    return [cond() << 28 | opc << 21 | s << 20 | rn << 16 | rd << 12 | rng.getrandbits(5) << 7 |
            rng.getrandbits(2) << 5 | reg()], {}


def g_dp_shreg():
    opc = rng.randrange(16)
    s = 1 if 8 <= opc <= 11 else rng.getrandbits(1)
    rn = 0 if opc in (13, 15) else reg()
    rd = 0 if 8 <= opc <= 11 else reg()
    rs = reg()
    ov = {rs: rng.choice([rng.randrange(0, 40), rng.getrandbits(32), rng.randrange(0, 256)])}
    return [cond() << 28 | opc << 21 | s << 20 | rn << 16 | rd << 12 | rs << 8 |
            rng.getrandbits(2) << 5 | 1 << 4 | reg()], ov


def g_mul():
    sub = rng.choice([0, 1, 2, 4, 5, 6, 7])
    s = rng.getrandbits(1) if sub != 2 else 0
    rd = reg()
    rn = reg(rd) if sub >= 2 else (reg() if sub == 1 else 0)
    return [cond() << 28 | sub << 21 | s << 20 | rd << 16 | rn << 12 | reg() << 8 | 0x90 | reg()], {}


def g_smulxy():
    sub = rng.randrange(4)
    x, y = rng.getrandbits(1), rng.getrandbits(1)
    rd = reg()
    if sub == 2:
        rn = reg(rd)
    elif sub == 3 or (sub == 1 and x):
        rn = 0
    else:
        rn = reg()
    return [cond() << 28 | 0x01000080 | sub << 21 | rd << 16 | rn << 12 | reg() << 8 | y << 6 |
            x << 5 | reg()], {}


def g_misc():
    k = rng.randrange(5)
    c = cond() << 28
    if k == 0:
        return [c | 0x016F0F10 | reg() << 12 | reg()], {}                       # CLZ
    if k == 1:
        return [c | 0x01000050 | rng.randrange(4) << 21 | reg() << 16 | reg() << 12 | reg()], {}
    if k == 2:
        return [c | 0x010F0000 | reg() << 12], {}                               # MRS
    if k == 3:
        return [c | 0x0120F000 | rng.choice([1, 2, 3]) << 18 | reg()], {}       # MSR reg
    return [c | 0x0320F000 | rng.choice([1, 2, 3]) << 18 | rng.getrandbits(12)], {}  # MSR imm


def g_sdt_imm():
    p, u, b, w, l = (rng.getrandbits(1) for _ in range(5))
    if not p:
        w = 0   # post-indexed W=1 is the T form
    rn = reg()
    rd = reg(rn) if (w or not p) else reg()
    return [cond() << 28 | 0x04000000 | p << 24 | u << 23 | b << 22 | w << 21 | l << 20 |
            rn << 16 | rd << 12 | rng.getrandbits(12)], {rn: base_addr(1 if b else 4)}


def g_sdt_reg():
    p, u, b, w, l = (rng.getrandbits(1) for _ in range(5))
    if not p:
        w = 0
    rn = reg()
    rm = reg(rn)
    rd = reg(rn) if (w or not p) else reg()
    sh = rng.randrange(3)
    amt = rng.randrange(4) if sh == 0 else rng.randrange(32)
    ov = {rn: base_addr(1 if b else 4), rm: rng.randrange(0, 0x800) & (~3 if not b else ~0)}
    if rd == rm and not l:
        ov[rm] = ov[rm]   # storing the offset register is fine
    return [cond() << 28 | 0x06000000 | p << 24 | u << 23 | b << 22 | w << 21 | l << 20 |
            rn << 16 | rd << 12 | amt << 7 | sh << 5 | rm], ov


def g_hdt():
    p, u, i, w, l = (rng.getrandbits(1) for _ in range(5))
    if not p:
        w = 0
    sh = rng.randrange(1, 4)
    rn = reg()
    dual = not l and sh >= 2
    if dual:
        rd = rng.choice([r for r in range(0, 14, 2) if r != rn and r + 1 != rn])
    else:
        rd = reg(rn) if (w or not p) else reg()
    if i:
        off = rng.getrandbits(8) & (~3 if dual else ~0)
        lo = (off >> 4) << 8 | off & 15
        ov = {}
    else:
        rm = reg(rn, rd, rd + 1) if dual else reg(rn)
        lo = rm
        ov = {rm: rng.randrange(0, 0x100) & ~(3 if dual else 0)}
    ov[rn] = base_addr(4, True) if dual else base_addr(2)
    return [cond() << 28 | p << 24 | u << 23 | i << 22 | w << 21 | l << 20 | rn << 16 | rd << 12 |
            1 << 7 | sh << 5 | 1 << 4 | lo], ov


def g_bdt():
    p, u, w, l = (rng.getrandbits(1) for _ in range(4))
    rn = reg(13) if rng.random() < 0.7 else 13
    lst = rng.getrandbits(16) & (0xFFFF if l else 0x7FFF)
    if w:
        lst &= ~(1 << rn)
    if lst == 0:
        lst = 1 << reg(rn)
    return [cond() << 28 | 0x08000000 | p << 24 | u << 23 | w << 21 | l << 20 | rn << 16 | lst], \
        {rn: base_addr(4, True)}


def g_swp():
    b = rng.getrandbits(1)
    rn = reg()
    rd, rm = reg(rn), reg(rn)
    return [cond() << 28 | 0x01000090 | b << 22 | rn << 16 | rd << 12 | rm], {rn: base_addr(4, not b)}


def g_branch():
    k = rng.randrange(4)
    c = cond() << 28
    if k == 0:
        return [c | 0x0A000000 | rng.getrandbits(1) << 24 | rng.getrandbits(24)], {}
    if k == 1:
        return [0xFA000000 | rng.getrandbits(1) << 24 | rng.getrandbits(24)], {}
    rm = reg()
    return [c | 0x012FFF10 | (0x20 if k == 3 else 0) | rm], {rm: rng.getrandbits(32)}


def g_parallel():
    kind = rng.choice([1, 2, 3, 5, 6, 7])
    fn = rng.choice([0, 1, 2, 3, 4, 7])
    return [cond() << 28 | 0x06000F10 | kind << 20 | reg() << 16 | reg() << 12 | fn << 5 | reg()], {}


def g_packsat():
    c = cond() << 28
    rd, rm, rn = reg(), reg(), reg()
    k = rng.randrange(10)
    if k == 0:   # PKHBT / PKHTB
        return [c | 0x06800010 | rn << 16 | rd << 12 | rng.getrandbits(5) << 7 |
                rng.getrandbits(1) << 6 | rm], {}
    if k == 1:   # SSAT / USAT
        return [c | rng.choice([0x06A00010, 0x06E00010]) | rng.getrandbits(5) << 16 | rd << 12 |
                rng.getrandbits(5) << 7 | rng.getrandbits(1) << 6 | rm], {}
    if k == 2:   # SSAT16 / USAT16
        return [c | rng.choice([0x06A00F30, 0x06E00F30]) | rng.getrandbits(4) << 16 | rd << 12 | rm], {}
    if k == 3:   # SEL
        return [c | 0x06800FB0 | rn << 16 | rd << 12 | rm], {}
    if k == 4:   # REV, REV16, REVSH
        return [c | rng.choice([0x06BF0F30, 0x06BF0FB0, 0x06FF0FB0]) | rd << 12 | rm], {}
    ext = rng.choice([0x06800070, 0x06A00070, 0x06B00070, 0x06C00070, 0x06E00070, 0x06F00070])
    if rng.random() < 0.4:
        rn = 15
    return [c | ext | rn << 16 | rd << 12 | rng.randrange(4) << 10 | rm], {}


def g_mediamul():
    c = cond() << 28
    k = rng.randrange(4)
    rd, rm, rn = reg(), reg(), reg()
    if k == 0:   # SMLAD/SMLSD (SMUAD/SMUSD with Ra = 15)
        ra = 15 if rng.random() < 0.4 else reg()
        return [c | 0x07000010 | rd << 16 | ra << 12 | rm << 8 | rng.getrandbits(1) << 6 |
                rng.getrandbits(1) << 5 | rn], {}
    if k == 1:   # SMLALD/SMLSLD
        ra = reg(rd)
        return [c | 0x07400010 | rd << 16 | ra << 12 | rm << 8 | rng.getrandbits(1) << 6 |
                rng.getrandbits(1) << 5 | rn], {}
    if k == 2:   # SMMLA/SMMUL/SMMLS
        sub = rng.choice([0, 6])
        ra = 15 if sub == 0 and rng.random() < 0.4 else reg()
        return [c | 0x07500010 | rd << 16 | ra << 12 | rm << 8 | sub << 5 |
                rng.getrandbits(1) << 5 | rn], {}
    ra = 15 if rng.random() < 0.4 else reg()   # USAD8 / USADA8
    return [c | 0x07800010 | rd << 16 | ra << 12 | rm << 8 | rn], {}


def g_svc():
    return [cond() << 28 | 0x0F000000 | rng.getrandbits(24)], {}


# VFP
def vfp_regs(dbl, vector_ok):
    if dbl:
        return rng.randrange(16), 0, rng.randrange(16), 0, rng.randrange(16), 0
    d, n, m = rng.randrange(32), rng.randrange(32), rng.randrange(32)
    return d >> 1, d & 1, n >> 1, n & 1, m >> 1, m & 1


def g_vfp_arith():
    dbl = rng.getrandbits(1)
    opc = rng.randrange(9)
    p, q, r, s = opc >> 3 & 1, opc >> 2 & 1, opc >> 1 & 1, opc & 1
    Fd, D, Fn, N, Fm, M = vfp_regs(dbl, True)
    op = cond() << 28 | 0x0E000A00 | p << 23 | D << 22 | q << 21 | r << 20 | Fn << 16 | Fd << 12 | \
        dbl << 8 | N << 7 | s << 6 | M << 5 | Fm
    return [op], {}, {"fpscr": rfpscr(True, bool(dbl))}


def g_vfp_ext():
    dbl = rng.getrandbits(1)
    ext = rng.choice([0, 1, 2, 3, 8, 9, 10, 11, 15, 16, 17, 24, 25, 26, 27])
    Fd, D, _, _, Fm, M = vfp_regs(dbl, ext <= 3)
    if dbl and ext == 15:    # FCVTSD: single destination
        d = rng.randrange(32)
        Fd, D = d >> 1, d & 1
    elif not dbl and ext == 15:   # FCVTDS: double destination
        Fd, D = rng.randrange(16), 0
    if ext in (16, 17):      # integer source is a single register
        m = rng.randrange(32)
        Fm, M = m >> 1, m & 1
        if dbl:
            D = 0
    if ext >= 24:            # integer destination is a single register
        d = rng.randrange(32)
        Fd, D = d >> 1, d & 1
    if ext in (10, 11):
        Fm, M = 0, 0
    op = cond() << 28 | 0x0EB00A40 | D << 22 | (ext >> 1) << 16 | Fd << 12 | dbl << 8 | \
        (ext & 1) << 7 | M << 5 | Fm
    return [op], {}, {"fpscr": rfpscr(ext <= 3, bool(dbl))}


def near_min_normal(dbl):
    """A value within a few ulps of +-the smallest normal (either side), or a tiny denormal"""
    mbits, emin = (52, 1 << 52) if dbl else (23, 1 << 23)
    k = rng.random()
    if k < 0.7:
        v = emin + rng.randrange(-8, 8)
    else:
        v = rng.randrange(1, 256)
    return (rng.getrandbits(1) << (63 if dbl else 31)) | v


def near_one(dbl):
    one = 0x3FF0000000000000 if dbl else 0x3F800000
    return one + rng.randrange(-4, 4) | (rng.getrandbits(1) << (63 if dbl else 31))


def g_vfp_tiny():
    """Arithmetic whose exact result is right around the smallest normal: ARM decides
    underflow before rounding, the host after, and vfp.c fixes that up"""
    dbl = rng.getrandbits(1)
    opc = rng.choice([0, 1, 2, 3, 4, 5, 6, 7, 8])
    p, q, r, s = opc >> 3 & 1, opc >> 2 & 1, opc >> 1 & 1, opc & 1
    Fd, Fn, Fm = 0, 1, 2      # s0/s1/s2 or d0/d1/d2
    if opc in (6, 7):         # add/sub: a near-minimum value plus or minus a tiny one
        vn, vm = near_min_normal(dbl), near_min_normal(dbl)
    elif opc == 8:            # divide a near-minimum value by a number near 1
        vn, vm = near_min_normal(dbl), near_one(dbl)
    else:                     # products (and the multiply-accumulates)
        vn, vm = near_one(dbl), near_min_normal(dbl)
        if rng.random() < 0.5:
            vn, vm = vm, vn
    vd = near_min_normal(dbl) if rng.random() < 0.5 else 0
    if dbl:
        regs = {0: vd, 1: vn, 2: vm}
        op = cond() << 28 | 0x0E000B00 | p << 23 | q << 21 | r << 20 | Fn << 16 | \
            Fd << 12 | s << 6 | Fm
    else:
        regs = {0: vd, 1: vn, 2: vm}
        op = cond() << 28 | 0x0E000A00 | p << 23 | q << 21 | r << 20 | (Fn >> 1) << 16 | \
            (Fn & 1) << 7 | (Fd >> 1) << 12 | (Fd & 1) << 22 | s << 6 | (Fm >> 1) | (Fm & 1) << 5
    return [op], {}, {"fpscr": rfpscr() & ~0x00370000, "dbl": dbl, "regs": regs}


def g_vfp_ldst():
    dbl = rng.getrandbits(1)
    l = rng.getrandbits(1)
    rn = reg()
    c = cond() << 28
    if rng.random() < 0.5:   # FLDS/FSTS/FLDD/FSTD
        d = rng.randrange(16 if dbl else 32)
        Fd, D = (d, 0) if dbl else (d >> 1, d & 1)
        return [c | 0x0D000A00 | rng.getrandbits(1) << 23 | D << 22 | l << 20 | rn << 16 |
                Fd << 12 | dbl << 8 | rng.getrandbits(8)], {rn: base_addr(4, True)}
    mode = rng.randrange(3)   # IA, IA!, DB!
    p, u, w = [(0, 1, 0), (0, 1, 1), (1, 0, 1)][mode]
    if dbl:
        first = rng.randrange(16)
        count = rng.randrange(1, 17 - first) * 2 + (1 if rng.random() < 0.2 else 0)
        Fd, D = first, 0
    else:
        first = rng.randrange(32)
        count = rng.randrange(1, 33 - first)
        Fd, D = first >> 1, first & 1
    return [c | 0x0C000A00 | p << 24 | u << 23 | D << 22 | w << 21 | l << 20 | rn << 16 |
            Fd << 12 | dbl << 8 | count], {rn: base_addr(4, True)}


def g_vfp_xfer():
    c = cond() << 28
    k = rng.randrange(7)
    rd = reg()
    l = rng.getrandbits(1)
    if k == 0:   # FMSR/FMRS
        n = rng.randrange(32)
        return [c | 0x0E000A10 | l << 20 | (n >> 1) << 16 | rd << 12 | (n & 1) << 7], {}
    if k == 1:   # FMDLR/FMRDL/FMDHR/FMRDH
        return [c | 0x0E000B10 | rng.getrandbits(1) << 21 | l << 20 | rng.randrange(16) << 16 |
                rd << 12], {}
    if k == 2:   # FMRX FPSCR
        return [c | 0x0EF10A10 | rd << 12], {}
    if k == 3:   # FMSTAT
        return [c | 0x0EF1FA10], {}
    if k == 4:   # FMXR FPSCR (only bits both keep)
        return [c | 0x0EE10A10 | rd << 12], {rd: rng.getrandbits(32) & 0xF3C00000 | rng.getrandbits(5)}
    rt = reg()
    rt2 = reg(rt) if l else reg()
    if k == 5:   # FMDRR/FMRRD
        return [c | 0x0C400B10 | l << 20 | rt2 << 16 | rt << 12 | rng.randrange(16)], {}
    m = rng.randrange(31)
    return [c | 0x0C400A10 | l << 20 | rt2 << 16 | rt << 12 | (m & 1) << 5 | m >> 1], {}


# ───────────────────────── Thumb generators ─────────────────────────

def lreg(*no):
    return rng.choice([r for r in range(8) if r not in no])


def t_shift_add():
    if rng.random() < 0.5:
        return [rng.randrange(3) << 11 | rng.getrandbits(11)], {}
    return [0x1800 | rng.getrandbits(11)], {}


def t_imm8():
    return [0x2000 | rng.getrandbits(13)], {}


def t_alu():
    return [0x4000 | rng.getrandbits(10)], {}


def t_hireg():
    op = rng.randrange(4)
    if op == 3:
        rm = reg()
        return [0x4700 | rng.getrandbits(1) << 7 | rm << 3], {rm: rng.getrandbits(32)}
    while True:
        rd, rm = reg(), reg()
        if op == 2 or rd >= 8 or rm >= 8:
            break
    return [0x4400 | op << 8 | (rd >> 3) << 7 | rm << 3 | rd & 7], {}


def t_ldr_pc():
    return [0x4800 | rng.getrandbits(11)], {}


def t_ldst_reg():
    rn = lreg()
    rm = lreg(rn)
    rd = lreg()
    o = rng.randrange(8)
    align = [4, 2, 1, 1, 4, 2, 1, 2][o]
    return [0x5000 | o << 9 | rm << 6 | rn << 3 | rd], {rn: base_addr(align), rm: rng.randrange(0x100) & ~(align - 1)}


def t_ldst_imm():
    rn = lreg()
    k = rng.randrange(3)
    if k == 2:
        return [0x8000 | rng.getrandbits(1) << 11 | rng.getrandbits(5) << 6 | rn << 3 | lreg()], {rn: base_addr(2)}
    return [0x6000 | k << 12 | rng.getrandbits(1) << 11 | rng.getrandbits(5) << 6 | rn << 3 | lreg()], \
        {rn: base_addr(1 if k else 4)}


def t_sp():
    k = rng.randrange(5)
    if k == 0:
        return [0x9000 | rng.getrandbits(11)], {13: base_addr(4)}
    if k == 1:
        return [0xA000 | rng.getrandbits(12)], {}
    if k == 2:
        return [0xB000 | rng.getrandbits(8)], {}
    if k == 3:
        return [0xB400 | (rng.getrandbits(9) or 1)], {13: base_addr(4, True)}
    return [0xBC00 | (rng.getrandbits(9) or 1)], {13: base_addr(4, True)}


def t_misc():
    if rng.random() < 0.5:
        return [0xB200 | rng.getrandbits(6)], {}
    return [0xBA00 | rng.choice([0, 1, 3]) << 6 | rng.getrandbits(6)], {}


def t_ldstm():
    rn = lreg()
    l = rng.getrandbits(1)
    lst = rng.getrandbits(8) or 1
    if not l:
        lst &= ~(1 << rn)
        lst = lst or (1 << lreg(rn))
    return [0xC000 | l << 11 | rn << 8 | lst], {rn: base_addr(4, True)}


def t_branch():
    k = rng.randrange(4)
    if k == 0:
        return [0xD000 | rng.randrange(14) << 8 | rng.getrandbits(8)], {}
    if k == 1:
        return [0xE000 | rng.getrandbits(11)], {}
    if k == 2:
        return [0xF000 | rng.getrandbits(11), 0xF800 | rng.getrandbits(11)], {}
    return [0xF000 | rng.getrandbits(11), 0xE800 | rng.getrandbits(10) << 1], {}


def t_svc():
    return [0xDF00 | rng.getrandbits(8)], {}


def g_random():
    return [rng.getrandbits(32)], {}


def t_random():
    w = rng.getrandbits(16)
    if w >> 11 in (0x1D, 0x1E, 0x1F):   # BL/BLX halves: a pair is in t_branch
        w &= 0xBFFF
    return [w], {}


ARM_CLASSES = {
    "random": g_random,
    "dp_imm": g_dp_imm, "dp_shimm": g_dp_shimm, "dp_shreg": g_dp_shreg, "mul": g_mul,
    "smulxy": g_smulxy, "misc": g_misc, "sdt_imm": g_sdt_imm, "sdt_reg": g_sdt_reg,
    "hdt": g_hdt, "bdt": g_bdt, "swp": g_swp, "branch": g_branch, "parallel": g_parallel,
    "packsat": g_packsat, "mediamul": g_mediamul, "svc": g_svc, "vfp_arith": g_vfp_arith,
    "vfp_ext": g_vfp_ext, "vfp_tiny": g_vfp_tiny, "vfp_ldst": g_vfp_ldst, "vfp_xfer": g_vfp_xfer,
}
THUMB_CLASSES = {
    "t_random": t_random,
    "t_shift_add": t_shift_add, "t_imm8": t_imm8, "t_alu": t_alu, "t_hireg": t_hireg,
    "t_ldr_pc": t_ldr_pc, "t_ldst_reg": t_ldst_reg, "t_ldst_imm": t_ldst_imm, "t_sp": t_sp,
    "t_misc": t_misc, "t_ldstm": t_ldstm, "t_branch": t_branch, "t_svc": t_svc,
}


# ───────────────────────── running a case ─────────────────────────

def bits(w, hi, lo):
    return (w >> lo) & ((1 << (hi - lo + 1)) - 1)


def unpredictable(w, thumb):
    """True when the ARM ARM (ARMv6, user mode) calls this encoding UNPREDICTABLE: a
    should-be-zero/one field is wrong, or PC is used where it isn't allowed. Real CPUs differ
    there (Unicorn undefs many of them, an ARM11 mostly runs them), so any outcome is fine."""
    if thumb:
        if (w & 0xFF00) == 0x4700:                    # BX/BLX Rm: bits 2-0 SBZ, BLX pc
            return bool(w & 7) or (w & 0xF8) == 0xF8
        if (w & 0xFC00) == 0x4400 and not (w & 0xC0):  # hi-reg ADD/CMP/MOV with two low regs
            return bits(w, 9, 8) in (0, 1)            # (MOV low to low is fine on ARMv6)
        if (w & 0xF600) == 0xB400 or (w & 0xF000) == 0xC000:
            return bits(w, 8, 0) == 0 if (w & 0xF600) == 0xB400 else bits(w, 7, 0) == 0
        return False
    if bits(w, 31, 28) == 0xF:
        if bits(w, 27, 20) == 0x10:                      # CPS (a NOP in user mode), SETEND
            if w & 0x10000:
                return (w & 0xFFFFFDFF) != 0xF1010000
            imod, m = bits(w, 19, 18), w & 0x20000
            return imod == 1 or (imod == 0 and not m) or bits(w, 15, 9) or w & 0x20 or \
                (not m and bits(w, 4, 0))
        return False
    if bits(w, 27, 25) == 6 and bits(w, 11, 9) == 5 and w & (1 << 21) and bits(w, 19, 16) == 15:
        return True                                      # VFP load/store multiple, pc writeback
    if bits(w, 27, 24) == 0xE and bits(w, 11, 9) == 5 and not w & 0x10 and \
            (w & 0x00B00040) == 0x00B00040 and bits(w, 19, 17) == 2:
        return bits(w, 3, 0) != 0 or (w & 0x20) != 0       # FCMPZ/FCMPEZ: Fm SBZ
    if bits(w, 27, 24) == 0xE and bits(w, 11, 9) == 5 and w & 0x10:
        return bits(w, 6, 5) != 0 or bits(w, 3, 0) != 0    # VFP register transfers: SBZ
    op, lo4 = bits(w, 27, 20), bits(w, 7, 4)
    rn, rd, rs, rm = bits(w, 19, 16), bits(w, 15, 12), bits(w, 11, 8), bits(w, 3, 0)
    misc = (op & 0xF9) == 0x10 and (not lo4 & 8 or lo4 & 9 == 8)
    extra = op < 0x20 and lo4 & 9 == 9 and not misc
    if (op & 0xFB) == 0x32 or misc and lo4 == 0:          # MSR imm/reg, MRS
        if op & 0x04:
            return True                                   # SPSR: user mode has none
        if op & 2:
            return rd != 15 or (not op & 0x20 and bits(w, 11, 4) != 0)
        return rn != 15 or bits(w, 11, 0) != 0 or rd == 15
    if op < 0x40 and not misc and not extra:            # data processing
        opc, s = bits(w, 24, 21), w & (1 << 20)
        if opc in (8, 9, 10, 11) and not s:
            return False                                 # MSR/hints/MOVW: handled elsewhere
        if op < 0x20 and lo4 & 1 and 15 in (rn, rd, rs, rm):
            return True                                  # register shift with PC
        if opc in (8, 9, 10, 11) and rd:
            return True                                  # TST/TEQ/CMP/CMN: Rd SBZ
        if opc in (13, 15) and rn:
            return True                                  # MOV/MVN: Rn SBZ
        return bool(s) and rd == 15                       # MOVS pc etc. need an SPSR
    if misc:
        if lo4 in (1, 2, 3) and op == 0x12:               # BX, BXJ, BLX reg
            return bits(w, 19, 8) != 0xFFF or (lo4 == 3 and rm == 15)
        if lo4 == 1 and op == 0x16:                       # CLZ
            return rn != 15 or rs != 15 or 15 in (rd, rm)
        if lo4 == 5:                                      # QADD etc.
            return rs != 0 or 15 in (rn, rd, rm)
        if lo4 & 9 == 8:                                  # signed 16-bit multiplies
            if op == 0x16 or (op == 0x12 and lo4 & 2):    # SMULxy, SMULWy: Rd field SBZ
                return rd != 0 or 15 in (rn, rs, rm)
            return 15 in (rn, rd, rs, rm) or (op == 0x14 and rn == rd)
        return False
    if extra:
        sh = bits(lo4, 2, 1)
        if sh == 0:
            if op < 0x10:                                 # multiplies
                if op >> 1 in (0, ) and rd:               # MUL: Rd field SBZ
                    return True
                if op >> 1 == 2 and rd == rn:              # UMAAL with RdHi == RdLo
                    return True
                return 15 in (rn, rd, rs, rm) or (op >= 8 and rn == rd)
            if op & 0xFB == 0x10:                          # SWP/SWPB
                return rs != 0 or 15 in (rn, rd, rm) or rn in (rd, rm)
            if op & 1:                                     # LDREX, LDREXD, LDREXB, LDREXH
                return rs != 15 or rm != 15 or rn == 15 or rd == 15 or \
                    (op == 0x1B and (rd & 1 or rd == 14))
            return rs != 15 or 15 in (rn, rd, rm) or rd in (rn, rm) or \
                (op == 0x1A and (rm & 1 or rm == 14 or rd == rm + 1))   # STREX*
        p, wb, l, imm = w & (1 << 24), w & (1 << 21), w & (1 << 20), w & (1 << 22)
        if not p and wb:
            return True                                   # LDRHT etc. are ARMv6T2
        if not imm and rs:
            return True                                   # register form: bits 11-8 SBZ
        if not imm and rm == 15:
            return True
        if (not p or wb) and (rn == 15 or (l and rn == rd)):
            return True
        if not l and sh in (2, 3):                        # LDRD/STRD
            return rd & 1 or rd == 14 or ((not p or wb) and rn in (rd, rd + 1)) or \
                (not imm and rm in (rd, rd + 1) and sh == 2)
        return rd == 15
    if (op & 0xE0) == 0x40 or (op & 0xE0) == 0x60 and not lo4 & 1:   # LDR/STR
        p, wb, l = w & (1 << 24), w & (1 << 21), w & (1 << 20)
        if op & 0x20 and rm == 15:
            return True
        if (not p or wb) and (rn == 15 or (l and rn == rd)):
            return True
        return False
    if (op & 0xE0) == 0x60:                               # media (bit 4 set)
        if (op & 0xF8) == 0x60 and (op in (0x60, 0x64) or bits(w, 7, 5) in (5, 6)):
            return False                                  # undefined, not unpredictable
        if (op & 0xF8) == 0x60 or (op == 0x68 and lo4 == 0xB):
            return rs != 15 or 15 in (rn, rd, rm)         # parallel add/sub, SEL: 11-8 SBO
        if op in (0x68, 0x6A, 0x6B, 0x6C, 0x6E, 0x6F) and lo4 == 7:
            return bits(w, 9, 8) != 0 or 15 in (rd, rm)   # extends
        if op in (0x6B, 0x6F) and lo4 in (3, 0xB):
            return rn != 15 or rs != 15 or 15 in (rd, rm)  # REV, REV16, REVSH
        if op in (0x6A, 0x6E) and lo4 == 3:
            return rs != 15 or 15 in (rd, rm)             # SSAT16/USAT16
        if op in (0x6A, 0x6B, 0x6E, 0x6F) and lo4 & 3 == 1:
            return 15 in (rd, rm)                          # SSAT/USAT
        if op == 0x68 and lo4 & 3 == 1:
            return 15 in (rn, rd, rm)                      # PKHBT/PKHTB
        if op in (0x70, 0x75, 0x78):                      # SMLAD.., SMMLA.., USADA8
            if op == 0x75 and lo4 & 0xC == 0xC and rd == 15:
                return True                                # SMMLS needs Ra (there's no SMMUS)
            return 15 in (rn, rs, rm)                      # (Ra = 15 is the no-add form)
        if op == 0x74:                                    # SMLALD/SMLSLD
            return 15 in (rn, rd, rs, rm) or rn == rd
        return False
    if (op & 0xE0) == 0x80:                               # LDM/STM
        if w & (1 << 22):
            return True                                   # user-bank forms need a privileged mode
        if rn == 15 or bits(w, 15, 0) == 0:
            return True
        if w & (1 << 21) and w & (1 << 20) and w & (1 << rn):
            return True                                   # LDM writeback with Rn in the list
        return False
    return False


def V7_ONLY_THUMB(w):
    return (w & 0xF500) == 0xB100 or (w & 0xFF00) == 0xBF00   # CBZ/CBNZ, IT, NOP-hints


def disasm(words, thumb):
    if Cs is None:
        return ""
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB if thumb else CS_MODE_ARM)
    size = 2 if thumb else 4
    code = b"".join(w.to_bytes(size, "little") for w in words)
    return "; ".join(f"{i.mnemonic} {i.op_str}" for i in md.disasm(code, CODE)) or "(?)"


def random_state(thumb, fp):
    st = [rint() for _ in range(15)] + [CODE]
    st.append(rng.getrandbits(5) << 27 | rng.getrandbits(4) << 16 | (0x20 if thumb else 0))
    st.append(fp.get("fpscr", rfpscr()))
    st.append(0x40000000)
    s = []
    for _ in range(16):
        if rng.random() < 0.5:
            v = rf64()
            s += [v & 0xFFFFFFFF, v >> 32]
        else:
            s += [rf32(), rf32()]
    for i, v in fp.get("regs", {}).items():   # preset VFP registers
        if fp.get("dbl"):
            s[2 * i], s[2 * i + 1] = v & 0xFFFFFFFF, v >> 32
        else:
            s[i] = v
    return st + s


NAMES = [f"r{i}" for i in range(13)] + ["sp", "lr", "pc", "cpsr", "fpscr", "fpexc"] + \
    [f"s{i}" for i in range(32)]


def compare(a, b, thumb):
    diffs = []
    for i in range(NWORDS):
        x, y = a[i], b[i]
        if i == 16:
            x, y = x & CPSR_MASK, y & CPSR_MASK
        elif i == 17:
            x, y = x & FPSCR_CMP, y & FPSCR_CMP
        elif i == 18:
            continue
        elif i == 15 and not (b[16] & 0x20) and y & 3 == 2 and x == y & ~3:
            continue   # an interworking jump to ARM code at addr % 4 == 2 is UNPREDICTABLE
        if x != y:
            diffs.append(f"{NAMES[i]}: ours {a[i]:08x} ref {b[i]:08x}")
    return diffs


def run_case(ours, ref, gen, thumb, verbose):
    res = gen()
    words, ov = res[0], res[1]
    fp = res[2] if len(res) > 2 else {}
    st = random_state(thumb, fp)
    for r, v in ov.items():
        st[r] = v & 0xFFFFFFFF
    size = 2 if thumb else 4
    code = b"".join(w.to_bytes(size, "little") for w in words)
    # random bytes after the code (Thumb LDR PC-relative reads them)
    tail = rng.randbytes(0x400)
    for cpu in (ours, ref):
        cpu.write(CODE, code + tail)
    a, sa = ours.run(st, len(words))
    b, sb = ref.run(st, 1)   # every case is one instruction (a Thumb BL pair is one to Unicorn)
    desc = f"{' '.join(f'{w:0{size * 2}x}' for w in words)}  {disasm(words, thumb)}"

    # what each side did: "svc", "undef", "bkpt", "fault" or "ran"
    err = sb["err"].errno if sb["err"] is not None else None
    if sb["intr"] == 2:
        ref_kind = "svc"
    elif sb["intr"] == 1 or err == UC_ERR_INSN_INVALID:
        ref_kind = "undef"
    elif sb["intr"] == 7:
        ref_kind = "bkpt"
    elif sb["intr"] is not None or err not in (None, UC_ERR_FETCH_UNMAPPED):
        ref_kind = "fault"
    else:
        ref_kind = "ran"
    our_kind = "svc" if sa["svc"] else "undef" if sa["undef"] else "bkpt" if sa["bkpt"] else \
        "fault" if sa["faults"] else "ran"
    if thumb and our_kind == "undef" and V7_ONLY_THUMB(words[0]):
        return "undef", None   # Unicorn decodes CBZ/CBNZ/IT and the hints even on an ARMv6 core
    if our_kind == "undef" and (words[0] & 0xFFFFFFFF if not thumb else words[0]) in \
            (0xF1010200, 0xB658):
        return "undef", None   # SETEND BE: our core is little-endian only, on purpose
    unpred = len(words) == 1 and unpredictable(words[0], thumb)
    if ref_kind != our_kind:
        if unpred:
            return "unpred", None
        return "mismatch", f"{desc}\n    ours {our_kind}, ref {ref_kind} ({sb['err'] or sb['intr']})"
    if ref_kind == "svc" and sa["svc_imm"] != (words[0] & (0xFF if thumb else 0xFFFFFF)):
        return "mismatch", f"{desc}\n    svc number {sa['svc_imm']:x}"
    if ref_kind in ("undef", "fault"):
        return ref_kind, None
    if ref_kind in ("svc", "bkpt"):
        return "ok", None

    diffs = compare(a, b, thumb)
    ma, mb = ours.read(WIN_LO, WIN_HI - WIN_LO), ref.read(WIN_LO, WIN_HI - WIN_LO)
    if ma != mb:
        at = next(i for i in range(len(ma)) if ma[i] != mb[i])
        diffs.append(f"memory at {WIN_LO + at:08x}: ours {ma[at:at + 8].hex()} ref {mb[at:at + 8].hex()}")
        ref.write(WIN_LO, ma)
    if not diffs:
        return "ok", None
    if unpred:
        return "unpred", None
    if verbose:
        diffs.append("in: " + " ".join(f"{NAMES[i]}={st[i]:08x}" for i in range(19)))
        if any(n.startswith(("s", "fpscr")) for n in (d.split(":")[0] for d in diffs)):
            diffs.append("in: " + " ".join(f"s{i}={st[19 + i]:08x}" for i in range(32)))
    return "mismatch", desc + "\n    " + "\n    ".join(diffs)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-n", type=int, default=2000, help="cases per class")
    ap.add_argument("-s", "--seed", type=int, default=None)
    ap.add_argument("-c", "--cls", action="append", help="only these classes")
    ap.add_argument("-v", "--verbose", action="store_true")
    ap.add_argument("--show", type=int, default=5, help="mismatches to print per class")
    ap.add_argument("-w", "--word", action="append", help="run this encoding (hex) instead; "
                    "4 hex digits = Thumb. Repeat -n times with random state")
    args = ap.parse_args()
    seed = args.seed if args.seed is not None else random.randrange(1 << 30)
    rng.seed(seed)
    print(f"seed {seed}")

    ours, ref = Ours(), Ref()
    window = rng.randbytes(WIN_HI - WIN_LO)
    ours.write(WIN_LO, window)
    ref.write(WIN_LO, window)

    classes = [(n, g, False) for n, g in ARM_CLASSES.items()] + \
              [(n, g, True) for n, g in THUMB_CLASSES.items()]
    if args.cls:
        classes = [c for c in classes if c[0] in args.cls]
    if args.word:
        classes = [(w, (lambda v=int(w, 16): ([v], {})), len(w) <= 4) for w in args.word]
    bad = 0
    for name, gen, thumb in classes:
        counts = {"ok": 0, "undef": 0, "fault": 0, "unpred": 0, "mismatch": 0}
        shown = 0
        for _ in range(args.n):
            kind, msg = run_case(ours, ref, gen, thumb, args.verbose)
            counts[kind] += 1
            if msg and shown < args.show:
                print("  " + msg)
                shown += 1
        bad += counts["mismatch"]
        line = (f"{name:12} ok {counts['ok']:6}  undef {counts['undef']:5}  fault {counts['fault']:4}"
                f"  unpredictable {counts['unpred']:4}")
        print(line + (f"  MISMATCH {counts['mismatch']}" if counts["mismatch"] else ""))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
