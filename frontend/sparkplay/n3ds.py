"""3DS games, run by Azahar (built from source, see README) as a New Nintendo 3DS XL.

Each save slot is its own console: a folder with its own system memory, SD card, console ID,
MAC address and Azahar settings. Two windows on two consoles can meet in a local multiplayer
room, which is how 3DS local wireless (trades, battles) is emulated."""

import fcntl
import glob
import os
import signal
import socket
import struct
import subprocess
import sys
import time
from typing import List, Optional

from . import paths

N3DS = 4
EXTS = (".3ds", ".cci", ".cxi", ".3dsx")
CONSOLES = os.path.join(paths.DATA, "3ds")
ROOM_PORT = 24872
DEFAULT_USERNAME = "AZAHAR"
# The console's settings save, inside its system memory.
CFG_GLOB = os.path.join("nand", "data", "*", "sysdata", "00010017", "00000000", "config")
USERNAME_BLOCK = 0x000A0000
# Signals that mean Azahar crashed rather than being closed.
CRASH_SIGNALS = {signal.SIGSEGV, signal.SIGABRT, signal.SIGBUS, signal.SIGILL, signal.SIGFPE}


def is_3ds_path(path: str) -> bool:
    return path.lower().endswith(EXTS)


def _read(path: str, off: int, n: int) -> bytes:
    with open(path, "rb") as fh:
        fh.seek(off)
        return fh.read(n)


def sniff(path: str) -> dict:
    """{'ok': bool, 'encrypted': bool, 'title_id': int or None} from the file's headers, or {}
    if it isn't a 3DS game."""
    low = path.lower()
    try:
        if low.endswith(".3dsx"):
            return {"ok": True, "encrypted": False, "title_id": None} \
                if _read(path, 0, 4) == b"3DSX" else {}
        ncch = 0
        if low.endswith((".3ds", ".cci")):
            if _read(path, 0x100, 4) != b"NCSD":
                return {}
            ncch = struct.unpack("<I", _read(path, 0x120, 4))[0] * 0x200
        head = _read(path, ncch, 0x200)
        if len(head) < 0x200 or head[0x100:0x104] != b"NCCH":
            return {}
        flags7 = head[0x18F]
        program_id = struct.unpack("<Q", head[0x118:0x120])[0]
        return {"ok": True, "encrypted": not (flags7 & 0x04), "title_id": program_id}
    except (OSError, struct.error):
        return {}


def engine() -> Optional[str]:
    """The Azahar binary: installed copy, then the build in third_party."""
    here = os.path.dirname(os.path.abspath(__file__))
    for cand in (os.environ.get("SPARK_PLAY_AZAHAR", ""),
                 os.path.join(here, "azahar", "azahar"),
                 os.path.join(here, "..", "..", "third_party", "azahar-dist", "azahar"),
                 os.path.join(here, "..", "..", "third_party", "azahar-build", "bin", "Release",
                              "azahar")):
        if cand and os.access(cand, os.X_OK):
            return os.path.abspath(cand)
    return None


def console_dir(slot: int) -> str:
    """The folder Azahar runs in for this slot. Azahar uses ./user when it exists."""
    return os.path.join(CONSOLES, f"console{slot}")


def user_dir(slot: int) -> str:
    return os.path.join(console_dir(slot), "user")


def save_dir(title_id: Optional[int], slot: int) -> Optional[str]:
    """Where a game keeps its save on this console's SD card, if it has one yet."""
    if not title_id:
        return None
    high, low = title_id >> 32, title_id & 0xFFFFFFFF
    pat = os.path.join(user_dir(slot), "sdmc", "Nintendo 3DS", "*", "*", "title",
                       f"{high:08x}", f"{low:08x}", "data")
    hits = glob.glob(pat)
    return hits[0] if hits else None


# ── Qt ini (Azahar's qt-config.ini): set a few keys, leave everything else alone ──
def ini_set(path: str, section: str, values: dict) -> None:
    try:
        with open(path, encoding="utf-8") as fh:
            lines = fh.read().splitlines()
    except FileNotFoundError:
        lines = []
    start = next((i for i, l in enumerate(lines) if l.strip() == f"[{section}]"), None)
    if start is None:
        if lines and lines[-1].strip():
            lines.append("")
        lines.append(f"[{section}]")
        start = len(lines) - 1
    end = next((i for i in range(start + 1, len(lines)) if lines[i].startswith("[")),
               len(lines))
    while end > start + 1 and not lines[end - 1].strip():
        end -= 1
    for key, val in values.items():
        for i in range(start + 1, end):
            if lines[i].split("=", 1)[0] == key:
                lines[i] = f"{key}={val}"
                break
        else:
            lines.insert(end, f"{key}={val}")
            end += 1
    paths.write_atomic(path, ("\n".join(lines) + "\n").encode("utf-8"))


def prepare_console(slot: int, room: bool = False) -> str:
    """Make sure the console folder exists, runs as a New 3DS, and (for a room) points its
    Direct Connect at the local room and has a name nobody else in the room has."""
    user = user_dir(slot)
    cfg_dir = os.path.join(user, "config")
    os.makedirs(cfg_dir, exist_ok=True)
    ini = os.path.join(cfg_dir, "qt-config.ini")
    ini_set(ini, "System", {"is_new_3ds\\default": "false", "is_new_3ds": "true"})
    if room:
        ini_set(ini, "UI", {"Multiplayer\\ip\\default": "false", "Multiplayer\\ip": "127.0.0.1",
                            "Multiplayer\\port\\default": "false",
                            "Multiplayer\\port": str(ROOM_PORT)})
        name_console(slot)
    return console_dir(slot)


