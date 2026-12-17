"""A small PowerPC (750 / Gekko) assembler for the CPU tests.

Text in, 32-bit big-endian words out. Written from the instruction formats in the PowerPC
programming environments manual; self-checked against four known encodings at the bottom.

    words = assemble(text, base)   ->  {address: [words]}   (segments, in .org order)
    labels are returned by assemble_full().

Syntax: one instruction per line, `label:`, `.org ADDR`, `.word V, ...`, `#`/`;` comments.
Registers r0..r31, f0..f31, cr0..cr7 (bare numbers work too); d(rA) for memory operands;
labels (and label+N) anywhere a number goes. A trailing `.` is Rc; `o` forms are listed."""
import re


class AsmError(Exception):
    pass


def _reg(tok):
    t = tok.strip().lower()
    m = re.fullmatch(r'(?:r|f|cr|sr|p)?(\d+)', t)
    if not m:
        raise AsmError('bad register %r' % tok)
    return int(m.group(1))


class _Ctx:
    def __init__(self, labels, addr):
        self.labels, self.addr = labels, addr

    def num(self, tok):
        t = tok.strip()
        m = re.fullmatch(r'([A-Za-z_]\w*)\s*([+-]\s*\w+)?', t)
        if m and m.group(1) in self.labels:
            v = self.labels[m.group(1)]
            if m.group(2):
                v += int(m.group(2).replace(' ', ''), 0)
            return v
        try:
            return int(t, 0)
        except ValueError:
            raise AsmError('bad number or label %r' % tok)


def _mem(ctx, tok):
    m = re.fullmatch(r'(.*)\((\s*\w+\s*)\)', tok.strip())
    if not m:
        raise AsmError('bad memory operand %r' % tok)
    d = ctx.num(m.group(1)) if m.group(1).strip() else 0
    return d, _reg(m.group(2))


def _chk(v, lo, hi, what):
    if not lo <= v <= hi:
        raise AsmError('%s out of range: %d' % (what, v))
    return v


def _s16(v):
    return _chk(v, -32768, 65535, 'immediate') & 0xFFFF


def _u16(v):
    return _chk(v, -32768, 65535, 'immediate') & 0xFFFF


# ── instruction tables ──────────────────────────────────────────────────────────────────
D_ARITH = {'addi': 14, 'addis': 15, 'addic': 12, 'addic.': 13, 'subfic': 8, 'mulli': 7}
D_LOGIC = {'ori': 24, 'oris': 25, 'xori': 26, 'xoris': 27, 'andi.': 28, 'andis.': 29}
D_MEM = {'lwz': 32, 'lwzu': 33, 'lbz': 34, 'lbzu': 35, 'stw': 36, 'stwu': 37, 'stb': 38,
         'stbu': 39, 'lhz': 40, 'lhzu': 41, 'lha': 42, 'lhau': 43, 'sth': 44, 'sthu': 45,
         'lmw': 46, 'stmw': 47, 'lfs': 48, 'lfsu': 49, 'lfd': 50, 'lfdu': 51, 'stfs': 52,
         'stfsu': 53, 'stfd': 54, 'stfdu': 55}
PSQ = {'psq_l': 56, 'psq_lu': 57, 'psq_st': 60, 'psq_stu': 61}

# opcode 31 families: name -> xo.  'rtrarb' = rt,ra,rb ; 'rarsrb' = ra,rs,rb ; etc.
X_RTRARB = {'add': 266, 'addc': 10, 'adde': 138, 'subf': 40, 'subfc': 8, 'subfe': 136,
            'mullw': 235, 'divw': 491, 'divwu': 459}
X_RTRARB_NOOE = {'mulhw': 75, 'mulhwu': 11}
X_RTRA = {'neg': 104, 'addme': 234, 'addze': 202, 'subfme': 232, 'subfze': 200}
X_RARSRB = {'and': 28, 'andc': 60, 'nor': 124, 'eqv': 284, 'xor': 316, 'orc': 412, 'or': 444,
            'nand': 476, 'slw': 24, 'srw': 536, 'sraw': 792}
