"""Ocarina of Time, for making seeds (engine.py)."""

import re
from typing import Any, Dict, List, Set

from . import oot_logic
from .doors import behind
from .engine import Choice
from .oot_items import ITEMS                # noqa: F401  (what the game has)
from .rules import Map, Place

FILLER = ("Blue Rupee", "Recovery Heart", "Arrows (10)", "Bombs (5)", "Deku Nuts (5)")

SETTINGS: List[Choice] = [
    Choice("forest", "Kokiri Forest", (("open", "Open"), ("closed", "Closed")),
           "Closed: Mido wants to see a sword and shield, and there's no leaving before the Deku Tree is done."),
    Choice("gate", "Death Mountain gate", (("open", "Open"), ("closed", "Closed")),
           "Closed: the guard in Kakariko wants to see Zelda's letter."),
    Choice("door", "Door of Time", (("open", "Open"), ("closed", "Closed")),
           "Closed: it takes the three Spiritual Stones, the Ocarina of Time and the Song of Time."),
    Choice("bridge", "Rainbow bridge", (("medallions", "Medallions"), ("open", "Open")),
           "Medallions: it takes the Shadow and Spirit Medallions and the Light Arrows, as in the original."),
    Choice("trials", "Ganon's trials", (("skip", "Skipped"), ("all", "All six")),
           "What keeps the barrier up around Ganon's Tower."),
    Choice("songs", "Songs", (("songs", "Where songs are"), ("anywhere", "Anywhere")),
           "Anywhere: a song can be anything's place, and anything a song's."),
    Choice("dungeon_items", "Keys, maps and compasses", (("own", "In their dungeon"), ("anywhere", "Anywhere")),
           "Anywhere: a temple's keys can be outside it, or in another game."),
    Choice("skulltulas", "Gold Skulltulas", (("no", "Never needed"), ("dungeons", "In dungeons"),
                                             ("all", "All of them")),
           "Never needed: the tokens stay where they always were, and what the cursed family gives is only rupees "
           "or the like. The wallets, the Stone of Agony and the rest are somewhere else in the seed. "
           "Otherwise, whose tokens are shuffled, and what the cursed family gives can be needed."),
    Choice("cows", "Cows", (("no", "As in the original"), ("yes", "Shuffled")),
           "Shuffled: a cow has something to give, once, to who plays it Epona's Song. No bottle needed."),
    Choice("scrubs", "Business Scrubs", (("no", "As in the original"), ("yes", "Shuffled")),
           "Shuffled: all of them have something to sell, once, at the price they always ask. "
           "Three have in any seed."),
    Choice("shops", "Shops", (("no", "As in the original"), ("half", "Half of each"), ("all", "All of them")),
           "Shuffled: what's on a shelf is the seed's until it's bought, at the price that's always asked there. "
           "Once it's bought, that shelf is sold out."),
    Choice("entrances", "Dungeon entrances", (("no", "As in the original"), ("yes", "Shuffled")),
           "Shuffled: the dungeons Link goes to as a child are behind each other's doors, and so are those he goes to "
           "as an adult. The Spirit Temple and Ganon's Castle stay where they are. What comes after a boss "
           "doesn't change."),
    Choice("hints", "Gossip Stones", (("seed", "Tell about the seed"), ("game", "As in the original")),
           "About the seed: where things are, and where there's no need to look. It takes no Mask of Truth."),
]


def fixed(settings: Dict[str, Any]) -> Set[str]:
    """Which places keep what they have in the original, by their tags."""
    return {"outside"} if settings["skulltulas"] == "dungeons" else set()


# not randomized, with others: how the game is, and what's still everyone's own to get, as the story goes by it
ORIGINAL = {"forest": "closed", "gate": "closed", "door": "closed", "trials": "all", "skulltulas": "all", "hints": "game"}


def own(place: Place) -> bool:
    return place.item == "Ocarina"


# what a dungeon takes when the way to it is another's
NEED = {
    "Deku Tree": "child", "Dodongo's Cavern": "child and (blast or Strength)",
    "Jabu-Jabu": "child and (sling or boom or Bombs)", "Bottom of the Well": "child",
    "Forest Temple": "hook", "Fire Temple": "adult and Goron_Tunic", "Water Temple": "diver and hook",
    "Shadow Temple": "adult and lens", "Ice Cavern": "adult", "Gerudo Training": "adult",
}


def doors(settings: Dict[str, Any]) -> List[List[str]]:
    """The dungeons that can be behind each other's doors, in groups."""
    young = ["Deku Tree", "Dodongo's Cavern", "Jabu-Jabu", "Bottom of the Well"]
    if settings["forest"] != "open":
        young.remove("Deku Tree")           # it's the way out of the forest
    if settings["skulltulas"] != "no":
        young.remove("Dodongo's Cavern")    # one of its spiders is an adult's to get, and the other doors aren't
    return [young, ["Forest Temple", "Fire Temple", "Water Temple", "Shadow Temple", "Ice Cavern", "Gerudo Training"]]


def _text(skulltulas: bool, cows: bool, scrubs: bool, shops: str) -> str:
    text = oot_logic.TEXT
    if not cows:
        text = re.sub(r"(?m)^\*[^\n]*\| cow\n", "", text)
    if not scrubs:
        text = re.sub(r"(?m)^\*[^\n]*\| scrub\n", "", text)
    if shops != "all":
        text = re.sub(r"(?m)^\*[^\n]*\| shop%s\n" % (" more" if shops == "half" else "( more)?"), "", text)
    if skulltulas:
        return text
    text = re.sub(r"(?m)^\*[^\n]*\| skull( outside)?\n", "", text)
    return re.sub(r"\| Gold_Skulltula_Token\(\d+\) \| prize", "| | junk", text)


def map_of(settings: Dict[str, Any]) -> Map:
    text = _text(settings["skulltulas"] != "no", settings["cows"] == "yes", settings["scrubs"] == "yes",
                 settings["shops"])
    return Map(behind(text, settings.get("doors", {}), NEED), ITEMS, {
        "open_forest": settings["forest"] == "open", "open_gate": settings["gate"] == "open",
        "open_door": settings["door"] == "open", "open_bridge": settings["bridge"] == "open",
        "no_trials": settings["trials"] == "skip"})
