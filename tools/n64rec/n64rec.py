#!/usr/bin/env python3
"""n64rec: turns the code of an Ocarina of Time or Majora's Mask ROM into C that Spark Play's N64 core can run
instead of interpreting it. See README.md.

    python3 -I tools/n64rec/n64rec.py rom.z64 -o out/            writes the C files
    python3 -I tools/n64rec/n64rec.py rom.z64 -o out/ --build oot.so   ... and compiles them

Only the ROM's own boot and code segments are read; nothing of it is kept in this repo. The
output is the same for the same ROM and options.
"""
import argparse
import concurrent.futures
import os
import shutil
import struct
import subprocess
import sys
import time

FNV_OFF = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
M64 = (1 << 64) - 1


def fnv(b):
    h = FNV_OFF
    for x in b:
        h = ((h ^ x) * FNV_PRIME) & M64
    return h


# ── the ROM ──

def load_rom(path):
    d = open(path, 'rb').read()
    if len(d) < 0x1000:
        raise SystemExit('%s is too small to be an N64 ROM.' % path)
    m = d[:4]
    if m == b'\x80\x37\x12\x40':
        pass
    elif m == b'\x37\x80\x40\x12':      # .v64, byte-swapped
        d = b''.join(d[i + 1:i + 2] + d[i:i + 1] for i in range(0, len(d) - 1, 2))
    elif m == b'\x40\x12\x37\x80':      # .n64, word-swapped
        d = b''.join(d[i + 3:i + 4] + d[i + 2:i + 3] + d[i + 1:i + 2] + d[i:i + 1] for i in range(0, len(d) - 3, 4))
    else:
        raise SystemExit('%s doesn\'t start like an N64 ROM.' % path)
    return d


def yaz0(src):
    size = struct.unpack('>I', src[4:8])[0]
    out = bytearray()
    i = 16
    n = len(src)
    while len(out) < size and i < n:
        hdr = src[i]
        i += 1
        for _ in range(8):
            if len(out) >= size:
                break
            if hdr & 0x80:
                out.append(src[i])
                i += 1
            else:
                b1, b2 = src[i], src[i + 1]
                i += 2
                dist = (((b1 & 15) << 8) | b2) + 1
                cnt = b1 >> 4
                if cnt == 0:
                    cnt = src[i] + 18
                    i += 1
                else:
                    cnt += 2
                s = len(out) - dist
                if dist >= cnt:
                    out += out[s:s + cnt]
                else:
                    for k in range(cnt):
                        out.append(out[s + k])
            hdr = (hdr << 1) & 0xFF
    return bytes(out[:size])


def find_dmadata(rom):
    pat = struct.pack('>IIII', 0, 0x1060, 0, 0)
    i = rom.find(pat)
    while i >= 0 and i % 16:
        i = rom.find(pat, i + 1)
    if i < 0:
        raise SystemExit('No dmadata table found: this isn\'t an Ocarina of Time ROM.')
    ents = []
    while i + 16 <= len(rom):
        v0, v1, r0, r1 = struct.unpack('>IIII', rom[i:i + 16])
        if v0 == 0 and v1 == 0 and r0 == 0 and r1 == 0 and ents:
            break
        if v1 < v0 or v1 > 0x4000000:
            break
        ents.append((v0, v1, r0, r1))
        i += 16
    return ents


def entry_data(rom, e):
    v0, v1, r0, r1 = e
    if r1 == 0:
        return rom[r0:r0 + (v1 - v0)]
    if rom[r0:r0 + 4] != b'Yaz0':
        return rom[r0:r1]
    return yaz0(rom[r0:r1])


class Seg:
    def __init__(self, name, vaddr, data):
        self.name, self.vaddr, self.data = name, vaddr, data
        self.end = vaddr + len(data)
        self.text_end = self.end


def sext(v):
    return v & 0xFFFFFFFF


# where each known build's code file is in the ROM's file table, and where the game loads it
# (measured in RAM): (game code, revision) -> (file index, load address)
BUILDS = {
    ('CZLE', 15): (27, 0x80010EE0),     # Ocarina of Time, GameCube US and Master Quest
    ('CZLE', 0): (27, 0x800110A0),      # Ocarina of Time, N64 1.0
    ('NZSE', 0): (31, 0x800A5AC0),      # Majora's Mask, N64 US
}


def build_of(rom):
    return BUILDS.get((rom[0x3B:0x3F].decode('ascii', 'replace'), rom[0x3F]))


def find_segments(rom, code_vaddr, want_boot, code_file=None):
    entry = struct.unpack('>I', rom[8:12])[0]
    segs = []
    ents = find_dmadata(rom)
    if want_boot:
        # IPL3 copies the ROM from 0x1000 to the entry point; the "boot" file and the entry stub
        # in front of it are all of that which is code.
        boot = ents[1] if len(ents) > 1 else None
        if boot and boot[0] == 0x1060:
            segs.append(Seg('boot', entry, rom[0x1000:boot[1]]))
            # the entry stub in front of the boot file runs once, at power-on, and Majora's Mask
            # clears it afterwards: in the same page as the idle loop, it would make the whole
            # page fail its check. Its blocks are left to the interpreter.
            segs[-1].stub_end = entry + boot[0] - 0x1000
    cand = []
    for k, e in enumerate(ents[:64]):
        if e[3] != 0 and rom[e[2]:e[2] + 4] == b'Yaz0':
            cand.append((e[1] - e[0], k))
    if not cand and code_file is None:
        raise SystemExit('No compressed code segment found: give --code-file.')
    cand.sort(reverse=True)
    k = code_file if code_file is not None else cand[0][1]
    if not (0 <= k < len(ents)) or ents[k][1] - ents[k][0] < 0x10000:
        raise SystemExit('File %d is not a code segment.' % k)
    segs.append(Seg('code', code_vaddr, entry_data(rom, ents[k])))
    for s in segs:
        # the end of the text: the last "jr ra" and its delay slot. Everything after is data. The
        # data can hold that word too (other processors' code, tables): the text ends at the first
        # stretch of 64 KB without one.
        last = -1
        for i in range(0, len(s.data) - 3, 4):
            if s.data[i:i + 4] == b'\x03\xE0\x00\x08':
                if last >= 0 and i - last > 0x10000:
                    break
                last = i
        s.text_end = s.vaddr + (last + 8 if last >= 0 else len(s.data))
        s.text_end = min(s.text_end, s.end)
    return segs, entry


