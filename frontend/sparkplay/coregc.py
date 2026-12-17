"""Spark Play's own GameCube core (core/gc, built as libsparkgc) through ctypes.

See core/sparkgc.h for what each call does."""

import ctypes as C
import os
import sys
from typing import Optional, Sequence, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
WINDOWS = sys.platform == "win32"
LIB_NAME = "sparkgc.dll" if WINDOWS else "libsparkgc.so"

AUDIO_RATE = 48000
STICK_MAX = 100         # how far a real GameCube stick reaches each way (the core takes 127)
CARD_SIZE = 0x200000

LEFT, RIGHT, DOWN, UP, Z, R, L = 1, 2, 4, 8, 0x10, 0x20, 0x40
A, B, X, Y, START = 1 << 8, 1 << 9, 1 << 10, 1 << 11, 1 << 12

LOOK = 1 << 16          # Twilight Princess with TP_CAM: through Link's eyes and back
BOOTS = 1 << 17         # ...with TP_BOOTS: the iron boots on and off

# sgc_set_tp's switches, as sparkgc.h numbers them
(TP_TEXT, TP_RUPEES, TP_BEEP, TP_FAR, TP_LOGOS, TP_CAM, TP_CAM_X, TP_CAM_Y, TP_MUSIC_CUT, TP_SE_CUT,
 TP_INF_HEALTH, TP_INF_OIL, TP_INF_AMMO, TP_INF_RUPEES, TP_FORM, TP_CLIMB, TP_BOOTS,
 TP_AUTOSAVE, TP_INF_KEYS, TP_INF_MAGIC, TP_ALL_POES) = range(21)

DISC_EXTS = (".rvz", ".iso", ".gcm", ".wia")
REGIONS = {"E": "USA", "P": "PAL", "J": "Japan", "D": "Germany", "F": "France", "S": "Spain",
           "I": "Italy", "U": "Australia", "K": "Korea", "X": "PAL", "Y": "PAL", "W": "Taiwan"}

LR, PC = 32, 33          # reg()'s numbers for them
HOOK_FN = C.CFUNCTYPE(C.c_int, C.c_void_p)

_lib = None


class Change(C.Structure):
    _fields_ = [("offset", C.c_uint64), ("data", C.c_char_p), ("len", C.c_uint32)]


def library_path() -> Optional[str]:
    for cand in (os.environ.get("SPARK_PLAY_GC_CORE", ""), os.path.join(HERE, LIB_NAME),
                 os.path.join(ROOT, "build", LIB_NAME)):
        if cand and os.path.exists(cand):
            return os.path.abspath(cand)
    return None


def available() -> bool:
    return bool(library_path())


