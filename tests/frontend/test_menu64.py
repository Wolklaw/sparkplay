"""The N64 pause menu's rows and commands, and the settings it keeps, without a window."""
import json
import os
import tempfile
import unittest
from unittest import mock

from sparkplay import menu64, paths
from sparkplay.menu64 import CONTROLS, RESUME, Menu, Row


class Model:
    def __init__(self):
        self.cam = True
        self.speed = 100
        self.quit = False

    def rows(self):
        return [
            Row("RESUME", change=lambda d: RESUME if d == 0 else None),
            Row("CAMERA", heading=True),
            Row("FREE CAMERA", lambda: menu64.on_off(self.cam),
                menu64.toggle(lambda: self.cam, lambda v: setattr(self, "cam", v))),
            Row("SPEED", lambda: f"{self.speed}%",
                menu64.choose((50, 100, 200), lambda: self.speed,
                              lambda v: setattr(self, "speed", v)),
                steps=True, live=lambda: self.cam),
            Row("GAME", heading=True),
            Row("CONTROLS", change=lambda d: CONTROLS if d == 0 else None),
            Row("QUIT", change=lambda d: setattr(self, "quit", True) if d == 0 else None),
        ]


class MenuTest(unittest.TestCase):
    def setUp(self):
        self.m = Model()
        self.menu = Menu(self.m.rows)
        self.menu.open()

    def label(self):
        return self.menu.current().label

    def test_cursor_skips_headings_and_wraps(self):
        self.assertEqual(self.label(), "RESUME")
        self.menu.press("down")
        self.assertEqual(self.label(), "FREE CAMERA")
        self.menu.press("up")
        self.menu.press("up")
        self.assertEqual(self.label(), "QUIT")
        self.menu.press("down")
        self.assertEqual(self.label(), "RESUME")

    def test_resume_and_back(self):
        self.assertEqual(self.menu.press("ok"), RESUME)
        self.assertEqual(self.menu.press("back"), RESUME)
        self.assertIsNone(self.menu.press("left"))     # RESUME has no value to step

    def test_toggle(self):
        self.menu.press("down")
        self.menu.press("ok")
        self.assertFalse(self.m.cam)
        self.menu.press("right")
        self.assertTrue(self.m.cam)
        self.menu.press("left")
        self.assertFalse(self.m.cam)

    def test_steps_clamp_and_live(self):
        self.menu.press("down")
        self.menu.press("down")
        self.assertEqual(self.label(), "SPEED")
        for _ in range(3):
            self.menu.press("right")
        self.assertEqual(self.m.speed, 200)
        self.menu.press("left")
        self.assertEqual(self.m.speed, 100)
        self.m.cam = False                       # not live: presses do nothing
        self.menu.press("right")
        self.assertEqual(self.m.speed, 100)
        row = [v for v in self.menu.view(20) if v[1] == "SPEED"][0]
        self.assertFalse(row[4])
        self.assertEqual(row[2], "100%")         # no < > when it can't change

    def test_selected_steps_row_shows_arrows(self):
        self.menu.press("down")
        self.menu.press("down")
        row = [v for v in self.menu.view(20) if v[1] == "SPEED"][0]
        self.assertEqual(row[2], "< 100% >")
        self.assertTrue(row[3])

    def test_controls_page(self):
        self.menu.press("up")
        self.menu.press("up")
        self.assertEqual(self.label(), "CONTROLS")
        self.assertIsNone(self.menu.press("ok"))
        self.assertEqual(self.menu.page, CONTROLS)
        self.assertIsNone(self.menu.press("back"))    # back leaves the page, not the menu
        self.assertEqual(self.menu.page, "main")

    def test_sub_page(self):
        sub = []
        page = menu64.Page("BUTTONS", lambda: [
            Row("A", lambda: "EAST", lambda d: sub.append(d)),
            Row("", heading=True),
            Row("RESET", change=lambda d: sub.append("reset"))], "SUB HINT")
        self.menu.rows[0] = Row("BUTTONS", change=lambda d: page if d == 0 else None)
        self.assertIsNone(self.menu.press("ok"))
        self.assertEqual((self.menu.page, self.label(), self.menu.hint()),
                         ("BUTTONS", "A", "SUB HINT"))
        self.menu.press("left")                  # a row with a value takes left / right
        self.menu.press("down")                  # the blank heading is skipped
        self.menu.press("ok")
        self.assertEqual(sub, [-1, "reset"])
        self.assertIsNone(self.menu.press("back"))   # back to the main page, same row
        self.assertEqual((self.menu.page, self.label()), ("main", "BUTTONS"))
        self.assertEqual(self.menu.press("back"), RESUME)

    def test_open_rebuilds(self):
        self.menu.press("down")
        self.menu.open()
        self.assertEqual(self.label(), "RESUME")

    def test_view_scrolls_to_the_cursor(self):
        fit = 3
        for _ in range(4):                       # to QUIT, the last row
            self.menu.press("down")
        self.assertEqual(self.label(), "QUIT")
        v = self.menu.view(fit)
        labels = [x[1] for x in v if x[0] in ("row", "heading")]
        self.assertIn("QUIT", labels)
        self.assertEqual(len(labels), fit)
        self.assertEqual(v[0][0], "more_up")
        self.assertNotEqual(v[-1][0], "more_down")
        self.menu.press("down")                  # wraps to the top
        v = self.menu.view(fit)
        self.assertEqual(v[0][1], "RESUME")
        self.assertEqual(v[-1][0], "more_down")

    def test_fit_rows(self):
        self.assertGreaterEqual(menu64.fit_rows(320, 240), 3)
        self.assertGreater(menu64.fit_rows(1920, 1080), menu64.fit_rows(640, 480) - 1)


