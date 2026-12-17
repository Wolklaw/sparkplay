"""Ocarina of Time running with a seed (n64_run.py says how).

Medallions and some of the Great Fairies' gifts go straight into the save, like songs."""

import struct
from typing import Dict, Optional, Tuple

from . import n64_run
from .n64_run import MARK, REST, Look, Thing, plain
from .oot_items import GOOD, ITEMS, JUNK, KEY

# where things are, by the cartridge's (code, revision)
VERSIONS = {
    ("CZLE", 0): dict(
        save=0x8011A5D0, play=0x801C84A0, rows=0x803A9E84, take=0x80395018, check=0x80071420, give=0x8006FDCC,
        text=0x800DCE14, dma=0x80000DF0, player=(0x80388B30, 0x803B0000), text_ra=(0x803A4AC8,),
        texts=(0x8010EA8C, 0x92D000), turn=0x80020FA4, turned=(0x80032024, 0x800320BC),
        turn_ra=(0x80023F08, 0x800240BC), start_ra=0x800210C4,
        begin=0x8009A750, draw=0x800570C0, objects=(0x800F8FF8, 0x192), files=0x7430),
}
# items that go straight into the save, and the places they're from
GIVES = {
    0x5A: "Sheik in the Forest", 0x5B: "Sheik in the Crater", 0x5C: "Sheik in the Ice Cavern",
    0x5D: "Sheik at the Colossus", 0x5E: "Sheik in Kakariko", 0x5F: "Sheik in the Temple",
    0x60: "Zelda's Lullaby", 0x61: "Epona's Song", 0x62: "Saria's Song", 0x63: "Sun's Song",
    0x64: "Song of Time", 0x65: "Song of Storms",
    0x66: "Forest Medallion", 0x67: "Fire Medallion", 0x68: "Water Medallion", 0x69: "Spirit Medallion",
    0x6A: "Shadow Medallion", 0x6B: "Light Medallion",
    0x6C: "Kokiri's Emerald", 0x6D: "Goron's Ruby", 0x6E: "Zora's Sapphire",
    0x07: "Saria's Gift", 0x12: "Light Arrows",
    0x05: "Hyrule Castle Great Fairy", 0x0D: "Zora's Fountain Great Fairy", 0x13: "Colossus Great Fairy",
}
# the texts that go with those, which say the game's own item
SAID = {
    0x73: 0x5A, 0x74: 0x5B, 0x75: 0x5C, 0x76: 0x5D, 0x77: 0x5E, 0x78: 0x5F, 0xD4: 0x60, 0xD2: 0x61, 0xD1: 0x62,
    0xD3: 0x63, 0xD5: 0x64, 0xD6: 0x65, 0x3E: 0x66, 0x3C: 0x67, 0x3D: 0x68, 0x3F: 0x69, 0x41: 0x6A, 0x40: 0x6B,
    0x80: 0x6C, 0x81: 0x6D, 0x82: 0x6E, 0x72: 0x12,
}
# gifts that depend on what Link has: any of these can be what's offered
ALIKE = ({0x30, 0x31}, {0x32, 0x33, 0x34}, {0x60, 0x7B}, {0x77, 0x78}, {0x79, 0x7A})

# who's shown what: (who, scene): where in the save, the bits that are looked at, what's there once it's
# been given, and the place it's given at
SHOWN = {
    (0x0E7, 0x63): (0xA4, 1 << 13, 1 << 13, "Malon's Song"),
    (0x146, 0x56): (0xA4, 1 << 14, 1 << 14, "Saria's Song"),
    (0x12E, 0x41): (0xA4, 1 << 15, 1 << 15, "Royal Family's Tomb Song"),
    (0x05D, 0x17): (0xA4, 1 << 3, 1 << 3, "Spirit Temple Reward"),
    (0x05D, 0x18): (0xA4, 1 << 4, 1 << 4, "Shadow Temple Reward"),
    (0x098, 0x62): (0xA0, 7 << 6, 1 << 6, "Darunia's Joy"),
    (0x048, 0x09): (0x9C, 0x2000 << 16, 0x2000 << 16, "Ice Cavern Iron Boots Chest"),
    (0x164, 0x58): (0x9C, 0x0400 << 16, 0x0400 << 16, "King Zora's Gift"),
}
KOKIRI, FAIRY = (0x163, 0x55), (0x00B, 0x3B)
SHEIK, SWORD = (0x048, 0x43), (0x06C, 0x43)
IMPA = (0x0A9, 0x4A)
SPELL_FAIRY = (0x00B, 0x3D)
# the Great Fairies that give no item: what they look at, and set
FAIRIES = ((0x3A, "Death Mountain Great Fairy"), (0x3C, "Crater Great Fairy"), (0x3D, "Ganon's Castle Great Fairy"))

