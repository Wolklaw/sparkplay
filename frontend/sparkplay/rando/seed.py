"""A seed, as a file: who plays what, what's where, and what's been found.

A seed is made of worlds. A world is one game of one player's: someone playing two games has two,
and so do two people playing one each. An item belongs to a world, and can be in any of them."""

import json
import os
import sys
from dataclasses import dataclass, field
from typing import Any, Dict, List, Tuple

from .. import paths

EXT = ".sparkseed"
VERSION = 1
FOLDER = os.path.join(paths.DATA, "seeds")          # what's been found, a file per seed and save slot

GAMES = {"oot": "Ocarina of Time", "mm": "Majora's Mask", "tp": "Twilight Princess",
         "ww": "The Wind Waker"}


class BadSeed(ValueError):
    """The text says what's wrong with the file."""


@dataclass
class World:
    player: str
    game: str
    settings: Dict[str, Any] = field(default_factory=dict)
    places: Dict[str, Tuple[int, str]] = field(default_factory=dict)    # what's there: whose, and what
    start: List[str] = field(default_factory=list)                      # had from the start


@dataclass
class Seed:
    name: str                       # what the player calls it
    id: str                         # its own: what's found is kept under this
    worlds: List[World]
    path: List[List[Tuple[int, str]]] = field(default_factory=list)     # a way through: places, a step at a time
    file: str = field(default="", compare=False)        # where it was read from
    original: bool = False          # not randomized: everything's where it always was, and those in the same game share it

    def called(self, n: int, seen_from: int) -> str:
        """A world, as another one calls it."""
        a, b = self.worlds[n], self.worlds[seen_from]
        if a.player == b.player:
            return GAMES[a.game]
        if sum(w.player == a.player for w in self.worlds) > 1:
            return f"{a.player} ({GAMES[a.game]})"
        return a.player

    def others(self, n: int) -> List[int]:
        """The other games of the one who plays a world."""
        return [i for i, w in enumerate(self.worlds) if i != n and w.player == self.worlds[n].player]

    def left_file(self, n: int, slot: int) -> str:
        """The state a world was left in for another one."""
        return os.path.join(FOLDER, f"{self.id}-{n + 1}.save{slot}.left")

    def save_name(self, n: int) -> str:
        """What a world's saves are called after. Not the seed's name: that can change."""
        return f"Seed {self.id} {n + 1} {GAMES[self.worlds[n].game]}"

    def dump(self) -> str:
        return json.dumps({
            "spark_play_seed": VERSION, "name": self.name, "id": self.id,
            "worlds": [{"player": w.player, "game": w.game, "settings": w.settings, "start": w.start,
                        "places": w.places} for w in self.worlds],
            "path": self.path, **({"original": True} if self.original else {})}, indent=1)

    def write(self, path: str) -> None:
        paths.write_atomic(path, self.dump().encode())


def load(text: str) -> Seed:
    """Seeds come from other people too: anything in one that isn't what it should be is a BadSeed."""
    try:
        d = json.loads(text)
        if not isinstance(d, dict) or "spark_play_seed" not in d:
            raise BadSeed("it isn't a seed")
        if d["spark_play_seed"] != VERSION:
            raise BadSeed("it's from another version of the app")
        worlds = []
        for w in d["worlds"]:
            if w["game"] not in GAMES:
                raise BadSeed("it has a game this version doesn't know")
            settings = dict(w["settings"])
            if w["game"] == "ww":       # made before the trades for piles of drops could be left out: they weren't
                settings.setdefault("farming", "yes")
            worlds.append(World(str(w["player"]), w["game"], settings,
                                {str(k): (int(o), str(i)) for k, (o, i) in w["places"].items()},
                                [str(i) for i in w["start"]]))
        ident = str(d["id"])
        if not worlds or not ident.isalnum() or not ident.isascii() or len(ident) > 40:
            raise BadSeed("it's damaged")
        if any(not 0 <= o < len(worlds) for w in worlds for o, _ in w.places.values()):
            raise BadSeed("it's damaged")
        return Seed(str(d["name"]), ident, worlds, [[(int(n), str(p)) for n, p in s] for s in d.get("path", [])],
                    original=d.get("original") is True)
    except BadSeed:
        raise
    except (ValueError, KeyError, TypeError, AttributeError, OverflowError, RecursionError) as e:
        raise BadSeed("it's damaged") from e


def read(path: str) -> Seed:
    with open(path, encoding="utf-8") as fh:
        seed = load(fh.read())
    seed.file = os.path.abspath(path)
    return seed


class Found:
    """The places found so far, in order: (world, place). Two windows may be playing, so lines
    are only ever added to the file."""

    def __init__(self, seed: Seed, path: str):
        self.seed, self.path = seed, path
        self.order: List[Tuple[int, str]] = []
        self.known: set = set()
        self.stamp: Any = None

    @classmethod
    def for_slot(cls, seed: Seed, slot: int) -> "Found":
        os.makedirs(FOLDER, exist_ok=True)
        return cls(seed, os.path.join(FOLDER, seed.id + (f".save{slot}" if slot > 1 else "") + ".found"))

    def read(self) -> None:
        try:
            st = os.stat(self.path)
            stamp = st.st_mtime_ns, st.st_size, st.st_ino
            if stamp == self.stamp:
                return
            with open(self.path, encoding="utf-8") as fh:
                lines = fh.read().split("\n")[:-1]      # the last isn't whole yet
        except FileNotFoundError:
            self.order, self.known, self.stamp = [], set(), None
            return
        except (OSError, ValueError) as e:
            print(f"spark-play: couldn't read {self.path}: {e}", file=sys.stderr)
            return
        self.stamp = stamp
        order = {}
        for line in lines:
            n, _, place = line.partition(" ")
            if n.isdigit() and int(n) < len(self.seed.worlds) and place in self.seed.worlds[int(n)].places:
                order[int(n), place] = None
        self.order, self.known = list(order), set(order)

    def add(self, world: int, place: str) -> bool:
        """Writes one down. False if it was already there, or couldn't be."""
        if (world, place) in self.known:
            return False
        self.read()
        if (world, place) in self.known:
            return False
        try:
            with open(self.path, "a", encoding="utf-8") as fh:
                fh.write(f"{world} {place}\n")
        except OSError as e:
            print(f"spark-play: couldn't write {self.path}: {e}", file=sys.stderr)
            return False
        self.read()
        return True

    def received(self, world: int) -> List[Tuple[int, str]]:
        """What a world has had from the others, in order: who found it, and what."""
        out = []
        if self.seed.original:          # the first to find a thing finds it for everyone in the game
            here, had = self.seed.worlds[world], set()
            for n, place in self.order:
                if self.seed.worlds[n].game == here.game and place not in had:
                    had.add(place)
                    if n != world:
                        out.append((n, self.seed.worlds[n].places[place][1]))
            return out
        for n, place in self.order:
            owner, item = self.seed.worlds[n].places[place]
            if owner == world and n != world:
                out.append((n, item))
        return out
