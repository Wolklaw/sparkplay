"""Spark Play's own 3DS core (core/n3ds, built as libspark3ds) through ctypes.

See core/spark3ds.h for what each call does."""

import ctypes as C
import os
import re
import sys
from typing import Optional

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
WINDOWS = sys.platform == "win32"
LIB_NAME = "spark3ds.dll" if WINDOWS else "libspark3ds.so"
FONT_NAME = "sparkfont.bcfnt"

AUDIO_RATE = 32728
TOP_W, BOTTOM_W, H = 400, 320, 240
STICK_MAX = 156

(A, B, SELECT, START, RIGHT, LEFT, UP, DOWN, R, L, X, Y) = (1 << i for i in range(12))
ZL, ZR = 1 << 14, 1 << 15

LANGUAGES = ["JAPANESE", "ENGLISH", "FRENCH", "GERMAN", "ITALIAN", "SPANISH", "CHINESE",
             "KOREAN", "DUTCH", "PORTUGUESE", "RUSSIAN", "TAIWANESE"]

_lib = None


def _first(*cands: str) -> Optional[str]:
    for cand in cands:
        if cand and os.path.exists(cand):
            return os.path.abspath(cand)
    return None


def library_path() -> Optional[str]:
    return _first(os.environ.get("SPARK_PLAY_3DS_CORE", ""), os.path.join(HERE, LIB_NAME),
                  os.path.join(ROOT, "build", LIB_NAME))


def font_path() -> Optional[str]:
    """The system font games draw their text with: our own (tools/make_3ds_font.py)."""
    return _first(os.environ.get("SPARK_PLAY_3DS_FONT", ""), os.path.join(HERE, FONT_NAME),
                  os.path.join(ROOT, "core", "n3ds", "font", FONT_NAME))


def available() -> bool:
    return bool(library_path() and font_path())


def lib():
    global _lib
    if _lib is None:
        path = library_path()
        if not path:
            raise FileNotFoundError(f"{LIB_NAME} not found; run make in the Spark Play folder")
        _lib = C.CDLL(path)
        P, S, U32, I = C.c_void_p, C.c_size_t, C.c_uint32, C.c_int

        def f(name, res, *args):
            fn = getattr(_lib, name)
            fn.restype = res
            fn.argtypes = list(args)

        f("s3_open", P, C.c_char_p, C.c_char_p, I)
        f("s3_close", None, P)
        f("s3_title_id", C.c_uint64, P)
        f("s3_product_code", C.c_char_p, P)
        f("s3_short_name", C.c_char_p, P)
        f("s3_set_font", I, P, C.c_char_p, U32)
        f("s3_set_system_archive", I, P, C.c_uint64, C.c_char_p, U32)
        f("s3_set_language", None, P, I)
        f("s3_set_verbose", None, P, I)
        f("s3_save_put", I, P, C.c_char_p, U32)
        f("s3_save_dirty", I, P)
        f("s3_save_get", S, P, C.POINTER(C.c_uint8), S)
        f("s3_set_input", None, P, U32, I, I, I, I, I, I, I)
        f("s3_run_frame", None, P)
        f("s3_frame_rate", C.c_double)
        f("s3_screen", C.POINTER(C.c_uint32), P, I)
        f("s3_audio", S, P, C.POINTER(C.c_int16), S)
        f("s3_halt_reason", C.c_char_p, P)
        f("s3_reset", I, P, C.c_char_p, I)
        f("s3_state_get", S, P, C.POINTER(C.c_uint8), S)
        f("s3_state_load", I, P, C.c_char_p, S)
    return _lib


SYSDATA_NAME = re.compile(r"^([0-9a-fA-F]{16})\.(app|romfs)$")


