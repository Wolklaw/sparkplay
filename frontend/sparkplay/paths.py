"""Where the app (Spark Play, or Temple of Time: see __init__) keeps things, and its settings file."""

import json
import os
import re
import subprocess
import sys
import tempfile
from typing import Any, Dict, List

from . import APP_NAME, SLUG, TEMPLE

HERE = os.path.dirname(os.path.abspath(__file__))
HOME = os.path.expanduser("~")
WINDOWS = sys.platform == "win32"
if WINDOWS:
    # %APPDATA%\Spark Play holds saves, states and settings alike
    DATA_HOME = CONFIG_HOME = os.environ.get("APPDATA") or os.path.join(HOME, "AppData", "Roaming")
    DATA = CONFIG_DIR = os.path.join(DATA_HOME, APP_NAME)
else:
    DATA_HOME = os.environ.get("XDG_DATA_HOME") or os.path.join(HOME, ".local", "share")
    CONFIG_HOME = os.environ.get("XDG_CONFIG_HOME") or os.path.join(HOME, ".config")
    DATA = os.path.join(DATA_HOME, SLUG)
    CONFIG_DIR = os.path.join(CONFIG_HOME, SLUG)
CORE_NAME = "sparkcore.dll" if WINDOWS else "libsparkcore.so"
CONFIG = os.path.join(CONFIG_DIR, "settings.json")
SAVES = os.path.join(DATA, "saves")
STATES = os.path.join(DATA, "states")
BIOS_DIR = os.path.join(DATA, "bios")
DEFAULT_ROMS = os.path.join(HOME, "Games", "ROMs")
SCREENSHOTS = os.path.join(HOME, "Pictures", APP_NAME)
# seeds made or joined here
RANDOMIZED = os.path.join(DATA, "games") if TEMPLE else os.path.join(DEFAULT_ROMS, "Randomized")
TOOLS = os.path.join(DATA, "tools")                       # the C compiler (Windows), once fetched

