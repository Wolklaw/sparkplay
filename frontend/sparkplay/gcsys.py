"""GameCube games: which files are discs or Twilight Princess seeds (gcseed.py), what they are, and
opening them (playergc.py)."""

import os
import subprocess
import sys
from typing import List, Optional

from . import coregc, gcseed, paths

GC = 6
EXTS = coregc.DISC_EXTS + (gcseed.EXT,)
EARLY = "EARLY"


def is_gc_path(path: str) -> bool:
    return path.lower().endswith(EXTS)


def sniff(path: str) -> Optional[dict]:
    """{"id", "title", "region"} from the disc header, or None if it isn't a GameCube disc. A seed
    also has "seed" and "where" (gcseed.sniff)."""
    if gcseed.is_seed_path(path):
        return gcseed.sniff(path)
    got = coregc.disc_info(path)
    if not got:
        return None
    gid, title, _ = got
    return {"id": gid, "title": title, "region": coregc.region(gid)}


def play_one(disc: str, slot: int) -> int:
    from . import playergc
    code = playergc.main(disc, slot, paths.load_settings())
    return 1 if code == playergc.CANT_OPEN else code


def main(discs: List[str], slots: List[int], link: bool) -> int:
    """Each disc in a window of its own, the first in this process and the rest in new ones."""
    for d in discs:
        if not sniff(d):
            print(f"spark-play: {os.path.basename(d)} isn't a GameCube disc or seed this core can read",
                  file=sys.stderr)
            return 2
    if link:
        print("spark-play: GameCube games don't link; each opens in its own window",
              file=sys.stderr)
    while len(slots) < len(discs):
        slots.append(next(i for i in range(1, 9) if i not in slots))
    children = []
    for d, slot in list(zip(discs, slots))[1:]:
        children.append(subprocess.Popen(paths.self_command() + ["play", d, "--slots", str(slot)],
                                         env=paths.self_env(), stdin=subprocess.DEVNULL))
    code = play_one(discs[0], slots[0])
    for p in children:
        code = code or p.wait()
    return code
