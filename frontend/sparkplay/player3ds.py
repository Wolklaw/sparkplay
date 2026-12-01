"""A 3DS game in Spark Play's own window: same pause screen, toasts, states, screenshots and
fullscreen as GB and GBA games, plus the two screens and the touch screen.

The engine (retro.py, core/retro/host.c) draws with OpenGL straight into the window. The pause
screen and toasts are drawn on a small software image and laid over it."""

import ctypes as C
import os
import signal
import sys
import time
from typing import Optional

from . import VERSION, n3ds, paths, player, retro, sdl
from .sdl import SC

FF_FRAMES = 3            # fast forward runs this many frames per frame shown
AUDIO_TARGET = 0.060
STICK_DEAD = 4000

# The engine's own setting names (they keep the old project's prefix).
ENGINE_OPTIONS = {
    "citra_graphics_api": "OpenGL",          # the window shares its OpenGL with the engine
    "citra_resolution_factor": "3",          # 1200x720 top screen instead of 400x240
    "citra_is_new_3ds": "New 3DS",
    "citra_analog_function": "c_stick",      # right stick = C-stick; touch is the mouse
    "citra_enable_mouse_touchscreen": "enabled",
    "citra_enable_touch_touchscreen": "disabled",
    "citra_use_libretro_save_path": "LibRetro Default",   # <console>/Azahar
    "citra_layout_option": "default",
    "citra_swap_screen": "Top",
}
LAYOUTS = [("default", "SCREENS STACKED", (400, 480)),
           ("large_screen", "LARGE TOP SCREEN", (480, 240)),
           ("side_by_side", "SCREENS SIDE BY SIDE", (720, 240)),
           ("single_screen", "ONE SCREEN", (400, 240))]

KEYS = {
    "x": retro.A, "z": retro.B, "s": retro.X, "a": retro.Y,
    "q": retro.L, "w": retro.R, "1": retro.ZL, "2": retro.ZR,
    "return": retro.START, "backspace": retro.SELECT, "rshift": retro.SELECT,
    "t": retro.UP, "g": retro.DOWN, "f": retro.LEFT, "h": retro.RIGHT,
}
ARROWS = {"up": (0, -1), "down": (0, 1), "left": (-1, 0), "right": (1, 0)}

HELP = [
    "ESC / P    PAUSE",
    "TAB        FAST FORWARD (HOLD)",
    "F1-F4      LOAD STATE 1-4",
    "SHIFT+F1-4 SAVE STATE 1-4",
    "F9         SWAP SCREENS",
    "F10        SCREEN LAYOUT",
    "F11        FULL SCREEN",
    "F12        SCREENSHOT",
    "CTRL+R     RESET (PRESS TWICE)",
    "",
    "X A  Z B  S X  A Y  Q L  W R",
    "1 ZL  2 ZR  ENTER START",
    "ARROWS CIRCLE PAD  TFGH D-PAD",
    "MOUSE  TOUCH SCREEN",
]


def pad_table(nintendo: bool) -> dict:
    face = ({sdl.PAD_EAST: retro.A, sdl.PAD_SOUTH: retro.B,
             sdl.PAD_NORTH: retro.X, sdl.PAD_WEST: retro.Y} if nintendo else
            {sdl.PAD_SOUTH: retro.A, sdl.PAD_EAST: retro.B,
             sdl.PAD_WEST: retro.X, sdl.PAD_NORTH: retro.Y})
    face.update({sdl.PAD_START: retro.START, sdl.PAD_BACK: retro.SELECT,
                 sdl.PAD_LSHOULDER: retro.L, sdl.PAD_RSHOULDER: retro.R,
                 sdl.PAD_UP: retro.UP, sdl.PAD_DOWN: retro.DOWN,
                 sdl.PAD_LEFT: retro.LEFT, sdl.PAD_RIGHT: retro.RIGHT})
    return face


