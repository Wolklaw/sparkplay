"""Twilight Princess, for making seeds (engine.py)."""

import re
from typing import Any, Dict, List, Set

from . import tp_logic
from .engine import Choice
from .rules import Map, Place
from .tp_items import ITEMS                 # noqa: F401  (what the game has)

FILLER = ("Yellow Rupee", "Red Rupee", "Recovery Heart", "Arrows (10)", "Bombs (5)")

STAY = ("no", "Where they were"), ("yes", "Shuffled")

SETTINGS: List[Choice] = [
    Choice("castle", "Hyrule Castle", (("palace", "After Zant"), ("rewards", "Shadows and shards"), ("open", "Open")),
           "When the barrier around it goes: Zant beaten, as in the original; all the Fused Shadows and Mirror "
           "Shards found; or it never was there."),
    Choice("palace", "Palace of Twilight", (("shards", "Mirror Shards"), ("open", "Open")),
           "Mirror Shards: it takes all of them to mend the mirror."),
    Choice("forest", "Faron Woods", (("open", "Open"), ("closed", "Closed")),
           "Closed: there's no leaving before the Forest Temple is done."),
    Choice("poes", "Poe souls", (("no", "Never needed"), ("yes", "Shuffled")),
           "Never needed: the 60 Poes leave their souls, and what Jovani gives for 20 and for 60 is only rupees or "
           "the like. The bottle he'd give is somewhere else in the seed. "
           "Shuffled: what the Poes leave can be anything, and so can what Jovani gives."),
    Choice("bugs", "Golden bugs", STAY,
           "Agitha asks for one bug at a time, never a set. Where they were: the bugs, and her two wallets, are "
           "where they always were. Shuffled: where the bugs were can be anything, and what Agitha gives for them too."),
    Choice("dungeon_items", "Keys, maps and compasses", (("own", "In their dungeon"), ("anywhere", "Anywhere")),
           "Anywhere: a temple's keys can be outside it, or in another game."),
    Choice("hints", "Fanadi's fortunes", (("seed", "Tell about the seed"), ("game", "As in the original")),
           "Fanadi is the fortune teller in Castle Town. About the seed: ask about your career, and it's where "
           "things are, or where there's no need to look."),
]


def fixed(settings: Dict[str, Any]) -> Set[str]:
    """Which places keep what they have in the original, by their tags."""
    return ({"shop", "skill", "sky"} | ({"poe"} if settings["poes"] == "no" else set())
            | ({"bug", "agitha"} if settings["bugs"] == "no" else set()))


def map_of(settings: Dict[str, Any]) -> Map:
    text = tp_logic.TEXT
    if settings["poes"] == "no":                # Jovani's rewards: nothing anyone needs is behind 60 Poes
        text = re.sub(r"(?m)^(\* Jovani \d+ Poe Soul Reward \|[^\n]*\| Poe_Soul\(\d+\))$", r"\g<1> | junk", text)
    return Map(text, ITEMS, {
        "castle_open": settings["castle"] == "open", "castle_palace": settings["castle"] == "palace",
        "castle_rewards": settings["castle"] == "rewards", "palace_open": settings["palace"] == "open",
        "palace_shards": settings["palace"] == "shards", "forest_open": settings["forest"] == "open"})


# not randomized, with others: how the game is, and what's still everyone's own to get, as the story goes by it
ORIGINAL = {"forest": "closed", "poes": "yes", "bugs": "yes", "hints": "game"}
OWN = {"Sword", "Shadow Crystal", "Fused Shadow", "Mirror Shard", "Hidden Skill", "Dominion Rod", "Coro's Key",
       "North Faron Gate Key", "Bulblin Camp Key", "Ordon Pumpkin", "Ordon Goat Cheese", "Horse Call", "Auru's Memo",
       "Ashei's Sketch", "Renado's Letter", "Invoice", "Wooden Statue", "Ilia's Charm", "Sky Character", "Fishing Rod",
       "Slingshot", "Ordon Shield", "Wooden Shield", "Lantern", "Bottle of Lantern Oil", "Bottle of Milk", "Iron Boots"}


def own(place: Place) -> bool:
    return place.item in OWN
