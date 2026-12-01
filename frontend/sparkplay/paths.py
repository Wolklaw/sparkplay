"""Where Spark Play keeps things, and its settings file."""

import json
import os
import re
import sys
import tempfile
from typing import Any, Dict, List

HERE = os.path.dirname(os.path.abspath(__file__))
HOME = os.path.expanduser("~")
WINDOWS = sys.platform == "win32"
if WINDOWS:
    # %APPDATA%\Spark Play holds saves, states and settings alike
    DATA = CONFIG_DIR = os.path.join(os.environ.get("APPDATA") or os.path.join(HOME, "AppData",
                                                                            "Roaming"),
                                     "Spark Play")
else:
    DATA = os.path.join(os.environ.get("XDG_DATA_HOME") or os.path.join(HOME, ".local", "share"),
                        "spark-play")
    CONFIG_DIR = os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.join(HOME, ".config"),
                              "spark-play")
CORE_NAME = "sparkcore.dll" if WINDOWS else "libsparkcore.so"
CONFIG = os.path.join(CONFIG_DIR, "settings.json")
SAVES = os.path.join(DATA, "saves")
STATES = os.path.join(DATA, "states")
BIOS_DIR = os.path.join(DATA, "bios")
DEFAULT_ROMS = os.path.join(HOME, "Games", "ROMs")
SCREENSHOTS = os.path.join(HOME, "Pictures", "Spark Play")

DEFAULTS: Dict[str, Any] = {
    "rom_dirs": [DEFAULT_ROMS],
    "gba_bios": "",           # optional; empty = built-in replacement
    "scale": 0,               # 0 = auto
    "audio_all_windows": False,
    "nintendo_buttons": True,  # pad: right face button = A (as on a Nintendo pad)
    "recent": {},             # rom path -> last played (unix time)
    "3ds_engine": "spark",    # "spark" = our own 3DS core, "azahar" = Azahar's libretro build
    "3ds_language": -1,       # the 3DS console's language; -1 = the game's region's own
}


def core_library() -> str:
    for cand in (os.environ.get("SPARK_PLAY_CORE", ""),
                 os.path.join(HERE, CORE_NAME),
                 os.path.join(HERE, "..", "..", "build", CORE_NAME)):
        if cand and os.path.exists(cand):
            return os.path.abspath(cand)
    raise FileNotFoundError(f"{CORE_NAME} not found; run make in the Spark Play folder")


def stop_signals() -> tuple:
    """The signals that mean "close now": Ctrl+C, kill, and logout where there is one."""
    import signal
    return tuple(getattr(signal, n) for n in ("SIGINT", "SIGTERM", "SIGHUP", "SIGBREAK")
                 if hasattr(signal, n))


def self_command() -> List[str]:
    """How to start Spark Play again: the packaged app itself, or python -m sparkplay."""
    if getattr(sys, "frozen", False):
        return [sys.executable]
    return [sys.executable, "-m", "sparkplay"]


def self_env() -> Dict[str, str]:
    env = dict(os.environ)
    if not getattr(sys, "frozen", False):
        pkg_parent = os.path.dirname(HERE)
        env["PYTHONPATH"] = pkg_parent + os.pathsep + env.get("PYTHONPATH", "")
    return env


def load_settings() -> Dict[str, Any]:
    out = json.loads(json.dumps(DEFAULTS))
    try:
        with open(CONFIG, encoding="utf-8") as fh:
            data = json.load(fh)
        if isinstance(data, dict):
            out.update({k: v for k, v in data.items() if k in DEFAULTS})
    except (OSError, ValueError):
        pass
    return out


def write_atomic(path: str, data: bytes) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=".tmp-", dir=os.path.dirname(path))
    try:
        with os.fdopen(fd, "wb") as fh:
            fh.write(data)
            fh.flush()
            os.fsync(fh.fileno())
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


def save_settings(settings: Dict[str, Any]) -> None:
    write_atomic(CONFIG, json.dumps(settings, indent=2).encode("utf-8"))


def stem(rom_path: str) -> str:
    name = os.path.basename(rom_path)
    return re.sub(r"\.(zip|gbc?|cgb|sgb|gba|agb|3ds|cci|cxi|3dsx)$", "", name, flags=re.I)


def save_path(rom_path: str, slot: int = 1) -> str:
    """Battery save for a game. Slot 1 is the game's main save; other slots let the same game
    run twice with two different saves (to trade with yourself)."""
    suffix = "" if slot == 1 else f".save{slot}"
    return os.path.join(SAVES, stem(rom_path) + suffix + ".sav")


def state_path(rom_path: str, save_slot: int, state_slot: int) -> str:
    suffix = "" if save_slot == 1 else f".save{save_slot}"
    return os.path.join(STATES, f"{stem(rom_path)}{suffix}.state{state_slot}")
