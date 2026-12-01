"""
Moving 3DS saves between Spark Play's own core and Azahar, so a game keeps its progress when
it changes engine (the Settings toggle, or our core falling back to Azahar).

Our core keeps a game's saves as one file per console (consoleN/Spark/saves/<title>.sav, the
"S3SV" blob of core/n3ds/fs.c). Azahar keeps them as folders on the console's SD card and
system memory:
    sdmc/Nintendo 3DS/<id0>/<id1>/title/<high>/<low>/data/00000001/...   save data
    sdmc/Nintendo 3DS/<id0>/<id1>/title/<high>/<low>/data/00000001.metadata
    sdmc/Nintendo 3DS/<id0>/<id1>/extdata/00000000/<id>/user/...          extra data
    nand/data/<id0>/extdata/00048000/<id>/user/...                       shared extra data
Each "metadata" file starts with the format the game asked for: total size, directories,
files (u32 each) and the duplicate-data flag (one byte).

Whichever side was written last wins. After a copy, the copy gets the source's time, so the
next launch sees both sides as the same age and copies nothing.
"""
import os
import shutil
import struct
import time
from typing import Dict, List, Optional, Tuple

from . import n3ds, paths

MAGIC = b"S3SV"
SAVEDATA, EXTDATA, SHAREDEXT = 4, 6, 7
MAX_STORES, MAX_NODES, MAX_PATH = 8, 4096, 255
ZERO_ID = "0" * 32


class Store:
    """One archive: kind (4, 6 or 7), key (the extdata id, 0 for save data), its format and
    nodes as {path: bytes, or None for a directory}."""

    def __init__(self, kind: int, key: int, fmt: Tuple[int, int, int, int]):
        self.kind, self.key, self.fmt = kind, key, fmt
        self.nodes: Dict[str, Optional[bytes]] = {}


# ── the core's blob ──
def pack(stores: List[Store]) -> bytes:
    out = [MAGIC, struct.pack("<II", 1, len(stores))]
    for st in stores:
        out.append(struct.pack("<7I", st.kind, st.key, *st.fmt, len(st.nodes)))
        for path in sorted(st.nodes):   # parents sort before their children
            data = st.nodes[path]
            raw = path.encode("utf-8")
            out.append(struct.pack("<HB", len(raw), data is None) + raw)
            out.append(struct.pack("<I", len(data or b"")) + (data or b""))
    return b"".join(out)


def unpack(blob: bytes) -> List[Store]:
    """The blob's stores; ValueError if it isn't one."""
    try:
        magic, ver, nst = struct.unpack_from("<4sII", blob, 0)
        if magic != MAGIC or ver != 1 or nst > MAX_STORES:
            raise ValueError("not a 3DS save from Spark Play")
        at, stores = 12, []
        for _ in range(nst):
            kind, key, a, b, c, d, nn = struct.unpack_from("<7I", blob, at)
            at += 28
            st = Store(kind, key, (a, b, c, d))
            for _ in range(nn):
                ln, is_dir = struct.unpack_from("<HB", blob, at)
                at += 3
                path = blob[at:at + ln].decode("utf-8")
                at += ln
                (size,) = struct.unpack_from("<I", blob, at)
                at += 4
                if at + size > len(blob):
                    raise ValueError("the save is cut short")
                st.nodes[path] = None if is_dir else blob[at:at + size]
                at += size
            stores.append(st)
    except (struct.error, UnicodeDecodeError) as e:
        raise ValueError(f"the save is damaged ({e})")
    return stores


# ── Azahar's folders ──
def _sd_ids(slot: int) -> str:
    """The console's SD card folder for its id0/id1 (an existing one, or zeros)."""
    base = os.path.join(n3ds.user_dir(slot), "sdmc", "Nintendo 3DS")
    try:
        for id0 in sorted(os.listdir(base)):
            for id1 in sorted(os.listdir(os.path.join(base, id0))):
                if os.path.isdir(os.path.join(base, id0, id1)):
                    return os.path.join(base, id0, id1)
    except OSError:
        pass
    return os.path.join(base, ZERO_ID, ZERO_ID)


def _nand_id(slot: int) -> str:
    base = os.path.join(n3ds.user_dir(slot), "nand", "data")
    try:
        for id0 in sorted(os.listdir(base)):
            if os.path.isdir(os.path.join(base, id0, "extdata")):
                return os.path.join(base, id0)
    except OSError:
        pass
    return os.path.join(base, ZERO_ID)


