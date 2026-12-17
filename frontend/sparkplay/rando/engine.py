"""Making a seed: one fill over every world in it, whatever games they are.

Each game says what its places are and what it takes to get to them (rules.py). Everything that
was at a place goes into one pool, and is placed one by one, each somewhere that can be reached
with everything that isn't placed yet and whatever those reached places already hold, in all the
worlds at once. So whatever order they're found in, there's always somewhere to go next, and
every world can be finished."""

import importlib
import random
from dataclasses import dataclass
from typing import Any, Callable, Dict, List, Optional, Sequence, Set, Tuple

from . import doors, rules, seed as seeds

KEY, GOOD, JUNK = "key", "good", "junk"     # opens the way; worth finding; everything else
ANY = "any"                                 # can be anywhere, in anyone's game
TRIES = 50


class FillError(Exception):
    """It can't be done, with these settings."""


@dataclass(frozen=True)
class Choice:
    """A setting of a game's."""
    key: str
    label: str
    options: Tuple[Tuple[str, str], ...]    # what it's called in a seed, and what the player sees
    help: str = ""

    @property
    def default(self) -> str:
        return self.options[0][0]


@dataclass(frozen=True)
class Spot:
    """A place of a world's."""
    world: int
    place: str
    group: Any              # what can be there: ANY, or only things of the same group
    dungeon: str = ""
    junk: bool = False      # nothing of any use


@dataclass(frozen=True)
class Thing:
    """An item of a world's."""
    world: int
    item: str
    kind: str
    group: Any = ANY


Placed = Dict[Spot, Thing]


def game(name: str):
    """A game's module."""
    return importlib.import_module("." + name, __package__)


