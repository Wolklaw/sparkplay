"""A GameCube game on Spark Play's own core (coregc.py), in the window the N64 games have
(player64.Game): the same pause menu, toasts, save states, screenshots and fullscreen.

The picture is drawn by the graphics card (core/gc/gx_gl.c), or by the core's own software
renderer where that doesn't start. It is whatever size the game's video mode gives (640x480 for
most, 640x528 on PAL), and a TV showed all of them at 4:3, so the window does too, except for
Twilight Princess with 16:9 on (core/gc/tp_enh.c)."""

import math
import os
import signal
import sys
import threading
import zlib
from typing import Optional, Tuple

from . import TEMPLE, coregc as cg, gcseed, look, menu64, padgc, paths, player, player64

CANT_OPEN = 3            # main(): our core can't run this file
TRIGGER_FULL = 200       # analog trigger value at which the digital L/R bit is set too
MAX_STATE = 256 << 20    # no save state unpacks to more
SCALES, MSAAS = player64.SCALES, player64.MSAAS
ANISOS = (0, 2, 4, 8, 16)
VOLUMES, ARROWS, CAM_SPEEDS = player64.VOLUMES, player64.ARROWS, player64.CAM_SPEEDS
TP_US = "GZ2E01"         # the games core/gc/tp_enh.c knows
WW_US = "GZLE01"

# Twilight Princess's on/off switches: setting, the core's number for it, name in the pause menu
TP_CAMERA = (("tp_freecam", cg.TP_CAM, "FREE CAMERA (RIGHT STICK)"),)
TP_PLAY = (("tp_fast_text", cg.TP_TEXT, "INSTANT TEXT"),
           ("tp_rupees_once", cg.TP_RUPEES, "RUPEE MESSAGES ONCE"),
           ("tp_no_lowhp_beep", cg.TP_BEEP, "NO LOW-HEALTH BEEP"),
           ("tp_quick_wolf", cg.TP_FORM, "D-PAD DOWN: WOLF"),
           ("tp_quick_boots", cg.TP_BOOTS, "LEFT STICK CLICK: IRON BOOTS"),
           ("tp_fast_climb", cg.TP_CLIMB, "FASTER CLIMBING"),
           ("tp_autosave", cg.TP_AUTOSAVE, "AUTOSAVE"),
           ("tp_skip_logos", cg.TP_LOGOS, "SKIP THE LOGOS"))
WW_PLAY = (("ww_autosave", cg.TP_AUTOSAVE, "AUTOSAVE"),)
TP_PICTURE = (("tp_far", cg.TP_FAR, "DRAW FURTHER"),)
TP_CHEATS = (("tp_inf_health", cg.TP_INF_HEALTH, "INFINITE HEALTH"),
             ("tp_inf_oil", cg.TP_INF_OIL, "INFINITE LANTERN OIL"),
             ("tp_inf_ammo", cg.TP_INF_AMMO, "INFINITE AMMO"),
             ("tp_inf_rupees", cg.TP_INF_RUPEES, "INFINITE RUPEES"),
             ("tp_inf_keys", cg.TP_INF_KEYS, "INFINITE SMALL KEYS"),
             ("tp_all_poes", cg.TP_ALL_POES, "ALL POE SOULS"))
# The Wind Waker's: the core has them under the same numbers
WW_CHEATS = (("ww_inf_health", cg.TP_INF_HEALTH, "INFINITE HEALTH"),
             ("ww_inf_magic", cg.TP_INF_MAGIC, "INFINITE MAGIC"),
             ("ww_inf_ammo", cg.TP_INF_AMMO, "INFINITE AMMO"),
             ("ww_inf_rupees", cg.TP_INF_RUPEES, "INFINITE RUPEES"),
             ("ww_inf_keys", cg.TP_INF_KEYS, "INFINITE SMALL KEYS"))
WW_SWITCHES = WW_PLAY + WW_CHEATS
TP_SWITCHES = TP_CAMERA + TP_PLAY + TP_PICTURE + TP_CHEATS