class SettingsTest(unittest.TestCase):
    """The menu writes single keys; the library keeps them when it saves its own copy."""

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        cfg = os.path.join(self.dir.name, "settings.json")
        for name, value in (("CONFIG", cfg), ("CONFIG_DIR", self.dir.name)):
            p = mock.patch.object(paths, name, value)
            p.start()
            self.addCleanup(p.stop)

    def read(self):
        with open(paths.CONFIG) as fh:
            return json.load(fh)

    def test_update_keeps_other_keys(self):
        paths.save_settings({"rom_dirs": ["/x"], "n64_fast_text": False})
        paths.update_settings({"n64_fast_text": True})
        got = self.read()
        self.assertEqual(got["rom_dirs"], ["/x"])
        self.assertTrue(got["n64_fast_text"])

    def test_renderer_auto(self):
        """A first launch (no setting) asks for auto; auto is the fast renderer only for a game
        the OoT / MM switches know, and a stored choice wins."""
        from types import SimpleNamespace
        from sparkplay import player64
        with mock.patch.dict(os.environ, {"SPARK_PLAY_N64_RENDERER": ""}):
            self.assertEqual(player64.renderer_setting(paths.load_settings()), "auto")
            paths.update_settings({"n64_renderer": "accurate"})
            self.assertEqual(player64.renderer_setting(paths.load_settings()), "accurate")
        zelda = SimpleNamespace(set_enhancement=lambda which, value: True)
        other = SimpleNamespace(set_enhancement=lambda which, value: False)
        self.assertEqual(player64.auto_renderer(zelda), "fast")
        self.assertEqual(player64.auto_renderer(other), "accurate")

    def test_update_without_a_file(self):
        paths.update_settings({"n64_cam_speed": 150})
        self.assertEqual(self.read()["n64_cam_speed"], 150)

    def test_library_save_keeps_game_changes(self):
        lib = {"rom_dirs": ["/x"], "n64_freecam": True, "n64_cam_speed": 100}
        paths.save_settings(lib)
        paths.update_settings({"n64_freecam": False, "n64_cam_speed": 200})   # the game's menu
        paths.refresh_player_keys(lib)
        lib["rom_dirs"] = ["/y"]
        paths.save_settings(lib)
        got = self.read()
        self.assertEqual(got["rom_dirs"], ["/y"])
        self.assertFalse(got["n64_freecam"])
        self.assertEqual(got["n64_cam_speed"], 200)


class TextSpeed(unittest.TestCase):
    def test_values(self):
        from sparkplay import core64, player64
        def got(v):
            return dict(player64.enhancement_values({"n64_fast_text": v}))[core64.ENH_FAST_TEXT]
        self.assertEqual(got(False), 0)
        self.assertEqual(got(True), 1)          # "faster text" on, from before: 2x
        self.assertEqual(got(4), 4)
        self.assertEqual(got("x"), 0)           # a bad value: the default
        self.assertEqual(set(player64.TEXT_SPEEDS), {0, 1, 2, 4})