class Game:
    def __init__(self, rom_path: str, slot: int, settings):
        S = sdl.lib()
        engine = retro.engine_library()
        if not engine:
            raise FileNotFoundError("the 3DS engine isn't built yet (see README, 3DS)")
        self.rom_path, self.slot, self.settings = rom_path, slot, settings
        self.name = paths.stem(rom_path)
        S.SDL_SetAppMetadata(b"Spark Play", VERSION.encode(), b"dev.wolklaw.SparkPlay")
        S.SDL_SetHint(b"SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR", b"1")
        if not S.SDL_Init(sdl.INIT_VIDEO | sdl.INIT_AUDIO | sdl.INIT_GAMEPAD):
            raise RuntimeError("SDL didn't start: " + sdl.error())

        n3ds.adopt_console(slot)
        tag = f"  ·  CONSOLE {slot}" if slot != 1 else ""
        self.title = f"{self.name}{tag}  —  Spark Play"
        bw, bh = LAYOUTS[0][2]
        k = 2
        bounds = sdl.Rect()
        if S.SDL_GetDisplayUsableBounds(S.SDL_GetPrimaryDisplay(), C.byref(bounds)):
            k = max(1, int(min(bounds.w * 0.9 / bw, bounds.h * 0.9 / bh)))
        self.window = S.SDL_CreateWindow(self.title.encode(), bw * k, bh * k,
                                         sdl.WINDOW_OPENGL | sdl.WINDOW_RESIZABLE
                                         | sdl.WINDOW_HIGH_PIXEL_DENSITY)
        if not self.window:
            raise RuntimeError("couldn't open a window: " + sdl.error())
        S.SDL_SetWindowMinimumSize(self.window, 400, 240)

        self.host = retro.Host()
        for key, value in ENGINE_OPTIONS.items():
            self.host.set_option(key, value)
        self.layout = 0
        self.swapped = False
        debug = bool(os.environ.get("SPARK_PLAY_DEBUG"))
        base = n3ds.console_dir(slot)
        self.host.open(engine, self.window, base, base, debug)
        self.host.load(os.path.abspath(rom_path))

        self.rate = int(round(self.host.sample_rate())) or 32728
        self.fps = self.host.fps() or 59.83
        spec = sdl.AudioSpec(sdl.AUDIO_S16LE, 2, self.rate)
        self.stream = S.SDL_OpenAudioDeviceStream(sdl.AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                                  C.byref(spec), None, None)
        if self.stream:
            S.SDL_ResumeAudioStreamDevice(self.stream)

        self.pad_bits = pad_table(bool(settings.get("nintendo_buttons", True)))
        self.pads = {}
        self.kb = 0
        self.arrows = set()
        self.pad = 0
        self.sticks = [0, 0, 0, 0]
        self.mouse = [0.0, 0.0, False]
        self.paused = self.ff = False
        self.running = True
        self.fullscreen = False
        self.reset_armed = 0.0
        self.toast, self.toast_until, self.toast_bad = "", 0.0, False
        # the overlay: a software image the size of the window
        self.surface = None
        self.soft = None
        self.overlay_key = None

    # ── helpers ──
    def say(self, text: str, bad: bool = False):
        self.toast, self.toast_until = text[:60], time.monotonic() + player.TOAST_SECONDS
        self.toast_bad = bad

    def pixel_size(self):
        S = sdl.lib()
        pw, ph, ww, wh = C.c_int(), C.c_int(), C.c_int(), C.c_int()
        S.SDL_GetWindowSizeInPixels(self.window, C.byref(pw), C.byref(ph))
        S.SDL_GetWindowSize(self.window, C.byref(ww), C.byref(wh))
        return pw.value, ph.value, pw.value / max(1, ww.value)

    def set_layout(self, i: int):
        self.layout = i % len(LAYOUTS)
        key, label, _ = LAYOUTS[self.layout]
        self.host.set_option("citra_layout_option", key)
        self.say(label)

    def swap_screens(self):
        self.swapped = not self.swapped
        self.host.set_option("citra_swap_screen", "Bottom" if self.swapped else "Top")
        self.say("SCREENS SWAPPED" if self.swapped else "TOP SCREEN FIRST")

    def save_state(self, n: int):
        data = self.host.state()
        if not data:
            self.say(f"STATE {n} NOT SAVED", bad=True)
            return
        try:
            paths.write_atomic(paths.state_path(self.rom_path, self.slot, n), data)
            self.say(f"STATE {n} SAVED")
        except OSError as e:
            self.say(f"STATE {n} NOT SAVED: {e.strerror}", bad=True)

    def load_state(self, n: int):
        try:
            with open(paths.state_path(self.rom_path, self.slot, n), "rb") as fh:
                data = fh.read()
        except OSError:
            self.say(f"NO STATE IN SLOT {n}", bad=True)
            return
        if self.host.load_state(data):
            self.say(f"STATE {n} LOADED")
        else:
            self.say(f"STATE {n} IS FROM ANOTHER VERSION", bad=True)

    def screenshot(self):
        got = self.host.frame()
        if not got:
            self.say("NOTHING TO SCREENSHOT YET", bad=True)
            return
        raw, w, h = got
        rgb = bytearray(w * h * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = raw[2::4], raw[1::4], raw[0::4]
        os.makedirs(paths.SCREENSHOTS, exist_ok=True)
        name = f"{self.name} {time.strftime('%Y-%m-%d %H-%M-%S')}.png"
        paths.write_atomic(os.path.join(paths.SCREENSHOTS, name),
                           player.png_bytes(bytes(rgb), w, h))
        self.say("SCREENSHOT SAVED")

    # ── input ──
    def hotkey(self, name: Optional[str], mod: int) -> bool:
        if name in ("escape", "p"):
            self.paused = not self.paused
            return True
        if name and name.startswith("f") and name[1:].isdigit():
            n = int(name[1:])
            if 1 <= n <= 4:
                (self.save_state if mod & sdl.KMOD_SHIFT else self.load_state)(n)
            elif n == 9:
                self.swap_screens()
            elif n == 10:
                self.set_layout(self.layout + 1)
            elif n == 11:
                self.toggle_fullscreen()
            elif n == 12:
                self.screenshot()
            else:
                return False
            return True
        if name == "return" and mod & sdl.KMOD_ALT:
            self.toggle_fullscreen()
            return True
        if name == "r" and mod & sdl.KMOD_CTRL:
            now = time.monotonic()
            if now < self.reset_armed:
                self.host.reset()
                self.reset_armed = 0.0
                self.say("RESET")
            else:
                self.reset_armed = now + 2.0
                self.say("PRESS CTRL+R AGAIN TO RESET", bad=True)
            return True
        return False

    def toggle_fullscreen(self):
        self.fullscreen = not self.fullscreen
        sdl.lib().SDL_SetWindowFullscreen(self.window, self.fullscreen)

    def events(self):
        S = sdl.lib()
        ev = sdl.Event()
        while S.SDL_PollEvent(C.byref(ev)):
            t = ev.type
            if t in (sdl.EVENT_QUIT, sdl.EVENT_WINDOW_CLOSE_REQUESTED):
                self.running = False
            elif t == sdl.EVENT_WINDOW_FOCUS_LOST:
                self.kb, self.ff = 0, False
                self.arrows.clear()
                self.mouse[2] = False
            elif t in (sdl.EVENT_KEY_DOWN, sdl.EVENT_KEY_UP):
                down = t == sdl.EVENT_KEY_DOWN
                code, mod, repeat = ev.u32(24), ev.u16(32), ev.u8(37)
                name = sdl.SC_NAME.get(code)
                if name == "tab":
                    self.ff = down
                    continue
                if down and not repeat and self.hotkey(name, mod):
                    continue
                if mod & (sdl.KMOD_CTRL | sdl.KMOD_ALT):
                    continue
                if name in ARROWS:
                    (self.arrows.add if down else self.arrows.discard)(name)
                bit = KEYS.get(name, 0)
                if bit:
                    self.kb = (self.kb | bit) if down else (self.kb & ~bit)
            elif t in (sdl.EVENT_MOUSE_BUTTON_DOWN, sdl.EVENT_MOUSE_BUTTON_UP):
                if ev.u8(24) == sdl.BUTTON_LEFT:
                    self.mouse = [ev.f32(28), ev.f32(32), t == sdl.EVENT_MOUSE_BUTTON_DOWN]
            elif t == sdl.EVENT_MOUSE_MOTION:
                self.mouse[0], self.mouse[1] = ev.f32(28), ev.f32(32)
            elif t == sdl.EVENT_GAMEPAD_ADDED:
                jid = ev.u32(16)
                if jid not in self.pads:
                    h = S.SDL_OpenGamepad(jid)
                    if h:
                        self.pads[jid] = h
                        name = (S.SDL_GetGamepadName(h) or b"CONTROLLER").decode("utf-8",
                                                                                 "replace")
                        self.say(f"{name[:28].upper()} CONNECTED")
            elif t == sdl.EVENT_GAMEPAD_REMOVED:
                h = self.pads.pop(ev.u32(16), None)
                if h:
                    S.SDL_CloseGamepad(h)
                self.pad, self.sticks = 0, [0, 0, 0, 0]
            elif t in (sdl.EVENT_GAMEPAD_BUTTON_DOWN, sdl.EVENT_GAMEPAD_BUTTON_UP):
                down = t == sdl.EVENT_GAMEPAD_BUTTON_DOWN
                button = ev.u8(20)
                if button == sdl.PAD_GUIDE:
                    if down:
                        self.paused = not self.paused
                elif button == sdl.PAD_LSTICK:
                    if down:
                        self.swap_screens()
                else:
                    bit = self.pad_bits.get(button, 0)
                    self.pad = (self.pad | bit) if down else (self.pad & ~bit)
            elif t == sdl.EVENT_GAMEPAD_AXIS_MOTION:
                axis, value = ev.u8(20), max(-32767, ev.i16(24))
                if axis in (sdl.AXIS_LTRIGGER, sdl.AXIS_RTRIGGER):
                    bit = retro.ZL if axis == sdl.AXIS_LTRIGGER else retro.ZR
                    self.pad = (self.pad | bit) if value > 16000 else (self.pad & ~bit)
                elif axis <= sdl.AXIS_RIGHTY:
                    self.sticks[axis] = value if abs(value) > STICK_DEAD else 0

    def send_input(self, scale: float):
        lx, ly, rx, ry = self.sticks
        if self.arrows:
            lx = sum(ARROWS[a][0] for a in self.arrows) * 32767
            ly = sum(ARROWS[a][1] for a in self.arrows) * 32767
        keys = self.kb | self.pad
        if keys & retro.LEFT and keys & retro.RIGHT:
            keys &= ~(retro.LEFT | retro.RIGHT)
        if keys & retro.UP and keys & retro.DOWN:
            keys &= ~(retro.UP | retro.DOWN)
        self.host.set_input(keys, lx, ly, rx, ry)
        self.host.set_pointer(self.mouse[0] * scale, self.mouse[1] * scale, self.mouse[2])

    # ── drawing ──
    def overlay(self, w: int, h: int):
        """The pause screen / toast image, redrawn only when what it shows changes."""
        S = sdl.lib()
        now = time.monotonic()
        toast = self.toast if now < self.toast_until else ""
        if not (self.paused or self.ff or toast):
            return None, False
        key = (w, h, self.paused, self.ff, toast, self.toast_bad)
        if key == self.overlay_key:
            return self.surface, False
        if self.surface is None or (self.surface.contents.w, self.surface.contents.h) != (w, h):
            if self.soft:
                S.SDL_DestroyRenderer(self.soft)
            if self.surface:
                S.SDL_DestroySurface(self.surface)
            self.surface = S.SDL_CreateSurface(w, h, sdl.PIXELFORMAT_ARGB8888)
            self.soft = S.SDL_CreateSoftwareRenderer(self.surface) if self.surface else None
            if not self.soft:
                self.surface = None
                return None, False
        r = self.soft
        S.SDL_SetRenderDrawColor(r, 0, 0, 0, 0)
        S.SDL_RenderClear(r)
        S.SDL_SetRenderDrawBlendMode(r, sdl.BLENDMODE_BLEND)
        player.draw_ui(r, w, h, self.paused, self.ff, toast, self.toast_bad, HELP)
        S.SDL_RenderPresent(r)
        self.overlay_key = key
        return self.surface, True

    def draw(self):
        w, h, _ = self.pixel_size()
        surf, changed = self.overlay(w, h)
        if surf:
            s = surf.contents
            self.host.present(w, h, s.pixels, s.w, s.h, s.pitch, changed)
        else:
            self.host.present(w, h)

    # ── main loop ──
    def run(self):
        S = sdl.lib()
        next_t = time.perf_counter()
        while self.running:
            self.events()
            if not self.running:
                break
            msg = self.host.take_message()
            if msg:
                self.say(msg.upper(), bad=self.host.shutdown_requested())
            if self.host.shutdown_requested():
                print(f"spark-play: the game stopped{': ' + msg if msg else ''}",
                      file=sys.stderr)
                break
            _, _, scale = self.pixel_size()
            if not self.paused:
                self.send_input(scale)
                for _ in range(FF_FRAMES if self.ff else 1):
                    self.host.run()
                buf, n = self.host.audio()
                while n:
                    if self.stream and not self.ff:
                        S.SDL_PutAudioStreamData(self.stream, buf, n)
                    buf, n = self.host.audio()
            self.draw()
            dt = 1.0 / self.fps
            if self.stream and not self.paused and not self.ff:
                queued = S.SDL_GetAudioStreamQueued(self.stream) / (4 * self.rate)
                dt *= 1 + max(-0.01, min(0.01, (queued - AUDIO_TARGET) * 0.4))
            if self.paused:
                dt = 1 / 30
            next_t += dt
            now = time.perf_counter()
            if next_t - now > 0:
                S.SDL_DelayPrecise(int((next_t - now) * 1e9))
            elif now - next_t > 0.1:
                next_t = now

    def close(self):
        S = sdl.lib()
        self.host.close()
        if self.stream:
            S.SDL_DestroyAudioStream(self.stream)
        if self.soft:
            S.SDL_DestroyRenderer(self.soft)
        if self.surface:
            S.SDL_DestroySurface(self.surface)
        for h in self.pads.values():
            S.SDL_CloseGamepad(h)
        S.SDL_DestroyWindow(self.window)
        S.SDL_Quit()


def main(rom: str, slot: int) -> int:
    lock = n3ds.lock_console(slot)
    if lock is None:
        print(f"spark-play: console {slot} is already running; pick another console",
              file=sys.stderr)
        return 2
    try:
        game = Game(rom, slot, paths.load_settings())
    except (OSError, ValueError, RuntimeError) as e:
        print(f"spark-play: {e}", file=sys.stderr)
        return 1

    def stop(_sig, _frame):
        game.running = False
    for sig in (signal.SIGINT, signal.SIGTERM) + ((signal.SIGHUP,) if hasattr(signal, "SIGHUP")
                                                  else ()):
        signal.signal(sig, stop)
    try:
        game.run()
    finally:
        game.close()
        lock.close()
    return 0
