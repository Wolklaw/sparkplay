#!/usr/bin/env python3
"""VFP short vectors (FPSCR LEN/STRIDE) for the 3DS core, checked against the ARM ARM.

Unicorn's own short vectors are wrong (QEMU 5: STRIDE=0b11 steps by 4, and double vectors
re-read results they already wrote), so the expected result is built here: the element
sequence comes from the ARM ARM's rules, and each element is one scalar instruction (LEN=0)
run on Unicorn in order. Our core runs the vector instruction once; the two must agree.

The ARM ARM rules used:
  - a bank is s0-s7, s8-s15, s16-s23, s24-s31 (singles) or d0-d3, d4-d7, ... (doubles)
  - Fd in bank 0: the whole instruction is scalar
  - otherwise LEN+1 elements; each register steps by STRIDE (1, or 2 when STRIDE=0b11),
    wrapping inside its own bank
  - Fm in bank 0 (with Fd not): Fm is a scalar used for every element
  - LEN*STRIDE must fit in a bank, and vectors may not partly overlap (UNPREDICTABLE), so
    neither is generated

    ~/.cache/sparkplay-oracle/bin/python tests/n3ds/vfp_vec.py [-n 5000] [-s seed]
"""
import argparse
import random
import sys

import diff_cpu as D
from diff_cpu import rng

ARITH = ["fmac", "fnmac", "fmsc", "fnmsc", "fmul", "fnmul", "fadd", "fsub", "fdiv"]
EXT = ["fcpy", "fabs", "fneg", "fsqrt"]
LEN_STRIDE = 0x00370000


def elements(reg, count, stride, bank):
    base = reg & ~(bank - 1)
    return [base | ((reg + i * stride) & (bank - 1)) for i in range(count)]


def encode(dbl, kind, d, n, m):
    """kind: 0-8 arith opc, or 100+ext; d/n/m are s-numbers (singles) or d-numbers"""
    if dbl:
        Fd, Dd, Fn, N, Fm, M = d, 0, n, 0, m, 0
    else:
        Fd, Dd, Fn, N, Fm, M = d >> 1, d & 1, n >> 1, n & 1, m >> 1, m & 1
    if kind >= 100:
        ext = kind - 100
        return 0xEEB00A40 | Dd << 22 | (ext >> 1) << 16 | Fd << 12 | dbl << 8 | \
            (ext & 1) << 7 | M << 5 | Fm
    p, q, r, s = kind >> 3 & 1, kind >> 2 & 1, kind >> 1 & 1, kind & 1
    return 0xEE000A00 | p << 23 | Dd << 22 | q << 21 | r << 20 | Fn << 16 | Fd << 12 | \
        dbl << 8 | N << 7 | s << 6 | M << 5 | Fm


def overlap_bad(a, b):
    return a != b and bool(set(a) & set(b))


def make_case():
    while True:
        dbl = rng.getrandbits(1)
        bank, regs = (4, 16) if dbl else (8, 32)
        stride = rng.choice([1, 2])
        count = rng.randrange(1, bank // stride + 1)
        kind = rng.choice(list(range(9)) + [100, 101, 102, 103])
        d = rng.randrange(regs) if rng.random() < 0.15 else rng.randrange(bank, regs)
        n, m = rng.randrange(regs), rng.randrange(regs)
        if rng.random() < 0.15:
            n = d
        if rng.random() < 0.15:
            m = d
        vec = d >= bank and count > 1
        cnt = count if vec else 1
        ds = elements(d, cnt, stride, bank)
        ns = elements(n, cnt, stride, bank) if kind < 100 else []
        ms = [m] * cnt if (m < bank or not vec) else elements(m, cnt, stride, bank)
        if overlap_bad(ds, ns) or overlap_bad(ds, ms):
            continue
        fpscr = D.rfpscr() & ~LEN_STRIDE | (count - 1) << 16 | (3 if stride == 2 else 0) << 20
        return dbl, kind, (d, n, m), list(zip(ds, ns or [0] * cnt, ms)), fpscr


def state_with(st, fpscr):
    st = list(st)
    st[17] = fpscr
    return st


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-n", type=int, default=5000)
    ap.add_argument("-s", "--seed", type=int, default=None)
    ap.add_argument("--show", type=int, default=10)
    args = ap.parse_args()
    seed = args.seed if args.seed is not None else random.randrange(1 << 30)
    rng.seed(seed)
    print(f"seed {seed}")
    ours, ref = D.Ours(), D.Ref()
    bad = shown = 0
    for _ in range(args.n):
        dbl, kind, (d, n, m), elems, fpscr = make_case()
        st = state_with(D.random_state(False, {}), fpscr)
        word = encode(dbl, kind, d, n, m)
        ours.write(D.CODE, word.to_bytes(4, "little"))
        a, sa = ours.run(st, 1)

        cur = state_with(st, fpscr & ~LEN_STRIDE)
        err = None
        for ed, en, em in elems:
            ref.write(D.CODE, encode(dbl, kind, ed, en, em).to_bytes(4, "little"))
            cur[15] = D.CODE
            b, sb = ref.run(cur, 1)
            if sb["err"] is not None or sb["intr"] is not None:
                err = sb["err"] or sb["intr"]
                break
            cur = b
        name = ARITH[kind] if kind < 100 else EXT[kind - 100]
        desc = (f"{word:08x} {name}{'d' if dbl else 's'} d{d} n{n} m{m} len {len(elems)} "
                f"stride {2 if fpscr >> 20 & 3 == 3 else 1}")
        if err is not None or sa["undef"] or sa["faults"]:
            msg = f"ref {err}, ours undef {sa['undef']}"
        else:
            cur[17] = (cur[17] & ~LEN_STRIDE) | (fpscr & LEN_STRIDE)
            diffs = [f"{D.NAMES[i]}: ours {a[i]:08x} want {cur[i]:08x}"
                     for i in range(D.NWORDS) if i != 18 and
                     (a[i] & D.FPSCR_CMP if i == 17 else a[i]) !=
                     (cur[i] & D.FPSCR_CMP if i == 17 else cur[i])]
            msg = "; ".join(diffs[:4]) if diffs else None
        if msg:
            bad += 1
            if shown < args.show:
                print(f"  {desc}\n    {msg}")
                shown += 1
    print(f"vfp vectors  {args.n - bad} ok" + (f"  MISMATCH {bad}" if bad else ""))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