class Volume(unittest.TestCase):
    def test_values(self):
        from sparkplay import core64, paths, player64
        self.assertEqual(player64.volume_setting({}), 100)
        self.assertEqual(player64.volume_setting({"n64_volume": 40}), 40)
        self.assertEqual(player64.volume_setting({"n64_volume": 250}), 100)
        self.assertEqual(player64.volume_setting({"n64_volume": "x"}), 100)
        self.assertIn("n64_volume", paths.PLAYER_KEYS)
        got = dict(player64.enhancement_values({"n64_music_volume": 30}))
        self.assertEqual((got[core64.ENH_MUSIC_VOL], got[core64.ENH_SFX_VOL]), (30, 100))
        self.assertEqual((player64.VOLUMES[0], player64.VOLUMES[-1]), (0, 100))


class Switches(unittest.TestCase):
    def test_every_switch_has_a_default_and_is_kept(self):
        from sparkplay import paths, player64
        for key, _which, default in player64.ENHANCEMENTS:
            self.assertIn(key, paths.DEFAULTS)
            self.assertIn(key, paths.PLAYER_KEYS)
        self.assertEqual(len({w for _k, w, _d in player64.ENHANCEMENTS}), len(player64.ENHANCEMENTS))


class PadLayout(unittest.TestCase):
    """The N64 buttons on a modern pad (pad64), and the player's use of them."""

    def setUp(self):
        from sparkplay import pad64
        self.p = pad64

    def reach(self, layout_key, layout):
        got = set()
        for src, bits in self.p.bits(layout).items():
            if self.p.usable(layout_key, src):
                got |= {n for n, b in self.p.BUTTONS if bits & b}
        return got

    def test_every_n64_button_reachable(self):
        """The free camera takes the right stick: every button a game needs stays on the pad."""
        for nin in (False, True):
            for key in self.p.LAYOUTS:
                lay = self.p.default(key, nin)
                self.assertEqual((set(self.p.NEEDED) | {"L"}) - self.reach(key, lay), set(),
                                 f"{key} nintendo={nin}")
                used = [s for srcs in lay.values() for s in srcs]
                self.assertEqual(len(used), len(set(used)), "an input on two buttons")
                self.assertFalse(key == "camera" and set(used) & set(self.p.RSTICK))
                # Back+Start opens the menu: Back pressing N64 Start would open the game's too
                self.assertNotIn("back", used)

    def test_a_follows_the_nintendo_setting(self):
        """A is the button printed A: right on a Nintendo-style pad, bottom on an Xbox one."""
        self.assertEqual(self.p.default("camera", True)["A"], ["east"])
        self.assertEqual(self.p.default("camera", True)["B"], ["south"])
        self.assertEqual(self.p.default("camera", False)["A"], ["south"])
        self.assertEqual(self.p.default("camera", False)["B"], ["west"])
        cam = self.p.default("camera", True)
        self.assertEqual([cam[n][-1] for n in ("C-UP", "C-DOWN", "C-LEFT", "C-RIGHT")],
                         ["dup", "ddown", "dleft", "dright"])

    def test_bind(self):
        lay = self.p.default("camera", True)
        self.assertIsNone(self.p.bind(lay, "C-UP", "lb", "camera"))   # L's only input moves
        self.assertEqual(lay["C-UP"], ["lb", "r3"])                    # (L isn't needed)
        self.assertEqual(lay["L"], [])
        self.assertIsNone(self.p.bind(lay, "L", "dup", "camera"))      # C-Up keeps lb
        self.assertEqual((lay["C-UP"], lay["L"]), (["lb", "r3"], ["dup"]))
        self.assertEqual(self.p.bind(lay, "C-UP", "east", "camera"), "A WOULD HAVE NO BUTTON")
        self.assertEqual(lay["A"], ["east"])
        self.assertIn("CAMERA", self.p.bind(lay, "C-UP", "rs_up", "camera"))
        self.assertIsNone(self.p.bind(lay, "C-UP", "west", "camera"))  # C-Left keeps dleft
        self.assertEqual(lay["C-UP"], ["west", "lb"])                  # two at most
        self.assertEqual(lay["C-LEFT"], ["dleft"])
        self.assertEqual(self.p.remove_last(lay, "C-LEFT"), "C-LEFT NEEDS A BUTTON")
        self.assertIsNone(self.p.remove_last(lay, "C-UP"))
        self.assertEqual(lay["C-UP"], ["west"])
        self.assertIsNone(self.p.bind(self.p.default("stick", False), "A", "rs_down", "stick"))

    def test_load_checks_the_file(self):
        bad = {"n64_buttons": {"camera": {"A": ["east", "east", "nope", "rs_up"], "B": "south",
                                          "C-UP": ["east", "r3"]},
                               "stick": 7}}
        got = self.p.load(bad, True)
        self.assertEqual(got["stick"], self.p.default("stick", True))
        self.assertEqual(got["camera"]["A"], ["east"])
        self.assertEqual(got["camera"]["B"], [])
        self.assertEqual(got["camera"]["C-UP"], ["r3"])
        self.assertEqual(self.p.load(None, False), {k: self.p.default(k, False)
                                                     for k in self.p.LAYOUTS})
        self.assertIn("n64_buttons", paths.DEFAULTS)
        self.assertIn("n64_buttons", paths.PLAYER_KEYS)

    def test_names(self):
        n = self.p.names(None, True)
        self.assertEqual((n["east"], n["rt"], n["start"]), ("A", "ZR", "PLUS"))
        n = self.p.names(self.p.family(5), True)                       # a PS4 pad
        self.assertEqual((n["south"], n["rb"]), ("CROSS", "R1"))
        n = self.p.names(self.p.family(3), True, {"south": "A", "east": None})
        self.assertEqual((n["south"], n["east"], n["lt"]), ("A", "B", "LT"))
        self.assertEqual(self.p.describe(["east", "dup"], self.p.names(None, True)),
                         "A / D-PAD UP")
        self.assertEqual(self.p.describe([], n), "-")

    def test_menu_ok_is_the_a_button(self):
        from sparkplay import player64, sdl
        self.assertEqual(player64.menu_pad(True)[sdl.PAD_EAST], "ok")
        self.assertEqual(player64.menu_pad(True)[sdl.PAD_SOUTH], "back")
        self.assertEqual(player64.menu_pad(False)[sdl.PAD_SOUTH], "ok")
        self.assertEqual(player64.menu_pad(False)[sdl.PAD_EAST], "back")

    def test_dpad_in_menus(self):
        """With the free camera layout the pad's D-pad is the C buttons; while the core says a
        menu is up it is the N64 D-pad instead, and the other C buttons stay where they are."""
        from types import SimpleNamespace
        from sparkplay import core64 as c64, pad64, player64
        bits = pad64.bits(pad64.default("camera", False))
        g = SimpleNamespace(sticks=(0, 0, 0, 0), arrows=(), walk=False, kb=0, held={"dup", "east"},
                            bits=bits, freecam=True, paused=False, menu_up=False,
                            dpad_equip=False, fix_dpad=player64.Game.fix_dpad)
        player64.Game.read_input(g)
        self.assertEqual(g.input[0], bits["dup"] | bits["east"])
        self.assertFalse(g.input[0] & c64.DUP)
        g.menu_up = True
        player64.Game.read_input(g)
        self.assertEqual(g.input[0], c64.DUP | bits["east"])
        g.held = {"dleft", "dright"}                  # both ways at once: neither
        player64.Game.read_input(g)
        self.assertEqual(g.input[0], 0)

    def test_dpad_equip_in_play(self):
        """D-pad boots and tunics on (the core says so): in play too, the pad's D-pad is the
        N64 D-pad, not the C buttons the free camera layout puts there."""
        from types import SimpleNamespace
        from sparkplay import core64 as c64, pad64, player64
        bits = pad64.bits(pad64.default("camera", False))
        g = SimpleNamespace(sticks=(0, 0, 0, 0), arrows=(), walk=False, kb=0, held={"dleft", "east"},
                            bits=bits, freecam=True, paused=False, menu_up=False,
                            dpad_equip=True, fix_dpad=player64.Game.fix_dpad)
        player64.Game.read_input(g)
        self.assertEqual(g.input[0], c64.DLEFT | bits["east"])
        g.dpad_equip = False
        player64.Game.read_input(g)
        self.assertEqual(g.input[0], bits["dleft"] | bits["east"])


if __name__ == "__main__":
    unittest.main()