def settings_of(name: str, chosen: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
    """All of a game's settings: what's chosen, and for the rest what they usually are."""
    chosen, out = chosen or {}, {}
    for c in game(name).SETTINGS:
        v = chosen.get(c.key, c.default)
        out[c.key] = v if v in dict(c.options) else c.default
    if out.get("entrances") == "yes":
        there = doors.known(game(name).doors(out), chosen.get("doors"))
        if there:
            out["doors"] = there
    return out


class World:
    """A game of a player's."""

    def __init__(self, n: int, name: str, settings: Dict[str, Any]):
        self.n, self.game = n, game(name)
        self.map: rules.Map = self.game.map_of(settings)
        own = settings.get("dungeon_items") == "own"
        songs = settings.get("songs") == "songs"
        self.spots: List[Spot] = []
        self.things: List[Thing] = []
        self.fixed: Placed = {}             # what stays where it was in the original
        stay = self.game.fixed(settings) if hasattr(self.game, "fixed") else set()
        for p in self.map.places.values():
            group: Any = ANY
            if "reward" in p.tags:
                group = "reward", n
            elif "song" in p.tags and songs:
                group = "song", n
            spot = Spot(n, p.name, group, p.dungeon, "junk" in p.tags)
            self.spots.append(spot)
            item = self.game.ITEMS[p.item]
            kind = KEY if rules.ident(p.item) in self.map.used else GOOD if item.kind != JUNK else JUNK
            if item.dungeon and own:
                group = "dungeon", n, item.dungeon
            self.things.append(Thing(n, p.item, kind, group))
            if stay.intersection(p.tags):
                self.fixed[spot] = self.things.pop()
        for name in self.game.extra(settings) if hasattr(self.game, "extra") else ():
            item = self.game.ITEMS[name]
            kind = KEY if rules.ident(name) in self.map.used else item.kind
            self.things.append(Thing(n, name, kind, ("dungeon", n, item.dungeon) if item.dungeon and own else ANY))
        self.start: List[str] = self.game.start(settings) if hasattr(self.game, "start") else []
        for name in self.start:             # it's not to be found, then
            t = next((t for t in self.things if t.item == name), None)
            if t is not None:
                self.things.remove(t)

    def trip(self) -> rules.Trip:
        t = rules.Trip(self.map)
        for name in self.start:
            if name in self.map.item_numbers:
                t.take(name)
        return t


def fits(spot: Spot, t: Thing) -> bool:
    if spot.junk:
        return t.kind == JUNK and t.world == spot.world
    if t.group[0] == "dungeon":
        return spot.group == ANY and ("dungeon", spot.world, spot.dungeon) == t.group
    return spot.group == t.group and (t.kind != JUNK or t.world == spot.world)


class _Stuck(Exception):
    pass


class _Fill:
    def __init__(self, worlds: Sequence[World]):
        self.worlds = worlds
        self.spots = {(s.world, s.place): s for w in worlds for s in w.spots}
        self.fixed: Placed = {s: t for w in worlds for s, t in w.fixed.items()}

    def explore(self, hand: Sequence[Thing], placed: Placed) -> Tuple[Set[Spot], Set[int]]:
        """Every spot reached holding hand and picking up what's placed; and the worlds that
        can't be finished."""
        trips = [w.trip() for w in self.worlds]
        for t in hand:
            trips[t.world].take(t.item)
        reached: Set[Spot] = set()
        ask = set(range(len(trips)))
        while ask:
            n = ask.pop()
            for place in trips[n].go():
                spot = self.spots[n, place]
                reached.add(spot)
                t = placed.get(spot)
                if t is not None and t.kind == KEY:
                    trips[t.world].take(t.item)
                    ask.add(t.world)
        return reached, {n for n, t in enumerate(trips) if not t.won}

    def fill(self, rng: random.Random, step: Callable[[float], None]) -> Placed:
        things = [t for w in self.worlds for t in w.things]
        every, lost = self.explore([t for t in things if t.kind == KEY], self.fixed)
        if lost or len(every) < len(self.spots):
            raise FillError("out of reach: " + ", ".join(sorted(
                s.place for s in self.spots.values() if s not in every)) + " or the end")

        # What can only go to a few spots goes first.
        def order(t: Thing) -> int:
            return (0 if t.group[0] == "dungeon" else 2 if t.group[0] == "reward" else 3 if t.group[0] == "song"
                    else 4) * 2 + (t.kind != KEY)
        useful = [t for t in things if t.kind != JUNK]
        rng.shuffle(useful)
        useful.sort(key=order)
        placed: Placed = dict(self.fixed)
        left = [s for s in self.spots.values() if s not in placed]
        for n, t in enumerate(useful):
            step(n / len(useful))
            open_ = [s for s in left if fits(s, t)]
            if t.kind == KEY:
                reached, _ = self.explore([u for u in useful[n + 1:] if u.kind == KEY], placed)
                open_ = [s for s in open_ if s in reached]
            if not open_:
                raise _Stuck
            spot = rng.choice(open_)
            placed[spot] = t
            left.remove(spot)

        # Junk stays in its own world. There's some left over, or some missing.
        for w in self.worlds:
            junk = [t for t in w.things if t.kind == JUNK]
            rng.shuffle(junk)
            for s in left:
                if s.world == w.n:
                    placed[s] = junk.pop() if junk else Thing(w.n, rng.choice(w.game.FILLER), JUNK)
        return placed

    def check(self, placed: Placed) -> None:
        """That every world can be finished from nothing, and everything be found."""
        reached, lost = self.explore([], placed)
        if lost or len(reached) < len(self.spots) or len(placed) < len(self.spots):
            raise FillError("the seed came out wrong")
        want = sorted((t.world, t.item) for w in self.worlds for t in w.things if t.kind != JUNK)
        if want != sorted((t.world, t.item) for s, t in placed.items() if t.kind != JUNK and s not in self.fixed):
            raise FillError("the seed came out wrong")

    def path(self, placed: Placed) -> List[List[Tuple[int, str]]]:
        """The places with keys, in the order they come within reach: each step takes no more
        than what the steps before it hold."""
        trips = [w.trip() for w in self.worlds]
        out = []
        while True:
            new = [self.spots[n, p] for n, t in enumerate(trips) for p in t.go()]
            if not new:
                return out
            keys = [s for s in new if placed[s].kind == KEY]
            for s in keys:
                trips[placed[s].world].take(placed[s].item)
            found = sorted((s.world, s.place) for s in keys if s not in self.fixed)
            if found:
                out.append(found)


def original(name: str, who: Sequence[Tuple[str, str]]) -> seeds.Seed:
    """Not randomized, for playing together: everything's where it always was, and what one finds, the others in
    the same game have too. Its places are those that have something to share. who: the worlds, as (player, game)."""
    worlds = []
    for n, (player, g) in enumerate(who):
        m = game(g)
        settings = settings_of(g, m.ORIGINAL)
        out = {"reward", "song"} | (m.fixed(settings) if hasattr(m, "fixed") else set())
        the_map = m.map_of(settings)
        worlds.append(seeds.World(player, g, settings, {
            p.name: (n, p.item) for p in the_map.places.values()
            if (rules.ident(p.item) in the_map.used or m.ITEMS[p.item].kind != JUNK)
            and not out.intersection(p.tags) and not m.own(p)}))
    rng = random.SystemRandom()
    return seeds.Seed(name, "".join(rng.choice("0123456789abcdef") for _ in range(16)), worlds, original=True)


def make(name: str, who: Sequence[Tuple[str, str, Optional[Dict[str, Any]]]], code: str = "",
         step: Callable[[float], None] = lambda f: None) -> seeds.Seed:
    """A new seed. who: the worlds, as (player, game, settings). The same code and worlds always
    make the same one."""
    code = code or "".join(random.SystemRandom().choice("ABCDEFGHJKLMNPQRSTUVWXYZ23456789") for _ in range(10))
    rng = random.Random(code)
    chosen = [settings_of(g, s) for _, g, s in who]
    for (_, g, _), s in zip(who, chosen):
        if s.get("entrances") == "yes":
            s["doors"] = doors.rolled(game(g).doors(s), rng)
    worlds = [World(n, g, s) for n, ((_, g, _), s) in enumerate(zip(who, chosen))]
    f = _Fill(worlds)
    for _ in range(TRIES):
        try:
            placed = f.fill(rng, step)
        except _Stuck:
            continue
        f.check(placed)
        out = [seeds.World(p, g, s, start=w.start) for (p, g, _), s, w in zip(who, chosen, worlds)]
        for spot in f.spots.values():
            if spot in f.fixed:
                continue
            t = placed[spot]
            out[spot.world].places[spot.place] = t.world, t.item
        return seeds.Seed(name, "".join(rng.choice("0123456789abcdef") for _ in range(16)), out, f.path(placed))
    raise FillError("couldn't find a way to place everything")