X_RARS = {'cntlzw': 26, 'extsb': 954, 'extsh': 922}
X_LOADX = {'lwzx': 23, 'lwzux': 55, 'lbzx': 87, 'lbzux': 119, 'lhzx': 279, 'lhzux': 311,
           'lhax': 343, 'lhaux': 375, 'lwbrx': 534, 'lhbrx': 790, 'lwarx': 20, 'lswx': 533,
           'lfsx': 535, 'lfsux': 567, 'lfdx': 599, 'lfdux': 631,
           'stwx': 151, 'stwux': 183, 'stbx': 215, 'stbux': 247, 'sthx': 407, 'sthux': 439,
           'stwbrx': 662, 'sthbrx': 918, 'stswx': 661, 'stfsx': 663, 'stfsux': 695,
           'stfdx': 727, 'stfdux': 759, 'stfiwx': 983}
X_RARB = {'dcbst': 54, 'dcbf': 86, 'dcbtst': 246, 'dcbt': 278, 'dcbi': 470, 'icbi': 982,
          'dcbz': 1014}
X_NONE = {'sync': 598, 'eieio': 854, 'tlbsync': 566, 'tlbia': 370}
CR_LOGIC = {'crnor': 33, 'crandc': 129, 'crxor': 193, 'crnand': 225, 'crand': 257,
            'creqv': 289, 'crorc': 417, 'cror': 449}

# FP A-form (xo5): shape 'abc' = frt,fra,frb ; 'ac' = frt,fra,frc ; 'b' = frt,frb ;
# 'acb' = frt,fra,frc,frb
FP_A = {'fdiv': (63, 18, 'ab'), 'fsub': (63, 20, 'ab'), 'fadd': (63, 21, 'ab'),
        'fsqrt': (63, 22, 'b'), 'fsel': (63, 23, 'acb'), 'fmul': (63, 25, 'ac'),
        'frsqrte': (63, 26, 'b'), 'fmsub': (63, 28, 'acb'), 'fmadd': (63, 29, 'acb'),
        'fnmsub': (63, 30, 'acb'), 'fnmadd': (63, 31, 'acb'),
        'fdivs': (59, 18, 'ab'), 'fsubs': (59, 20, 'ab'), 'fadds': (59, 21, 'ab'),
        'fsqrts': (59, 22, 'b'), 'fres': (59, 24, 'b'), 'fmuls': (59, 25, 'ac'),
        'fmsubs': (59, 28, 'acb'), 'fmadds': (59, 29, 'acb'), 'fnmsubs': (59, 30, 'acb'),
        'fnmadds': (59, 31, 'acb'),
        'ps_div': (4, 18, 'ab'), 'ps_sub': (4, 20, 'ab'), 'ps_add': (4, 21, 'ab'),
        'ps_sel': (4, 23, 'acb'), 'ps_res': (4, 24, 'b'), 'ps_mul': (4, 25, 'ac'),
        'ps_rsqrte': (4, 26, 'b'), 'ps_msub': (4, 28, 'acb'), 'ps_madd': (4, 29, 'acb'),
        'ps_nmsub': (4, 30, 'acb'), 'ps_nmadd': (4, 31, 'acb'),
        'ps_sum0': (4, 10, 'acb'), 'ps_sum1': (4, 11, 'acb'), 'ps_muls0': (4, 12, 'ac'),
        'ps_muls1': (4, 13, 'ac'), 'ps_madds0': (4, 14, 'acb'), 'ps_madds1': (4, 15, 'acb')}
# FP X-form with frt,frb
FP_XB = {'frsp': (63, 12), 'fctiw': (63, 14), 'fctiwz': (63, 15), 'fneg': (63, 40),
         'fmr': (63, 72), 'fnabs': (63, 136), 'fabs': (63, 264),
         'ps_neg': (4, 40), 'ps_mr': (4, 72), 'ps_nabs': (4, 136), 'ps_abs': (4, 264)}