# after a dungeon's boss: where Link goes the first time, and where he goes the times after that, as an
# adult and as a child. A seed always goes there, rather than through the story.
AFTER_FIRST = {0xEE, 0x13D, 0x10E, 0x6B, 0xDB}
AFTER = {0x11: (0x457, 0x457), 0x12: (0x47A, 0x47A), 0x13: (0x10E, 0x10E), 0x14: (0x608, 0x600), 0x15: (0x564, 0x4F6),
         0x16: (0x60C, 0x604), 0x17: (0x610, 0x1F1), 0x18: (0x580, 0x568)}

GROTTOS = 0x3E
COW = 0x1C6                 # one's told from another by where it stands
SCRUB = 0x11A               # as are those that sell things; several holes lead to the same ones
# what they look at before they sell: at 8 in their row of a table, of how many rows; what each of them has
# there, and the one that has nothing in mind but the price; what's said to sell it
SALES, ROWS, PRICE_ONLY = 0x10E4, (0x228, 0x2E0, 0x398, 0x3C8, 0x490, 0x4E4, 0x584, 0x634, 0x634, 0x398, 0x398), 0x398
PITCHES = {0x10A0, 0x10A1, 0x10A2, 0x10CA, 0x10CB, 0x10CC, 0x10CD, 0x10CE, 0x10CF, 0x10DC, 0x10DD}
KEEPER, GOODS = 0x03D, 0x004                # a shop's keeper, and what's on a shelf
ON_SALE, CHOSEN, KEEPS = 0x1F0, 0x242, 0x1EC    # in the keeper: what's on each shelf, the one looked at, what it's doing
HANDING = (0x0F, 0x10, 0x11)                # handing it over
ADULTS = 8                                  # Kakariko's bazaar is the Market's again: its shelves, after those
# in what's on a shelf: where its code and its table are from what it does when it's set out; what it can be
# marked with; and what it has of its row of the table: where in it, where in the row
WAITS, WAITS_AT, STOCK, SOLD = 0x18C, 0x1700, 0x1DEC, 0x198
MARKED, LOOKS = 0x185, 0x1C0
# once what the seed had on a shelf is bought, the shelf is sold out, and marked so; that row of the table
GONE, SOLD_OUT = 0x40, 0x26
COPIED = ((0x10E, 0x0C, "H"), (0x190, 0x0E, "H"), (0x194, 0x10, "I"), (0x1AC, 0x14, "I"), (0x1B4, 0x1C, "I"),
          (0x1BC, 0x02, "H"), (0x1C0, 0x04, "I"))
# one that's only a matter of the price, what's seen of it, and what it says: what it is, and to buy it
BUYS, PAYS, SEEN, DRAWN = 0xAB8, 0x13B4, 0x1CCC, 0x1D94
ON_SHELF, TO_BUY = 0xB2, 0x7F
MODELS, MODEL_SIZE, MODEL_MARK = 0x80610000, 0x8000, b"SPKMODEL"
OPAQUE, CLEAR = 0x2C0, 0x2D0                # where the drawing has got to
DRESSED = {who for who, _ in (*SHOWN, KOKIRI, FAIRY, SPELL_FAIRY, SHEIK, SWORD, IMPA)} | {COW, SCRUB, KEEPER}
TOKEN, TOKEN_TEXT = 0x19C, 0xB4     # what a Gold Skulltula leaves: who it is, and what's said
TOKEN_ITEM = "Gold Skulltula Token"
LYING_FLAG = 0x140          # in something lying about: its number in the scene

WHITE, RED, GREEN, BLUE, YELLOW = (b"\x05" + c for c in (b"\x40", b"\x41", b"\x42", b"\x43", b"\x46"))


SOON = b"\x0E\x28\x02"       # a text that goes by itself


def message(*lines: bytes, end: bytes = b"\x02") -> bytes:
    return b"\x08" + b"\x01".join(lines) + end