DEFAULTS: Dict[str, Any] = {
    "rom_dirs": [] if TEMPLE else [DEFAULT_ROMS],
    "gba_bios": "",           # optional; empty = built-in replacement
    "scale": 0,               # 0 = auto
    "audio_all_windows": False,
    "nintendo_buttons": True,  # pad: right face button = A (as on a Nintendo pad)
    "recent": {},             # rom path -> last played (unix time)
    "3ds_engine": "spark",    # "spark" = our own 3DS core, "azahar" = Azahar's libretro build
    "3ds_language": -1,       # the 3DS console's language; -1 = the game's region's own
    "randomizer": {},         # the Make a seed window's last settings
    "n64_renderer": "auto",      # N64 picture: "auto" (fast for OoT / MM), "accurate" (RDP emulation) or "fast" (GPU)
    "n64_scale": "window",       # Fast GPU internal resolution: "1"-"4" or "window"
    "n64_msaa": 4,               # Fast GPU anti-aliasing: samples per pixel, 0 (off), 2, 4 or 8
    "n64_interp": False,         # Fast GPU: show 20/30 fps games at 60 with in-between pictures
    "n64_widescreen": False,     # N64 OoT/MM 16:9 game hook (Fast GPU only, experimental)
    "n64_rumble": True,          # N64: a Rumble Pak in the controller; the gamepad rumbles with it
    "n64_native": True,          # N64 OoT / MM: build and use native code for the game (where it can)
    # N64 OoT (GC US, MQ, 1.0) and MM (US) switches, see player64.ENHANCEMENTS
    "n64_freecam": True,         # the right stick turns the camera
    "n64_cam_invert_x": False,
    "n64_cam_invert_y": False,
    "n64_cam_speed": 100,        # percent
    "n64_fast_text": 0,          # text speed: 0 normal, 1 2x, 2 3x, 4 5x (True from before is 1)
    "n64_no_shake": False,
    "n64_no_lowhp_beep": False,
    "n64_no_navi_call": False,   # Navi/Tatl don't call out when the C-up icon starts flashing; their forced talks wait for C-up
    "n64_skip_intro": False,     # the Nintendo logo goes straight to the file select
    "n64_fast_chests": False,    # every chest opens with the short animation
    "n64_fast_songs": False,     # a played song isn't played back before its effect
    "n64_fast_transform": False, # MM: the transformation masks go on and off quickly
    "n64_skip_area_intros": False,  # OoT/MM: the camera pan over an area on the first visit is skipped
    "n64_skip_cutscenes": False, # Start in a cutscene: runs through it (or jumps it, in OoT)
    "n64_dpad_menus": False,     # the D-pad moves menu cursors as the stick does
    "n64_dpad_equip": False,     # OoT: the D-pad puts on boots and tunics in play
    "n64_dpad_items": False,     # MM: the D-pad uses the transformation masks and the ocarina in play
    "n64_full_detail_link": False,  # OoT: Link never switches to his low-detail model
    "n64_remember_save": False,  # OoT: a loaded file starts where it was saved, not at Link's house
    "n64_autosave": False,       # the file is saved on coming into a new area
    "n64_far_actors": False,     # OoT and MM: actors past their draw distance are still drawn
    "n64_fast_push": False,      # push and pull blocks move two to three times as fast
    "n64_inf_health": False,     # OoT/MM cheat: hearts are filled back up after a hit
    "n64_inf_magic": False,      # OoT/MM cheat: the magic meter is filled back up
    "n64_inf_ammo": False,       # OoT/MM cheat: ammo stays at what the bag or quiver holds
    "n64_inf_rupees": False,     # OoT/MM cheat: the wallet stays full
    "n64_inf_keys": False,       # OoT/MM cheat: each dungeon with small keys has one
    "n64_all_tokens": False,     # OoT/MM cheat: Gold Skulltula tokens at 100 (OoT), 30 a house (MM)
    "n64_mm_mask": 0,            # OoT look: one of Majora's Mask's masks on Link (1..24, its number there; 0 none)
    "n64_link_size": 100,        # OoT/MM look: Link's size in percent (25..300)
    "n64_volume": 100,           # N64: percent, everything the game plays
    "n64_music_volume": 100,     # OoT/MM: percent, the music and fanfares
    "n64_sfx_volume": 100,       # OoT/MM: percent, sound effects, voices and ambience
    "n64_buttons": {},           # N64 pad layout changes, see pad64 ({} = the defaults)
    "gc_renderer": "gpu",        # GameCube picture: "gpu" or "software"
    "gc_scale": "window",        # GameCube GPU render size: "1"-"4" or "window"
    "gc_msaa": 4,                # GameCube GPU anti-aliasing: 0 (off), 2, 4 or 8
    "gc_aniso": 16,              # GameCube GPU anisotropic filtering: 0 (off), 2, 4, 8 or 16
    "gc_interp": False,          # GameCube: the Zeldas (US) at 60 fps, with in-between pictures (GPU only)
    "gc_widescreen": False,      # GameCube: the Zeldas (US) in 16:9 (GPU only)
    "gc_volume": 100,            # GameCube: percent
    "gc_rumble": True,           # GameCube: the gamepad rumbles with the game
    "gc_buttons": {},            # GameCube pad layout changes, see padgc ({} = the defaults)
    # Twilight Princess (US), see playergc.TP_SWITCHES
    "tp_freecam": True,          # the right stick turns the camera up and down too, and right is right
    "tp_cam_invert_x": False,
    "tp_cam_invert_y": False,
    "tp_cam_speed": 100,         # percent
    "tp_fast_text": False,       # a text box is there at once
    "tp_rupees_once": False,     # no "you got a blue rupee" again each time the game is started
    "tp_no_lowhp_beep": False,
    "tp_quick_wolf": False,      # Down on the d-pad: to a wolf and back
    "tp_quick_boots": False,     # the left stick's click: the iron boots on and off
    "tp_autosave": False,        # the file is saved in each new area
    "ww_autosave": False,        # The Wind Waker's
    "tp_fast_climb": False,
    "tp_skip_logos": False,      # from the safety warning to the title screen
    "tp_far": False,             # people and things are drawn from further away
    "tp_music_volume": 100,      # percent
    "tp_sfx_volume": 100,        # percent
    "tp_inf_health": False,      # cheats
    "tp_inf_oil": False,
    "tp_inf_ammo": False,
    "tp_inf_rupees": False,
    "tp_inf_keys": False,
    "tp_all_poes": False,
    "ww_inf_health": False,      # The Wind Waker's
    "ww_inf_magic": False,
    "ww_inf_ammo": False,
    "ww_inf_rupees": False,
    "ww_inf_keys": False,
    # Temple of Time's own
    "set_up": False,             # the first run's questions have been answered
    "theme": "spark",            # how it looks, see look.py
    "games": [],                 # the games it's for: "oot", "mq", "mm", "ww", "tp"
    "roms": {},                  # game -> the player's own file
    "as_is": [],                 # the games played as they were on their console, without the extras
}


# What a game played as it was on its console has instead, whatever the settings are: no extras, the console's own
# picture. Sound, rumble and the buttons stay the player's, and so does how it's run.
ORIGINAL: Dict[str, Any] = {
    **{k: False for k, v in DEFAULTS.items() if isinstance(v, bool) and k.startswith(("n64_", "gc_", "tp_", "ww_"))
       and k not in ("n64_rumble", "gc_rumble", "n64_native")},
    "n64_scale": "1", "gc_scale": "1", "n64_msaa": 0, "gc_msaa": 0, "gc_aniso": 0, "n64_fast_text": 0,
    "n64_mm_mask": 0, "n64_link_size": 100}


def core_library() -> str:
    for cand in (os.environ.get("SPARK_PLAY_CORE", ""),
                 os.path.join(HERE, CORE_NAME),
                 os.path.join(HERE, "..", "..", "build", CORE_NAME)):
        if cand and os.path.exists(cand):
            return os.path.abspath(cand)
    raise FileNotFoundError(f"{CORE_NAME} not found; run make in {APP_NAME}'s folder")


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


