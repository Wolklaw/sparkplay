"""Our own seeds: the rules, the fill, and the seed file.

  PYTHONPATH=frontend python3 -m unittest discover -s tests/randomizer"""

import os
import tempfile
import unittest

from sparkplay.rando import engine, rules, seed as seeds

ITEMS = ("Sword", "Hook", "Cave Small Key")
TEXT = """
= armed | Sword or swords
@ Start
* First | c 01 02 | Sword
> Cave | armed
@ Cave | Cave
* Inside | x Something | Small Key | child
* Locked | g 3E 11A 79 | Hook | Key(1) | song
> Temple of Time | Hook(2)
@ Temple of Time | +both
! Grown Up
* Late | i 05 06 | Sword | adult and Grown_Up
! Won | adult and Cave_Small_Key
"""


def world(**settings):
    return rules.Map(TEXT, ITEMS, {"swords": False, **settings})


class Rules(unittest.TestCase):
    def test_places(self):
        m = world()
        self.assertEqual(list(m.places), ["First", "Inside", "Locked", "Late"])
        self.assertEqual(m.places["First"].match, ("c", 1, 2))
        self.assertEqual(m.places["Inside"].match, ("x", "Something"))
        self.assertEqual(m.places["Inside"].item, "Cave Small Key")
        self.assertEqual(m.places["Locked"].tags, ("song",))

    def test_trip(self):
        t = rules.Trip(world())
        self.assertEqual(t.go(), ["First"])
        t.take("Sword")
        self.assertEqual(t.go(), ["Inside"])
        t.take("Cave Small Key")
        self.assertEqual(t.go(), ["Locked"])
        t.take("Hook")
        self.assertEqual(t.go(), [])
        self.assertFalse(t.won)
        t.take("Hook")
        self.assertEqual(t.go(), ["Late"])
        self.assertTrue(t.won)

    def test_settings(self):
        self.assertEqual(rules.Trip(world(swords=True)).go(), ["First", "Inside"])

    def test_mistakes(self):
        for text in ("@ Start\n* A | c 1 1 | Sword | Nope\n! Won", "@ Start\n> Nowhere\n! Won",
                     "@ Start\n* A | c 1 1 | Sword | not Hook\n! Won", "@ Start\n@ Start\n! Won",
                     "= a | a\n@ Start\n! Won | a"):
            with self.assertRaises(rules.BadRules):
                rules.Map(text, ITEMS, {})


