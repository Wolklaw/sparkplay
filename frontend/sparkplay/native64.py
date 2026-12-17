"""Native code for N64 games (tools/n64rec): the game's own CPU code turned into C and compiled
on this machine, so the core runs it as native code instead of interpreting it.

Nothing here ships with the app and nothing derived from a game goes in the install: a
translation is built from the player's own ROM, on their machine, into the data folder:

    <data>/native/<rom sha-1>-<tool stamp>.so       the translation, used when it's there
    <data>/native/<rom sha-1>-<tool stamp>.lock     a build is running (pid and start time)
    <data>/native/<rom sha-1>-<tool stamp>.fail     the last build failed: one line why

The stamp is a hash of the converter and the core headers it compiles against, so a new Spark
Play never loads an old translation. A game that isn't one the translation tables match, a
machine with no compiler or a failed build just runs in the interpreter, as before.

Linux uses the gcc that's installed. Windows has none, so the first build there downloads one:
w64devkit, a portable gcc, into <data>/tools. Its files are ".dll" there, not ".so".

A build runs in a process of its own (spark-play native-build ROM KEY), at the lowest priority
and with a few compiler jobs, and carries on if the game is closed."""

import contextlib
import hashlib
import importlib.util
import io
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import time
from typing import Dict, List, Optional, Tuple

from . import core64 as c64, fetch, paths

SETTING = "n64_native"
ENV = "SPARK_PLAY_N64_NATIVE"        # 0 or 1 overrides the setting
# the builds n64rec knows where the code goes for: OoT GameCube US and Master Quest (both CZLE 15),
# OoT N64 1.0 (and randomizer seeds made from it), Majora's Mask N64 US
SUPPORTED = {("CZLE", 15), ("CZLE", 0), ("NZSE", 0)}
RETRY_AFTER = 24 * 3600              # a failed build is tried again after this long
KEEP = 3                             # randomizer seeds' and other ROMs' translations kept (107 MB each);
                                     # the least recently used go
# SHA-1 of the unchanged games: their translations aren't counted in KEEP and stay, so making
# seeds never costs the player the build of the game itself
GAMES = {"ad69c91157f6705e8ab06c79fe08aad47bb57ba7",     # OoT N64 1.0 US
         "b82710ba2bd3b4c6ee8aa1a7e9acf787dfc72e9b",     # OoT GameCube US
         "8b5d13aac69bfbf989861cfdc50b1d840945fc1d",     # OoT Master Quest GameCube US
         "d6133ace5afaa0882cf214cf88daba39e266c078"}     # MM N64 US
HERE = os.path.dirname(os.path.abspath(__file__))
DIR = os.path.join(paths.DATA, "native")
EXT = ".dll" if paths.WINDOWS else ".so"
LOCK_FOR = 3 * 3600                  # a lock older than this is left over (its pid may be another program's by now)

# The compiler for Windows. Later versions only come as a self-extracting .exe.
CC_VERSION = "1.23.0"
CC_URL = f"https://github.com/skeeto/w64devkit/releases/download/v{CC_VERSION}/w64devkit-{CC_VERSION}.zip"
CC_SHA256 = "5c7dce6762be3e0dba648a9317790444c0e2f1ef3e677315c115727d7a549539"
CC_FOLDER = f"w64devkit-{CC_VERSION}"


# ── what this machine and this install can do ──
def rec_tool(root: str) -> Optional[str]:
    """The converter under root: n64rec.py, or in a packaged app its compiled n64rec.pyc."""
    for name in ("n64rec.py", "n64rec.pyc"):
        f = os.path.join(root, "tools", "n64rec", name)
        if os.path.isfile(f):
            return f
    return None


def tool_root() -> Optional[str]:
    """A folder with tools/n64rec/n64rec.py (or .pyc) and core/n64/*.h in it: the repository, or the
    install's native/ folder."""
    for root in (os.environ.get("SPARK_PLAY_N64REC_ROOT", ""), os.path.join(HERE, "..", ".."),
                 os.path.join(HERE, "..", "native")):
        if root and rec_tool(root) and os.path.isdir(os.path.join(root, "core", "n64")):
            return os.path.abspath(root)
    return None


def compiler() -> Optional[str]:
    mine = os.environ.get("SPARK_PLAY_CC")
    if paths.WINDOWS and not mine:       # a gcc that happens to be on the PATH could be any kind
        gcc = os.path.join(paths.TOOLS, CC_FOLDER, "w64devkit", "bin", "gcc.exe")
        return gcc if os.path.isfile(gcc) else None
    return shutil.which(mine or "gcc")