def lib():
    global _lib
    if _lib is None:
        path = library_path()
        if not path:
            raise FileNotFoundError(f"{LIB_NAME} not found; run make in the Spark Play folder")
        _lib = C.CDLL(path)
        P, S, I = C.c_void_p, C.c_size_t, C.c_int

        def f(name, res, *args):
            fn = getattr(_lib, name)
            fn.restype = res
            fn.argtypes = list(args)

        f("sgc_open", P, C.c_char_p, C.c_char_p, I)
        f("sgc_open_changed", P, C.c_char_p, C.POINTER(Change), I, C.c_char_p, I)
        f("sgc_disc_read", I, C.c_char_p, C.c_uint64, C.c_char_p, C.c_uint32,
          C.POINTER(C.c_uint64), C.c_char_p, I)
        f("sgc_close", None, P)
        f("sgc_game_id", C.c_char_p, P)
        f("sgc_title", C.c_char_p, P)
        f("sgc_set_verbose", None, P, I)
        f("sgc_set_input", None, P, I, C.c_uint32, I, I, I, I, I, I)
        f("sgc_set_pads", None, P, I)
        f("sgc_run_frame", None, P)
        f("sgc_frame_rate", C.c_double, P)
        f("sgc_screen", C.POINTER(C.c_uint32), P, C.POINTER(I), C.POINTER(I))
        f("sgc_audio", S, P, C.POINTER(C.c_int16), S)
        f("sgc_stretch", S, C.POINTER(C.c_int16), C.POINTER(C.c_int16), S, C.POINTER(C.c_int16), I)
        f("sgc_halt_reason", C.c_char_p, P)
        f("sgc_audio_real", C.c_uint64, P)
        f("sgc_card_insert", None, P, C.c_char_p, S)
        f("sgc_card_take", I, P, C.POINTER(C.c_uint8), S)
        f("sgc_card_dirty", I, P)
        f("sgc_disc_info", I, C.c_char_p, C.c_char_p, C.c_char_p, C.POINTER(C.c_uint32),
          C.c_char_p, I)
        f("sgc_state_get", S, P, C.POINTER(C.c_uint8), S)
        f("sgc_state_load", I, P, C.c_char_p, S)
        f("sgc_rumble", I, P, I)
        f("sgc_reset", None, P)
        f("sgc_gl_enable", I, P, P, I, C.c_char_p, I)
        f("sgc_gl_disable", None, P, I)
        f("sgc_gl_active", I, P)
        f("sgc_gl_set_scale", I, P, I)
        f("sgc_gl_set_msaa", I, P, I)
        f("sgc_gl_set_aniso", I, P, I)
        f("sgc_gl_set_interp", I, P, I)
        f("sgc_set_tp", None, P, I, I)
        f("sgc_autosaves", C.c_uint, P)
        f("sgc_set_wide", None, P, I)
        f("sgc_wide", I, P)
        f("sgc_gl_present", I, P, I, I, C.c_float, C.c_float, C.c_float, C.c_float, I,
          C.POINTER(C.c_float))
        f("sgc_mem_get", I, P, C.c_uint32, C.c_char_p, C.c_uint32)
        f("sgc_mem_put", I, P, C.c_uint32, C.c_char_p, C.c_uint32)
        f("sgc_hook", I, P, C.c_uint32, HOOK_FN, P)
        f("sgc_reg", C.c_uint32, P, I)
        f("sgc_reg_set", None, P, I, C.c_uint32)
        f("sgc_call", C.c_uint32, P, C.c_uint32, C.POINTER(C.c_uint32), I)
        f("sgc_gl_overlay", None, P, P, I, I)
        f("sgc_gl_read_scan", I, P, C.POINTER(C.c_uint32), S, C.POINTER(I), C.POINTER(I))
    return _lib


def region(game_id: str) -> str:
    """Region from the fourth letter of the game ID (GALE01: E, USA)."""
    return REGIONS.get(game_id[3:4], "unknown") if len(game_id) >= 4 else "unknown"


def disc_info(path: str, banner: bool = False) -> Optional[Tuple[str, str, Optional[bytes]]]:
    """(game ID, title, banner as 96x32 0x00RRGGBB bytes or None) read from the disc header
    alone, or None if the file isn't a GameCube disc this core can read."""
    try:
        L = lib()
    except (OSError, AttributeError):
        return None
    gid, title, err = C.create_string_buffer(8), C.create_string_buffer(72), C.create_string_buffer(256)
    px = (C.c_uint32 * 3072)() if banner else None
    if L.sgc_disc_info(path.encode("utf-8"), gid, title, px, err, len(err)) != 0:
        return None
    return (gid.value.decode("ascii", "replace"), title.value.decode("utf-8", "replace"),
            bytes(px) if px is not None else None)


def disc_read(path: str, offset: int, size: int) -> Tuple[bytes, int]:
    """(size bytes of the disc from offset, the disc's own size)."""
    err, out = C.create_string_buffer(256), C.create_string_buffer(size)
    whole = C.c_uint64()
    if lib().sgc_disc_read(path.encode("utf-8"), offset, out, size, C.byref(whole), err, len(err)):
        raise ValueError(err.value.decode("utf-8", "replace") or "the disc can't be read")
    return out.raw, whole.value


