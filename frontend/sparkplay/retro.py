"""The 3DS engine, run inside Spark Play's own window.

core/retro/host.c (built as libsparkretro) loads the engine library and draws its frames into
a Spark Play window with OpenGL. This module is the Python side of that host."""

import ctypes as C
import os
import sys
from typing import Optional, Tuple

from . import sdl

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
WINDOWS = sys.platform == "win32"
HOST_NAME = "sparkretro.dll" if WINDOWS else "libsparkretro.so"
ENGINE_NAME = "azahar_libretro.dll" if WINDOWS else "azahar_libretro.so"

# 3DS buttons, as the engine numbers them
B, Y, SELECT, START, UP, DOWN, LEFT, RIGHT = (1 << i for i in range(8))
A, X, L, R, ZL, ZR = (1 << i for i in (8, 9, 10, 11, 12, 13))


def _first(*cands: str) -> Optional[str]:
    for cand in cands:
        if cand and os.path.exists(cand):
            return os.path.abspath(cand)
    return None


def host_library() -> Optional[str]:
    return _first(os.environ.get("SPARK_PLAY_RETRO", ""), os.path.join(HERE, HOST_NAME),
                  os.path.join(ROOT, "build", HOST_NAME))


def engine_library() -> Optional[str]:
    """The 3DS engine: installed copy, then the build in third_party."""
    return _first(os.environ.get("SPARK_PLAY_3DS_ENGINE", ""), os.path.join(HERE, ENGINE_NAME),
                  os.path.join(ROOT, "third_party", "azahar-retro-build", "bin", "Release",
                               ENGINE_NAME))


class Host:
    """One per process: the host keeps its state in globals."""

    def __init__(self):
        path = host_library()
        if not path:
            raise FileNotFoundError(f"{HOST_NAME} not found; run make in the Spark Play folder")
        L = self.L = C.CDLL(path)
        P, I, D, Z = C.c_void_p, C.c_int, C.c_double, C.c_size_t

        def f(name, res, *args):
            fn = getattr(L, name)
            fn.restype = res
            fn.argtypes = list(args)

        f("sr_error", C.c_char_p)
        f("sr_set_option", None, C.c_char_p, C.c_char_p)
        f("sr_open", I, C.c_char_p, C.c_char_p, P, C.c_char_p, C.c_char_p, I)
        f("sr_load", I, C.c_char_p)
        f("sr_sample_rate", D)
        f("sr_fps", D)
        f("sr_shutdown_requested", I)
        f("sr_take_message", C.c_char_p)
        f("sr_set_input", None, C.c_uint32, I, I, I, I)
        f("sr_set_pointer", None, D, D, I)
        f("sr_run", None)
        f("sr_present", None, I, I, P, I, I, I, I, I)
        f("sr_frame", I, P, C.POINTER(I), C.POINTER(I))
        f("sr_audio", Z, P, Z)
        f("sr_reset", None)
        f("sr_state_size", Z)
        f("sr_state_save", I, P, Z)
        f("sr_state_load", I, P, Z)
        f("sr_close", None)
        self.audio_buf = (C.c_int16 * (2 * 8192))()

    @staticmethod
    def _b(s: str) -> bytes:
        return os.fsencode(s) if isinstance(s, str) else s

    def error(self) -> str:
        msg = self.L.sr_error()
        return msg.decode("utf-8", "replace") if msg else "unknown error"

    def set_option(self, key: str, value: str) -> None:
        self.L.sr_set_option(key.encode(), value.encode())

    def open(self, engine: str, window, save_dir: str, system_dir: str, debug: bool) -> None:
        if self.L.sr_open(self._b(sdl.path()), self._b(engine), window, self._b(save_dir),
                          self._b(system_dir), int(debug)) != 0:
            raise RuntimeError(self.error())

    def load(self, rom: str) -> None:
        if self.L.sr_load(self._b(rom)) != 0:
            raise RuntimeError(self.error())

    def sample_rate(self) -> float:
        return self.L.sr_sample_rate()

    def fps(self) -> float:
        return self.L.sr_fps()

    def shutdown_requested(self) -> bool:
        return bool(self.L.sr_shutdown_requested())

    def take_message(self) -> str:
        msg = self.L.sr_take_message()
        return msg.decode("utf-8", "replace") if msg else ""

    def set_input(self, buttons: int, lx: int, ly: int, rx: int, ry: int) -> None:
        self.L.sr_set_input(buttons, lx, ly, rx, ry)

    def set_pointer(self, x: float, y: float, down: bool) -> None:
        self.L.sr_set_pointer(x, y, int(down))

    def run(self) -> None:
        self.L.sr_run()

    def present(self, w: int, h: int, overlay=None, ow=0, oh=0, pitch=0, changed=False,
                smooth=True) -> None:
        self.L.sr_present(w, h, overlay, ow, oh, pitch, int(changed), int(smooth))

    def frame(self) -> Optional[Tuple[bytes, int, int]]:
        """The last frame as BGRX bytes, top row first."""
        w, h = C.c_int(), C.c_int()
        if self.L.sr_frame(None, C.byref(w), C.byref(h)) != 0:
            return None
        buf = (C.c_uint32 * (w.value * h.value))()
        if self.L.sr_frame(buf, C.byref(w), C.byref(h)) != 0:
            return None
        return bytes(buf), w.value, h.value

    def audio(self) -> Tuple[C.Array, int]:
        """Queued sound as (buffer, byte count), stereo 16-bit."""
        n = self.L.sr_audio(self.audio_buf, len(self.audio_buf) // 2)
        return self.audio_buf, n * 4

    def reset(self) -> None:
        self.L.sr_reset()

    def state(self) -> Optional[bytes]:
        size = self.L.sr_state_size()
        if not size:
            return None
        buf = (C.c_uint8 * size)()
        if self.L.sr_state_save(buf, size) != 0:
            return None
        return bytes(buf)

    def load_state(self, data: bytes) -> bool:
        buf = (C.c_uint8 * len(data)).from_buffer_copy(data)
        return self.L.sr_state_load(buf, len(data)) == 0

    def close(self) -> None:
        self.L.sr_close()
