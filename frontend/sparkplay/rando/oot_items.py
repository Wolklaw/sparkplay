"""Ocarina of Time's items.

One per line: name | kind | what the game calls it. KEY items open the way, GOOD ones are worth
finding, JUNK is the rest. Numbers are rows of the game's own table of things it hands over; an
item with several of them is had bit by bit, a row for each time it's found. One with a word
instead of rows isn't in that table. "item" has the game's number for it, then which of the
game's models it's shown as: its number, and the file it's in. Other words are handed over by us
(oot_run.py), and look like the row after the word."""

from dataclasses import dataclass
from typing import Dict, Tuple

KEY, GOOD, JUNK = "key", "good", "junk"

TABLE = """
Kokiri Sword            | key  | 27
Deku Shield             | key  | 29
Hylian Shield           | good | 2a
Mirror Shield           | key  | 2b
Goron Tunic             | key  | 2c
Zora Tunic              | key  | 2d
Iron Boots              | key  | 2e
Hover Boots             | key  | 2f
Biggoron's Sword        | good | 57
Slingshot               | key  | 05 60 7b
Bow                     | key  | 04 30 31
Hookshot                | key  | 08 09
Bombs                   | key  | 32 33 34
Strength                | key  | 54 35 36
Scale                   | key  | 37 38
Wallet                  | key  | 45 46
Ocarina                 | key  | 3b 0c
Magic                   | key  | magic 44
Double Defense          | good | defense 3d
Boomerang               | key  | 06
Lens of Truth           | key  | 0a
Megaton Hammer          | key  | 0d
Din's Fire              | key  | 5c
Farore's Wind           | good | 5d
Nayru's Love            | good | 5e
Fire Arrows             | key  | 58
Ice Arrows              | good | 59
Light Arrows            | key  | 5a
Bombchus                | key  | 03
Stone of Agony          | good | 39
Gerudo Card             | key  | 3a
Zelda's Letter          | key  | 0b
Bottle                  | key  | 0f
Bottle of Milk          | key  | 14
Ruto's Letter           | key  | 15
Deku Stick Upgrade      | good | 77 78
Deku Nut Upgrade        | good | 79 7a
Gold Skulltula Token    | key  | 5b
Piece of Heart          | good | 3e
Heart Container         | good | 3d

Zelda's Lullaby         | key  | item 60 07 b6
Epona's Song            | key  | item 61 06 b6
Saria's Song            | key  | item 62 03 b6
Sun's Song              | key  | item 63 08 b6
Song of Time            | key  | item 64 05 b6
Song of Storms          | key  | item 65 04 b6
Minuet of Forest        | key  | item 5a 03 b6
Bolero of Fire          | key  | item 5b 04 b6
Serenade of Water       | key  | item 5c 05 b6
Nocturne of Shadow      | key  | item 5e 07 b6
Requiem of Spirit       | key  | item 5d 06 b6
Prelude of Light        | key  | item 5f 08 b6
Kokiri's Emerald        | key  | item 6c 93 17f
Goron's Ruby            | key  | item 6d 91 17f
Zora's Sapphire         | key  | item 6e 92 17f
Forest Medallion        | key  | item 66 0c ba
Fire Medallion          | key  | item 67 0d ba
Water Medallion         | key  | item 68 0e ba
Spirit Medallion        | key  | item 69 0f ba
Shadow Medallion        | key  | item 6a 10 ba
Light Medallion         | key  | item 6b 11 ba

Bombs (5)               | junk | 01
Bombs (10)              | junk | 66
Bombs (20)              | junk | 67
Deku Nuts (5)           | junk | 02
Deku Nuts (10)          | junk | 64
Deku Stick              | junk | 07
Deku Seeds (30)         | junk | 69
Arrows (5)              | junk | 49
Arrows (10)             | junk | 4a
Arrows (30)             | junk | 4b
Bombchus (5)            | junk | 6a
Bombchus (20)           | junk | 6b
Recovery Heart          | junk | 48
Green Rupee             | junk | 4c
Blue Rupee              | junk | 4d
Red Rupee               | junk | 4e
Purple Rupee            | junk | 55
Huge Rupee              | junk | 56
Magic Jar               | junk | 43
Large Magic Jar         | junk | 44
"""


@dataclass(frozen=True)
class Item:
    name: str
    kind: str
    rows: Tuple[int, ...] = ()          # in the game's table
    word: str = ""                      # else how it's handed over,
    args: Tuple[int, ...] = ()          # and with what
    dungeon: str = ""                   # a key, map or compass: whose


DUNGEONS = ("Deku Tree", "Dodongo's Cavern", "Jabu-Jabu", "Forest Temple", "Fire Temple", "Water Temple",
            "Spirit Temple", "Shadow Temple", "Bottom of the Well", "Ice Cavern", "Ganon's Tower",
            "Gerudo Training", "Gerudo Fortress", "Ganon's Castle")      # as the game numbers them
MAPS = DUNGEONS[:10]
SMALL = ("Forest Temple", "Fire Temple", "Water Temple", "Spirit Temple", "Shadow Temple",
         "Bottom of the Well", "Gerudo Training", "Gerudo Fortress", "Ganon's Castle")
BOSS = ("Forest Temple", "Fire Temple", "Water Temple", "Spirit Temple", "Shadow Temple", "Ganon's Castle")


def _items() -> Dict[str, Item]:
    out = {}
    for line in TABLE.strip().splitlines():
        if line.strip():
            name, kind, how = (p.strip() for p in line.split("|"))
            word, *rest = how.split()
            if word in ("item", "magic", "defense"):
                out[name] = Item(name, kind, (), word, tuple(int(x, 16) for x in rest))
            else:
                out[name] = Item(name, kind, tuple(int(x, 16) for x in how.split()))
    for what, kind, where, row in (("Map", GOOD, MAPS, 0x41), ("Compass", GOOD, MAPS, 0x40),
                                   ("Small Key", KEY, SMALL, 0x42), ("Boss Key", KEY, BOSS, 0x3F)):
        for d in where:
            n = DUNGEONS.index(d if (what, d) != ("Boss Key", "Ganon's Castle") else "Ganon's Tower")
            name = f"{d} {what}"
            out[name] = Item(name, kind, (), what.lower().replace(" ", "_"), (row, n), d)
    return out


ITEMS = _items()
