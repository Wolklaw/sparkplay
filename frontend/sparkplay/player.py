"""The game window(s). One process runs one or more consoles, each in its own window; consoles
started together with --link are cabled together and run in lockstep, so two copies of a game
can trade with each other."""

import ctypes as C
import os
import shutil
import struct
import signal
import sys
import time
import zlib
from typing import List, Optional

from . import APP_ID, APP_NAME, VERSION, core, paths, sdl
from .sdl import SC

FF_SPEED = 6             # fast forward runs this many frames per frame
AUDIO_TARGET = 0.050     # seconds of sound kept queued
TOAST_SECONDS = 2.2

DEFAULT_KEYS = {
    "x": core.A, "z": core.B, "a": core.L, "s": core.R,
    "return": core.START, "backspace": core.SELECT, "rshift": core.SELECT,
    "up": core.UP, "down": core.DOWN, "left": core.LEFT, "right": core.RIGHT,
}

# palette (BotWatch app palette)
BG = (4, 9, 11)
ACCENT = (0x3d, 0xe8, 0xc8)
TEXT = (0xd4, 0xf1, 0xec)
MUTED = (0x6f, 0x9f, 0x98)
CH_A = (0xff, 0x2e, 0x88)
CH_B = (0x22, 0xd8, 0xff)
PINK = (0xff, 0x4d, 0x8d)
SURFACE = (0x0e, 0x1f, 0x22)
SLIP = True             # the ghosts behind text (look.in_game changes these)

HELP = [
    "ESC / P    PAUSE",
    "TAB        FAST FORWARD (HOLD)",
    "F1-F4      LOAD STATE 1-4",
    "SHIFT+F1-4 SAVE STATE 1-4",
    "F11        FULL SCREEN",
    "F12        SCREENSHOT",
    "CTRL+R     RESET (PRESS TWICE)",
    "",
    "X A   Z B   A L   S R",
    "ENTER START   BACKSPACE SELECT",
]


def png_bytes(rgb: bytes, w: int, h: int) -> bytes:
    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def ghost_text(r, x, y, s, colour, scale, ghost=True):
    """8 px text with the magenta/cyan channel slip behind it."""
    S = sdl.lib()
    S.SDL_SetRenderScale(r, scale, scale)
    b = s.encode("ascii", "replace")
    if ghost and SLIP:
        S.SDL_SetRenderDrawColor(r, *CH_A, 200)
        S.SDL_RenderDebugText(r, x / scale - 1, y / scale, b)
        S.SDL_SetRenderDrawColor(r, *CH_B, 200)
        S.SDL_RenderDebugText(r, x / scale + 1, y / scale, b)
    S.SDL_SetRenderDrawColor(r, *colour, 255)
    S.SDL_RenderDebugText(r, x / scale, y / scale, b)
    S.SDL_SetRenderScale(r, 1, 1)


