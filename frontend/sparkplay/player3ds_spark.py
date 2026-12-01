"""A 3DS game on Spark Play's own core (core3ds.py), in Spark Play's own window: the same pause
screen, toasts, screenshots and fullscreen as GB and GBA games, plus the two screens, the touch
screen, the Circle Pad and the C-stick.

The core hands over both screens as plain pixels each frame; they are drawn with SDL's renderer
like the GB and GBA screens.

The console runs on a thread of its own, which also feeds the sound and watches the save, so
dragging or resizing the window, or a slow redraw, never holds up the game or its sound. The window
thread handles events and drawing; whatever it does to the console (save states, reset) waits for
the console's lock."""

import ctypes as C
import math
import os
import signal
import sys
import threading
import time
from typing import List, Optional, Tuple

from . import VERSION, core3ds as c3, n3ds, paths, player, save3ds, sdl

CANT_OPEN = 3            # main(): our core can't run this file (another engine might)
FF_FRAMES = 3            # fast forward runs this many frames per frame shown
AUDIO_TARGET = 0.060     # seconds of sound kept queued
STICK_DEAD = 4000
SAVE_DELAY = 1.0         # seconds after the game writes its save before it goes to disk

# (name, label): the first screen is the top one unless the screens are swapped
LAYOUTS = [("stacked", "SCREENS STACKED"), ("large", "LARGE FIRST SCREEN"),
           ("side", "SCREENS SIDE BY SIDE"), ("single", "ONE SCREEN")]

KEYS = {
    "x": c3.A, "z": c3.B, "s": c3.X, "a": c3.Y,
    "q": c3.L, "w": c3.R, "1": c3.ZL, "2": c3.ZR,
    "return": c3.START, "backspace": c3.SELECT, "rshift": c3.SELECT,
    "t": c3.UP, "g": c3.DOWN, "f": c3.LEFT, "h": c3.RIGHT,
}
ARROWS = {"up": (0, 1), "down": (0, -1), "left": (-1, 0), "right": (1, 0)}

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
    face = ({sdl.PAD_EAST: c3.A, sdl.PAD_SOUTH: c3.B, sdl.PAD_NORTH: c3.X, sdl.PAD_WEST: c3.Y}
            if nintendo else
            {sdl.PAD_SOUTH: c3.A, sdl.PAD_EAST: c3.B, sdl.PAD_WEST: c3.X, sdl.PAD_NORTH: c3.Y})
    face.update({sdl.PAD_START: c3.START, sdl.PAD_BACK: c3.SELECT,
                 sdl.PAD_LSHOULDER: c3.L, sdl.PAD_RSHOULDER: c3.R,
                 sdl.PAD_UP: c3.UP, sdl.PAD_DOWN: c3.DOWN,
                 sdl.PAD_LEFT: c3.LEFT, sdl.PAD_RIGHT: c3.RIGHT})
    return face


def stick(x: float, y: float) -> Tuple[int, int]:
    """A stick or the arrow keys (-1..1 each way, up positive) as a 3DS pad: its reach is a
    circle, so diagonals don't go further than straight lines."""
    m = math.hypot(x, y)
    if m > 1:
        x, y = x / m, y / m
    return round(x * c3.STICK_MAX), round(y * c3.STICK_MAX)