PS_MERGE = {'ps_merge00': 528, 'ps_merge01': 560, 'ps_merge10': 592, 'ps_merge11': 624}
FP_CMP = {'fcmpu': (63, 0), 'fcmpo': (63, 32), 'ps_cmpu0': (4, 0), 'ps_cmpo0': (4, 32),
          'ps_cmpu1': (4, 64), 'ps_cmpo1': (4, 96)}

SPRS = {'xer': 1, 'lr': 8, 'ctr': 9, 'dsisr': 18, 'dar': 19, 'dec': 22, 'sdr1': 25,
        'srr0': 26, 'srr1': 27, 'sprg0': 272, 'sprg1': 273, 'sprg2': 274, 'sprg3': 275,
        'tbl': 268, 'tbu': 269, 'pvr': 287, 'hid0': 1008, 'hid1': 1009, 'hid2': 920,
        'wpar': 921, 'dmau': 922, 'dmal': 923, 'l2cr': 1017, 'ear': 282}
for _i in range(8):
    SPRS['gqr%d' % _i] = 912 + _i
    SPRS['ibat%du' % _i] = 528 + 2 * _i
    SPRS['ibat%dl' % _i] = 529 + 2 * _i
    SPRS['dbat%du' % _i] = 536 + 2 * _i
    SPRS['dbat%dl' % _i] = 537 + 2 * _i

# conditional branch aliases: name -> (BO true/false, bit within the CR field)
BCOND = {'blt': (12, 0), 'bgt': (12, 1), 'beq': (12, 2), 'bso': (12, 3), 'bun': (12, 3),
         'bge': (4, 0), 'ble': (4, 1), 'bne': (4, 2), 'bns': (4, 3), 'bnl': (4, 0),
         'bng': (4, 1), 'bnu': (4, 3)}


def _spr_field(n):
    return ((n & 0x1F) << 16) | ((n >> 5) << 11)


