"""What the Gossip Stones and the fortune teller tell in a seed.

  PYTHONPATH=frontend python3 -m unittest discover -s tests/randomizer"""

import os
import tempfile
import unittest

from sparkplay.rando import engine, hints, seed as seeds

WHO = [("Ann", "oot", None), ("Bob", "mm", None), ("Bob", "tp", None)]


class Hinting(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.seed = engine.make("Test", WHO, "hints")
        cls.all = [hints.make(cls.seed, n) for n in range(3)]

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.found = seeds.Found(self.seed, os.path.join(self.tmp.name, "seed.found"))

    def hints(self, n):
        return hints.Hints(self.seed, n, self.found)

    def test_they_are_true(self):
        way = {at for step in self.seed.path for at in step}
        self.assertTrue(way)
        kinds = set()
        for n, all_ in enumerate(self.all):
            for h in all_:
                self.assertTrue(h.about, h.text)
                self.assertTrue(h.about <= {(k, p) for k, w in enumerate(self.seed.worlds) for p in w.places})
                if "no finishing without" in h.text:
                    kinds.add("needed")
                    self.assertTrue(h.about <= way, h.text)
                elif "nothing anyone needs" in h.text:
                    kinds.add("empty")
                    self.assertFalse(h.about & way, h.text)
                else:
                    kinds.add("where")
                    (k, place), = h.about
                    owner, item = self.seed.worlds[k].places[place]
                    self.assertEqual(owner, n)
                    self.assertIn(f"{item} at {place}", h.text)
                    self.assertEqual(k != n, ", in " in h.text.split(place, 1)[1])
        self.assertEqual(kinds, {"needed", "empty", "where"})

    def test_not_about_one_of_many(self):
        seed = engine.make("Test", [("Ann", "oot", dict(skulltulas="all")), ("Bob", "mm", None)], "many")
        for n in range(2):
            told = hints.make(seed, n)
            self.assertGreater(len(told), 12)
            self.assertFalse([h.text for h in told if "Token" in h.text])

    def test_everyone_gets_the_same(self):
        for n in range(3):
            self.assertEqual([h.text for h in hints.make(self.seed, n)], [h.text for h in self.all[n]])
            self.assertEqual(len({h.text for h in self.all[n]}), len(self.all[n]))
            self.assertGreater(len(self.all[n]), 12)

    def test_they_fit(self):
        """In three boxes of three lines at the most."""
        for n in range(3):
            for h in self.all[n]:
                self.assertTrue(h.text.isascii())
                self.assertLess(len(h.text), 150)

    def test_asking(self):
        h = self.hints(0)
        one, two = h.ask("a b"), h.ask("c")
        self.assertNotEqual(one, two)
        self.assertEqual(h.ask("a b"), one)
        again = self.hints(0)                   # another day
        self.assertEqual((again.ask("c"), again.ask("a b")), (two, one))
        self.assertEqual([t for t, _ in again.told()], [two, one])
        self.assertFalse(self.hints(1).heard)   # another world's

    def test_old_news(self):
        h = self.hints(1)
        for at in self.all[1][0].about:
            self.found.add(*at)
        self.assertEqual(h.ask("a"), self.all[1][1].text)
        for at in self.all[1][1].about:
            self.found.add(*at)
        self.assertEqual(h.told(), [(self.all[1][1].text, False)])

    def test_running_out(self):
        h = self.hints(0)
        told = [h.ask(str(k)) for k in range(hints.MOST + 5)]
        self.assertEqual(set(told), {x.text for x in self.all[0]} | {None})

    def test_a_bad_file(self):
        with open(os.path.join(self.tmp.name, "seed-1.hints"), "w", encoding="utf-8") as fh:
            fh.write("a 999\n\nb\nc x\n")
        h = self.hints(0)
        self.assertEqual(h.told(), [])
        self.assertEqual(h.ask("a"), self.all[0][0].text)

    def test_fortunes(self):
        h = self.hints(2)
        text, good = h.fortune()
        self.assertEqual((text, good), (self.all[2][0].text, True))
        text, good = h.fortune()
        self.assertFalse(good)
        self.assertIn(f"found {hints.EACH} more things", text)
        places = [p for p in self.seed.worlds[2].places if not any((2, p) in x.about for x in self.all[2])]
        for p in places[:hints.EACH - 1]:
            self.found.add(2, p)
        self.assertIn("found 1 more thing.", h.fortune()[0])
        self.found.add(2, places[hints.EACH])
        self.assertEqual(h.fortune(), (self.all[2][1].text, True))
        self.assertFalse(h.fortune()[1])


if __name__ == "__main__":
    unittest.main()
