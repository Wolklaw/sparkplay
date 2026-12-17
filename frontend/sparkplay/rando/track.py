"""What's left to find in a seed, for whoever plays it: by area, the places that can be reached
with what's been found, the ones that can't yet, and what was at the others.

It goes by the same rules the seed was made with, so a place it says can be reached really can
be. Getting there another way, before that, isn't ruled out."""

from dataclasses import dataclass, field
from typing import Dict, List, Tuple

from . import engine, rules, seed as seeds

# Areas that aren't named after a region or dungeon of the rules: what their places' or regions'
# names begin with. The first that fits.
AREAS = {
    "oot": """
Kokiri Forest: Kokiri Forest, Forest Bridge
Hyrule Field: Song from the Ocarina
Temple of Time: Beyond the Door of Time
Death Mountain Trail: Death Mountain Trail, Death Mountain Summit
Death Mountain Crater: Crater
Gerudo Valley: Gerudo Valley""",
    "mm": """
Clock Town: Start
Ikana Canyon: Upper Canyon""",
    "tp": """
Agitha's Castle: Agitha
Lake Lantern Cave: Lake Lantern Cave
Lake Hylia Bridge: Lake Hylia Bridge
Lake Hylia: Lake Hylia, Lanayru Spring, Outside Lanayru Spring, Flight By Fowl, Isle of Riches
Kakariko Graveyard: Kakariko Graveyard, Rutelas Blessing, Gift From Ralis
Kakariko Gorge: Kakariko Gorge, Eldin Lantern Cave
Kakariko Village: Kakariko, Eldin Spring
Zora's Domain: Zora's Domain
Upper Zora's River: Upper Zora's River, Fishing Hole
Outside Castle Town: Outside Castle Town, Hyrule Field Amphitheater, West Hyrule Field
Castle Town: Castle Town
Lanayru Field: Lanayru, Hyrule Field Near Spinner Rails
Faron Field: Faron Field
Faron Woods: South Faron Woods, Faron Woods, Mist Area, North Faron Woods
Sacred Grove: Sacred Grove, Lost Woods
Cave of Ordeals: Gerudo Desert Cave of Ordeals
Gerudo Desert: Gerudo Desert, Outside Arbiter's Grounds
Death Mountain: Death Mountain
Hidden Village: Hidden Village
Eldin Field: Eldin Field
Ordon: Ordon
Snowpeak: Snowpeak""",
}


def area_of(game: str, place: rules.Place) -> str:
    if place.dungeon:
        return place.dungeon
    for name in (place.name, place.region):
        for line in AREAS.get(game, "").strip().splitlines():
            area, _, starts = line.partition(": ")
            if name.startswith(tuple(starts.split(", "))):
                return area
    return place.region


@dataclass
class Area:
    name: str
    now: List[str] = field(default_factory=list)                # can be reached
    later: List[str] = field(default_factory=list)              # not yet
    had: List[Tuple[str, str]] = field(default_factory=list)    # found: the place, and what was there

    @property
    def count(self) -> int:
        return len(self.now) + len(self.later) + len(self.had)


class Track:
    """A world of a seed's."""

    def __init__(self, seed: seeds.Seed, n: int):
        self.seed, self.n, self.world = seed, n, seed.worlds[n]
        self.made = engine.World(n, self.world.game, engine.settings_of(self.world.game, self.world.settings))

    def items(self, found: seeds.Found) -> Dict[str, int]:
        """What the world has had, its own finds and the others', and how many of each."""
        out: Dict[str, int] = {}
        for item in self.world.start + [i for n, p in found.order
                                        for owner, i in [self.seed.worlds[n].places[p]] if owner == self.n]:
            out[item] = out.get(item, 0) + 1
        return out

    def useful(self, found: seeds.Found) -> List[Tuple[str, int]]:
        """The same, only what's worth having, in the game's own order."""
        had, all_ = self.items(found), self.made.game.ITEMS
        return [(i, had[i]) for i in all_ if i in had and all_[i].kind != engine.JUNK]

    def reached(self, found: seeds.Found) -> set:
        trip = rules.Trip(self.made.map)
        for item, n in self.items(found).items():
            if item in self.made.map.item_numbers:
                trip.take(item, n)
        fixed = {s.place: t.item for s, t in self.made.fixed.items()}
        while True:
            new = trip.go()
            if not new:
                return trip.reached
            for p in new:
                if p in fixed:
                    trip.take(fixed[p])

    def areas(self, found: seeds.Found) -> List[Area]:
        reached, out = self.reached(found), {}
        for p in self.made.map.places.values():
            if p.name not in self.world.places:
                continue
            name = area_of(self.world.game, p)
            a = out.setdefault(name, Area(name))
            if (self.n, p.name) in found.known:
                owner, item = self.world.places[p.name]
                a.had.append((p.name, item if owner == self.n else f"{item} > {self.seed.called(owner, self.n)}"))
            else:
                (a.now if p.name in reached else a.later).append(p.name)
        return list(out.values())
