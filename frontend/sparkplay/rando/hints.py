"""What the Gossip Stones (Twilight Princess's fortune teller, The Wind Waker's fishmen) tell in a seed:
where things are, what can't be done without, and where there's no need to look.

They're worked out from the seed itself. A stone that's asked for the first time tells the next
one that's still news. The fortune teller tells another for every few places found."""

import collections
import os
import random
import re
from dataclasses import dataclass
from typing import Dict, Iterator, List, Optional, Set, Tuple

from . import engine, rules, seed as seeds, track

At = Tuple[int, str]                # a world's place
MOST, NEEDED, EMPTY = 24, 6, 5      # hints in a world; of areas with something needed; of areas with nothing
MANY = 20                           # of something there's this much of, no one spot matters
SMALL = 4                           # an area with fewer places isn't worth ruling out
EACH = 10                           # the places found for each fortune after the first
KEY = re.compile(r" (Small |Boss |Bedroom )?Key( Shard)?$")


@dataclass
class Hint:
    text: str
    about: Set[At]                  # it's news until these have all been found


class _Way:
    """What the seed can't be finished without."""

    def __init__(self, seed: seeds.Seed):
        self.seed = seed
        self.worlds = [engine.World(n, w.game, engine.settings_of(w.game, w.settings))
                       for n, w in enumerate(seed.worlds)]
        fixed = {(s.world, s.place): t.item for w in self.worlds for s, t in w.fixed.items()}
        self.keys: Dict[At, Tuple[int, str]] = {}       # what opens the way, where: whose, and what
        for n, w in enumerate(seed.worlds):
            for p in self.worlds[n].map.places:
                owner, item = w.places.get(p) or (n, fixed.get((n, p), ""))
                if rules.ident(item) in self.worlds[owner].map.used and item in self.worlds[owner].map.item_numbers:
                    self.keys[n, p] = owner, item
        many = collections.Counter(self.keys.values())
        self.many = {key for key, n in many.items() if n >= MANY}
        self.needed: Set[At] = set()

    def goes(self, but: At) -> bool:
        """Whether it can be finished without what's at a place."""
        trips = [rules.Trip(w.map) for w in self.worlds]
        for n, w in enumerate(self.seed.worlds):
            for i in w.start:
                if i in trips[n].map.item_numbers:
                    trips[n].take(i)
        ask = set(range(len(trips)))
        while ask:
            n = ask.pop()
            for place in trips[n].go():
                key = self.keys.get((n, place))
                if key and (n, place) != but:
                    trips[key[0]].take(key[1])
                    ask.add(key[0])
            if all(t.won for t in trips):
                return True
        return False

    def look(self) -> Iterator[None]:
        for at in self.keys:
            if at[1] in self.seed.worlds[at[0]].places and self.keys[at] not in self.many and not self.goes(at):
                self.needed.add(at)
            yield


def making(seed: seeds.Seed, n: int, out: List[Hint]) -> Iterator[None]:
    """A world's hints, a bit of the work at a time."""
    way, w = _Way(seed), seed.worlds[n]
    yield
    yield from way.look()
    rng = random.Random(f"{seed.id} {n}")
    areas: Dict[str, Set[At]] = {}
    for p in way.worlds[n].map.places.values():
        if p.name in w.places:
            areas.setdefault(track.area_of(w.game, p), set()).add((n, p.name))

    def telling(at: At) -> bool:                        # a dungeon's keys, in the dungeon, say nothing
        if way.keys[at] in way.many:
            return False
        area = track.area_of(seed.worlds[at[0]].game, way.worlds[at[0]].map.places[at[1]])
        return not KEY.search(way.keys[at][1]) or not way.keys[at][1].startswith(area)

    def some(of: List[Hint], most: int) -> List[Hint]:
        return rng.sample(of, min(most, len(of)))
    needed = {at for at in way.needed if telling(at)}
    out += some([Hint(f"They say there's no finishing without something in {a}.", ps & needed)
                 for a, ps in areas.items() if ps & needed], NEEDED)
    out += some([Hint(f"They say there's nothing anyone needs in {a}.", ps) for a, ps in areas.items()
                 if len(ps) >= SMALL and not any(at in way.keys for at in ps)], EMPTY)
    mine = sorted(at for at, (owner, _) in way.keys.items()
                  if owner == n and at[1] in seed.worlds[at[0]].places and telling(at))
    rng.shuffle(mine)
    mine.sort(key=lambda at: at not in needed)
    for at in mine[:MOST - len(out)]:
        where = "" if at[0] == n else f", in {whose(seed, at[0], n)}"
        out.append(Hint(f"They say to look for {way.keys[at][1]} at {at[1]}{where}.", {at}))
    rng.shuffle(out)


