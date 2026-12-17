"""Majora's Mask, for making seeds (engine.py)."""

import re
from typing import Any, Dict, List

from . import mm_logic
from .doors import behind
from .engine import Choice
from .mm_items import ITEMS                 # noqa: F401  (what the game has)
from .rules import Map, Place

FILLER = ("Blue Rupee", "Red Rupee", "Recovery Heart", "Arrows (10)", "Bombs (5)", "Deku Nuts (5)")

SETTINGS: List[Choice] = [
    Choice("songs", "Songs", (("songs", "Where songs are"), ("anywhere", "Anywhere")),
           "Anywhere: a song can be anything's place, and anything a song's."),
    Choice("dungeon_items", "Keys, maps and compasses", (("own", "In their dungeon"), ("anywhere", "Anywhere")),
           "Anywhere: a temple's keys can be outside it, or in another game."),
    Choice("cows", "Cows", (("no", "As in the original"), ("yes", "Shuffled")),
           "Shuffled: a cow has something to give, once, to who plays it Epona's Song. No bottle needed. "
           "The one in the well is left out."),
    Choice("scrubs", "Business Scrubs", (("no", "As in the original"), ("yes", "Shuffled")),
           "Shuffled: all four have something to sell, once, at the price they always ask. One has in any seed."),
    Choice("shops", "Shops", (("no", "As in the original"), ("yes", "Shuffled")),
           "Shuffled: what's on a shelf is the seed's until it's bought, at the price that's always asked there. "
           "Once it's bought, that shelf is empty. The Curiosity Shop is left out."),
    Choice("skulltulas", "Gold Skulltulas", (("no", "Never needed"), ("yes", "Shuffled")),
           "Never needed: the tokens stay where they always were, and what the two cursed men give is only rupees "
           "or the like. The Mask of Truth and the wallet are somewhere else in the seed. "
           "Shuffled: what the 60 have can be anything, and their tokens be anywhere. The two who are cursed still "
           "ask for all 30 of their house's."),
    Choice("fairies", "Stray fairies", (("no", "Never needed"), ("yes", "Shuffled")),
           "Never needed: the fairies stay where they always were, and what the four temples' Great Fairies give is "
           "only rupees or the like. The spin attack, magic, defense and sword they gave are somewhere else in the "
           "seed. Shuffled: what the 60 in the temples have can be anything, and the fairies be anywhere. Each Great Fairy "
           "still asks for all 15 of her temple's. The one in Clock Town is left out."),
    Choice("entrances", "Dungeon entrances", (("no", "As in the original"), ("yes", "Shuffled")),
           "Shuffled: the four temples are behind each other's doors. Stone Tower's is upside down only where it "
           "always was, and what comes after a boss doesn't change."),
    Choice("hints", "Gossip Stones", (("seed", "Tell about the seed"), ("game", "As in the original")),
           "About the seed: where things are, and where there's no need to look. It takes no Mask of Truth."),
]


# what a temple takes when the way to it is another's
NEED = {
    "Woodfall Temple": "Deku_Mask", "Snowhead Temple": "Bow and (pound or fire) and Goron_Mask and Magic",
    "Great Bay Temple": "Zora_Mask and Hookshot and Magic",
    "Stone Tower Temple": "Elegy_of_Emptiness and Hookshot and Goron_Mask and Zora_Mask and ice and light and "
                          "Mirror_Shield",
}


def doors(settings: Dict[str, Any]) -> List[List[str]]:
    """The dungeons that can be behind each other's doors, in groups."""
    return [list(NEED)]


def map_of(settings: Dict[str, Any]) -> Map:
    text = mm_logic.TEXT
    for key, tag in (("cows", "cow"), ("scrubs", "scrub"), ("shops", "shop")):
        if settings[key] != "yes":
            text = re.sub(r"(?m)^\*[^\n]*\| %s\n" % tag, "", text)
    if settings["skulltulas"] != "yes":
        text = re.sub(r"(?m)^\*[^\n]*\| skull\n", "", text)
        for house in "swamp", "ocean":     # what the cursed family gives is never needed: no hunt for 30
            text = re.sub(rf"(?m)^(\*[^\n]*\| ){house}_spirits$", rf"\g<1>{house}_house | junk", text)
    if settings["fairies"] != "yes":
        text = re.sub(r"(?m)^\*[^\n]*\| stray\n", "", text)
        for temple in "woodfall", "snowhead", "bay", "tower":
            text = re.sub(rf"(?m)^= {temple}_fairies +\|.*$", f"= {temple}_fairies | {temple}_all", text)
            # what her Great Fairy gives is never needed: no hunt for 15. What she gave is somewhere else.
            text = re.sub(rf"(?m)^(\* [^\n|]*Great Fairy +\|[^\n]*\b{temple}_fairies)$", r"\g<1> | junk", text)
    return Map(behind(text, settings.get("doors", {}), NEED), ITEMS, {})


# not randomized, with others: how the game is, and what's still everyone's own to get, as the story goes by it
ORIGINAL = {"hints": "game"}
OWN = {"Deku Mask", "Song of Healing", "Bombers' Notebook", "Razor Sword", "Gilded Sword", "Magic Beans"}


def own(place: Place) -> bool:
    return place.item in OWN or bool(ITEMS[place.item].dungeon)         # (a dungeon's go with the three days)