def can_fetch_compiler() -> bool:
    return paths.WINDOWS and platform.machine().lower() in ("x86_64", "amd64")


def _cc_skip(rel: str) -> bool:
    """What of w64devkit isn't needed to compile C: most of it."""
    p = rel.split("/")
    if len(p) < 3:
        return False                     # its README and licence
    top, name = p[1], p[-1]
    if top == "bin":
        return name not in ("gcc.exe", "as.exe", "ld.exe")
    if top == "libexec":
        return name in ("cc1plus.exe", "lto1.exe", "lto-wrapper.exe", "f951.exe", "g++-mapper-server.exe")
    if top == "lib":
        return "c++" in p or "plugin" in p
    if top == "x86_64-w64-mingw32":
        return "c++" in p or name.startswith(("libmsvcp", "libmsvcr1", "libmsvcr9", "libstdc++"))
    return True


def fetch_compiler() -> None:
    """Windows: the compiler into TOOLS. Raises fetch.FetchError."""
    mine = os.path.join(DIR, "compiler.lock")
    while _lock_held(mine):              # two games started together: one of them gets it
        time.sleep(1)
    if compiler():
        return
    os.makedirs(DIR, exist_ok=True)
    _write_lock(mine, os.getpid())
    try:
        fetch.program("the compiler", CC_FOLDER, CC_URL, CC_SHA256, _cc_skip)
    finally:
        _unlink(mine)


def unavailable() -> Optional[str]:
    """Why no translation can be built here, or None."""
    if not tool_root():
        return "the converter isn't installed"
    if not compiler() and not can_fetch_compiler():
        return "needs 64-bit Windows on a PC processor" if paths.WINDOWS else "needs a C compiler (gcc)"
    return None


_stamp = None


def _rec_headers(core: str) -> list:
    """The headers the translated code is compiled against: n64/vr4300_rec.h and what it
    includes, followed through. A change to another header (an enhancement's, say) leaves the
    translations as they are, so it doesn't cost every game a new build."""
    todo, seen = ["n64/vr4300_rec.h"], []
    while todo:
        name = todo.pop(0)
        if name in seen:
            continue
        seen.append(name)
        try:
            with open(os.path.join(core, name), "r", encoding="utf-8", errors="replace") as fh:
                text = fh.read()
        except OSError:
            continue
        for inc in re.findall(r'^\s*#\s*include\s+"([^"]+)"', text, re.M):
            # "n64/x.h" from core/, or "x.h" next to the including file
            near = os.path.join(os.path.dirname(name), inc)
            todo.append(inc if os.path.exists(os.path.join(core, inc)) else near)
    return [os.path.join(core, n) for n in sorted(seen)]


def stamp() -> str:
    """Names the converter and the core's structures: a translation made by another is not used."""
    global _stamp
    if _stamp is None:
        root = tool_root()
        h = hashlib.sha1(b"n64rec-1")
        if root:
            files = [rec_tool(root)] + _rec_headers(os.path.join(root, "core"))
            for f in files:
                try:
                    with open(f, "rb") as fh:
                        h.update(os.path.basename(f).encode() + fh.read())
                except OSError:
                    pass
        _stamp = h.hexdigest()[:8]
    return _stamp


def supported(rom_path: str) -> bool:
    head = c64.header(rom_path)
    return bool(head) and (head[1], head[2]) in SUPPORTED


def rom_sha1(rom_path: str) -> Optional[str]:
    """SHA-1 of the cartridge image in the console's own byte order, so .z64/.v64/.n64 of one
    game share a translation."""
    try:
        with open(rom_path, "rb") as fh:
            return hashlib.sha1(c64.to_z64(fh.read())).hexdigest()
    except OSError:
        return None


def enabled(settings=None) -> bool:
    """On unless SPARK_PLAY_N64_NATIVE=0 or the setting is off."""
    env = os.environ.get(ENV, "").strip().lower()
    if env in ("0", "false", "no", "off"):
        return False
    if env in ("1", "true", "yes", "on"):
        return True
    value = settings.get(SETTING) if settings is not None and hasattr(settings, "get") else None
    if value is None:
        try:
            with open(paths.CONFIG, encoding="utf-8") as fh:
                data = json.load(fh)
            value = data.get(SETTING) if isinstance(data, dict) else None
        except (OSError, ValueError):
            pass
    return value is not False and str(value).strip().lower() not in ("0", "false", "no", "off")


# ── the cache ──
def _base(key: str) -> str:
    return os.path.join(DIR, f"{key}-{stamp()}")


