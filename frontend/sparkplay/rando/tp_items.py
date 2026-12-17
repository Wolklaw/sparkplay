"""Twilight Princess's items, written the way Ocarina of Time's are (oot_items.py). Numbers are the
game's own for its items; one after a word is what the item looks like (tp_run.py)."""

from typing import Dict

from .oot_items import GOOD, JUNK, KEY, Item        # noqa: F401

TABLE = """
Sword                   | key  | 3f 28 29 49
Bow                     | key  | 43 55 56
Clawshot                | key  | 44 47
Dominion Rod            | key  | rod 46 4c
Fishing Rod             | key  | 4a 3d
Wallet                  | key  | 35 36
Bomb Bag                | key  | bag 51
Giant Bomb Bag          | good | 4f
Boomerang               | key  | 40
Lantern                 | key  | 48
Slingshot               | key  | 4b
Spinner                 | key  | 41
Ball and Chain          | key  | 42
Iron Boots              | key  | 45
Hawkeye                 | good | 3e
Shadow Crystal          | key  | crystal 32
Zora Armor              | key  | 31
Magic Armor             | good | 30
Ordon Shield            | good | 2a
Wooden Shield           | good | 2b
Hylian Shield           | good | 2c
Bottle                  | key  | 60
Bottle of Milk          | key  | 65
Bottle of Lantern Oil   | key  | 9d
Bottle of Fairy Tears   | key  | 75
Horse Call              | good | 84
Auru's Memo             | key  | 90
Ashei's Sketch          | key  | 91
Renado's Letter         | key  | 80
Invoice                 | key  | 81
Wooden Statue           | key  | 82
Ilia's Charm            | key  | 83
Coro's Key              | key  | gate fe
North Faron Gate Key    | key  | gate fe
Bulblin Camp Key        | key  | camp 20
Ordon Pumpkin           | key  | f4
Ordon Goat Cheese       | key  | f5
Fused Shadow            | key  | shadow 32
Mirror Shard            | key  | shard a5
Hidden Skill            | key  | skill 28
Sky Character           | key  | e9
Poe Soul                | key  | poe e0
Piece of Heart          | good | 21
Heart Container         | good | heart 22

Male Beetle             | good | c0
Female Beetle           | good | c1
Male Butterfly          | good | c2
Female Butterfly        | good | c3
Male Stag Beetle        | good | c4
Female Stag Beetle      | good | c5
Male Grasshopper        | good | c6
Female Grasshopper      | good | c7
Male Phasmid            | good | c8
Female Phasmid          | good | c9
Male Pill Bug           | good | ca
Female Pill Bug         | good | cb
Male Mantis             | good | cc
Female Mantis           | good | cd
Male Ladybug            | good | ce
Female Ladybug          | good | cf
Male Snail              | good | d0
Female Snail            | good | d1
Male Dragonfly          | good | d2
Female Dragonfly        | good | d3
Male Ant                | good | d4
Female Ant              | good | d5
Male Dayfly             | good | d6
Female Dayfly           | good | d7

Green Rupee             | junk | 01
Blue Rupee              | junk | 02
Yellow Rupee            | junk | 03
Red Rupee               | junk | 04
Purple Rupee            | junk | 05
Orange Rupee            | junk | 06
Silver Rupee            | junk | 07
Recovery Heart          | junk | 00
Bombs (5)               | junk | 0a
Bombs (10)              | junk | 0b
Bombs (20)              | junk | 0c
Bombs (30)              | junk | 0d
Arrows (10)             | junk | 0e
Arrows (20)             | junk | 0f
Arrows (30)             | junk | 10
Seeds (50)              | junk | 12
Water Bombs (5)         | junk | 16
Water Bombs (10)        | junk | 17
Water Bombs (15)        | junk | 18
Bomblings (5)           | junk | 1a
Bomblings (10)          | junk | 1b
"""

WORDS = ("rod", "bag", "gate", "camp", "crystal", "shadow", "shard", "skill", "poe", "heart")     # handed over by us
DUNGEONS = ("Forest Temple", "Goron Mines", "Lakebed Temple", "Arbiter's Grounds", "Snowpeak Ruins",
            "Temple of Time", "City in the Sky", "Palace of Twilight", "Hyrule Castle")     # in the game's order


def _items() -> Dict[str, Item]:
    out = {}
    for line in TABLE.strip().splitlines():
        if line.strip():
            name, kind, how = (p.strip() for p in line.split("|"))
            word, *rest = how.split()
            if word in WORDS:
                out[name] = Item(name, kind, (), word, tuple(int(x, 16) for x in rest))
            else:
                out[name] = Item(name, kind, tuple(int(x, 16) for x in how.split()))
    for n, d in enumerate(DUNGEONS):
        for what, kind, look in (("Map", GOOD, 0x23), ("Compass", GOOD, 0x24), ("Small Key", KEY, 0x20), ("Boss Key", KEY, 0x26)):
            if (d, what) == ("Goron Mines", "Boss Key"):        # that one's in three pieces
                out["Goron Mines Key Shard"] = Item("Goron Mines Key Shard", KEY, (), "key_shard", (0xF9, n), d)
            else:
                look = 0xF6 if (d, what) == ("Snowpeak Ruins", "Boss Key") else look
                out[f"{d} {what}"] = Item(f"{d} {what}", kind, (), what.lower().replace(" ", "_"), (look, n), d)
    return out


ITEMS = _items()
