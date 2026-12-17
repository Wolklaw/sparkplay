"""Playing a seed: ties a running game to what the seed has where, and to what's been found."""

import importlib
from typing import Any, Callable, Dict, List, Optional, Tuple

from . import hints, net, seed as seeds

# what each game's running and items are in
RUNS = {"oot": "oot_run", "mm": "mm_run", "tp": "tp_run", "ww": "ww_run"}
LOOK_EVERY = 20             # frames between looks at what the others have found


def module(name: str):
    return importlib.import_module("." + name, __package__)


def kind_of(game: str, item: str) -> str:
    """Whether an item is key, good or junk, for showing it in another game."""
    try:
        return module(game + "_items").ITEMS[item].kind
    except (ImportError, KeyError):
        return "good"


class Session:
    def __init__(self, seed: seeds.Seed, world: int, found: seeds.Found, core, version: Tuple[str, int],
                 roms: Optional[Callable[[str], Optional[str]]] = None):
        self.seed, self.n, self.found, self.version = seed, world, found, version
        self.roms = roms or (lambda game: None)     # where the player's copy of a game is, to draw its items
        self.world = seed.worlds[world]
        self.frames = 0
        self.news: List[str] = []
        found.read()
        self.come = found.received(world)
        self.hints = hints.Hints(seed, world, found) if self.world.settings.get("hints") != "game" else None
        run = module(RUNS[self.world.game])
        self.run = run.Run(core, self, run.matches())
        self.guest: Optional[net.Guest] = None      # with others in the seed: what tells them, and us

    @classmethod
    def open(cls, seed: seeds.Seed, world: int, slot: int, core, version: Tuple[str, int],
             roms: Optional[Callable[[str], Optional[str]]] = None) -> "Session":
        s = cls(seed, world, seeds.Found.for_slot(seed, slot), core, version, roms)
        name = s.world.player
        if any(w.player != name for w in seed.worlds):
            # with a list of its own: it's read and written on another thread
            s.guest = net.Guest(seed, seeds.Found.for_slot(seed, slot), lambda: net.where(seed, slot), name)
        return s

    def close(self) -> None:
        if self.guest:
            self.guest.stop()

    # ── for the running game ──
    def at(self, place: str) -> Any:
        """What's at a place, on its way into the player's hands. None: what the game has there."""
        if place not in self.world.places:
            return None
        owner, item = self.world.places[place]
        if owner == self.n:
            t = self.run.thing(item)
        else:
            game = self.seed.worlds[owner].game
            t = self.run.others(item, kind_of(game, item), self.seed.called(owner, self.n), game)
        t.done = lambda: self.had(place)
        return t

    def item(self, place: str) -> Tuple[str, str]:
        """What's at a place, and its kind."""
        owner, item = self.world.places[place]
        return item, kind_of(self.seed.worlds[owner].game, item)

    def taken(self, place: str) -> bool:
        """Not randomized: whether someone else in this game got there first, so that it comes from them."""
        return self.seed.original and next((n for n, p in self.found.order if p == place and self.same(n)), self.n) != self.n

    def same(self, n: int) -> bool:
        return self.seed.worlds[n].game == self.world.game

    def had(self, place: str) -> None:
        owner, item = self.world.places[place]
        if not self.found.add(self.n, place):
            return
        if self.seed.original:
            if not self.taken(place) and any(n != self.n and self.same(n) for n in range(len(self.seed.worlds))):
                self.news.append(f"{item}: for everyone in {seeds.GAMES[self.world.game]}")
        elif owner != self.n:
            self.news.append(f"{item}: sent to {self.seed.called(owner, self.n)}")

    def next(self) -> Any:
        """What the others have found for this world that it hasn't had yet, one at a time."""
        n = self.run.received()
        if n is None or n >= len(self.come):
            return None
        who, item = self.come[n]
        t = self.run.came(item, self.seed.called(who, self.n))
        t.done = lambda: self.run.set_received(n + 1)
        return t

    # ── for the window ──
    def frame(self) -> List[str]:
        """After every frame. What to tell the player."""
        self.frames += 1
        if self.frames % LOOK_EVERY == 0:
            self.found.read()
            self.come = self.found.received(self.n)
        if self.hints:
            self.hints.step()
        self.run.frame()
        news, self.news = self.news, []
        if self.guest:
            said, self.guest.news = self.guest.news, []
            news += said
        return news

    def progress(self) -> Tuple[int, int]:
        return sum(n == self.n for n, _ in self.found.order), len(self.world.places)