def name_console(slot: int) -> bool:
    """A room refuses two members with the same name, and every new console is called AZAHAR.
    Rename a console that still has the default name to CONSOLE N. The console's settings save
    only exists after it has started once, so a brand-new console is renamed next time."""
    hits = glob.glob(os.path.join(user_dir(slot), CFG_GLOB))
    if not hits:
        return False
    path = hits[0]
    with open(path, "rb") as fh:
        data = bytearray(fh.read())
    if len(data) < 4:
        return False
    count = struct.unpack_from("<H", data, 0)[0]
    for i in range(min(count, 1479)):
        off = 4 + i * 12
        block_id, where, size, _flags = struct.unpack_from("<IIHH", data, off)
        if block_id != USERNAME_BLOCK:
            continue
        if size < 20 or where + 20 > len(data):
            return False
        current = data[where:where + 20].decode("utf-16-le", "replace").split("\0")[0]
        if current != DEFAULT_USERNAME:
            return False
        name = f"CONSOLE {slot}"
        data[where:where + 20] = name.encode("utf-16-le").ljust(20, b"\0")
        paths.write_atomic(path, bytes(data))
        return True
    return False


def console_name(slot: int) -> Optional[str]:
    hits = glob.glob(os.path.join(user_dir(slot), CFG_GLOB))
    if not hits:
        return None
    try:
        with open(hits[0], "rb") as fh:
            data = fh.read()
        count = struct.unpack_from("<H", data, 0)[0]
        for i in range(min(count, 1479)):
            block_id, where, size, _ = struct.unpack_from("<IIHH", data, 4 + i * 12)
            if block_id == USERNAME_BLOCK and where + 20 <= len(data):
                return data[where:where + 20].decode("utf-16-le", "replace").split("\0")[0]
    except (OSError, struct.error):
        pass
    return None


def _port_free(port: int) -> bool:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.bind(("127.0.0.1", port))
            return True
        except OSError:
            return False


def main(roms: List[str], slots: List[int], together: bool) -> int:
    """Open each game in its own Azahar window, on its own console. With together, start a
    local room first so the windows can meet (Multiplayer > Direct Connect > Connect)."""
    exe = engine()
    if not exe:
        print("spark-play: Azahar isn't built yet (see README, 3DS)", file=sys.stderr)
        return 1
    for rom in roms:
        info = sniff(rom)
        if not info:
            print(f"spark-play: {os.path.basename(rom)} isn't a 3DS game file", file=sys.stderr)
            return 2
        if info["encrypted"]:
            print(f"spark-play: {os.path.basename(rom)} is encrypted; Azahar needs a "
                  "decrypted dump", file=sys.stderr)
            return 2
    while len(slots) < len(roms):
        slots.append(next(i for i in range(1, 9) if i not in slots))
    if len(set(slots[:len(roms)])) != len(roms):
        print("spark-play: each window needs its own console", file=sys.stderr)
        return 2

    # Two Azahar windows on one console would write the same system memory and SD card.
    locks = []
    for slot in slots[:len(roms)]:
        os.makedirs(console_dir(slot), exist_ok=True)
        fh = open(os.path.join(console_dir(slot), ".in-use"), "w")
        try:
            fcntl.flock(fh, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            print(f"spark-play: console {slot} is already running; pick another console",
                  file=sys.stderr)
            return 2
        locks.append(fh)

    procs: List[subprocess.Popen] = []
    room = None
    env = dict(os.environ)
    env.setdefault("QT_QPA_PLATFORM", "wayland;xcb")
    if together:
        if _port_free(ROOM_PORT):
            first = sniff(roms[0])
            os.makedirs(CONSOLES, exist_ok=True)
            # The room reads commands from stdin and spins on a closed one, so it gets a pipe
            # that stays open; "q" closes it.
            room = subprocess.Popen([exe, "--room", "--room-name", "Spark Play",
                                     "--port", str(ROOM_PORT), "--max_members", "4",
                                     "--preferred-app", paths.stem(roms[0]),
                                     "--preferred-app-id", f"{first.get('title_id') or 1:016x}",
                                     "--log-file", os.path.join(CONSOLES, "room.log"),
                                     "--ban-list-file", os.path.join(CONSOLES, "room-bans.xml")],
                                    cwd=CONSOLES, stdin=subprocess.PIPE,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                    start_new_session=True)
            time.sleep(0.5)
            if room.poll() is not None:
                print("spark-play: the local room didn't start", file=sys.stderr)
                return 1
        # else: a room from another Spark Play launch is already open; join that one.

    def stop(_sig=None, _frame=None):
        for p in procs + ([room] if room else []):
            if p.poll() is None:
                p.terminate()

    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, stop)
    for rom, slot in zip(roms, slots):
        cwd = prepare_console(slot, room=together)
        procs.append(subprocess.Popen([exe, os.path.abspath(rom)], cwd=cwd, env=env,
                                      stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                      stderr=subprocess.DEVNULL))
    code = 0
    crashed = False
    for p, slot in zip(procs, slots):
        rc = p.wait()
        if -rc in CRASH_SIGNALS:
            # Killed by a crash, not closed: say so, or the library reports nothing at all.
            print(f"spark-play: Azahar crashed ({signal.Signals(-rc).name}); its log is in "
                  f"{os.path.join(user_dir(slot), 'log')}", file=sys.stderr)
            code, crashed = code or 3, True
        code = code or (rc if rc > 0 else 0)
    if room and room.poll() is None:
        try:
            room.stdin.write(b"q\n")
            room.stdin.flush()
        except OSError:
            room.terminate()
        try:
            room.wait(3)
        except subprocess.TimeoutExpired:
            room.kill()
    if code and not crashed:
        print(f"spark-play: Azahar exited with code {code}", file=sys.stderr)
    return code

