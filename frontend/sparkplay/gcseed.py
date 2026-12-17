"""Twilight Princess seeds: the .patch files tprandomizer.com makes.

A .patch is a small zip: a list of code changes for the game's program, and files to add to the
disc. Nothing is written to the player's disc image, and no second image is made: the changes are
worked out as pieces of disc (offset, bytes) and the core reads those instead of the image's own
(coregc.CoreGC's changes)."""

import os
import re
import struct
import zipfile
from typing import Dict, List, Optional, Tuple

from . import coregc, paths

EXT = ".patch"
DISCS = {"us": "GZ2E01", "eu": "GZ2P01", "jp": "GZ2J01"}
FOLDER = "mod"                                   # on the disc, where the game's new code looks
FILES = ("mod.rel", "boot.rel", "seed.bin")
MAX_FILE = 16 << 20                              # no file in a seed is near this
NO_DISC = "This seed needs your own copy of Twilight Princess ({}), in one of your game folders."
REGION_NAMES = {"us": "USA", "eu": "Europe", "jp": "Japan"}

Changes = List[Tuple[int, bytes]]


def is_seed_path(path: str) -> bool:
    return path.lower().endswith(EXT)


def _region(path: str) -> Optional[str]:
    """"us", "eu" or "jp" from the randomizer's own file name ("Tpr-us-Name-Id.patch")."""
    m = re.match(r"tpr-(us|eu|jp|w\w+)-", os.path.basename(path), re.I)
    return m.group(1).lower() if m else "us"


def sniff(path: str) -> Optional[dict]:
    """{"id", "title", "region", "seed", "where"} of a seed, or None if it isn't one that runs here
    (the randomizer makes Wii ones too). "where" is the region as the seed's file name has it."""
    where = _region(path)
    if where not in DISCS:
        return None
    try:
        with zipfile.ZipFile(path) as z:
            names = z.namelist()
            if "patch.asm" not in names or any(f not in names for f in FILES):
                return None
            with z.open("seed.bin") as f:
                head = f.read(36)
    except (OSError, zipfile.BadZipFile, RuntimeError, NotImplementedError):
        return None
    if head[:3] != b"TPR":
        return None
    gid = DISCS[where]
    return {"id": gid, "title": "Twilight Princess Randomizer", "region": coregc.region(gid),
            "seed": head[3:].split(b"\0")[0].decode("latin-1"), "where": where}


def read(path: str) -> Tuple[Dict[int, bytes], Dict[str, bytes]]:
    """({address: code}, {file name: its bytes}) of a seed. ValueError if it can't be one."""
    try:
        with zipfile.ZipFile(path) as z:
            for n in FILES + ("patch.asm",):
                if z.getinfo(n).file_size > MAX_FILE:
                    raise ValueError("a file in this seed is too big")
            return _code(z.read("patch.asm").decode("ascii", "replace")), \
                {n: z.read(n) for n in FILES}
    except (OSError, KeyError, zipfile.BadZipFile, RuntimeError, NotImplementedError) as e:
        raise ValueError(f"this seed can't be read ({e})") from e


def _code(text: str) -> Dict[int, bytes]:
    out: Dict[int, bytearray] = {}
    at = None
    for line in text.split("\n"):
        line = line.strip()
        if not line:
            continue
        m = re.fullmatch(r"0x([0-9a-fA-F]{8}):", line)
        if m:
            at = out.setdefault(int(m.group(1), 16), bytearray())
            continue
        m = re.fullmatch(r"u32 0x([0-9a-fA-F]{1,8})", line)
        if not m or at is None:
            raise ValueError(f"this seed's code has a line that means nothing here: {line[:40]}")
        at += int(m.group(1), 16).to_bytes(4, "big")
    return {a: bytes(b) for a, b in out.items()}


def _add_files(fst: bytes, files: Dict[str, bytes], at: int) -> Tuple[bytes, Changes, int]:
    """The disc's file list with FOLDER and files added, the files laid out from disc offset at,
    and where they end. The new entries come last, so every file keeps the number it had."""
    if len(fst) < 12:
        raise ValueError("the disc's file list can't be read")
    n = struct.unpack(">I", fst[8:12])[0]
    if n * 12 > len(fst):
        raise ValueError("the disc's file list can't be read")
    entries, names = bytearray(fst[:n * 12]), bytearray(fst[n * 12:])
    changes: Changes = []

    def add(name: str, isdir: int, a: int, b: int) -> None:
        entries.extend(struct.pack(">III", isdir << 24 | len(names), a, b))
        names.extend(name.encode("ascii") + b"\0")

    add(FOLDER, 1, 0, n + 1 + len(files))        # a folder's entry: its parent, the entry after it
    for name, data in files.items():
        add(name, 0, at, len(data))
        changes.append((at, data))
        at = (at + len(data) + 0x7FFF) & ~0x7FFF
    entries[8:12] = struct.pack(">I", len(entries) // 12)
    return bytes(entries + names), changes, at


def changes_for(seed: str, disc: str) -> Changes:
    """What differs between the player's disc and this seed's game, for coregc.CoreGC."""
    code, files = read(seed)
    head, size = coregc.disc_read(disc, 0, 0x440)
    dol, fst_at, fst_len, _ = struct.unpack(">4I", head[0x420:0x430])
    table = coregc.disc_read(disc, dol, 0xD8)[0]
    off, addr, lens = (struct.unpack(">18I", table[i:i + 0x48]) for i in (0, 0x48, 0x90))
    changes: Changes = []
    for a, data in code.items():
        for o, start, n in zip(off, addr, lens):
            if n and start <= a and a + len(data) <= start + n:
                changes.append((dol + o + a - start, data))
                break
        else:
            raise ValueError("this seed isn't for this disc")
    at = (size + 0x7FFF) & ~0x7FFF               # everything new goes past the disc's end
    fst, added, at = _add_files(coregc.disc_read(disc, fst_at, fst_len)[0], files, at)
    changes += added
    changes.append((at, fst + bytes(0x8000)))    # the console reads a little past it
    changes.append((0x424, struct.pack(">3I", at, len(fst), len(fst))))
    return changes


def find_disc(seed: str, dirs: Optional[List[str]] = None) -> str:
    """The player's disc this seed changes: beside the seed, or anywhere in the game folders."""
    where = _region(seed)
    gid = DISCS.get(where)
    if not gid:
        raise ValueError("this is a seed for the Wii version, which Spark Play doesn't run")
    if dirs is None:
        dirs = list(paths.load_settings()["rom_dirs"])
    for d in [os.path.dirname(os.path.abspath(seed))] + [os.path.expanduser(d) for d in dirs]:
        for root, _sub, names in os.walk(d):
            for f in sorted(names):
                if f.lower().endswith(coregc.DISC_EXTS):
                    got = coregc.disc_info(os.path.join(root, f))
                    if got and got[0] == gid:
                        return os.path.join(root, f)
    raise ValueError(NO_DISC.format(REGION_NAMES[where]))