class Seeds(unittest.TestCase):
    ALL = (None, dict(forest="closed", gate="closed", door="closed", trials="all"),
           dict(songs="anywhere", dungeon_items="anywhere", bridge="open"))

    def walk(self, s):
        """Through a seed from nothing, picking up what's there. Every world has to end."""
        worlds = [engine.World(n, w.game, w.settings) for n, w in enumerate(s.worlds)]
        fixed = {(spot.world, spot.place): t.item for w in worlds for spot, t in w.fixed.items()}
        trips = [w.trip() for w in worlds]
        moved = True
        while moved:
            moved = False
            for n, t in enumerate(trips):
                for place in t.go():
                    owner, item = (n, fixed[n, place]) if (n, place) in fixed else s.worlds[n].places[place]
                    trips[owner].take(item)
                    moved = True
        for t, w in zip(trips, s.worlds):
            self.assertTrue(t.won)
            self.assertEqual(t.reached - {p for n, p in fixed if s.worlds[n] is w}, set(w.places))

    def test_finishable(self):
        for settings in self.ALL:
            for code in "abcde":
                self.walk(engine.make("x", [("A", "oot", settings)], code))

    def test_shared(self):
        s = engine.make("x", [("A", "oot", a) for a in self.ALL], "shared")
        self.walk(s)
        self.assertTrue(any(o != n for n, w in enumerate(s.worlds) for o, _ in w.places.values()))

    def test_two_games(self):
        for code in "abcde":
            s = engine.make("x", [("A", "oot", None), ("B", "mm", None)], code)
            self.walk(s)
            self.assertTrue(all(any(o != n for o, _ in w.places.values()) for n, w in enumerate(s.worlds)))
        for settings in (dict(songs="anywhere"), dict(songs="anywhere", dungeon_items="anywhere")):
            self.walk(engine.make("x", [("A", "mm", settings)], "mm"))

    def test_gold_skulltulas(self):
        count = lambda kind: len(engine.make("x", [("A", "oot", dict(skulltulas=kind))], "s").worlds[0].places)
        none = count("no")
        self.assertEqual(count("dungeons"), none + 44)
        self.assertEqual(count("all"), none + 100)
        m = engine.World(0, "oot", engine.settings_of("oot", dict(skulltulas="all"))).map
        spiders = [p for p in m.places.values() if p.match[0] == "s"]
        self.assertEqual(len({p.match for p in spiders}), 100)
        self.assertEqual({p.item for p in spiders}, {"Gold Skulltula Token"})
        for kind in "dungeons", "all":
            for others in (), (("B", "mm", None),), (("B", "mm", None), ("C", "tp", None)):
                for more in {}, dict(songs="anywhere", dungeon_items="anywhere"), self.ALL[1]:
                    self.walk(engine.make("x", [("A", "oot", dict(more, skulltulas=kind)), *others], kind))

    def test_cows(self):
        places = lambda cows: engine.make("x", [("A", "oot", dict(cows=cows))], "c").worlds[0].places
        self.assertEqual(len(places("yes")), len(places("no")) + 9)
        for others in (), (("B", "mm", None),):
            for more in {}, dict(skulltulas="all"):
                self.walk(engine.make("x", [("A", "oot", dict(more, cows="yes")), *others], "c"))

    def test_cows_of_termina(self):
        places = lambda cows: engine.make("x", [("A", "mm", dict(cows=cows))], "c").worlds[0].places
        self.assertEqual(len(places("yes")), len(places("no")) + 7)
        for others in (), (("B", "oot", dict(cows="yes")),):
            self.walk(engine.make("x", [("A", "mm", dict(cows="yes")), *others], "c"))

    def test_scrubs_of_termina(self):
        places = lambda scrubs: engine.make("x", [("A", "mm", dict(scrubs=scrubs))], "c").worlds[0].places
        self.assertEqual(len(places("yes")), len(places("no")) + 3)
        for others in (), (("B", "oot", dict(scrubs="yes")),):
            self.walk(engine.make("x", [("A", "mm", dict(scrubs="yes", cows="yes")), *others], "c"))

    def test_shops_of_termina(self):
        places = lambda shops: engine.make("x", [("A", "mm", dict(shops=shops))], "c").worlds[0].places
        self.assertEqual(len(places("yes")), len(places("no")) + 19)
        for others in (), (("B", "oot", dict(shops="all")),):
            self.walk(engine.make("x", [("A", "mm", dict(shops="yes", scrubs="yes", cows="yes")), *others], "c"))

    def test_skulltulas_of_termina(self):
        places = lambda kind: engine.make("x", [("A", "mm", dict(skulltulas=kind))], "c").worlds[0].places
        self.assertEqual(len(places("yes")), len(places("no")) + 60)
        for others in (), (("B", "oot", dict(skulltulas="all")),):
            for more in {}, dict(shops="yes", scrubs="yes", cows="yes"):
                self.walk(engine.make("x", [("A", "mm", dict(more, skulltulas="yes")), *others], "c"))

    def test_unshuffled_tokens_are_never_needed(self):
        prizes = {"oot": ["%d Gold Skulltulas" % n for n in (10, 20, 30, 40, 50)],
                  "mm": ["Spider House Mask", "Ocean Spider House Wallet"]}
        for code in "a", "b", "c", "d":
            s = engine.make("x", [("A", "oot", dict(skulltulas="no")), ("B", "mm", dict(skulltulas="no"))], code)
            self.walk(s)
            for w in s.worlds:
                for place in prizes[w.game]:
                    n, item = w.places[place]
                    self.assertEqual(n, s.worlds.index(w), place)
                    self.assertEqual(engine.game(s.worlds[n].game).ITEMS[item].kind, engine.JUNK, (place, item))

    def test_unshuffled_stray_fairies_are_never_needed(self):
        """The temples' Great Fairies give filler, and what they gave is somewhere else."""
        fairies = ["Woodfall Great Fairy", "Snowhead Great Fairy", "Zora Cape Great Fairy", "Ikana Great Fairy"]
        gifts = {"Great Spin Attack", "Double Defense", "Great Fairy's Sword"}
        for code in "a", "b", "c", "d":
            s = engine.make("x", [("A", "mm", dict(fairies="no")), ("B", "oot", None)], code)
            self.walk(s)
            w = s.worlds[0]
            for place in fairies:
                n, item = w.places[place]
                self.assertEqual(n, 0, place)
                self.assertEqual(engine.game("mm").ITEMS[item].kind, engine.JUNK, (place, item))
            found = {item for v in s.worlds for (n, item) in v.places.values() if n == 0}
            self.assertTrue(gifts <= found, gifts - found)

    def test_hunts_are_never_needed(self):
        """Jovani's 20 and 60 Poe souls, and the Wind Waker's trades for piles of drops."""
        prizes = {"tp": ["Jovani 20 Poe Soul Reward", "Jovani 60 Poe Soul Reward"],
                  "ww": ["Outset Island - Orca - Give 10 Knight's Crests",
                         "Windfall Island - Chu Jelly Juice Shop - Give 15 Green Chu Jelly",
                         "Windfall Island - Chu Jelly Juice Shop - Give 15 Blue Chu Jelly",
                         "Windfall Island - Mrs. Marie - Give 21 Joy Pendants",
                         "Windfall Island - Mrs. Marie - Give 40 Joy Pendants",
                         "Windfall Island - Maggie's Father - Give 20 Skull Necklaces",
                         "Dragon Roost Island - Rito Aerie - Give Hoskit 20 Golden Feathers",
                         "Mailbox - Letter from Hoskit's Girlfriend"]}
        for errands in "no", "yes":
            for code in "a", "b", "c", "d":
                s = engine.make("x", [("A", "tp", dict(poes="no")), ("B", "ww", dict(errands=errands)),
                                      ("C", "oot", None)], code)
                self.walk(s)
                for w in s.worlds[:2]:
                    for place in prizes[w.game]:
                        n, item = w.places[place]
                        self.assertEqual(n, s.worlds.index(w), place)
                        self.assertEqual(engine.game(w.game).ITEMS[item].kind, engine.JUNK, (place, item))
        # what those gave is still somewhere: the Cabana Deed opens a cave
        s = engine.make("x", [("A", "ww", None)], "e")
        self.assertIn("Cabana Deed", [i for _, i in s.worlds[0].places.values()])
        # and when they can be needed, they're as they were
        s = engine.make("x", [("A", "ww", dict(farming="yes"))], "e")
        self.assertNotIn("Windfall Island - Mrs. Marie - Give 21 Joy Pendants", s.worlds[0].places)

    def test_old_wind_waker_seeds(self):
        """A seed made before the trades for piles of drops could be left out loads as it was made."""
        s = engine.make("x", [("A", "ww", None)], "e")
        del s.worlds[0].settings["farming"]
        self.assertEqual(seeds.load(s.dump()).worlds[0].settings["farming"], "yes")

    def test_stray_fairies(self):
        places = lambda kind: engine.make("x", [("A", "mm", dict(fairies=kind))], "c").worlds[0].places
        self.assertEqual(len(places("yes")), len(places("no")) + 60)
        for others in (), (("B", "oot", None),):
            for more in {}, dict(shops="yes", scrubs="yes", cows="yes", skulltulas="yes"):
                self.walk(engine.make("x", [("A", "mm", dict(more, fairies="yes")), *others], "c"))

    def test_scrubs(self):
        places = lambda scrubs: engine.make("x", [("A", "oot", dict(scrubs=scrubs))], "c").worlds[0].places
        self.assertEqual(len(places("yes")), len(places("no")) + 33)
        for others in (), (("B", "mm", None),), (("B", "mm", None), ("C", "tp", None)):
            for more in {}, dict(skulltulas="all", cows="yes"):
                self.walk(engine.make("x", [("A", "oot", dict(more, scrubs="yes")), *others], "c"))

    def test_shops(self):
        places = lambda shops: engine.make("x", [("A", "oot", dict(shops=shops))], "c").worlds[0].places
        n = len(places("no"))
        self.assertEqual((len(places("half")), len(places("all"))), (n + 32, n + 64))
        for shops in "half", "all":
            for others in (), (("B", "mm", None),), (("B", "mm", None), ("C", "tp", None)):
                for more in {}, dict(skulltulas="all", cows="yes", scrubs="yes"):
                    self.walk(engine.make("x", [("A", "oot", dict(more, shops=shops)), *others], "c"))

    def test_twilight_princess(self):
        for settings in (None, dict(castle="open", palace="open", poes="yes"),
                         dict(castle="rewards", forest="closed", bugs="yes", dungeon_items="anywhere")):
            self.walk(engine.make("x", [("A", "tp", settings)], "tp"))

    def test_three_games(self):
        for code in "ab":
            s = engine.make("x", [("A", "oot", None), ("B", "mm", None), ("C", "tp", None)], code)
            self.walk(s)
            for n, w in enumerate(s.worlds):
                self.assertTrue({o for o, _ in w.places.values()} == {0, 1, 2}, n)

    def test_wind_waker(self):
        for settings in (None, dict(sword="find", rematches="fight", sunken="all", errands="yes", prizes="yes"),
                         dict(sunken="no", sea="no", caves="no", fairies="no", dungeon_items="anywhere")):
            self.walk(engine.make("x", [("A", "ww", settings)], "ww"))

    def test_four_games(self):
        s = engine.make("x", [(g, g, None) for g in seeds.GAMES], "four")
        self.assertEqual(len(s.worlds), 4)
        self.walk(s)
        for n, w in enumerate(s.worlds):
            self.assertEqual({o for o, _ in w.places.values()}, {0, 1, 2, 3}, n)

    def test_same_code_same_seed(self):
        a, b, c = (engine.make("x", [("A", "oot", None)], k).dump() for k in ("one", "one", "two"))
        self.assertEqual(a, b)
        self.assertNotEqual(a, c)

    def test_doors(self):
        on = dict(entrances="yes")
        for code in "abc":
            s = engine.make("x", [("A", "oot", on), ("B", "mm", on)], code)
            self.walk(s)
            self.assertEqual(seeds.load(s.dump()), s)
            self.assertEqual(engine.make("x", [("A", "oot", on), ("B", "mm", on)], code).dump(), s.dump())
            for w in s.worlds:
                # what the players' copies make of the seed has to be what it was made with
                self.assertEqual(engine.settings_of(w.game, w.settings), w.settings)
                for g in engine.game(w.game).doors(w.settings):
                    self.assertEqual(sorted(w.settings["doors"][d] for d in g), sorted(g))
        doors = engine.game("mm").doors(on)
        first = doors[0][0]
        for bad in (None, 3, {}, {first: first}, {d: first for d in doors[0]}, {d: [d] for d in doors[0]}):
            self.assertNotIn("doors", engine.settings_of("mm", dict(on, doors=bad)))
        self.assertNotIn("doors", engine.settings_of("mm", dict(doors={d: d for d in doors[0]})))

    def test_ways(self):
        from sparkplay.rando import mm_run, oot_run, n64_run
        for module, name in (oot_run, "oot"), (mm_run, "mm"):
            kind = next(v for v in vars(module).values()
                        if isinstance(v, type) and issubclass(v, n64_run.Run) and v is not n64_run.Run)
            run = kind.__new__(kind)
            dungeons = [d for g in engine.game(name).doors(engine.settings_of(name)) for d in g]
            self.assertLessEqual(set(dungeons), set(kind.WAYS))
            self.assertEqual(run.ways_of({d: d for d in dungeons}), {})
            a, b = dungeons[:2]
            ways = run.ways_of({a: b, b: a})
            self.assertEqual(ways[kind.WAYS[a][:2]], kind.WAYS[b][1])
            self.assertEqual(ways[kind.WAYS[b][2:]], kind.WAYS[a][3])

    def test_looks(self):
        """The other game's items: drawn with its own models only with the player's copy of it."""
        from sparkplay.rando import mm_run, n64_looks, oot_run
        for module, name, other in (oot_run, "oot", "mm"), (mm_run, "mm", "oot"):
            g = n64_looks.GAMES[name]
            self.assertTrue(all(gid != g["spare"] for gid, _ in n64_looks.ROWS[name].values()))
            self.assertTrue(all(obj in n64_looks.OBJECTS[name] for _, obj in n64_looks.ROWS[name].values()))
            run = module.Run.__new__(module.Run)
            run.session, run.looks, run.objects, run.roms = object(), {}, {}, {}
            items = __import__(f"sparkplay.rando.{other}_items", fromlist=["ITEMS"]).ITEMS
            self.assertEqual([n for n in items if run.foreign(n, other)], [])
            self.assertIsNone(run.foreign(next(iter(items)), name))

    def test_groups(self):
        s = engine.make("x", [("A", "oot", None)], "g")
        m = engine.World(0, "oot", engine.settings_of("oot")).map
        items = engine.game("oot").ITEMS
        songs = {p.item for p in m.places.values() if "song" in p.tags}
        for name, (_, item) in s.worlds[0].places.items():
            p = m.places[name]
            self.assertEqual("song" in p.tags, item in songs, name)
            if items[item].dungeon:
                self.assertEqual(items[item].dungeon, p.dungeon, name)
            if "junk" in p.tags:
                self.assertEqual(items[item].kind, "junk", name)

    def test_file(self):
        s = engine.make("My seed", [("A", "oot", None), ("B", "oot", None)], "f")
        with tempfile.TemporaryDirectory() as d:
            s.write(os.path.join(d, "a" + seeds.EXT))
            self.assertEqual(seeds.read(os.path.join(d, "a" + seeds.EXT)), s)
            f = seeds.Found(s, os.path.join(d, "found"))
            place = next(p for p, (o, _) in s.worlds[0].places.items() if o == 1)
            self.assertTrue(f.add(0, place))
            self.assertFalse(f.add(0, place))
            g = seeds.Found(s, os.path.join(d, "found"))
            g.read()
            self.assertEqual(g.received(1), [(0, s.worlds[0].places[place][1])])
            self.assertEqual(g.received(0), [])

    def test_damaged(self):
        good = engine.make("x", [("A", "oot", None)], "d").dump()
        for text in ("", "[]", "{}", good[:500], good.replace('"oot"', '"zzz"'), good.replace("[\n     0,", "[\n     7,"),
                     good.replace('"spark_play_seed": 1', '"spark_play_seed": 2')):
            with self.assertRaises(seeds.BadSeed):
                seeds.load(text)


if __name__ == "__main__":
    unittest.main()