KEYS = {
    "x": cg.A, "z": cg.B, "c": cg.X, "v": cg.Y, "a": cg.Z, "space": cg.Z,
    "q": cg.L, "w": cg.R, "return": cg.START,
    "t": cg.UP, "g": cg.DOWN, "f": cg.LEFT, "h": cg.RIGHT,
}
CKEYS = {"i": (0, 1), "k": (0, -1), "j": (-1, 0), "l": (1, 0)}

HELP = [
    "ESC / P    PAUSE",
    "TAB        FAST FORWARD (HOLD)",
    "F1-F4      LOAD STATE 1-4",
    "SHIFT+F1-4 SAVE STATE 1-4",
    "F11        FULL SCREEN",
    "F12        SCREENSHOT",
    "",
    "X A  Z B  C X  V Y  A/SPACE Z",
    "Q L  W R  ENTER START",
    "ARROWS STICK (SHIFT: HALF)",
    "IJKL C STICK  TFGH D-PAD",
]


def stick(x: float, y: float) -> Tuple[int, int]:
    """A stick or the arrow keys (-1..1 each way, up positive) as a GameCube stick: its reach
    is a circle, so diagonals don't go further than straight lines."""
    m = math.hypot(x, y)
    if m > 1:
        x, y = x / m, y / m
    return round(x * cg.STICK_MAX), round(y * cg.STICK_MAX)


