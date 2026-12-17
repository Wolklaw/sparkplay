"""The GameCube window's pause menu and controls, without a window or a game."""
import threading
import unittest

from sparkplay import coregc as cg, menu64, padgc, paths, player64, playergc


class FakeCore:
    def __init__(self, gid):
        self.game_id = gid
        self.tp = {}

    def set_tp(self, which, value):
        self.tp[which] = value


class Game(playergc.Game):
    def __init__(self, gid, gpu=True, **settings):
        self.core, self.settings = FakeCore(gid), dict(paths.DEFAULTS, **settings)
        self.session = None
        self.core_lock, self.size = threading.RLock(), (640, 480)
        self.kept = {}
        self.gpu, self.scale, self.volume, self.paused = gpu, 2, 100, True
        self.kb, self.arrows, self.walk, self.held = 0, set(), False, set()
        self.sticks, self.trig, self.pad_ff, self.back_held = [0, 0, 0, 0], [0, 0], False, False
        self.labels = player64.pad64.LABELS if hasattr(player64.pad64, "LABELS") else {}
        self.read_settings()
        self.bits = padgc.bits(padgc.default(padgc.KEY, True))

    def keep(self, key, value):
        self.kept[key] = value

    def say(self, *a, **k):
        pass

    def last_rows(self):
        return []


class MenuTest(unittest.TestCase):
    def walk(self, g):
        rows = {}
        for r in g.menu_rows():
            self.assertIsInstance(r.live(), bool)
            if r.value:
                self.assertIsInstance(r.value(), str)
            if not r.heading:
                self.assertNotIn(r.label, rows)
                rows[r.label] = r
        return rows

    def test_every_row_can_be_drawn(self):
        for gid in ("GZ2E01", "GALE01"):
            for gpu in (True, False):
                for free in (True, False):
                    rows = self.walk(Game(gid, gpu, tp_freecam=free))
                    self.assertEqual("60 FPS" in rows, gpu and gid == "GZ2E01")
                    self.assertEqual("FREE CAMERA (RIGHT STICK)" in rows, gid == "GZ2E01")

    def test_twilight_princess_rows_reach_the_game_and_the_settings(self):
        g = Game("GZ2E01")
        rows = self.walk(g)
        for key, which, label in playergc.TP_SWITCHES:
            was = g.tp_set[key]
            rows[label].change(0)
            self.assertEqual(g.core.tp[which], int(not was), label)
            self.assertEqual(g.kept[key], not was, label)
        g = Game("GZ2E01")
        rows = self.walk(g)
        rows["INVERT UP/DOWN"].change(1)
        self.assertEqual(g.core.tp[cg.TP_CAM_Y], -100)
        self.assertEqual(g.core.tp[cg.TP_CAM_X], 100)
        rows["MUSIC"].change(-1)
        self.assertEqual(g.core.tp[cg.TP_MUSIC_CUT], 100 - g.tp_set["tp_music_volume"])
        self.assertGreater(g.core.tp[cg.TP_MUSIC_CUT], 0)
        rows["60 FPS"].change(1)
        rows["16:9"].change(1)
        self.assertTrue(g.interp_want and g.wide_want)
        self.assertEqual((g.kept["gc_interp"], g.kept["gc_widescreen"]), (True, True))

    def test_settings_that_mean_nothing_are_the_defaults(self):
        g = Game("GZ2E01", gc_scale="?", gc_msaa=3, gc_aniso="x", tp_cam_speed="fast",
                 tp_music_volume=900)
        self.assertEqual((g.res, g.msaa_want, g.aniso_want), ("window", 4, 16))
        self.assertEqual((g.tp_set["tp_cam_speed"], g.tp_set["tp_music_volume"]), (100, 100))
        self.walk(g)

    def test_wind_waker_rows_reach_the_game_and_the_settings(self):
        g = Game("GZLE01")
        rows = self.walk(g)
        for key, which, label in playergc.WW_SWITCHES:
            self.assertFalse(g.tp_set[key], key)            # all off to begin with
            self.assertEqual(g.core.tp[which], 0, label)
            rows[label].change(0)
            self.assertEqual(g.core.tp[which], 1, label)
            self.assertIs(g.kept[key], True, label)
        self.assertNotIn("ALL POE SOULS", rows)
        self.assertNotIn("INFINITE LANTERN OIL", rows)

    def test_the_wind_wakers_cheats_are_its_own_settings(self):
        g = Game("GZLE01", tp_inf_health=True, ww_inf_rupees=True)
        self.assertEqual(g.core.tp[cg.TP_INF_HEALTH], 0)    # Twilight Princess's doesn't turn it on
        self.assertEqual(g.core.tp[cg.TP_INF_RUPEES], 1)
        g = Game("GZ2E01", ww_inf_health=True)
        self.assertEqual(g.core.tp[cg.TP_INF_HEALTH], 0)

    def test_the_defaults_have_every_switch(self):
        for table in (playergc.TP_SWITCHES, playergc.WW_SWITCHES):
            for key, _which, _label in table:
                self.assertIn(key, paths.DEFAULTS)
                self.assertIn(key, paths.PLAYER_KEYS)
            self.assertEqual(len({w for _k, w, _l in table}), len(table))      # one switch each in the core

    def test_the_settings_page_has_the_menus_cheats(self):
        from sparkplay import settings_panel
        for page, menu in ((settings_panel.TP_CHEATS, playergc.TP_CHEATS),
                           (settings_panel.WW_CHEATS, playergc.WW_CHEATS)):
            self.assertEqual([k for k, _t, _h in page], [k for k, _w, _l in menu])


