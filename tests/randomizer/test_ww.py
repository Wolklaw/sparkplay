"""The Wind Waker's places, against what the running game's watched for.

  PYTHONPATH=frontend python3 -m unittest discover -s tests/randomizer"""

import itertools
import unittest

from sparkplay.rando import engine, ww, ww_patches, ww_run


class Places(unittest.TestCase):
    def setUp(self):
        self.places = ww.map_of(engine.settings_of("ww")).places
        self.named = {p.match[1]: p for p in self.places.values() if p.match[0] == "x"}
        self.watched = {name for name, _, _ in ww_run.special()} | set(ww_run.MAIL.values()) | set(ww_run.SONGS.values())
        self.watched |= {a[3] for a in ww_run.ARRIVALS} | {"Master Sword Chamber", "Big Octo Great Fairy"}

    def test_names(self):
        for name in self.watched | set(ww_run.BITS):
            self.assertIn(name, self.named)

    def test_shuffled_are_watched(self):
        """Whatever the settings: what a seed can move has to be noticed when it's found."""
        loose = engine.settings_of("ww", dict(sunken="all", sea="yes", caves="yes", fairies="yes", errands="yes", prizes="yes"))
        for spot in engine.World(0, "ww", loose).spots:
            p = self.places[spot.place]
            if p.match[0] == "x" and not ww.fixed(loose).intersection(p.tags):
                self.assertIn(p.match[1], self.watched)

    def test_kinds(self):
        self.assertEqual({p.match[0] for p in self.places.values()}, set("csowx"))
        self.assertLessEqual(len(self.places), ww_run.FOUND_MOST)

    def test_settings(self):
        for c in ww.SETTINGS:
            for value, _ in c.options:
                w = engine.World(0, "ww", engine.settings_of("ww", {c.key: value}))
                self.assertGreater(len(w.spots) - len(w.fixed), 100)

    def test_patches(self):
        """None of the changes to the game's code fall on each other."""
        for name in ww_patches.ALL:
            spans = sorted((at, at + len(data)) for at, data in ww_patches.code(name, 0))
            for a, b in itertools.pairwise(spans):
                self.assertLessEqual(a[1], b[0], name)


if __name__ == "__main__":
    unittest.main()