def window_scale(oh: int) -> int:
    """The render scale that fills a window oh pixels tall (the game draws about 480 lines)."""
    return max(1, min(8, -(-oh // 480)))


def wants_gpu(settings) -> bool:
    return settings.get("gc_renderer") != "software" if hasattr(settings, "get") else True


class Game(player64.Game):
    MAX_SIZE = (720, 576)
    AUDIO_TARGET = 0.080     # the sound comes in larger pieces, and a busy PC can be late with one
    KEYS = KEYS
    PAD = padgc
    VOLUME_SETTING, RUMBLE_SETTING = "gc_volume", "gc_rumble"
    NO_GPU = "GPU PICTURE NOT AVAILABLE, USING SOFTWARE"
    SAVE_FAILED = "CARD NOT WRITTEN"

    def save_path(self) -> Optional[str]:
        return paths.gc_card_path(self.save_as, self.slot)

    def read_settings(self):
        get = self.settings.get if hasattr(self.settings, "get") else lambda k, d=None: d
        self.want = "fast" if wants_gpu(self.settings) else "accurate"
        self.res = str(get("gc_scale", "window"))
        if self.res not in SCALES:
            self.res = "window"
        msaa = get("gc_msaa", 4)
        self.msaa_want = msaa if msaa in MSAAS else 4
        self.msaa_asked = self.msaa = 0
        aniso = get("gc_aniso", 16)
        self.aniso_want = aniso if aniso in ANISOS else 16
        self.aniso_asked = self.aniso = 0
        self.tp, self.ww = self.core.game_id == TP_US, self.core.game_id == WW_US
        self.zelda = self.core.game_id in (TP_US, WW_US)    # 16:9 and 60 pictures a second
        if self.tp:
            self.tp_set = {k: bool(get(k, paths.DEFAULTS[k])) for k, _w, _n in TP_SWITCHES}
            for k in ("tp_cam_invert_x", "tp_cam_invert_y"):
                self.tp_set[k] = bool(get(k, False))
            for k, low, high in (("tp_cam_speed", CAM_SPEEDS[0], CAM_SPEEDS[-1]),
                                 ("tp_music_volume", 0, 100), ("tp_sfx_volume", 0, 100)):
                try:
                    self.tp_set[k] = max(low, min(high, int(get(k, 100))))
                except (TypeError, ValueError):
                    self.tp_set[k] = 100
            self.tp_apply()
            self.KEYS = dict(KEYS, r=cg.LOOK, b=cg.BOOTS)
        if self.ww:
            self.tp_set = {k: bool(get(k, paths.DEFAULTS[k])) for k, _w, _n in WW_SWITCHES}
            self.tp_apply()
        self.interp_want = self.zelda and bool(get("gc_interp", False))
        self.interp_asked = False
        self.wide_want = self.zelda and bool(get("gc_widescreen", False))
        if self.wide_want and self.want == "fast":
            self.size = (round(self.size[1] * player64.WIDE), self.size[1])
        self.rumble_on = bool(get("gc_rumble", True))
        self.carrows = set()         # the C stick's keys held down
        # Save states and reset: the console thread does them (it has the GL context), between
        # frames. Nothing waits for them: the menu asks with the core lock held.
        self.jobs = []
        self.state_writer: Optional[threading.Thread] = None

    def start(self):
        self.freecam = True          # the right stick is the C stick, never buttons
        self.open_seed()
        if os.environ.pop("SPARK_PLAY_FULLSCREEN", ""):     # come here from another game of a seed
            self.toggle_fullscreen()

    def version(self):
        return self.core.game_id, 0

    # ── memory card: one per game, made and formatted on first launch ──
    def load_saves(self):
        if not os.path.exists(self.save_file):
            self.core.card_insert(b"")          # a new card; the core formats it
            return
        try:
            with open(self.save_file, "rb") as fh:
                data = fh.read()
        except OSError as e:
            raise RuntimeError(f"couldn't read the memory card ({e.strerror})")
        if len(data) != cg.CARD_SIZE:
            raise RuntimeError(f"{self.save_file} is {len(data)} bytes, not a 2 MB card image")
        player.backup_save(self.save_file)
        self.core.card_insert(data)

    # ── Twilight Princess's switches ──
    def tp_apply(self):
        s = self.tp_set
        for k, which, _name in WW_SWITCHES if self.ww else TP_SWITCHES:
            self.core.set_tp(which, int(s[k]))
        if self.ww:
            return
        for which, k in ((cg.TP_CAM_X, "tp_cam_invert_x"), (cg.TP_CAM_Y, "tp_cam_invert_y")):
            self.core.set_tp(which, -s["tp_cam_speed"] if s[k] else s["tp_cam_speed"])
        self.core.set_tp(cg.TP_MUSIC_CUT, 100 - s["tp_music_volume"])
        self.core.set_tp(cg.TP_SE_CUT, 100 - s["tp_sfx_volume"])

    def tp_put(self, key: str, value) -> None:
        """From the next field."""
        self.tp_set[key] = value
        self.keep(key, value)
        with self.core_lock:
            self.tp_apply()

    def tp_free(self) -> bool:
        return self.tp and self.tp_set["tp_freecam"]

    def tp_flips(self, which, live=lambda: True):
        return [menu64.Row(name, lambda k=k: menu64.on_off(self.tp_set[k]),
                           menu64.toggle(lambda k=k: self.tp_set[k],
                                         lambda v, k=k: self.tp_put(k, bool(v))), live=live)
                for k, _w, name in which]

    def tp_steps(self, key: str, name: str, options, live=lambda: True):
        return menu64.Row(name, lambda: f"{self.tp_set[key]}%",
                          menu64.choose(options, lambda: self.tp_set[key],
                                        lambda v: self.tp_put(key, v)), steps=True, live=live)

    # ── the picture ──
    def auto_scale(self, oh: int) -> int:
        return window_scale(oh)

    def gpu_options(self, first: bool = False):
        if first or self.msaa_want != self.msaa_asked:
            self.msaa_asked = self.msaa_want
            self.msaa = max(0, self.core.hle_msaa(self.msaa_want))
        if first or self.aniso_want != self.aniso_asked:
            self.aniso_asked = self.aniso_want
            self.aniso = max(0, self.core.hle_aniso(self.aniso_want))
        # fast forward shows 1 field in 3: no in-betweens
        interp = self.interp_want and not getattr(self, "ff", False)
        if first or interp != self.interp_asked:
            self.interp_asked = interp
            self.core.hle_interp(interp)
        self.core.set_wide(self.wide_want)
        self.wide = self.core.wide()            # the game's own picture, a field behind at most

    def msaa_name(self) -> str:
        return f"{self.msaa_want}X" if self.msaa_want else "OFF"

    def aniso_name(self) -> str:
        if not self.aniso_want:
            return "OFF"
        name = f"{self.aniso_want}X"
        if self.aniso_asked == self.aniso_want and self.aniso != self.aniso_want:
            name += f" ({self.aniso}X)" if self.aniso > 1 else " (NOT ON THIS GPU)"
        return name

    def set_aniso(self, value: int) -> None:
        self.aniso_want = value
        self.keep("gc_aniso", value)

    def set_interp(self, on: bool) -> None:
        """The console thread takes it up in gpu_options."""
        self.interp_want = bool(on)
        self.keep("gc_interp", self.interp_want)

    def set_msaa(self, value: int) -> None:
        self.msaa_want = value
        self.keep("gc_msaa", value)

    def set_res(self, value: str) -> None:
        self.res = value
        self.keep("gc_scale", value)

    def toggle_wide(self):
        if not self.zelda:
            return
        if not self.gpu:
            self.say("16:9 NEEDS THE GPU RENDERER", bad=True)
            return
        self.wide_want = not self.wide_want
        self.keep("gc_widescreen", self.wide_want)
        self.say("16:9 ON" if self.wide_want else "16:9 OFF")

    def renderer_value(self) -> str:
        now = "GPU" if self.gpu else "SOFTWARE"
        want = "GPU" if self.want == "fast" else "SOFTWARE"
        return now if now == want else want + " NEXT LAUNCH"

    def cycle_renderer(self):
        self.want = "accurate" if self.want == "fast" else "fast"
        self.keep("gc_renderer", "gpu" if self.want == "fast" else "software")
        self.say("RENDERER: " + self.renderer_value())

    def cycle_scale(self):
        if not self.gpu:
            self.say("RESOLUTION NEEDS THE GPU RENDERER", bad=True)
        else:
            super().cycle_scale()

    def renderer_note(self) -> str:
        return f"gpu {self.scale}x" if self.gpu else "software"

    # ── save states and reset ──
    def run_jobs(self):
        while self.jobs:
            self.jobs.pop(0)()

    def between_frames(self):
        self.run_jobs()

    def state_file(self, n: int) -> str:
        return paths.state_path(self.save_as, self.slot, n)

    def save_state(self, n: int):
        self.jobs.append(lambda: self.do_save(n))

    def load_state(self, n: int):
        writing = self.state_writer and self.state_writer.is_alive()
        if not self.jobs and not writing and not os.path.exists(self.state_file(n)):
            self.say(f"NO STATE IN SLOT {n}", bad=True)
            return False
        self.jobs.append(lambda: self.do_load(n))
        return True

    def reset(self):
        self.jobs.append(self.do_reset)

    def finish_writing(self):
        if self.state_writer:
            self.state_writer.join()
            self.state_writer = None

    def do_save(self, n: int):
        self.finish_writing()
        data = self.core.state_data()
        if not data:
            self.say(f"STATE {n} NOT SAVED", bad=True)
            return

        def write():                # 45 MB, mostly packing: the game plays on meanwhile
            try:
                paths.write_atomic(self.state_file(n), zlib.compress(data, 1))
                self.say(f"STATE {n} SAVED")
            except OSError as e:
                self.say(f"STATE {n} NOT SAVED: {e.strerror}".upper(), bad=True)
        self.say(f"SAVING STATE {n}")
        self.state_writer = threading.Thread(target=write, name="spark-state")
        self.state_writer.start()

    def do_load(self, n: int):
        self.finish_writing()
        try:
            with open(self.state_file(n), "rb") as fh:
                data = fh.read()
        except OSError:
            self.say(f"NO STATE IN SLOT {n}", bad=True)
            return
        if self.use_state(data):
            self.say(f"STATE {n} LOADED")
        else:
            self.say(f"STATE {n} IS FROM ANOTHER VERSION OR GAME", bad=True)

    def use_state(self, data: bytes) -> bool:
        """On the console thread."""
        try:
            if data[:1] == b"\x78":
                data = zlib.decompressobj().decompress(data, MAX_STATE)
            ok = self.core.load_state(data)
        except zlib.error:
            ok = False
        if ok:
            self.stopped = None
        return ok

    def leave(self, game, path: str, done=lambda: None):
        self.jobs.append(lambda: self.do_leave(game, path, done))

    def do_leave(self, game, path: str, done):
        data = self.core.state_data() if self.session.run.playing() else None
        if data:
            try:
                paths.write_atomic(path, zlib.compress(data, 1))
            except OSError as e:
                self.say(f"NOT SWITCHED: {e.strerror}".upper(), True)
                return
        done()
        self.next_game = game
        self.running = False

    def do_reset(self):
        self.flush_save(force=bool(self.save_due))
        self.core.reset()
        self.stopped = None
        self.say("RESET")

    # ── the pause menu ──
    def layout_key(self) -> str:
        return padgc.KEY

    def buttons_heading(self) -> str:
        return "RIGHT STICK: CAMERA" if self.tp_free() else "RIGHT STICK: C STICK"

    def menu_rows(self):
        R = menu64.Row
        rows = [R("RESUME", change=lambda d: menu64.RESUME if d == 0 else None), *self.seed_rows()]
        if self.tp:
            rows.append(R("CAMERA", heading=True))
            rows += self.tp_flips(TP_CAMERA)
            rows.append(self.tp_steps("tp_cam_speed", "CAMERA SPEED", CAM_SPEEDS, self.tp_free))
            rows += self.tp_flips((("tp_cam_invert_x", 0, "INVERT LEFT/RIGHT"),
                                   ("tp_cam_invert_y", 0, "INVERT UP/DOWN")), self.tp_free)
            rows.append(R("PLAY", heading=True))
            rows += self.tp_flips(TP_PLAY)
            rows.append(R("CHEATS", heading=True))
            rows += self.tp_flips(TP_CHEATS)
        if self.ww:
            rows.append(R("PLAY", heading=True))
            rows += self.tp_flips(WW_PLAY)
            rows.append(R("CHEATS", heading=True))
            rows += self.tp_flips(WW_CHEATS)
        rows += [R("SOUND", heading=True),
                 R("VOLUME", lambda: f"{self.volume}%",
                   menu64.choose(VOLUMES, lambda: self.volume, self.set_volume), steps=True)]
        if self.tp:
            rows += [self.tp_steps("tp_music_volume", "MUSIC", VOLUMES),
                     self.tp_steps("tp_sfx_volume", "EFFECTS", VOLUMES)]
        rows.append(R("PICTURE", heading=True))
        if self.gpu:
            rows.append(R("RESOLUTION", lambda: self.res_name() + (
                f" ({self.scale}X)" if self.res == "window" else ""),
                menu64.choose(SCALES, lambda: self.res, self.set_res, wrap=True), steps=True))
            rows.append(R("ANTI-ALIASING", self.msaa_name,
                          menu64.choose(MSAAS, lambda: self.msaa_want, self.set_msaa, wrap=True),
                          steps=True))
            rows.append(R("TEXTURE FILTERING", self.aniso_name,
                          menu64.choose(ANISOS, lambda: self.aniso_want, self.set_aniso, wrap=True),
                          steps=True))
            if self.zelda:
                rows.append(R("60 FPS", lambda: menu64.on_off(self.interp_want),
                              menu64.toggle(lambda: self.interp_want, self.set_interp)))
                rows.append(R("16:9", lambda: menu64.on_off(self.wide_want),
                              menu64.toggle(lambda: self.wide_want,
                                            lambda v: self.toggle_wide() if v != self.wide_want
                                            else None)))
        rows.append(R("RENDERER", self.renderer_value, lambda d: self.cycle_renderer()))
        if self.tp:
            rows += self.tp_flips(TP_PICTURE)
        return rows + self.last_rows()

    def help_lines(self):
        out = list(HELP)
        at = out.index("F12        SCREENSHOT") + 1
        out.insert(at, f"{'F9':<11}RENDERER {self.renderer_value()}")
        if self.gpu:
            now = f" ({self.scale}X)" if self.res == "window" else ""
            out.insert(at + 1, f"{'F10':<11}RESOLUTION {self.res_name()}{now}")
            if self.zelda:
                out.insert(at + 2, f"{'F8':<11}16:9 {menu64.on_off(self.wide_want)}")
        lb = self.labels
        if self.tp:
            out.append("R  LOOK AROUND (FREE CAMERA)")
            if self.tp_set["tp_quick_boots"]:
                out.append("B  IRON BOOTS")
        return out + ["", f"PAD MENU: GUIDE OR {lb['back']}+{lb['start']}",
                      f"FAST FORWARD: HOLD {lb['back']}+{lb['rt']}",
                      f"RIGHT STICK CAMERA, {lb['r3']} LOOK AROUND" if self.tp_free()
                      else "RIGHT STICK C STICK", "PAD BUTTONS: MENU > BUTTONS"]

    # ── input ──
    def let_go(self):
        super().let_go()
        self.carrows.clear()

    def other_key(self, name: Optional[str], down: bool):
        if name in CKEYS:
            (self.carrows.add if down else self.carrows.discard)(name)

    def read_input(self):
        lx, ly, rx, ry = (v / 32767 for v in self.sticks)
        if self.arrows:
            k = 0.5 if self.walk else 1.0
            lx = k * sum(ARROWS[a][0] for a in self.arrows)
            ly = -k * sum(ARROWS[a][1] for a in self.arrows)   # SDL's y grows downwards
        if self.carrows:
            rx = sum(CKEYS[a][0] for a in self.carrows)
            ry = -sum(CKEYS[a][1] for a in self.carrows)
        keys = self.kb
        travel = {"lt": self.trig[0], "rt": self.trig[1]}
        if self.pad_ff or self.back_held:
            travel["rt"] = 0                    # Back + RT is fast forward
        analog = {cg.L: 0, cg.R: 0}
        for src, v in travel.items():           # a trigger that is L or R: how far it's down
            bit = self.bits.get(src, 0)
            if bit in analog:
                v = v * 255 // 32767
                analog[bit] = max(analog[bit], v)
                if v >= TRIGGER_FULL:
                    keys |= bit
        for src in self.held:
            bit = self.bits.get(src, 0)
            if not (src in travel and bit in analog):
                keys |= bit
        if "r3" in self.held and not self.bits.get("r3") and self.tp_free():
            keys |= cg.LOOK
        if "l3" in self.held and not self.bits.get("l3") and self.tp and self.tp_set["tp_quick_boots"]:
            keys |= cg.BOOTS
        for bit in analog:                      # a button or key has no travel: all the way
            if keys & bit:
                analog[bit] = 255
        self.input = (self.fix_dpad(keys), stick(lx, -ly), stick(rx, -ry),
                      (analog[cg.L], analog[cg.R]))

    @staticmethod
    def fix_dpad(keys: int) -> int:
        """Opposite directions held together (keyboard) count as neither."""
        for pair in (cg.LEFT | cg.RIGHT, cg.UP | cg.DOWN):
            if keys & pair == pair:
                keys &= ~pair
        return keys

    def feed(self):
        if len(self.input) == 4:                # not before the window has read the controls
            self.core.set_input(0, *self.input)

    def rushing(self) -> bool:
        return False            # only Majora's Mask's cutscenes

    def frame_ran(self):
        self.run_seed()

    def plug_rumble(self):
        pass

    # ── closing ──
    def close_core(self):
        self.run_jobs()
        self.core.hle_disable()
        self.core.close()

    def close(self):
        try:
            super().close()
        finally:
            self.finish_writing()


def open_console(path: str) -> cg.CoreGC:
    image, changes = os.path.abspath(path), ()
    if gcseed.is_seed_path(path):               # the player's own disc, with the seed's changes
        image = gcseed.find_disc(path)
        changes = gcseed.changes_for(path, image)
    return cg.CoreGC(image, verbose=bool(os.environ.get("SPARK_PLAY_DEBUG")), changes=changes)


def main(disc: str, slot: int, settings=None, seed=None) -> int:
    settings = settings if settings is not None else paths.load_settings()
    if TEMPLE:
        look.in_game(settings["theme"])
    if not cg.available():
        print("spark-play: the GameCube core isn't built (run make)", file=sys.stderr)
        return CANT_OPEN
    try:
        console = open_console(disc)
    except ValueError as e:
        print(f"spark-play: the GameCube core can't run it: {e}", file=sys.stderr)
        return CANT_OPEN
    except OSError as e:
        print(f"spark-play: {e}", file=sys.stderr)
        return 1
    try:
        game = Game(console, disc, slot, settings, seed)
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
    return player64.go_on(game)
