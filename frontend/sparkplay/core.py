"""The emulator cores (libsparkcore.so, built from core/) through ctypes, plus ROM reading."""

import ctypes as C
import os
import zipfile
from typing import List, Optional

from . import paths

GB, GBC, GBA = 1, 2, 3
SYSTEM_NAMES = {GB: "GB", GBC: "GBC", GBA: "GBA"}
ROM_EXTS = (".gb", ".gbc", ".cgb", ".sgb", ".gba", ".agb")
AUDIO_RATE = 48000
# Both consoles run at the same frame rate: 4194304 Hz / 70224 = 16777216 Hz / 280896.
FRAME_RATE = 4194304 / 70224

A, B, SELECT, START, RIGHT, LEFT, UP, DOWN, R, L = (1 << i for i in range(10))

_lib = None


def lib():
    global _lib
    if _lib is None:
        _lib = C.CDLL(paths.core_library())
        P, S, U8P = C.c_void_p, C.c_size_t, C.POINTER(C.c_uint8)

        def f(name, res, *args):
            fn = getattr(_lib, name)
            fn.restype = res
            fn.argtypes = list(args)

        f("sc_create", P, C.c_char_p, S, C.c_char_p, S, C.c_int)
        f("sc_destroy", None, P)
        f("sc_system", C.c_int, P)
        f("sc_title", C.c_char_p, P)
        f("sc_reset", None, P)
        f("sc_set_keys", None, P, C.c_uint32)
        f("sc_run_frame", None, P)
        f("sc_framebuffer", P, P, C.POINTER(C.c_int), C.POINTER(C.c_int))
        f("sc_audio", S, P, C.POINTER(C.c_int16), S)
        f("sc_save_size", S, P)
        f("sc_save_get", S, P, U8P, S)
        f("sc_save_put", C.c_int, P, C.c_char_p, S)
        f("sc_save_dirty", C.c_int, P)
        f("sc_state_size", S, P)
        f("sc_state_save", S, P, U8P, S)
        f("sc_state_load", C.c_int, P, C.c_char_p, S)
        f("sc_set_rtc_offset", None, P, C.c_int64)
        f("sc_link", C.c_int, C.POINTER(P), C.c_int)
        f("sc_unlink", None, P)
        f("sc_run_frame_linked", None, C.POINTER(P), C.c_int)
    return _lib


def read_rom(path: str) -> bytes:
    """A ROM file, or the first ROM inside a .zip."""
    if path.lower().endswith(".zip"):
        with zipfile.ZipFile(path) as z:
            for name in z.namelist():
                if name.lower().endswith(ROM_EXTS):
                    return z.read(name)
        raise ValueError("no Game Boy or GBA ROM in this zip")
    with open(path, "rb") as fh:
        return fh.read()


def sniff_system(path: str) -> int:
    """Which console a ROM is for, from its header alone (no core needed)."""
    try:
        if path.lower().endswith(".zip"):
            data = read_rom(path)[:0x200]
        else:
            with open(path, "rb") as fh:
                data = fh.read(0x200)
    except (OSError, ValueError, zipfile.BadZipFile):
        return 0
    if len(data) >= 0xC0 and data[0xB2] == 0x96:
        return GBA
    if len(data) >= 0x150 and data[0x104:0x108] == b"\xce\xed\x66\x66":
        return GBC if data[0x143] in (0x80, 0xC0) else GB
    return 0


class Core:
    """One console."""

    def __init__(self, rom: bytes, bios: Optional[bytes] = None, force_dmg: bool = False):
        L = lib()
        self._rom = rom          # the core may keep pointers into it
        self._bios = bios
        self.ptr = L.sc_create(rom, len(rom), bios, len(bios) if bios else 0, int(force_dmg))
        if not self.ptr:
            raise ValueError("this file is not a Game Boy, Game Boy Color or GBA ROM")
        self.system = L.sc_system(self.ptr)
        self.title = (L.sc_title(self.ptr) or b"").decode("latin-1").strip()
        self._w, self._h = C.c_int(), C.c_int()
        self._audio = (C.c_int16 * (AUDIO_RATE // 10 * 2))()
        self.width, self.height = (240, 160) if self.system == GBA else (160, 144)

    def close(self):
        if self.ptr:
            lib().sc_destroy(self.ptr)
            self.ptr = None

    def reset(self):
        lib().sc_reset(self.ptr)

    def set_keys(self, mask: int):
        lib().sc_set_keys(self.ptr, mask)

    def run_frame(self):
        lib().sc_run_frame(self.ptr)

    def framebuffer(self) -> int:
        return lib().sc_framebuffer(self.ptr, C.byref(self._w), C.byref(self._h))

    def audio(self):
        """(pointer, byte count) of the samples made since the last call."""
        n = lib().sc_audio(self.ptr, self._audio, len(self._audio) // 2)
        return self._audio, n * 4

    def save_data(self) -> bytes:
        size = lib().sc_save_size(self.ptr)
        if not size:
            return b""
        buf = (C.c_uint8 * size)()
        got = lib().sc_save_get(self.ptr, buf, size)
        return bytes(buf[:got])

    def load_save(self, data: bytes) -> bool:
        return lib().sc_save_put(self.ptr, data, len(data)) == 0

    def save_dirty(self) -> bool:
        return bool(lib().sc_save_dirty(self.ptr))

    def state(self) -> bytes:
        size = lib().sc_state_size(self.ptr)
        buf = (C.c_uint8 * size)()
        got = lib().sc_state_save(self.ptr, buf, size)
        return bytes(buf[:got])

    def load_state(self, data: bytes) -> bool:
        return lib().sc_state_load(self.ptr, data, len(data)) == 0

    def set_rtc_offset(self, seconds: int):
        lib().sc_set_rtc_offset(self.ptr, int(seconds))


class Group:
    """Consoles cabled together, run in lockstep."""

    def __init__(self, cores: List[Core]):
        self.cores = cores
        self._arr = (C.c_void_p * len(cores))(*[c.ptr for c in cores])
        if lib().sc_link(self._arr, len(cores)) != 0:
            raise ValueError("these games can't be linked (Game Boy and GBA don't mix; "
                             "Game Boy links two players)")

    def run_frame(self):
        lib().sc_run_frame_linked(self._arr, len(self.cores))

    def unlink(self):
        for c in self.cores:
            if c.ptr:
                lib().sc_unlink(c.ptr)