class Core3DS:
    """One console running one game."""

    def __init__(self, path: str, verbose: bool = False):
        L = lib()
        err = C.create_string_buffer(256)
        self.h = L.s3_open(path.encode("utf-8"), err, len(err))
        if not self.h:
            raise ValueError(err.value.decode("utf-8", "replace") or "the 3DS core can't run it")
        if verbose:
            L.s3_set_verbose(self.h, 1)
        self.L = L
        self.audio_buf = (C.c_int16 * (2 * 4096))()

    @property
    def title_id(self) -> int:
        return self.L.s3_title_id(self.h)

    @property
    def product_code(self) -> str:
        return (self.L.s3_product_code(self.h) or b"").decode("ascii", "replace")

    def set_font(self, data: bytes) -> bool:
        return self.L.s3_set_font(self.h, data, len(data)) == 0

    def set_system_archive(self, title_id: int, data: bytes) -> bool:
        return self.L.s3_set_system_archive(self.h, title_id, data, len(data)) == 0

    def load_system_data(self, folder: str) -> int:
        """Every <title id>.app / .romfs the user dumped from their own console into folder."""
        n = 0
        try:
            names = sorted(os.listdir(folder))
        except OSError:
            return 0
        for name in names:
            m = SYSDATA_NAME.match(name)
            if not m:
                continue
            try:
                with open(os.path.join(folder, name), "rb") as fh:
                    data = fh.read()
            except OSError:
                continue
            n += self.set_system_archive(int(m.group(1), 16), data)
        return n

    def set_language(self, language: int) -> None:
        self.L.s3_set_language(self.h, language)

    def load_save(self, data: bytes) -> bool:
        return self.L.s3_save_put(self.h, data, len(data)) == 0

    def save_dirty(self) -> bool:
        return bool(self.L.s3_save_dirty(self.h))

    def save_data(self) -> bytes:
        n = self.L.s3_save_get(self.h, None, 0)
        if not n:
            return b""
        buf = (C.c_uint8 * n)()
        got = self.L.s3_save_get(self.h, buf, n)
        return bytes(buf) if got == n else b""

    def state_data(self) -> bytes:
        """A save state of the console as it is now (b"" if out of memory)."""
        n = self.L.s3_state_get(self.h, None, 0)
        if not n:
            return b""
        buf = (C.c_uint8 * n)()
        got = self.L.s3_state_get(self.h, buf, n)
        return bytes(buf) if got == n else b""

    def load_state(self, data: bytes) -> int:
        """0 = loaded; -1 = not a state of this game from this core (nothing changed);
        -2 = couldn't go back after a damaged one (the game stopped)."""
        return int(self.L.s3_state_load(self.h, data, len(data)))

    def set_input(self, buttons: int, circle=(0, 0), cstick=(0, 0), touch=None) -> None:
        tx, ty = touch if touch else (0, 0)
        self.L.s3_set_input(self.h, buttons, int(circle[0]), int(circle[1]), int(cstick[0]),
                            int(cstick[1]), 1 if touch else 0, int(tx), int(ty))

    def run_frame(self) -> None:
        self.L.s3_run_frame(self.h)

    @staticmethod
    def frame_rate() -> float:
        return lib().s3_frame_rate()

    def screen(self, n: int):
        """A pointer to the screen's 0x00RRGGBB pixels (rows from the top left)."""
        return self.L.s3_screen(self.h, n)

    def audio(self):
        """(buffer, bytes) of the sound mixed since the last call."""
        n = self.L.s3_audio(self.h, self.audio_buf, 4096)
        return self.audio_buf, n * 4

    def halt_reason(self) -> Optional[str]:
        r = self.L.s3_halt_reason(self.h)
        return r.decode("utf-8", "replace") if r is not None else None

    def reset(self) -> Optional[str]:
        err = C.create_string_buffer(256)
        if self.L.s3_reset(self.h, err, len(err)):
            return err.value.decode("utf-8", "replace") or "couldn't start the game again"
        return None

    def close(self) -> None:
        if self.h:
            self.L.s3_close(self.h)
            self.h = None
