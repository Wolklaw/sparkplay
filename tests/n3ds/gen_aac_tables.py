# Generates core/n3ds/aac_tables.c from the public-domain JAAD decoder tables:
# src/main/java/net/sourceforge/jaad/aac/huffman/Codebooks.java and
# src/main/java/net/sourceforge/jaad/aac/syntax/ScaleFactorBands.java
# (github.com/DV8FromTheWorld/JAADec). Checks every book is complete, prefix-free and
# covers each symbol once.
# Usage: gen_aac_tables.py Codebooks.java ScaleFactorBands.java out.c
import re, sys
cb_src = open(sys.argv[1]).read()
sfb_src = open(sys.argv[2]).read()

def block(src, name):
    m = re.search(r'\b' + name + r'\s*=\s*\{(.*?)\};', src, re.S)
    return m.group(1)

def rows(name):
    return [[int(x) for x in r.split(',')] for r in re.findall(r'\{([-\d,\s]+)\}', block(cb_src, name))]

# symbol index from values, per ISO 14496-3 codebook layout
PARAM = {1:(4,1,1),2:(4,1,1),3:(4,0,2),4:(4,0,2),5:(2,1,4),6:(2,1,4),
         7:(2,0,7),8:(2,0,7),9:(2,0,12),10:(2,0,12),11:(2,0,16)}
out = ['/* AAC Huffman codebooks and scalefactor band tables (ISO/IEC 14496-3).',
       ' * Generated from the public-domain JAAD decoder tables by',
       ' * gen_aac_tables.py; see THIRD-PARTY.md.  Do not edit by hand. */',
       '#include "aac_tables.h"', '']
for b in range(1, 12):
    dim, signed, lav = PARAM[b]
    mod = 2*lav+1 if signed else lav+1
    ents = []
    for r in rows('HCB%d' % b):
        ln, code, vals = r[0], r[1], r[2:]
        assert len(vals) == dim, (b, r)
        idx = 0
        for v in vals:
            idx = idx*mod + (v + lav if signed else v)
        ents.append((ln, code, idx))
    assert len(ents) == mod**dim, (b, len(ents))
    assert sorted(e[2] for e in ents) == list(range(mod**dim))
    kraft = sum(2.0**-e[0] for e in ents)
    assert abs(kraft - 1) < 1e-12, (b, kraft)
    out.append('static const aac_hcode hcb%d[%d] = {' % (b, len(ents)))
    for i in range(0, len(ents), 4):
        out.append('    ' + ' '.join('{0x%05x, %2d, %3d},' % (c, l, s) for l, c, s in ents[i:i+4]))
    out.append('};')
ents = [(r[0], r[1], r[2]) for r in rows('HCB_SF')]
assert sorted(e[2] for e in ents) == list(range(121))
assert abs(sum(2.0**-e[0] for e in ents) - 1) < 1e-12
out.append('static const aac_hcode hcb_sf[121] = {')
for i in range(0, len(ents), 4):
    out.append('    ' + ' '.join('{0x%05x, %2d, %3d},' % (c, l, s) for l, c, s in ents[i:i+4]))
out.append('};')
out.append('')
out.append('const aac_hbook aac_books[12] = {')
out.append('    {hcb_sf, 121},')
for b in range(1, 12):
    out.append('    {hcb%d, %d},' % (b, len(rows('HCB%d' % b))))
out.append('};')
out.append('')
# prefix-free check
for name in ['HCB%d' % b for b in range(1, 12)] + ['HCB_SF']:
    codes = sorted((format(r[1], '0%db' % r[0])) for r in rows(name))
    for a, c in zip(codes, codes[1:]):
        assert not c.startswith(a), (name, a, c)

def ints(name):
    return [int(x) for x in re.findall(r'-?\d+', block(sfb_src, name))]
longs = {}
for n in ['96', '64', '48', '32', '24', '16', '8']:
    longs[n] = [v for v in ints('SWB_OFFSET_1024_' + n) if v >= 0]
shorts = {}
for n in ['96', '64', '48', '24', '16', '8']:
    shorts[n] = [v for v in ints('SWB_OFFSET_128_' + n) if v >= 0]
LMAP = ['96','96','64','48','48','32','24','24','16','16','16','8']
SMAP = ['96','96','64','48','48','48','24','24','16','16','16','8']
lc = ints('SWB_LONG_WINDOW_COUNT'); sc = ints('SWB_SHORT_WINDOW_COUNT')
for i in range(12):
    assert len(longs[LMAP[i]]) == lc[i] + 1 and longs[LMAP[i]][-1] == 1024, i
    assert len(shorts[SMAP[i]]) == sc[i] + 1 and shorts[SMAP[i]][-1] == 128, i
for n, v in longs.items():
    out.append('static const u16 swb_long_%s[%d] = {%s};' % (n, len(v), ', '.join(map(str, v))))
for n, v in shorts.items():
    out.append('static const u16 swb_short_%s[%d] = {%s};' % (n, len(v), ', '.join(map(str, v))))
out.append('')
out.append('const aac_swb aac_swb_long[12] = {')
for i in range(12):
    out.append('    {swb_long_%s, %d},' % (LMAP[i], lc[i]))
out.append('};')
out.append('const aac_swb aac_swb_short[12] = {')
for i in range(12):
    out.append('    {swb_short_%s, %d},' % (SMAP[i], sc[i]))
out.append('};')
open(sys.argv[3], 'w').write('\n'.join(out) + '\n')
print('ok')
