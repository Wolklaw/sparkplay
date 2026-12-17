"""A small MIPS III assembler, just enough for the VR4300 tests. Labels, $names, li/la/move/nop/b."""
import re, struct

REGS = {n: i for i, n in enumerate(
    "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra".split())}
REGS["s8"] = 30

def reg(s):
    s = s.strip().lstrip("$")
    if s in REGS: return REGS[s]
    if s.isdigit(): return int(s)
    raise ValueError("register " + s)

def freg(s):
    s = s.strip().lstrip("$")
    assert s[0] == "f", s
    return int(s[1:])

def num(s):
    return int(s.strip(), 0)

def R(op, rs, rt, rd, sa, fn): return op << 26 | rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn
def I(op, rs, rt, imm): return op << 26 | rs << 21 | rt << 16 | (imm & 0xFFFF)

RT3 = {  # rd, rs, rt
    "sllv": (4, "rdtrs"), "srlv": (6, "rdtrs"), "srav": (7, "rdtrs"), "dsllv": (0x14, "rdtrs"),
    "dsrlv": (0x16, "rdtrs"), "dsrav": (0x17, "rdtrs"),
    "add": 0x20, "addu": 0x21, "sub": 0x22, "subu": 0x23, "and": 0x24, "or": 0x25, "xor": 0x26,
    "nor": 0x27, "slt": 0x2A, "sltu": 0x2B, "dadd": 0x2C, "daddu": 0x2D, "dsub": 0x2E, "dsubu": 0x2F,
}
SHIFT = {"sll": 0, "srl": 2, "sra": 3, "dsll": 0x38, "dsrl": 0x3A, "dsra": 0x3B,
         "dsll32": 0x3C, "dsrl32": 0x3E, "dsra32": 0x3F}
MULDIV = {"mult": 0x18, "multu": 0x19, "div": 0x1A, "divu": 0x1B, "dmult": 0x1C, "dmultu": 0x1D,
          "ddiv": 0x1E, "ddivu": 0x1F}
TRAPR = {"tge": 0x30, "tgeu": 0x31, "tlt": 0x32, "tltu": 0x33, "teq": 0x34, "tne": 0x36}
IMMOPS = {"addi": 8, "addiu": 9, "slti": 10, "sltiu": 11, "andi": 12, "ori": 13, "xori": 14, "daddi": 0x18,
          "daddiu": 0x19}
MEMOPS = {"lb": 0x20, "lh": 0x21, "lwl": 0x22, "lw": 0x23, "lbu": 0x24, "lhu": 0x25, "lwr": 0x26, "lwu": 0x27,
          "sb": 0x28, "sh": 0x29, "swl": 0x2A, "sw": 0x2B, "sdl": 0x2C, "sdr": 0x2D, "swr": 0x2E, "cache": 0x2F,
          "ll": 0x30, "lwc1": 0x31, "lld": 0x34, "ldc1": 0x35, "ld": 0x37, "sc": 0x38, "swc1": 0x39,
          "scd": 0x3C, "sdc1": 0x3D, "sd": 0x3F, "ldl": 0x1A, "ldr": 0x1B}
BR2 = {"beq": 4, "bne": 5, "beql": 0x14, "bnel": 0x15}
BR1 = {"blez": 6, "bgtz": 7, "blezl": 0x16, "bgtzl": 0x17}
REGIMM = {"bltz": 0, "bgez": 1, "bltzl": 2, "bgezl": 3, "bltzal": 0x10, "bgezal": 0x11, "bltzall": 0x12,
          "bgezall": 0x13, "tgei": 8, "tgeiu": 9, "tlti": 10, "tltiu": 11, "teqi": 12, "tnei": 14}
FMT = {"s": 16, "d": 17, "w": 20, "l": 21}
FOPS = {"add": 0, "sub": 1, "mul": 2, "div": 3, "sqrt": 4, "abs": 5, "mov": 6, "neg": 7,
        "round.l": 8, "trunc.l": 9, "ceil.l": 10, "floor.l": 11, "round.w": 12, "trunc.w": 13,
        "ceil.w": 14, "floor.w": 15, "cvt.s": 32, "cvt.d": 33, "cvt.w": 36, "cvt.l": 37}
