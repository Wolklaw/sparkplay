"""What changes in The Wind Waker's own code while it runs with a seed: things that wait for a part
of the story don't any more, so that the sea is open from the start, and what's had somewhere is
remembered apart from what it used to be.

Where and what comes from the Wind Waker Randomizer by LagoLunatic (MIT; see THIRD-PARTY.md). All of
it is put in memory while the game runs."""

import struct
from typing import Dict, List, Tuple

# what the game has that the changes call, and a few of ours in memory it doesn't use
NAMES = {
    "event": 0x800F0C8C, "event_of": 0x8005CB34, "boss": 0x800539A8, "switch": 0x8005DE98, "chest": 0x80053918,
    "shards": 0x80002C00, "tower": 0x80002C20, "blade": 0x80002C30,
}

# The main program is "dol"; the others are loaded by the game as they're needed.
TEXT = """
dol
80002C00 lis 3 803C ; lbz 3 4CC6 3 ; addi 3 3 1 ; w 5463C23E ; blr
80002C20 li 3 8 ; li 4 0 ; b chest
80002C30 lis 12 803D ; w A18C9D40 ; w 280C6E4A ; w 41820008 ; b event_of ; li 3 0 ; blr
801A9A6C li 3 0
801A9AA8 li 3 0
800C7E58 li 3 1
800C7E84 li 3 1
80054CC0 blr
80054E9C blr
80055318 blr
80055580 blr
801B14C4 blr
801B1684 blr
80052668 b 80052850
8006D618 nop
8006D674 nop
80158C08 li 4 6901
801A9F8C b 801A9F9C
8004C68C b 8004C69C
80197ADC li 3 2 ; bl boss
80197AFC li 3 2 ; bl boss
8014ECE0 nop
8014EF28 nop
800C36C0 nop ; nop
800C346C nop ; nop
800C375C nop
800C3768 nop
8021BF80 li 3 1

d_a_ship
29EC b 2A50
2A08 b 2A50
2A24 b 2A34
B2D8 b B2F0
7A10 nop
7680 nop

d_a_npc_so
3FD8 b 3FE4

d_a_npc_md
0A24 b 0A60
0D94 nop

d_a_npc_cb1
0640 b 0658
07B4 nop
80B8 li 3 1

d_a_obj_ftree
0A4C nop

d_a_npc_bj1
0784 li 0 1F ; li 31 0
0830 li 0 1F ; li 30 0
0984 li 0 1F ; li 31 0
0A30 li 0 0
2200 nop

d_a_warpdm20
0634 bl shards
0B50 bl shards
068C b 0694

d_a_obj_mknjd
096C b 0994
205C nop
20D4 nop

d_a_tag_ret
022C b 0238

d_a_obj_toripost
187C nop
1B0C li 3 4 ; bl boss

d_a_mo2
AD70 b ADD0
BF2C b BF8C

d_a_obj_akabe
0650 li 3 0

d_a_kb
1460 b 146C
3C1C nop

d_a_obj_ajav
1568 nop

d_a_obj_auzu
0580 b 05B0

d_a_npc_co1
0498 li 31 0 ; b 04E8

d_a_obj_eayogn
040C li 3 0 ; blr

d_a_npc_bms1
1B9C li 3 1
2064 li 3 1
20B4 li 3 1
36A0 li 3 1
36EC li 3 1
3E3C li 3 1

d_a_npc_de1
0DB0 b 0E18

d_a_npc_bm1
1150 b 115C
1020 li 3 6A02 ; bl event
3178 li 3 6A02 ; bl event

d_a_npc_os
12E8 b 1338
1F74 nop

d_a_npc_people
08D4 li 3 6904 ; bl event
14CC li 3 6910 ; bl event
1C34 li 3 6910 ; bl event
6170 li 3 6908 ; bl event
6C50 li 3 6910 ; bl event
6CC4 li 3 6910 ; bl event
88A4 li 3 6910 ; bl event
8A5C li 3 6910 ; bl event
91C0 li 3 6904 ; bl event

d_a_npc_photo
09C4 li 3 6904 ; bl event
09F4 li 3 6904 ; bl event
3BB0 li 3 6920 ; bl event
3C68 li 3 6920 ; bl event
4AF8 li 3 6920 ; bl event

d_a_npc_rsh1
177C li 3 6940 ; nop ; bl event

d_a_npc_sv
02C8 li 3 6980 ; bl event

d_a_npc_kp1
11D8 b 1210
1214 li 3 6A01 ; bl event

d_a_npc_bs1
2DC0 li 3 6902 ; bl event
214C b 21DC

d_a_npc_mk
2C2C b 2C7C
2D0C b 2D48
2F80 b 2FD8

d_a_npc_uk
29B4 b 2A38
2AC8 b 2B04

d_a_npc_ds1
1550 nop

d_a_agbsw0
1CA4 b 1CC0
1CD4 b 1D10

d_a_warpf
0C3C li 3 1 ; blr

d_a_obj_doguu
267C b 26A0

d_a_npc_tt
0C68 li 0 1

d_a_bgn
B1E0 li 6 FFFF

d_a_npc_ho
0DB4 li 4 1F80
15FC li 4 1F80

d_a_npc_hr
1164 b 116C

# the Great Fairy's magic goes nowhere; it's noted in the save that she'd have given it
d_a_bigelf
07C0 li 0 1 ; w B0040760
07D0 nop

d_a_obj_firewall
1240 li 4 5 ; li 5 0 ; bl switch
1250 beq 12C4

d_a_fganon
4D4C bl tower

d_a_boko
2A90 bl blade
"""


def word(what: str, at: int) -> int:
    """An instruction, for somewhere."""
    op, *args = what.split()
    n = [NAMES.get(a) or int(a, 16 if i == len(args) - 1 or op == "lbz" and i == 1 else 10) for i, a in enumerate(args)]
    if op == "nop":
        return 0x60000000
    if op == "blr":
        return 0x4E800020
    if op == "w":
        return n[0]
    if op == "li":
        return 0x38000000 | n[0] << 21 | n[1] & 0xFFFF
    if op == "lis":
        return 0x3C000000 | n[0] << 21 | n[1]
    if op == "addi":
        return 0x38000000 | n[0] << 21 | n[1] << 16 | n[2]
    if op == "lbz":
        return 0x88000000 | n[0] << 21 | n[2] << 16 | n[1]
    if op == "beq":
        return 0x41820000 | n[0] - at & 0xFFFC
    assert op in ("b", "bl"), op
    return 0x48000000 | n[0] - at & 0x3FFFFFC | (op == "bl")


def parse() -> Dict[str, List[Tuple[int, List[str]]]]:
    out: Dict[str, List[Tuple[int, List[str]]]] = {}
    for line in TEXT.splitlines():
        if not line or line.startswith("#"):
            continue
        at, _, what = line.partition(" ")
        if not what:
            now = out.setdefault(line, [])
        else:
            now.append((int(at, 16), [w.strip() for w in what.split(";")]))
    return out


ALL = parse()


def code(name: str, base: int) -> List[Tuple[int, bytes]]:
    """What goes where in a part of the game that's been loaded at base."""
    out = []
    for at, whats in ALL.get(name, ()):
        data = b""
        for what in whats:
            op, *args = what.split()
            here = base + at + len(data)
            if op in ("b", "bl") and args[0] in NAMES:
                data += struct.pack(">I", word(what, here))
            else:
                data += struct.pack(">I", word(what, at + len(data)))
        out.append((base + at, data))
    return out
