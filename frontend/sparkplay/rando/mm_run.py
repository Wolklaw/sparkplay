"""Majora's Mask running with a seed (n64_run.py says how).

A new file starts in Clock Town, as Link, with the ocarina and the Song of Time: the opening's
skipped. What the Happy Mask Salesman would have given for it is handed over there and then.

Keys stay when time goes back to the first day, as the doors lock again: the save has a note of how
many there have been."""

import struct
from typing import Any, Dict, List, Optional, Tuple

from . import n64_run
from .mm_items import GOOD, ITEMS, JUNK, KEY
from .n64_run import MARK, Look, Thing, plain

# where things are, by the cartridge's (code, revision)
VERSIONS = {
    ("NZSE", 0): dict(
        save=0x801EF670, play=0x803E6B20, rows=0x80779884, take=0x8075A6CC, check=0x80114978, give=0x80112E80,
        text=0x801518B0, dma=0x80080C90, player=(0x8074A000, 0x8077D000), text_ra=(0x8075D50C, 0x807657DC),
        turn=0x800B67FC, turned=(0x800B974C, 0x800B9518), turn_ra=(0x800B9728, 0x800B9504), start_ra=0x800B691C,
        slots=0x801C2078, cycle=0x80144550, begin=0x8016A2C8, load=0x80150D08, icon=0x80112B40,
        draw=0x800EE320, objects=(0x801C2740, 0x283), files=0x1A500),
}

# items that go straight into the save, and the places they're from
GIVES: Dict[int, Tuple] = {
    0x32: ("x", "Salesman Mask"), 0x33: ("g", 0x79), 0x34: ("g", 0x7A), 0x3F: ("g", 0x85), 0x41: ("g", 0x87),
    0x40: ("x", "Fairy Mask"), 0x10: ("x", "Fairy Ikana"),
    0x61: ("x", "Sonata"), 0x62: ("x", "Lullaby"), 0x63: ("x", "New Wave"), 0x64: ("x", "Elegy"), 0x65: ("x", "Oath"),
    0x68: ("x", "Salesman Song"), 0x69: ("x", "Epona"), 0x6A: ("x", "Soaring"), 0x6B: ("x", "Storms"),
}
REMAINS = range(0x5D, 0x61)         # given once more, once taken
# the texts that go with those, which say the game's own item
SAID: Dict[int, Tuple] = {
    **{0x1B3D + n: GIVES[n] for n in GIVES if 0x61 <= n <= 0x6B},
    0x79: GIVES[0x33], 0x7A: GIVES[0x34], 0x85: GIVES[0x3F], 0x87: GIVES[0x41], 0x86: GIVES[0x40], 0x3B: GIVES[0x10],
    0xC8: ("x", "Fairy Town"), 0xCA: ("x", "Fairy Woodfall"), 0xCB: ("x", "Fairy Great Bay"), 0xCC: ("x", "Fairy Snowhead"),
}

# what each Business Scrub says they sell: which of the game's items it is, what they ask, and how it goes on
PITCHES = {0x15E9: (0x35, 10, b"\x19"), 0x1600: (0x1D, 200, b"\x19"), 0x1612: (0x5C, 40, b"\xE0"), 0x1626: (0x5D, 100, b"\x19")}

# scenes that are the same place at another time, and share what's been opened
SAME = {0x18: 0x16, 0x48: 0x4D, 0x5E: 0x5D, 0x00: 0x45, 0x58: 0x59, 0x50: 0x5A,
        0x0D: 0x68}         # (what's stolen on its way to one shop turns up in the other)
# offers that depend on what's had already
ALIKE = ({0x23, 0x24}, {0x1B, 0x1C, 0x1D}, {0x08, 0x09, 0x0A})

