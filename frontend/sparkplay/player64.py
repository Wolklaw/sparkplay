"""An N64 game on Spark Play's own core (core64.py), in Spark Play's own window: the same pause
screen, toasts, save states, screenshots and fullscreen as the other systems.

The console runs on a thread of its own, which also feeds the sound and watches the save, so
dragging or resizing the window never holds up the game or its sound. The window thread handles
events and drawing; whatever it does to the console (save states, reset) waits for the console's
lock.

Games pick their own picture size (320x240 most of the time, 640x480 in hi-res menus, 288 or 576
lines on PAL), and a TV showed every one of them at 4:3, so the window does too."""

import ctypes as C
import json
import math
import os
import signal
import sys
import threading
import time
from typing import Optional, Tuple

from . import APP_ID, APP_NAME, TEMPLE, VERSION, core64 as c64, look, menu64, native64, pad64, paths, player, sdl, track64
from .rando import net as rando_net, play as rando_play, seed as seeds, start as rando_start

CANT_OPEN = 3            # main(): our core can't run this file (another engine might)
FF_FRAMES = 3            # fast forward runs this many frames per frame shown
RUSH_BURST = 0.06        # seconds run without drawing at a time, while a cutscene is skipped
RUSH_DRAWN = 9           # frames drawn after each: the game's new picture is on screen by then
AUDIO_TARGET = 0.060     # seconds of sound kept queued
AUDIO_LOW = 0.045        # this much less and it's stretched, before it runs out
STICK_DEAD = 4000
C_PRESS = 16000          # how far the right stick goes before it presses a C button
TRIGGER_PRESS = 16000    # how far a trigger goes before it presses its button
CAPTURE_SECONDS = 6.0    # the BUTTONS page waits this long for a pad input
FOUND_SECONDS = 5.0      # what was found in a seed stays on screen this long
RESUME_FRAMES = 3        # when a game of a seed goes on where it was left
SAVE_DELAY = 1.0         # seconds after the game writes its save before it goes to disk
MAX_W, MAX_H = 640, 576
BASE_W, BASE_H = 320, 240

KEYS = {
    "x": c64.A, "z": c64.B, "a": c64.Z, "space": c64.Z,
    "q": c64.L, "w": c64.R, "return": c64.START,
    "i": c64.CUP, "k": c64.CDOWN, "j": c64.CLEFT, "l": c64.CRIGHT,
    "t": c64.DUP, "g": c64.DDOWN, "f": c64.DLEFT, "h": c64.DRIGHT,
}
RENDERERS = ("accurate", "fast")
RENDERER_NAMES = {"accurate": "ACCURATE", "fast": "FAST GPU"}
GPU_CHECK_FRAMES = 600         # about 10 seconds in: has the GPU path drawn anything?
SCALE_SETTING = "n64_scale"   # the fast GPU's render size: "1".."4" or "window"
WIDE_SETTING = "n64_widescreen"   # 16:9 game hook (fast GPU; OoT GC/MQ/1.0, MM US)
WIDE_ENV = "SPARK_PLAY_N64_WIDESCREEN"
WIDE = 16 / 9
SCALES = ("1", "2", "3", "4", "window")
MSAA_SETTING = "n64_msaa"     # the fast GPU's anti-aliasing: samples per pixel, 0 (off), 2, 4 or 8
MSAAS = (0, 2, 4, 8)
MAX_SCALE = 8
SETTING = "n64_renderer"   # "auto" (the default), "accurate" or "fast" (experimental)
CHOICES = RENDERERS + ("auto",)   # auto: fast for the OoT / MM versions the switches know
ARROWS = {"up": (0, 1), "down": (0, -1), "left": (-1, 0), "right": (1, 0)}
# the pause menu's keys and pad buttons (menu64 commands)
MENU_KEYS = {"up": "up", "down": "down", "left": "left", "right": "right",
             "return": "ok", "x": "ok", "space": "ok",
             "escape": "back", "p": "back", "backspace": "back", "z": "back"}


def menu_pad(nintendo: bool) -> dict:
    """The menu's pad buttons. OK is the button printed A: the right one on a Nintendo-style
    pad (the "nintendo_buttons" setting), the bottom one otherwise; B, its neighbour, goes back."""
    ok, back = (sdl.PAD_EAST, sdl.PAD_SOUTH) if nintendo else (sdl.PAD_SOUTH, sdl.PAD_EAST)
    return {sdl.PAD_UP: "up", sdl.PAD_DOWN: "down", sdl.PAD_LEFT: "left",
            sdl.PAD_RIGHT: "right", ok: "ok", back: "back", sdl.PAD_WEST: "back",
            sdl.PAD_START: "back"}


NAV_FIRST, NAV_REPEAT = 0.35, 0.09   # the left stick in the menu: first repeat, then every
CAM_SPEEDS = (50, 75, 100, 150, 200)
VOLUMES = tuple(range(0, 101, 10))   # percent
# n64_fast_text: extra text steps per game update (an old True is 1)
TEXT_SPEEDS = {0: "NORMAL", 1: "2X", 2: "3X", 4: "5X"}

HELP = [
    "ESC / P    PAUSE MENU",
    "TAB        FAST FORWARD (HOLD)",
    "F1-F4      LOAD STATE 1-4",
    "SHIFT+F1-4 SAVE STATE 1-4",
    "F11        FULL SCREEN",
    "F12        SCREENSHOT",
    "CTRL+R     RESET (PRESS TWICE)",
    "",
    "X A  Z B  A/SPACE Z  Q L  W R",
    "ENTER START  IJKL C BUTTONS",
    "ARROWS STICK (SHIFT: HALF)",
    "TFGH D-PAD",
]


def renderer_setting(settings=None) -> str:
    """Which renderer the player was asked for: SPARK_PLAY_N64_RENDERER, else the setting
    "n64_renderer" in the settings file (paths.load_settings keeps only the keys it knows, so the
    file is read here as well), else auto (see auto_renderer)."""
    for value in (os.environ.get("SPARK_PLAY_N64_RENDERER"),
                  settings.get(SETTING) if settings is not None and hasattr(settings, "get") else None):
        if value in CHOICES:
            return value
    try:
        with open(paths.CONFIG, encoding="utf-8") as fh:
            data = json.load(fh)
        if isinstance(data, dict) and data.get(SETTING) in CHOICES:
            return data[SETTING]
    except (OSError, ValueError):
        pass
    return "auto"


def auto_renderer(core) -> str:
    """What "auto" runs: the fast GPU renderer for the Ocarina of Time and Majora's Mask versions
    the OoT / MM switches know (it has been checked on those), the accurate one for the rest.
    The core answers before the game starts; the free camera switch is set again later anyway."""
    try:
        known = core.set_enhancement(c64.ENH_FREECAM, 0)
    except Exception:       # noqa: BLE001 - a core without the switches: no known game
        known = False
    return "fast" if known else "accurate"


def store_renderer(mode: str) -> None:
    """Keeps the choice for the next launch, next to the other settings."""
    paths.update_settings({SETTING: mode})


def scale_setting(settings=None) -> str:
    """The render size asked for (fast GPU only): SPARK_PLAY_N64_SCALE, else the setting
    "n64_scale" (a string or a number), else "window" (as sharp as the window)."""
    sources = [os.environ.get("SPARK_PLAY_N64_SCALE"),
               settings.get(SCALE_SETTING) if settings is not None and hasattr(settings, "get") else None]
    try:
        with open(paths.CONFIG, encoding="utf-8") as fh:
            data = json.load(fh)
        if isinstance(data, dict):
            sources.append(data.get(SCALE_SETTING))
    except (OSError, ValueError):
        pass
    for value in sources:
        if value is not None and str(value).strip().lower() in SCALES:
            return str(value).strip().lower()
    return "window"


def widescreen_setting(settings=None) -> bool:
    """16:9 asked for: SPARK_PLAY_N64_WIDESCREEN=1 (0 forces it off), else the setting
    "n64_widescreen", else off."""
    env = os.environ.get(WIDE_ENV, "").strip().lower()
    if env in ("1", "true", "yes", "on"):
        return True
    if env in ("0", "false", "no", "off"):
        return False
    value = settings.get(WIDE_SETTING) if settings is not None and hasattr(settings, "get") else None
    if value is None:
        try:
            with open(paths.CONFIG, encoding="utf-8") as fh:
                data = json.load(fh)
            value = data.get(WIDE_SETTING) if isinstance(data, dict) else None
        except (OSError, ValueError):
            pass
    return value is True or str(value).strip().lower() in ("1", "true", "yes", "on")


def store_widescreen(on: bool) -> None:
    paths.update_settings({WIDE_SETTING: bool(on)})


def store_scale(value: str) -> None:
    paths.update_settings({SCALE_SETTING: value})


def msaa_setting(settings=None) -> int:
    """The anti-aliasing asked for (fast GPU only): SPARK_PLAY_N64_MSAA, else the setting
    "n64_msaa", else the default. Samples per pixel: 0 (off), 2, 4 or 8."""
    sources = [os.environ.get("SPARK_PLAY_N64_MSAA"),
               settings.get(MSAA_SETTING) if settings is not None and hasattr(settings, "get") else None]
    try:
        with open(paths.CONFIG, encoding="utf-8") as fh:
            data = json.load(fh)
        if isinstance(data, dict):
            sources.append(data.get(MSAA_SETTING))
    except (OSError, ValueError):
        pass
    sources.append(paths.DEFAULTS.get(MSAA_SETTING))
    for value in sources:
        try:
            n = int(str(value).strip().lower().rstrip("x"))
        except (TypeError, ValueError):
            continue
        if n in MSAAS:
            return n
    return 0


INTERP_SETTING = "n64_interp"  # 60 fps through in-between pictures (fast GPU)


def interp_setting(settings=None) -> bool:
    """60 FPS asked for: SPARK_PLAY_N64_INTERP (0 / 1), else the setting, else the default."""
    env = (os.environ.get("SPARK_PLAY_N64_INTERP") or "").strip().lower()
    if env:
        return env not in ("0", "off", "false", "no")
    value = settings.get(INTERP_SETTING) if settings is not None and hasattr(settings, "get") else None
    if value is None:
        try:
            with open(paths.CONFIG, encoding="utf-8") as fh:
                data = json.load(fh)
            value = data.get(INTERP_SETTING) if isinstance(data, dict) else None
        except (OSError, ValueError):
            value = None
    if value is None:
        value = paths.DEFAULTS.get(INTERP_SETTING, False)
    return bool(value)


RUMBLE_SETTING = "n64_rumble"  # a Rumble Pak in the controller, felt through the gamepad's motors


