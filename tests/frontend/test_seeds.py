"""The library's side of our own seeds: their files, the players' names, and the worlds to pick from."""

import os
import tempfile
import unittest
from unittest import mock

from sparkplay import paths, seed_panel, together
from sparkplay.rando import engine, seed as seeds


class FileName(unittest.TestCase):
    def test_what_no_file_can_be_called_is_left_out(self):
        self.assertEqual(seed_panel.file_name('My: "best" seed?'), "My best seed")
        self.assertEqual(seed_panel.file_name("../../up"), "up")
        self.assertEqual(seed_panel.file_name("NUL"), "_NUL")
        for nothing in ("", "...", "???", "   "):
            self.assertEqual(seed_panel.file_name(nothing), "Seed")
        self.assertLessEqual(len(seed_panel.file_name("x" * 300)), 60)


class Names(unittest.TestCase):
    def test_names(self):
        self.assertEqual(seed_panel.names_in("Ann,  Bob   Lee , ,"), ["Ann", "Bob Lee"])
        self.assertEqual(seed_panel.names_in(" , "), [seed_panel.PLAYER])

    def test_what_they_cannot_be(self):
        for text in ("Ann, ann", "x" * (seed_panel.NAME_LONGEST + 1),
                     ",".join(f"P{i}" for i in range(seed_panel.PLAYERS + 1))):
            with self.assertRaises(ValueError):
                seed_panel.names_in(text)


class Make(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        p = mock.patch.object(paths, "RANDOMIZED", self.dir.name)
        p.start()
        self.addCleanup(p.stop)

    def test_two_players(self):
        path = seed_panel.make("Two", "abc", {"oot": engine.settings_of("oot", None)}, "Ann, Bob")
        self.assertEqual(os.path.dirname(path), self.dir.name)
        seed = seeds.read(path)
        self.assertEqual(seed.file, path)
        self.assertEqual([w.player for w in seed.worlds], ["Ann", "Bob"])
        self.assertEqual(together.world_names(seed), ["Ann", "Bob"])

    def test_games_of_one_seed(self):
        chosen = {g: engine.settings_of(g, None) for g in ("oot", "mm")}
        path = seed_panel.make("Mixed", "abc", chosen, "Ann, Bob", {"Ann": ["oot", "mm"], "Bob": ["mm"]})
        seed = seeds.read(path)
        self.assertEqual([(w.player, w.game) for w in seed.worlds], [("Ann", "oot"), ("Ann", "mm"), ("Bob", "mm")])
        self.assertEqual([seed.others(n) for n in range(3)], [[1], [0], []])
        left = {seed.left_file(n, slot) for n in range(3) for slot in (1, 2)}
        self.assertEqual(len(left), 6)
        self.assertEqual({len({i[0] for i in w.places.values()}) for w in seed.worlds}, {3})

    def test_same_code_same_seed_and_no_file_written_over(self):
        chosen = {"oot": engine.settings_of("oot", None)}
        a, b = (seed_panel.make("One", "abc", chosen) for _ in range(2))
        self.assertNotEqual(a, b)
        with open(a, "rb") as x, open(b, "rb") as y:
            self.assertEqual(x.read(), y.read())


if __name__ == "__main__":
    unittest.main()