def so_path(key: str) -> str:
    return _base(key) + EXT


def _unlink(path: str) -> None:
    try:
        os.unlink(path)
    except OSError:
        pass


def _alive(pid: int) -> bool:
    if paths.WINDOWS:                    # os.kill(pid, 0) there would be a Ctrl+C
        import ctypes
        k = ctypes.windll.kernel32
        k.OpenProcess.restype = ctypes.c_void_p
        h = k.OpenProcess(0x1000, False, pid)        # PROCESS_QUERY_LIMITED_INFORMATION
        if not h:
            return k.GetLastError() == 5             # access denied: it's there
        code = ctypes.c_ulong()
        k.GetExitCodeProcess(ctypes.c_void_p(h), ctypes.byref(code))
        k.CloseHandle(ctypes.c_void_p(h))
        return code.value == 259                     # STILL_ACTIVE
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except OSError:
        return True


def _write_lock(path: str, pid: int) -> None:
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(f"{pid} {int(time.time())}\n")


def _lock_held(path: str) -> bool:
    """The lock names a live process. One that doesn't is removed."""
    try:
        with open(path, encoding="utf-8") as fh:
            pid = int(fh.read().split()[0])
        if _alive(pid) and time.time() - os.path.getmtime(path) < LOCK_FOR:
            return True
    except (OSError, ValueError, IndexError):
        return False
    _unlink(path)
    return False


def building(key: str) -> bool:
    """A build for this key is running."""
    return _lock_held(_base(key) + ".lock")


def failure(key: str) -> Optional[str]:
    """Why the last build failed, if it did (one line)."""
    try:
        with open(_base(key) + ".fail", encoding="utf-8") as fh:
            return fh.read().strip() or "the build failed"
    except OSError:
        return None


def _fail_recent(key: str) -> bool:
    try:
        return time.time() - os.path.getmtime(_base(key) + ".fail") < RETRY_AFTER
    except OSError:
        return False


def record_failure(key: str, why: str, again: bool = False) -> None:
    """again: worth trying at the next launch already."""
    why = " ".join(why.split())[:200] or "the build failed"
    try:
        os.makedirs(DIR, exist_ok=True)
        with open(_base(key) + ".fail", "w", encoding="utf-8") as fh:
            fh.write(why + "\n")
        if again:
            then = time.time() - RETRY_AFTER
            os.utime(_base(key) + ".fail", (then, then))
    except OSError:
        pass


def forget(key: str) -> None:
    """Drops a translation that wouldn't load, so it's built again (after the retry delay)."""
    _unlink(so_path(key))


def state(rom_path: str, settings=None) -> Tuple[str, str, Optional[str]]:
    """(what, key, detail) for a game at launch. what is one of:
    "none"      not a game this applies to (or the setting is off): detail says which
    "ready"     a translation is cached; detail is its path
    "building"  one is being built already
    "build"     none yet, and one can be built now
    "failed"    the last build failed (detail), and it's too soon to try again
    "no"        it can't be built on this machine; detail says why"""
    if not supported(rom_path):
        return "none", "", "not a game with native code"
    if not enabled(settings):
        return "none", "", "off in Settings"
    key = rom_sha1(rom_path)
    if not key:
        return "none", "", "the ROM couldn't be read"
    so = so_path(key)
    if os.path.isfile(so):
        return "ready", key, so
    if building(key):
        return "building", key, None
    why = unavailable()
    if why:
        return "no", key, why
    if _fail_recent(key):
        return "failed", key, failure(key)
    return "build", key, None


def touch(key: str) -> None:
    try:
        os.utime(so_path(key))
    except OSError:
        pass


def summary() -> str:
    """One line for Settings: what native code is doing on this machine."""
    why = unavailable()
    if why:
        return "Native code: " + why + "."
    try:
        names = os.listdir(DIR)
    except OSError:
        names = []
    tag = "-" + stamp()
    ready = [n for n in names if n.endswith(tag + EXT)]
    busy = [n for n in names if n.endswith(tag + ".lock") and building(n[:-len(tag + ".lock")])]
    fails = sorted((n for n in names if n.endswith(tag + ".fail")),
                   key=lambda n: os.path.getmtime(os.path.join(DIR, n)))
    if busy:
        return "Native code: building for one game, in the background."
    if fails and not ready:
        return "Native code: the last build failed: " + failure(fails[-1][:-len(tag + ".fail")])
    if ready:
        return f"Native code: ready for {len(ready)} game{'s' if len(ready) != 1 else ''}."
    return "Native code: built the first time you play Ocarina of Time or Majora's Mask (US)."