FCMP = {n: 48 + i for i, n in enumerate(
    "f un eq ueq olt ult ole ule sf ngle seq ngl lt nge le ngt".split())}
COP0R = {"index": 0, "random": 1, "entrylo0": 2, "entrylo1": 3, "context": 4, "pagemask": 5, "wired": 6,
         "badvaddr": 8, "count": 9, "entryhi": 10, "compare": 11, "status": 12, "cause": 13, "epc": 14,
         "prid": 15, "config": 16, "lladdr": 17, "xcontext": 20, "errorepc": 30}

def split_args(s):
    return [a.strip() for a in s.split(",")] if s.strip() else []

def cop0reg(s):
    s = s.strip().lstrip("$").lower()
    return COP0R[s] if s in COP0R else int(s, 0)

def assemble(text, base=0x80001000):
    lines = []
    for raw in text.splitlines():
        l = raw.split("#")[0].strip()
        while True:
            m = re.match(r"^(\w+):\s*(.*)$", l)
            if not m: break
            lines.append(("label", m.group(1)))
            l = m.group(2)
        if l: lines.append(("insn", l))
    # pass 1: sizes
    def size(l):
        op = l.split()[0].lower()
        if op in ("li", "la"):
            a = split_args(l[len(op):])
            if op == "la": return 2
            v = num(a[1]) & 0xFFFFFFFF
            return 1 if (v < 0x10000 or v >= 0xFFFF8000 or (v & 0xFFFF) == 0) else 2
        if op == "dli": return 6
        return 1
    labels, pc = {}, base
    for k, l in lines:
        if k == "label": labels[l] = pc
        else: pc += 4 * size(l)
    out, pc = [], base
    for k, l in lines:
        if k == "label": continue
        ws = enc(l, pc, labels)
        assert len(ws) == size(l), l
        out += ws; pc += 4 * len(ws)
    return out

