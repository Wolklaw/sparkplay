"""Majora's Mask's items, written the way Ocarina of Time's are (oot_items.py)."""

from typing import Dict

from .oot_items import GOOD, JUNK, KEY, Item        # noqa: F401

TABLE = """
Bow                        | key  | 22 23 24
Bombs                      | key  | 1b 1c 1d
Wallet                     | key  | 08 09
Hookshot                   | key  | 41
Lens of Truth              | key  | 42
Pictograph Box             | key  | 43
Fire Arrows                | key  | 25
Ice Arrows                 | key  | 26
Light Arrows               | key  | 27
Mirror Shield              | key  | 33
Powder Keg                 | key  | 34
Magic Beans                | key  | 35
Magic                      | key  | magic 0f
Bottle                     | key  | 5a
Bottle of Red Potion       | key  | 59
Bottle of Milk             | key  | 60
Bottle of Gold Dust        | key  | 6a
Bottle of Chateau Romani   | key  | 6f

Deku Mask                  | key  | 78
Goron Mask                 | key  | 79
Zora Mask                  | key  | 7a
Captain's Hat              | key  | 7c
Giant's Mask               | key  | 7d
All-Night Mask             | key  | 7e
Bunny Hood                 | key  | 7f
Keaton Mask                | key  | 80
Garo's Mask                | key  | 81
Romani's Mask              | key  | 82
Circus Leader's Mask       | key  | 83
Postman's Hat              | key  | 84
Couple's Mask              | key  | 85
Great Fairy's Mask         | key  | 86
Gibdo Mask                 | key  | 87
Don Gero's Mask            | key  | 88
Kamaro's Mask              | key  | 89
Mask of Truth              | key  | 8a
Stone Mask                 | key  | 8b
Bremen Mask                | key  | 8c
Blast Mask                 | key  | 8d
Mask of Scents             | key  | 8e
Kafei's Mask               | key  | 8f

Sonata of Awakening        | key  | item 61 06 8f
Goron Lullaby              | key  | item 62 05 8f
New Wave Bossa Nova        | key  | item 63 07 8f
Elegy of Emptiness         | key  | item 64 08 8f
Oath to Order              | key  | item 65 06 8f
Song of Healing            | key  | item 68 08 8f
Epona's Song               | key  | item 69 05 8f
Song of Soaring            | key  | item 6a 07 8f
Song of Storms             | key  | item 6b 07 8f
Odolwa's Remains           | key  | item 5d 5d 1cc
Goht's Remains             | key  | item 5e 64 1cc
Gyorg's Remains            | key  | item 5f 65 1cc
Twinmold's Remains         | key  | item 60 66 1cc
Swamp Skulltula Token      | key  | token 52 0
Ocean Skulltula Token      | key  | token 52 1
Woodfall Stray Fairy       | key  | fairy 86 0
Snowhead Stray Fairy       | key  | fairy 86 1
Great Bay Stray Fairy      | key  | fairy 86 2
Stone Tower Stray Fairy    | key  | fairy 86 3

Razor Sword                | good | 38
Gilded Sword               | good | 39
Great Fairy's Sword        | good | 3b
Bombers' Notebook          | good | 50
Double Defense             | good | defense 0d
Great Spin Attack          | good | spin 37
Piece of Heart             | good | 0c
Heart Container            | good | 0d

Green Rupee                | junk | 01
Blue Rupee                 | junk | 02
Red Rupee                  | junk | 04
Purple Rupee               | junk | 05
Silver Rupee               | junk | 06
Gold Rupee                 | junk | 07
Recovery Heart             | junk | 0a
Magic Jar                  | junk | 0e
Large Magic Jar            | junk | 0f
Bomb                       | junk | 14
Bombs (5)                  | junk | 15
Bombs (10)                 | junk | 16
Deku Stick                 | junk | 19
Bombchus (20)              | junk | 1a
Bombchus (10)              | junk | 2e
Arrows (10)                | junk | 1e
Arrows (30)                | junk | 1f
Deku Nut                   | junk | 28
Deku Nuts (5)              | junk | 29
Deku Nuts (10)             | junk | 2a
"""

DUNGEONS = ("Woodfall Temple", "Snowhead Temple", "Great Bay Temple", "Stone Tower Temple")  # as the game numbers them


def _items() -> Dict[str, Item]:
    out = {}
    for line in TABLE.strip().splitlines():
        if line.strip():
            name, kind, how = (p.strip() for p in line.split("|"))
            word, *rest = how.split()
            if word in ("item", "magic", "defense", "spin", "token", "fairy"):
                out[name] = Item(name, kind, (), word, tuple(int(x, 16) for x in rest))
            else:
                out[name] = Item(name, kind, tuple(int(x, 16) for x in how.split()))
    for n, d in enumerate(DUNGEONS):
        for what, kind, row in (("Map", GOOD, 0x3E), ("Compass", GOOD, 0x3F), ("Small Key", KEY, 0x3C), ("Boss Key", KEY, 0x3D)):
            out[f"{d} {what}"] = Item(f"{d} {what}", kind, (), what.lower().replace(" ", "_"), (row, n), d)
    return out


ITEMS = _items()