# ── decoding ──

def simm16(w):
    x = w & 0xFFFF
    return x - 0x10000 if x & 0x8000 else x


def u64c(v):
    return '0x%XULL' % (v & M64)


def A(addr):
    """a guest address as the CPU holds it: sign-extended"""
    return '0x%016XULL' % (((addr & 0xFFFFFFFF) | (0xFFFFFFFF00000000 if addr & 0x80000000 else 0)))


def R(i):
    return 'R[%d]' % i


# opcodes the interpreter knows (others raise Reserved Instruction)
KNOWN_OPS = set([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20, 21, 22, 23, 24, 25,
                 26, 27, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 52, 53, 55,
                 56, 57, 60, 61, 63])
SPECIAL_OK = set([0, 2, 3, 4, 6, 7, 8, 9, 12, 13, 15, 16, 17, 18, 19, 20, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
                  32, 33, 34, 35, 36, 37, 38, 39, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 54, 56, 58, 59, 60, 62, 63])


def valid(w):
    op = w >> 26
    if op not in KNOWN_OPS:
        return False
    if op == 0 and (w & 63) not in SPECIAL_OK:
        return False
    return True


def is_jump(w):
    """(kind, target, always, link, likely) for a branch or jump, else None. `target` is
    None for register jumps."""
    op = w >> 26
    rs, rt = (w >> 21) & 31, (w >> 16) & 31
    if op == 0:
        f = w & 63
        if f == 8:
            return ('jr', None, True, False, False)
        if f == 9:
            return ('jalr', None, True, True, False)
        return None
    if op == 2:
        return ('j', None, True, False, False)
    if op == 3:
        return ('jal', None, True, True, False)
    if op == 1 and rt in (0, 1, 2, 3, 0x10, 0x11, 0x12, 0x13):
        return ('regimm', None, rt == 1 and rs == 0 or (rt == 0x11 and rs == 0), rt >= 0x10, rt in (2, 3, 0x12, 0x13))
    if 4 <= op <= 7:
        always = op == 4 and rs == rt
        return ('b', None, always, False, False)
    if 0x14 <= op <= 0x17:
        return ('b', None, False, False, True)
    if op == 0x11 and rs == 8:
        return ('bc1', None, False, False, (rt & 3) >= 2)
    return None


class Unit:
    """Decodes words of one place in the guest's memory."""

    def __init__(self, segs, ctx=None):
        self.segs = segs
        self.ctx = ctx          # an Overlay when translating one (position independent), else None

    def word(self, a):
        for s in self.segs:
            if s.vaddr <= a < s.end:
                o = a - s.vaddr
                return struct.unpack('>I', s.data[o:o + 4])[0]
        return None

    def seg_of(self, a):
        for s in self.segs:
            if s.vaddr <= a < s.end:
                return s
        return None

    def in_text(self, a):
        s = self.seg_of(a)
        return s is not None and a < s.text_end