def rumble_setting(settings=None) -> bool:
    """The Rumble Pak in or out: SPARK_PLAY_N64_RUMBLE (0 / 1), else the setting, else the
    default (in)."""
    env = (os.environ.get("SPARK_PLAY_N64_RUMBLE") or "").strip().lower()
    if env:
        return env not in ("0", "off", "false", "no")
    value = settings.get(RUMBLE_SETTING) if settings is not None and hasattr(settings, "get") else None
    if value is None:
        value = paths.DEFAULTS.get(RUMBLE_SETTING, True)
    return bool(value)


def store_msaa(value: int) -> None:
    paths.update_settings({MSAA_SETTING: int(value)})


def window_scale(oh: int) -> int:
    """The whole-number scale that fills a window oh pixels tall."""
    return max(1, min(MAX_SCALE, -(-oh // 240)))


def pad_names(handle, nintendo: bool) -> dict:
    """What the pad in hand calls its inputs: its family from SDL (Xbox, PlayStation,
    Nintendo) and the letters SDL says are printed on its face buttons."""
    S = sdl.lib()
    try:
        fam = pad64.family(S.SDL_GetGamepadType(handle))
        face = {src: pad64.SDL_LABEL.get(S.SDL_GetGamepadButtonLabel(handle,
                                                                     pad64.SDL_BUTTON[src]))
                for src in pad64.FACE}
    except (AttributeError, OSError):
        fam, face = None, {}
    return pad64.names(fam, nintendo, face)


# Ocarina of Time (US GameCube disc, its Master Quest, N64 1.0) and Majora's Mask (US)
# switches: the setting, the core's id, the default
# the pad's D-pad as the N64 D-pad, while the game shows a menu and D-pad in menus is on
MENU_DPAD = {"dup": c64.DUP, "ddown": c64.DDOWN, "dleft": c64.DLEFT, "dright": c64.DRIGHT}

ENHANCEMENTS = (
    ("n64_freecam", c64.ENH_FREECAM, True),
    ("n64_cam_invert_x", c64.ENH_CAM_INVERT_X, False),
    ("n64_cam_invert_y", c64.ENH_CAM_INVERT_Y, False),
    ("n64_cam_speed", c64.ENH_CAM_SPEED, 100),
    ("n64_fast_text", c64.ENH_FAST_TEXT, False),
    ("n64_no_shake", c64.ENH_NO_SHAKE, False),
    ("n64_no_lowhp_beep", c64.ENH_NO_LOWHP_BEEP, False),
    ("n64_skip_intro", c64.ENH_SKIP_INTRO, False),
    ("n64_no_navi_call", c64.ENH_NO_NAVI_CALL, False),
    ("n64_fast_chests", c64.ENH_FAST_CHESTS, False),
    ("n64_dpad_menus", c64.ENH_DPAD_MENUS, False),
    ("n64_fast_songs", c64.ENH_FAST_SONGS, False),
    ("n64_fast_transform", c64.ENH_FAST_TRANSFORM, False),
    ("n64_skip_area_intros", c64.ENH_SKIP_AREA_INTROS, False),
    ("n64_skip_cutscenes", c64.ENH_SKIP_CUTSCENES, False),
    ("n64_dpad_equip", c64.ENH_DPAD_EQUIP, False),
    ("n64_dpad_items", c64.ENH_DPAD_ITEMS, False),
    ("n64_full_detail_link", c64.ENH_FULL_DETAIL_LINK, False),
    ("n64_remember_save", c64.ENH_REMEMBER_SAVE, False),
    ("n64_autosave", c64.ENH_AUTOSAVE, False),
    ("n64_far_actors", c64.ENH_FAR_ACTORS, False),
    ("n64_fast_push", c64.ENH_FAST_PUSH, False),
    ("n64_inf_health", c64.ENH_INF_HEALTH, False),
    ("n64_inf_magic", c64.ENH_INF_MAGIC, False),
    ("n64_inf_ammo", c64.ENH_INF_AMMO, False),
    ("n64_inf_rupees", c64.ENH_INF_RUPEES, False),
    ("n64_all_tokens", c64.ENH_ALL_TOKENS, False),
    ("n64_inf_keys", c64.ENH_INF_KEYS, False),
    ("n64_mm_mask", c64.ENH_MM_MASK, 0),
    ("n64_link_size", c64.ENH_LINK_SIZE, 100),
    ("n64_music_volume", c64.ENH_MUSIC_VOL, 100),
    ("n64_sfx_volume", c64.ENH_SFX_VOL, 100),
)


def enhancement_values(settings=None) -> list:
    """(core id, value) for each switch, from the settings (bad values fall back to defaults).
    SPARK_PLAY_N64_FREECAM=0/1 overrides the free camera."""
    out = []
    for key, which, default in ENHANCEMENTS:
        value = settings.get(key, default) if settings is not None and hasattr(settings, "get") \
            else default
        if which == c64.ENH_FREECAM:
            env = os.environ.get("SPARK_PLAY_N64_FREECAM", "").strip().lower()
            if env in ("0", "1"):
                value = env == "1"
        try:
            value = int(value)
        except (TypeError, ValueError):
            value = int(default)
        out.append((which, value))
    return out


def volume_setting(settings, key: str = "n64_volume") -> int:
    """The volume setting as a percent, 0..100 (100 when it's missing or bad)."""
    try:
        v = int(settings.get(key, 100)) if hasattr(settings, "get") else 100
    except (TypeError, ValueError):
        v = 100
    return max(0, min(100, v))


def stick(x: float, y: float) -> Tuple[int, int]:
    """A stick or the arrow keys (-1..1 each way, up positive) as an N64 stick: its reach is a
    circle, so diagonals don't go further than straight lines."""
    m = math.hypot(x, y)
    if m > 1:
        x, y = x / m, y / m
    return round(x * c64.STICK_MAX), round(y * c64.STICK_MAX)


def place(ow: int, oh: int, wide: bool = False) -> Tuple[float, float, float, float]:
    """Where the 4:3 picture goes in an ow x oh window, in whole steps of 320x240 when that's
    close to filling it. wide: the picture is 4:3 pixels of a 16:9 view, drawn 16:9."""
    if wide:
        w = min(float(ow), oh * WIDE)
        h = w / WIDE
        return (ow - w) / 2, (oh - h) / 2, w, h
    k = min(ow / BASE_W, oh / BASE_H)
    if k >= 1 and k - int(k) < 0.08:
        k = int(k)
    w, h = BASE_W * k, BASE_H * k
    return (ow - w) / 2, (oh - h) / 2, w, h


def stretch_wide(rgb: bytes, w: int, h: int) -> bytes:
    """A w x h picture of 4:3 pixels as round(h * 16/9) columns wide (columns picked by position)."""
    nw = round(h * WIDE)
    idx = [min(w - 1, i * w // nw) for i in range(nw)]
    out = []
    for y in range(h):
        row = rgb[y * w * 3:(y + 1) * w * 3]
        out.append(b"".join([row[i * 3:i * 3 + 3] for i in idx]))
    return b"".join(out)


def save_file(rom: str, slot: int, ext: str) -> str:
    """The cartridge's save chip, next to the other systems' saves: Game.sra, Game.save2.fla"""
    return os.path.splitext(paths.save_path(rom, slot))[0] + ext


class Game:
    """An N64 game's window. playergc.Game is the same window for a GameCube game: what differs
    between the two is in the names just below and in the methods it overrides."""
    MAX_SIZE = (MAX_W, MAX_H)       # the biggest picture
    KEYS = KEYS
    PAD = pad64                     # the pad layout
    AUDIO_TARGET = AUDIO_TARGET
    VOLUME_SETTING, RUMBLE_SETTING = "n64_volume", RUMBLE_SETTING
    NO_GPU = "FAST GPU NOT AVAILABLE, USING ACCURATE"
    SAVE_FAILED = "SAVE NOT WRITTEN"

    def __init__(self, console: c64.Core64, rom_path: str, slot: int, settings, seed=None):
        """seed: the randomizer seed it's played with, and which of its worlds (rando/)."""
        S = sdl.lib()
        self.core, self.rom_path, self.slot, self.settings = console, rom_path, slot, settings
        self.save_as = seed[0].save_name(seed[1]) if seed else rom_path     # what its saves are called after
        self.name = seed[0].name if seed else paths.stem(rom_path)
        self.seed, self.session = seed, None    # the session: the seed being played (rando/play.py)
        self.save_file = self.save_path()
        self.save_due = 0.0
        self.next_game = None                   # what to play once this one closes: play's arguments
        self.load_saves()

        S.SDL_SetAppMetadata(APP_NAME.encode(), VERSION.encode(), APP_ID.encode())
        S.SDL_SetHint(b"SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR", b"1")
        if not S.SDL_Init(sdl.INIT_VIDEO | sdl.INIT_AUDIO | sdl.INIT_GAMEPAD):
            raise RuntimeError("SDL didn't start: " + sdl.error())
        tag = f"  ·  SAVE {slot}" if slot != 1 else ""
        self.title = f"{self.name}{tag}  —  {APP_NAME}"
        k = 2
        bounds = sdl.Rect()
        if S.SDL_GetDisplayUsableBounds(S.SDL_GetPrimaryDisplay(), C.byref(bounds)):
            k = max(1, min(3, int(min(bounds.w * 0.9 / BASE_W, bounds.h * 0.9 / BASE_H))))
        self.size = (BASE_W * k, BASE_H * k)
        self.rumble_level = 0.0                 # how hard the motor runs, 0-1 (console thread sets it)
        self.rumble_sent = (0, 0.0)             # what the gamepads were last told, and when
        self.wide = False                       # 16:9 on: the game took the hook
        self.read_settings()
        self.scale = 1                          # the render scale in use (fast GPU)
        self.scale_at = 0.0                     # when the window size last changed the scale
        self.shot_req = False                   # a screenshot asked for; the console thread takes it
        self.fps_log = float(os.environ.get("SPARK_PLAY_FPS_LOG") or 0)  # seconds between lines
        self.fps_mark, self.presented = (0.0, 0, 0), 0
        self.uncapped = bool(os.environ.get("SPARK_PLAY_UNCAPPED"))
        self.gpu = False
        self.window = self.gl = self.renderer = self.texture = None
        self.ovl = self.ovl_r = None
        self.ovl_size, self.ovl_key = (0, 0), None
        notice = ""
        if self.want == "fast":
            why = self.open_gpu()
            if why:
                notice = self.NO_GPU
                print(f"spark-play: the GPU renderer didn't start: {why}", file=sys.stderr)
        if not self.gpu:
            self.open_software()
        self.tex_size = (BASE_W, BASE_H)

        self.fps = console.frame_rate()
        spec = sdl.AudioSpec(sdl.AUDIO_S16LE, 2, c64.AUDIO_RATE)
        self.stream = S.SDL_OpenAudioDeviceStream(sdl.AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                                  C.byref(spec), None, None)
        if self.stream:
            S.SDL_ResumeAudioStreamDevice(self.stream)
        self.volume = volume_setting(settings, self.VOLUME_SETTING)
        self.set_gain()

        self.nintendo = bool(settings.get("nintendo_buttons", True)) \
            if hasattr(settings, "get") else True
        self.menu_pad = menu_pad(self.nintendo)
        self.layouts = self.PAD.load(settings, self.nintendo)   # "stick" and "camera" (pad64)
        self.labels = pad64.names(None, self.nintendo)       # follows the pad once one is in
        self.held = set()            # pad buttons and triggers down now, by pad64 name
        self.capture = None          # (N64 button, until): the BUTTONS page waits for a pad input
        self.pads = {}
        self.kb = 0
        self.arrows = set()
        self.walk = False            # shift held: the arrow keys push the stick halfway
        self.sticks = [0, 0, 0, 0]
        self.trig = [0, 0]           # how far the pad's triggers are down, 0-32767
        self.paused = self.ff = False
        self.rush = False               # a cutscene is being run through
        self.tab_ff = self.pad_ff = False   # fast forward: Tab held, or Back + RT (then RT alone)
        self.menu = menu64.Menu(self.menu_rows)
        self.state_slot = 1          # the menu's save state slot
        self.nav = (None, 0.0)       # the left stick's menu direction, and when it next repeats
        self.back_held = False       # the pad's Back button: Back + Start opens the menu
        self.enh_ok = False          # the game is one the OoT / MM switches know
        self.enh_refused = set()     # switches this build of the game doesn't have
        self.running = True
        self.cursor = sdl.Cursor()
        self.fullscreen = False
        self.reset_armed = 0.0
        self.stopped = None          # why the game stopped, once it has
        self.toast, self.toast_until, self.toast_bad = "", 0.0, False
        self.shown = 0               # frames run since the window opened
        if notice:
            self.say(notice, bad=True)
        self.freecam = False
        self.start()
        self.bits = self.PAD.bits(self.layout())
        # the core lock covers every call into the core and the save timer; the stage lock
        # covers the copy of the picture the console thread hands to the window
        self.core_lock = threading.RLock()
        self.stage_lock = threading.Lock()
        self.staged = C.create_string_buffer(self.MAX_SIZE[0] * self.MAX_SIZE[1] * 4)
        self.staged_size = (BASE_W, BASE_H)
        self.fresh = False           # a frame was staged since the last upload
        self.frame_ready = threading.Event()
        self.input = (0, (0, 0), (0, 0))
        self.menu_up = False         # the core says a menu is up (D-pad in menus on), last frame
        self.dpad_equip = False      # the core says the D-pad is the game's in play, last frame
        self.thread: Optional[threading.Thread] = None

    def save_path(self) -> Optional[str]:
        ext = self.core.save_ext
        return save_file(self.save_as, self.slot, ext) if ext else None

    def read_settings(self):
        """Before the window opens: what the settings ask of the core and the picture."""
        # the renderer asked for; what runs may differ (gpu says which)
        self.want = renderer_setting(self.settings)
        if self.want == "auto":
            self.want = auto_renderer(self.core)
        self.res = scale_setting(self.settings)      # "1".."4" or "window"
        self.msaa_want = msaa_setting(self.settings) # anti-aliasing asked for (fast GPU)
        self.msaa = 0                           # what the driver gave
        self.msaa_asked = 0                     # last asked of the core
        self.interp_want = interp_setting(self.settings) # 60 fps through in-between pictures (fast GPU)
        self.interp_asked = False               # last asked of the core
        self.rumble_on = rumble_setting(self.settings)   # a Rumble Pak in the controller
        self.core.set_rumble_pak(self.rumble_on)
        self.wide_want = widescreen_setting(self.settings)   # 16:9 asked for (fast GPU only)
        if self.wide_want and self.want == "fast":
            self.size = (round(self.size[1] * WIDE), self.size[1])

    def start(self):
        """Once the window is open, before the first frame."""
        self.native_key = None       # a translation being built for this game, until it's ready
        self.native_on = False       # translated code is running
        self.native_note = ""        # one line for the pause screen: what native code is doing
        self.native_check = 0.0
        self.setup_native()
        # the free camera and the other OoT / MM switches (no effect on other games or versions)
        self.freecam = self.apply_enhancements()
        self.open_seed()
        if os.environ.pop("SPARK_PLAY_FULLSCREEN", ""):     # come here from another game of a seed
            self.toggle_fullscreen()

    # ── the window: either SDL's renderer (the accurate path) or an OpenGL context the core draws
    # into (the fast GPU path) ──
    def open_software(self):
        S = sdl.lib()
        self.window = S.SDL_CreateWindow(self.title.encode(), self.size[0], self.size[1],
                                         sdl.WINDOW_RESIZABLE | sdl.WINDOW_HIGH_PIXEL_DENSITY)
        if not self.window:
            raise RuntimeError("couldn't open a window: " + sdl.error())
        S.SDL_SetWindowMinimumSize(self.window, BASE_W, BASE_H)
        self.renderer = S.SDL_CreateRenderer(self.window, None)
        if not self.renderer:
            raise RuntimeError("couldn't start drawing: " + sdl.error())
        S.SDL_SetRenderVSync(self.renderer, 0)
        S.SDL_SetRenderDrawBlendMode(self.renderer, sdl.BLENDMODE_BLEND)
        # One texture as big as the biggest picture; each frame fills its top left corner
        self.texture = S.SDL_CreateTexture(self.renderer, sdl.PIXELFORMAT_XRGB8888,
                                           sdl.TEXTUREACCESS_STREAMING, *self.MAX_SIZE)
        if not self.texture:
            raise RuntimeError("couldn't start drawing: " + sdl.error())
        S.SDL_SetTextureScaleMode(self.texture, sdl.SCALEMODE_LINEAR)

    def open_gpu(self) -> Optional[str]:
        """Opens the window with an OpenGL 3.3 core context and turns the core's GPU path on.
        Returns None when that worked, else why not (and leaves nothing open)."""
        S = sdl.lib()
        try:
            S.SDL_GL_SetAttribute(sdl.GL_CONTEXT_MAJOR_VERSION, 3)
            S.SDL_GL_SetAttribute(sdl.GL_CONTEXT_MINOR_VERSION, 3)
            S.SDL_GL_SetAttribute(sdl.GL_CONTEXT_PROFILE_MASK, sdl.GL_PROFILE_CORE)
            S.SDL_GL_SetAttribute(sdl.GL_DOUBLEBUFFER, 1)
            S.SDL_GL_SetAttribute(sdl.GL_DEPTH_SIZE, 0)
            self.window = S.SDL_CreateWindow(
                self.title.encode(), self.size[0], self.size[1],
                sdl.WINDOW_OPENGL | sdl.WINDOW_RESIZABLE | sdl.WINDOW_HIGH_PIXEL_DENSITY)
            if not self.window:
                return "no window: " + sdl.error()
            S.SDL_SetWindowMinimumSize(self.window, BASE_W, BASE_H)
            self.gl = S.SDL_GL_CreateContext(self.window)
            if not self.gl:
                return "no OpenGL 3.3 context: " + sdl.error()
            S.SDL_GL_SetSwapInterval(0)
            proc = C.cast(S.SDL_GL_GetProcAddress, C.c_void_p).value
            pw, ph = C.c_int(), C.c_int()
            S.SDL_GetWindowSizeInPixels(self.window, C.byref(pw), C.byref(ph))
            first = int(self.res) if self.res.isdigit() else self.auto_scale(ph.value)
            why = self.core.hle_enable(proc, first)
            if why:
                return why
            self.scale = first
            self.gpu_options(first=True)
            # the console thread owns the context from here on; check it can take it
            S.SDL_GL_MakeCurrent(self.window, None)
            ok = []
            t = threading.Thread(target=lambda: ok.append(self.gl_attach(True)))
            t.start()
            t.join()
            if not ok or not ok[0]:
                return "the context can't move to another thread: " + sdl.error()
            self.gpu = True
            return None
        except Exception as e:      # noqa: BLE001 - whatever goes wrong, the accurate path takes over
            return f"{type(e).__name__}: {e}"
        finally:
            if not self.gpu:
                self.close_gpu()

    def gl_attach(self, release: bool = False) -> bool:
        S = sdl.lib()
        ok = bool(S.SDL_GL_MakeCurrent(self.window, self.gl))
        if ok and release:
            S.SDL_GL_MakeCurrent(self.window, None)
        return ok

    def close_gpu(self):
        """Undoes open_gpu after a failure: the core's GPU state, the context and the window."""
        S = sdl.lib()
        if self.gl and self.window:
            S.SDL_GL_MakeCurrent(self.window, self.gl)
        try:
            self.core.hle_disable()
        except Exception:           # noqa: BLE001
            pass
        if self.gl:
            S.SDL_GL_DestroyContext(self.gl)
        if self.window:
            S.SDL_DestroyWindow(self.window)
        self.gl = self.window = None

    # ── saves ──
    def load_saves(self):
        if not self.save_file or not os.path.exists(self.save_file):
            return
        try:
            with open(self.save_file, "rb") as fh:
                data = fh.read()
        except OSError as e:
            raise RuntimeError(f"couldn't read the save ({e.strerror})")
        if not self.core.load_save(data):
            # Never run over a save the core can't read: playing on would overwrite it.
            raise RuntimeError(f"{self.save_file} is {len(data)} bytes, too small for this "
                               "cartridge's save chip")
        player.backup_save(self.save_file)

    def flush_save(self, force: bool = False):
        if self.save_file and self.save_due and (force or time.monotonic() >= self.save_due):
            data = self.core.save_data()
            if data:
                try:
                    paths.write_atomic(self.save_file, data)
                except OSError as e:
                    self.say(f"{self.SAVE_FAILED}: {e.strerror}", bad=True)
                    print(f"spark-play: couldn't write {self.save_file}: {e}", file=sys.stderr)
            self.save_due = 0.0

    def poll_save(self):
        if not self.save_due and self.core.save_dirty():
            self.save_due = time.monotonic() + SAVE_DELAY
        self.flush_save()

    # ── helpers ──
    def say(self, text: str, bad: bool = False, seconds: float = 0.0):
        self.toast, self.toast_until = text, time.monotonic() + (seconds or player.TOAST_SECONDS)
        self.toast_bad = bad

    # ── seeds (rando/) ──
    def resume_left(self, path: str):
        """If this game was left for another one of the seed, it goes on where it was."""
        try:
            with open(path, "rb") as fh:
                data = fh.read()
            # once only: the game's own save counts after this
            os.replace(path, path + ".old")
        except FileNotFoundError:
            return
        except OSError as e:
            print(f"spark-play: couldn't read {path}: {e}", file=sys.stderr)
            return
        if self.use_state(data):
            self.say("BACK WHERE YOU LEFT")
        else:
            self.say("COULDN'T GO ON WHERE YOU LEFT: USING YOUR LAST SAVE", True, 8.0)

    def leave(self, game, path: str, done=lambda: None):
        """Closes this game to play another one, keeping this one's state for when it's gone back to.
        done(): once it's sure."""
        with self.core_lock:
            data = self.core.state_data() if self.core.in_play() else None
        if data:
            try:
                paths.write_atomic(path, data)
            except OSError as e:
                self.say(f"NOT SWITCHED: {e.strerror}".upper(), True)
                return menu64.RESUME
        done()
        self.next_game = game
        self.running = False
        return None

    def open_seed(self):
        if self.seed:
            seed, n = self.seed
            self.session = rando_play.Session.open(seed, n, self.slot, self.core, self.version(),
                                                   roms=lambda g: rando_start.own_copy(g, self.settings))

    def version(self):
        """Which version of the game it is: its code and revision."""
        return c64.header(self.rom_path)[1:3]

    def run_seed(self):
        if not self.session:
            return
        if self.shown == RESUME_FRAMES:
            seed, n = self.seed
            self.resume_left(seed.left_file(n, self.slot))
        for line in self.session.frame():
            self.say(line.upper(), seconds=FOUND_SECONDS)

    def go_to_world(self, i: int, d: int):
        """Goes on with another game of the seed."""
        if d != 0:
            return None
        seed, n = self.seed
        game = seed.worlds[i].game
        if not os.path.exists(seed.file):
            self.say(f"{os.path.basename(seed.file)} ISN'T THERE ANY MORE".upper(), True)
            return menu64.RESUME
        if not rando_start.own_copy(game, self.settings):
            self.say(f"{seeds.GAMES[game]} isn't among your games".upper(), True)
            return menu64.RESUME

        def done():
            try:
                rando_net.remember(seed, self.slot, world=str(i + 1))      # the library goes on there too
            except OSError:
                pass
        return self.leave([seed.file, "--world", str(i + 1)], seed.left_file(n, self.slot), done)

    def seed_rows(self):
        R = menu64.Row
        if not self.session:
            return []
        seed, n = self.seed
        rows = [R("SEED", heading=True),
                *(R(f"GO TO {seeds.GAMES[seed.worlds[i].game].upper()}", change=lambda d, i=i: self.go_to_world(i, d))
                  for i in seed.others(n) if seed.file and rando_start.can_play(seed.worlds[i].game)),
                *track64.rows(seed, n, self.session.found, self.session.hints)]
        guest = self.session.guest
        if guest:
            rows += [R("WITH THE OTHERS", lambda: guest.state),
                     R("HERE", lambda: ", ".join(guest.here).upper() or "JUST YOU")]
        return rows

    # ── native code (native64.py): the game's own CPU code, translated on this machine ──
    def setup_native(self):
        """At launch: use a cached translation, or start building one and play in the
        interpreter meanwhile. Anything that goes wrong leaves the interpreter running."""
        what, key, detail = native64.state(self.rom_path, self.settings)
        if what == "ready":
            self.load_native(key, detail)
        elif what == "build":
            if native64.start_build(os.path.abspath(self.rom_path), key):
                self.native_key = key
                self.native_note = "NATIVE CODE: BUILDING"
                self.say("BUILDING NATIVE CODE (ONCE)", seconds=5.0)
            else:
                self.native_note = "NATIVE CODE: OFF"
        elif what == "building":
            self.native_key = key
            self.native_note = "NATIVE CODE: BUILDING"
            self.say("BUILDING NATIVE CODE (ONCE)", seconds=5.0)
        elif what in ("failed", "no"):
            self.native_note = "NATIVE CODE: OFF"
            print(f"spark-play: native code is off: {detail}", file=sys.stderr)

    def load_native(self, key: str, path: str) -> bool:
        """Loads the cached translation into the core. Called before the first frame, or between
        frames with the core lock held."""
        why = self.core.rec_load(path)
        if why:
            print(f"spark-play: native code didn't load: {why}", file=sys.stderr)
            native64.forget(key)
            native64.record_failure(key, "the translation didn't load: " + why)
            self.native_note = "NATIVE CODE: OFF"
            return False
        native64.touch(key)
        self.native_on = True
        self.native_note = "NATIVE CODE: ON"
        return True

    def poll_native(self):
        """While a build runs: look for it to finish, about every two seconds. When it has, the
        translation is loaded into the running game, between frames. Called with the core lock
        held."""
        now = time.monotonic()
        if not self.native_key or now < self.native_check:
            return
        self.native_check = now + 2.0
        key = self.native_key
        path = native64.so_path(key)
        if os.path.isfile(path):
            self.native_key = None
            if self.load_native(key, path):
                self.say("NATIVE CODE ON", seconds=4.0)
        elif not native64.building(key):
            self.native_key = None
            why = native64.failure(key) or "the build stopped"
            self.native_note = "NATIVE CODE: OFF"
            print(f"spark-play: native code build failed: {why}", file=sys.stderr)

    def apply_enhancements(self) -> bool:
        """Hands the settings' switches to the core; True when the free camera is on (the
        right stick then turns the camera instead of pressing the C buttons). Called before
        the first frame, or with the core lock held."""
        freecam = False
        self.enh_refused = set()
        self.load_mm_masks()
        for which, value in enhancement_values(self.settings):
            took = self.core.set_enhancement(which, value)
            if not took and which == c64.ENH_MM_MASK and value:
                took = self.core.set_enhancement(which, 0)   # that mask isn't here now: none
            if not took:
                self.enh_refused.add(which)
            if which == c64.ENH_FREECAM:
                freecam = took and bool(value)
                self.enh_ok = took
        return freecam

    def load_mm_masks(self) -> None:
        """Majora's Mask's masks for Ocarina of Time, out of the player's Majora's Mask ROM (see
        mm_rom_path). Read once; self.mm_masks is a bit per mask that can be drawn, 0 without
        that ROM."""
        if getattr(self, "mm_masks", None) is not None:
            return
        self.mm_masks = 0
        path = c64.mm_rom_path(self.settings)
        if not path:
            return
        if not self.core.set_enhancement(c64.ENH_MM_MASK, 0):
            return                               # not Ocarina of Time: no need to read it
        try:
            with open(path, "rb") as fh:
                data = fh.read(64 << 20)
        except OSError:
            return
        self.mm_masks = self.core.set_mm_rom(data)

    def mm_mask_options(self) -> tuple:
        """0 (none), the Bunny Hood (it isn't drawn) and the mask numbers that can be drawn."""
        drawn = {i + 1 for i in range(24) if (self.mm_masks or 0) >> i & 1}
        return (0,) + tuple(sorted(drawn | {c64.MM_MASK_BUNNY}))

    def want_wide(self) -> bool:
        """Tells the core what 16:9 should be; True when it is on (the game has to be one it knows)."""
        return self.core.widescreen(self.wide_want)

    def toggle_wide(self):
        """F8: 16:9 on or off (fast GPU; OoT and MM, the versions in core/n64/rec.c WS)."""
        if not self.gpu:
            self.say("16:9 NEEDS THE FAST GPU", bad=True)
            return
        self.wide_want = not self.wide_want
        store_widescreen(self.wide_want)
        with self.core_lock:
            self.wide = self.want_wide()
        if self.wide_want and not self.wide:
            self.say("16:9 NOT AVAILABLE FOR THIS GAME", bad=True)
        else:
            self.say("16:9 ON" if self.wide else "16:9 OFF")

    def output_size(self) -> Tuple[int, int]:
        ow, oh = C.c_int(), C.c_int()
        if self.gpu:
            sdl.lib().SDL_GetWindowSizeInPixels(self.window, C.byref(ow), C.byref(oh))
        else:
            sdl.lib().SDL_GetRenderOutputSize(self.renderer, C.byref(ow), C.byref(oh))
        return ow.value, oh.value

    def screenshot(self):
        if not self.shown:
            self.say("NOTHING TO SCREENSHOT YET", bad=True)
            return
        if self.gpu:            # the context is the console thread's: it takes the picture
            self.shot_req = True
            return
        self.save_shot(*self.staged_rgb())

    def staged_rgb(self):
        with self.stage_lock:
            w, h = self.staged_size
            px = self.staged.raw[:w * h * 4]
        rgb = bytearray(w * h * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = px[2::4], px[1::4], px[0::4]
        return bytes(rgb), w, h

    def take_shot(self):
        """On the console thread, core lock held: the GPU's picture at the render scale, else
        the console's own copy."""
        got = self.core.hle_read_scan(self.scale)
        if got:
            px, w, h = got
            rgb = bytearray(w * h * 3)
            rgb[0::3], rgb[1::3], rgb[2::3] = px[0::4], px[1::4], px[2::4]
            rgb, w = (stretch_wide(bytes(rgb), w, h), round(h * WIDE)) if self.wide else (bytes(rgb), w)
            self.save_shot(bytes(rgb), w, h)
        else:
            self.save_shot(*self.staged_rgb())

    def save_shot(self, rgb: bytes, w: int, h: int):
        name = f"{self.name} {time.strftime('%Y-%m-%d %H-%M-%S')}.png"
        try:
            os.makedirs(paths.SCREENSHOTS, exist_ok=True)
            paths.write_atomic(os.path.join(paths.SCREENSHOTS, name),
                               player.png_bytes(rgb, w, h))
            self.say("SCREENSHOT SAVED")
        except OSError as e:
            self.say(f"SCREENSHOT NOT SAVED: {e.strerror}", bad=True)

    def reset(self):
        with self.core_lock:
            self.flush_save(force=bool(self.save_due))
            self.core.reset()
            self.stopped = None
        self.say("RESET")

    def save_state(self, n: int):
        with self.core_lock:
            data = self.core.state_data()
        if not data:
            self.say(f"STATE {n} NOT SAVED", bad=True)
            return
        try:
            paths.write_atomic(paths.state_path(self.save_as, self.slot, n), data)
            self.say(f"STATE {n} SAVED")
        except OSError as e:
            self.say(f"STATE {n} NOT SAVED: {e.strerror}".upper(), bad=True)

    def load_state(self, n: int):
        try:
            with open(paths.state_path(self.save_as, self.slot, n), "rb") as fh:
                data = fh.read()
        except OSError:
            self.say(f"NO STATE IN SLOT {n}", bad=True)
            return False
        ok = self.use_state(data)
        if ok:
            self.say(f"STATE {n} LOADED")
        else:
            self.say(f"STATE {n} IS FROM ANOTHER VERSION OR GAME", bad=True)
        return ok

    def use_state(self, data: bytes) -> bool:
        with self.core_lock:
            ok = self.core.load_state(data)
            if ok:
                self.stopped = None
                # the free camera starts over in the loaded scene, behind Link
                if self.freecam:
                    self.core.set_enhancement(c64.ENH_FREECAM, 0)
                    self.core.set_enhancement(c64.ENH_FREECAM, 1)
                # the save chip went back with the state: the save file follows, as on the
                # other systems
                self.save_due = time.monotonic() + SAVE_DELAY
        return ok

    # ── the pause menu (menu64) ──
    def let_go(self):
        """Forget the keys held down: their releases may never arrive."""
        self.kb = 0
        self.arrows.clear()

    def set_paused(self, on: bool):
        if on and not self.paused:
            with self.core_lock:     # the console thread reads the menu to draw it
                self.menu.open()
            self.nav = (None, 0.0)
        self.paused = on
        if not on:
            # buttons let go while the menu had them never reached the game
            self.let_go()
            self.held.clear()
            self.capture = None
            self.reset_armed = 0.0

    def menu_command(self, cmd: str):
        with self.core_lock:         # as above; a row's change may take it too (it is an RLock)
            got = self.menu.press(cmd)
        if got == menu64.RESUME:
            self.set_paused(False)

    def stick_nav(self):
        """The left stick moves through the menu: a step when pushed, then repeats if held."""
        if self.capture:
            if time.monotonic() > self.capture[1]:
                self.capture = None
                self.say("NOTHING CHANGED")
            return
        lx, ly = self.sticks[0], self.sticks[1]
        far = 0.6 * 32767
        d = None
        if max(abs(lx), abs(ly)) > far:
            if abs(ly) >= abs(lx):
                d = "up" if ly < 0 else "down"
            else:
                d = "left" if lx < 0 else "right"
        now = time.monotonic()
        if d != self.nav[0]:
            self.nav = (d, now + NAV_FIRST)
            if d:
                self.menu_command(d)
        elif d and now >= self.nav[1]:
            self.nav = (d, now + NAV_REPEAT)
            self.menu_command(d)

    def menu_view(self, ow: int, oh: int):
        """What the pause screen shows (None when it isn't up), as plain values: the GPU path
        draws it again only when this changes."""
        if not self.paused:
            return None
        page = self.menu.page
        if page == menu64.CONTROLS:
            return page, (), tuple(self.help_lines()), self.menu.hint()
        hint = "PRESS ANY PAD BUTTON   ESC CANCEL" if self.capture \
            else self.menu.hint()
        return page, tuple(self.menu.view(menu64.fit_rows(ow, oh))), (), hint

    def draw_ui(self, r, ow: int, oh: int, toast: str, bad: bool, view):
        if view:
            page, rows, lines, hint = view
            menu64.draw(r, ow, oh, page, list(rows), list(lines), hint)
        player.draw_ui(r, ow, oh, False, (self.ff or self.rush) and not self.paused, toast, bad, [])

    def switch_value(self, key: str):
        for k, _which, default in ENHANCEMENTS:
            if k == key:
                value = self.settings.get(key, default) if hasattr(self.settings, "get") else default
                try:
                    return int(value)
                except (TypeError, ValueError):
                    return int(default)
        raise KeyError(key)

    def keep(self, key: str, value) -> None:
        """A setting changed in the menu: into this game's settings and the settings file."""
        if isinstance(self.settings, dict):
            self.settings[key] = value
        try:
            paths.update_settings({key: value})
        except OSError as e:
            self.say(f"SETTING NOT SAVED: {e.strerror}".upper(), bad=True)

    def has_switch(self, key: str) -> bool:
        """The switch works on this game and build (the menu leaves out the ones that don't)."""
        return self.enh_ok and next(w for k, w, _d in ENHANCEMENTS if k == key) not in self.enh_refused

    def set_switch(self, key: str, value) -> None:
        """One of the OoT / MM switches, from the next frame."""
        which = next(w for k, w, _d in ENHANCEMENTS if k == key)
        self.keep(key, value)
        with self.core_lock:
            self.core.set_enhancement(which, int(value))

    def set_gain(self) -> None:
        """The master volume onto the audio stream (squared, so the steps sound even)."""
        S = sdl.lib()
        if self.stream and hasattr(S, "SDL_SetAudioStreamGain"):
            S.SDL_SetAudioStreamGain(self.stream, (self.volume / 100.0) ** 2)

    def set_volume(self, v: int) -> None:
        self.volume = max(0, min(100, int(v)))
        self.keep(self.VOLUME_SETTING, self.volume)
        self.set_gain()

    def set_freecam(self, on: bool) -> None:
        self.set_switch("n64_freecam", bool(on))
        self.freecam = bool(on)
        self.bits = self.PAD.bits(self.layout())
        self.held.clear()

    # ── the pad layout (pad64) and the BUTTONS page ──
    def layout_key(self) -> str:
        return "camera" if self.freecam else "stick"

    def layout(self) -> dict:
        return self.layouts[self.layout_key()]

    def store_layout(self, default: bool = False) -> None:
        """The layout in use changed: read input with it, and keep it (or drop it from the
        settings file when it is back to the default)."""
        key = self.layout_key()
        self.bits = self.PAD.bits(self.layout())
        saved = self.settings.get(self.PAD.SETTING) if hasattr(self.settings, "get") else None
        saved = dict(saved) if isinstance(saved, dict) else {}
        if default:
            saved.pop(key, None)
        else:
            saved[key] = {n: list(v) for n, v in self.layout().items()}
        self.keep(self.PAD.SETTING, saved)

    def end_capture(self, src: Optional[str]) -> None:
        """The pad input the BUTTONS page waited for (None: cancelled)."""
        name, self.capture = self.capture[0], None
        if src is None:
            self.say("NOTHING CHANGED")
            return
        why = self.PAD.bind(self.layout(), name, src, self.layout_key())
        if why:
            self.say(why, bad=True)
            return
        self.store_layout()
        self.say(f"{name}: {pad64.describe(self.layout()[name], self.labels)}")

    def button_row(self, name: str, d: int):
        if d == 0:
            self.capture = (name, time.monotonic() + CAPTURE_SECONDS)
        elif d < 0:
            why = self.PAD.remove_last(self.layout(), name)
            if why:
                self.say(why, bad=True)
            else:
                self.store_layout()
                self.say(f"{name}: {pad64.describe(self.layout()[name], self.labels)}")
        return None

    def reset_layout(self, d: int):
        if d == 0:
            key = self.layout_key()
            self.layouts[key] = self.PAD.default(key, self.nintendo)
            self.store_layout(default=True)
            self.say("BUTTONS BACK TO DEFAULT")
        return None

    def button_value(self, name: str) -> str:
        if self.capture and self.capture[0] == name:
            return "PRESS A BUTTON"
        return pad64.describe(self.layout()[name], self.labels)

    def buttons_heading(self) -> str:
        return "FREE CAMERA ON" if self.freecam else "RIGHT STICK: C BUTTONS"

    def buttons_page(self) -> menu64.Page:
        def rows():
            R = menu64.Row
            out = [R(self.buttons_heading(), heading=True)]
            out += [R(name, lambda n=name: self.button_value(n),
                      lambda d, n=name: self.button_row(n, d)) for name, _bit in self.PAD.BUTTONS]
            out += [R("", heading=True), R("RESET TO DEFAULT", change=self.reset_layout)]
            return out
        return menu64.Page("BUTTONS", rows, "ENTER/A SET   LEFT REMOVE   ESC/B BACK")

    def set_res(self, value: str) -> None:
        self.res = value
        try:
            store_scale(value)
        except OSError as e:
            self.say(f"SETTING NOT SAVED: {e.strerror}".upper(), bad=True)

    def set_msaa(self, value: int) -> None:
        """Between frames: the console thread takes it up in apply_scale."""
        self.msaa_want = value
        try:
            store_msaa(value)
        except OSError as e:
            self.say(f"SETTING NOT SAVED: {e.strerror}".upper(), bad=True)

    def set_interp(self, on: bool) -> None:
        """Between frames: the console thread takes it up in apply_scale."""
        self.interp_want = bool(on)
        try:
            paths.update_settings({INTERP_SETTING: self.interp_want})
        except OSError as e:
            self.say(f"SETTING NOT SAVED: {e.strerror}".upper(), bad=True)

    def msaa_name(self) -> str:
        if not self.msaa_want:
            return "OFF"
        name = f"{self.msaa_want}X"
        if self.gpu and self.scale < 2:
            name += " (OFF AT 1X)"
        elif self.gpu and self.msaa != self.msaa_want:
            name += f" ({self.msaa}X)" if self.msaa else " (NOT ON THIS GPU)"
        return name

    def renderer_value(self) -> str:
        cur = "fast" if self.gpu else "accurate"
        if self.want != cur:
            return RENDERER_NAMES[self.want] + " NEXT LAUNCH"
        return RENDERER_NAMES[cur]

    def menu_reset(self, d: int):
        if d != 0:
            return None
        now = time.monotonic()
        if now < self.reset_armed:
            self.reset_armed = 0.0
            self.reset()
            return menu64.RESUME
        self.reset_armed = now + 3.0
        return None

    def menu_load(self, d: int):
        if d:
            self.state_slot = 1 + (self.state_slot - 1 + d) % 4
            return None
        return menu64.RESUME if self.load_state(self.state_slot) else None

    def menu_save(self, d: int):
        if d:
            self.state_slot = 1 + (self.state_slot - 1 + d) % 4
            return None
        self.save_state(self.state_slot)
        return None

    def menu_quit(self, d: int):
        if d == 0:
            self.running = False
        return None

    def menu_rows(self):
        """The rows, built each time the menu opens: what applies depends on the game, the
        renderer and the switches."""
        R, on_off = menu64.Row, menu64.on_off
        sw = self.switch_value
        rows = [R("RESUME", change=lambda d: menu64.RESUME if d == 0 else None), *self.seed_rows()]
        if self.enh_ok:
            fc = lambda: self.freecam
            rows += [
                R("CAMERA", heading=True),
                R("FREE CAMERA (RIGHT STICK)", lambda: on_off(self.freecam),
                  menu64.toggle(fc, self.set_freecam)),
                R("CAMERA SPEED", lambda: f"{sw('n64_cam_speed')}%",
                  menu64.choose(CAM_SPEEDS, lambda: sw("n64_cam_speed"),
                                lambda v: self.set_switch("n64_cam_speed", v)),
                  steps=True, live=fc),
            ]
            for key, label in (("n64_cam_invert_x", "INVERT LEFT/RIGHT"),
                               ("n64_cam_invert_y", "INVERT UP/DOWN")):
                rows.append(R(label, lambda k=key: on_off(sw(k)),
                              menu64.toggle(lambda k=key: bool(sw(k)),
                                            lambda v, k=key: self.set_switch(k, bool(v))),
                              live=fc))
            rows.append(R("PLAY", heading=True))
            ts = lambda: sw("n64_fast_text")
            rows.append(R("TEXT SPEED", lambda: TEXT_SPEEDS.get(ts(), f"{ts() + 1}X"),
                          menu64.choose(tuple(TEXT_SPEEDS), ts,
                                        lambda v: self.set_switch("n64_fast_text", v)),
                          steps=True))
            for key, label in (("n64_fast_chests", "FAST CHESTS"),
                               ("n64_fast_songs", "FAST SONGS"),
                               ("n64_fast_transform", "FAST MASK CHANGES (MM)"),
                               ("n64_fast_push", "FAST BLOCK PUSH"),
                               ("n64_skip_area_intros", "SKIP AREA INTROS"),
                               ("n64_skip_cutscenes", "START SKIPS CUTSCENES"),
                               ("n64_no_shake", "NO CAMERA SHAKE"),
                               ("n64_no_lowhp_beep", "NO LOW-HEALTH BEEP"),
                               ("n64_no_navi_call", "NO NAVI/TATL CALL"),
                               ("n64_skip_intro", "SKIP THE INTRO"),
                               ("n64_remember_save", "START WHERE SAVED (OOT)"),
                               ("n64_autosave", "AUTOSAVE"),
                               ("n64_dpad_menus", "D-PAD IN MENUS"),
                               ("n64_dpad_equip", "D-PAD BOOTS & TUNICS (OOT)"),
                               ("n64_dpad_items", "D-PAD MASKS & OCARINA (MM)")):
                if self.has_switch(key):
                    rows.append(R(label, lambda k=key: on_off(sw(k)),
                                  menu64.toggle(lambda k=key: bool(sw(k)),
                                                lambda v, k=key: self.set_switch(k, bool(v)))))
            cheats = [(k, l) for k, l in (("n64_inf_health", "INFINITE HEALTH"),
                                          ("n64_inf_magic", "INFINITE MAGIC"),
                                          ("n64_inf_ammo", "INFINITE AMMO"),
                                          ("n64_inf_rupees", "INFINITE RUPEES"),
                                          ("n64_inf_keys", "INFINITE SMALL KEYS"),
                                          ("n64_all_tokens", "ALL SKULLTULA TOKENS")) if self.has_switch(k)]
            if cheats:
                rows.append(R("CHEATS", heading=True))
            for key, label in cheats:
                rows.append(R(label, lambda k=key: on_off(sw(k)),
                              menu64.toggle(lambda k=key: bool(sw(k)),
                                            lambda v, k=key: self.set_switch(k, bool(v)))))
            looks = [k for k in ("n64_mm_mask", "n64_link_size") if self.has_switch(k)]
            if looks and not cheats:
                rows.append(R("CHEATS", heading=True))
            if "n64_mm_mask" in looks:
                # without the MM ROM there is still the Bunny Hood: it isn't drawn
                mask = lambda: sw("n64_mm_mask")
                # short, to fit the row: "FIERCE DEITY'S", not "FIERCE DEITY'S MASK"
                short = lambda m: c64.MM_MASK_NAMES[m - 1].upper().removesuffix(" MASK")
                rows.append(R("MM MASK",
                              lambda: short(mask()) if mask() else "NONE",
                              menu64.choose(self.mm_mask_options(), mask,
                                            lambda v: self.set_switch("n64_mm_mask", v), wrap=True),
                              steps=True))
            if "n64_link_size" in looks:
                rows.append(R("LINK'S SIZE", lambda: f"{sw('n64_link_size')}%",
                              menu64.choose(c64.LINK_SIZES, lambda: sw("n64_link_size"),
                                            lambda v: self.set_switch("n64_link_size", v)),
                              steps=True))
        rows.append(R("SOUND", heading=True))
        rows.append(R("VOLUME", lambda: f"{self.volume}%",
                      menu64.choose(VOLUMES, lambda: self.volume, self.set_volume), steps=True))
        for key, label in (("n64_music_volume", "MUSIC"), ("n64_sfx_volume", "EFFECTS")):
            if self.has_switch(key):
                rows.append(R(label, lambda k=key: f"{sw(k)}%",
                              menu64.choose(VOLUMES, lambda k=key: sw(k),
                                            lambda v, k=key: self.set_switch(k, v)),
                              steps=True))
        rows.append(R("PICTURE", heading=True))
        if self.gpu:
            rows.append(R("RESOLUTION", lambda: self.res_name() + (
                f" ({self.scale}X)" if self.res == "window" else ""),
                menu64.choose(SCALES, lambda: self.res, self.set_res, wrap=True), steps=True))
            rows.append(R("ANTI-ALIASING", self.msaa_name,
                          menu64.choose(MSAAS, lambda: self.msaa_want, self.set_msaa, wrap=True),
                          steps=True))
            rows.append(R("60 FPS", lambda: on_off(self.interp_want),
                          menu64.toggle(lambda: self.interp_want, self.set_interp)))
            rows.append(R("16:9", lambda: on_off(self.wide),
                          lambda d: self.toggle_wide() if d == 0 or (d > 0) != self.wide_want
                          else None))
        rows.append(R("RENDERER", self.renderer_value, lambda d: self.cycle_renderer()))
        for key, label in (("n64_full_detail_link", "FULL-DETAIL LINK (OOT)"),
                           ("n64_far_actors", "FAR ACTORS")):
            if self.has_switch(key):
                rows.append(R(label, lambda k=key: on_off(sw(k)),
                              menu64.toggle(lambda k=key: bool(sw(k)),
                                            lambda v, k=key: self.set_switch(k, bool(v)))))
        return rows + self.last_rows()

    def last_rows(self):
        """The end of the pause menu: what every game has."""
        R, on_off = menu64.Row, menu64.on_off
        rows = []
        rows.append(R("FULL SCREEN", lambda: on_off(self.fullscreen),
                      menu64.toggle(lambda: self.fullscreen,
                                    lambda v: self.toggle_fullscreen() if v != self.fullscreen
                                    else None)))
        rows += [
            R("GAME", heading=True),
            R("SAVE STATE", lambda: f"SLOT {self.state_slot}", self.menu_save, steps=True),
            R("LOAD STATE", lambda: f"SLOT {self.state_slot}", self.menu_load, steps=True),
            R("SCREENSHOT", change=lambda d: self.screenshot() if d == 0 else None),
            R("BUTTONS", change=lambda d: self.buttons_page() if d == 0 else None),
            R("RUMBLE", lambda: on_off(self.rumble_on),
              menu64.toggle(lambda: self.rumble_on, self.set_rumble)),
            R("CONTROLS", change=lambda d: menu64.CONTROLS if d == 0 else None),
            R("RESET", lambda: "PRESS AGAIN" if time.monotonic() < self.reset_armed else "",
              self.menu_reset),
            R("QUIT", change=self.menu_quit),
        ]
        return rows

    # ── input ──
    def hotkey(self, name: Optional[str], mod: int) -> bool:
        if name in ("escape", "p"):
            self.set_paused(not self.paused)
            return True
        if name and name.startswith("f") and name[1:].isdigit():
            n = int(name[1:])
            if 1 <= n <= 4:
                (self.save_state if mod & sdl.KMOD_SHIFT else self.load_state)(n)
            elif n == 11:
                self.toggle_fullscreen()
            elif n == 12:
                self.screenshot()
            elif n == 9:
                self.cycle_renderer()
            elif n == 10:
                self.cycle_scale()
            elif n == 8:
                self.toggle_wide()
            else:
                return False
            return True
        if name == "return" and mod & sdl.KMOD_ALT:
            self.toggle_fullscreen()
            return True
        if name == "r" and mod & sdl.KMOD_CTRL:
            now = time.monotonic()
            if now < self.reset_armed:
                self.reset_armed = 0.0
                self.reset()
            else:
                self.reset_armed = now + 2.0
                self.say("PRESS CTRL+R AGAIN TO RESET", bad=True)
            return True
        return False

    def cycle_renderer(self):
        """F9: the other renderer, from the next launch (the window is made for one of them)."""
        self.want = "accurate" if self.want == "fast" else "fast"
        try:
            store_renderer(self.want)
        except OSError as e:
            self.say(f"SETTING NOT SAVED: {e.strerror}".upper(), bad=True)
            return
        if self.want == "fast":
            self.say("FAST GPU (EXPERIMENTAL) NEXT LAUNCH")
        else:
            self.say("ACCURATE RENDERER NEXT LAUNCH")

    def cycle_scale(self):
        """F10: the next render size (fast GPU), taken up between frames."""
        if not self.gpu:
            self.say("RESOLUTION NEEDS THE FAST GPU", bad=True)
            return
        self.set_res(SCALES[(SCALES.index(self.res) + 1) % len(SCALES)])
        self.say("RESOLUTION " + self.res_name())

    def res_name(self) -> str:
        return "WINDOW" if self.res == "window" else self.res + "X"

    def auto_scale(self, oh: int) -> int:
        """The render scale for a window oh pixels tall."""
        return window_scale(oh)

    def gpu_options(self, first: bool = False):
        """The GPU renderer's other settings, handed to the core when they change."""
        if first or self.msaa_want != self.msaa_asked:
            self.msaa_asked = self.msaa_want
            self.msaa = max(0, self.core.hle_msaa(self.msaa_want))
        # fast forward shows 1 frame in 3, a cutscene run through far fewer: no in-betweens
        interp = self.interp_want and not getattr(self, "ff", False) and not getattr(self, "rush", False)
        if first or interp != self.interp_asked:
            self.interp_asked = interp
            self.core.hle_interp(interp)
        if first:
            self.wide = self.want_wide()

    def apply_scale(self):
        """Console thread, core lock held, between frames."""
        self.gpu_options()
        want = int(self.res) if self.res.isdigit() else self.auto_scale(self.output_size()[1])
        if self.res == "window":        # follow the window, but not while it is being dragged
            if want == self.scale:
                self.scale_at = 0.0
                return
            now = time.monotonic()
            if not self.scale_at:
                self.scale_at = now
            if now - self.scale_at < 1.0:
                return
            self.scale_at = 0.0
        if want != self.scale:
            got = self.core.hle_scale(want)
            if got > 0:
                self.scale = got

    def help_lines(self):
        cur = RENDERER_NAMES["fast" if self.gpu else "accurate"]
        line = f"{'F9':<11}RENDERER {cur}"
        if (self.want == "fast") != self.gpu:
            line += f" > {RENDERER_NAMES[self.want]}"
        out = list(HELP)
        at = out.index("F12        SCREENSHOT") + 1
        out.insert(at, line)
        if self.gpu:
            now = f" ({self.scale}X)" if self.res == "window" else ""
            out.insert(at + 1, f"{'F10':<11}RESOLUTION {self.res_name()}{now}")
            out.insert(at + 2, f"{'F8':<11}16:9 {'ON' if self.wide else 'OFF'}")
        lb = self.labels
        out += ["", f"PAD MENU: GUIDE OR {lb['back']}+{lb['start']}",
                f"FAST FORWARD: HOLD {lb['back']}+{lb['rt']}",
                "RIGHT STICK " + ("CAMERA" if self.freecam else "C BUTTONS"),
                "PAD BUTTONS: MENU > BUTTONS"]
        if self.native_note:
            out.append("")
            out.append(self.native_note.upper())
        return out

    def toggle_fullscreen(self):
        self.fullscreen = not self.fullscreen
        sdl.lib().SDL_SetWindowFullscreen(self.window, self.fullscreen)

    def events(self):
        S = sdl.lib()
        self.cursor.rest()
        ev = sdl.Event()
        while S.SDL_PollEvent(C.byref(ev)):
            t = ev.type
            self.cursor.event(t)
            if t in (sdl.EVENT_QUIT, sdl.EVENT_WINDOW_CLOSE_REQUESTED):
                self.running = False
            elif t == sdl.EVENT_WINDOW_FOCUS_LOST:
                self.let_go()
                self.walk = False
                self.tab_ff = self.pad_ff = self.ff = False
            elif t in (sdl.EVENT_KEY_DOWN, sdl.EVENT_KEY_UP):
                down = t == sdl.EVENT_KEY_DOWN
                code, mod, repeat = ev.u32(24), ev.u16(32), ev.u8(37)
                name = sdl.SC_NAME.get(code)
                if name == "tab":
                    self.tab_ff = down
                    self.ff = self.tab_ff or self.pad_ff
                    continue
                if name in ("lshift", "rshift"):
                    self.walk = down
                    continue
                if self.capture:
                    if down and not repeat and MENU_KEYS.get(name) == "back":
                        self.end_capture(None)
                    continue
                if self.paused and name in MENU_KEYS and not mod & (sdl.KMOD_CTRL | sdl.KMOD_ALT):
                    what = MENU_KEYS[name]
                    # only the arrows repeat: a held Esc mustn't close the menu it opened
                    if down and (not repeat or what in ("up", "down", "left", "right")):
                        self.menu_command(what)
                    continue
                if down and not repeat and self.hotkey(name, mod):
                    continue
                if mod & (sdl.KMOD_CTRL | sdl.KMOD_ALT):
                    continue
                if name in ARROWS:
                    (self.arrows.add if down else self.arrows.discard)(name)
                self.other_key(name, down)
                bit = self.KEYS.get(name, 0)
                if bit:
                    self.kb = (self.kb | bit) if down else (self.kb & ~bit)
            elif t == sdl.EVENT_GAMEPAD_ADDED:
                jid = ev.u32(16)
                if jid not in self.pads:
                    h = S.SDL_OpenGamepad(jid)
                    if h:
                        self.pads[jid] = h
                        self.labels = pad_names(h, self.nintendo)
                        name = (S.SDL_GetGamepadName(h) or b"CONTROLLER").decode("utf-8",
                                                                                 "replace")
                        self.say(f"{name[:28].upper()} CONNECTED")
            elif t == sdl.EVENT_GAMEPAD_REMOVED:
                h = self.pads.pop(ev.u32(16), None)
                if h:
                    S.SDL_CloseGamepad(h)
                self.held.clear()
                self.sticks = [0, 0, 0, 0]
                self.trig = [0, 0]
                self.pad_ff = False
                self.ff = self.tab_ff
            elif t in (sdl.EVENT_GAMEPAD_BUTTON_DOWN, sdl.EVENT_GAMEPAD_BUTTON_UP):
                down = t == sdl.EVENT_GAMEPAD_BUTTON_DOWN
                button = ev.u8(20)
                src = pad64.BUTTON_INPUT.get(button)
                if button == sdl.PAD_BACK:
                    self.back_held = down
                if self.capture:
                    if down:
                        self.end_capture(None if button == sdl.PAD_GUIDE else src)
                elif button == sdl.PAD_GUIDE or (button == sdl.PAD_START and down
                                                 and self.back_held and not self.paused):
                    if down:
                        self.set_paused(not self.paused)
                elif self.paused:
                    if down and button in self.menu_pad:
                        self.menu_command(self.menu_pad[button])
                elif src:
                    (self.held.add if down else self.held.discard)(src)
            elif t == sdl.EVENT_GAMEPAD_AXIS_MOTION:
                axis, value = ev.u8(20), max(-32767, ev.i16(24))
                if axis in (sdl.AXIS_LTRIGGER, sdl.AXIS_RTRIGGER):
                    src = "lt" if axis == sdl.AXIS_LTRIGGER else "rt"
                    on = value > TRIGGER_PRESS
                    self.trig[axis == sdl.AXIS_RTRIGGER] = max(0, value)
                    if self.capture:
                        if on:
                            self.end_capture(src)
                    elif src == "rt" and (self.pad_ff or (self.back_held and not self.paused)):
                        # Back + RT: fast forward while RT stays down, without pressing R
                        self.held.discard(src)
                        self.pad_ff = on
                        self.ff = self.tab_ff or self.pad_ff
                    elif on and not self.paused:
                        self.held.add(src)
                    else:
                        self.held.discard(src)
                elif axis <= sdl.AXIS_RIGHTY:
                    self.sticks[axis] = value if abs(value) > STICK_DEAD else 0
                    if self.capture and not self.freecam and axis in (sdl.AXIS_RIGHTX,
                                                                      sdl.AXIS_RIGHTY) \
                            and abs(value) > 0.6 * 32767:
                        horiz = axis == sdl.AXIS_RIGHTX
                        self.end_capture(("rs_left" if value < 0 else "rs_right") if horiz
                                         else ("rs_up" if value < 0 else "rs_down"))
                    elif self.paused and axis in (sdl.AXIS_LEFTX, sdl.AXIS_LEFTY):
                        self.stick_nav()

    def other_key(self, name: Optional[str], down: bool):
        """A key that isn't a button or the stick."""

    def read_input(self):
        """What the controls say now, for the console thread to hand to the core."""
        lx, ly, rx, ry = (v / 32767 for v in self.sticks)
        if self.arrows:
            k = 0.5 if self.walk else 1.0
            lx = k * sum(ARROWS[a][0] for a in self.arrows)
            ly = -k * sum(ARROWS[a][1] for a in self.arrows)   # SDL's y grows downwards
        keys = self.kb
        # D-pad in menus: while the game shows one, the pad's D-pad is the N64 D-pad whatever
        # it is bound to (the free camera layout has the C buttons there, which are on other
        # buttons as well). D-pad boots and tunics (OoT) and D-pad masks and ocarina (MM) make
        # that so in play too, and so does a randomizer seed with its own D-pad, but not while a
        # text box or the ocarina is up (the ocarina's notes are on the D-pad there).
        menu = self.menu_up or self.dpad_equip
        for src in self.held:
            keys |= MENU_DPAD[src] if menu and src in MENU_DPAD else self.bits.get(src, 0)
        if self.freecam:
            # the right stick turns the camera
            self.input = (self.fix_dpad(keys), stick(lx, -ly), stick(rx, -ry))
            return
        # the right stick presses buttons (the C buttons, unless changed)
        if not self.paused:
            t = C_PRESS / 32767
            for src, on in (("rs_left", rx < -t), ("rs_right", rx > t),
                            ("rs_up", ry < -t), ("rs_down", ry > t)):
                if on:
                    keys |= self.bits.get(src, 0)
        self.input = (self.fix_dpad(keys), stick(lx, -ly), (0, 0))

    @staticmethod
    def fix_dpad(keys: int) -> int:
        """Opposite directions held together (keyboard) count as neither."""
        if keys & c64.DLEFT and keys & c64.DRIGHT:
            keys &= ~(c64.DLEFT | c64.DRIGHT)
        if keys & c64.DUP and keys & c64.DDOWN:
            keys &= ~(c64.DUP | c64.DDOWN)
        return keys

    # ── drawing ──
    def draw(self):
        S, r = sdl.lib(), self.renderer
        ow, oh = self.output_size()
        S.SDL_SetRenderDrawColor(r, *player.BG, 255)
        S.SDL_RenderClear(r)
        x, y, w, h = place(ow, oh)
        tw, th = self.tex_size
        S.SDL_RenderTexture(r, self.texture, C.byref(sdl.FRect(0, 0, tw, th)),
                            C.byref(sdl.FRect(x, y, w, h)))
        toast, bad = self.toast_now(ow, oh)
        self.draw_ui(r, ow, oh, toast, bad, self.menu_view(ow, oh))
        S.SDL_RenderPresent(r)

    def toast_now(self, ow: int, oh: int) -> Tuple[str, bool]:
        """The line to show over the picture, cut to fit the window."""
        if self.stopped:
            toast, bad = self.stopped, True
        else:
            toast = self.toast if time.monotonic() < self.toast_until else ""
            bad = self.toast_bad
        if toast:
            ui = max(1, min(ow, oh) // 240)
            room = max(8, (ow - 32 * ui) // (8 * ui))
            toast = toast if len(toast) <= room else toast[:room - 3] + "..."
        return toast, bad

    def present_gpu(self):
        """The fast GPU path's picture and the pause screen or toast over it, from the console
        thread (the one the GL context belongs to). Called with the core lock held."""
        S = sdl.lib()
        ow, oh = self.output_size()
        if ow < 1 or oh < 1:
            return
        toast, bad = self.toast_now(ow, oh)
        view = self.menu_view(ow, oh)
        key = (ow, oh, self.paused, self.ff or self.rush, toast, bad, view)
        if key != self.ovl_key:
            self.ovl_key = key
            if self.paused or self.ff or self.rush or toast:
                self.draw_overlay(ow, oh, toast, bad, view)
            else:
                self.core.hle_overlay(None)
        self.core.hle_present(ow, oh, place(ow, oh, self.wide), True, tuple(v / 255 for v in player.BG))

    def draw_overlay(self, ow: int, oh: int, toast: str, bad: bool, view):
        """The same pause screen and toast as the other path, drawn with SDL's software renderer
        onto a transparent image the core lays over the picture."""
        S = sdl.lib()
        if self.ovl_size != (ow, oh):
            self.free_overlay()
            self.ovl = S.SDL_CreateSurface(ow, oh, sdl.PIXELFORMAT_ARGB8888)
            self.ovl_r = S.SDL_CreateSoftwareRenderer(self.ovl) if self.ovl else None
            if not self.ovl_r:
                self.free_overlay()
                return
            self.ovl_size = (ow, oh)
        r = self.ovl_r
        S.SDL_SetRenderDrawBlendMode(r, 0)
        S.SDL_SetRenderDrawColor(r, 0, 0, 0, 0)
        S.SDL_RenderClear(r)
        S.SDL_SetRenderDrawBlendMode(r, sdl.BLENDMODE_BLEND)
        self.draw_ui(r, ow, oh, toast, bad, view)
        S.SDL_RenderPresent(r)
        sf = self.ovl.contents
        if sf.pitch == ow * 4:
            self.core.hle_overlay(sf.pixels, ow, oh)

    def free_overlay(self):
        S = sdl.lib()
        if self.ovl_r:
            S.SDL_DestroyRenderer(self.ovl_r)
        if self.ovl:
            S.SDL_DestroySurface(self.ovl)
        self.ovl = self.ovl_r = None
        self.ovl_size = (0, 0)

    def upload(self):
        """The newest staged frame onto the texture."""
        S = sdl.lib()
        with self.stage_lock:
            if not self.fresh:
                return
            self.fresh = False
            w, h = self.staged_size
            S.SDL_UpdateTexture(self.texture, C.byref(sdl.Rect(0, 0, w, h)), self.staged, w * 4)
            self.tex_size = (w, h)

    # ── the console thread ──
    def feed(self):
        """The controls, as read_input left them, into the core."""
        keys, st, aux = self.input
        if self.freecam:   # first: where the game aims, the core adds it to the main stick
            self.core.set_aux_stick(*aux)
        self.core.set_input(0, keys, st)

    def frame_ran(self):
        if self.gpu and self.shown == GPU_CHECK_FRAMES and not self.core.hle_tasks():
            self.say("FAST RENDERER CAN'T DRAW THIS GAME: USING THE ACCURATE ONE", True, 8.0)
        self.menu_up = self.core.menu_up()
        self.dpad_equip = self.core.dpad_equip()
        self.run_seed()

    def between_frames(self):
        """On the console thread, core lock held, the GL context current."""
        self.poll_native()

    def renderer_note(self) -> str:
        """For log_fps."""
        return f"fast {self.scale}x, {self.core.hle_tasks()} GPU lists" if self.gpu else "accurate"

    def step(self):
        """Runs a frame (a few while fast-forwarding), stages the picture and queues the sound.
        Called with the core lock held."""
        S = sdl.lib()
        self.feed()
        self.rush = self.rushing()
        if self.rush:
            self.run_through()
        for _ in range(RUSH_DRAWN if self.rush else FF_FRAMES if self.ff else 1):
            self.core.run_frame()
            self.shown += 1
            self.frame_ran()
            reason = self.core.halt_reason()
            if reason:
                self.stopped = "THE GAME STOPPED: " + reason.upper()
                print(f"spark-play: the game stopped: {reason}", file=sys.stderr)
                break
        if self.rumble_on:
            # the motor's share of the frame; let it fade over a few frames, as a motor spins down
            r = self.core.rumble(0)
            self.rumble_level = r if r >= self.rumble_level else self.rumble_level * 0.5 + r * 0.5
            if self.rumble_level < 0.05:
                self.rumble_level = 0.0
        px, w, h = self.core.screen()
        if px and 0 < w <= self.MAX_SIZE[0] and 0 < h <= self.MAX_SIZE[1]:
            with self.stage_lock:
                C.memmove(self.staged, px, w * h * 4)
                self.staged_size = (w, h)
                self.fresh = True
        self.frame_ready.set()
        buf, n = self.core.audio()
        while n:
            if self.stream and not self.ff and not self.rush:
                queued = S.SDL_GetAudioStreamQueued(self.stream) / (4 * c64.AUDIO_RATE)
                buf, n = self.core.stretch(n, queued < self.AUDIO_TARGET - AUDIO_LOW)
                S.SDL_PutAudioStreamData(self.stream, buf, n)
            buf, n = self.core.audio()

    def rushing(self) -> bool:
        """The core asks for frames as fast as they go."""
        return self.core.rushing()

    def run_through(self):
        """A cutscene is being skipped by running it: a burst of frames without drawing or sound.
        step() then draws a few, so the picture is a sped-up film of it."""
        self.core.draw_skip(True)
        end = time.perf_counter() + (RUSH_BURST if self.gpu else 2 * RUSH_BURST)
        while self.core.rushing() and time.perf_counter() < end and not self.core.halt_reason():
            self.core.run_frame()
            self.shown += 1
            self.frame_ran()
        self.core.draw_skip(False)
        buf, n = self.core.audio()
        while n:
            buf, n = self.core.audio()

    def log_fps(self, running: bool):
        """SPARK_PLAY_FPS_LOG=seconds: every so often, the emulated frames per second and the
        presents per second since the last line, on stderr."""
        now = time.perf_counter()
        t0, f0, p0 = self.fps_mark
        if not t0:
            self.fps_mark = (now, self.shown, self.presented)
            return
        if running:
            self.presented += 1
        if now - t0 >= self.fps_log:
            dt = now - t0
            print(f"spark-play fps: emulated {(self.shown - f0) / dt:.1f}  "
                  f"presented {(self.presented - p0) / dt:.1f}  "
                  f"({self.renderer_note()})",
                  file=sys.stderr, flush=True)
            self.fps_mark = (now, self.shown, self.presented)

    def console_loop(self):
        S = sdl.lib()
        next_t = time.perf_counter()
        try:
            if self.gpu and not self.gl_attach():
                raise RuntimeError("the GL context wouldn't attach: " + sdl.error())
            while self.running:
                running = not self.paused and not self.stopped
                with self.core_lock:
                    if self.gpu:
                        self.apply_scale()
                    if running:
                        self.step()
                    self.poll_save()
                    self.between_frames()
                    if self.gpu:
                        if self.shot_req:
                            self.shot_req = False
                            self.take_shot()
                        self.present_gpu()
                if self.gpu:
                    S.SDL_GL_SwapWindow(self.window)
                if self.fps_log:
                    self.log_fps(running)
                dt = 1.0 / self.fps
                if self.stream and running and not self.ff and not self.rush:
                    queued = S.SDL_GetAudioStreamQueued(self.stream) / (4 * c64.AUDIO_RATE)
                    dt *= 1 + max(-0.01, min(0.01, (queued - self.AUDIO_TARGET) * 0.4))
                if not running:
                    dt = 1 / 30
                elif self.uncapped or self.rush:
                    next_t = time.perf_counter()
                    continue
                next_t += dt
                now = time.perf_counter()
                if next_t - now > 0:
                    S.SDL_DelayPrecise(int((next_t - now) * 1e9))
                elif now - next_t > 0.1:
                    next_t = now
        except BaseException as e:      # never leave the window up over a dead console
            self.stopped = f"THE CONSOLE THREAD FAILED: {e}".upper()
            print(f"spark-play: the console thread failed: {e!r}", file=sys.stderr)
            self.frame_ready.set()
        finally:
            if self.gpu:
                S.SDL_GL_MakeCurrent(self.window, None)

    # ── the window thread ──
    def run(self):
        self.thread = threading.Thread(target=self.console_loop, name="spark-console",
                                       daemon=True)
        self.thread.start()
        try:
            while self.running:
                self.events()
                if not self.running:
                    break
                if self.paused:
                    self.stick_nav()
                self.read_input()
                self.feel_rumble()
                if not self.gpu:
                    self.upload()
                    self.draw()
                self.frame_ready.wait(1 / 30)
                self.frame_ready.clear()
        finally:
            self.running = False
            self.thread.join()

    def feel_rumble(self):
        """The Rumble Pak's motor onto the gamepads' (main thread). Each order runs out on its own
        after a moment, so it's renewed while the motor keeps going."""
        level = 0.0 if self.paused or self.stopped or not self.rumble_on else self.rumble_level
        v = int(min(1.0, level) * 0xFFFF)
        now = time.monotonic()
        last, at = self.rumble_sent
        if v == last and (not v or now - at < 0.15):
            return
        S = sdl.lib()
        for h in self.pads.values():
            S.SDL_RumbleGamepad(h, v, v * 3 // 5, 250 if v else 0)
        self.rumble_sent = (v, now)

    def set_rumble(self, on: bool) -> None:
        self.rumble_on = bool(on)
        self.keep(self.RUMBLE_SETTING, self.rumble_on)
        self.plug_rumble()
        self.rumble_level = 0.0

    def plug_rumble(self):
        with self.core_lock:
            self.core.set_rumble_pak(self.rumble_on)

    def close_core(self):
        """The GL context is current, when there is one."""
        self.core.close()

    def close(self):
        S = sdl.lib()
        self.save_due = self.save_due or (time.monotonic() if self.core.save_dirty() else 0.0)
        try:
            self.flush_save(force=True)
            if self.session:
                self.session.close()
        finally:
            if self.stream:
                S.SDL_DestroyAudioStream(self.stream)
            if self.gpu:
                # the core frees its GPU objects with the context current
                S.SDL_GL_MakeCurrent(self.window, self.gl)
                self.close_core()
                self.free_overlay()
                S.SDL_GL_DestroyContext(self.gl)
            else:
                if self.texture:
                    S.SDL_DestroyTexture(self.texture)
                S.SDL_DestroyRenderer(self.renderer)
            for h in self.pads.values():
                S.SDL_CloseGamepad(h)
            S.SDL_DestroyWindow(self.window)
            S.SDL_Quit()


def main(rom: str, slot: int, settings=None, seed=None) -> int:
    settings = settings if settings is not None else paths.load_settings()
    if TEMPLE:
        look.in_game(settings["theme"])
    if not c64.available():
        print("spark-play: the N64 core isn't built (run make)", file=sys.stderr)
        return CANT_OPEN
    try:
        console = c64.Core64(os.path.abspath(rom),
                             verbose=bool(os.environ.get("SPARK_PLAY_DEBUG")))
    except ValueError as e:
        print(f"spark-play: the N64 core can't run it: {e}", file=sys.stderr)
        return CANT_OPEN
    except OSError as e:
        print(f"spark-play: {e}", file=sys.stderr)
        return 1
    try:
        game = Game(console, rom, slot, settings, seed)
    except (OSError, RuntimeError) as e:
        console.close()
        print(f"spark-play: {e}", file=sys.stderr)
        return 1

    def stop(_sig, _frame):
        game.running = False
    for sig in paths.stop_signals():
        signal.signal(sig, stop)
    try:
        game.run()
    finally:
        try:
            game.close()
        finally:
            console.close()
    return go_on(game)


def go_on(game: Game) -> int:
    """After a game has closed: the next one, if it was left for another."""
    if not game.next_game:
        return 0
    env = paths.self_env()
    if game.fullscreen:
        env["SPARK_PLAY_FULLSCREEN"] = "1"
    return paths.become(["play", *game.next_game, "--slots", str(game.slot)], env)
