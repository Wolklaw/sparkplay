"""3DS games, run as a New Nintendo 3DS XL inside Spark Play's own window: by Spark Play's own
3DS core (core/n3ds, player3ds_spark.py), or by Azahar's libretro build (player3ds.py) when the
settings ask for it or our core can't open the file.

Each save slot is its own console: a folder with its own system memory, SD card, console ID and
MAC address. Play Together still uses Azahar's own app, because that is where its local
multiplayer rooms live: two windows on two consoles meet in a room, which is how 3DS local
wireless (trades, battles) is emulated."""

import glob
import os
import shutil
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
CRASH_SIGNALS = {getattr(signal, n) for n in ("SIGSEGV", "SIGABRT", "SIGBUS", "SIGILL", "SIGFPE")
                 if hasattr(signal, n)}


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
    """Azahar's own app (for Play Together): installed copy, then the build in third_party."""
    here = os.path.dirname(os.path.abspath(__file__))
    exe = "azahar.exe" if paths.WINDOWS else "azahar"
    for cand in (os.environ.get("SPARK_PLAY_AZAHAR", ""),
                 os.path.join(here, "azahar", exe),
                 os.path.join(here, "..", "..", "third_party", "azahar-dist", exe),
                 os.path.join(here, "..", "..", "third_party", "azahar-build", "bin", "Release",
                              exe)):
        if cand and os.path.isfile(cand) and os.access(cand, os.X_OK):
            return os.path.abspath(cand)
    return None