def _places(slot: int, title_id: int, extdata_ids: List[int]) -> List[Tuple[int, int, str, str]]:
    """(kind, key, folder with the files, metadata file) for each archive the game may have."""
    sd, nand = _sd_ids(slot), _nand_id(slot)
    data = os.path.join(sd, "title", f"{title_id >> 32:08x}", f"{title_id & 0xFFFFFFFF:08x}",
                        "data")
    out = [(SAVEDATA, 0, os.path.join(data, "00000001"), os.path.join(data, "00000001.metadata"))]
    for x in extdata_ids:
        d = os.path.join(sd, "extdata", "00000000", f"{x & 0xFFFFFFFF:08X}")
        out.append((EXTDATA, x & 0xFFFFFFFF, os.path.join(d, "user"), os.path.join(d, "metadata")))
    shared = os.path.join(nand, "extdata", "00048000")
    try:
        names = sorted(os.listdir(shared))
    except OSError:
        names = []
    for name in names:
        try:
            key = int(name, 16)
        except ValueError:
            continue
        d = os.path.join(shared, name)
        out.append((SHAREDEXT, key, os.path.join(d, "user"), os.path.join(d, "metadata")))
    return out


def _read_meta(path: str) -> Optional[Tuple[int, int, int, int]]:
    try:
        with open(path, "rb") as fh:
            raw = fh.read(16)
    except OSError:
        return None
    if len(raw) < 13:
        return None
    size, dirs, files = struct.unpack_from("<III", raw, 0)
    return size, dirs, files, raw[12]


def _walk(folder: str) -> Dict[str, Optional[bytes]]:
    nodes: Dict[str, Optional[bytes]] = {}
    for root, dirs, files in os.walk(folder):
        rel = os.path.relpath(root, folder).replace(os.sep, "/")
        rel = "" if rel == "." else "/" + rel
        for d in dirs:
            nodes[f"{rel}/{d}"] = None
        for f in files:
            with open(os.path.join(root, f), "rb") as fh:
                nodes[f"{rel}/{f}"] = fh.read()
    return nodes


def _newest(paths_: List[str]) -> int:
    """The newest modification time (ns) of these files and folders and everything in them."""
    best = 0
    for p in paths_:
        if not os.path.exists(p):
            continue
        best = max(best, os.stat(p).st_mtime_ns)
        for root, dirs, files in os.walk(p):
            for n in dirs + files:
                try:
                    best = max(best, os.stat(os.path.join(root, n)).st_mtime_ns)
                except OSError:
                    pass
    return best


def azahar_stores(slot: int, title_id: int, extdata_ids: List[int]) -> List[Store]:
    """The game's archives as Azahar has them. Save data comes only with its metadata (a save
    with the wrong format, the game would treat as damaged); extra data without metadata gets
    an empty format, as created by the game."""
    stores = []
    for kind, key, folder, meta in _places(slot, title_id, extdata_ids):
        if not os.path.isdir(folder):
            continue
        fmt = _read_meta(meta)
        if fmt is None:
            if kind == SAVEDATA:
                continue
            fmt = (0, 0, 0, 0)
        st = Store(kind, key, fmt)
        st.nodes = _walk(folder)
        stores.append(st)
    return stores


def _azahar_stamp(slot: int, title_id: int, extdata_ids: List[int]) -> int:
    """When the game's own save data or extra data last changed in Azahar (0: it has none)."""
    out = []
    for kind, _key, folder, meta in _places(slot, title_id, extdata_ids):
        if kind != SHAREDEXT and os.path.isdir(folder):
            out += [folder, meta]
    return _newest(out)


def _fits(stores: List[Store]) -> bool:
    return len(stores) <= MAX_STORES and all(
        len(st.nodes) <= MAX_NODES and all(len(p.encode("utf-8")) <= MAX_PATH for p in st.nodes)
        for st in stores)


