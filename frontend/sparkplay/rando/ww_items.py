"""The Wind Waker's items, written the way Ocarina of Time's are (oot_items.py). Numbers are the
game's own for its items; one after a word is what the item looks like (ww_run.py)."""

from typing import Dict

from .oot_items import GOOD, JUNK, KEY, Item        # noqa: F401

TABLE = """
Sword                   | key  | 38 39 3a 3e
Shield                  | key  | 3b 3c
Bow                     | key  | 27 35 36
Wallet                  | key  | ab ac
Picto Box               | key  | 23 26
Bomb Bag                | good | bag ad
Quiver                  | key  | quiver af
Magic Meter             | key  | magic b1
Grappling Hook          | key  | 25
Boomerang               | key  | 2d
Deku Leaf               | key  | 34
Bombs                   | key  | bombs 31
Hookshot                | key  | 2f
Skull Hammer            | key  | 33
Iron Boots              | key  | 29
Power Bracelets         | key  | 28
Magic Armor             | good | 2a
Telescope               | good | 20
Tingle Tuner            | good | 21
Spoils Bag              | key  | 24
Bait Bag                | key  | 2c
Delivery Bag            | key  | 30
Bottle                  | key  | 50
Hero's Charm            | good | 43
Hurricane Spin          | good | aa
Command Melody          | key  | 6f
Ballad of Gales         | good | 6e
Earth God's Lyric       | key  | 70
Wind God's Aria         | key  | 71
Song of Passing         | good | 72
Nayru's Pearl           | key  | pearl 69
Din's Pearl             | key  | pearl 6a
Farore's Pearl          | key  | pearl 6b
Note to Mom             | key  | letter 99
Maggie's Letter         | key  | letter 9a
Moblin's Letter         | key  | letter 9b
Cabana Deed             | key  | letter 9c
Complimentary ID        | good | letter 9d
Fill-Up Coupon          | good | letter 9e
Dragon Tingle Statue    | key  | a3
Forbidden Tingle Statue | key  | a4
Goddess Tingle Statue   | key  | a5
Earth Tingle Statue     | key  | a6
Wind Tingle Statue      | key  | a7
Piece of Heart          | good | 07
Heart Container         | good | 08

Submarine Chart         | good | c2
Beedle's Chart          | good | c3
Platform Chart          | good | c4
Light Ring Chart        | good | c5
Secret Cave Chart       | good | c6
Sea Hearts Chart        | good | c7
Island Hearts Chart     | good | c8
Great Fairy Chart       | good | c9
Octo Chart              | good | ca
IN-credible Chart       | good | cb
Ghost Ship Chart        | key  | db
Tingle's Chart          | good | dc

Green Rupee             | junk | 01
Blue Rupee              | junk | 02
Yellow Rupee            | junk | 03
Red Rupee               | junk | 04
Purple Rupee            | junk | 05
Orange Rupee            | junk | 06
Silver Rupee            | junk | 0f
500 Rupees              | junk | b8
Joy Pendant             | junk | 1f
Skull Necklace          | junk | 45
Boko Baba Seed          | junk | 46
Golden Feather          | junk | 47
Knight's Crest          | junk | 48
"""

# handed over by us
WORDS = ("bag", "quiver", "magic", "bombs", "pearl", "letter")
# in the game's order of where it keeps what's been done in them
DUNGEONS = ("Forsaken Fortress", "Dragon Roost Cavern", "Forbidden Woods", "Tower of the Gods", "Earth Temple", "Wind Temple")
# the charts as the game numbers them, from 0xCC on
CHARTS = (7, 27, 21, 13, 32, 19, 41, 26, 8, 37, 25, 17, 36, 22, 9, 0, 0, 14, 10, 40, 3, 4, 28, 16, 18, 34, 29, 1, 35, 12,
          6, 24, 39, 38, 2, 33, 31, 23, 5, 20, 30, 15, 11)


def _items() -> Dict[str, Item]:
    out = {}

    def add(name: str, kind: str, how: str, dungeon: str = "") -> None:
        word, *rest = how.split()
        if word in WORDS:
            out[name] = Item(name, kind, (), word, tuple(int(x, 16) for x in rest), dungeon)
        else:
            out[name] = Item(name, kind, tuple(int(x, 16) for x in how.split()))
    for line in TABLE.strip().splitlines():
        if line.strip():
            add(*(p.strip() for p in line.split("|")))
    for n in range(1, 9):
        add(f"Triforce Shard {n}", KEY, f"{0x60 + n:x}")
        add(f"Triforce Chart {n}", KEY, f"{0xFF - n:x}")
    for n, c in sorted(enumerate(CHARTS), key=lambda c: c[1]):
        if c:
            add(f"Treasure Chart {c}", KEY, f"{0xCC + n:x}")
    for n, d in enumerate(DUNGEONS):
        for what, kind, look in (("Dungeon Map", GOOD, 0x4C), ("Compass", GOOD, 0x4D), ("Small Key", KEY, 0x15), ("Big Key", KEY, 0x4E)):
            if n or kind == GOOD:           # the fortress has no doors to unlock
                out[f"{d} {what}"] = Item(f"{d} {what}", kind, (), what.lower().replace(" ", "_"), (look, n), d)
    return out


ITEMS = _items()