def enc(l, pc, labels):
    parts = l.split(None, 1)
    op = parts[0].lower()
    a = split_args(parts[1]) if len(parts) > 1 else []
    def target(s):
        return labels[s] if s in labels else num(s)
    def boff(s):
        return ((target(s) - (pc + 4)) >> 2) & 0xFFFF
    def mem(s):
        m = re.match(r"^(.*)\((\$?\w+)\)$", s.strip())
        return (num(m.group(1)) if m.group(1).strip() else 0), reg(m.group(2))
    if op == ".word": return [num(a[0]) & 0xFFFFFFFF]
    if op == "nop": return [0]
    if op == "move": return [R(0, reg(a[1]), 0, reg(a[0]), 0, 0x25)]
    if op in ("li", "la"):
        v = (target(a[1]) if op == "la" else num(a[1])) & 0xFFFFFFFF
        rt = reg(a[0])
        if op == "li" and v < 0x10000: return [I(13, 0, rt, v)]
        if op == "li" and v >= 0xFFFF8000: return [I(9, 0, rt, v)]
        if op == "li" and (v & 0xFFFF) == 0: return [I(15, 0, rt, v >> 16)]
        return [I(15, 0, rt, v >> 16), I(13, rt, rt, v)]
    if op == "dli":
        return _dli(reg(a[0]), num(a[1]) & 0xFFFFFFFFFFFFFFFF)
    if op == "b": return [I(4, 0, 0, boff(a[0]))]
    if op == "beqz": return [I(4, reg(a[0]), 0, boff(a[1]))]
    if op == "bnez": return [I(5, reg(a[0]), 0, boff(a[1]))]
    if op in RT3:
        v = RT3[op]
        if isinstance(v, tuple): return [R(0, reg(a[2]), reg(a[1]), reg(a[0]), 0, v[0])]
        return [R(0, reg(a[1]), reg(a[2]), reg(a[0]), 0, v)]
    if op in SHIFT: return [R(0, 0, reg(a[1]), reg(a[0]), num(a[2]), SHIFT[op])]
    if op in MULDIV: return [R(0, reg(a[0]), reg(a[1]), 0, 0, MULDIV[op])]
    if op in TRAPR: return [R(0, reg(a[0]), reg(a[1]), 0, 0, TRAPR[op])]
    if op == "mfhi": return [R(0, 0, 0, reg(a[0]), 0, 0x10)]
    if op == "mflo": return [R(0, 0, 0, reg(a[0]), 0, 0x12)]
    if op == "mthi": return [R(0, reg(a[0]), 0, 0, 0, 0x11)]
    if op == "mtlo": return [R(0, reg(a[0]), 0, 0, 0, 0x13)]
    if op == "jr": return [R(0, reg(a[0]), 0, 0, 0, 8)]
    if op == "jalr":
        return [R(0, reg(a[-1]), 0, reg(a[0]) if len(a) > 1 else 31, 0, 9)]
    if op == "syscall": return [0x0C]
    if op == "break": return [0x0D]
    if op == "sync": return [0x0F]
    if op in IMMOPS: return [I(IMMOPS[op], reg(a[1]), reg(a[0]), num(a[2]))]
    if op == "lui": return [I(15, 0, reg(a[0]), num(a[1]))]
    if op in MEMOPS:
        off, base = mem(a[1])
        rt = freg(a[0]) if op[-1] == "1" and op not in ("cache",) and op.endswith("c1") else (num(a[0]) if op == "cache" else reg(a[0]))
        return [I(MEMOPS[op], base, rt, off)]
    if op in BR2: return [I(BR2[op], reg(a[0]), reg(a[1]), boff(a[2]))]
    if op in BR1: return [I(BR1[op], reg(a[0]), 0, boff(a[1]))]
    if op in REGIMM:
        if op.startswith("t"): return [I(1, reg(a[0]), REGIMM[op], num(a[1]))]
        return [I(1, reg(a[0]), REGIMM[op], boff(a[1]))]
    if op == "j": return [2 << 26 | (target(a[0]) >> 2) & 0x3FFFFFF]
    if op == "jal": return [3 << 26 | (target(a[0]) >> 2) & 0x3FFFFFF]
    if op in ("mfc0", "dmfc0", "mtc0", "dmtc0"):
        rs = {"mfc0": 0, "dmfc0": 1, "mtc0": 4, "dmtc0": 5}[op]
        return [0x10 << 26 | rs << 21 | reg(a[0]) << 16 | cop0reg(a[1]) << 11]
    if op in ("tlbr", "tlbwi", "tlbwr", "tlbp", "eret"):
        return [0x10 << 26 | 1 << 25 | {"tlbr": 1, "tlbwi": 2, "tlbwr": 6, "tlbp": 8, "eret": 0x18}[op]]
    if op in ("mfc1", "dmfc1", "cfc1", "mtc1", "dmtc1", "ctc1"):
        rs = {"mfc1": 0, "dmfc1": 1, "cfc1": 2, "mtc1": 4, "dmtc1": 5, "ctc1": 6}[op]
        fr = num(a[1].lstrip("$")) if op in ("cfc1", "ctc1") else freg(a[1])
        return [0x11 << 26 | rs << 21 | reg(a[0]) << 16 | fr << 11]
    if op in ("bc1f", "bc1t", "bc1fl", "bc1tl"):
        return [0x11 << 26 | 8 << 21 | {"bc1f": 0, "bc1t": 1, "bc1fl": 2, "bc1tl": 3}[op] << 16 | boff(a[0])]
    # COP1 arithmetic: name.fmt
    base, _, f = op.rpartition(".")
    if f in FMT:
        fm = FMT[f]
        if base.startswith("c."):
            return [0x11 << 26 | fm << 21 | freg(a[1]) << 16 | freg(a[0]) << 11 | FCMP[base[2:]]]
        fn = FOPS[base]
        if base in ("sqrt", "abs", "mov", "neg") or base.startswith(("round", "trunc", "ceil", "floor", "cvt")):
            return [0x11 << 26 | fm << 21 | freg(a[1]) << 11 | freg(a[0]) << 6 | fn]
        return [0x11 << 26 | fm << 21 | freg(a[2]) << 16 | freg(a[1]) << 11 | freg(a[0]) << 6 | fn]
    raise ValueError("unknown instruction: " + l)

def _dli(rt, v):
    return [I(15, 0, rt, v >> 48), I(13, rt, rt, v >> 32), R(0, 0, rt, rt, 16, 0x38),
            I(13, rt, rt, v >> 16), R(0, 0, rt, rt, 16, 0x38), I(13, rt, rt, v)]