# who looks whether Link has an item, and the place they give it at
SHOWN_ITEM = {
    0x067: (0x3B, "Gorman Brothers' Race"), 0x0A5: (0x0A, "Bean Seller"), 0x0A6: (0x39, "Grog's Mask"),
    0x17F: (0x48, "Butler's Race"), 0x1C4: (0x3A, "Kafei's Keepsake"), 0x20B: (0x36, "Spider House Mask"),
    0x220: (0x3C, "Cremia's Cart"), 0x23A: (0x42, "Hungry Goron"), 0x242: (0x0C, "Powder Keg Trial"),
    0x248: (0x46, "Guru-Guru's Mask"), 0x24A: (0x45, "Invisible Soldier"), 0x250: (0x41, "Pamela's Father"),
    0x262: (0x37, "Madame Aroma's Request"), 0x27A: (0x43, "Kamaro's Mask"), 0x224: (0x34, "Mikau"),
    0x1F7: (0x33, "Darmani's Mask"), 0x1FA: (0x33, "Darmani's Mask"),
}
# the same, for songs and such: bits of 0xBC
SHOWN_QUEST: Dict[int, Tuple[Tuple[int, str], ...]] = {
    0x1AB: ((15, "Song on the Stone"),), 0x0AF: ((15, "Song on the Stone"),),
    0x19E: ((6, "Imprisoned Monkey"),), 0x1A4: ((14, "Epona"),),
    0x11C: ((18, "Bombers' Notebook"),), 0x113: ((9, "Igos"),),
    0x038: ((0, "Odolwa"), (1, "Goht"), (2, "Gyorg"), (3, "Twinmold")),
}
FAIRY, SMITHY, SCRUB, SPIDER, ARCHER = 0x153, 0x1FF, 0x274, 0x20B, 0x11D
SPIDER_LATE = (0x04, 0x05)   # what the one at the ocean gives for being done on a later day than the first
WARE = 0x002                 # what's on a shop's shelf
# the bomb bags among them: the place, and which of the wares' ways to settle if it can be had only asks the price
BAGS = {0x17: ("Bomb Shop", 0x7C4), 0x18: ("Bomb Shop's Big Bag", 0x7C4), 0x15: ("Bomb Shop's Big Bag", 0x4B8)}
WARE_ASKS, WARE_LAST, LAST_AT = 0x1B4, 0x1BC, 0xE34     # in a ware: that way; another, and where that is in their code
# who minds the shops where each shelf has something of the seed's, by scene
KEEPERS = {0x34: 0x02A, 0x0A: 0x188, 0x68: 0x02A, 0x4C: 0x02A, 0x3D: 0x02A}
# what's said of what's on each of those shelves, and its price: the Trading Post's by day and by night, the
# potion shop's, the Bomb Shop's, the Zoras', the Gorons' in winter and in spring. What's said to sell it is the next
SHELF_TEXTS = {
    **{n + k: p for k in (0, 0x1D) for n, p in {0x6B6: 50, 0x6BA: 40, 0x6B2: 30, 0x6AE: 80, 0x6B4: 10, 0x6B8: 30, 0x6B0: 30,
                                                0x6AC: 30}.items()},
    0x83F: 20, 0x841: 10, 0x843: 60, 0x652: 40, 0x650: 30, 0x12DB: 90, 0x12DD: 20, 0x12DF: 60,
    0xBC5: 40, 0xBC7: 40, 0xBC9: 80, 0xBCB: 10, 0xBCD: 20, 0xBCF: 50,
}
# in a ware: what's said of it, what it's for, which it's drawn as, what it does, and whether it's been set out. We mark
# it with which it was
WARE_TEXT, WARE_ROW, WARE_DRAWN, WARE_DOES, WARE_OUT, WARE_MARK = 0x116, 0x19C, 0x1C4, 0x190, 0x194, 0x180
# in their code: what they do on a shelf, the way to settle that only asks the price, the one that only pays it, what's
# seen of them, the table of them all and where in its rows what's drawn and those ways are
WARE_WAITS, WARE_PRICE, WARE_DREW, WARE_TABLE = 0x1088, 0x7C4, 0x11AC, 0x11E0
WARE_OWN = ((WARE_DRAWN, 0x02, "H"), (WARE_ASKS, 0x14, "I"), (WARE_LAST, 0x1C, "I"))
# once what the seed had on a shelf is bought, the shelf is empty: it's marked so, and its way to settle is one that
# says it can't be had now (it's after what offers Link things, NOBODY's 0x200)
SOLD, SOLD_AT, CANT_NOW = 0x4000, 0x80078200, 5
SOLD_CODE = struct.pack(">II", 0x03E00008, 0x24020000 | CANT_NOW)         # jr ra; li v0, 5
# what the scene has loaded; room for each of the models on eight shelves, and for one that's bigger: the remains
OBJECTS, MODEL_SIZE, BIGGEST = 0x17D88, 0x2000, 0xD000
OPAQUE, CLEAR = 0x2B0, 0x2C0                # where the drawing has got to
# what a Gold Skulltula leaves: who that is, what it gives, what it says then, and whose it is by scene
SPIRIT, TOKEN, TOKEN_TEXTS, SWAMP = 0x0E3, 0x6E, (0x52, 0xFC), 0x27
TOKEN_ITEMS = {0x27: "Swamp Skulltula Token", 0x28: "Ocean Skulltula Token"}
STRAY, STRAY_TEXT = 0x1B0, 0x11
# the temples, in the game's order: what stray fairies are called there
STRAYS = {0x1B: "Woodfall Stray Fairy", 0x21: "Snowhead Stray Fairy", 0x49: "Great Bay Stray Fairy", 0x16: "Stone Tower Stray Fairy"}
TWIN = {0x16: (0x18,)}       # upside down, it's another scene
COW, RANCH = 0x0F3, 0x10      # several holes lead to the same two
GLOW = 0x130                 # what a Great Fairy lets fly: magic, double magic and defense come from it
# the Great Fairies, by kind: the byte that says what she's given, its bit, and the place
FAIRIES = {1: (0xF0F, 2, "Woodfall Great Fairy"), 2: (0x41, 1, "Snowhead Great Fairy"), 3: (0x42, 1, "Zora Cape Great Fairy")}

