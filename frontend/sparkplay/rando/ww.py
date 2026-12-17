"""The Wind Waker, for making seeds (engine.py)."""

import re
from typing import Any, Dict, List, Set

from . import ww_logic
from .engine import Choice
from .rules import Map, Place
from .ww_items import ITEMS                 # noqa: F401  (what the game has)

FILLER = ("Yellow Rupee", "Red Rupee", "Purple Rupee", "Orange Rupee", "Joy Pendant")

STAY = ("no", "Where they were"), ("yes", "Shuffled")
SHUFFLED = tuple(reversed(STAY))

SETTINGS: List[Choice] = [
    Choice("sword", "Hero's Sword", (("start", "From the start"), ("find", "To be found"))),
    Choice("rematches", "Ganon's Tower", (("skip", "Straight up"), ("fight", "The four bosses first")),
           "Straight up: there's no beating Gohma, Kalle Demos, Jalhalla and Molgera again on the way to Ganondorf."),
    Choice("sunken", "Sunken treasure", (("shards", "Triforce only"), ("all", "Shuffled"), ("no", "Where it was")),
           "There are 49 charts. Triforce only: the eight spots that hold a Triforce Shard can have anything, and "
           "the other charts' treasure is what it was."),
    Choice("sea", "Out at sea", SHUFFLED, "What's on platforms and reefs, in submarines, and what Big Octos leave."),
    Choice("caves", "Secret caves", SHUFFLED, "What's in the caves on the islands, and the Savage Labyrinth aside."),
    Choice("fairies", "Great Fairies", SHUFFLED, "What they give."),
    Choice("errands", "Errands", STAY, "What people give for favours and trades, and what comes by mail."),
    Choice("farming", "Trades for piles of drops", (("no", "Never needed"), ("yes", "Can be needed")),
           "Orca's 10 Knight's Crests, the Chu Jelly Juice Shop's 15 jellies, Mrs. Marie's 21 and 40 Joy Pendants, "
           "Maggie's father's 20 Skull Necklaces and Hoskit's 20 Golden Feathers. Never needed: these only give "
           "rupees or the like, and what they'd give (the Hurricane Spin, the Cabana Deed, Treasure Chart 2, a "
           "Piece of Heart...) is somewhere else in the seed. Can be needed: they follow Errands."),
    Choice("prizes", "Prizes", STAY, "What games give, like the auction and the Bird-Man Contest, and the Savage Labyrinth."),
    Choice("dungeon_items", "Keys, maps and compasses", (("own", "In their dungeon"), ("anywhere", "Anywhere")),
           "Anywhere: a dungeon's keys can be outside it, or in another game."),
    Choice("hints", "Fishmen", (("seed", "Tell about the seed"), ("game", "As in the original")),
           "About the seed: they tell where things are, or where there's no need to look."),
]


def fixed(settings: Dict[str, Any]) -> Set[str]:
    """Which places keep what they have in the original, by their tags."""
    out = {"shop", "member", "tingle", "hidden"}
    out |= {"all": set(), "shards": {"sunken"}, "no": {"sunken", "shard"}}[settings["sunken"]]
    for key, tags in (("sea", ("sea",)), ("caves", ("cave",)), ("fairies", ("fairy",)), ("errands", ("errand",)),
                      ("prizes", ("prize", "labyrinth"))):
        if settings[key] == "no":
            out.update(tags)
    return out


def extra(settings: Dict[str, Any]) -> List[str]:
    """What's to be found besides what the places had: what Link has already when they're open to him in the
    original, or gets where a seed doesn't go."""
    return ["Sword"] * 3 + ["Shield", "Magic Meter", "Bottle", "Delivery Bag", "Spoils Bag", "Telescope", "Din's Pearl",
                            "Farore's Pearl", "Earth God's Lyric", "Wind God's Aria"]


def start(settings: Dict[str, Any]) -> List[str]:
    """What Link has from the start, and so isn't to be found."""
    return ["Shield", "Magic Meter", "Ballad of Gales", "Song of Passing"] + ["Sword"] * (settings["sword"] == "start")


# the places that ask for a pile of what enemies drop (their rule names what's to be farmed)
FARMED = re.compile(r"(?m)^(\*[^\n]*\| [^|\n]*\b(?:can_farm_\w+|can_obtain_15_blue_chu_jelly)\b[^|\n]*\| )errand$")


def map_of(settings: Dict[str, Any]) -> Map:
    text = ww_logic.TEXT
    if settings["farming"] == "no":
        text = FARMED.sub(r"\g<1>junk", text)
    return Map(text, ITEMS, {"rematch_skipped": settings["rematches"] == "skip"})


# not randomized, with others: how the game is, and what's still everyone's own to get, as the story goes by it
ORIGINAL = {"sword": "find", "rematches": "fight", "sunken": "all", "errands": "yes", "farming": "yes", "prizes": "yes",
            "hints": "game"}
OWN = {"Nayru's Pearl", "Maggie's Letter", "Moblin's Letter", "Note to Mom", "Bombs", "Sword", "Hurricane Spin",
       "Tingle Tuner", "Tingle's Chart", "Song of Passing", "Command Melody", "Ballad of Gales", "Magic Meter"}


def own(place: Place) -> bool:
    # (a seed's Fire and Ice Arrows aren't in the fairy's hands, and the Light Arrows have to come after them)
    return place.item in OWN or place.item == "Bow" and place.dungeon != "Tower of the Gods"