class CoreGC:
    """One console running one disc. changes: (offset, bytes) pieces of the disc to replace."""

    def __init__(self, path: str, verbose: bool = False,
                 changes: Sequence[Tuple[int, bytes]] = ()):
        L = lib()
        err = C.create_string_buffer(256)
        arr = (Change * max(1, len(changes)))(*(Change(o, d, len(d)) for o, d in changes))
        self.h = L.sgc_open_changed(path.encode("utf-8"), arr, len(changes), err, len(err))
        if not self.h:
            raise ValueError(err.value.decode("utf-8", "replace")
                             or "the GameCube core can't run it")
        if verbose:
            L.sgc_set_verbose(self.h, 1)
        self.L = L
        self.audio_buf = (C.c_int16 * (2 * 8192))()
        self.longer_buf = (C.c_int16 * (2 * (8192 + 1024)))()
        self.audio_past = (C.c_int16 * (2 * 1024))()
        self._w, self._h = C.c_int(), C.c_int()

    @property
    def title(self) -> str:
        return (self.L.sgc_title(self.h) or b"").decode("utf-8", "replace")

    @property
    def game_id(self) -> str:
        return (self.L.sgc_game_id(self.h) or b"").decode("ascii", "replace")

    def set_input(self, port, buttons, stick=(0, 0), cstick=(0, 0), triggers=(0, 0)) -> None:
        self.L.sgc_set_input(self.h, port, buttons, int(stick[0]), int(stick[1]),
                             int(cstick[0]), int(cstick[1]), int(triggers[0]), int(triggers[1]))

    def run_frame(self) -> None:
        self.L.sgc_run_frame(self.h)

    def frame_rate(self) -> float:
        return self.L.sgc_frame_rate(self.h)

    def screen(self):
        """(pointer to 0x00RRGGBB pixels, width, height)."""
        p = self.L.sgc_screen(self.h, C.byref(self._w), C.byref(self._h))
        return p, self._w.value, self._h.value

    def audio(self):
        n = self.L.sgc_audio(self.h, self.audio_buf, 8192)
        return self.audio_buf, n * 4

    def stretch(self, size: int, longer: bool):
        """What audio() gave, or, when the game isn't keeping up, a little more of it."""
        n = self.L.sgc_stretch(self.audio_past, self.audio_buf, size // 4, self.longer_buf, longer)
        return self.longer_buf, n * 4

    def audio_real(self) -> int:
        return self.L.sgc_audio_real(self.h)

    def halt_reason(self) -> Optional[str]:
        r = self.L.sgc_halt_reason(self.h)
        return r.decode("utf-8", "replace") if r is not None else None

    def card_insert(self, image: bytes) -> None:
        self.L.sgc_card_insert(self.h, image, len(image))

    def card_dirty(self) -> bool:
        return bool(self.L.sgc_card_dirty(self.h))

    def card_data(self) -> bytes:
        buf = (C.c_uint8 * CARD_SIZE)()
        return bytes(buf) if self.L.sgc_card_take(self.h, buf, CARD_SIZE) == 1 else b""

    # the player's names for the memory card (player64.Game)
    save_dirty = card_dirty
    save_data = card_data

    def rumble(self, port: int = 0) -> float:
        """How hard the controller's motor runs, 0 or 1."""
        return float(self.L.sgc_rumble(self.h, port))

    def reset(self) -> None:
        self.L.sgc_reset(self.h)

    # ── the GPU renderer (core/gc/gx_gl.c), under the names core64 uses: needs an OpenGL 3.3
    # context current on this thread, as do run_frame, reset and the state calls while it's on ──
    def hle_enable(self, get_proc: int, scale: int = 1) -> Optional[str]:
        """Turns the GPU renderer on; None when it is on, else why it couldn't be."""
        err = C.create_string_buffer(512)
        if not self.L.sgc_gl_enable(self.h, get_proc, scale, err, len(err)):
            return err.value.decode("utf-8", "replace") or "the GPU renderer didn't start"
        return None

    def hle_disable(self) -> None:
        self.L.sgc_gl_disable(self.h, 0)

    def hle_active(self) -> bool:
        return bool(self.L.sgc_gl_active(self.h))

    def hle_scale(self, scale: int) -> int:
        return self.L.sgc_gl_set_scale(self.h, scale)

    def hle_msaa(self, samples: int) -> int:
        return self.L.sgc_gl_set_msaa(self.h, samples)

    def hle_aniso(self, n: int) -> int:
        """Anisotropic filtering, 2 to 16 times (0: off)."""
        return self.L.sgc_gl_set_aniso(self.h, n)

    def set_tp(self, which: int, value: int) -> None:
        """One of Twilight Princess's switches (TP_..., core/gc/tp_extra.h)."""
        self.L.sgc_set_tp(self.h, which, value)

    def autosaves(self) -> int:
        """How many times TP_AUTOSAVE has saved so far."""
        return self.L.sgc_autosaves(self.h)

    def hle_interp(self, on: bool) -> int:
        """60 pictures a second, in a game that draws 30 (core/gc/gx_mid.h)."""
        return self.L.sgc_gl_set_interp(self.h, 1 if on else 0)

    def set_wide(self, on: bool) -> None:
        """16:9 asked for (core/gc/tp_enh.c: Twilight Princess, with the GPU renderer)."""
        self.L.sgc_set_wide(self.h, int(on))

    def wide(self) -> bool:
        """The game draws for 16:9 now: hle_present's rectangle should be that shape."""
        return bool(self.L.sgc_wide(self.h))

    def hle_present(self, ww: int, wh: int, rect, linear: bool = True,
                    bg=(0.0, 0.0, 0.0)) -> int:
        return self.L.sgc_gl_present(self.h, ww, wh, rect[0], rect[1], rect[2], rect[3],
                                     int(linear), (C.c_float * 3)(*bg))

    def hle_overlay(self, ptr, w: int = 0, h: int = 0) -> None:
        self.L.sgc_gl_overlay(self.h, ptr, w, h)

    def hle_read_scan(self, scale: int):
        """The picture at the render scale as (RGBA bytes, w, h), or None when the GPU doesn't
        have the current one (the caller then uses screen())."""
        cap = 720 * 640 * scale * scale
        buf = (C.c_uint32 * cap)()
        w, h = C.c_int(), C.c_int()
        if not self.L.sgc_gl_read_scan(self.h, buf, cap, C.byref(w), C.byref(h)):
            return None
        return bytes(memoryview(buf).cast("B")[:w.value * h.value * 4]), w.value, h.value

    def state_data(self) -> bytes:
        n = self.L.sgc_state_get(self.h, None, 0)
        if not n:
            return b""
        buf = (C.c_uint8 * n)()
        return bytes(buf) if self.L.sgc_state_get(self.h, buf, n) == n else b""

    def load_state(self, data: bytes) -> bool:
        return self.L.sgc_state_load(self.h, data, len(data)) == 0

    # ── the game's memory and functions, for randomizers (see sparkgc.h) ──
    def mem_get(self, addr: int, n: int) -> bytes:
        buf = C.create_string_buffer(n)
        if self.L.sgc_mem_get(self.h, addr & 0xFFFFFFFF, buf, n):
            raise ValueError("nothing at %08x" % addr)
        return buf.raw

    def mem_put(self, addr: int, data: bytes) -> None:
        if self.L.sgc_mem_put(self.h, addr & 0xFFFFFFFF, bytes(data), len(data)):
            raise ValueError("nothing at %08x" % addr)

    def hook(self, addr: int, fn) -> None:
        """Calls fn() whenever the game gets to the instruction at addr. A true result skips to
        the caller. Exceptions are printed and count as None, so a mistake can't stop the game."""
        def call(_):
            try:
                return 1 if fn() else 0
            except Exception:
                import traceback
                traceback.print_exc()
                return 0
        cb = HOOK_FN(call)
        self.__dict__.setdefault("_hooks", []).append(cb)     # ctypes doesn't keep it alive
        if self.L.sgc_hook(self.h, addr, cb, None):
            raise RuntimeError("no room for the hook at %08x" % addr)

    def reg(self, i: int) -> int:
        return self.L.sgc_reg(self.h, i)

    def set_reg(self, i: int, v: int) -> None:
        self.L.sgc_reg_set(self.h, i, v & 0xFFFFFFFF)

    def call(self, addr: int, *args: int) -> int:
        """Inside a hook: runs the game's function at addr and returns what it did."""
        return self.L.sgc_call(self.h, addr, (C.c_uint32 * 8)(*(a & 0xFFFFFFFF for a in args)),
                               len(args))

    def close(self) -> None:
        if self.h:
            self.L.sgc_close(self.h)
            self.h = None