# ── building ──
def build_jobs() -> int:
    return max(1, min(6, (os.cpu_count() or 2) // 2 - 1))


def start_build(rom_path: str, key: str) -> bool:
    """Starts the build in a process of its own that outlives the game. False if it couldn't."""
    if paths.WINDOWS:
        # no console window, and the lowest priority, which the compiler gets from it
        how = {"creationflags": subprocess.CREATE_NO_WINDOW | subprocess.IDLE_PRIORITY_CLASS}
    else:
        how = {"start_new_session": True, "preexec_fn": lambda: os.nice(19)}
    lock = _base(key) + ".lock"
    try:
        os.makedirs(DIR, exist_ok=True)
        _write_lock(lock, os.getpid())
        p = subprocess.Popen(paths.self_command() + ["native-build", rom_path, key], stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=paths.self_env(), **how)
        _write_lock(lock, p.pid)
        return True
    except (OSError, ValueError) as e:
        record_failure(key, f"couldn't start the build: {e}")
        _unlink(lock)
        return False


def _prune(keep_key: str) -> None:
    try:
        sos = [n for n in os.listdir(DIR) if n.endswith(EXT)]
    except OSError:
        return
    tag = f"-{stamp()}{EXT}"

    def age(n: str) -> float:
        try:
            return os.path.getmtime(os.path.join(DIR, n))
        except OSError:
            return 0.0
    # a build of this game or of an unchanged game for an older converter can never load again
    drop = [n for n in sos if n.split("-")[0] in GAMES | {keep_key} and not n.endswith(tag)]
    others = sorted((n for n in sos if n.split("-")[0] not in GAMES and n not in drop),
                    key=lambda n: (n.split("-")[0] == keep_key, age(n)), reverse=True)
    for n in drop + others[KEEP:]:
        try:
            os.unlink(os.path.join(DIR, n))
        except OSError:
            pass


def _convert(tool: str, args: List[str]) -> Optional[str]:
    """Runs the converter (n64rec.py, or its .pyc) in this process, which may be a packaged app with no Python
    of its own to run it with. None when it worked, else what it said."""
    spec = importlib.util.spec_from_file_location("n64rec", tool)
    n64rec = importlib.util.module_from_spec(spec)
    said = io.StringIO()
    try:
        with contextlib.redirect_stderr(said), contextlib.redirect_stdout(said):
            spec.loader.exec_module(n64rec)
            n64rec.main(args)
        return None
    except SystemExit as e:
        if not e.code:
            return None
        lines = [x for x in said.getvalue().splitlines() if x.strip()]
        return e.code if isinstance(e.code, str) else lines[-1] if lines else "the converter stopped"


def build_main(rom_path: str, key: str) -> int:
    """The build process: converts the ROM, compiles it at low priority, then publishes the
    library (or writes why not) and removes its work files."""
    base = _base(key)
    work = os.path.join(DIR, f"work-{key[:12]}-{stamp()}")
    tmp = base + EXT + ".tmp"
    code = 1
    try:
        why = unavailable()
        if why:
            record_failure(key, why)
            return 1
        if not paths.WINDOWS:
            try:
                os.nice(19)
            except OSError:
                pass
        if not compiler():
            try:
                fetch_compiler()
            except Exception as e:       # not on the internet, perhaps: try at the next launch
                record_failure(key, f"getting the compiler: {e}", again=True)
                return 1
        # what a build that was cut short (the computer turned off) had compiled is used again
        os.makedirs(work, exist_ok=True)
        for name in os.listdir(DIR):
            if name.startswith(f"work-{key[:12]}") and os.path.join(DIR, name) != work:
                shutil.rmtree(os.path.join(DIR, name), ignore_errors=True)
        why = _convert(rec_tool(tool_root()),
                       [rom_path, "-o", os.path.join(work, "c"), "--build", tmp, "-j", str(build_jobs()),
                        "--cc", compiler(), "-q"])
        if why or not os.path.isfile(tmp):
            record_failure(key, why or "the converter made nothing")
        else:
            os.replace(tmp, base + EXT)
            _unlink(base + ".fail")
            _prune(key)
            code = 0
    except Exception as e:           # a build must never leave a lock behind
        record_failure(key, f"the build failed: {e}")
    finally:
        shutil.rmtree(work, ignore_errors=True)
        for p in (tmp, base + ".lock"):
            _unlink(p)
    return code


if __name__ == "__main__":
    print(summary())