class InputTest(unittest.TestCase):
    def read(self, g):
        g.read_input()
        return g.input

    def test_buttons_where_they_say(self):
        g = Game("GALE01")
        for src, bit in (("east", cg.A), ("south", cg.B), ("north", cg.X), ("west", cg.Y),
                         ("rb", cg.Z), ("start", cg.START)):
            g.held = {src}
            self.assertEqual(self.read(g)[0], bit, src)

    def test_a_trigger_is_analog(self):
        g = Game("GALE01")
        g.held, g.trig = {"lt"}, [16384, 0]
        keys, _l, _r, (l, r) = self.read(g)
        self.assertEqual((keys, r), (0, 0))
        self.assertAlmostEqual(l, 127, delta=1)
        g.trig = [32767, 0]
        self.assertEqual(self.read(g)[0], cg.L)

    def test_sticks(self):
        g = Game("GALE01")
        g.sticks = [32767, 0, 0, -32767]             # SDL's y grows downwards
        self.assertEqual(self.read(g)[1:3], ((cg.STICK_MAX, 0), (0, cg.STICK_MAX)))
        x, y = playergc.stick(1, 1)
        self.assertLess(x * x + y * y, cg.STICK_MAX ** 2 * 1.03)

    def test_the_stick_click_looks_around_in_twilight_princess_only(self):
        for gid, free, want in (("GZ2E01", True, cg.LOOK), ("GZ2E01", False, 0), ("GALE01", True, 0)):
            g = Game(gid, tp_freecam=free)
            g.held = {"r3"}
            self.assertEqual(self.read(g)[0], want)

    def test_opposite_directions_are_neither(self):
        self.assertEqual(playergc.Game.fix_dpad(cg.LEFT | cg.RIGHT | cg.UP), cg.UP)


class LayoutTest(unittest.TestCase):
    def test_a_layout_from_the_settings_file_is_checked(self):
        for nintendo in (True, False):
            d = padgc.default(padgc.KEY, nintendo)
            self.assertEqual(padgc.clean(d, nintendo), d)
            self.assertEqual(padgc.clean("nonsense", nintendo), d)
        got = padgc.clean({"A": ["south", "south", "nope"], "B": ["south"], "X": 5}, True)
        self.assertEqual((got["A"], got["B"], got["X"]), (["south"], [], []))


if __name__ == "__main__":
    unittest.main()