def encode(mn, ops, ctx):
    """One instruction -> one word."""
    rc = 0
    name = mn.lower()
    num = ctx.num
    R = _reg

    def X(op, rt, ra, rb, xo, rcb=0):
        return (op << 26) | (rt << 21) | (ra << 16) | (rb << 11) | (xo << 1) | rcb

    # record form: trailing '.'  (andi./addic. keep theirs)
    if name.endswith('.') and name not in ('andi.', 'andis.', 'addic.'):
        rc, name = 1, name[:-1]
    if name == 'stwcx':
        rc, name = 1, 'stwcx'
    oe = 0
    if name not in ('sync', 'eieio') and name.endswith('o') and name[:-1] in {
            **X_RTRARB, **X_RTRA}:
        oe, name = 1, name[:-1]

    # ── pseudo-ops ──
    if name == 'nop':
        return 0x60000000
    if name == 'li':
        return (14 << 26) | (R(ops[0]) << 21) | _s16(num(ops[1]))
    if name == 'lis':
        return (15 << 26) | (R(ops[0]) << 21) | _s16(num(ops[1]))
    if name == 'mr':
        a, s = R(ops[0]), R(ops[1])
        return X(31, s, a, s, 444, rc)
    if name == 'not':
        a, s = R(ops[0]), R(ops[1])
        return X(31, s, a, s, 124, rc)
    if name == 'subi':
        return (14 << 26) | (R(ops[0]) << 21) | (R(ops[1]) << 16) | _s16(-num(ops[2]))
    if name == 'sub':
        return X(31, R(ops[0]), R(ops[2]), R(ops[1]), 40, rc) | (oe << 10)
    if name in ('slwi', 'srwi', 'clrlwi', 'clrrwi', 'rotlwi', 'rotrwi', 'extlwi', 'extrwi',
                'inslwi', 'rotlw'):
        a, s = R(ops[0]), R(ops[1])
        n = num(ops[2])
        m = num(ops[3]) if len(ops) > 3 else 0
        if name == 'slwi':
            f = (n, 0, 31 - n)
        elif name == 'srwi':
            f = ((32 - n) & 31, n, 31)
        elif name == 'clrlwi':
            f = (0, n, 31)
        elif name == 'clrrwi':
            f = (0, 0, 31 - n)
        elif name == 'rotlwi':
            f = (n, 0, 31)
        elif name == 'rotrwi':
            f = ((32 - n) & 31, 0, 31)
        elif name == 'extlwi':
            f = (m, 0, n - 1)
        elif name == 'extrwi':
            f = (m + n, 32 - n, 31)
        elif name == 'inslwi':
            return (20 << 26) | (s << 21) | (a << 16) | (((32 - m) & 31) << 11) | (m << 6) | \
                   ((m + n - 1) << 1) | rc
        else:                                                   # rotlw ra,rs,rb
            return (23 << 26) | (s << 21) | (a << 16) | (R(ops[2]) << 11) | (0 << 6) | (31 << 1) | rc
        return (21 << 26) | (s << 21) | (a << 16) | (f[0] << 11) | (f[1] << 6) | (f[2] << 1) | rc
    if name in ('cmpwi', 'cmplwi', 'cmpw', 'cmplw'):
        if len(ops) == 3:
            crf, a, b = R(ops[0]), ops[1], ops[2]
        else:
            crf, a, b = 0, ops[0], ops[1]
        if name.endswith('i'):
            op = 11 if name == 'cmpwi' else 10
            v = num(b)
            return (op << 26) | (crf << 23) | (R(a) << 16) | (_s16(v) if op == 11 else _u16(v))
        return X(31, crf << 2, R(a), R(b), 0 if name == 'cmpw' else 32)
    if name == 'trap':
        return X(31, 31, 0, 0, 4)
    for sp, n in SPRS.items():
        if name == 'mf' + sp:
            return X(31, R(ops[0]), 0, 0, 339) | _spr_field(n)
        if name == 'mt' + sp:
            return X(31, R(ops[0]), 0, 0, 467) | _spr_field(n)
    if name in ('blr', 'blrl', 'bctr', 'bctrl'):
        xo = 16 if name.startswith('blr') else 528
        return (19 << 26) | (20 << 21) | (xo << 1) | (1 if name.endswith('l') else 0)
    if name in ('bdnz', 'bdz', 'bdnzl', 'bdzl'):
        bo = 16 if name.startswith('bdnz') else 18
        lk = 1 if name.endswith('l') else 0
        d = num(ops[0]) - ctx.addr
        return (16 << 26) | (bo << 21) | (_chk(d, -32768, 32767, 'branch') & 0xFFFC) | lk
    base = name[:-1] if name.endswith('l') and name[:-1] in BCOND else name
    if base in BCOND or name in ('bltlr', 'beqlr', 'bnelr', 'bgelr', 'bgtlr', 'blelr',
                                 'bltctr', 'beqctr', 'bnectr'):
        lk = 1 if base != name else 0
        if base in BCOND:
            bo, bit = BCOND[base]
            crf = R(ops[0]) if len(ops) == 2 else 0
            tgt = ops[-1]
            d = num(tgt) - ctx.addr
            return (16 << 26) | (bo << 21) | ((crf * 4 + bit) << 16) | \
                   (_chk(d, -32768, 32767, 'branch') & 0xFFFC) | lk
        b2 = name[:3]
        bo, bit = BCOND[b2]
        return (19 << 26) | (bo << 21) | (bit << 16) | ((16 if name.endswith('lr') else 528) << 1)

    # ── real instructions ──
    if name in D_ARITH:
        a = R(ops[1])
        return (D_ARITH[name] << 26) | (R(ops[0]) << 21) | (a << 16) | _s16(num(ops[2]))
    if name in D_LOGIC:
        return (D_LOGIC[name] << 26) | (R(ops[1]) << 21) | (R(ops[0]) << 16) | _u16(num(ops[2]))
    if name in D_MEM:
        d, a = _mem(ctx, ops[1])
        return (D_MEM[name] << 26) | (R(ops[0]) << 21) | (a << 16) | _s16(d)
    if name in PSQ:
        d, a = _mem(ctx, ops[1])
        w, i = num(ops[2]), num(ops[3])
        return (PSQ[name] << 26) | (R(ops[0]) << 21) | (a << 16) | (w << 15) | (i << 12) | \
               (_chk(d, -2048, 2047, 'psq displacement') & 0xFFF)
    if name in ('psq_lx', 'psq_lux', 'psq_stx', 'psq_stux'):
        xo = {'psq_lx': 6, 'psq_stx': 7, 'psq_lux': 38, 'psq_stux': 39}[name]
        w, i = num(ops[3]), num(ops[4])
        return (4 << 26) | (R(ops[0]) << 21) | (R(ops[1]) << 16) | (R(ops[2]) << 11) | \
               (w << 10) | (i << 7) | (xo << 1)
    if name == 'dcbz_l':
        return X(4, 0, R(ops[0]), R(ops[1]), 1014)
    if name == 'twi':
        return (3 << 26) | (num(ops[0]) << 21) | (R(ops[1]) << 16) | _s16(num(ops[2]))
    if name == 'tw':
        return X(31, num(ops[0]), R(ops[1]), R(ops[2]), 4)
    if name == 'sc':
        return (17 << 26) | 2
    if name == 'rfi':
        return (19 << 26) | (50 << 1)
    if name == 'isync':
        return (19 << 26) | (150 << 1)
    if name in ('rlwimi', 'rlwinm'):
        op = 20 if name == 'rlwimi' else 21
        return (op << 26) | (R(ops[1]) << 21) | (R(ops[0]) << 16) | (num(ops[2]) << 11) | \
               (num(ops[3]) << 6) | (num(ops[4]) << 1) | rc
    if name == 'rlwnm':
        return (23 << 26) | (R(ops[1]) << 21) | (R(ops[0]) << 16) | (R(ops[2]) << 11) | \
               (num(ops[3]) << 6) | (num(ops[4]) << 1) | rc
    if name in ('b', 'bl', 'ba', 'bla'):
        aa = 1 if name.endswith('a') else 0
        lk = 1 if name in ('bl', 'bla') else 0
        t = num(ops[0])
        d = t if aa else t - ctx.addr
        _chk(d, -(1 << 25), (1 << 25) - 1, 'branch')
        return (18 << 26) | (d & 0x03FFFFFC) | (aa << 1) | lk
    if name in ('bc', 'bcl', 'bca', 'bcla'):
        aa = 1 if name.endswith('a') else 0
        lk = 1 if name in ('bcl', 'bcla') else 0
        t = num(ops[2])
        d = t if aa else t - ctx.addr
        return (16 << 26) | (num(ops[0]) << 21) | (num(ops[1]) << 16) | \
               (_chk(d, -32768, 32767, 'branch') & 0xFFFC) | (aa << 1) | lk
    if name in ('bclr', 'bclrl', 'bcctr', 'bcctrl'):
        xo = 16 if name.startswith('bclr') else 528
        bi = num(ops[1]) if len(ops) > 1 else 0
        return (19 << 26) | (num(ops[0]) << 21) | (bi << 16) | (xo << 1) | (1 if name.endswith('l') else 0)
    if name in CR_LOGIC:
        return X(19, num(ops[0]), num(ops[1]), num(ops[2]), CR_LOGIC[name])
    if name == 'mcrf':
        return (19 << 26) | (num(ops[0]) << 23) | (num(ops[1]) << 18)

    if name in X_RTRARB:
        return X(31, R(ops[0]), R(ops[1]), R(ops[2]), X_RTRARB[name], rc) | (oe << 10)
    if name in X_RTRARB_NOOE:
        return X(31, R(ops[0]), R(ops[1]), R(ops[2]), X_RTRARB_NOOE[name], rc)
    if name in X_RTRA:
        return X(31, R(ops[0]), R(ops[1]), 0, X_RTRA[name], rc) | (oe << 10)
    if name in X_RARSRB:
        return X(31, R(ops[1]), R(ops[0]), R(ops[2]), X_RARSRB[name], rc)
    if name in X_RARS:
        return X(31, R(ops[1]), R(ops[0]), 0, X_RARS[name], rc)
    if name == 'srawi':
        return X(31, R(ops[1]), R(ops[0]), num(ops[2]), 824, rc)
    if name in X_LOADX:
        return X(31, R(ops[0]), R(ops[1]), R(ops[2]), X_LOADX[name], rc)
    if name == 'stwcx':
        return X(31, R(ops[0]), R(ops[1]), R(ops[2]), 150, 1)
    if name in ('lswi', 'stswi'):
        return X(31, R(ops[0]), R(ops[1]), num(ops[2]), 597 if name == 'lswi' else 725)
    if name in X_RARB:
        return X(31, 0, R(ops[0]), R(ops[1]), X_RARB[name])
    if name == 'tlbie':
        return X(31, 0, 0, R(ops[0]), 306)
    if name in X_NONE:
        return X(31, 0, 0, 0, X_NONE[name])
    if name == 'cmp' or name == 'cmpl':
        return X(31, R(ops[0]) << 2, R(ops[1]), R(ops[2]), 0 if name == 'cmp' else 32)
    if name == 'cmpi' or name == 'cmpli':
        return ((11 if name == 'cmpi' else 10) << 26) | (R(ops[0]) << 23) | (R(ops[1]) << 16) | \
               _u16(num(ops[2]))
    if name == 'mfcr':
        return X(31, R(ops[0]), 0, 0, 19)
    if name == 'mtcrf':
        return (31 << 26) | (R(ops[1]) << 21) | (num(ops[0]) << 12) | (144 << 1)
    if name == 'mtcr':
        return (31 << 26) | (R(ops[0]) << 21) | (0xFF << 12) | (144 << 1)
    if name == 'mcrxr':
        return X(31, R(ops[0]) << 2, 0, 0, 512)
    if name == 'mfmsr':
        return X(31, R(ops[0]), 0, 0, 83)
    if name == 'mtmsr':
        return X(31, R(ops[0]), 0, 0, 146)
    if name == 'mfspr':
        return X(31, R(ops[0]), 0, 0, 339) | _spr_field(num(ops[1]))
    if name == 'mtspr':
        return X(31, R(ops[1]), 0, 0, 467) | _spr_field(num(ops[0]))
    if name == 'mftb':
        return X(31, R(ops[0]), 0, 0, 371) | _spr_field(num(ops[1]) if len(ops) > 1 else 268)
    if name == 'mftbu':
        return X(31, R(ops[0]), 0, 0, 371) | _spr_field(269)
    if name == 'mfsr':
        return X(31, R(ops[0]), num(ops[1]), 0, 595)
    if name == 'mtsr':
        return X(31, R(ops[1]), num(ops[0]), 0, 210)
    if name == 'mfsrin':
        return X(31, R(ops[0]), 0, R(ops[1]), 659)
    if name == 'mtsrin':
        return X(31, R(ops[0]), 0, R(ops[1]), 242)

    # ── FP ──
    if name in FP_A:
        op, xo, shape = FP_A[name]
        t = R(ops[0])
        if shape == 'ab':
            a, b, c = R(ops[1]), R(ops[2]), 0
        elif shape == 'ac':
            a, b, c = R(ops[1]), 0, R(ops[2])
        elif shape == 'b':
            a, b, c = 0, R(ops[1]), 0
        else:
            a, c, b = R(ops[1]), R(ops[2]), R(ops[3])
        return (op << 26) | (t << 21) | (a << 16) | (b << 11) | (c << 6) | (xo << 1) | rc
    if name in FP_XB:
        op, xo = FP_XB[name]
        return X(op, R(ops[0]), 0, R(ops[1]), xo, rc)
    if name in PS_MERGE:
        return X(4, R(ops[0]), R(ops[1]), R(ops[2]), PS_MERGE[name], rc)
    if name in FP_CMP:
        op, xo = FP_CMP[name]
        return X(op, R(ops[0]) << 2, R(ops[1]), R(ops[2]), xo)
    if name == 'mffs':
        return X(63, R(ops[0]), 0, 0, 583, rc)
    if name == 'mtfsf':
        return (63 << 26) | (num(ops[0]) << 17) | (R(ops[1]) << 11) | (711 << 1) | rc
    if name == 'mtfsfi':
        return (63 << 26) | (num(ops[0]) << 23) | (num(ops[1]) << 12) | (134 << 1) | rc
    if name == 'mtfsb0':
        return X(63, num(ops[0]), 0, 0, 70, rc)
    if name == 'mtfsb1':
        return X(63, num(ops[0]), 0, 0, 38, rc)
    if name == 'mcrfs':
        return (63 << 26) | (num(ops[0]) << 23) | (num(ops[1]) << 18) | (64 << 1)
    raise AsmError('unknown instruction %r' % mn)


