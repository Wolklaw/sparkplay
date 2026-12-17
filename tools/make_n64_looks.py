"""Writes frontend/sparkplay/rando/n64_looks.py: what Ocarina of Time (US 1.0) and Majora's Mask (US)
need to draw each other's items, read out of the two ROMs.

    python3 tools/make_n64_looks.py OOT.z64 MM.z64

Each game draws an item it hands over with one of its draw functions and that item's display lists,
out of a table in its code. Most of those functions do the same thing in both games, so the other
game's item can be drawn with this game's twin of its function and its own display lists. The rest
are drawn as plain opaque and see-through parts (PARTS)."""

import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "frontend"))
from sparkplay.rando.n64_run import unpacked  # noqa: E402

GAMES = {
    # code, revision; dmadata; the code file's vrom and vram; the draw table and its entries; the object
    # table and its entries; the file with the item table, where its first row is and how many there are;
    # a draw function that does opaque display list 0 and see-through display list 1; an entry no row uses
    "oot": dict(version=("CZLE", 0), files=0x7430, code=(0xA87000, 0x800110A0), draws=(0x800EFE30, 0x75),
                objects=(0x800F8FF8, 0x192), rows=(0xBCDB70, 0x21324, 0x7D), both=0x800582C0, spare=0x68),
    "mm": dict(version=("NZSE", 0), files=0x1A500, code=(0xB3C000, 0x800A5AC0), draws=(0x801BB170, 0x76),
               objects=(0x801C2740, 0x283), rows=(0xCA7F00, 0x2E964, 0xB9), both=0x800EF0F0, spare=0x4C),
}
# draw functions that are the same in both games (Majora's Mask's, Ocarina of Time's); each pair was read
# side by side
SAME = (
    (0x800EF054, 0x80058228), (0x800EF0F0, 0x800582C0), (0x800EF2AC, 0x800583BC), (0x800EEE34, 0x80058008),
    (0x800EE940, 0x80057B34), (0x800EED20, 0x80057EF4), (0x800EF89C, 0x800587E8), (0x800EFBFC, 0x80058DD8),
    (0x800EE364, 0x80057104), (0x800EEA48, 0x80057C2C), (0x800EEF4C, 0x80058120), (0x800EEC18, 0x80057DEC),
    (0x800EF780, 0x80058584), (0x800EE7D8, 0x80057918), (0x800EE400, 0x800573DC), (0x800EE5FC, 0x800575D0),
    (0x800EFAB8, 0x800589F8), (0x800EF984, 0x800588CC), (0x800EF1F4, 0x80057A80),
)
# those that aren't: which display lists are opaque and which see-through. What scrolls is drawn still.
# Majora's Mask's animated ones (0x800EF4D4, 0x800EF65C) and the remains (0x800EFD44) aren't drawn
PARTS = {
    "oot": {0x80058B34: ((), (3, 2, 1, 0)), 0x800577A8: ((0,), (1,)), 0x80058470: ((1, 0), (2,)),
            0x8005719C: ((), (0,)), 0x80058698: ((), (0, 1, 2)), 0x80057238: ((0,), (1,)),
            0x80058C94: ((1, 0), (2, 3, 4))},
    "mm": {0x800EF364: ((0,), (1, 2))},
}


def to_z64(data: bytes) -> bytes:
    if data[:4] == b"\x37\x80\x40\x12":
        return b"".join(data[i + 1:i + 2] + data[i:i + 1] for i in range(0, len(data), 2))
    if data[:4] == b"\x40\x12\x37\x80":
        return b"".join(data[i:i + 4][::-1] for i in range(0, len(data), 4))
    return data


def read(rom: bytes, g: dict):
    if (rom[0x3B:0x3F].decode("ascii", "replace"), rom[0x3F]) != g["version"]:
        raise SystemExit(f"not {g['version']}")
    files, at = {}, g["files"]
    while True:
        vs, ve, ps, pe = struct.unpack(">4I", rom[at:at + 16])
        at += 16
        if not ve:
            break
        files[vs] = (ve, ps, pe)

    def file(vs: int) -> bytes:
        ve, ps, pe = files[vs]
        return unpacked(rom[ps:pe]) if pe else rom[ps:ps + ve - vs]

    vrom, vram = g["code"]
    code = file(vrom)
    table, n = g["draws"]
    draws = [struct.unpack(">9I", code[table - vram + i * 0x24:][:0x24]) for i in range(n)]
    table, n = g["objects"]
    objects = [struct.unpack(">2I", code[table - vram + i * 8:][:8]) for i in range(n)]
    where, first, n = g["rows"]
    data = file(where)
    rows = {}
    for i in range(1, n + 1):
        item, _, draw, _, obj = struct.unpack(">BBbBH", data[first + (i - 1) * 6:][:6])
        if draw and obj:
            rows[i] = (abs(draw) - 1, obj)
    return draws, objects, rows