def plain(w):
    """C for a non-branch instruction that has no side effects beyond the registers and
    can't raise an exception, as (statement or '') -- or None if it must go through the
    interpreter."""
    op = w >> 26
    rs, rt, rd, sa = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31
    s = simm16(w)
    imm = w & 0xFFFF
    if op == 0:
        f = w & 63
        S = 'RSE32(%s)'
        e = None
        if f == 0x00: e = S % ('R[%d] << %d' % (rt, sa))
        elif f == 0x02: e = S % ('(u32)R[%d] >> %d' % (rt, sa))
        elif f == 0x03: e = '(u64)(s64)(s32)(u32)((s64)R[%d] >> %d)' % (rt, sa)
        elif f == 0x04: e = S % ('R[%d] << (R[%d] & 31)' % (rt, rs))
        elif f == 0x06: e = S % ('(u32)R[%d] >> (R[%d] & 31)' % (rt, rs))
        elif f == 0x07: e = '(u64)(s64)(s32)(u32)((s64)R[%d] >> (R[%d] & 31))' % (rt, rs)
        elif f == 0x0F: return ''
        elif f == 0x10: e = 'c->hi'
        elif f == 0x12: e = 'c->lo'
        elif f == 0x11: return 'c->hi = R[%d];' % rs
        elif f == 0x13: return 'c->lo = R[%d];' % rs
        elif f == 0x14: e = 'R[%d] << (R[%d] & 63)' % (rt, rs)
        elif f == 0x16: e = 'R[%d] >> (R[%d] & 63)' % (rt, rs)
        elif f == 0x17: e = '(u64)((s64)R[%d] >> (R[%d] & 63))' % (rt, rs)
        elif f == 0x21: e = S % ('R[%d] + R[%d]' % (rs, rt))
        elif f == 0x23: e = S % ('R[%d] - R[%d]' % (rs, rt))
        elif f == 0x24: e = 'R[%d] & R[%d]' % (rs, rt)
        elif f == 0x25: e = 'R[%d] | R[%d]' % (rs, rt)
        elif f == 0x26: e = 'R[%d] ^ R[%d]' % (rs, rt)
        elif f == 0x27: e = '~(R[%d] | R[%d])' % (rs, rt)
        elif f == 0x2A: e = '(u64)((s64)R[%d] < (s64)R[%d])' % (rs, rt)
        elif f == 0x2B: e = '(u64)(R[%d] < R[%d])' % (rs, rt)
        elif f == 0x2D: e = 'R[%d] + R[%d]' % (rs, rt)
        elif f == 0x2F: e = 'R[%d] - R[%d]' % (rs, rt)
        elif f == 0x38: e = 'R[%d] << %d' % (rt, sa)
        elif f == 0x3A: e = 'R[%d] >> %d' % (rt, sa)
        elif f == 0x3B: e = '(u64)((s64)R[%d] >> %d)' % (rt, sa)
        elif f == 0x3C: e = 'R[%d] << %d' % (rt, sa + 32)
        elif f == 0x3E: e = 'R[%d] >> %d' % (rt, sa + 32)
        elif f == 0x3F: e = '(u64)((s64)R[%d] >> %d)' % (rt, sa + 32)
        else: return None
        return '' if rd == 0 else 'R[%d] = %s;' % (rd, e)
    e = None
    if op == 0x09: e = 'RSE32(R[%d] + %s)' % (rs, u64c(s))
    elif op == 0x0A: e = '(u64)((s64)R[%d] < %dLL)' % (rs, s)
    elif op == 0x0B: e = '(u64)(R[%d] < %s)' % (rs, u64c(s))
    elif op == 0x0C: e = 'R[%d] & 0x%X' % (rs, imm)
    elif op == 0x0D: e = 'R[%d] | 0x%X' % (rs, imm)
    elif op == 0x0E: e = 'R[%d] ^ 0x%X' % (rs, imm)
    elif op == 0x0F: e = u64c(((imm << 16) & 0xFFFFFFFF) | (0xFFFFFFFF00000000 if imm & 0x8000 else 0))
    elif op == 0x19: e = 'R[%d] + %s' % (rs, u64c(s))
    else: return None
    return '' if rt == 0 else 'R[%d] = %s;' % (rt, e)


def is_mtc0(w):
    return (w >> 26) == 0x10 and ((w >> 21) & 31) in (4, 5)


def is_eret(w):
    return (w >> 26) == 0x10 and ((w >> 21) & 31) >= 0x10 and (w & 63) == 0x18


class Block:
    def __init__(self, vaddr):
        self.vaddr = vaddr
        self.lines = []
        self.nbytes = 0
        self.ninsn = 0
        self.leaders = []
        self.calls = []


def cond_expr(w):
    op = w >> 26
    rs, rt = (w >> 21) & 31, (w >> 16) & 31
    if op == 1:
        r = rt & 3
        return {0: '(s64)R[%d] < 0', 1: '(s64)R[%d] >= 0', 2: '(s64)R[%d] < 0', 3: '(s64)R[%d] >= 0'}[r] % rs
    o = (op - 4) if op < 8 else (op - 0x14)
    if o == 0: return 'R[%d] == R[%d]' % (rs, rt)
    if o == 1: return 'R[%d] != R[%d]' % (rs, rt)
    if o == 2: return '(s64)R[%d] <= 0' % rs
    return '(s64)R[%d] > 0' % rs


# loads and stores done in place when the address is plain RDRAM (vr4300_rec.h)
MEMOPS = {0x20: 'RB_LB', 0x21: 'RB_LH', 0x23: 'RB_LW', 0x24: 'RB_LBU', 0x25: 'RB_LHU', 0x27: 'RB_LWU',
          0x37: 'RB_LD64', 0x28: 'RB_SB', 0x29: 'RB_SH', 0x2B: 'RB_SW', 0x3F: 'RB_SD'}


def _lo_expr(a0):
    return '(u16)(0x%08Xu + d32)' % a0


def _iw(w, r):
    """the C expression for the instruction word at a relocated place"""
    if r is None:
        return '0x%08Xu' % w
    if r[0] == 'lo':
        return '((0x%08Xu & 0xFFFF0000u) | %s)' % (w, _lo_expr(r[1]))
    if r[0] == 'hi':
        return '((0x%08Xu & 0xFFFF0000u) | (u16)((0x%08Xu + d32 + 0x8000u) >> 16))' % (w, r[1])
    return '0x%08Xu' % w


def reloc_plain(w, r):
    """plain() for an instruction the loader patches: its immediate is computed when it runs.
    None if it isn't a kind this handles."""
    op = w >> 26
    rs, rt = (w >> 21) & 31, (w >> 16) & 31
    if r[0] == 'hi':
        if op != 0x0F:
            return None
        return '' if rt == 0 else 'R[%d] = RSE32(((u32)(0x%08Xu + d32 + 0x8000u)) & 0xFFFF0000u);' % (rt, r[1])
    if r[0] == 'lo':
        lo = '(u64)(s64)(s16)%s' % _lo_expr(r[1])
        if op == 0x09: e = 'RSE32(R[%d] + %s)' % (rs, lo)
        elif op == 0x19: e = 'R[%d] + %s' % (rs, lo)
        elif op == 0x0D: e = 'R[%d] | (u64)%s' % (rs, _lo_expr(r[1]))
        else: return None
        return '' if rt == 0 else 'R[%d] = %s;' % (rt, e)
    return None