def windows_app(slot: int, exe: str) -> str:
    """On Windows, Azahar's app only takes its system memory from a user folder next to its
    .exe (it never looks in the folder it runs in). So each console gets its own copy of the
    app, made of hard links (no extra disk space), with user pointing at the console's
    Azahar folder through a junction. Returns the copy's azahar.exe."""
    src = os.path.dirname(exe)
    dst = os.path.join(console_dir(slot), "app")
    for root, dirs, files in os.walk(src):
        rel = os.path.relpath(root, src)
        dirs[:] = [d for d in dirs if not (rel == "." and d.lower() == "user")]
        os.makedirs(os.path.join(dst, rel), exist_ok=True)
        for name in files:
            a, b = os.path.join(root, name), os.path.join(dst, rel, name)
            try:
                if os.path.exists(b):
                    if os.path.samefile(a, b):
                        continue
                    os.unlink(b)
                os.link(a, b)
            except OSError:
                shutil.copy2(a, b)   # another drive: hard links can't cross drives
    user = os.path.join(dst, "user")
    if not os.path.exists(user):
        target = os.path.join(console_dir(slot), "Azahar")
        # A junction needs no admin rights or developer mode, unlike a symbolic link.
        subprocess.run(["cmd", "/c", "mklink", "/J", user, target], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return os.path.join(dst, os.path.basename(exe))


def console_dir(slot: int) -> str:
    """The folder for this slot's console."""
    return os.path.join(CONSOLES, f"console{slot}")


def user_dir(slot: int) -> str:
    """The console's system memory and SD card. Spark Play's window keeps them in Azahar/;
    consoles from before that kept them in user/ until they are next played."""
    new = os.path.join(console_dir(slot), "Azahar")
    old = os.path.join(console_dir(slot), "user")
    return old if not os.path.exists(new) and os.path.isdir(old) else new


def adopt_console(slot: int) -> None:
    """Move an older console's user/ to Azahar/, where the engine looks when it runs inside
    Spark Play's window. user/ stays as a link to it, because Azahar's own app (Play Together)
    runs in the console folder and uses ./user."""
    base = console_dir(slot)
    new, old = os.path.join(base, "Azahar"), os.path.join(base, "user")
    os.makedirs(base, exist_ok=True)
    if os.path.isdir(old) and not os.path.islink(old) and not os.path.exists(new):
        os.rename(old, new)
    os.makedirs(new, exist_ok=True)
    if not os.path.lexists(old) and sys.platform != "win32":
        os.symlink("Azahar", old)


def lock_console(slot: int):
    """Hold the console for this process (two windows on one console would write the same
    system memory and SD card). Returns the open lock file, or None if it's in use."""
    os.makedirs(console_dir(slot), exist_ok=True)
    fh = open(os.path.join(console_dir(slot), ".in-use"), "a+")
    try:
        if sys.platform == "win32":
            import msvcrt
            fh.seek(0)
            msvcrt.locking(fh.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(fh, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        fh.close()
        return None
    return fh


# Spark Play's own core keeps each game's saves (save data and extra data) as one file per
# console, and reads system data titles the user dumped from their own console.
SYSTEM_DATA = os.path.join(CONSOLES, "system")


def spark_save_path(title_id: int, slot: int) -> str:
    return os.path.join(console_dir(slot), "Spark", "saves", f"{title_id:016x}.sav")


def own_core(settings) -> bool:
    """Whether single-player games run on Spark Play's own core."""
    if settings.get("3ds_engine", "spark") != "spark":
        return False
    from . import core3ds
    return core3ds.available()


def play_engine(path: str, settings) -> Optional[str]:
    """Which engine a game runs on alone: "spark", "azahar", or None if neither can."""
    from . import retro
    azahar = bool(retro.engine_library() and retro.host_library())
    if own_core(settings) and not path.lower().endswith(".3dsx"):
        return "spark"
    return "azahar" if azahar else None


def extdata_id(path: str) -> int:
    """The game's own extra data id, from its extended header (0 if it has none)."""
    low = path.lower()
    try:
        ncch = 0
        if low.endswith((".3ds", ".cci")):
            ncch = struct.unpack("<I", _read(path, 0x120, 4))[0] * 0x200
        raw = _read(path, ncch + 0x200 + 0x230, 8)
        return struct.unpack("<Q", raw)[0] if len(raw) == 8 else 0
    except (OSError, struct.error):
        return 0


def game_save(title_id: Optional[int], slot: int, settings) -> Optional[str]:
    """The game's newest save on this console, from either engine (each takes the other's
    newer save when the game starts), if it has one."""
    if not title_id:
        return None
    found = [p for p in (spark_save_path(title_id, slot), save_dir(title_id, slot))
             if p and os.path.exists(p)]
    return max(found, key=os.path.getmtime) if found else None


def save_to_azahar(rom: str, slot: int) -> None:
    """Before Azahar runs a game: hand it our core's save if that one is newer."""
    tid = sniff(rom).get("title_id")
    if not tid:
        return
    from . import save3ds
    try:
        msg = save3ds.into_azahar(slot, tid, spark_save_path(tid, slot))
    except OSError as e:
        msg = f"couldn't copy the save to Azahar ({e.strerror})"
    if msg:
        print(f"spark-play: {msg}", file=sys.stderr)


def console_started(slot: int) -> bool:
    """Whether either engine has run a game on this console yet."""
    return (os.path.isdir(user_dir(slot))
            or os.path.isdir(os.path.join(console_dir(slot), "Spark")))


def save_dir(title_id: Optional[int], slot: int) -> Optional[str]:
    """Where Azahar keeps a game's save on this console's SD card, if it has one yet."""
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


def ini_read(path: str, section: str) -> dict:
    """The keys of one section, values as written (quotes kept)."""
    out, inside = {}, False
    try:
        with open(path, encoding="utf-8") as fh:
            for line in fh.read().splitlines():
                if line.startswith("["):
                    inside = line.strip() == f"[{section}]"
                elif inside and "=" in line:
                    key, val = line.split("=", 1)
                    out[key] = val
    except FileNotFoundError:
        pass
    return out


# ── Spark Play's defaults for a console ──
# Applied once per console (the marker file records it), so whatever is changed in Azahar's own
# settings afterwards stays.
DEFAULTS_VERSION = 1
DEFAULTS_MARK = "spark-play-defaults"
RENDERER_DEFAULTS = {
    "graphics_api": "2",                   # Vulkan
    "async_shader_compilation": "true",    # no pause the first time an effect is drawn
    "resolution_factor": "3",              # 1200x720 top screen instead of 400x240
}
PAD_PROFILE = "Controller"
# SDL2 game controller numbering (Azahar uses SDL2).
_SDL_NAMES = {0: "A", 1: "B", 2: "X", 3: "Y", 4: "Back", 5: "Guide", 6: "Start", 9: "LB",
              10: "RB", 11: "D-Pad Up", 12: "D-Pad Down", 13: "D-Pad Left", 14: "D-Pad Right"}


def _pad_param(**kv) -> str:
    # maptype all: whichever controller is plugged in, no need to bind a particular one
    kv.update(engine="sdl", api="controller", guid="0", port="0", maptype="all")
    return '"' + ",".join(f"{k}:{v}" for k, v in sorted(kv.items())) + '"'


def _params(val: str) -> dict:
    val = val.strip()
    if len(val) >= 2 and val[0] == val[-1] == '"':
        val = val[1:-1]
    return dict(p.split(":", 1) for p in val.split(",") if ":" in p)


def pad_profile(nintendo: bool) -> dict:
    """Azahar's bindings for a controller, laid out like Spark Play's GB/GBA pad: with nintendo,
    buttons go by position (right = A, bottom = B, top = X, left = Y); without, by the label
    printed on an Xbox-style pad."""
    face = {"a": 1, "b": 0, "x": 3, "y": 2} if nintendo else {"a": 0, "b": 1, "x": 2, "y": 3}
    buttons = dict(face, up=11, down=12, left=13, right=14, l=9, r=10, start=6, select=4,
                   home=5)
    out = {f"button_{k}": _pad_param(button=v, name=_SDL_NAMES[v]) for k, v in buttons.items()}
    out["button_zl"] = _pad_param(axis=4, direction="+", threshold="0.500000", name="LT")
    out["button_zr"] = _pad_param(axis=5, direction="+", threshold="0.500000", name="RT")
    out["circle_pad"] = _pad_param(axis_x=0, axis_y=1, deadzone="0.100000")
    out["c_stick"] = _pad_param(axis_x=2, axis_y=3, deadzone="0.100000")
    return out


def gamepad_connected() -> bool:
    try:
        from . import sdl
        S = sdl.lib()
        if not S.SDL_Init(sdl.INIT_GAMEPAD):
            return False
        try:
            return bool(S.SDL_HasGamepad())
        finally:
            S.SDL_Quit()
    except (OSError, AttributeError):
        return False


def apply_defaults(cfg_dir: str) -> bool:
    """First run of a console under Spark Play: Vulkan, async shaders, 3x resolution (each
    only if still at Azahar's default), and a second input profile for a controller next to
    the keyboard one."""
    mark = os.path.join(cfg_dir, DEFAULTS_MARK)
    try:
        with open(mark, encoding="utf-8") as fh:
            if int(fh.read().strip() or 0) >= DEFAULTS_VERSION:
                return False
    except (OSError, ValueError):
        pass
    ini = os.path.join(cfg_dir, "qt-config.ini")
    current = ini_read(ini, "Renderer")
    vals = {}
    for key, val in RENDERER_DEFAULTS.items():
        if current.get(key + "\\default", "true") == "true":
            vals[key + "\\default"] = "false"
            vals[key] = val
    if vals:
        ini_set(ini, "Renderer", vals)
    controls = ini_read(ini, "Controls")
    if controls.get("profiles\\size", "1") == "1":
        new = {"profiles\\size": "2", "profiles\\2\\name": PAD_PROFILE,
               "profiles\\2\\input_maptype": "0"}
        if controls.get("profiles\\1\\name", "Default") == "Default":
            new.update({"profiles\\1\\name\\default": "false", "profiles\\1\\name": "Keyboard"})
        new.update({f"profiles\\2\\{k}": v for k, v in pad_profile(True).items()})
        ini_set(ini, "Controls", new)
    paths.write_atomic(mark, f"{DEFAULTS_VERSION}\n".encode())
    return True


def pick_profile(cfg_dir: str, pad: bool, nintendo: bool) -> None:
    """Use the controller profile when a controller is plugged in, the keyboard one otherwise,
    and keep the controller profile's layout in step with the Nintendo-layout setting. Hands
    off once the profiles have been changed in Azahar (added, renamed, or rebound)."""
    ini = os.path.join(cfg_dir, "qt-config.ini")
    controls = ini_read(ini, "Controls")
    if controls.get("profiles\\size") != "2" or \
            controls.get("profiles\\2\\name") != PAD_PROFILE:
        return
    have = {k: _params(controls.get(f"profiles\\2\\{k}", "")) for k in pad_profile(True)}
    vals = {"profile\\default": "false", "profile": "1" if pad else "0"}
    want = pad_profile(nintendo)
    if have != {k: _params(v) for k, v in want.items()} and \
            have == {k: _params(v) for k, v in pad_profile(not nintendo).items()}:
        vals.update({f"profiles\\2\\{k}": v for k, v in want.items()})
    ini_set(ini, "Controls", vals)


def prepare_console(slot: int, room: bool = False, pad: Optional[bool] = None,
                    nintendo: bool = True) -> str:
    """For Azahar's own app: make sure the console folder exists, runs as a New 3DS, has Spark
    Play's defaults, uses the controller when one is plugged in, and (for a room) points its
    Direct Connect at the local room and has a name nobody else in the room has."""
    adopt_console(slot)
    user = user_dir(slot)
    cfg_dir = os.path.join(user, "config")
    os.makedirs(cfg_dir, exist_ok=True)
    ini = os.path.join(cfg_dir, "qt-config.ini")
    ini_set(ini, "System", {"is_new_3ds\\default": "false", "is_new_3ds": "true"})
    apply_defaults(cfg_dir)
    pick_profile(cfg_dir, gamepad_connected() if pad is None else pad, nintendo)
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
    """Open each game in its own window, on its own console. Alone, games run in Spark Play's
    window; together, in Azahar's own app, after starting a local room the windows can meet in
    (Multiplayer > Direct Connect > Connect)."""
    for rom in roms:
        info = sniff(rom)
        if not info:
            print(f"spark-play: {os.path.basename(rom)} isn't a 3DS game file", file=sys.stderr)
            return 2
        if info["encrypted"]:
            print(f"spark-play: {os.path.basename(rom)} is encrypted; Spark Play needs a "
                  "decrypted dump", file=sys.stderr)
            return 2
    while len(slots) < len(roms):
        slots.append(next(i for i in range(1, 9) if i not in slots))
    if len(set(slots[:len(roms)])) != len(roms):
        print("spark-play: each window needs its own console", file=sys.stderr)
        return 2
    if not together:
        return play_alone(roms, slots[:len(roms)])
    exe = engine()
    if not exe:
        print("spark-play: Play Together needs Azahar's app, which isn't built yet "
              "(see README, 3DS)", file=sys.stderr)
        return 1

    locks = []
    for slot in slots[:len(roms)]:
        fh = lock_console(slot)
        if fh is None:
            print(f"spark-play: console {slot} is already running; pick another console",
                  file=sys.stderr)
            return 2
        locks.append(fh)
    for rom, slot in zip(roms, slots):
        save_to_azahar(rom, slot)

    procs: List[subprocess.Popen] = []
    room = None
    env = dict(os.environ)
    if not paths.WINDOWS:
        env.setdefault("QT_QPA_PLATFORM", "wayland;xcb")
    if together:
        if _port_free(ROOM_PORT):
            first = sniff(roms[0])
            os.makedirs(CONSOLES, exist_ok=True)
            # The room reads commands from stdin and spins on a closed one, so it gets a pipe
            # that stays open; "q" closes it.
            # Windows: azahar.exe is a windowed program, the room needs the console one next
            # to it
            room_exe = os.path.join(os.path.dirname(exe), "azahar-room.exe")
            room_cmd = [room_exe] if paths.WINDOWS and os.path.isfile(room_exe) else \
                [exe, "--room"]
            room = subprocess.Popen(
                room_cmd + ["--room-name", "Spark Play", "--port", str(ROOM_PORT),
                            "--max_members", "4", "--preferred-app", paths.stem(roms[0]),
                            "--preferred-app-id", f"{first.get('title_id') or 1:016x}",
                            "--log-file", os.path.join(CONSOLES, "room.log"),
                            "--ban-list-file", os.path.join(CONSOLES, "room-bans.xml")],
                cwd=CONSOLES, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL, start_new_session=True)
            time.sleep(0.5)
            if room.poll() is not None:
                print("spark-play: the local room didn't start", file=sys.stderr)
                return 1
        # else: a room from another Spark Play launch is already open; join that one.

    def stop(_sig=None, _frame=None):
        for p in procs + ([room] if room else []):
            if p.poll() is None:
                p.terminate()

    for sig in paths.stop_signals():
        signal.signal(sig, stop)
    pad = gamepad_connected()
    nintendo = bool(paths.load_settings().get("nintendo_buttons", True))
    for rom, slot in zip(roms, slots):
        cwd = prepare_console(slot, room=together, pad=pad, nintendo=nintendo)
        app = windows_app(slot, exe) if paths.WINDOWS else exe
        procs.append(subprocess.Popen([app, os.path.abspath(rom)], cwd=cwd, env=env,
                                      stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                      stderr=subprocess.DEVNULL))
    code = 0
    crashed = False
    for p, slot in zip(procs, slots):
        rc = p.wait()
        if rc < 0 and -rc in CRASH_SIGNALS:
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



def play_one(rom: str, slot: int) -> int:
    settings = paths.load_settings()
    which = play_engine(rom, settings)
    if which == "spark":
        from . import player3ds_spark
        code = player3ds_spark.main(rom, slot, settings)
        if code != player3ds_spark.CANT_OPEN:
            return code
        which = play_engine(rom, dict(settings, **{"3ds_engine": "azahar"}))
        if not which:
            return 1
        print("spark-play: trying Azahar's engine instead", file=sys.stderr)
    if which is None:
        print("spark-play: no 3DS engine is installed (run the installer again)", file=sys.stderr)
        return 1
    from . import player3ds
    return player3ds.main(rom, slot)


def play_alone(roms: List[str], slots: List[int]) -> int:
    """Each game in Spark Play's own window. The engine runs once per process, so every game
    after the first gets a process of its own."""
    children = []
    for rom, slot in list(zip(roms, slots))[1:]:
        children.append(subprocess.Popen(paths.self_command() + ["play", rom, "--slots",
                                                                 str(slot)],
                                         env=paths.self_env(), stdin=subprocess.DEVNULL))
    code = play_one(roms[0], slots[0])
    for p in children:
        code = code or p.wait()
    return code
