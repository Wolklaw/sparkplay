"""Spark Play's own N64 core (core/n64, built as libspark64) through ctypes.

See core/spark64.h for what each call does."""

import ctypes as C
import os
import sys
from typing import Optional, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
WINDOWS = sys.platform == "win32"
LIB_NAME = "spark64.dll" if WINDOWS else "libspark64.so"

AUDIO_RATE = 48000
STICK_MAX = 80          # how far a real N64 stick reaches each way (the core takes up to 127)

A, B, Z, START = 1 << 15, 1 << 14, 1 << 13, 1 << 12
DUP, DDOWN, DLEFT, DRIGHT = 1 << 11, 1 << 10, 1 << 9, 1 << 8
L, R = 1 << 5, 1 << 4
CUP, CDOWN, CLEFT, CRIGHT = 1 << 3, 1 << 2, 1 << 1, 1 << 0
# s64_set_enhancement switches (core/spark64.h)
(ENH_FREECAM, ENH_CAM_INVERT_X, ENH_CAM_INVERT_Y, ENH_CAM_SPEED, ENH_CAM_IDLE, ENH_FAST_TEXT,
 ENH_NO_SHAKE, ENH_NO_LOWHP_BEEP, ENH_SKIP_INTRO, ENH_NO_NAVI_CALL, ENH_FAST_CHESTS,
 ENH_DPAD_MENUS, ENH_FAST_SONGS, ENH_FAST_TRANSFORM, ENH_SKIP_AREA_INTROS,
 ENH_DPAD_EQUIP, ENH_DPAD_ITEMS, ENH_FULL_DETAIL_LINK, ENH_REMEMBER_SAVE, ENH_FAR_ACTORS,
 ENH_FAST_PUSH, ENH_MUSIC_VOL, ENH_SFX_VOL, ENH_AUTOSAVE,
 ENH_INF_HEALTH, ENH_INF_MAGIC, ENH_INF_AMMO, ENH_INF_RUPEES, ENH_SKIP_CUTSCENES,
 ENH_MM_MASK, ENH_LINK_SIZE, ENH_ALL_TOKENS, ENH_INF_KEYS) = range(33)

# Majora's Mask's masks by their number there (ENH_MM_MASK value - 1)
MM_MASK_NAMES = ("Mask of Truth", "Kafei's Mask", "All-Night Mask", "Bunny Hood", "Keaton Mask",
                 "Garo's Mask", "Romani's Mask", "Circus Leader's Mask", "Postman's Hat",
                 "Couple's Mask", "Great Fairy's Mask", "Gibdo Mask", "Don Gero's Mask",
                 "Kamaro's Mask", "Captain's Hat", "Stone Mask", "Bremen Mask", "Blast Mask",
                 "Mask of Scents", "Giant's Mask", "Fierce Deity's Mask", "Goron Mask",
                 "Zora Mask", "Deku Mask")
LINK_SIZES = (25, 50, 75, 100, 125, 150, 200, 300)   # ENH_LINK_SIZE steps the menus offer
# The masks the core draws from a Majora's Mask US ROM: all but the Bunny Hood (4) and the Great
# Fairy's Mask (11), whose models the game animates each frame (core/n64/mm_masks.c)
MM_MASKS_DRAWN = tuple(i for i in range(1, 25) if i not in (4, 11))
# The ones that do something, as in Majora's Mask: the Bunny Hood (runs half again as fast; not
# drawn, so it needs no Majora's Mask ROM), the Blast Mask (B: an explosion at Link's face) and the
# Giant's Mask (twice the size, up to 300%)
MM_MASK_BUNNY = 4
MM_MASKS_WORKING = (4, 18, 20)
MM_MASKS_OFFERED = tuple(sorted(MM_MASKS_DRAWN + (MM_MASK_BUNNY,)))

SAVE_EXT = {1: ".eep", 2: ".eep", 3: ".sra", 4: ".fla"}