def make(seed: seeds.Seed, n: int) -> List[Hint]:
    out: List[Hint] = []
    for _ in making(seed, n, out):
        pass
    return out


def whose(seed: seeds.Seed, n: int, seen_from: int) -> str:
    """A world, as where something is."""
    a, name = seed.worlds[n], seed.called(n, seen_from)
    game = seeds.GAMES[a.game]
    return game if a.player == seed.worlds[seen_from].player else f"{name}'s {game}" if name == a.player else name


class Hints:
    """A world's, while it's played, and which have been heard."""

    def __init__(self, seed: seeds.Seed, n: int, found: seeds.Found):
        self.found, self.n = found, n
        self.how = {"tp": "Have your fortune told in Castle Town. Pick Career.",
                    "ww": "Throw All-Purpose Bait to a fishman from the boat."}.get(seed.worlds[n].game, "Ask a Gossip Stone.")
        self.file = os.path.splitext(found.path)[0] + f"-{n + 1}.hints"
        self.all: List[Hint] = []
        self.heard: Dict[str, int] = {}         # who's told, and what
        self.work: Optional[Iterator[None]] = making(seed, n, self.all)
        try:
            with open(self.file, encoding="utf-8") as fh:
                for line in fh:
                    who, _, i = line.strip().rpartition(" ")
                    if who and i.isdigit():
                        self.heard[who] = int(i)
        except (OSError, ValueError):
            pass

    def step(self) -> None:
        """Every frame: they take a moment to work out."""
        if self.work and next(self.work, self) is self:
            self.work = None

    def ready(self) -> List[Hint]:
        while self.work:
            self.step()
        return self.all

    def news(self, h: Hint) -> bool:
        return not h.about <= self.found.known

    def next(self) -> Optional[int]:
        told = set(self.heard.values())
        return next((i for i, h in enumerate(self.ready()) if i not in told and self.news(h)), None)

    def ask(self, who: str) -> Optional[str]:
        """What someone tells. None: they've nothing to tell."""
        if not self.ready():
            return None
        i = self.heard.get(who)
        if i is None or i >= len(self.all):
            i = self.next()
            if i is None:
                return None
            self.heard[who] = i
            try:
                with open(self.file, "a", encoding="utf-8") as fh:
                    fh.write(f"{who} {i}\n")
            except OSError:
                pass
        return self.all[i].text

    def fortune(self) -> Tuple[str, bool]:
        """What the fortune teller says, and whether it's worth the money."""
        k = sum(who.startswith("fortune") for who in self.heard)
        short = k * EACH - sum(w == self.n for w, _ in self.found.known)
        if self.next() is None:
            return "There's nothing more to tell you.", False
        if short > 0:
            return f"There's nothing new to see. Come back when you've found {short} more thing{'s' * (short > 1)}.", False
        return self.ask(f"fortune{k}") or "", True

    def told(self) -> List[Tuple[str, bool]]:
        """What's been heard, newest first, and whether it's still news."""
        all_ = self.ready()
        return [(all_[i].text, self.news(all_[i])) for i in reversed(dict.fromkeys(self.heard.values()))
                if i < len(all_)]