def draw_ui(r, ow: int, oh: int, paused: bool, ff: bool, toast: str, toast_bad: bool,
            help_lines: List[str]) -> None:
    """The pause screen, the fast forward mark and the toast, over whatever is drawn."""
    S = sdl.lib()
    ui = max(1, min(ow, oh) // 240)          # text scale: 8 px font
    if paused:
        S.SDL_SetRenderDrawColor(r, *BG, 215)
        S.SDL_RenderFillRect(r, C.byref(sdl.FRect(0, 0, ow, oh)))
        big = ui * 2
        ghost_text(r, 16 * ui, 16 * ui, "PAUSED", ACCENT, big)
        y = 16 * ui + 8 * big + 12 * ui
        for line in help_lines:
            ghost_text(r, 16 * ui, y, line, TEXT if line else MUTED, ui, ghost=False)
            y += 11 * ui
    elif ff:
        ghost_text(r, ow - 8 * ui * 5, 8 * ui, ">>", ACCENT, ui)
    if toast:
        tw = len(toast) * 8 * ui
        box = sdl.FRect(8 * ui, oh - 26 * ui, tw + 16 * ui, 18 * ui)
        S.SDL_SetRenderDrawColor(r, *BG, 230)
        S.SDL_RenderFillRect(r, C.byref(box))
        ghost_text(r, 16 * ui, oh - 21 * ui, toast, PINK if toast_bad else ACCENT, ui)


def backup_save(path: str) -> None:
    """Keep the last five saves a game started with, in saves/backups."""
    if not os.path.exists(path):
        return
    folder = os.path.join(os.path.dirname(path), "backups")
    os.makedirs(folder, exist_ok=True)
    base = os.path.basename(path)
    shutil.copy2(path, os.path.join(folder, f"{base}.{time.strftime('%Y%m%d-%H%M%S')}"))
    old = sorted(n for n in os.listdir(folder) if n.startswith(base + "."))
    for name in old[:-5]:
        try:
            os.unlink(os.path.join(folder, name))
        except OSError:
            pass


class Player:
    def __init__(self, index: int, rom_path: str, slot: int, settings, total: int, linked: bool):
        S = sdl.lib()
        self.index, self.rom_path, self.slot = index, rom_path, slot
        self.save_file = paths.save_path(rom_path, slot)
        bios = None
        rom = core.read_rom(rom_path)
        if core.sniff_system(rom_path) == core.GBA and settings.get("gba_bios"):
            try:
                with open(settings["gba_bios"], "rb") as fh:
                    bios = fh.read()
            except OSError:
                bios = None
        self.core = core.Core(rom, bios)
        if os.path.exists(self.save_file):
            with open(self.save_file, "rb") as fh:
                data = fh.read()
            if not self.core.load_save(data):
                print(f"spark-play: {self.save_file} doesn't fit this game; not loaded",
                      file=sys.stderr)
            backup_save(self.save_file)
        self.name = paths.stem(rom_path)
        tag = f"  ·  P{index + 1}" if total > 1 else ""
        tag += "  ·  LINKED" if linked else ""
        self.title = f"{self.name}{tag}  —  {APP_NAME}"

        w, h = self.core.width, self.core.height
        scale = settings.get("scale") or (4 if self.core.system != core.GBA else 3)
        self.window = S.SDL_CreateWindow(self.title.encode(), w * scale, h * scale,
                                         sdl.WINDOW_RESIZABLE | sdl.WINDOW_HIGH_PIXEL_DENSITY)
        if not self.window:
            raise RuntimeError("couldn't open a window: " + sdl.error())
        S.SDL_SetWindowMinimumSize(self.window, w, h)
        self.window_id = S.SDL_GetWindowID(self.window)
        self.renderer = S.SDL_CreateRenderer(self.window, None)
        if not self.renderer:
            raise RuntimeError("couldn't start drawing: " + sdl.error())
        S.SDL_SetRenderVSync(self.renderer, 0)
        S.SDL_SetRenderDrawBlendMode(self.renderer, sdl.BLENDMODE_BLEND)
        self.texture = S.SDL_CreateTexture(self.renderer, sdl.PIXELFORMAT_XRGB8888,
                                           sdl.TEXTUREACCESS_STREAMING, w, h)
        S.SDL_SetTextureScaleMode(self.texture, sdl.SCALEMODE_NEAREST)
        spec = sdl.AudioSpec(sdl.AUDIO_S16LE, 2, core.AUDIO_RATE)
        self.stream = S.SDL_OpenAudioDeviceStream(sdl.AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                                  C.byref(spec), None, None)
        if self.stream:
            S.SDL_ResumeAudioStreamDevice(self.stream)
        self.kb_keys = 0
        self.pad_keys = 0
        self.save_due = 0.0
        self.toast, self.toast_until, self.toast_bad = "", 0.0, False
        self.reset_armed = 0.0
        self.fullscreen = False

    # ── saves ──
    def flush_save(self, force: bool = False):
        if self.save_due and (force or time.monotonic() >= self.save_due):
            data = self.core.save_data()
            if data:
                paths.write_atomic(self.save_file, data)
            self.save_due = 0.0

    def poll_save(self):
        if self.core.save_dirty():
            self.save_due = time.monotonic() + 1.0
        self.flush_save()

    def save_state(self, n: int):
        try:
            paths.write_atomic(paths.state_path(self.rom_path, self.slot, n), self.core.state())
            self.say(f"STATE {n} SAVED")
        except OSError as e:
            self.say(f"STATE {n} NOT SAVED: {e.strerror}", bad=True)

    def load_state(self, n: int):
        path = paths.state_path(self.rom_path, self.slot, n)
        try:
            with open(path, "rb") as fh:
                data = fh.read()
        except OSError:
            self.say(f"NO STATE IN SLOT {n}", bad=True)
            return
        if self.core.load_state(data):
            self.say(f"STATE {n} LOADED")
            self.save_due = time.monotonic() + 1.0
        else:
            self.say(f"STATE {n} IS FROM ANOTHER VERSION", bad=True)

    def screenshot(self):
        fb = self.core.framebuffer()
        w, h = self.core.width, self.core.height
        raw = C.string_at(fb, w * h * 4)
        rgb = bytearray(w * h * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = raw[2::4], raw[1::4], raw[0::4]
        os.makedirs(paths.SCREENSHOTS, exist_ok=True)
        name = f"{self.name} {time.strftime('%Y-%m-%d %H-%M-%S')}.png"
        paths.write_atomic(os.path.join(paths.SCREENSHOTS, name), png_bytes(bytes(rgb), w, h))
        self.say("SCREENSHOT SAVED")

    def say(self, text: str, bad: bool = False):
        self.toast, self.toast_until, self.toast_bad = text, time.monotonic() + TOAST_SECONDS, bad

    def toggle_fullscreen(self):
        self.fullscreen = not self.fullscreen
        sdl.lib().SDL_SetWindowFullscreen(self.window, self.fullscreen)

    # ── drawing ──
    def draw(self, paused: bool, ff: bool):
        S, r = sdl.lib(), self.renderer
        w, h = self.core.width, self.core.height
        S.SDL_UpdateTexture(self.texture, None, self.core.framebuffer(), w * 4)
        ow, oh = C.c_int(), C.c_int()
        S.SDL_GetRenderOutputSize(r, C.byref(ow), C.byref(oh))
        ow, oh = ow.value, oh.value
        k = min(ow / w, oh / h)
        if k >= 1:
            k = max(1, int(k)) if k - int(k) < 0.08 else k   # whole-pixel when it's close
        dw, dh = w * k, h * k
        dst = sdl.FRect((ow - dw) / 2, (oh - dh) / 2, dw, dh)
        S.SDL_SetRenderDrawColor(r, *BG, 255)
        S.SDL_RenderClear(r)
        S.SDL_RenderTexture(r, self.texture, None, C.byref(dst))
        toast = self.toast if time.monotonic() < self.toast_until else ""
        draw_ui(r, ow, oh, paused, ff, toast, self.toast_bad, HELP)
        S.SDL_RenderPresent(r)

    def close(self):
        S = sdl.lib()
        self.save_due = self.save_due or time.monotonic()
        try:
            self.flush_save(force=True)
        finally:
            if self.stream:
                S.SDL_DestroyAudioStream(self.stream)
            S.SDL_DestroyTexture(self.texture)
            S.SDL_DestroyRenderer(self.renderer)
            S.SDL_DestroyWindow(self.window)
            self.core.close()


class Session:
    def __init__(self, roms: List[str], slots: List[int], link: bool, settings):
        S = sdl.lib()
        S.SDL_SetAppMetadata(APP_NAME.encode(), VERSION.encode(), APP_ID.encode())
        S.SDL_SetHint(b"SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR", b"1")
        if not S.SDL_Init(sdl.INIT_VIDEO | sdl.INIT_AUDIO | sdl.INIT_GAMEPAD):
            raise RuntimeError("SDL didn't start: " + sdl.error())
        self.settings = settings
        keymap = dict(DEFAULT_KEYS)
        self.keys = {SC[k]: v for k, v in keymap.items() if k in SC}
        self.players: List[Player] = []
        linked = link and len(roms) > 1
        for i, rom in enumerate(roms):
            self.players.append(Player(i, rom, slots[i] if i < len(slots) else i + 1,
                                       settings, len(roms), linked))
        self.group: Optional[core.Group] = None
        if linked:
            self.group = core.Group([p.core for p in self.players])
            for p in self.players:
                p.say("LINK CABLE CONNECTED")
        self.focus: Optional[Player] = self.players[0]
        self.pads: List[int] = []          # joystick ids, in the order they were plugged in
        self.pad_handles = {}
        self.paused = False
        self.ff_key = self.ff_pad = False
        self.running = True
        self.cursor = sdl.Cursor()
        self.audible: Optional[Player] = None

    # ── input ──
    def by_window(self, wid) -> Optional[Player]:
        for p in self.players:
            if p.window_id == wid:
                return p
        return None

    def pad_player(self, jid) -> Optional[Player]:
        if len(self.pads) <= 1 or len(self.players) == 1 or jid not in self.pads:
            return self.focus or self.players[0]
        i = self.pads.index(jid)
        return self.players[i] if i < len(self.players) else (self.focus or self.players[0])

    def pad_bits(self, button) -> int:
        nin = self.settings.get("nintendo_buttons", True)
        table = {
            sdl.PAD_EAST: core.A if nin else core.B, sdl.PAD_SOUTH: core.B if nin else core.A,
            sdl.PAD_NORTH: core.A if not nin else 0, sdl.PAD_WEST: core.B if nin else 0,
            sdl.PAD_START: core.START, sdl.PAD_BACK: core.SELECT,
            sdl.PAD_LSHOULDER: core.L, sdl.PAD_RSHOULDER: core.R,
            sdl.PAD_UP: core.UP, sdl.PAD_DOWN: core.DOWN,
            sdl.PAD_LEFT: core.LEFT, sdl.PAD_RIGHT: core.RIGHT,
        }
        return table.get(button, 0)

    def hotkey(self, p: Player, scancode: int, mod: int) -> bool:
        name = sdl.SC_NAME.get(scancode)
        if name in ("escape", "p"):
            self.paused = not self.paused
            return True
        if name and name.startswith("f") and name[1:].isdigit():
            n = int(name[1:])
            if 1 <= n <= 4:
                (p.save_state if mod & sdl.KMOD_SHIFT else p.load_state)(n)
                return True
            if n == 11:
                p.toggle_fullscreen()
                return True
            if n == 12:
                p.screenshot()
                return True
        if name == "return" and mod & sdl.KMOD_ALT:
            p.toggle_fullscreen()
            return True
        if name == "r" and mod & sdl.KMOD_CTRL:
            now = time.monotonic()
            if now < p.reset_armed:
                p.core.reset()
                p.reset_armed = 0.0
                p.say("RESET")
            else:
                p.reset_armed = now + 2.0
                p.say("PRESS CTRL+R AGAIN TO RESET", bad=True)
            return True
        return False

    def events(self):
        S = sdl.lib()
        self.cursor.rest()
        ev = sdl.Event()
        while S.SDL_PollEvent(C.byref(ev)):
            t = ev.type
            self.cursor.event(t)
            if t == sdl.EVENT_QUIT:
                self.running = False
            elif t == sdl.EVENT_WINDOW_CLOSE_REQUESTED:
                p = self.by_window(ev.u32(16))
                if p:
                    self.remove(p)
            elif t == sdl.EVENT_WINDOW_FOCUS_GAINED:
                p = self.by_window(ev.u32(16))
                if p:
                    self.focus = p
            elif t == sdl.EVENT_WINDOW_FOCUS_LOST:
                p = self.by_window(ev.u32(16))
                if p:
                    p.kb_keys = 0           # no stuck keys when focus moves
                    if self.focus is p:
                        self.focus = None
                self.ff_key = False
            elif t in (sdl.EVENT_KEY_DOWN, sdl.EVENT_KEY_UP):
                down = t == sdl.EVENT_KEY_DOWN
                p = self.by_window(ev.u32(16)) or self.focus
                code, mod, repeat = ev.u32(24), ev.u16(32), ev.u8(37)
                if code == SC["tab"]:
                    self.ff_key = down
                    continue
                if p is None:
                    continue
                if down and not repeat and self.hotkey(p, code, mod):
                    continue
                bit = self.keys.get(code, 0)
                if bit and not (mod & (sdl.KMOD_CTRL | sdl.KMOD_ALT)):
                    p.kb_keys = (p.kb_keys | bit) if down else (p.kb_keys & ~bit)
            elif t == sdl.EVENT_GAMEPAD_ADDED:
                jid = ev.u32(16)
                if jid not in self.pad_handles:
                    h = S.SDL_OpenGamepad(jid)
                    if h:
                        self.pad_handles[jid] = h
                        self.pads.append(jid)
                        name = (S.SDL_GetGamepadName(h) or b"CONTROLLER").decode("utf-8", "replace")
                        target = self.pad_player(jid)
                        if target:
                            target.say(f"{name[:28].upper()} CONNECTED")
            elif t == sdl.EVENT_GAMEPAD_REMOVED:
                jid = ev.u32(16)
                h = self.pad_handles.pop(jid, None)
                if h:
                    S.SDL_CloseGamepad(h)
                if jid in self.pads:
                    self.pads.remove(jid)
                for p in self.players:
                    p.pad_keys = 0
            elif t in (sdl.EVENT_GAMEPAD_BUTTON_DOWN, sdl.EVENT_GAMEPAD_BUTTON_UP):
                down = t == sdl.EVENT_GAMEPAD_BUTTON_DOWN
                jid, button = ev.u32(16), ev.u8(20)
                p = self.pad_player(jid)
                if button == sdl.PAD_GUIDE:
                    if down:
                        self.paused = not self.paused
                    continue
                bit = self.pad_bits(button)
                if p and bit:
                    p.pad_keys = (p.pad_keys | bit) if down else (p.pad_keys & ~bit)
            elif t == sdl.EVENT_GAMEPAD_AXIS_MOTION:
                jid, axis, value = ev.u32(16), ev.u8(20), ev.i16(24)
                p = self.pad_player(jid)
                if p is None:
                    continue
                if axis == sdl.AXIS_RTRIGGER:
                    self.ff_pad = value > 16000
                elif axis in (sdl.AXIS_LEFTX, sdl.AXIS_LEFTY):
                    lo, hi = (core.LEFT, core.RIGHT) if axis == sdl.AXIS_LEFTX else (core.UP, core.DOWN)
                    p.pad_keys &= ~(lo | hi)
                    if value < -16000:
                        p.pad_keys |= lo
                    elif value > 16000:
                        p.pad_keys |= hi

    def remove(self, p: Player):
        if self.group:
            self.group.unlink()
            self.group = None
            rest = [q for q in self.players if q is not p]
            if len(rest) >= 2:
                try:
                    self.group = core.Group([q.core for q in rest])
                except ValueError:
                    self.group = None
            for q in rest:
                q.say("LINK CABLE CONNECTED" if self.group else "LINK CABLE UNPLUGGED", bad=not self.group)
        self.players.remove(p)
        if self.focus is p:
            self.focus = None
        if self.audible is p:
            self.audible = None
        p.close()
        if not self.players:
            self.running = False

    # ── main loop ──
    def step(self, frames: int, sound: bool):
        for _ in range(frames):
            for p in self.players:
                keys = p.kb_keys | p.pad_keys
                # opposite directions at once break some games
                if keys & core.LEFT and keys & core.RIGHT:
                    keys &= ~(core.LEFT | core.RIGHT)
                if keys & core.UP and keys & core.DOWN:
                    keys &= ~(core.UP | core.DOWN)
                p.core.set_keys(keys)
            if self.group:
                self.group.run_frame()
            else:
                for p in self.players:
                    p.core.run_frame()
            S = sdl.lib()
            for p in self.players:
                buf, n = p.core.audio()
                if sound and p.stream and n and (self.settings.get("audio_all_windows")
                                                or p is self.audible):
                    S.SDL_PutAudioStreamData(p.stream, buf, n)

    def run(self):
        S = sdl.lib()
        base = 1.0 / core.FRAME_RATE
        next_t = time.perf_counter()
        while self.running:
            self.events()
            if not self.running:
                break
            audible = self.focus or self.audible or self.players[0]
            if audible is not self.audible:
                for p in self.players:
                    if p is not audible and p.stream and not self.settings.get("audio_all_windows"):
                        S.SDL_ClearAudioStream(p.stream)
                self.audible = audible
            ff = self.ff_key or self.ff_pad
            if not self.paused:
                self.step(FF_SPEED if ff else 1, sound=not ff)
                for p in self.players:
                    p.poll_save()
            else:
                for p in self.players:
                    p.flush_save()
            for p in self.players:
                p.draw(self.paused, ff)
            # pacing: the console's frame rate, nudged by how much sound is queued so the
            # sound never runs dry or piles up
            dt = base
            a = self.audible
            if a and a.stream and not self.paused and not ff:
                queued = S.SDL_GetAudioStreamQueued(a.stream) / (4 * core.AUDIO_RATE)
                dt *= 1 + max(-0.01, min(0.01, (queued - AUDIO_TARGET) * 0.4))
            if self.paused:
                dt = 1 / 30
            next_t += dt
            now = time.perf_counter()
            if next_t - now > 0:
                S.SDL_DelayPrecise(int((next_t - now) * 1e9))
            elif now - next_t > 0.1:
                next_t = now
        for p in list(self.players):
            p.close()
        for h in self.pad_handles.values():
            S.SDL_CloseGamepad(h)
        S.SDL_Quit()


def main(roms: List[str], slots: List[int], link: bool) -> int:
    settings = paths.load_settings()
    try:
        session = Session(roms, slots, link, settings)
    except (OSError, ValueError, RuntimeError) as e:
        print(f"spark-play: {e}", file=sys.stderr)
        return 1
    # Ctrl+C, logout or kill: leave the loop normally so every save is written
    def stop(_sig, _frame):
        session.running = False
    for sig in paths.stop_signals():
        signal.signal(sig, stop)
    session.run()
    return 0
