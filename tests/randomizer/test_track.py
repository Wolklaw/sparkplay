"""The seeds' tracker.

  PYTHONPATH=frontend python3 -m unittest discover -s tests/randomizer"""

import os
import tempfile
import unittest

from sparkplay import menu64, track64
from sparkplay.rando import engine, seed as seeds, track

WHO = [("Ann", "oot", None), ("Ann", "mm", None), ("Bob", "tp", None)]


class Tracking(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.seed = engine.make("Test", WHO, "track")

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.found = seeds.Found(self.seed, os.path.join(self.tmp.name, "found"))

    def test_every_place_is_in_one_area(self):
        for n, w in enumerate(self.seed.worlds):
            areas = track.Track(self.seed, n).areas(self.found)
            names = [p for a in areas for p in a.now + a.later]
            self.assertCountEqual(names, w.places)
            self.assertTrue(any(a.now for a in areas))
            self.assertLess(len(areas), 40)

    def test_the_way_through(self):
        """Every step of the seed's own way through is one the tracker says can be taken."""
        tracks = [track.Track(self.seed, n) for n in range(3)]
        self.assertTrue(self.seed.path)
        for step in self.seed.path:
            reached = [t.reached(self.found) for t in tracks]
            for n, place in step:
                self.assertIn(place, reached[n])
            for n, place in step:
                self.found.add(n, place)
        n, place = self.seed.path[0][0]
        owner, item = self.seed.worlds[n].places[place]
        self.assertIn((place, item if owner == n else f"{item} > {self.seed.called(owner, n)}"),
                      [h for a in tracks[n].areas(self.found) for h in a.had])
        self.assertGreaterEqual(tracks[owner].items(self.found)[item], 1)

    def test_gold_skulltulas(self):
        for kind in "dungeons", "all":
            seed = engine.make("Test", [("Ann", "oot", dict(skulltulas=kind))], kind)
            found = seeds.Found(seed, os.path.join(self.tmp.name, kind))
            t = track.Track(seed, 0)
            for step in seed.path:
                reached = t.reached(found)
                for n, place in step:
                    self.assertIn(place, reached)
                    found.add(n, place)
            self.assertLess(len(t.areas(found)), 40)

    def test_everything_found(self):
        self.found.order = [(n, p) for n, w in enumerate(self.seed.worlds) for p in w.places]
        self.found.known = set(self.found.order)
        for n in range(3):
            t = track.Track(self.seed, n)
            self.assertFalse([a for a in t.areas(self.found) if a.now or a.later])
            self.assertLessEqual(set(self.seed.worlds[n].places), t.reached(self.found))

    def test_menu(self):
        menu = menu64.Menu(lambda: track64.rows(self.seed, 0, self.found))
        menu.open()
        self.assertEqual([r.label.strip() for r in menu.rows], ["PLACES FOUND", "MAJORA'S MASK", "BOB"])
        self.assertIsNone(menu.rows[2].change)          # someone else's
        menu.press("ok")
        self.assertEqual(menu.page, "Places")
        menu.press("down")
        menu.press("ok")
        shown = [r.label for r in menu.rows]
        self.assertTrue(shown[0].startswith("YOU CAN GET"))
        self.assertTrue(all(len(x) <= menu64.WIDTH for x in shown))
        items = {i.upper() for w in self.seed.worlds for _, i in w.places.values()}
        self.assertFalse(items.intersection(r.label for r in menu.rows if r.note))
        for _ in range(2):
            menu.press("back")
        self.assertEqual(menu.page, "main")

    def test_the_last_rows_notes_show(self):
        menu = menu64.Menu(lambda: [menu64.Row(f"R{i}") for i in range(9)] + [menu64.Row(x, note=True) for x in "ab"])
        menu.open()
        menu.press("up")
        self.assertEqual(menu.at, 8)
        self.assertEqual([r[1] for r in menu.view(5)], ["", "R6", "R7", "R8", "a", "b"])
