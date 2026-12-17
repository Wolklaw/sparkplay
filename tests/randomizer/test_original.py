"""Playing with others without a thing being moved."""

import os
import tempfile
import unittest

from sparkplay.rando import engine, play, seed as seeds


def session(seed, world, found):
    s = play.Session.__new__(play.Session)      # without a game running
    s.seed, s.n, s.found, s.world, s.news = seed, world, found, seed.worlds[world], []
    return s


class Original(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)

    def found(self, seed):
        return seeds.Found(seed, os.path.join(self.folder.name, seed.id + ".found"))

    def test_in_place(self):
        """Everything's where it always was, and everyone's own."""
        seed = engine.original("x", [("A", "oot"), ("B", "mm"), ("C", "tp"), ("D", "ww")])
        self.assertTrue(seed.original)
        for n, w in enumerate(seed.worlds):
            m = play.module(w.game)
            there = {p.name: p for p in m.map_of(w.settings).places.values()}
            self.assertGreater(len(w.places), 90, w.game)
            for place, (owner, item) in w.places.items():
                self.assertEqual(owner, n)
                self.assertEqual(item, there[place].item, place)
                self.assertFalse(m.own(there[place]), place)

    def test_kept(self):
        seed = engine.original("x", [("A", "oot"), ("B", "oot")])
        path = os.path.join(self.folder.name, "x.sparkseed")
        seed.write(path)
        again = seeds.read(path)
        self.assertTrue(again.original)
        self.assertEqual([w.places for w in again.worlds], [w.places for w in seed.worlds])

    def test_shared(self):
        """The first to find a thing finds it for everyone in that game, and no one gets it twice."""
        seed = engine.original("x", [("A", "oot"), ("B", "oot"), ("C", "mm")])
        found = self.found(seed)
        a, b, c = (session(seed, n, found) for n in range(3))
        one, two = list(seed.worlds[0].places)[:2]
        item = seed.worlds[0].places[one][1]
        a.had(one)
        self.assertEqual(a.news, [f"{item}: for everyone in Ocarina of Time"])
        self.assertEqual([found.received(n) for n in range(3)], [[], [(0, item)], []])
        self.assertTrue(b.taken(one))
        self.assertFalse(a.taken(one) or b.taken(two))
        b.had(one)
        self.assertEqual(b.news, [])
        self.assertEqual([found.received(n) for n in range(3)], [[], [(0, item)], []])
        b.had(two)
        self.assertEqual(found.received(0), [(1, seed.worlds[0].places[two][1])])
        c.had(next(iter(seed.worlds[2].places)))        # no one else is in that game
        self.assertEqual(c.news, [])

    def test_seeds_dont(self):
        seed = engine.make("x", [("A", "oot", None), ("B", "oot", None)], "q")
        found = self.found(seed)
        a, b = (session(seed, n, found) for n in range(2))
        place = next(iter(seed.worlds[0].places))
        a.had(place)
        self.assertFalse(b.taken(place))


if __name__ == "__main__":
    unittest.main()