# ── the two directions ──
def into_spark(slot: int, title_id: int, extdata_ids: List[int], sav: str) -> Optional[str]:
    """Before our core runs: take Azahar's save if it's newer than ours. Archives only our
    save has stay. Returns a line for the player, or None if nothing changed."""
    stamp = _azahar_stamp(slot, title_id, extdata_ids)
    if not stamp:
        return None
    have = os.path.exists(sav)
    if have and os.stat(sav).st_mtime_ns >= stamp:
        return None
    try:
        stores = azahar_stores(slot, title_id, extdata_ids)
    except OSError as e:
        return f"Couldn't read the save from Azahar ({e.strerror})"
    if not any(st.kind != SHAREDEXT for st in stores):
        return None
    if have:
        try:
            with open(sav, "rb") as fh:
                old = unpack(fh.read())
        except (OSError, ValueError):
            old = []
        got = {(st.kind, st.key) for st in stores}
        stores += [st for st in old if (st.kind, st.key) not in got]
    if not _fits(stores):
        return "The save from Azahar is too large to bring over"
    from . import player
    player.backup_save(sav)
    os.makedirs(os.path.dirname(sav), exist_ok=True)
    paths.write_atomic(sav, pack(stores))
    os.utime(sav, ns=(stamp, stamp))
    return "Brought the save over from Azahar" if not have else "Took the newer save from Azahar"


def _backup_azahar(slot: int, title_id: int, folders: List[str]) -> None:
    """Keep the last five copies of Azahar's save folders for this game before writing them."""
    base = os.path.join(n3ds.console_dir(slot), "Spark", "azahar-backups")
    stamp = time.strftime("%Y%m%d-%H%M%S")
    dst = os.path.join(base, f"{title_id:016x}.{stamp}")
    for i, f in enumerate(folders):
        if os.path.isdir(f):
            shutil.copytree(f, os.path.join(dst, f"{i}-{os.path.basename(os.path.dirname(f))}"),
                            dirs_exist_ok=True)
    try:
        old = sorted(n for n in os.listdir(base) if n.startswith(f"{title_id:016x}."))
    except OSError:
        return
    for name in old[:-5]:
        shutil.rmtree(os.path.join(base, name), ignore_errors=True)


def _write_meta(path: str, fmt: Tuple[int, int, int, int]) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as fh:
        fh.write(struct.pack("<IIII", fmt[0], fmt[1], fmt[2], fmt[3] & 0xFF))


def into_azahar(slot: int, title_id: int, sav: str) -> Optional[str]:
    """Before Azahar runs: write our core's save into its folders if ours is newer. Save data
    and the game's extra data are replaced whole; shared extra data (play coins, Miis, which
    every game sees) only gets the files our save has."""
    if not os.path.exists(sav):
        return None
    try:
        with open(sav, "rb") as fh:
            stores = unpack(fh.read())
    except (OSError, ValueError) as e:
        return f"Couldn't read {sav}: {e}"
    ext = [st.key for st in stores if st.kind == EXTDATA]
    when = os.stat(sav).st_mtime_ns
    if when <= _azahar_stamp(slot, title_id, ext):
        return None
    places = {(k, key): (folder, meta) for k, key, folder, meta in _places(slot, title_id, ext)}
    nand = _nand_id(slot)
    targets = []
    for st in stores:
        if (st.kind, st.key) not in places and st.kind == SHAREDEXT:
            d = os.path.join(nand, "extdata", "00048000", f"{st.key:08X}")
            places[(st.kind, st.key)] = (os.path.join(d, "user"), os.path.join(d, "metadata"))
        if (st.kind, st.key) in places:
            targets.append((st, *places[(st.kind, st.key)]))
    _backup_azahar(slot, title_id, [f for _st, f, _m in targets])
    written = []
    for st, folder, meta in targets:
        if st.kind != SHAREDEXT and os.path.isdir(folder):
            shutil.rmtree(folder)
        os.makedirs(folder, exist_ok=True)
        for path, data in sorted(st.nodes.items()):
            dst = os.path.join(folder, *path.strip("/").split("/"))
            if data is None:
                os.makedirs(dst, exist_ok=True)
            else:
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                paths.write_atomic(dst, data)
                written.append(dst)
        if st.kind != SHAREDEXT or not os.path.exists(meta):
            _write_meta(meta, st.fmt)
            written.append(meta)
        written.append(folder)
        for root, dirs, _files in os.walk(folder):
            written += [os.path.join(root, d) for d in dirs]
    for p in written:   # the same age as our save, so the next launch copies nothing back
        os.utime(p, ns=(when, when))
    return "Brought the save over from Spark Play's core"
