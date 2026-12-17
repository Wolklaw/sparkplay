"""N64 games: which files are N64 games, what they are, and opening them (player64.py)."""

import os
import subprocess
import sys
from typing import List, Optional

from . import core64, paths

N64 = 5
EXTS = (".z64", ".n64", ".v64")

# Games the randomizer knows, by game code and revision (header bytes 0x3B-0x3F)
OOT_10_US = ("CZLE", 0)     # OoT carts say C (64DD-ready), not N
MM_US = ("NZSE", 0)
# and the checksum in the header (0x10) of the unchanged game: a seed or a hack has its own
CRCS = {OOT_10_US: "ec7011b77616d72b", MM_US: "5354631c03a2def0"}


def is_n64_path(path: str) -> bool:
    return path.lower().endswith(EXTS)


def sniff(path: str) -> Optional[dict]:
    """{"name", "code", "rev", "crc"} from the cartridge header, or None if it isn't an N64 game."""
    head = core64.header(path)
    if not head:
        return None
    name, code, rev, crc = head
    return {"name": name, "code": code, "rev": rev, "crc": crc}


def play_one(rom: str, slot: int) -> int:
    from . import player64
    code = player64.main(rom, slot, paths.load_settings())
    if code == player64.CANT_OPEN:
        return 1
    return code


def main(roms: List[str], slots: List[int], link: bool) -> int:
    """Each game in a window of its own, the first in this process and the rest in new ones."""
    for rom in roms:
        if not sniff(rom):
            print(f"spark-play: {os.path.basename(rom)} isn't an N64 game file", file=sys.stderr)
            return 2
    if link:
        print("spark-play: N64 games don't link; each opens in its own window", file=sys.stderr)
    while len(slots) < len(roms):
        slots.append(next(i for i in range(1, 9) if i not in slots))
    children = []
    for rom, slot in list(zip(roms, slots))[1:]:
        children.append(subprocess.Popen(paths.self_command() + ["play", rom, "--slots",
                                                                 str(slot)],
                                         env=paths.self_env(), stdin=subprocess.DEVNULL))
    code = play_one(roms[0], slots[0])
    for p in children:
        code = code or p.wait()
    return code