def base_size(layout: str, swapped: bool) -> Tuple[int, int]:
    """The layout's size at 1x."""
    w1, w2 = (c3.BOTTOM_W, c3.TOP_W) if swapped else (c3.TOP_W, c3.BOTTOM_W)
    return {"stacked": (max(w1, w2), 2 * c3.H), "large": (w1 + w2 // 2, c3.H),
            "side": (w1 + w2, c3.H), "single": (w1, c3.H)}[layout]


def place(layout: str, swapped: bool, ow: int, oh: int) -> List[Tuple[int, float, float, float,
                                                                     float]]:
    """Where each shown screen goes in an ow x oh window: [(screen, x, y, w, h)], whole-pixel
    sizes when that's close to filling the window."""
    bw, bh = base_size(layout, swapped)
    k = min(ow / bw, oh / bh)
    if k >= 1 and k - int(k) < 0.08:
        k = int(k)
    first, second = (1, 0) if swapped else (0, 1)
    width = {0: c3.TOP_W, 1: c3.BOTTOM_W}
    ox, oy = (ow - bw * k) / 2, (oh - bh * k) / 2
    h = c3.H * k
    if layout == "stacked":
        return [(first, (ow - width[first] * k) / 2, oy, width[first] * k, h),
                (second, (ow - width[second] * k) / 2, oy + h, width[second] * k, h)]
    if layout == "large":
        w1 = width[first] * k
        return [(first, ox, oy, w1, h), (second, ox + w1, oy + h / 2, width[second] * k / 2, h / 2)]
    if layout == "side":
        w1 = width[first] * k
        return [(first, ox, oy, w1, h), (second, ox + w1, oy, width[second] * k, h)]
    return [(first, ox, oy, width[first] * k, h)]


def two_screens_png(top: bytes, bottom: bytes) -> bytes:
    """Both screens as one 400x480 picture, the way the console shows them."""
    w, h = c3.TOP_W, 2 * c3.H
    rgb = bytearray(w * h * 3)
    for y in range(c3.H):
        row = top[y * c3.TOP_W * 4:(y + 1) * c3.TOP_W * 4]
        out = y * w * 3
        rgb[out:out + w * 3:3], rgb[out + 1:out + w * 3:3], rgb[out + 2:out + w * 3:3] = \
            row[2::4], row[1::4], row[0::4]
    pad = (c3.TOP_W - c3.BOTTOM_W) // 2
    for y in range(c3.H):
        row = bottom[y * c3.BOTTOM_W * 4:(y + 1) * c3.BOTTOM_W * 4]
        out = ((c3.H + y) * w + pad) * 3
        end = out + c3.BOTTOM_W * 3
        rgb[out:end:3], rgb[out + 1:end:3], rgb[out + 2:end:3] = row[2::4], row[1::4], row[0::4]
    return player.png_bytes(bytes(rgb), w, h)


class Game:
    def __init__(self, console: c3.Core3DS, rom_path: str, slot: int, settings):
        S = sdl.lib()
        self.core, self.rom_path, self.slot, self.settings = console, rom_path, slot, settings
        self.name = paths.stem(rom_path)
        self.save_file = n3ds.spark_save_path(console.title_id, slot)
        self.save_due = 0.0
        try:
            moved = save3ds.into_spark(slot, console.title_id, [n3ds.extdata_id(rom_path)],
                                       self.save_file)
        except OSError as e:
            moved = f"Couldn't bring the save over from Azahar ({e.strerror})"
        self.load_saves()

        S.SDL_SetAppMetadata(b"Spark Play", VERSION.encode(), b"dev.wolklaw.SparkPlay")
        S.SDL_SetHint(b"SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR", b"1")
        if not S.SDL_Init(sdl.INIT_VIDEO | sdl.INIT_AUDIO | sdl.INIT_GAMEPAD):
            raise RuntimeError("SDL didn't start: " + sdl.error())
        tag = f"  ·  CONSOLE {slot}" if slot != 1 else ""
        self.title = f"{self.name}{tag}  —  Spark Play"
        self.layout, self.swapped = 0, False
        bw, bh = base_size("stacked", False)
        k = 2
        bounds = sdl.Rect()
        if S.SDL_GetDisplayUsableBounds(S.SDL_GetPrimaryDisplay(), C.byref(bounds)):
            k = max(1, int(min(bounds.w * 0.9 / bw, bounds.h * 0.9 / bh)))
        self.window = S.SDL_CreateWindow(self.title.encode(), bw * k, bh * k,
                                         sdl.WINDOW_RESIZABLE | sdl.WINDOW_HIGH_PIXEL_DENSITY)
        if not self.window:
            raise RuntimeError("couldn't open a window: " + sdl.error())
        S.SDL_SetWindowMinimumSize(self.window, c3.BOTTOM_W, c3.H)
        self.renderer = S.SDL_CreateRenderer(self.window, None)
        if not self.renderer:
            raise RuntimeError("couldn't start drawing: " + sdl.error())
        S.SDL_SetRenderVSync(self.renderer, 0)
        S.SDL_SetRenderDrawBlendMode(self.renderer, sdl.BLENDMODE_BLEND)
        self.textures = [S.SDL_CreateTexture(self.renderer, sdl.PIXELFORMAT_XRGB8888,
                                             sdl.TEXTUREACCESS_STREAMING, w, c3.H)
                         for w in (c3.TOP_W, c3.BOTTOM_W)]
        if not all(self.textures):
            raise RuntimeError("couldn't start drawing: " + sdl.error())
        self.scale_modes = [None, None]

        self.fps = c3.Core3DS.frame_rate()
        spec = sdl.AudioSpec(sdl.AUDIO_S16LE, 2, c3.AUDIO_RATE)
        self.stream = S.SDL_OpenAudioDeviceStream(sdl.AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                                  C.byref(spec), None, None)
        if self.stream:
            S.SDL_ResumeAudioStreamDevice(self.stream)

        self.pad_bits = pad_table(bool(settings.get("nintendo_buttons", True)))
        self.pads = {}
        self.kb = self.pad = 0
        self.arrows = set()
        self.sticks = [0, 0, 0, 0]
        self.mouse = [0.0, 0.0]      # window coordinates
        self.touching = False        # the left button went down on the touch screen
        self.paused = self.ff = False
        self.running = True
        self.fullscreen = False
        self.reset_armed = 0.0
        self.stopped = None          # why the game stopped, once it has
        self.toast, self.toast_until, self.toast_bad = "", 0.0, False
        self.shown = 0               # frames run since the window opened
        # the console thread's side: the core lock covers every call into the core and the
        # save timer; the stage lock covers the copies of the screens it hands to the window
        self.core_lock = threading.RLock()
        self.stage_lock = threading.Lock()
        self.staged = [C.create_string_buffer(w * c3.H * 4) for w in (c3.TOP_W, c3.BOTTOM_W)]
        self.fresh = False           # a frame was staged since the last upload
        self.frame_ready = threading.Event()
        self.input = (0, (0, 0), (0, 0), None)
        self.thread: Optional[threading.Thread] = None
        if moved:
            self.say(moved, bad=not moved.startswith(("Brought", "Took")))

    # ── saves ──
    def load_saves(self):
        if not os.path.exists(self.save_file):
            return
        try:
            with open(self.save_file, "rb") as fh:
                data = fh.read()
        except OSError as e:
            raise RuntimeError(f"couldn't read the save ({e.strerror})")
        if not self.core.load_save(data):
            # Never run over a save the core can't read: playing on would overwrite it.
            raise RuntimeError(f"{self.save_file} isn't a save this version can read")
        player.backup_save(self.save_file)

    def flush_save(self, force: bool = False):
        if self.save_due and (force or time.monotonic() >= self.save_due):
            data = self.core.save_data()
            if data:
                try:
                    paths.write_atomic(self.save_file, data)
                except OSError as e:
                    self.say(f"SAVE NOT WRITTEN: {e.strerror}", bad=True)
                    print(f"spark-play: couldn't write {self.save_file}: {e}", file=sys.stderr)
            self.save_due = 0.0

    def poll_save(self):
        if not self.save_due and self.core.save_dirty():
            self.save_due = time.monotonic() + SAVE_DELAY
        self.flush_save()

    # ── helpers ──
    def say(self, text: str, bad: bool = False):
        self.toast, self.toast_until = text, time.monotonic() + player.TOAST_SECONDS
        self.toast_bad = bad

    def output_size(self) -> Tuple[int, int, float]:
        S = sdl.lib()
        ow, oh, ww = C.c_int(), C.c_int(), C.c_int()
        S.SDL_GetRenderOutputSize(self.renderer, C.byref(ow), C.byref(oh))
        S.SDL_GetWindowSize(self.window, C.byref(ww), None)
        return ow.value, oh.value, ow.value / max(1, ww.value)

    def rects(self):
        ow, oh, _ = self.output_size()
        return place(LAYOUTS[self.layout][0], self.swapped, ow, oh)

    def fit_window(self):
        """After a layout change, a window keeps its scale and takes the layout's shape."""
        if self.fullscreen:
            return
        S = sdl.lib()
        ww, wh = C.c_int(), C.c_int()
        S.SDL_GetWindowSize(self.window, C.byref(ww), C.byref(wh))
        old = self._last_base
        k = min(ww.value / old[0], wh.value / old[1])
        bw, bh = base_size(LAYOUTS[self.layout][0], self.swapped)
        S.SDL_SetWindowSize(self.window, max(c3.BOTTOM_W, round(bw * k)),
                            max(c3.H, round(bh * k)))

    def set_layout(self, i: int):
        self._last_base = base_size(LAYOUTS[self.layout][0], self.swapped)
        self.layout = i % len(LAYOUTS)
        self.fit_window()
        self.say(LAYOUTS[self.layout][1])

    def swap_screens(self):
        self._last_base = base_size(LAYOUTS[self.layout][0], self.swapped)
        self.swapped = not self.swapped
        self.fit_window()
        self.say("BOTTOM SCREEN FIRST" if self.swapped else "TOP SCREEN FIRST")

    def screenshot(self):
        if not self.shown:
            self.say("NOTHING TO SCREENSHOT YET", bad=True)
            return
        with self.stage_lock:
            top, bottom = (b.raw for b in self.staged)
        name = f"{self.name} {time.strftime('%Y-%m-%d %H-%M-%S')}.png"
        try:
            os.makedirs(paths.SCREENSHOTS, exist_ok=True)
            paths.write_atomic(os.path.join(paths.SCREENSHOTS, name), two_screens_png(top, bottom))
            self.say("SCREENSHOT SAVED")
        except OSError as e:
            self.say(f"SCREENSHOT NOT SAVED: {e.strerror}", bad=True)

    def reset(self):
        with self.core_lock:
            self.flush_save(force=bool(self.save_due))
            err = self.core.reset()
            if err:
                self.say(f"COULDN'T RESET: {err}".upper(), bad=True)
                return
            self.stopped = None
        self.say("RESET")

    def save_state(self, n: int):
        with self.core_lock:
            data = self.core.state_data()
        if not data:
            self.say(f"STATE {n} NOT SAVED: OUT OF MEMORY", bad=True)
            return
        try:
            paths.write_atomic(paths.state_path(self.rom_path, self.slot, n), data)
            self.say(f"STATE {n} SAVED")
        except OSError as e:
            self.say(f"STATE {n} NOT SAVED: {e.strerror}".upper(), bad=True)

    def load_state(self, n: int):
        try:
            with open(paths.state_path(self.rom_path, self.slot, n), "rb") as fh:
                data = fh.read()
        except OSError:
            self.say(f"NO STATE IN SLOT {n}", bad=True)
            return
        with self.core_lock:
            rc = self.core.load_state(data)
            if rc == 0:
                self.stopped = None
                # the game's saves went back with it: the save file follows, as on the other
                # systems
                self.save_due = time.monotonic() + SAVE_DELAY
        if rc == 0:
            self.say(f"STATE {n} LOADED")
        elif rc == -1:
            self.say(f"STATE {n} IS FROM ANOTHER VERSION OR DAMAGED", bad=True)
        else:
            self.say(f"STATE {n} DAMAGED", bad=True)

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
                self.reset_armed = 0.0
                self.reset()
            else:
                self.reset_armed = now + 2.0
                self.say("PRESS CTRL+R AGAIN TO RESET", bad=True)
            return True
        return False

    def toggle_fullscreen(self):
        self.fullscreen = not self.fullscreen
        sdl.lib().SDL_SetWindowFullscreen(self.window, self.fullscreen)

    def touch_point(self) -> Optional[Tuple[int, int]]:
        """Where the mouse is on the touch screen (0..319, 0..239), or None if it's elsewhere.
        While the button is held the point stays on the screen's edge, so drags that run off
        it don't let go."""
        _, _, ratio = self.output_size()
        mx, my = self.mouse[0] * ratio, self.mouse[1] * ratio
        for screen, x, y, w, h in self.rects():
            if screen != 1:
                continue
            tx = int((mx - x) * c3.BOTTOM_W / w)
            ty = int((my - y) * c3.H / h)
            inside = 0 <= tx < c3.BOTTOM_W and 0 <= ty < c3.H
            if not inside and not self.touching:
                return None
            return min(max(tx, 0), c3.BOTTOM_W - 1), min(max(ty, 0), c3.H - 1)
        return None

    def events(self):
        S = sdl.lib()
        ev = sdl.Event()
        while S.SDL_PollEvent(C.byref(ev)):
            t = ev.type
            if t in (sdl.EVENT_QUIT, sdl.EVENT_WINDOW_CLOSE_REQUESTED):
                self.running = False
            elif t == sdl.EVENT_WINDOW_FOCUS_LOST:
                self.kb, self.ff, self.touching = 0, False, False
                self.arrows.clear()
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
                    self.mouse = [ev.f32(28), ev.f32(32)]
                    self.touching = (t == sdl.EVENT_MOUSE_BUTTON_DOWN
                                     and self.touch_point() is not None)
            elif t == sdl.EVENT_MOUSE_MOTION:
                self.mouse = [ev.f32(28), ev.f32(32)]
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
                    bit = c3.ZL if axis == sdl.AXIS_LTRIGGER else c3.ZR
                    self.pad = (self.pad | bit) if value > 16000 else (self.pad & ~bit)
                elif axis <= sdl.AXIS_RIGHTY:
                    self.sticks[axis] = value if abs(value) > STICK_DEAD else 0

    def read_input(self):
        """What the controls say now, for the console thread to hand to the core."""
        lx, ly, rx, ry = (v / 32767 for v in self.sticks)
        if self.arrows:
            lx = sum(ARROWS[a][0] for a in self.arrows)
            ly = -sum(ARROWS[a][1] for a in self.arrows)   # SDL's y grows downwards
        keys = self.kb | self.pad
        if keys & c3.LEFT and keys & c3.RIGHT:
            keys &= ~(c3.LEFT | c3.RIGHT)
        if keys & c3.UP and keys & c3.DOWN:
            keys &= ~(c3.UP | c3.DOWN)
        touch = self.touch_point() if self.touching else None
        self.input = (keys, stick(lx, -ly), stick(rx, -ry), touch)

    # ── drawing ──
    def draw(self):
        S, r = sdl.lib(), self.renderer
        ow, oh, _ = self.output_size()
        S.SDL_SetRenderDrawColor(r, *player.BG, 255)
        S.SDL_RenderClear(r)
        for screen, x, y, w, h in place(LAYOUTS[self.layout][0], self.swapped, ow, oh):
            tex = self.textures[screen]
            src_w = c3.TOP_W if screen == 0 else c3.BOTTOM_W
            k = w / src_w
            mode = sdl.SCALEMODE_NEAREST if k == int(k) else sdl.SCALEMODE_LINEAR
            if mode != self.scale_modes[screen]:
                S.SDL_SetTextureScaleMode(tex, mode)
                self.scale_modes[screen] = mode
            S.SDL_RenderTexture(r, tex, None, C.byref(sdl.FRect(x, y, w, h)))
        now = time.monotonic()
        if self.stopped:
            toast, bad = self.stopped, True
        else:
            toast, bad = (self.toast if now < self.toast_until else ""), self.toast_bad
        if toast:
            ui = max(1, min(ow, oh) // 240)
            room = max(8, (ow - 32 * ui) // (8 * ui))
            toast = toast if len(toast) <= room else toast[:room - 3] + "..."
        player.draw_ui(r, ow, oh, self.paused, self.ff, toast, bad, HELP)
        S.SDL_RenderPresent(r)

    def upload(self):
        """The newest staged frame onto the textures."""
        S = sdl.lib()
        with self.stage_lock:
            if not self.fresh:
                return
            self.fresh = False
            for screen, w in ((0, c3.TOP_W), (1, c3.BOTTOM_W)):
                S.SDL_UpdateTexture(self.textures[screen], None, self.staged[screen], w * 4)

    # ── the console thread ──
    def step(self):
        """Runs a frame (a few while fast-forwarding), stages the screens and queues the sound.
        Called with the core lock held."""
        S = sdl.lib()
        self.core.set_input(*self.input)
        for _ in range(FF_FRAMES if self.ff else 1):
            self.core.run_frame()
            self.shown += 1
            reason = self.core.halt_reason()
            if reason:
                self.stopped = "THE GAME STOPPED: " + reason.upper()
                print(f"spark-play: the game stopped: {reason}", file=sys.stderr)
                break
        with self.stage_lock:
            for screen, w in ((0, c3.TOP_W), (1, c3.BOTTOM_W)):
                C.memmove(self.staged[screen], self.core.screen(screen), w * c3.H * 4)
            self.fresh = True
        self.frame_ready.set()
        buf, n = self.core.audio()
        while n:
            if self.stream and not self.ff:
                S.SDL_PutAudioStreamData(self.stream, buf, n)
            buf, n = self.core.audio()

    def console_loop(self):
        S = sdl.lib()
        next_t = time.perf_counter()
        try:
            while self.running:
                running = not self.paused and not self.stopped
                with self.core_lock:
                    if running:
                        self.step()
                    self.poll_save()
                dt = 1.0 / self.fps
                if self.stream and running and not self.ff:
                    queued = S.SDL_GetAudioStreamQueued(self.stream) / (4 * c3.AUDIO_RATE)
                    dt *= 1 + max(-0.01, min(0.01, (queued - AUDIO_TARGET) * 0.4))
                if not running:
                    dt = 1 / 30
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

    # ── the window thread ──
    def run(self):
        self.thread = threading.Thread(target=self.console_loop, name="spark-3ds-console",
                                       daemon=True)
        self.thread.start()
        try:
            while self.running:
                self.events()
                if not self.running:
                    break
                self.read_input()
                self.upload()
                self.draw()
                # draw again when the console has a new frame, and at least 30 times a second
                # for the pause screen and toasts
                self.frame_ready.wait(1 / 30)
                self.frame_ready.clear()
        finally:
            self.running = False
            self.thread.join()

    def close(self):
        S = sdl.lib()
        self.save_due = self.save_due or (time.monotonic() if self.core.save_dirty() else 0.0)
        try:
            self.flush_save(force=True)
        finally:
            if self.stream:
                S.SDL_DestroyAudioStream(self.stream)
            for tex in self.textures:
                if tex:
                    S.SDL_DestroyTexture(tex)
            S.SDL_DestroyRenderer(self.renderer)
            for h in self.pads.values():
                S.SDL_CloseGamepad(h)
            S.SDL_DestroyWindow(self.window)
            S.SDL_Quit()


def open_core(rom: str, settings) -> c3.Core3DS:
    """The game on our core with the font, the user's system data and the language set."""
    console = c3.Core3DS(os.path.abspath(rom), verbose=bool(os.environ.get("SPARK_PLAY_DEBUG")))
    try:
        font = c3.font_path()
        if font:
            with open(font, "rb") as fh:
                console.set_font(fh.read())
        console.load_system_data(n3ds.SYSTEM_DATA)
        lang = settings.get("3ds_language", -1)
        if isinstance(lang, int) and 0 <= lang < len(c3.LANGUAGES):
            console.set_language(lang)
    except BaseException:
        console.close()
        raise
    return console


def main(rom: str, slot: int, settings=None) -> int:
    settings = settings if settings is not None else paths.load_settings()
    lock = n3ds.lock_console(slot)
    if lock is None:
        print(f"spark-play: console {slot} is already running; pick another console",
              file=sys.stderr)
        return 2
    try:
        try:
            console = open_core(rom, settings)
        except ValueError as e:
            print(f"spark-play: Spark Play's 3DS core can't run it: {e}", file=sys.stderr)
            return CANT_OPEN
        except OSError as e:
            print(f"spark-play: {e}", file=sys.stderr)
            return 1
        try:
            game = Game(console, rom, slot, settings)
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
        return 0
    finally:
        lock.close()
