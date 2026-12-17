"""Tiny RSP assembler: scalar subset, COP0/COP2 moves, vector ops, LWC2/SWC2."""
VFUNC = dict(vmulf=0, vmulu=1, vrndp=2, vmulq=3, vmudl=4, vmudm=5, vmudn=6, vmudh=7,
             vmacf=8, vmacu=9, vrndn=10, vmacq=11, vmadl=12, vmadm=13, vmadn=14, vmadh=15,
             vadd=16, vsub=17, vabs=19, vaddc=20, vsubc=21, vsar=29,
             vlt=32, veq=33, vne=34, vge=35, vcl=36, vch=37, vcr=38, vmrg=39,
             vand=40, vnand=41, vor=42, vnor=43, vxor=44, vnxor=45,
             vrcp=48, vrcpl=49, vrcph=50, vmov=51, vrsq=52, vrsql=53, vrsqh=54, vnop=55)
LOADS = dict(lbv=0, lsv=1, llv=2, ldv=3, lqv=4, lrv=5, lpv=6, luv=7, lhv=8, lfv=9, lwv=10, ltv=11)
I_OPS = dict(beq=4, bne=5, blez=6, bgtz=7, addi=8, addiu=9, slti=10, sltiu=11, andi=12, ori=13,
             xori=14, lui=15, lb=32, lh=33, lw=35, lbu=36, lhu=37, lwu=39, sb=40, sh=41, sw=43)
R_OPS = dict(sll=0, srl=2, sra=3, sllv=4, srlv=6, srav=7, jr=8, jalr=9, brk=13,
             add=32, addu=33, sub=34, subu=35, and_=36, or_=37, xor=38, nor=39, slt=42, sltu=43)

def vop(name, vd, vs, vt, e=0):
    return 0x4A000000 | (e << 21) | (vt << 16) | (vs << 11) | (vd << 6) | VFUNC[name]

def vload(name, vt, e, off, base=0, store=False):
    """off is in bytes; scaled by the access size like the hardware does."""
    sh = {'b': 0, 's': 1, 'l': 2, 'd': 3, 'q': 4, 'r': 4, 'p': 3, 'u': 3, 'h': 4, 'f': 4, 'w': 4, 't': 4}[name[1]]
    assert off % (1 << sh) == 0
    op = LOADS[name if not store else 'l' + name[1:]]
    return ((0xE8 if store else 0xC8) << 24) | (base << 21) | (vt << 16) | (op << 11) | (e << 7) | ((off >> sh) & 0x7F)

def i_type(name, rt, rs, imm):
    return (I_OPS[name] << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF)

def r_type(name, rd, rs, rt, sh=0):
    return (rs << 21) | (rt << 16) | (rd << 11) | (sh << 6) | R_OPS[name]

def mfc2(rt, vd, e=0): return 0x48000000 | (rt << 16) | (vd << 11) | (e << 7)
def cfc2(rt, c): return 0x48400000 | (rt << 16) | (c << 11)
def mtc2(rt, vd, e=0): return 0x48800000 | (rt << 16) | (vd << 11) | (e << 7)
def ctc2(rt, c): return 0x48C00000 | (rt << 16) | (c << 11)
def mfc0(rt, r): return 0x40000000 | (rt << 16) | (r << 11)
def mtc0(rt, r): return 0x40800000 | (rt << 16) | (r << 11)
def j(addr, link=False): return ((3 if link else 2) << 26) | ((addr >> 2) & 0x3FFFFFF)
NOP = 0
BREAK = r_type('brk', 0, 0, 0)

def program(words):
    words = list(words) + [BREAK]
    assert len(words) <= 1024
    return b''.join(w.to_bytes(4, 'big') for w in words).ljust(4096, b'\0')