def build_block(U, start):
    b = Block(start)
    L = b.lines
    cur = start
    pend = 0            # plain instructions since the last interpreter call
    ctx = U.ctx
    rel = ctx.rel if ctx else {}
    AA = (lambda x: 'OA(%s)' % A(x)) if ctx else A

    def relat(a):
        return rel.get(a - ctx.vram) if ctx else None

    def flush():
        nonlocal pend
        k = pend * 3
        pend = 0
        return k

    def plain_at(w, a):
        r = relat(a)
        if r is None:
            return plain(w)
        return reloc_plain(w, r)

    while True:
        w = U.word(cur)
        if w is None or not U.in_text(cur):
            return None
        j = is_jump(w)
        r = relat(cur)
        if r is not None and r[0] == 'jal' and not (j and j[0] in ('j', 'jal')):
            return None
        if j is None:
            if not valid(w):
                if cur == start:
                    return None
                L.append('RB_STEP(%d, 0x%08Xu, %s);' % (flush(), w, AA(cur)))
                L.append('RB_XIT();')
                b.ninsn += 1
                cur += 4
                break
            p = plain_at(w, cur)
            if p is not None:
                if p:
                    L.append(p)
                pend += 1
                b.ninsn += 1
                cur += 4
            elif r is not None and r[0] == 'hi':
                return None             # a relocation on something this doesn't know how to patch
            elif is_mtc0(w):
                L.append('RB_STEPB(%d, 0x%08Xu, %s);' % (flush(), w, AA(cur)))
                b.ninsn += 1
                cur += 4
                b.leaders.append(cur)   # the code goes on after the write, unless it took an interrupt
                break
            else:
                mem = MEMOPS.get(w >> 26)
                if mem:
                    off = ('(s16)%s' % _lo_expr(r[1])) if r is not None else str(((w & 0xFFFF) ^ 0x8000) - 0x8000)
                    L.append('%s(%d, %d, %d, %s, %s, %s);' % (mem, flush(), (w >> 16) & 31,
                             (w >> 21) & 31, off, _iw(w, r), AA(cur)))
                else:
                    L.append('RB_STEP(%d, %s, %s);' % (flush(), _iw(w, r), AA(cur)))
                b.ninsn += 1
                cur += 4
                if is_eret(w) or (w >> 26 == 0 and (w & 63) in (0x0C, 0x0D)):
                    L.append('RB_XIT();')
                    break
            if not ctx and (cur & 0xFFF) == 0:
                L.append('hc += %d;' % flush())
                L.append('RB_FIN(%s);' % AA(cur))
                b.leaders.append(cur)
                break
            continue

        # a branch or jump: it and its delay slot, which must be in this page. When they can't be
        # translated, the translated code stops in front of them and hands the rest of the block to
        # the interpreter, which takes the pair and ends the block at the same place.
        slot = U.word(cur + 4)
        rs_ = relat(cur + 4)
        if ((not ctx and (cur & 0xFFF) == 0xFFC) or slot is None or is_jump(slot) is not None
                or not valid(slot) or not U.in_text(cur + 4) or (rs_ is not None and rs_[0] == 'jal')):
            if cur == start:
                return None
            # the interpreter runs the pair inside this block, so the block ends where it would
            L.append('RB_INTERP(%d, %s);' % (flush(), AA(cur)))
            # where the pair goes on to is still code to find
            if j[0] in ('b', 'regimm', 'bc1'):
                b.leaders.append((cur + 4 + (simm16(w) << 2)) & 0xFFFFFFFF)
            elif j[0] in ('j', 'jal'):
                b.leaders.append(((cur + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2))
            if not j[2] or j[3]:
                b.leaders.append(cur + 8)
            break
        kind, _, always, link, likely = j
        op = w >> 26
        rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
        L.append('{')
        target = None
        if kind == 'bc1':
            L.append('if (RB_UNLIKELY(!(c->cop0[12] & 0x20000000u))) RB_STEP(%d, 0x%08Xu, %s);' % (pend * 3, w, AA(cur)))
        pre = flush() + 3
        if kind in ('b', 'regimm', 'bc1'):
            target = (cur + 4 + (simm16(w) << 2)) & 0xFFFFFFFF
            if kind == 'bc1':
                cx = '(c->fcr31 & 0x800000u) != 0'
                if (rt & 1) == 0:
                    cx = '(c->fcr31 & 0x800000u) == 0'
            else:
                cx = cond_expr(w)
            if always:
                L.append('hc += %d;' % pre)
            else:
                L.append('int t_ = %s;' % cx)
                L.append('hc += %d;' % pre)
            if link:
                L.append('R[31] = %s;' % AA(cur + 8))
            if likely:
                L.append('if (!t_) RB_FIN(%s);' % AA(cur + 8))
            dest = AA(target) if always else 't_ ? %s : %s' % (AA(target), AA(cur + 8))
            b.leaders.append(target)
            if not always or link:
                b.leaders.append(cur + 8)
        elif kind in ('j', 'jal'):
            target = (((cur + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2))
            L.append('hc += %d;' % pre)
            if ctx:
                inside = ctx.vram <= target < ctx.vram + ctx.size
                if (r is not None) != inside:
                    return None         # a jump into the overlay the loader doesn't patch, or the reverse
            if kind == 'jal':
                L.append('R[31] = %s;' % AA(cur + 8))
                b.calls.append(target)
                b.leaders.append(cur + 8)
            dest = AA(target) if (r is not None or not ctx) else A(target)
            b.leaders.append(target)
        else:       # jr, jalr
            L.append('u64 t_ = R[%d];' % rs)
            L.append('hc += %d;' % pre)
            if kind == 'jalr':
                if rd:
                    L.append('R[%d] = %s;' % (rd, AA(cur + 8)))
                b.leaders.append(cur + 8)
            dest = 't_'
        # the delay slot
        p = plain_at(slot, cur + 4)
        if p is not None:
            if p:
                L.append(p)
            L.append('hc += 3;')
        elif rs_ is not None and rs_[0] == 'hi':
            return None
        else:
            L.append('RB_STEPD(0, %s, %s);' % (_iw(slot, rs_), AA(cur + 4)))
        L.append('RB_FIN(%s);' % dest)
        L.append('}')
        b.ninsn += 2
        cur += 8
        break
    b.nbytes = cur - start
    return b


# ── overlays ──
# The game loads actors, game states and a few more as overlay files: text, data and rodata,
# then a table of relocations, then the table's offset from the end. The files hold the code as
# linked (at vram), and the game patches it for wherever it put it (Overlay_Relocate): jal
# targets, and lui/lo16 pairs, and words in the data. The translation works on the linked text
# and adds the load offset d where the patched instructions use it.

R_WORD, R_JAL, R_HI, R_LO = 2, 4, 5, 6


class Overlay:
    def __init__(self, idx, ent, vram, vram_end, data):
        self.idx, self.ent, self.vram, self.vram_end = idx, ent, vram, vram_end
        n = len(data)
        hdr = struct.unpack('>I', data[-4:])[0]
        base = n - hdr
        ts, ds, rs, bs, nr = struct.unpack('>5I', data[base:base + 20])
        self.size = ts
        self.nreloc = nr
        self.text = data[:ts]
        self.data = data[ts:ts + ds + rs]
        self.dsize = ds
        words = struct.unpack('>%dI' % nr, data[base + 20:base + 20 + 4 * nr])
        # text: (offset) -> ('jal', 0) / ('hi', address) / ('lo', address), the address being the
        # one the pair makes at link time
        self.rel = {}
        self.relocs = []                # the same, in order, for the runtime: (offset, kind, a0)
        self.dwords = []                # the data words that are addresses: their link-time values
        his, hi_imm, after_lo = [], 0, False
        for w in words:
            sec, typ, off = w >> 30, (w >> 24) & 0x3F, w & 0xFFFFFF
            if sec == 1:
                if off + 4 > ts:
                    raise ValueError('relocation outside the text')
                tw = struct.unpack('>I', self.text[off:off + 4])[0]
                if typ == R_JAL:
                    self.rel[off] = ('jal', 0)
                elif typ == R_HI:
                    if after_lo:
                        his, after_lo = [], False
                    his.append(off)
                    if len(his) == 1:
                        hi_imm = tw & 0xFFFF
                elif typ == R_LO:
                    a0 = ((hi_imm << 16) + simm16(tw)) & 0xFFFFFFFF
                    for h in his:
                        if h not in self.rel:
                            self.rel[h] = ('hi', a0)
                    self.rel[off] = ('lo', a0)
                    after_lo = True
                elif typ != R_WORD:
                    raise ValueError('relocation type %d' % typ)
            elif sec in (2, 3) and typ == R_WORD:
                o = ds + off if sec == 3 else off
                if o + 4 <= len(self.data):
                    self.dwords.append(struct.unpack('>I', self.data[o:o + 4])[0])
        for o in sorted(self.rel):
            k, a = self.rel[o]
            self.relocs.append((o, k, a))


def find_overlays(rom, ents, code):
    """The overlays a code segment names: four words (rom start, rom end, vram start, vram end) of
    its data that match a file in the ROM's table. Returns the overlays (sorted by vram) and
    the slots (guest address of the word the game fills with the load address, overlay)."""
    vmap = {e[0]: (i, e) for i, e in enumerate(ents)}
    cache = {}
    slots = []
    for o in range(0, len(code) - 19, 4):
        a, b, c, d = struct.unpack('>IIII', code[o:o + 16])
        if a not in vmap or vmap[a][1][1] != b or not (0x80000000 <= c < d < 0x81000000):
            continue
        k, e = vmap[a]
        if k not in cache:
            try:
                ov = Overlay(k, e, c, d, entry_data(rom, e))
                ok = ov.size > 0 and b - a >= ov.size and (d - c) >= ov.size
            except (ValueError, struct.error):
                ok = False
            cache[k] = ov if ok else None
        ov = cache[k]
        if ov is not None and ov.vram == c:
            slots.append((o + 16, ov))
    ovs = sorted((v for v in cache.values() if v is not None), key=lambda v: v.vram)
    for i, v in enumerate(ovs):
        v.index = i
    return ovs, slots


def overlay_roots(ov):
    roots = set([ov.vram])
    lo, hi = ov.vram, ov.vram + ov.size
    for o, k, a in ov.relocs:
        if k == 'jal':
            w = struct.unpack('>I', ov.text[o:o + 4])[0]
            t = (0x80000000 | ((w & 0x3FFFFFF) << 2))
            if lo <= t < hi:
                roots.add(t)
        elif k == 'lo' and lo <= a < hi and a & 3 == 0:
            roots.add(a)
    for v in ov.dwords:
        if lo <= v < hi and v & 3 == 0:
            roots.add(v)
    return roots


# ── finding the code ──

def find_roots(U, entry, ovs=()):
    roots = set()           # sure: the entry and jal targets
    guess = set()           # addresses built in code or kept in data, and what follows a return

    def plausible(a):
        # a guess is kept if its first block translates and stays in the text, which drops data
        # and other processors' code kept here (like the RSP's boot code, which a task points to)
        bl = build_block(U, a)
        return bl is not None and all(U.in_text(t) for t in bl.leaders)

    if U.in_text(entry):
        roots.add(entry)
    for s in U.segs:
        # jal targets anywhere in the text, and the addresses that lui + addiu/ori build
        lui = {}
        for a in range(s.vaddr, s.text_end, 4):
            w = U.word(a)
            op = w >> 26
            if w == 0x03E00008 and a + 8 < s.text_end:
                # after a return and its delay slot usually comes the next function, even one
                # nothing here calls directly (reached through a pointer the game builds)
                n = U.word(a + 8)
                if n and valid(n):
                    guess.add(a + 8)
            if op == 3:
                t = ((a + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
                if U.in_text(t):
                    roots.add(t)
            elif op == 0x0F:
                lui[(w >> 16) & 31] = (a, (w & 0xFFFF) << 16)
            elif op in (0x09, 0x0D) and ((w >> 21) & 31) in lui:
                la, hi = lui[(w >> 21) & 31]
                if a - la <= 32:
                    v = (hi + (simm16(w) if op == 9 else (w & 0xFFFF))) & 0xFFFFFFFF
                    if v & 3 == 0 and U.in_text(v) and v >= 0x80000000:
                        guess.add(v)
        # words in the data that point into the text (function tables, jump tables)
        for a in range(s.text_end, s.end - 3, 4):
            v = U.word(a)
            if v & 3 == 0 and U.in_text(v):
                guess.add(v)
    # the overlays call into this code and keep pointers to it in their data
    for ov in ovs:
        for blob in (ov.text, ov.data):
            for o in range(0, len(blob) - 3, 4):
                w = struct.unpack('>I', blob[o:o + 4])[0]
                if blob is ov.text:
                    if w >> 26 != 3:
                        continue
                    w = 0x80000000 | ((w & 0x3FFFFFF) << 2)
                if w & 3 == 0 and U.in_text(w):
                    (roots if blob is ov.text else guess).add(w)
    roots |= set(a for a in guess - roots if U.in_text(a) and plausible(a))
    return roots


def discover(U, entry, log, ovs=()):
    roots = sorted(find_roots(U, entry, ovs))
    blocks = {}
    bad = set()
    work = list(roots)
    while work:
        a = work.pop()
        if a in blocks or a in bad:
            continue
        if not U.in_text(a):
            continue
        bl = build_block(U, a)
        if bl is None:
            bad.add(a)
            continue
        blocks[a] = bl
        for t in bl.leaders:
            if t not in blocks and t not in bad:
                work.append(t)
    log('%d roots, %d blocks, %d starts dropped' % (len(roots), len(blocks), len(bad)))
    return [blocks[a] for a in sorted(blocks)]


def discover_overlay(ov):
    """The blocks of one overlay, translated at its link address."""
    seg = Seg('ovl%d' % ov.idx, ov.vram, ov.text)
    U = Unit([seg], ctx=ov)
    blocks, bad = {}, set()
    work = sorted(overlay_roots(ov))
    while work:
        a = work.pop()
        if a in blocks or a in bad or not U.in_text(a):
            continue
        bl = build_block(U, a)
        if bl is None or bl.nbytes > 0xFFFF:
            bad.add(a)
            continue
        blocks[a] = bl
        for t in bl.leaders:
            if t not in blocks and t not in bad:
                work.append(t)
    return [blocks[a] for a in sorted(blocks)]


# ── writing ──

HEADER = '/* made by tools/n64rec/n64rec.py: do not edit */\n#include "n64/vr4300_rec.h"\n\n'


def write_chunk(path, idx, blocks, seg_bytes):
    out = [HEADER]
    for b in blocks:
        out.append('static void b_%08X(n64 *n) {\n    RB_BEGIN();\n' % b.vaddr)
        for ln in b.lines:
            out.append('    ' + ln + '\n')
        out.append('}\n')
    out.append('\nconst rec_block rec_blocks_%d[] = {\n' % idx)
    for b in blocks:
        out.append('    { 0x%08Xu, %d, %d, b_%08X, 0x%016XULL },\n' % (b.vaddr, b.nbytes, b.ninsn, b.vaddr, b.hash))
    out.append('};\nconst unsigned rec_nblocks_%d = %d;\n' % (idx, len(blocks)))
    with open(path, 'w') as f:
        f.write(''.join(out))


def write_ochunk(path, idx, items):
    """items: (overlay index, Block)"""
    out = [HEADER]
    for k, b in items:
        out.append('static void o%d_%08X(n64 *n) {\n    RBO_BEGIN();\n' % (k, b.vaddr))
        for ln in b.lines:
            out.append('    ' + ln + '\n')
        out.append('}\n')
    out.append('\nconst rec_block orec_blocks_%d[] = {\n' % idx)
    for k, b in items:
        out.append('    { 0x%08Xu, %d, %d, o%d_%08X, 0 },\n' % (b.vaddr, b.nbytes, b.ninsn, k, b.vaddr))
    out.append('};\n')
    with open(path, 'w') as f:
        f.write(''.join(out))


def write_odata(path, ovs, slots, first, counts, base):
    out = [HEADER]
    kinds = {'jal': 0, 'hi': 1, 'lo': 2}
    for ov in ovs:
        n = ov.size // 4
        out.append('static const u32 t_%d[] = {' % ov.index)
        words = struct.unpack('>%dI' % n, ov.text[:n * 4])
        for i, w in enumerate(words):
            out.append(('\n' if i % 8 == 0 else '') + '0x%X,' % w)
        out.append('\n};\n')
        out.append('static const rec_reloc r_%d[] = {\n' % ov.index)
        for o, k, a in ov.relocs:
            out.append('    {0x%X,%d,0x%Xu},\n' % (o, kinds[k], a))
        out.append('    {0,0,0}\n};\n')
    out.append('\nconst rec_ovl rec_ovls[] = {\n')
    for ov in ovs:
        out.append('    { 0x%08Xu, 0x%X, t_%d, %d, r_%d, %d, %d },\n' %
                   (ov.vram, ov.size & ~3, ov.index, len(ov.relocs), ov.index, first[ov.index], counts[ov.index]))
    out.append('};\nconst unsigned rec_novl = %d;\n' % len(ovs))
    out.append('const rec_slot rec_slots[] = {\n')
    for a, ov in slots:
        out.append('    { 0x%08Xu, %d },\n' % (a + base, ov.index))
    out.append('};\nconst unsigned rec_nslots = %d;\n' % len(slots))
    with open(path, 'w') as f:
        f.write(''.join(out))


def write_main(path, nchunks, counts, pages, crc1, crc2, total, onchunks=0, ocounts=(), ototal=0, nov=0, nslots=0, ovl_min=0):
    out = [HEADER]
    out.append('#ifdef _WIN32\n#define REC_EXPORT __declspec(dllexport)\n#else\n#define REC_EXPORT __attribute__((visibility("default")))\n#endif\n\n')
    out.append('const rec_api *rec_api_p;\n\n')
    for i in range(nchunks):
        out.append('extern const rec_block rec_blocks_%d[];\n' % i)
    for i in range(onchunks):
        out.append('extern const rec_block orec_blocks_%d[];\n' % i)
    if nov:
        out.append('extern const rec_ovl rec_ovls[];\nextern const rec_slot rec_slots[];\n')
    else:       # --no-overlays: no overlay tables to point at
        out.append('static const rec_ovl rec_ovls[1];\nstatic const rec_slot rec_slots[1];\n')
    out.append('\nstatic const struct { const rec_block *p; unsigned n; } ochunks[] = {\n')
    for i in range(onchunks):
        out.append('    { orec_blocks_%d, %d },\n' % (i, ocounts[i]))
    out.append('    { 0, 0 }\n};\n')
    out.append('static rec_block all_oblocks[%d];\n' % max(ototal, 1))
    out.append('\nstatic const struct { const rec_block *p; unsigned n; } chunks[] = {\n')
    for i in range(nchunks):
        out.append('    { rec_blocks_%d, %d },\n' % (i, counts[i]))
    out.append('};\n\n')
    out.append('static const rec_page pages[] = {\n')
    for p in pages:
        out.append('    { 0x%08Xu, 0x%X, 0x%X, 0x%016XULL },\n' % p)
    out.append('};\n\n')
    out.append('static rec_block all_blocks[%d];\nstatic rec_info info;\n\n' % max(total, 1))
    out.append('REC_EXPORT int rec_module_init(const rec_api *api, const rec_info **out) {\n')
    out.append('    if (api->version != REC_VERSION) return -1;\n    rec_api_p = api;\n')
    out.append('    if (!info.magic) {\n        unsigned k = 0;\n')
    out.append('        for (unsigned i = 0; i < %d; i++)\n            for (unsigned j = 0; j < chunks[i].n; j++) all_blocks[k++] = chunks[i].p[j];\n' % nchunks)
    out.append('        info.magic = REC_MAGIC; info.version = REC_VERSION;\n')
    out.append('        info.crc1 = 0x%08Xu; info.crc2 = 0x%08Xu;\n' % (crc1, crc2))
    out.append('        info.nblocks = %d; info.npages = %d;\n' % (total, len(pages)))
    out.append('        k = 0;\n        for (unsigned i = 0; i < %d; i++)\n            for (unsigned j = 0; j < ochunks[i].n; j++) all_oblocks[k++] = ochunks[i].p[j];\n' % onchunks)
    out.append('        info.blocks = all_blocks; info.pages = pages;\n')
    out.append('        info.novl = %d; info.nslots = %d; info.ovl_min = 0x%08Xu;\n' % (nov, nslots, ovl_min))
    out.append('        info.ovls = rec_ovls; info.slots = rec_slots; info.oblocks = all_oblocks;\n    }\n')
    out.append('    *out = &info;\n    return 0;\n}\n')
    with open(path, 'w') as f:
        f.write(''.join(out))


def compile_all(files, lib, cc, opt, jobs, incdir, oopt=None):
    # The compiler runs in the files' own folder, on names without one: a Windows user folder can
    # have any letters in it, and a command line only so many.
    here = os.path.dirname(os.path.abspath(files[0]))
    objs = []
    cmds = []
    if os.name == 'nt':
        flags = ['-fno-asynchronous-unwind-tables']
        link = ['-s', '-static-libgcc']
    else:
        flags = ['-fPIC', '-fvisibility=hidden']
        link = []
    for f in files:
        f = os.path.basename(f)
        o = f[:-2] + '.o'
        objs.append(o)
        cmds.append([cc, oopt if oopt and f.startswith('orec_') else opt] + flags
                    + ['-std=gnu11', '-w', '-I' + os.path.abspath(incdir), '-c', f, '-o', o + '.part'])

    # on Windows, gcc looks for its assembler and linker on the PATH
    env = dict(os.environ)
    if os.path.isabs(cc):
        env['PATH'] = os.path.dirname(cc) + os.pathsep + env.get('PATH', '')

    def run(c):
        return subprocess.run(c, env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True, errors='replace', cwd=here,
                              creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))

    def compile_one(c):
        part = os.path.join(here, c[-1])
        if os.path.exists(part[:-5]):        # done before a build that was cut short
            return
        for again in (2, 1, 0):              # a virus scanner can be in the way for a moment
            r = run(c)
            if not r.returncode:
                break
            if not again:
                sys.stderr.write(r.stderr)
                raise SystemExit('Compiling %s failed.' % c[-3])
            time.sleep(1)
        os.replace(part, part[:-5])
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        list(ex.map(compile_one, cmds))
    with open(os.path.join(here, 'objs.rsp'), 'w') as fh:
        fh.write('\n'.join(objs) + '\n')
    r = run([cc, '-shared'] + link + ['-o', 'out.lib', '@objs.rsp'])
    if r.returncode:
        sys.stderr.write(r.stderr)
        raise SystemExit('Linking %s failed.' % lib)
    shutil.move(os.path.join(here, 'out.lib'), lib)
    for o in objs + ['objs.rsp']:
        os.remove(os.path.join(here, o))


def main(argv=None):
    ap = argparse.ArgumentParser(description="Recompile the code of an Ocarina of Time or Majora's Mask ROM to C for Spark Play.")
    ap.add_argument('rom')
    ap.add_argument('-o', '--out', required=True, help='directory for the C files')
    ap.add_argument('--build', metavar='LIB', help='compile the C files into this shared library')
    ap.add_argument('-j', '--jobs', type=int, default=os.cpu_count() or 2)
    ap.add_argument('--code-vaddr', type=lambda x: int(x, 0), default=None,
                    help='where the code segment loads (default: from the build table)')
    ap.add_argument('--code-file', type=int, default=None,
                    help="the code segment's index in the file table (default: from the build table)")
    ap.add_argument('--no-boot', action='store_true', help='leave out the boot segment')
    ap.add_argument('--per-file', type=int, default=300, help='blocks per C file')
    ap.add_argument('--cc', default='gcc')
    ap.add_argument('--opt', default='-O2')
    ap.add_argument('--ovl-opt', default='-O1', help='optimization for the overlay files (there are many)')
    ap.add_argument('--no-overlays', action='store_true', help='translate the code segment only')
    ap.add_argument('-q', '--quiet', action='store_true')
    a = ap.parse_args(argv)

    def log(s):
        if not a.quiet:
            print('n64rec: ' + s, file=sys.stderr)

    rom = load_rom(a.rom)
    crc1, crc2 = struct.unpack('>II', rom[0x10:0x18])
    log('%s rev %d, CRC %08X %08X' % (rom[0x3B:0x3F].decode('ascii', 'replace'), rom[0x3F], crc1, crc2))
    known = build_of(rom)
    if a.code_vaddr is None:
        if known is None:
            raise SystemExit('Unknown build: give --code-vaddr and --code-file.')
        a.code_vaddr = known[1]
    if a.code_file is None and known is not None:
        a.code_file = known[0]
    segs, entry = find_segments(rom, a.code_vaddr, not a.no_boot, a.code_file)
    for s in segs:
        log('%s: 0x%08X-0x%08X, text to 0x%08X' % (s.name, s.vaddr, s.end, s.text_end))
    U = Unit(segs)
    ovs, slots = [], []
    if not a.no_overlays:
        ovs, slots = find_overlays(rom, find_dmadata(rom), [s for s in segs if s.name == 'code'][0].data)
    blocks = discover(U, entry, log, ovs)
    for s in segs:
        if getattr(s, 'stub_end', None):
            blocks = [b for b in blocks if not (s.vaddr <= b.vaddr < s.stub_end)]
    for b in blocks:
        s = U.seg_of(b.vaddr)
        o = b.vaddr - s.vaddr
        b.hash = fnv(s.data[o:o + b.nbytes])

    # the span of every page that has code in it
    spans = {}
    for b in blocks:
        pg = b.vaddr & ~0xFFF
        lo, hi = b.vaddr - pg, b.vaddr - pg + b.nbytes
        if pg in spans:
            spans[pg] = (min(spans[pg][0], lo), max(spans[pg][1], hi))
        else:
            spans[pg] = (lo, hi)
    pages = []
    for pg in sorted(spans):
        lo, hi = spans[pg]
        s = U.seg_of(pg + lo)
        o = pg + lo - s.vaddr
        pages.append((pg, lo, hi, fnv(s.data[o:o + hi - lo])))

    nins = sum(b.ninsn for b in blocks)
    log('%d blocks, %d instructions, %d pages' % (len(blocks), nins, len(pages)))

    os.makedirs(a.out, exist_ok=True)
    chunks = [blocks[i:i + a.per_file] for i in range(0, len(blocks), a.per_file)]
    files = []
    for i, ch in enumerate(chunks):
        p = os.path.join(a.out, 'rec_%03d.c' % i)
        write_chunk(p, i, ch, None)
        files.append(p)

    # the overlays
    items, first, counts = [], {}, {}
    if not a.no_overlays:
        for ov in ovs:
            bl = discover_overlay(ov)
            first[ov.index], counts[ov.index] = len(items), len(bl)
            items += [(ov.index, b) for b in bl]
        log('%d overlays, %d slots, %d blocks, %d instructions' % (len(ovs), len(slots), len(items), sum(b.ninsn for _, b in items)))
    ochunks = [items[i:i + a.per_file] for i in range(0, len(items), a.per_file)]
    for i, ch in enumerate(ochunks):
        p = os.path.join(a.out, 'orec_%03d.c' % i)
        write_ochunk(p, i, ch)
        files.append(p)
    if ovs:
        p = os.path.join(a.out, 'orec_data.c')
        write_odata(p, ovs, slots, first, counts, a.code_vaddr)
        files.append(p)
    mp = os.path.join(a.out, 'rec_main.c')
    write_main(mp, len(chunks), [len(c) for c in chunks], pages, crc1, crc2, len(blocks),
               len(ochunks), [len(c) for c in ochunks], len(items), len(ovs), len(slots),
               max(s.end for s in segs))
    files.append(mp)
    log('wrote %d files to %s' % (len(files), a.out))
    if a.build:
        here = os.path.dirname(os.path.abspath(__file__))
        inc = os.path.join(here, '..', '..', 'core')
        compile_all(files, a.build, a.cc, a.opt, a.jobs, inc, a.ovl_opt)
        log('built %s' % a.build)


if __name__ == '__main__':
    main()