# A cartridge image starts with this word in one of three byte orders
MAGICS = {b"\x80\x37\x12\x40": "z64", b"\x37\x80\x40\x12": "v64", b"\x40\x12\x37\x80": "n64"}

HOOK_FN = C.CFUNCTYPE(C.c_int, C.c_int)

_lib = None


def library_path() -> Optional[str]:
    for cand in (os.environ.get("SPARK_PLAY_N64_CORE", ""), os.path.join(HERE, LIB_NAME),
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
        P, S, U32, I = C.c_void_p, C.c_size_t, C.c_uint32, C.c_int

        def f(name, res, *args):
            fn = getattr(_lib, name)
            fn.restype = res
            fn.argtypes = list(args)

        f("s64_open", P, C.c_char_p, C.c_char_p, I)
        f("s64_close", None, P)
        f("s64_title", C.c_char_p, P)
        f("s64_game_code", C.c_char_p, P)
        f("s64_rom_version", I, P)
        f("s64_cic", I, P)
        f("s64_set_verbose", None, P, I)
        f("s64_save_type", I, P)
        f("s64_save_put", I, P, C.c_char_p, U32)
        f("s64_save_dirty", I, P)
        f("s64_save_get", S, P, C.POINTER(C.c_uint8), S)
        f("s64_set_input", None, P, I, U32, I, I)
        f("s64_set_pads", None, P, I)
        f("s64_set_rumble_pak", None, P, I)
        f("s64_rumble", I, P, I)
        f("s64_run_frame", None, P)
        f("s64_frame_rate", C.c_double, P)
        f("s64_screen", C.POINTER(C.c_uint32), P, C.POINTER(I), C.POINTER(I))
        f("s64_audio", S, P, C.POINTER(C.c_int16), S)
        f("s64_stretch", S, C.POINTER(C.c_int16), C.POINTER(C.c_int16), S, C.POINTER(C.c_int16), I)
        f("s64_halt_reason", C.c_char_p, P)
        f("s64_state_get", S, P, C.POINTER(C.c_uint8), S)
        f("s64_state_load", I, P, C.c_char_p, S)
        f("s64_reset", None, P)
        f("s64_rec_load", I, P, C.c_char_p, C.c_char_p, I)
        f("s64_rec_mode", None, P, I)
        f("s64_rec_stats", None, P, C.POINTER(C.c_uint64), C.POINTER(C.c_uint64),
          C.POINTER(C.c_uint64))
        f("s64_hle_enable", I, P, P, I, C.c_char_p, I)
        f("s64_hle_disable", None, P)
        f("s64_hle_active", I, P)
        f("s64_hle_stats", None, P, C.POINTER(C.c_uint64), I)
        f("s64_hle_scanout", I, P, C.POINTER(U32), C.POINTER(I), C.POINTER(I), C.POINTER(I),
          C.POINTER(I))
        f("s64_hle_present", I, P, I, I, C.c_float, C.c_float, C.c_float, C.c_float, I,
          C.POINTER(C.c_float))
        f("s64_hle_overlay", None, P, P, I, I)
        f("s64_hle_set_scale", I, P, I)
        f("s64_hle_set_msaa", I, P, I)
        f("s64_hle_set_interpolation", I, P, I)
        f("s64_widescreen", I, P, I)
        f("s64_set_enhancement", I, P, I, I)
        f("s64_get_enhancement", I, P, I)
        f("s64_set_aux_stick", None, P, I, I)
        f("s64_cam_steered", C.c_uint, P)
        f("s64_navi_muted", C.c_uint, P)
        f("s64_navi_unforced", C.c_uint, P)
        f("s64_chest_flips", C.c_uint, P)
        f("s64_dpad_frames", C.c_uint, P)
        f("s64_aim_frames", C.c_uint, P)
        f("s64_song_skips", C.c_uint, P)
        f("s64_xf_skips", C.c_uint, P)
        f("s64_intro_skips", C.c_uint, P)
        f("s64_cs_skips", C.c_uint, P)
        f("s64_rushing", C.c_int, P)
        f("s64_set_draw_skip", None, P, C.c_int)
        f("s64_autosaves", C.c_uint, P)
        f("s64_cheat_refills", C.c_uint, P)
        f("s64_set_mm_rom", C.c_uint, P, C.c_char_p, C.c_size_t)
        f("s64_mask_draws", C.c_uint, P)
        f("s64_menu_up", I, P)
        f("s64_equip_swaps", C.c_uint, P)
        f("s64_dpad_equip", I, P)
        f("s64_item_uses", C.c_uint, P)
        f("s64_lod_forced", C.c_uint, P)
        f("s64_far_drawn", C.c_uint, P)
        f("s64_push_steps", C.c_uint, P)
        f("s64_vol_writes", C.c_uint, P)
        f("s64_seq_player", C.c_uint, P, I)
        f("s64_in_play", I, P)
        f("s64_ram", P, P)
        f("s64_rom", P, P, C.POINTER(U32))
        f("s64_hook", I, P, U32, C.POINTER(U32), I, I, HOOK_FN, I)
        f("s64_reg", U32, P, I)
        f("s64_reg_set", None, P, I, U32)
        f("s64_hle_read_scan", I, P, C.POINTER(U32), S, C.POINTER(I), C.POINTER(I))
    return _lib


def to_z64(data: bytes) -> bytes:
    """A cartridge image in the console's own byte order (big-endian, .z64)."""
    kind = MAGICS.get(data[:4])
    if kind == "v64":
        b = bytearray(data[: len(data) & ~1])
        b[0::2], b[1::2] = b[1::2], b[0::2]
        return bytes(b)
    if kind == "n64":
        b = bytearray(data[: len(data) & ~3])
        b[0::4], b[1::4], b[2::4], b[3::4] = b[3::4], b[2::4], b[1::4], b[0::4]
        return bytes(b)
    return data


def header(path: str) -> Optional[Tuple[str, str, int, str]]:
    """(internal name, game code like "CZLE", revision, checksum) of an N64 cartridge image, or
    None if the file doesn't start with an N64 header."""
    try:
        with open(path, "rb") as fh:
            head = fh.read(0x40)
    except OSError:
        return None
    if len(head) < 0x40 or head[:4] not in MAGICS:
        return None
    head = to_z64(head)
    name = head[0x20:0x34].decode("ascii", "replace").strip(" \0")
    code = head[0x3B:0x3F].decode("ascii", "replace")
    return name, code, head[0x3F], head[0x10:0x18].hex()


def mm_rom_path(settings) -> Optional[str]:
    """The player's Majora's Mask (N64 US) ROM, for its masks in Ocarina of Time: Temple of
    Time's own ("roms" "mm"), else the first one in the game folders (two levels down)."""
    get = settings.get if hasattr(settings, "get") else (lambda k, d=None: d)
    roms = get("roms", {})
    path = roms.get("mm") if isinstance(roms, dict) else None
    if isinstance(path, str) and os.path.isfile(path):
        return path
    looked = 0
    for top in get("rom_dirs", []) or []:
        if not isinstance(top, str) or not os.path.isdir(top):
            continue
        for here, dirs, files in os.walk(top):
            if here[len(top):].count(os.sep) >= 2:
                dirs[:] = []
            for f in sorted(files):
                if not f.lower().endswith((".z64", ".n64", ".v64")):
                    continue
                looked += 1
                if looked > 2000:
                    return None
                full = os.path.join(here, f)
                head = header(full)
                if head and head[1] == "NZSE" and head[2] == 0:
                    return full
    return None


class Core64:
    """One console running one game."""

    def __init__(self, path: str, verbose: bool = False):
        L = lib()
        err = C.create_string_buffer(256)
        self.h = L.s64_open(path.encode("utf-8"), err, len(err))
        if not self.h:
            raise ValueError(err.value.decode("utf-8", "replace") or "the N64 core can't run it")
        if verbose:
            L.s64_set_verbose(self.h, 1)
        self.L = L
        self.audio_buf = (C.c_int16 * (2 * 8192))()
        self.longer_buf = (C.c_int16 * (2 * (8192 + 1024)))()
        self.audio_past = (C.c_int16 * (2 * 1024))()
        self._w, self._h = C.c_int(), C.c_int()

    @property
    def title(self) -> str:
        return (self.L.s64_title(self.h) or b"").decode("ascii", "replace")

    @property
    def game_code(self) -> str:
        return (self.L.s64_game_code(self.h) or b"").decode("ascii", "replace")

    @property
    def save_ext(self) -> Optional[str]:
        return SAVE_EXT.get(self.L.s64_save_type(self.h))

    def load_save(self, data: bytes) -> bool:
        return self.L.s64_save_put(self.h, data, len(data)) == 0

    def save_dirty(self) -> bool:
        return bool(self.L.s64_save_dirty(self.h))

    def save_data(self) -> bytes:
        n = self.L.s64_save_get(self.h, None, 0)
        if not n:
            return b""
        buf = (C.c_uint8 * n)()
        got = self.L.s64_save_get(self.h, buf, n)
        return bytes(buf) if got == n else b""

    def state_data(self) -> bytes:
        n = self.L.s64_state_get(self.h, None, 0)
        if not n:
            return b""
        buf = (C.c_uint8 * n)()
        got = self.L.s64_state_get(self.h, buf, n)
        return bytes(buf) if got == n else b""

    def load_state(self, data: bytes) -> bool:
        return self.L.s64_state_load(self.h, data, len(data)) == 0

    def set_input(self, port: int, buttons: int, stick=(0, 0)) -> None:
        self.L.s64_set_input(self.h, port, buttons, int(stick[0]), int(stick[1]))

    def set_pads(self, mask: int) -> None:
        self.L.s64_set_pads(self.h, mask)

    def set_rumble_pak(self, on: bool) -> None:
        self.L.s64_set_rumble_pak(self.h, 1 if on else 0)

    def rumble(self, port: int = 0) -> float:
        """How much of the time since the last call the Rumble Pak's motor ran, 0 to 1."""
        return self.L.s64_rumble(self.h, port) / 1000.0

    def run_frame(self) -> None:
        self.L.s64_run_frame(self.h)

    # For shared seeds (shared.py): the console's memory, by its own addresses, between frames.

    def in_play(self) -> bool:
        return bool(self.L.s64_in_play(self.h))

    def mem_get(self, addr: int, n: int) -> bytes:
        return C.string_at(self.L.s64_ram(self.h) + (addr & 0x7FFFFF), n)

    def mem_put(self, addr: int, data: bytes) -> None:
        C.memmove(self.L.s64_ram(self.h) + (addr & 0x7FFFFF), data, len(data))

    def rom_get(self, at: int, n: int) -> bytes:
        """Some of the cartridge, as far as it goes."""
        size = C.c_uint32()
        rom = self.L.s64_rom(self.h, C.byref(size))
        return C.string_at(rom + at, max(0, min(n, size.value - at)))

    def hook(self, addr: int, words, fn, ovl: bool = False) -> None:
        """Calls fn() whenever the game calls addr, if the instruction words there are these (see
        s64_hook). A true result skips the game's function. Exceptions are printed and count as
        None, so a mistake in fn can't stop the game."""
        def call(_):
            try:
                return 1 if fn() else 0
            except Exception:
                import traceback
                traceback.print_exc()
                return 0
        cb = HOOK_FN(call)
        self.__dict__.setdefault("_hooks", []).append(cb)     # ctypes doesn't keep it alive
        arr = (C.c_uint32 * 4)(*words)
        if self.L.s64_hook(self.h, addr, arr, len(words), int(ovl), cb, 0):
            raise RuntimeError("no room for the hook at %08x" % addr)

    def reg(self, i: int) -> int:
        return self.L.s64_reg(self.h, i)

    def set_reg(self, i: int, v: int) -> None:
        self.L.s64_reg_set(self.h, i, v & 0xFFFFFFFF)

    def frame_rate(self) -> float:
        return self.L.s64_frame_rate(self.h)

    def screen(self):
        """(pointer to 0x00RRGGBB pixels, width, height)."""
        p = self.L.s64_screen(self.h, C.byref(self._w), C.byref(self._h))
        return p, self._w.value, self._h.value

    def audio(self):
        """(buffer, bytes) of the sound made since the last call."""
        n = self.L.s64_audio(self.h, self.audio_buf, 8192)
        return self.audio_buf, n * 4

    def stretch(self, size: int, longer: bool):
        """What audio() gave, or, when the game isn't keeping up, a little more of it."""
        n = self.L.s64_stretch(self.audio_past, self.audio_buf, size // 4, self.longer_buf, longer)
        return self.longer_buf, n * 4

    def halt_reason(self) -> Optional[str]:
        r = self.L.s64_halt_reason(self.h)
        return r.decode("utf-8", "replace") if r is not None else None

    def reset(self) -> None:
        self.L.s64_reset(self.h)

    # ── native code (tools/n64rec): a translation built from this game's own ROM ──
    def rec_load(self, path: str) -> Optional[str]:
        """Loads a translation and runs translated blocks from the next frame (the rest is
        interpreted, as before); None when it's on, else why not. Safe between frames, in a
        game that is already running."""
        err = C.create_string_buffer(256)
        if self.L.s64_rec_load(self.h, path.encode("utf-8"), err, len(err)) != 0:
            return err.value.decode("utf-8", "replace") or "the translation wouldn't load"
        self.L.s64_rec_mode(self.h, 2)
        return None

    def rec_off(self) -> None:
        self.L.s64_rec_mode(self.h, 0)

    def rec_stats(self) -> Tuple[int, int]:
        """(instructions run natively, instructions interpreted) since the translation loaded."""
        n, i, k = C.c_uint64(), C.c_uint64(), C.c_uint64()
        self.L.s64_rec_stats(self.h, C.byref(n), C.byref(i), C.byref(k))
        return n.value, i.value

    # ── the GPU path (core/n64/hle.h): needs an OpenGL 3.3 context current on this thread ──
    def hle_enable(self, get_proc: int, scale: int = 1) -> Optional[str]:
        """Turns the GPU path on; None when it is on, else why it couldn't be."""
        err = C.create_string_buffer(512)
        if self.L.s64_hle_enable(self.h, get_proc, scale, err, len(err)) != 0:
            return err.value.decode("utf-8", "replace") or "the GPU path didn't start"
        return None

    def hle_disable(self) -> None:
        self.L.s64_hle_disable(self.h)

    def hle_active(self) -> bool:
        return bool(self.L.s64_hle_active(self.h))

    def hle_tasks(self) -> int:
        """Display lists the GPU path has drawn; stays 0 when it doesn't know the game's
        graphics microcode and the software RDP draws instead."""
        st = (C.c_uint64 * 1)()
        self.L.s64_hle_stats(self.h, st, 1)
        return st[0]

    def hle_present(self, ww: int, wh: int, rect, linear: bool = True,
                    bg=(0.0, 0.0, 0.0)) -> int:
        """Clears the window to bg and draws the console's picture into rect (x, y, w, h in
        window pixels); 1 if it came straight from the GPU's own image, 0 if from the console's
        copy in memory. The caller swaps."""
        c = (C.c_float * 3)(*bg)
        return self.L.s64_hle_present(self.h, ww, wh, rect[0], rect[1], rect[2], rect[3],
                                      int(linear), c)

    def widescreen(self, on: bool) -> bool:
        """16:9 for Ocarina of Time (US GameCube disc and its Master Quest, N64 1.0) and Majora's
        Mask (US), from the next frame; True when the game is one the hook knows and it's on.
        The picture is then 4:3 pixels the caller must stretch to 16:9 (the HUD is squeezed to
        match, GPU path only)."""
        return bool(self.L.s64_widescreen(self.h, int(on)))

    # ── game enhancements (core/n64/oot_enh.c): OoT GC US / MQ / N64 1.0, MM US ──
    def set_enhancement(self, which: int, value: int) -> bool:
        """One of the ENH_ switches, from the next frame; True when it applies to this game."""
        return bool(self.L.s64_set_enhancement(self.h, which, int(value)))

    def get_enhancement(self, which: int) -> int:
        return self.L.s64_get_enhancement(self.h, which)

    def set_aux_stick(self, x: int, y: int) -> None:
        """The second stick (the free camera), in N64 stick units, up positive."""
        self.L.s64_set_aux_stick(self.h, int(x), int(y))

    def cam_steered(self) -> int:
        """Game updates the free camera has steered, for tests."""
        return self.L.s64_cam_steered(self.h)

    def navi_muted(self) -> int:
        """Navi's (Tatl's) calls kept quiet so far, for tests."""
        return self.L.s64_navi_muted(self.h)

    def navi_unforced(self) -> int:
        """Navi's forced talks made optional (C-up) so far, for tests."""
        return self.L.s64_navi_unforced(self.h)

    def chest_flips(self) -> int:
        """Chest openings switched to the short one so far, for tests."""
        return self.L.s64_chest_flips(self.h)

    def dpad_frames(self) -> int:
        """Frames the D-pad moved a menu cursor as the stick so far, for tests."""
        return self.L.s64_dpad_frames(self.h)

    def aim_frames(self) -> int:
        """Frames the right stick aimed (first person, bow, slingshot...) so far, for tests."""
        return self.L.s64_aim_frames(self.h)

    def song_skips(self) -> int:
        """Song playbacks ENH_FAST_SONGS cut short so far, for tests."""
        return self.L.s64_song_skips(self.h)

    def xf_skips(self) -> int:
        """Mask transformations ENH_FAST_TRANSFORM cut short so far, for tests."""
        return self.L.s64_xf_skips(self.h)

    def intro_skips(self) -> int:
        """First-visit area camera pans ENH_SKIP_AREA_INTROS cut short so far, for tests."""
        return self.L.s64_intro_skips(self.h)

    def rushing(self) -> bool:
        """A cutscene is being run through (ENH_SKIP_CUTSCENES)."""
        return bool(self.L.s64_rushing(self.h))

    def draw_skip(self, on: bool):
        """Run frames without drawing or sound, many times faster."""
        self.L.s64_set_draw_skip(self.h, int(on))

    def cs_skips(self) -> int:
        """Cutscenes ENH_SKIP_CUTSCENES jumped or ran through so far, for tests."""
        return self.L.s64_cs_skips(self.h)

    def autosaves(self) -> int:
        """Saves ENH_AUTOSAVE wrote so far, for tests."""
        return self.L.s64_autosaves(self.h)

    def cheat_refills(self) -> int:
        """Values the cheats (ENH_INF_*) filled back up so far, for tests."""
        return self.L.s64_cheat_refills(self.h)

    def set_mm_rom(self, data: bytes) -> int:
        """A Majora's Mask N64 US ROM (any byte order) for ENH_MM_MASK in Ocarina of Time: its
        masks' models are read out of it. Returns a bit per mask number - 1 that can be drawn
        (0 when it isn't that ROM). Only Ocarina of Time takes ENH_MM_MASK."""
        return self.L.s64_set_mm_rom(self.h, data, len(data))

    def mask_draws(self) -> int:
        """Majora's Mask masks ENH_MM_MASK drew on Link so far, for tests."""
        return self.L.s64_mask_draws(self.h)

    def menu_up(self) -> bool:
        """True while ENH_DPAD_MENUS is on and the game shows a menu (the pause menu, the file
        select), as of the last frame run."""
        return bool(self.L.s64_menu_up(self.h))

    def equip_swaps(self) -> int:
        """Boots and tunic changes ENH_DPAD_EQUIP made so far, for tests."""
        return self.L.s64_equip_swaps(self.h)

    def item_uses(self) -> int:
        """Items ENH_DPAD_ITEMS used so far, for tests."""
        return self.L.s64_item_uses(self.h)

    def lod_forced(self) -> int:
        """Low-detail draws of Link ENH_FULL_DETAIL_LINK turned full-detail so far, for tests."""
        return self.L.s64_lod_forced(self.h)

    def far_drawn(self) -> int:
        """Actor draws ENH_FAR_ACTORS added past the draw distance so far, for tests."""
        return self.L.s64_far_drawn(self.h)

    def push_steps(self) -> int:
        """Block push steps ENH_FAST_PUSH sped up so far, for tests."""
        return self.L.s64_push_steps(self.h)

    def vol_writes(self) -> int:
        """Volumes ENH_MUSIC_VOL and ENH_SFX_VOL changed so far, for tests."""
        return self.L.s64_vol_writes(self.h)

    def seq_player(self, idx: int) -> int:
        """The RDRAM address of a sound sequence player the volume hook has seen (0 music,
        2 effects), or 0. For tests."""
        return self.L.s64_seq_player(self.h, idx)

    def dpad_equip(self) -> bool:
        """True while ENH_DPAD_EQUIP (Ocarina of Time) or ENH_DPAD_ITEMS (Majora's Mask) is on
        and the game has it, or the game has a D-pad of its own (an OoT Randomizer seed): the
        pad's D-pad should then be the N64 D-pad in play too. False while a text box or the ocarina
        is up, so the host's own D-pad bindings (the ocarina's notes) apply there."""
        return bool(self.L.s64_dpad_equip(self.h))

    def hle_scale(self, scale: int) -> int:
        """The render scale (1..8), between frames; returns the one in use."""
        return self.L.s64_hle_set_scale(self.h, scale)

    def hle_msaa(self, samples: int) -> int:
        """Anti-aliasing of the scaled picture: samples per pixel (0 off, 2, 4, 8); returns the
        number in use, lower if the driver can't do more, -1 with the fast GPU off."""
        return self.L.s64_hle_set_msaa(self.h, samples)

    def hle_interp(self, on: bool) -> int:
        """In-between pictures (fast GPU): a game drawing 20 or 30 frames a second is shown at
        60, each moving vertex placed between where it was and where it is. Between frames."""
        return self.L.s64_hle_set_interpolation(self.h, 1 if on else 0)

    def hle_read_scan(self, scale: int):
        """The picture at the render scale as (RGBA bytes, w, h), or None when the GPU's own
        image isn't the current one (the caller then uses the console's copy)."""
        cap = 640 * 240 * scale * scale
        buf = (C.c_uint32 * cap)()
        w, h = C.c_int(), C.c_int()
        if not self.L.s64_hle_read_scan(self.h, buf, cap, C.byref(w), C.byref(h)):
            return None
        return bytes(memoryview(buf).cast("B")[:w.value * h.value * 4]), w.value, h.value

    def hle_overlay(self, ptr, w: int = 0, h: int = 0) -> None:
        """An image over the whole window (premultiplied BGRA); None takes it away."""
        self.L.s64_hle_overlay(self.h, ptr, w, h)

    def close(self) -> None:
        if self.h:
            self.L.s64_close(self.h)
            self.h = None