def main(oot: str, mm: str) -> None:
    out = ['"""What Ocarina of Time and Majora\'s Mask need to draw each other\'s items (n64_run.Look).',
           "", "Made by tools/make_n64_looks.py from the two ROMs: don't change it by hand.", '"""', "",
           "# code and revision; where the files are listed; the draw table; a function that draws opaque display",
           "# list 0 and see-through display list 1; an entry of the table that no row uses",
           "GAMES = {"]
    data = {}
    for game, path in (("oot", oot), ("mm", mm)):
        g = GAMES[game]
        with open(path, "rb") as fh:
            data[game] = read(to_z64(fh.read()), g)
        draws, objects, rows = data[game]
        assert all(gid != g["spare"] for gid, _ in rows.values()), game
        assert draws[g["spare"]][0] == g["both"], game
        out.append(f"    {game!r}: dict(version={g['version']!r}, files=0x{g['files']:X}, draws=0x{g['draws'][0]:X}, "
                   f"both=0x{g['both']:X}, spare=0x{g['spare']:X}),")
    out += ["}", "", "# by game: by row of the item table, its draw entry and object", "ROWS = {"]
    for game in GAMES:
        rows = data[game][2]
        out.append(f"    {game!r}: {{")
        items = [f"0x{r:X}: (0x{gid:X}, 0x{obj:X})" for r, (gid, obj) in rows.items()]
        for i in range(0, len(items), 6):
            out.append("        " + ", ".join(items[i:i + 6]) + ",")
        out.append("    },")
    out += ["}", "", "# by game: the draw table, as (function, display lists)", "DRAWS = {"]
    for game in GAMES:
        out.append(f"    {game!r}: (")
        for func, *dls in data[game][0]:
            while dls and not dls[-1]:
                dls.pop()
            out.append(f"        (0x{func:08X}, ({''.join(f'0x{d:08X}, ' for d in dls).rstrip(' ')})),")
        out.append("    ),")
    out += ["}", "", "# by game: where the objects the rows use are (vrom start, end)", "OBJECTS = {"]
    for game in GAMES:
        draws, objects, rows = data[game]
        used = sorted({obj for _, obj in rows.values()})
        items = [f"0x{o:X}: (0x{objects[o][0]:X}, 0x{objects[o][1]:X})" for o in used]
        out.append(f"    {game!r}: {{")
        for i in range(0, len(items), 4):
            out.append("        " + ", ".join(items[i:i + 4]) + ",")
        out.append("    },")
    out += ["}", "", "# by game and function: the other game's function that does the same", "SAME = {"]
    for mm_f, oot_f in SAME:
        out.append(f"    ('mm', 0x{mm_f:08X}): 0x{oot_f:08X}, ('oot', 0x{oot_f:08X}): 0x{mm_f:08X},")
    out += ["}", "", "# by game: functions with no twin, and which display lists are opaque and which see-through",
            "PARTS = {"]
    for game, parts in PARTS.items():
        out.append(f"    {game!r}: {{")
        for f, (opa, xlu) in parts.items():
            out.append(f"        0x{f:08X}: ({opa!r}, {xlu!r}),")
        out.append("    },")
    out.append("}")
    for game in GAMES:
        known = {a if game == "mm" else b for a, b in SAME} | set(PARTS[game])
        left = sorted({f for f, *_ in data[game][0]} - known)
        print(game, "not drawn:", " ".join(f"{f:08X}" for f in left), file=sys.stderr)
    target = os.path.join(HERE, "..", "frontend", "sparkplay", "rando", "n64_looks.py")
    with open(target, "w") as fh:
        fh.write("\n".join(out) + "\n")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