def matches() -> Dict[Tuple, str]:
    """Which places the game's own gifts are at."""
    from .engine import settings_of
    from .oot import map_of
    everything = {"skulltulas": "all", "cows": "yes", "scrubs": "yes", "shops": "all"}
    return {p.match: p.name for p in map_of(settings_of("oot", everything)).places.values()}


class Run(n64_run.Run):
    VERSIONS = VERSIONS
    WAYS = {
        "Deku Tree": (0x55, 0x000, 0x00, 0x209), "Dodongo's Cavern": (0x60, 0x004, 0x01, 0x242),
        "Jabu-Jabu": (0x59, 0x028, 0x02, 0x221), "Bottom of the Well": (0x52, 0x098, 0x08, 0x2A6),
        "Forest Temple": (0x56, 0x169, 0x03, 0x215), "Fire Temple": (0x61, 0x165, 0x04, 0x24A),
        "Water Temple": (0x57, 0x010, 0x05, 0x21D), "Shadow Temple": (0x53, 0x037, 0x07, 0x205),
        "Ice Cavern": (0x59, 0x088, 0x09, 0x3D4), "Gerudo Training": (0x5D, 0x008, 0x0B, 0x3A8),
    }
    TAKE_WORDS = [0x27BDFFC8, 0xAFB00018, 0x00808025, 0xAFBF001C]
    ROW, AGAIN = 0x7D, 0x4D
    NOBODY, MODEL = 0x80700000, 0x80600000
    OFFERED, OFFERED_AS, OFFERED_BY, MODEL_AT = 0x424, "b", 0x428, 0x1A0
    COUNT, MAGIC_AT, MAGIC = 0x70, 0x71, 0x53504B31    # words of scenes the game doesn't have
    FOUND, OWED = 0x00, 0x10                            # a bit for every place, in the words from here
    DRESSED = DRESSED
    ITEMS = ITEMS
    OTHER = {KEY: 0x5A, GOOD: 0x3D, JUNK: 0x4D}
    GAME = "oot"
    HELD_RA, HELD_AT, LISTS = 0x8007B404, 0x80660000, 0x80668000
    OPAQUE, CLEAR = OPAQUE, CLEAR
    TEXT = 0x3A
    WHITE, RED, GREEN = WHITE, RED, GREEN
    LINE, PAGE, STONE = b"\x01", b"\x04\x08", 0x1B9

    def __init__(self, core, session, places: Dict[Tuple, str]):
        super().__init__(core, session, places)
        self.tokens = {p for m, p in places.items() if m[0] == "s"}
        self.cows = {p for m, p in places.items() if m[0] == "w"}
        self.scrubs = {p for m, p in places.items() if m[0] == "d"}
        self.shelves = {p for m, p in places.items() if m[0] == "p"}
        self.shop_texts: Dict[int, int] = {}
        self.keeper = 0                                 # of the shop Link's in, or was
        self.said: Dict[int, str] = {}                  # where on the cartridge, and the place
        self.shelf_looks: Dict[int, Optional[Look]] = {}    # by shelf: what's on it, if it's the other game's
        if self.ways:
            core.hook(self.at["begin"], [0x27BDFF70, 0xAFB20028, 0x3C128012, 0xAFB10024], self.on_way)
        self.sheik = self.was = 0                       # on the Temple of Time's pedestal

    # ── the game's memory ──
    # the save has a word for every scene that the game doesn't use
    def word(self, n: int) -> int:
        return self.save(0xD4 + n * 0x1C + 0x10, "I")

    def set_word(self, n: int, v: int) -> None:
        self.set_save(0xD4 + n * 0x1C + 0x10, "I", v)

    def event(self, n: int) -> bool:
        return bool(self.save(0xED4 + (n >> 4) * 2, "H") >> (n & 15) & 1)

    def set_event(self, n: int, base: int = 0xED4) -> None:
        at = base + (n >> 4) * 2
        self.set_save(at, "H", self.save(at, "H") | 1 << (n & 15))

    def playing(self) -> bool:
        return self.save(0x135C, "I") == 0 and self.save(0x1C, "I") == 0x5A454C44

    # ── what's handed over ──
    def message(self, *lines: bytes) -> bytes:
        return message(*lines)

    def had(self, name: str) -> int:
        """How many times an item that's had bit by bit has been found."""
        slot = {"Hookshot": (9, {0x0A: 1, 0x0B: 2}), "Ocarina": (7, {7: 1, 8: 2})}.get(name)
        if slot:
            return slot[1].get(self.save(0x74 + slot[0], "B"), 0)
        shift = {"Bow": 0, "Bombs": 3, "Strength": 6, "Scale": 9, "Wallet": 12, "Slingshot": 14,
                 "Deku Stick Upgrade": 17, "Deku Nut Upgrade": 20}[name]
        n = self.save(0xA0, "I") >> shift & (3 if name == "Wallet" else 7)
        return max(0, n - 1) if name.startswith("Deku") else n

    def thing(self, name: str) -> Thing:
        """One of this game's items, for this game."""
        item = ITEMS[name]
        if item.rows:
            n = item.rows[0]
            if len(item.rows) > 1:
                had = self.had(name)
                n = item.rows[had] if had < len(item.rows) else 0x4D
            if item.kind == JUNK or n == 0x4D:
                return Thing(self.row(n), use=n)
            r = self.row(n)
            return Thing(bytes([r[0], r[1] & 0x9F]) + r[2:])
        if item.word == "item":
            number, draw, obj = item.args
            return Thing(bytes([number, 0x80, draw, self.TEXT]) + obj.to_bytes(2, "big"),
                         self.got(b"the " + RED + plain(name), b""))
        look, *more = item.args
        r = self.row(look)
        row = bytes([MARK, r[1] & 0x9F]) + r[2:]
        if item.word == "magic":
            def give():
                if self.save(0x3A, "B"):
                    self.set_save(0x3C, "B", 1)
                self.set_save(0x3A, "B", 1)
                self.set_save(0x32, "B", 0)         # the game fills the meter up again
            what = b"Double Magic" if self.save(0x3A, "B") else b"Magic"
            return Thing(row, self.got(what, GREEN), give)
        if item.word == "defense":
            def give():
                self.set_save(0x3D, "B", 1)
                self.set_save(0xCF, "B", 20)
                self.set_save(0x30, "H", self.save(0x2E, "H"))
            return Thing(row, self.got(b"Double Defense", RED), give)
        n = more[0]
        if item.word == "small_key":
            def give():
                keys = self.save(0xBC + n, "b")
                self.set_save(0xBC + n, "b", max(0, keys) + 1)
        else:
            bit = {"boss_key": 1, "compass": 2, "map": 4}[item.word]

            def give():
                self.set_save(0xA8 + n, "B", self.save(0xA8 + n, "B") | bit)
        return Thing(row, self.got_for(item), give)

    def place_of(self, actor: int, n: int) -> Optional[str]:
        """The place an actor's offer is at."""
        scene, who, params = self.get(self.P + 0xA4, "H"), self.get(actor, "H"), self.get(actor + 0x1C, "H")
        if who == 0x0A:
            return self.places.get(("c", scene, params & 0x1F))
        if who == 0x15:
            return self.places.get(("i", scene, self.get(actor + LYING_FLAG, "H")))
        if who == COW:
            return self.cow(scene, actor)
        if who == KEEPER:
            return self.shelf(actor, self.get(actor + CHOSEN, "B"))
        if who == SCRUB:
            at = "d", scene, int(self.get(actor + 8, "f")) & 0xFFFF
            place = self.places.get(at + (self.save(0x1397, "B"),) if scene == GROTTOS else at)
            if place:
                return place
        for k in [n] + sorted(next((a - {n} for a in ALIKE if n in a), ())):
            place = self.places.get(("g", scene, who, k)) or self.places.get(("g", scene, k))
            if place:
                return place
        return None

    def left(self, place: Optional[str]) -> bool:
        """Whether there's something of the seed's at a place."""
        return place in self.number and not self.bit(self.FOUND, place)

    def cow(self, scene: int, actor: int) -> Optional[str]:
        place = self.places.get(("w", scene, int(self.get(actor + 8, "f")) & 0xFFFF))
        if scene != GROTTOS:
            # two that stand together both hear the song, and it's one of them that answers
            for p in [place] + [p for m, p in self.places.items() if m[:2] == ("w", scene)]:
                if self.left(p):
                    return p
        return place

    def again(self, place: str, n: int) -> Optional[Thing]:
        return None if place in self.cows | self.scrubs | self.shelves else super().again(place, n)     # a cow has milk after that

    # ── shops ──
    def gift(self, place: Optional[str], n: int) -> Optional[Thing]:
        t = super().gift(place, n)
        return self.held(t) if t and place in self.shelves else t       # the keeper waits for what's said of it

    def shelf(self, keeper: int, i: int) -> Optional[str]:
        scene = self.scene()
        return self.places.get(("p", scene, i + (ADULTS if scene == 0x2C and not self.save(4, "I") else 0)))

    def selling(self) -> Optional[str]:
        """The place of what Link's looking at on a shelf, while it's the seed's."""
        if not self.keeper or self.get(self.keeper, "H") != KEEPER:
            return None
        place = self.shelf(self.keeper, self.get(self.keeper + CHOSEN, "B"))
        return place if self.left(place) else None

    def set_out(self, keeper: int) -> None:
        """What's on the shelves."""
        self.keeper = keeper
        for i, at in enumerate(struct.unpack(">8I", self.core.mem_get(keeper + ON_SALE, 32))):
            place = self.shelf(keeper, i)
            if place not in self.number or not 0x80000000 < at < 0x80600000 or self.get(at, "H") != GOODS \
                    or self.get(at + WAITS, "I") != 1:
                continue
            mark, left = self.get(at + MARKED, "B"), self.left(place)
            own = mark & 0x3F if mark else self.get(at + 0x1C, "H")
            if mark & GONE:
                continue
            if not left and self.get(keeper + KEEPS, "H") not in HANDING:
                base = (self.get(at + LOOKS, "I") - SEEN) if mark else self.get(at + 0x19C, "I") - WAITS_AT
                if not self.model(i, "oot", self.get(base + STOCK + SOLD_OUT * 0x20, "H")):
                    continue
                self.shelf_looks[i] = None
                self.copy(at, base, SOLD_OUT)
                self.put(at + 0x1C, "H", SOLD_OUT)
                self.put(at + LOOKS, "I", base + SEEN)       # drawn with what's loaded for it (on_draw)
                self.put(at + MARKED, "H", (0x80 | GONE | own) << 8 | i)
                return
            if left and not mark:
                base, own = self.get(at + 0x19C, "I") - WAITS_AT, self.get(at + 0x1C, "H")
                row, look = self.placed(place)
                if not (self.model(i, look.game, look.obj) if look else self.model(i, "oot", int.from_bytes(row[4:6], "big"))):
                    continue
                self.shelf_looks[i] = look
                self.copy(at, base, 0)
                self.put(at + 0x1C, "H", 0)
                self.put(at + 0x1AC, "I", base + BUYS)
                self.put(at + 0x1B4, "I", base + PAYS)
                self.put(at + 0x1BC, "H", abs(struct.unpack("b", row[2:3])[0]) - 1)
                self.put(at + LOOKS, "I", base + SEEN)
                self.put(at + SOLD, "H", 0)
                self.put(at + MARKED, "H", (0x80 | own) << 8 | i)
                return                                  # the others are next

    def copy(self, at: int, base: int, kind: int) -> None:
        for to, of, f in COPIED:
            self.put(at + to, f, self.get(base + STOCK + kind * 0x20 + of, f))

    def model(self, i: int, game: str, n: int) -> bool:
        """One of a game's objects, where what's on a shelf can be drawn with it."""
        at, head = MODELS + i * MODEL_SIZE, MODEL_MARK + game.encode().ljust(4, b"\0") + struct.pack(">I", n)
        if self.core.mem_get(at, 16) == head:
            return True
        data = self.object_of(game, n)
        if not data or len(data) > MODEL_SIZE - 16:
            return False
        self.core.mem_put(at, head + data)
        return True

    def on_draw(self) -> bool:
        """Something that's to be had, about to be drawn."""
        at = self.core.reg(7)
        if 0x80000000 < at < 0x80600000 and self.get(at, "H") == GOODS:
            mark, i = struct.unpack("BB", self.core.mem_get(at + MARKED, 2))
            if mark and i < 8 and self.core.reg(31) == self.get(at + LOOKS, "I") - SEEN + DRAWN:
                spare = self.core.reg(5) & 0xFFFF == n64_run.n64_looks.GAMES["oot"]["spare"]
                self.wear(self.shelf_looks.get(i) if spare else None, MODELS + i * MODEL_SIZE + 16, i)
                return False
        return super().on_draw()

    # ── what the characters are shown ──
    def dress(self, who: int, scene: int, actor: int) -> None:
        if self.shared and (who, scene) != FAIRY and (who, scene) not in SHOWN:
            return
        if who == COW:
            place = self.cow(scene, actor)
            if self.left(place):
                self.show_byte(0x86, 0x14)              # an empty bottle, for who has none
        elif who == KEEPER:
            if not self.get(actor + 0x128, "I"):        # it's all set up
                self.set_out(actor)
        elif who == SCRUB:
            row, kind = self.get(actor + 0x2B0, "I"), self.get(actor + 0x1C, "H")
            if 0x80000000 < row < 0x80800000 and kind < len(ROWS):
                new = self.left(self.place_of(actor, 0))
                base = row - SALES - kind * 16
                self.put(row + 8, "I", base + (PRICE_ONLY if new else ROWS[kind]))
        elif (who, scene) == KOKIRI:
            # who keeps Link from leaving
            free = self.session.world.settings.get("forest") == "open" or self.event(0x07) or self.event(0x09)
            self.show(0xA4, 1 << 18, bool(free) << 18)
        elif (who, scene) == SWORD:
            self.show(0xEDC, 1 << 5, 1 << 5)            # the pedestal waits for that song as well
        elif (who, scene) == SHEIK:
            # stands on the pedestal until the Forest Temple's done, and so keeps Link an adult. Not there for
            # who's learned the song
            if not self.event(0x48) and self.save(8, "I") < 0xFFF0:
                if self.get(actor + 0x128, "I"):
                    self.show(0xEDC, 1 << 5, 1 << 5)
                else:
                    self.sheik = actor
        elif (who, scene) == IMPA:
            self.show(0xEE4, 1 << 16, 0)                # she leaves with Zelda once Link has the stones
        elif (who, scene) == SPELL_FAIRY:
            self.show(0x38, 0xFF00, 0x0100)             # she's only there for who has magic
        elif (who, scene) == FAIRY:
            kind = self.get(actor + 0x2DC, "h")
            started = not self.get(actor + 0x128, "I")
            if (kind or not started) and not self.shared:
                self.show(0x38, 0xFF00, 0x0100)
            at, place = FAIRIES[kind] if 0 <= kind < 3 and started else (0, "")
            if place in self.number:
                self.show_byte(at, int(self.bit(self.FOUND, place)), place)
        else:
            look = SHOWN.get((who, scene))
            if look and look[3] in self.number:
                at, bits, given, place = look
                self.show(at, bits, given if self.bit(self.FOUND, place) else 0)

    def on_turned(self) -> bool:
        super().on_turned()
        after = AFTER.get(self.get(self.P + 0xA4, "H"))
        if after and not self.shared and self.get(self.P + 0x11E15, "b") == 0x14 and self.get(self.P + 0x11E1A, "H") in AFTER_FIRST:
            self.put(self.P + 0x11E1A, "H", after[self.save(4, "I") & 1])
            self.set_save(0x1412, "H", 0)
            if self.event(0x4A):
                self.set_event(0x69)                    # Lake Hylia's filled up again
        return False

    # ── hooks ──
    def stone_says(self, n: int) -> bool:
        return n == 0x2053 or 0x400 <= n < 0x500

    def given(self, n: int) -> Optional[str]:
        return self.token() if n == 0x71 else self.places.get(("x", GIVES.get(n)))

    def token(self) -> Optional[str]:
        """The place of the token that's having its turn."""
        if not self.turning or self.get(self.actor, "H") != TOKEN:
            return None
        n = self.get(self.actor + 0x1C, "H")
        return self.places.get(("s", n >> 8 & 0x1F, n & 0xFF))

    def as_it_was(self, place: str) -> bool:
        if self.session.world.places[place] != (self.session.n, TOKEN_ITEM) or place not in self.tokens:
            return False
        if not self.bit(self.FOUND, place):
            self.gift(place, 0).done()
        return True

    def on_check(self) -> bool:
        if self.turning and self.actor == self.keeper and self.core.reg(4) & 0xFF == 0x23 and self.selling():
            self.core.set_reg(2, 0xFF)
            return True
        return super().on_check()

    def on_text(self) -> bool:
        super().on_text()
        actor = self.core.reg(6)
        if self.core.reg(5) & 0xFFFF in PITCHES and 0x80000000 <= actor < 0x80800000 and self.get(actor, "H") == SCRUB:
            row = self.get(actor + 0x2B0, "I")
            place = self.place_of(actor, self.get(row + 4, "I"))
            if self.left(place):
                self.saying = message(b"\x12\x38\x82You win! I will sell you", RED + self.what(place) + WHITE,
                                      b"for %d Rupees!" % self.get(row, "h"), end=b"\x07\x10\xA3")
        if self.core.reg(5) & 0xFFFF == TOKEN_TEXT and not self.saying:
            place = self.token()
            if place in self.number and self.session.world.places[place] != (self.session.n, TOKEN_ITEM):
                self.saying = message(b"What you get here:", RED + self.what(place) + WHITE, end=SOON)
        return False

    def on_dma(self) -> bool:
        if self.saying and self.core.reg(4) == self.P + 0xFE88:
            self.core.mem_put(self.P + 0xFE88, self.saying)
            self.saying = None
            return True
        if self.core.reg(4) == self.P + 0xFE88:
            place = self.said_at().get(self.core.reg(5))
            if place:
                self.core.mem_put(self.P + 0xFE88, message(b"What you get here:", RED + self.what(place) + WHITE))
                return True
            n = self.shop_texts.get(self.core.reg(5))
            place = self.selling() if n else None
            if place:
                i = self.get(self.keeper + CHOSEN, "B")
                price = b"%d Rupees" % self.get(self.get(self.keeper + ON_SALE + 4 * i, "I") + 0x1B8, "h")
                self.core.mem_put(self.P + 0xFE88, message(RED + self.what(place) + WHITE, price, end=(
                    b"\x09\x0A\x02" if n == ON_SHELF else b"\x09\x01\x1B\x05BBuy\x01Don't buy\x05@\x02")))
                return True
        return False

    def said_at(self) -> Dict[int, str]:
        if not self.shop_texts:
            table, base = self.at["texts"]
            rows = struct.iter_unpack(">HHI", self.core.mem_get(table, 0x100 * 8))
            for n, _, at in rows:
                place = self.places.get(("x", GIVES.get(SAID.get(n, 0))))
                if n in (ON_SHELF, TO_BUY):
                    self.shop_texts[base + (at & 0xFFFFFF)] = n
                if place in self.number and not self.shared:
                    self.said[base + (at & 0xFFFFFF)] = place
        return self.said

    # ── every frame ──
    def frame(self) -> None:
        super().frame()
        if self.playing() and self.word(self.MAGIC_AT) != self.MAGIC:
            self.set_up()
        if self.sheik:
            # once everything's been said, and Link's about
            if self.free > max(REST, self.was) and self.get(self.sheik, "H") == SHEIK[0] and self.scene() == SHEIK[1]:
                self.put(self.sheik + 0x130, "I", 0)
                self.put(self.sheik + 0x134, "I", 0)
            self.sheik = 0
        self.was = self.free
        if self.save(0xCF, "B") and not self.save(0x3D, "B"):
            self.set_save(0xCF, "B", 0)     # the Great Fairy's, who gave something else

    def set_up(self) -> None:
        """A file that's just been started."""
        self.set_word(self.MAGIC_AT, self.MAGIC)
        if self.shared:
            return
        chosen = self.session.world.settings
        events = [*range(0xA0, 0xAA), *range(0xB1, 0xBB)]       # looks round places seen for the first time
        if chosen.get("forest") == "open":
            events += [0x04]                                    # Mido's stepped aside
        if chosen.get("door") == "open":
            events += [0x4B]
        if chosen.get("bridge") == "open":
            events += [0x4D]
        if chosen.get("trials") == "skip":
            events += [0xAD, *range(0xBB, 0xC0), 0xC3]
        for n in events:
            self.set_event(n)
        self.set_event(0x00, 0xEF8)                             # Saria's said hello, outside Link's house
        if chosen.get("gate") == "open":
            self.set_event(0x76, 0xEF8)                         # the guard's seen the letter
        # the Fire Temple: the locked door by the way in, so that no key is ever wasted on it
        at = 0xD4 + 0x04 * 0x1C + 4
        self.set_save(at, "I", self.save(at, "I") | 1 << 0x17)
        if self.save(8, "I") == 0xFFF1:
            self.set_save(8, "I", 0)                            # the game's opening scene