CHEST, LYING = 0x06, 0x0E
LYING_FLAG = 0x148          # in something lying about: its number in the scene
CLOCK_TOWN = 0xD800         # the way in from the clock tower

WHITE, RED, GREEN = b"\x00", b"\x01", b"\x02"


def matches() -> Dict[Tuple, List[str]]:
    """Which places the game's own gifts are at. More than one: the first that hasn't been had."""
    from .engine import settings_of
    from .mm import map_of
    out: Dict[Tuple, List[str]] = {}
    for p in map_of(settings_of("mm", {"cows": "yes", "scrubs": "yes", "shops": "yes", "skulltulas": "yes",
                                          "fairies": "yes"})).places.values():
        out.setdefault(p.match, []).append(p.name)
    return out


class Run(n64_run.Run):
    VERSIONS = VERSIONS
    WAYS = {
        "Woodfall Temple": (0x46, 0x3000, 0x1B, 0x8610), "Snowhead Temple": (0x5C, 0x3C00, 0x21, 0xB210),
        "Great Bay Temple": (0x38, 0x8C00, 0x49, 0x6850), "Stone Tower Temple": (0x58, 0x2600, 0x16, 0xAA20),
    }
    SHOWN = {"Great Bay Temple": 0xBE00}        # the turtle on its way, the first time
    LANDS = {"Great Bay Temple": 0x6A20}        # its own way out ends in the sea's rock: by Zora Hall, where the turtle is
    TAKE_WORDS = [0x27BDFFD0, 0xAFB00018, 0x00808025, 0xAFBF001C]
    ROW, AGAIN = 0x71, 0x02
    NOBODY, MODEL = 0x80078000, 0x80060000
    OFFERED, OFFERED_AS, OFFERED_BY, MODEL_AT = 0x384, "h", 0x388, 0x1F8
    FOUND, OWED, COUNT, MAGIC_AT, KEYS, MAGIC = 0, 8, 16, 17, 18, 0x53504B31
    MORE, TOKENS, STRAYED, WORDS = {0: 19, 8: 25}, 31, 32, 33    # where the places past the 256th are
    DRESSED = {*SHOWN_ITEM, *SHOWN_QUEST, FAIRY, GLOW, SMITHY, SCRUB, WARE, ARCHER, COW}
    ITEMS = ITEMS
    OTHER = {KEY: 0x3D, GOOD: 0x3F, JUNK: 0x02}
    TEXT = 0x5A
    GAME = "mm"
    HELD_RA, HELD_AT, LISTS = 0x8012696C, 0x80070000, 0x80076000
    OPAQUE, CLEAR = OPAQUE, CLEAR
    WHITE, RED, GREEN = WHITE, RED, GREEN
    LINE, PAGE, STONE = b"\x11", b"\x10", 0xEF

    def __init__(self, core, session, places: Dict[Tuple, List[str]]):
        super().__init__(core, session, places)
        core.hook(self.at["cycle"], [], self.on_cycle)
        core.hook(self.at["begin"], [], self.on_scene)
        core.hook(self.at["load"], [], self.on_load)
        core.hook(self.at["icon"], [], self.on_icon)
        core.hook(SOLD_AT, [], self.on_sold)
        self.cows = {p for m, names in places.items() if m[0] == "m" for p in names}
        self.scrubs = {p for m, names in places.items() if m[0] == "g" and m[2:] in ((SCRUB, 0x35), (SCRUB, 0x5C), (SCRUB, 0x5D))
                       for p in names}
        self.shelves = {p for m, names in places.items() if m[0] == "g" and len(m) == 4 and KEEPERS.get(m[1]) == m[2]
                        for p in names}
        self.webs = {m: names[0] for m, names in places.items() if m[0] == "s"}
        self.spiders = set(self.webs.values())
        self.strays = {m: names[0] for m, names in places.items() if m[0] == "f"}
        self.astray = set(self.strays.values())
        self.wares: Dict[int, str] = {}         # what's on the shelves, by what's said of it
        self.ware_looks: Dict[int, Optional[Look]] = {}     # by ware: what's on it, if it's the other game's
        self.ware_places: Dict[int, str] = {}   # by ware: its place
        self.refused = False                    # what's being said next is that a shelf's sold out
        self.held_up = False                    # the message that's starting is about what Link holds up

    # ── the game's memory ──
    # nineteen words of the save that the game leaves alone, when time goes back too, and two more in what
    # it has for each of seven scenes that don't exist
    def word_at(self, n: int) -> int:
        return 0xE20 + n * 4 if n < 19 else 0xD68 + 28 * ((n - 19) % 6) + 4 * ((n - 19) // 6) if n < 31 else 0xE10 + (n - 31) * 4

    def word(self, n: int) -> int:
        return self.save(self.word_at(n), "I")

    def set_word(self, n: int, v: int) -> None:
        self.set_save(self.word_at(n), "I", v)

    def nth(self, base: int, w: int) -> int:
        return base + w if w < 8 else self.MORE[base] + w - 8

    def playing(self) -> bool:
        return self.save(0x3CA8, "I") == 0 and self.save(0x24, "6s") == b"ZELDA3"

    def slot(self, item: int) -> int:
        """Where in the save an item goes."""
        return 0x70 + self.get(self.at["slots"] + item, "B")

    def keys(self, n: int) -> int:
        """A dungeon's: how many small keys have been found, and 0x80 for the boss's."""
        return self.word(self.KEYS) >> 8 * n & 0xFF

    def set_keys(self, n: int, v: int) -> None:
        self.set_word(self.KEYS, self.word(self.KEYS) & ~(0xFF << 8 * n) | v << 8 * n)

    # each house's tokens, which the game forgets when time goes back
    def tokens(self, n: int) -> int:
        return self.word(self.TOKENS) >> 16 * n & 0xFFFF

    def add_token(self, n: int) -> None:
        self.set_word(self.TOKENS, self.word(self.TOKENS) + (1 << 16 * n))
        self.put_tokens()

    def put_tokens(self) -> None:
        if self.spiders & self.number.keys():
            for n in 0, 1:
                self.set_save(0xEC0 + 2 * n, "H", self.tokens(n))

    # each temple's stray fairies, which it forgets too
    def fairies(self, n: int) -> int:
        return self.word(self.STRAYED) >> 8 * n & 0xFF

    def add_fairy(self, n: int) -> None:
        self.set_word(self.STRAYED, self.word(self.STRAYED) + (1 << 8 * n))
        self.put_fairies()

    def put_fairies(self) -> None:
        if self.astray & self.number.keys():
            for n in range(4):
                self.set_save(0xD4 + n, "b", self.fairies(n))

    # ── what's handed over ──
    def message(self, *lines: bytes, box: int = 2, end: bytes = b"") -> bytes:
        return bytes((box, 0, 0xFE)) + b"\xFF" * 8 + b"\x11".join(lines) + end + b"\xBF"

    def had(self, name: str) -> int:
        """How many times an item that's had bit by bit has been found."""
        shift, bits = {"Bow": (0, 7), "Bombs": (3, 7), "Wallet": (12, 3)}[name]
        return self.save(0xB8, "I") >> shift & bits

    def thing(self, name: str) -> Thing:
        item = ITEMS[name]
        if item.rows:
            n = item.rows[0]
            if len(item.rows) > 1:
                had = self.had(name)
                n = item.rows[had] if had < len(item.rows) else self.AGAIN
            if name == "Razor Sword" and self.save(0x6C, "H") & 15 >= 3:
                n = self.AGAIN
            if item.kind == JUNK or n == self.AGAIN:
                return Thing(self.row(n), use=n)
            r = self.row(n)
            return Thing(bytes([r[0], r[1] & 0x9F]) + r[2:])
        if item.word == "item":
            number, draw, obj = item.args
            what = RED + plain(name) if "Remains" in name else b"the " + RED + plain(name)
            return Thing(bytes([number, 0x80, draw, self.TEXT]) + obj.to_bytes(2, "big"), self.got(what, b""))
        look, *more = item.args
        r = self.row(look)
        row = bytes([MARK, r[1] & 0x9F]) + r[2:]
        if item.word == "magic":
            double = self.save(0x40, "B")

            def give():
                if self.save(0x40, "B"):
                    self.set_save(0x41, "B", 1)
                self.set_save(0x40, "B", 1)
                self.set_save(0x38, "B", 0)         # the game fills the meter up again
            return Thing(row, self.got(b"Double Magic" if double else b"Magic", GREEN), give)
        if item.word == "defense":
            def give():
                self.set_save(0x42, "B", 1)
                self.set_save(0xD3, "B", 20)
                self.set_save(0x36, "H", self.save(0x34, "H"))
            return Thing(row, self.got(b"Double Defense", RED), give)
        if item.word == "spin":
            def give():
                self.set_save(0xF0F, "B", self.save(0xF0F, "B") | 2)
            return Thing(row, self.got(b"the " + RED + b"Great Spin Attack", b""), give)
        n = more[0]
        if item.word == "token":
            return Thing(row, self.message(b"You got a " + GREEN + plain(name) + WHITE + b"!",
                                           b"That makes %d." % (self.tokens(n) + 1)), lambda: self.add_token(n))
        if item.word == "fairy":
            return Thing(row, self.message(b"You got a " + RED + plain(name) + WHITE + b"!",
                                           b"That makes %d." % (self.fairies(n) + 1)), lambda: self.add_fairy(n))
        if item.word == "small_key":
            def give():
                self.set_save(0xCA + n, "b", max(0, self.save(0xCA + n, "b")) + 1)
                self.set_keys(n, self.keys(n) + 1)
        else:
            bit = {"boss_key": 1, "compass": 2, "map": 4}[item.word]

            def give():
                self.set_save(0xC0 + n, "B", self.save(0xC0 + n, "B") | bit)
                if bit == 1:
                    self.set_keys(n, self.keys(n) | 0x80)
        return Thing(row, self.got_for(item), give)

    def again(self, place: str, n: int) -> Optional[Thing]:
        if place in self.cows | self.scrubs | self.shelves:
            return None                                             # milk, or what they always sell
        if place == "Goron Race":
            return Thing(self.row(0x93), use=0x93)                  # the dust alone
        for item, at in ((0x0A, "Bean Seller"), (0x0C, "Powder Keg Trial")):
            if place == at and self.get(self.S + self.slot(item), "B") == item:
                return None
        return super().again(place, n)

    def busy(self, player: int) -> bool:
        return bool(self.get(player + 0x394, "B") or self.get(self.P + 0x1F2C, "B"))    # a scene's played out

    def first(self, match: Tuple) -> Optional[str]:
        names = self.places.get(match, ())
        return next((p for p in names if not self.found(p)), names[-1] if names else None)

    def place_of(self, actor: int, n: int) -> Optional[str]:
        scene, who, params = self.scene(), self.get(actor, "H"), self.get(actor + 0x1C, "H")
        scene = SAME.get(scene, scene)
        place = None
        if who == SPIDER and n in SPIDER_LATE and not self.found("Ocean Spider House Wallet"):
            n = 0x09
        if who == CHEST:
            place = self.first(("c", scene, params & 0x1F))
        elif who == COW:
            return self.cow(scene)
        elif who == LYING:
            return self.first(("i", scene, self.get(actor + LYING_FLAG, "H")))
        for k in [n] + sorted(next((a - {n} for a in ALIKE if n in a), ())):
            place = (place or self.first(("g", scene, who, k)) or self.first(("g", scene, k))
                     or self.first(("w", who, k)) or self.first(("g", k)))
        return place

    def cow(self, scene: int) -> Optional[str]:
        """The place of what the cows here have left. The ranch's are in the barn, or out."""
        if scene == 0x07:
            return self.first(("m", scene, self.save(0x3D27, "B")))
        return self.first(("m", RANCH)) if scene in (RANCH, 0x35) else None

    # ── what the characters are shown ──
    def show_item(self, item: int, had: bool) -> None:
        self.show_byte(self.slot(item), item if had else 0xFF)

    def dress(self, who: int, scene: int, actor: int) -> None:
        if who in SHOWN_ITEM:
            item, place = SHOWN_ITEM[who]
            if place in self.number:
                self.show_item(item, self.found(place))
            if who == SPIDER:
                self.show(0xB8, 3 << 12, 1 << 12)       # nothing to give those who have the biggest wallet
        elif who == COW:
            place = self.cow(scene)
            if place in self.number and not self.found(place):
                self.show_byte(0x82, 0x12)              # an empty bottle, for who has none
        elif who == ARCHER:
            if self.had("Bow"):
                self.show(0xB8, 7, 1)                   # nor, here, the biggest quiver
        elif who == WARE:
            place, ask = BAGS.get(self.get(actor + 0x1C, "H"), ("", 0))
            last = self.get(actor + WARE_LAST, "I")
            if place in self.number and last >> 31:
                self.put(actor + WARE_ASKS, "I", last - LAST_AT + ask)
            elif not place:
                self.set_out(scene, actor)
        elif who in SHOWN_QUEST:
            for bit, place in SHOWN_QUEST[who]:
                if place in self.number:
                    self.show(0xBC, 1 << bit, self.found(place) << bit)
        elif who == SMITHY and scene == 0x2C:
            # they go by the sword on B, and keep it for the night: Link's own isn't what comes back here
            if "Smithy 1" in self.number:
                sword = 2 if self.found("Smithy 1") else 1
                self.show(0x6C, 0xF << 16, sword << 16, keep=True)
                self.show_byte(0x4C, 0x4C + sword, keep=True)
        elif who == SCRUB:
            kind = self.get(actor + 0x1C, "H") & 3
            place = self.first(("g", SAME.get(scene, scene), who, (0x35, 0x1D, 0x5C, 0x5D)[kind]))
            left = place in self.number and not self.found(place)
            if kind == 0 and left:
                # beans are for who's had some, and has room for more
                beans = self.slot(0x0A)
                self.show_byte(beans, 0x0A)
                self.show_byte(beans + 0x30, 0)
            elif kind > 1 and left:
                self.show_byte(0x82, 0x12)              # what's in a bottle, for who has an empty one
            elif kind == 1 and place in self.number:
                # their bomb bag's for those who have the big one
                self.show(0xB8, 7 << 3, (3 if self.found("Goron Village Scrub") else 2) << 3)
        elif who in (FAIRY, GLOW):
            kind = self.get(actor + 0x1C, "H") & 0xF
            if kind == 0:
                magic = self.found("Town Great Fairy")
                self.show_item(0x32, magic)
                self.show_item(0x40, self.found("Town Great Fairy's Mask"))
                self.show_byte(0x40, int(magic), "Town Great Fairy")
            elif kind == 4:
                self.show_item(0x10, self.found("Ikana Great Fairy"))
            elif kind in FAIRIES:
                at, bit, place = FAIRIES[kind]
                if place in self.number:
                    shift = 8 * (3 - at % 4)
                    self.show(at & ~3, bit << shift, (bit if self.found(place) else 0) << shift, place)

    # ── shops ──
    def gift(self, place: Optional[str], n: int) -> Optional[Thing]:
        t = super().gift(place, n)
        return self.held(t) if t and place in self.shelves else t       # the keeper waits for what's said of it

    def set_out(self, scene: int, at: int) -> None:
        """Something that's on a shelf."""
        place = self.first(("g", scene, KEEPERS.get(scene, 0), self.get(at + WARE_ROW, "I")))
        does = self.get(at + WARE_DOES, "I")
        if place not in self.number or self.get(at + WARE_OUT, "I") != 1 or not does >> 31 \
                or not self.get(at + WARE_LAST, "I") >> 31:
            return
        mark, left = self.get(at + WARE_MARK, "H"), not self.found(place)
        self.ware_places[at] = place
        self.wares[self.get(at + WARE_TEXT, "H")] = place
        if left and not mark:
            base, own = does - WARE_WAITS, self.get(at + 0x1C, "H")
            row, look = self.placed(place)
            model = self.model(own & 7, look.game, look.obj) if look else self.model(own & 7, "mm", int.from_bytes(row[4:6], "big"))
            if model:
                self.put(at + WARE_DRAWN, "H", abs(struct.unpack("b", row[2:3])[0]) - 1)
                self.ware_looks[at] = look
            self.put(at + WARE_ASKS, "I", base + WARE_PRICE)
            self.put(at + WARE_LAST, "I", base + LAST_AT)
            self.put(at + 0x1C, "H", 0)                 # (a blue potion takes a mushroom)
            self.put(at + WARE_MARK, "Q", (0x8000 | own) << 48 | model)
        elif not left and not mark & SOLD:
            self.sell_out(at, mark)

    def sell_out(self, at: int, mark: int) -> None:
        """What the seed had on a shelf has been bought: from now on the shelf is empty, as in Ocarina of Time."""
        own = mark & 0x3FFF if mark else self.get(at + 0x1C, "H")
        self.core.mem_put(SOLD_AT, SOLD_CODE)
        self.put(at + WARE_ASKS, "I", SOLD_AT)
        self.put(at + WARE_MARK, "Q", (0x8000 | SOLD | own) << 48)
        self.ware_looks.pop(at, None)

    def on_sold(self) -> bool:
        """An empty shelf is asked for what's on it."""
        self.refused = True
        self.core.set_reg(2, CANT_NOW)
        return True

    def model(self, i: int, game: str, n: int) -> int:
        """Where one of a game's objects is, for what's on a shelf to be drawn with it."""
        data = self.object_of(game, n)
        if not data:
            return 0
        # after all that the scene has loaded
        loaded = self.P + OBJECTS
        big = len(data) > MODEL_SIZE
        at = (self.get(loaded + 4, "I") & ~15) - (8 * MODEL_SIZE + BIGGEST if big else (i + 1) * MODEL_SIZE)
        if len(data) > BIGGEST or at < self.get(loaded + 0x10 + self.get(loaded + 8, "B") * 0x44, "I"):
            return 0
        self.core.mem_put(at, data)
        return at

    def on_draw(self) -> bool:
        """Something that's to be had, about to be drawn."""
        at = self.core.reg(7)
        if 0x80000000 < at < 0x80800000 and self.get(at, "H") == WARE:
            mark = self.get(at + WARE_MARK, "H")
            if mark and self.core.reg(31) == self.get(at + WARE_LAST, "I") - LAST_AT + WARE_DREW:
                place = self.ware_places.get(at)
                if not mark & SOLD and place and self.found(place):
                    self.sell_out(at, mark)                 # just bought
                    mark |= SOLD
                if mark & SOLD:
                    return True                             # nothing's drawn on an empty shelf
                model = self.get(at + WARE_MARK + 4, "I")
                if model:
                    spare = self.core.reg(5) & 0xFFFF == n64_run.n64_looks.GAMES["mm"]["spare"]
                    self.wear(self.ware_looks.get(at) if spare else None, model, mark & 7)
                    return False
        return super().on_draw()

    # ── hooks ──
    def stone_says(self, n: int) -> bool:
        return True

    def on_take(self) -> bool:
        # Kafei moves the way Link does
        return super().on_take() if self.core.reg(4) == self.get(self.P + 0x1CCC, "I") else False

    def given(self, n: int) -> Optional[str]:
        if n in REMAINS:
            return ""
        if n == TOKEN:
            return self.token()
        return self.first(GIVES[n]) if n in GIVES else None

    def token(self) -> Optional[str]:
        """The place of the token that's having its turn."""
        if not self.turning or self.get(self.actor, "H") != SPIRIT:
            return None
        return self.first(("s", self.scene(), self.get(self.actor + 0x1C, "H") >> 2 & 0x3F))

    def own_token(self, place: str) -> bool:
        return self.session.world.places[place] == (self.session.n, TOKEN_ITEMS.get(self.scene()))

    def as_it_was(self, place: str) -> bool:
        if place not in self.spiders or not self.own_token(place) or self.found(place):
            return False
        self.gift(place, 0).done()
        self.add_token(self.scene() - SWAMP)
        self.set_save(0xEC0 + 2 * (self.scene() - SWAMP), "H", self.tokens(self.scene() - SWAMP) - 1)
        return True

    def on_icon(self) -> bool:
        """The picture on a button's being changed: to what's really there."""
        self.undress()
        return False

    def on_text(self) -> bool:
        self.held_up = self.core.reg(31) in self.at["text_ra"]
        n, fairy = self.core.reg(5) & 0xFFFF, self.core.reg(16)
        super().on_text()
        if n == STRAY_TEXT and 0x80000000 <= fairy < 0x80800000 and self.get(fairy, "H") == STRAY:
            self.stray(self.get(fairy + 0x1C, "H"))
        return False

    def stray(self, params: int) -> None:
        """A stray fairy's been caught, and the game has counted it."""
        scene = SAME.get(self.scene(), self.scene())
        place = self.strays.get(("f", scene, {6: 1, 7: 2}.get(params & 0xF, 0), params >> 9 & 0x7F))
        if place not in self.number:
            return
        if not self.found(place):
            if self.session.world.places[place] == (self.session.n, STRAYS[scene]):
                self.gift(place, 0).done()
                self.add_fairy(list(STRAYS).index(scene))
                return
            self.owe(place)
        self.put_fairies()
        self.saying = self.message(b"What you get here:", RED + self.what(place) + WHITE)

    def on_load(self) -> bool:
        """A message is being looked up."""
        n, held_up, self.held_up = self.core.reg(5) & 0xFFFF, self.held_up, False
        if self.refused:                                # what the keeper says to an empty shelf
            self.refused = False
            # ends like the game's own refusals (0xE0), or the keeper waits for good for what's next
            self.saying = self.message(b"Sorry, that's sold out.", box=0, end=b"\xE0")
            return False
        place = self.token() if n in TOKEN_TEXTS else None
        if place in self.number:
            if not self.own_token(place):
                self.saying = self.message(b"What you get here:", RED + self.what(place) + WHITE)
        elif n in SAID and not held_up and not self.shared:
            place = self.first(SAID[n])
            if place in self.number:
                self.saying = self.message(b"What you get here:", RED + self.what(place) + WHITE)
        elif n in PITCHES:
            row, price, end = PITCHES[n]
            place = self.first(("g", SAME.get(self.scene(), self.scene()), SCRUB, row))
            if place in self.number and not self.found(place):
                self.saying = self.message(b"I'll sell you", RED + self.what(place) + WHITE, b"for %d Rupees!" % price,
                                           box=0, end=end)
        else:
            about = n if n in SHELF_TEXTS else n - 1
            place = self.wares.get(about) if about in SHELF_TEXTS else None
            if place:
                price, sold = SHELF_TEXTS[about], self.found(place)
                what = RED + (b"Sold out" if sold else self.what(place)) + WHITE
                cost = b"" if sold else b"%d Rupees" % price
                lines = (what, cost, b"\x02\xC2I'll buy it", b"No thanks") if n != about else (what, cost)
                self.saying = (bytes((6, 0x31 if n != about else 0x30, 0xFE, 0xFF, 0xFF)) + price.to_bytes(2, "big")
                               + b"\xFF" * 4 + b"\x11".join(lines) + (b"" if n != about else b"\x1A") + b"\xBF")
        return False

    def on_dma(self) -> bool:
        if self.saying and self.core.reg(4) == self.P + 0x162F0:
            self.core.mem_put(self.P + 0x162F0, self.saying)
            self.saying = None
            return True
        return False

    def on_cycle(self) -> bool:
        """It's the first day again."""
        for n in range(4):
            keys = self.keys(n)
            if keys & 0x7F:
                self.set_save(0xCA + n, "b", keys & 0x7F)
            if keys & 0x80:
                self.set_save(0xC0 + n, "B", self.save(0xC0 + n, "B") | 1)
        self.put_tokens()
        self.put_fairies()
        return False

    def on_begin(self) -> bool:
        """A scene's about to be brought in."""
        if self.playing() and self.word(self.MAGIC_AT) != self.MAGIC:
            self.set_up()
        return False

    def on_scene(self) -> bool:
        self.on_way()
        self.on_begin()
        if self.playing():
            for (_, scene, n), place in self.webs.items():      # the spiders that are done with stay away
                if self.found(place):
                    at = 0x3F68 + 20 * scene
                    self.set_save(at, "I", self.save(at, "I") | 1 << n)
            for (_, scene, kind, n), place in self.strays.items():
                if self.found(place):
                    for at in (0x3F68 + 20 * s + (4 + n // 32 * 4, 0, 16)[kind] for s in (scene, *TWIN.get(scene, ()))):
                        self.set_save(at, "I", self.save(at, "I") | 1 << n % 32)
        return False

    # ── every frame ──
    def frame(self) -> None:
        super().frame()
        self.on_begin()
        if self.save(0xD3, "B") and not self.save(0x42, "B"):
            self.set_save(0xD3, "B", 0)     # the Great Fairy's, who gave something else
        # the whole Lullaby gets the Goron elder's child to sleep too, but then there's no lesson
        if self.playing() and self.scene() == 0x32 and self.save(0xF0E, "B") & 4 and "Baby Goron" in self.number:
            if not self.found("Baby Goron"):
                self.owe("Baby Goron")

    def set_up(self) -> None:
        """A file that's just been started."""
        self.set_word(self.MAGIC_AT, self.MAGIC)
        for n in range(19, self.WORDS):
            self.set_word(n, 0)
        if self.shared:
            return
        for place in ("Mask Salesman's Mask", "Mask Salesman's Song"):
            if place in self.number:
                self.owe(place)
        self.set_save(self.slot(0), "B", 0)                             # the ocarina,
        self.set_save(0xBC, "I", self.save(0xBC, "I") | 1 << 12)        # and the Song of Time
        if not self.save(0x2A, "H"):
            self.set_save(0x2A, "H", 1)     # or time going back for the first time plays out the curse again
        if self.save(5, "B"):
            return                                                      # (it's past the opening)
        self.set_save(5, "B", 1)
        self.set_save(0x20, "B", 4)
        self.set_save(0x22, "B", 1)
        self.set_save(8, "I", 0)
        self.set_save(0, "I", CLOCK_TOWN)
        self.set_save(0xF33, "B", self.save(0xF33, "B") | 4)            # Tatl's said where to go
