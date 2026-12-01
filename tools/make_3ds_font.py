#!/usr/bin/env python3
"""Builds Spark Play's 3DS system font (a CFNT file) from open fonts.

3DS games ask the system for a shared font and draw their menus and dialogs with it.
Nintendo's can't ship, so this draws our own from Noto Sans (Latin, Greek, Cyrillic)
and Noto Sans CJK (kana, CJK punctuation, full-width forms), both under the SIL Open
Font License 1.1, plus our own button symbols.

    python3 tools/make_3ds_font.py NotoSans-Medium.ttf NotoSansCJK-VF.ttc core/n3ds/font/sparkfont.bcfnt

Run it again only when the font should change; the output is checked in, so building
Spark Play doesn't need Pillow or the fonts.

The file layout (all little-endian; every offset is from the start of the file and
points just past the 8-byte header of the section it names):
    CFNT header (0x14): magic, 0xFEFF, header size, version, file size, section count
    FINF (0x20): font type, line feed, replacement glyph, default widths, encoding,
                 TGLP/CWDH/CMAP offsets, height, width, ascent
    TGLP: cell size, baseline, sheet size and count, format (11 = A4), glyphs per
          row and rows per sheet, sheet size in pixels, sheet data offset; then the
          sheets, each tiled like any GPU texture (8x8 tiles, Z order inside one)
    CWDH: per glyph left offset, ink width and advance
    CMAP: code point to glyph, as direct runs and one sorted list for the rest
Each glyph cell sits at (col * (cell width + 1) + 1, row * (cell height + 1) + 1) on
its sheet, top row first.
"""
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

CELL_W, CELL_H = 26, 30          # glyph cell, in pixels
BASELINE = 23                    # baseline, from the top of a cell
SIZE = 22                        # pixel size the glyphs are drawn at
SHEET_W, SHEET_H = 256, 512
FMT_A4 = 11

LATIN = [(0x20, 0x7E), (0xA0, 0x24F), (0x370, 0x3FF), (0x400, 0x4FF), (0x1E00, 0x1EFF),
         (0x2010, 0x2027), (0x2030, 0x203A), (0x20AC, 0x20AC), (0x2116, 0x2116), (0x2122, 0x2122),
         (0x2190, 0x2199), (0x2200, 0x221E), (0x2260, 0x2265)]
CJK = [(0x2460, 0x2473), (0x25A0, 0x25CF), (0x2605, 0x2606), (0x2640, 0x2642), (0x2660, 0x266F),
       (0x3000, 0x303F), (0x3041, 0x309F), (0x30A0, 0x30FF), (0xFF01, 0xFF5E), (0xFF61, 0xFF9F)]

# Button symbols in the private use area, as games write them in their text
BUTTONS = {0xE000: "A", 0xE001: "B", 0xE002: "X", 0xE003: "Y", 0xE004: "L", 0xE005: "R", 0xE006: "+"}


def tile_index(x, y):
    """Pixel (x, y) of a sheet to its place in the tiled pixel stream."""
    m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3
    return ((y >> 3) * (SHEET_W >> 3) + (x >> 3)) * 64 + m


def ink(font, ch):
    """The character drawn on its own, to compare with the font's missing-glyph box."""
    img = Image.new("L", (64, 64), 0)
    ImageDraw.Draw(img).text((8, 48), ch, font=font, fill=255, anchor="ls")
    return img.tobytes()


def has_glyph(font, ch, notdef):
    if ch.isspace():
        return True
    return ink(font, ch) != notdef


def draw_char(font, ch):
    """The glyph as a cell-sized L image with its ink starting at x 0, and its widths."""
    advance = round(font.getlength(ch))
    img = Image.new("L", (CELL_W, CELL_H), 0)
    if ch.isspace():
        return img, (0, 0, advance)
    left, _, right, _ = font.getbbox(ch, anchor="ls")
    ImageDraw.Draw(img).text((-left, BASELINE), ch, font=font, fill=255, anchor="ls")
    return img, (left, max(1, min(CELL_W, right - left)), advance)


def draw_button(label, small):
    """A filled circle (or a rounded box for L and R) with the label cut out of it."""
    img = Image.new("L", (CELL_W, CELL_H), 0)
    d = ImageDraw.Draw(img)
    top = BASELINE - 19
    if label == "+":   # the +Control Pad: a cross
        d.rectangle((7, top, 13, top + 20), fill=255)
        d.rectangle((0, top + 7, 20, top + 13), fill=255)
        return img, (1, 21, 23)
    if label in "LR":
        d.rounded_rectangle((0, top + 2, 24, top + 18), radius=6, fill=255)
        d.text((12, top + 10), label, font=small, fill=0, anchor="mm")
        return img, (1, 25, 27)
    d.ellipse((0, top, 20, top + 20), fill=255)
    d.text((10, top + 10), label, font=small, fill=0, anchor="mm")
    return img, (1, 21, 23)