def _split_ops(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch == '(':
            depth += 1
        elif ch == ')':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def _lines(text):
    for raw in text.splitlines():
        line = re.split(r'[#;]', raw)[0].strip()
        if not line:
            continue
        # leading labels
        while True:
            m = re.match(r'([A-Za-z_]\w*)\s*:\s*(.*)', line)
            if not m:
                break
            yield ('label', m.group(1))
            line = m.group(2).strip()
        if line:
            yield ('ins', line)


def assemble_full(text, base=0):
    """Returns (segments {addr: [words]}, labels {name: addr})."""
    labels = {}
    segs = {}
    for pass_no in (0, 1):
        segs = {}
        addr = base
        cur = None
        for kind, val in _lines(text):
            if kind == 'label':
                if pass_no == 0:
                    labels[val] = addr
                continue
            parts = val.split(None, 1)
            mn = parts[0]
            ops = _split_ops(parts[1]) if len(parts) > 1 else []
            if mn == '.org':
                addr = _Ctx(labels, addr).num(ops[0])
                cur = None
                continue
            if cur is None:
                cur = segs.setdefault(addr, [])
            if mn == '.word':
                for o in ops:
                    cur.append(_Ctx(labels, addr).num(o) & 0xFFFFFFFF if pass_no else 0)
                    addr += 4
                continue
            if pass_no == 0:
                cur.append(0)
            else:
                cur.append(encode(mn, ops, _Ctx(labels, addr)) & 0xFFFFFFFF)
            addr += 4
    return segs, labels


def assemble(text, base=0):
    return assemble_full(text, base)[0]


def _selftest():
    def one(s):
        return assemble(s, 0)[0][0]
    assert one('nop') == 0x60000000, hex(one('nop'))
    assert one('blr') == 0x4E800020, hex(one('blr'))
    assert one('mflr r0') == 0x7C0802A6, hex(one('mflr r0'))
    assert one('stwu r1, -16(r1)') == 0x9421FFF0, hex(one('stwu r1, -16(r1)'))
    # a few more known encodings
    assert one('addi r3, r4, 5') == 0x38640005
    assert one('mtlr r0') == 0x7C0803A6
    assert one('lwz r3, 8(r4)') == 0x80640008
    assert one('add r3, r4, r5') == 0x7C642A14
    assert one('bctr') == 0x4E800420
    assert one('lis r3, 0x8000') == 0x3C608000
    assert one('fadd f1, f2, f3') == 0xFC22182A
    assert one('rlwinm r3, r4, 2, 0, 29') == 0x5483103A


_selftest()