def become(args: List[str], env: Dict[str, str]) -> int:
    """Starts Spark Play over with these arguments, in this process where that can be done."""
    command = self_command() + args
    if os.name != "nt":
        sys.stdout.flush()
        sys.stderr.flush()
        os.execve(command[0], command, env)
    subprocess.Popen(command, env=env, stdin=subprocess.DEVNULL)
    return 0


def load_settings() -> Dict[str, Any]:
    out = json.loads(json.dumps(DEFAULTS))
    try:
        with open(CONFIG, encoding="utf-8") as fh:
            data = json.load(fh)
        if isinstance(data, dict):
            out.update({k: v for k, v in data.items() if k in DEFAULTS})
    except (OSError, ValueError):
        pass
    if os.environ.get("SPARK_PLAY_ORIGINAL"):
        out.update(ORIGINAL)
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


# Settings a running N64 or GameCube game changes from its own pause menu (player64, playergc). The library copies
# these from the file before it writes the file, so a change made in game isn't undone.
PLAYER_KEYS = ("n64_renderer", "n64_scale", "n64_msaa", "n64_interp", "n64_widescreen", "n64_freecam", "n64_cam_invert_x",
               "n64_cam_invert_y", "n64_cam_speed", "n64_fast_text", "n64_no_shake",
               "n64_no_lowhp_beep", "n64_no_navi_call", "n64_skip_intro", "n64_fast_chests", "n64_fast_songs",
               "n64_fast_transform", "n64_skip_area_intros", "n64_skip_cutscenes", "n64_dpad_menus", "n64_dpad_equip", "n64_dpad_items",
               "n64_full_detail_link", "n64_remember_save", "n64_autosave", "n64_far_actors", "n64_fast_push",
               "n64_inf_health", "n64_inf_magic", "n64_inf_ammo", "n64_inf_rupees", "n64_inf_keys",
               "n64_all_tokens", "n64_mm_mask", "n64_link_size", "n64_volume", "n64_music_volume",
               "n64_sfx_volume", "n64_buttons", "n64_rumble",
               "gc_renderer", "gc_scale", "gc_msaa", "gc_aniso", "gc_interp", "gc_widescreen", "gc_volume", "gc_rumble",
               "gc_buttons", "tp_freecam", "tp_cam_invert_x", "tp_cam_invert_y", "tp_cam_speed", "tp_fast_text",
               "tp_rupees_once", "tp_no_lowhp_beep", "tp_skip_logos", "tp_quick_wolf", "tp_quick_boots",
               "tp_autosave", "ww_autosave", "tp_fast_climb", "tp_far", "tp_music_volume", "tp_sfx_volume",
               "tp_inf_health", "tp_inf_oil", "tp_inf_ammo", "tp_inf_rupees", "tp_inf_keys", "tp_all_poes",
               "ww_inf_health", "ww_inf_magic", "ww_inf_ammo", "ww_inf_rupees", "ww_inf_keys")


def _settings_file() -> Dict[str, Any]:
    """The settings file as it is, without defaults ({} when it's missing or broken)."""
    try:
        with open(CONFIG, encoding="utf-8") as fh:
            data = json.load(fh)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def update_settings(changes: Dict[str, Any]) -> None:
    """Writes these keys into the settings file and leaves the others as they are. In a game started as "Original"
    the extras changed there last until it closes: the file keeps what the player has for the normal game."""
    if os.environ.get("SPARK_PLAY_ORIGINAL"):
        changes = {k: v for k, v in changes.items() if k not in ORIGINAL}
        if not changes:
            return
    data = _settings_file()
    data.update(changes)
    save_settings(data)


def refresh_player_keys(settings: Dict[str, Any]) -> None:
    """Takes the file's values for PLAYER_KEYS into settings."""
    data = _settings_file()
    for key in PLAYER_KEYS:
        if key in data:
            settings[key] = data[key]


def stem(rom_path: str) -> str:
    name = os.path.basename(rom_path)
    return re.sub(r"\.(zip|gbc?|cgb|sgb|gba|agb|3ds|cci|cxi|3dsx|z64|n64|v64|rvz|iso|gcm|wia|patch)$", "", name,
                  flags=re.I)


def save_path(rom_path: str, slot: int = 1) -> str:
    """Battery save for a game. Slot 1 is the game's main save; other slots let the same game
    run twice with two different saves (to trade with yourself)."""
    suffix = "" if slot == 1 else f".save{slot}"
    return os.path.join(SAVES, stem(rom_path) + suffix + ".sav")


def gc_card_path(rom_path: str, slot: int = 1) -> str:
    """The GameCube memory card in slot A: one file per game and save slot."""
    suffix = "" if slot == 1 else f".save{slot}"
    return os.path.join(SAVES, stem(rom_path) + suffix + ".gcmem.raw")


def state_path(rom_path: str, save_slot: int, state_slot: int) -> str:
    suffix = "" if save_slot == 1 else f".save{save_slot}"
    return os.path.join(STATES, f"{stem(rom_path)}{suffix}.state{state_slot}")