def build(latin_path, cjk_path, out_path):
    latin = ImageFont.truetype(latin_path, SIZE)
    cjk = ImageFont.truetype(cjk_path, SIZE)
    try:
        cjk.set_variation_by_name("Medium")
    except (OSError, ValueError):
        pass
    small = ImageFont.truetype(latin_path, 15)
    notdef = {id(f): ink(f, "\uFFFF") for f in (latin, cjk)}

    glyphs = []   # (code point, image, (left, glyph width, advance))
    seen = set()
    for ranges, font in ((LATIN, latin), (CJK, cjk), (LATIN, cjk)):
        for lo, hi in ranges:
            for cp in range(lo, hi + 1):
                ch = chr(cp)
                if cp in seen or not has_glyph(font, ch, notdef[id(font)]):
                    continue
                img, w = draw_char(font, ch)
                glyphs.append((cp, img, w))
                seen.add(cp)
    for cp, label in BUTTONS.items():
        img, w = draw_button(label, small)
        glyphs.append((cp, img, w))
        seen.add(cp)

    per_row = (SHEET_W - 1) // (CELL_W + 1)
    rows = (SHEET_H - 1) // (CELL_H + 1)
    per_sheet = per_row * rows
    sheet_count = (len(glyphs) + per_sheet - 1) // per_sheet
    sheet_size = SHEET_W * SHEET_H // 2
    sheets = bytearray(sheet_size * sheet_count)
    for i, (_, img, _) in enumerate(glyphs):
        sheet, at = divmod(i, per_sheet)
        x0 = (at % per_row) * (CELL_W + 1) + 1
        y0 = (at // per_row) * (CELL_H + 1) + 1
        px = img.load()
        base = sheet * sheet_size
        for y in range(CELL_H):
            for x in range(CELL_W):
                a = (px[x, y] * 15 + 127) // 255
                t = tile_index(x0 + x, y0 + y)
                sheets[base + t // 2] |= a << (4 if t & 1 else 0)

    index = {cp: i for i, (cp, _, _) in enumerate(glyphs)}
    replacement = index[ord("?")]

    # Character maps: runs of consecutive code points with consecutive glyphs go in
    # direct maps, everything else in one sorted list.
    codes = sorted(index)
    direct, rest = [], []
    i = 0
    while i < len(codes):
        j = i
        while j + 1 < len(codes) and codes[j + 1] == codes[j] + 1 and index[codes[j + 1]] == index[codes[j]] + 1:
            j += 1
        if j - i + 1 >= 8:
            direct.append((codes[i], codes[j], index[codes[i]]))
        else:
            rest.extend(codes[i:j + 1])
        i = j + 1

    def align(b, n):
        b.extend(b"\0" * (-len(b) % n))

    out = bytearray(0x14)
    finf_at = len(out)
    out.extend(b"\0" * 0x20)
    align(out, 4)
    tglp_at = len(out)
    out.extend(b"\0" * 0x20)
    align(out, 0x80)
    sheets_at = len(out)
    out.extend(sheets)
    struct.pack_into("<4sI4BI6HI", out, tglp_at, b"TGLP", len(out) - tglp_at, CELL_W, CELL_H, BASELINE,
                     max(w[2] for _, _, w in glyphs), sheet_size, sheet_count, FMT_A4, per_row, rows,
                     SHEET_W, SHEET_H, sheets_at)

    align(out, 4)
    cwdh_at = len(out)
    cwdh = bytearray(struct.pack("<4sI2HI", b"CWDH", 0, 0, len(glyphs) - 1, 0))
    for _, _, (left, gw, adv) in glyphs:
        cwdh += struct.pack("<bBB", max(-128, min(127, left)), gw, min(255, adv))
    align(cwdh, 4)
    struct.pack_into("<I", cwdh, 4, len(cwdh))
    out += cwdh

    cmaps = []
    for lo, hi, first in direct:
        cmaps.append(struct.pack("<2H2HI H2x", lo, hi, 0, 0, 0, first))
    if rest:
        body = struct.pack("<2H2HI H", 0, 0xFFFF, 2, 0, 0, len(rest))
        body += b"".join(struct.pack("<2H", cp, index[cp]) for cp in rest)
        cmaps.append(body)
    cmap_offsets = []
    for body in cmaps:
        align(out, 4)
        cmap_offsets.append(len(out))
        out += struct.pack("<4sI", b"CMAP", 0) + body
        align(out, 4)
        struct.pack_into("<I", out, cmap_offsets[-1] + 4, len(out) - cmap_offsets[-1])
    for k, at in enumerate(cmap_offsets[:-1]):   # chain them
        struct.pack_into("<I", out, at + 8 + 8, cmap_offsets[k + 1] + 8)

    _, _, (r_left, r_width, r_adv) = glyphs[replacement]
    struct.pack_into("<4sI BBH bBB B III BBBx", out, finf_at, b"FINF", 0x20, 1, CELL_H, replacement,
                     r_left, r_width, r_adv, 1, tglp_at + 8, cwdh_at + 8, cmap_offsets[0] + 8,
                     CELL_H, CELL_W, BASELINE)
    struct.pack_into("<4sHHIII", out, 0, b"CFNT", 0xFEFF, 0x14, 0x03000000, len(out), 3 + len(cmap_offsets))

    with open(out_path, "wb") as f:
        f.write(out)
    print(f"{out_path}: {len(glyphs)} glyphs on {sheet_count} sheets, {len(direct)} direct maps, "
          f"{len(rest)} listed, {len(out)} bytes")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    build(*sys.argv[1:])
