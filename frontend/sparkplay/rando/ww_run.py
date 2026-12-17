"""A world of The Wind Waker's, while it's played: the North American version, GZLE01.

The game runs as it is, off the player's own disc. Where it hands Link something, what the seed has
at that place comes instead; a place's chest, letter or prize stays what it was to look at. What's
been found is kept in a spare corner of the save file, with the file itself. Things from the other
worlds come whenever Link has his hands free, held up like anything else.

Addresses are from zeldaret's tww (CC0); what has to change for the sea to be open from the start
is in ww_patches.py."""

import struct
import textwrap
from typing import Any, Callable, Dict, Iterator, List, Optional, Tuple

from . import ww_patches
from .engine import settings_of
from .n64_run import plain
from .ww_items import ITEMS, Item
from .ww_logic import STAGES

# the save, as the game has it in memory
S = 0x803C4C08
EVENTS = S + 0x624
SPARE = S + 0x724                   # 0x50 bytes of it that the game has no use for, kept on the card
MAGIC_AT, COUNT, FOUND, OWED, OCTO, SHIP_SET = SPARE, SPARE + 4, SPARE + 8, SPARE + 0x30, SPARE + 0x3C, SPARE + 0x3E
MAGIC, OWED_MOST, FOUND_MOST = 0x53504B31, 6, 320
MEMORY, WORKING = S + 0x380, S + 0x778      # what's been done in each part of the world; and in the one Link's in
KEYS, MARKS = 0x20, 0x21
HEART_TAKEN = 0x10

# the game, as it's played
STAGE, NEXT_STAGE, SPAWN = 0x803C9D3C, 0x803C9D48, 0x803C9D44
STAGE_DATA = 0x803C9D58
EVENT, TALKING, PARTNER, EVENT_FLAGS, EVENT_MANAGER = 0x803C9EA2, 0x803C9EAC, 0x803C9EB0, 0x803C9EC8, 0x803C9ED4
PLAYER, LINK = 0x803CA74C, 0x803CA754
STATUS, SAILING = 0x803CA8D0, 0x400     # what Link's doing: the sail's up
ROOM, LINK_POS, LINK_TURN = 0x803F6A78, 0x803E440C, 0x803F6F1A
TEMP_EVENTS = 0x803C5D60
ACTORS = 0x80372028
MODULES = 0x803B9218
DEFAULT_GETITEM = 0x8035BF08
# an actor
ID, PROC, PARAMS, POS, ANGLE_X, COMMAND, CAN, ACTOR_ROOM = 4, 8, 0xB0, 0x1F8, 0x1DC, 0xF8, 0xFA, 0x20A
DEMO_FLAGS = 0x659

# the game's functions
EXEC, CREATE_CHEST, CREATE_PRESENT, ORDER = 0x800C2DFC, 0x800261E8, 0x80026118, 0x80025F9C
DELETE, CREATING, END_CHECK = 0x800244B8, 0x8003E3B0, 0x800745A4
OPEN_CHART, SOLVE_CHART, CHART_BOOK = 0x8005B47C, 0x8005B88C, S + 0xC4
SET_SHIP, ON_SONG, DANCE, DANCE_END = 0x800429C0, 0x8005AEAC, 0x80131EAC, 0x80131FB0
TEXT_HERE = 0x8002E418

# ours, in memory the game leaves alone
NOTE, SEA, TEXT_AT = 0x80002E00, 0x80002E20, 0x80002E40
TEXT_MOST = 0x180
GOT_ITEM, HEART_MORE = 0x65, 0x7B   # the messages for things had, from the first; for a piece of heart of a set

NONE, PLACE, OWING, CAME, ENDING = range(5)
REST, EXISTS_EVERY = 15, 30
SAIL_REST = 120                         # time to read what came before
AGAIN = 0x02                        # what's in a chest that's been had before
WIDE = 34
SPIN = 0xAA

P_SHIP, P_CHEST, P_LETTER, P_SUNKEN, P_FISHMAN, P_OS = 0xA7, 0x126, 0x45, 0x195, 0x78, 0x13C
P_MEDLI, P_MAKAR = 0x171, 0x150

# What's handed over by someone, or lies about: the place, who or where, and what it is there in the
# original when that's not the item's own number. p: who. @: the stage, and its room. n: which of the people.
SPECIAL_TEXT = """
Orca - Give 10 Knight's Crests | p140 | AA
Orca - Hit 500 Times | p140 | 07
Dig up Black Soil | p101 @sea:44 | 07
Top of the Island | p101 @sea:45 | 07
Withered Trees | p101 @sea | 07
Jail - Tingle - First Gift | p147 | 21
Jail - Tingle - Second Gift | p147
Ankle - Reward for All Tingle Statues | p147 | B8
Chu Jelly Juice Shop - Give 15 Green Chu Jelly | p161 | 52
Chu Jelly Juice Shop - Give 15 Blue Chu Jelly | p161 | 53
Ivan - Catch Killer Bees | pAB | 07
Mrs. Marie - Catch Killer Bees | p170 | 05
Mrs. Marie - Give 1 Joy Pendant | p170 | 04
Mrs. Marie - Give 21 Joy Pendants | p170 | 9C
Mrs. Marie - Give 40 Joy Pendants | p170 | 43
Lenzo's House - Become Lenzo's Assistant | p179 | 1F
Lenzo's House - Bring Forest Firefly | p179 | 26
Maggie's Father - Give 20 Skull Necklaces | @Orichh
Maggie - Free Item | p165 | 9A
Maggie - Delivery Reward | p165 | 07
Cafe Bar - Postman | @Opub | 9B
Sam - Decorate the Town | p177 n0 | 07
Kreeb - Light Up Lighthouse | p177 nB | 07
Linda and Anton | p177 | 07
Pompie and Vera - Secret Meeting Photo | p177
Kamo - Full Moon Photo | p177
Minenco - Miss Windfall Photo | p177
Kane - Place Shop Guru Statue on Gate | p177 | 05
Kane - Place Postman Statue on Gate | p177 | 05
Kane - Place Six Flags on Gate | p177 | 04
Kane - Place Six Idols on Gate | p177 | 04
40 Rupee Auction | p180 | 1F
5 Rupee Auction | p180 | E4
60 Rupee Auction | p180 | ED
80 Rupee Auction | p180 | 07
Zunari - Stock Exotic Flower in Zunari's Shop | p162 | 2A
Mila - Follow the Thief | @sea:11 | 50
Battlesquid - First Prize | p16C
Battlesquid - Second Prize | p16C
Battlesquid - Under 20 Shots Prize | p16C
Rito Aerie - Give Hoskit 20 Golden Feathers | @Atorizk | 06
Rito Aerie - Mail Sorting | @Atorizk | 99
Bird's Nest | p101 @M_NewD2 | 15
Casket in Second Crypt | p101 @M_Dai | 15
Dragon Roost Cavern - Gohma Heart Container | p101 @M_DragB | 08
Forbidden Woods - Kalle Demos Heart Container | p101 @kinBOSS | 08
Tower of the Gods - Gohdan Heart Container | p101 @SirenB | 08
Forsaken Fortress - Helmaroc King Heart Container | p101 @M2tower | 08
Forsaken Fortress - Helmaroc King Heart Container | p101 @sea:1 | 08
Earth Temple - Jalhalla Heart Container | p101 @M_DaiB | 08
Wind Temple - Molgera Heart Container | p101 @kazeB | 08
On Tree Branch | @Omori | 34
Beedle's Shop Ship - 20 Rupee Item | p15B | 2C
Salvage Corp Gift | p17C
Barrel Shooting - First Prize | p16D
Barrel Shooting - Second Prize | p16D
Bird-Man Contest - First Prize | p15C
Northern Fairy Island - Great Fairy | p173 | AB
Outset Island - Great Fairy | p173 | AC
Eastern Fairy Island - Great Fairy | p173 | AD
Southern Fairy Island - Great Fairy | p173 | AE
Western Fairy Island - Great Fairy | p173 | AF
Thorned Fairy Island - Great Fairy | p173 | B0
"""
# letters, by what they say
MAIL = {
    0x1AAF: "Letter from Baito's Mother", 0x0CF9: "Letter from Komali's Father", 0x0CFC: "Letter from Orca",
    0x0CFA: "Letter Advertising Bombs in Beedle's Shop", 0x0805: "Letter from Grandma", 0x1148: "Letter from Aryll",
    0x0CFD: "Letter Advertising Rock Spire Shop Ship", 0x0DB6: "Letter from Tingle", 0x0CFB: "Letter from Baito",
    0x0F76: "Beedle's Silver Membership Reward", 0x0F77: "Beedle's Gold Membership Reward",
    0x19A6: "Letter from Hoskit's Girlfriend",
}
SONGS = {5: "Tott - Teach Rhythm", 0: "Wind Shrine", 1: "Cyclos", 2: "Stone Tablet"}
SONG_LEARNT = 0xD2
# what's had by getting somewhere: the stage, where in it, how near, and the place
ARRIVALS = (
    ("Pjavdou", None, 0, "Jabun's Cave"),
    ("M_Dra09", (-1620.8, 13600.0, 263.0), 350, "Miniboss"),
    ("sea", (-180031.0, 723.0, -199995.0), 1500, "Inside Mother Isle"),
)
# what the game's to remember of a place that's been found
BITS = {
    "Pompie and Vera - Secret Meeting Photo": 0x6904, "Minenco - Miss Windfall Photo": 0x6908,
    "Kamo - Full Moon Photo": 0x6910, "Lenzo's House - Bring Forest Firefly": 0x6920,
    "Zunari - Stock Exotic Flower in Zunari's Shop": 0x6940, "Salvage Corp Gift": 0x6980,
    "Maggie - Free Item": 0x6A01, "Cafe Bar - Postman": 0x6A02, "Beedle's Shop Ship - 20 Rupee Item": 0x6902,
    "Stone Tablet": 0x2510,
}
PEARLS = {0x69: 0x1410, 0x6A: 0x1480, 0x6B: 0x1440}

# a new file: past the start of the story
START_EVENTS = """3510 2A80 0280 0520 2E01 0F80 0908 2A08 0902 1F40 0A80 0901 0A20 1801 0A08 0808 1F02 2F20 3840 2D04 3802
2D01 2D02 3201 3380 1001 2E04 2920 1620 3304 2910 1610 3440 3A20 2D08 3980 3B02 4002"""
START_WORDS = (
    (0x803C5114, 4, 0x4008038B), (0x803C5114, 8, 0xC0000000), (0x803C4F88, 4, 0x02000000), (0x803C4F88, 8, 0x80000000),
    (0x803C4F88, 12, 0x41010080), (0x803C4FF4, 4, 0x200), (0x803C4FF4, 8, 2), (0x803C4FF4, 12, 0x40),
    (0x803C5018, 8, 0x00400000), (0x803C503C, 8, 0x2000), (0x803C503C, 16, 8), (0x803C5060, 8, 0x400),
    (0x803C50CC, 4, 0x00040040), (0x803C50A8, 4, 0xF0042000),
)
SKIP_EVENTS = "3904 3902 3901 3A80"
SAIL, BATON, REQUIEM, CHARM = 0x78, 0x22, 0x6D, 0x42

# Where those two wait in their temples, by the way in: room, which way they look, and where.
MAKAR = {
    15: (15, 0x94A0, -3651.02, 1557.67, 13235.2), 22: (0, 0x4000, -4196.33, 754.518, 7448.5),
    23: (2, 0xB000, 668.107, 1550.0, 2298.75), 24: (12, 0xC000, 14203.1, -5062.49, 8948.05),
    69: (3, 0x4000, -4146.65, 1100.0, 47.88), 20: (2, 0, -111.29, -3600.0, -1747.64),
    27: (12, 0x8000, 14084.78, -5062.49, 9650.55),
}
MEDLI = {
    0: (0, 0x8000, -7215.21, -200.0, 5258.79), 22: (2, 0xE000, -2013.11, 200.0, -1262.97),
    23: (6, 0x8000, 4750.0, 350.0, -2251.06), 24: (15, 0xE000, -2371.38, -2000.0, 8471.54),
    69: (1, 0, -8010.0, 1000.0, -1508.94), 9: (7, 0x8000, 6301.06, 1400.0, 2355.29),
    27: (15, 0x4000, -5689.21, -2300.0, 9667.67),
}

# what other games' things look like here
ALIKE = {
    "Kokiri Sword": "Sword", "Master Sword": "Sword", "Razor Sword": "Sword", "Gilded Sword": "Sword",
    "Biggoron's Sword": "Sword", "Great Fairy's Sword": "Sword", "Giant's Knife": "Sword", "Ordon Sword": "Sword",
    "Deku Shield": "Shield", "Hylian Shield": "Shield", "Mirror Shield": "Shield", "Hero's Shield": "Shield",
    "Ordon Shield": "Shield", "Wooden Shield": "Shield", "Fairy Bow": "Bow", "Hero's Bow": "Bow",
    "Clawshot": "Hookshot", "Double Clawshots": "Hookshot", "Megaton Hammer": "Skull Hammer", "Ball and Chain": "Skull Hammer",
    "Gale Boomerang": "Boomerang", "Strength": "Power Bracelets", "Magic": "Magic Meter", "Empty Bottle": "Bottle",
    "Pictograph Box": "Picto Box", "Heart Piece": "Piece of Heart", "Lens of Truth": "Telescope",
    "Goron Bracelet": "Power Bracelets", "Silver Gauntlets": "Power Bracelets", "Golden Gauntlets": "Power Bracelets",
}
OTHER = {"key": 0x43, "good": 0x1F, "junk": 0x03}

WHITE, RED, GREEN = (b"\x1a\x06\xff\0\0" + bytes([n]) for n in (0, 1, 2))


def matches() -> Dict[Tuple[Any, ...], List[str]]:
    from .ww import map_of
    out: Dict[Tuple[Any, ...], List[str]] = {}
    for p in map_of(settings_of("ww", None)).places.values():
        out.setdefault(p.match, []).append(p.name)
    return out


def number_of(item: Item) -> int:
    """The game's number for a thing, or for what it looks like."""
    return item.rows[0] if item.rows else item.args[0]


def special() -> List[Tuple[str, List[str], Optional[int]]]:
    out = []
    for line in SPECIAL_TEXT.strip().splitlines():
        name, tokens, *item = (p.strip() for p in line.split("|"))
        out.append((name, tokens.split(), int(item[0], 16) if item else None))
    return out


class Thing:
    """Something on its way into Link's hands. look: which of the game's things is held up."""

    def __init__(self, look: int, item: Optional[int] = None, text: Optional[bytes] = None,
                 give: Optional[Callable[[], None]] = None):
        self.look, self.item, self.text, self.give = look, item, text, give
        self.news = ""
        self.done: Callable[[], None] = lambda: None


class Run:
    def __init__(self, core: Any, session: Any, places: Dict[Tuple[Any, ...], List[str]]):
        from .ww import map_of
        self.core, self.session, self.places = core, session, places
        there = map_of(session.world.settings).places
        self.shared = session.seed.original     # not randomized: what it's about is who gets to a place first
        self.original = {p.name: p.item for p in there.values()}
        self.order = list(session.world.places)
        self.order += [p for p in self.original if p not in session.world.places]
        self.order = self.order[:FOUND_MOST]
        self.number = {p: n for n, p in enumerate(self.order)}
        had = list(self.original.values())
        self.only = {ITEMS[i].rows[0]: p for p, i in self.original.items()      # what there's just one of
                     if ITEMS[i].kind != "junk" and ITEMS[i].rows and had.count(i) == 1}
        self.named = {m[1]: names[0] for m, names in places.items() if m[0] == "x" and names[0] in self.number}
        self.called = {place: x for x, place in self.named.items()}
        self.special = [(self.named[x], x, tokens, number_of(ITEMS[self.original[self.named[x]]]) if item is None else item)
                        for x, tokens, item in special() if x in self.named]
        self.ours = False               # what's being called is called by us
        self.free = self.look_again = 0
        self.can = False                # whether Link can be handed something
        self.saying: Optional[bytes] = None
        self.said = 0
        self.mail: Optional[int] = None
        self.song: Optional[Tuple[int, bytes]] = None
        for at, fn in ((CREATE_PRESENT, self.on_present), (CREATE_CHEST, self.on_chest), (EXEC, self.on_exec),
                       (0x8002B634, self.on_message), (0x8002B778, self.on_message), (0x8002B8A4, self.on_message),
                       (TEXT_HERE, self.on_text), (0x80122D30, self.on_link), (ON_SONG, self.on_song),
                       (0x802322A0, self.on_file), (0x8005D604, self.on_wipe), (0x80240ED8, self.on_module),
                       (0x800537C8, self.on_leave), (0x8005D584, self.on_restart)):
            core.hook(at, fn)

    # ── memory ──
    def get(self, a: int, f: str) -> Any:
        return struct.unpack(">" + f, self.core.mem_get(a, struct.calcsize(">" + f)))[0]

    def put(self, a: int, f: str, v: Any) -> None:
        self.core.mem_put(a, struct.pack(">" + f, v))

    def on(self, a: int, bits: int, f: str = "B") -> None:
        self.put(a, f, self.get(a, f) | bits)

    def event(self, e: int) -> bool:
        return bool(self.get(EVENTS + (e >> 8), "B") & e & 0xFF)

    def set_event(self, e: int) -> None:
        self.on(EVENTS + (e >> 8), e & 0xFF)

    def string(self, a: int, most: int = 16) -> str:
        return self.core.mem_get(a, most).split(b"\0")[0].decode("ascii", "replace")

    def stage(self) -> str:
        return self.string(STAGE, 8)

    @staticmethod
    def real(a: int) -> bool:
        """Whether that can be where something is."""
        return 0x80003000 <= a < 0x817FF000 and not a & 3

    def call(self, at: int, *args: int) -> int:
        was, self.ours = self.ours, True
        try:
            return self.core.call(at, *args)
        finally:
            self.ours = was

    def actors(self) -> Iterator[int]:
        node = self.get(ACTORS, "I")
        for _ in range(2000):
            if not node:
                return
            yield self.get(node + 0xC, "I")
            node = self.get(node + 8, "I")

    def find(self, what: int, at: int = ID, f: str = "I") -> int:
        return next((a for a in self.actors() if self.get(a + at, f) == what), 0)

    def module(self, proc: int) -> int:
        """Where the game has loaded the part that runs a kind of actor."""
        control = self.get(MODULES + 4 * proc, "I")
        module = self.get(control + 0x10, "I") if self.real(control) else 0
        return module if self.real(module) else 0

    # ── the file ──
    def playing(self) -> bool:
        return (self.get(LINK, "I") != 0 and self.get(S + 0x15C, "B") != 0 and self.get(MAGIC_AT, "I") == MAGIC)

    def found(self, place: str) -> bool:
        n = self.number[place]
        return bool(self.get(FOUND + n // 8, "B") >> (n % 8) & 1)

    def set_found(self, place: str) -> None:
        n, x = self.number[place], self.called.get(place, "")
        self.on(FOUND + n // 8, 1 << (n % 8))
        if x in BITS and not self.shared:
            self.set_event(BITS[x])
        if x.endswith("Heart Container"):
            self.on(WORKING + MARKS, HEART_TAKEN)

    def received(self) -> Optional[int]:
        return self.get(COUNT, "I") if self.playing() else None

    def set_received(self, n: int) -> None:
        self.put(COUNT, "I", n)

    def set_up(self) -> None:
        """A new file."""
        world = self.session.world
        self.core.mem_put(SPARE, bytes(0x50))
        self.put(MAGIC_AT, "I", MAGIC)
        self.set_note()
        if self.shared:
            return
        for e in START_EVENTS.split() + (SKIP_EVENTS.split() if world.settings.get("rematches") == "skip" else []):
            self.set_event(int(e, 16))
        self.put(EVENTS + 0xBF, "B", 1)                 # the pig that's grown
        self.on(TEMP_EVENTS + 3, 0x10)
        for base, at, bits in START_WORDS:
            self.on(base + at, bits, "I")
        for n in range(3, 8):
            self.on(MEMORY + 0x24 * n + MARKS, 0x20)    # no scenes before the big fights
        self.core.mem_put(S + 0x94, b"\xff\xff")
        for at in (0x69, 0x6A, 0x6F, 0x70):             # arrows and bombs, and the most of them
            self.put(S + at, "B", 30)
        for item in (SAIL, BATON, REQUIEM, CHARM):
            self.call(EXEC, item)
        for name in world.start:
            self.have(self.thing(name))
        self.core.mem_put(S + 0x30, b"sea\0\0\0\0\0")
        self.core.mem_put(S + 0x38, bytes((44, 0)))

    # ── things ──
    def message(self, *lines: bytes) -> bytes:
        return b"\x1a\x05\0\0\x01" + b"\n".join(lines) + b"\x1a\x05\0\0\x02\0"

    def got(self, what: bytes) -> bytes:
        return self.message(b"You got " + RED + what + WHITE + b"!")

    def has(self, row: int) -> bool:
        """One of the things that come in steps."""
        if row in (0x38, 0x39, 0x3A, 0x3E):
            return bool(self.get(S + 0xB4, "B") >> (0x38, 0x39, 0x3A, 0x3E).index(row) & 1)
        if row in (0x3B, 0x3C):
            return bool(self.get(S + 0xB5, "B") >> (row - 0x3B) & 1)
        if row in (0x27, 0x35, 0x36):
            return bool(self.get(S + 0x51 + 12, "B") >> (0x27, 0x35, 0x36).index(row) & 1)
        if row in (0x23, 0x26):
            return bool(self.get(S + 0x51 + 8, "B") >> (0x23, 0x26).index(row) & 1)
        if row in (0xAB, 0xAC):
            return self.get(S + 0x12, "B") > row - 0xAB
        return False

    def thing(self, name: str) -> Thing:
        item = ITEMS[name]
        if item.rows:
            row = next((r for r in item.rows if not self.has(r)), item.rows[-1])
            return Thing(row, row)
        return getattr(self, "word_" + item.word)(item)

    def more(self, at: int, count: int, first: int) -> Thing:
        step = 0 if self.get(S + at, "B") < 60 else 1

        def give() -> None:
            self.put(S + at, "B", (60, 99)[step])
            self.put(S + count, "B", (60, 99)[step])
        return Thing(first + step, None, None, give)

    def word_bag(self, item: Item) -> Thing:
        return self.more(0x70, 0x6A, 0xAD)

    def word_quiver(self, item: Item) -> Thing:
        return self.more(0x6F, 0x69, 0xAF)

    def word_magic(self, item: Item) -> Thing:
        def give() -> None:
            most = min(self.get(S + 0x13, "B") + 16, 32)
            self.put(S + 0x13, "B", most)
            self.put(S + 0x14, "B", most)
        return Thing(item.args[0], None, self.got(b"more magic power"), give)

    def word_bombs(self, item: Item) -> Thing:
        return Thing(item.args[0], item.args[0])

    word_pearl = word_letter = word_bombs

    def got_for(self, item: Item, a: bytes, what: bytes) -> bytes:
        return self.message(b"You got " + a + RED + what + WHITE + b" for", GREEN + plain(item.dungeon) + WHITE + b"!")

    def memory(self, dungeon: int) -> int:
        """Where the game keeps what's been done in a dungeon."""
        fn = self.get(self.get(STAGE_DATA, "I") + 0xB0, "I")
        info = self.call(fn, STAGE_DATA) if self.real(fn) else 0
        here = self.get(info + 9, "B") >> 1 if self.real(info) else -1
        return WORKING if here == dungeon + 2 else MEMORY + 0x24 * (dungeon + 2)

    def marks(self, item: Item, bit: int) -> Callable[[], None]:
        return lambda: self.on(self.memory(item.args[1]) + MARKS, bit)

    def word_dungeon_map(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got_for(item, b"the ", b"Dungeon Map"), self.marks(item, 1))

    def word_compass(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got_for(item, b"the ", b"Compass"), self.marks(item, 2))

    def word_big_key(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got_for(item, b"the ", b"Big Key"), self.marks(item, 4))

    def word_small_key(self, item: Item) -> Thing:
        def give() -> None:
            at = self.memory(item.args[1]) + KEYS
            self.put(at, "B", min(self.get(at, "B") + 1, 9))
        return Thing(item.args[0], None, self.got_for(item, b"a ", b"Small Key"), give)

    def came(self, name: str, sender: str) -> Thing:
        """Something for this world, found in another."""
        t = self.thing(name)
        t.text = self.message(RED + plain(name) + WHITE, b"came from " + GREEN + plain(sender, 24) + WHITE + b"!")
        t.news = f"{name} came from {sender}"
        return t

    def look(self, name: str, kind: str) -> int:
        """What something of another world's looks like. The same name's the same thing, whichever game it's from."""
        item = ITEMS.get(ALIKE.get(name, name))
        if item:
            return number_of(item)
        low = name.lower()
        for end, look in (("small key", 0x15), ("big key", 0x4E), ("boss key", 0x4E), ("compass", 0x4D), ("map", 0x4C)):
            if low.endswith(end):
                return look
        return 0x50 if name.startswith("Bottle") else OTHER[kind]

    def others(self, name: str, kind: str, owner: str, game: str) -> Thing:
        """Something of another world's, found here."""
        return Thing(self.look(name, kind), None, self.message(b"You found " + RED + plain(name, 24) + WHITE,
                                                               b"for " + GREEN + plain(owner) + WHITE + b"!"))

    def take(self, item: int) -> None:
        """One of the game's own things is Link's."""
        if item == 0x08:                # the game takes it for the one a boss leaves
            at = WORKING + MARKS
            was = self.get(at, "B")
            self.call(EXEC, item)
            self.put(at, "B", self.get(at, "B") & ~HEART_TAKEN | was & HEART_TAKEN)
            return
        self.call(EXEC, item)
        if 0x61 <= item <= 0x68:
            if self.get(S + 0xBE, "B") == 0xFF:
                self.set_event(0x3D04)
        elif self.shared:
            return
        elif item == 0xAA:
            self.set_event(0x6901)
        elif item in PEARLS:            # and set in its place already
            self.set_event(PEARLS[item])
            if self.get(S + 0xBF, "B") & 7 == 7:
                self.set_event(0x1E40)
                self.set_event(0x2E80)
        elif 0xC2 <= item <= 0xFE:
            n = 0xFF - item
            self.call(OPEN_CHART, CHART_BOOK, n - 1)
            if n <= 8:
                self.call(SOLVE_CHART, CHART_BOOK, n - 1)

    def have(self, t: Thing) -> None:
        if t.give:
            t.give()
        if t.item is not None:
            self.take(t.item)
        t.done()

    # ── what's at a place ──
    def at(self, place: str) -> Thing:
        return self.session.at(place) or self.thing(self.original[place])

    def gift(self, place: Optional[str]) -> Optional[Thing]:
        """What the player gets at a place. None: whatever the game gives."""
        if place is None:
            return None
        if place not in self.session.world.places:
            if self.shared:
                return None
            item = ITEMS[self.original[place]]          # it's the original's, but it can come in steps
            if len(item.rows) < 2 and item.word not in ("bag", "quiver", "magic"):
                return None
        if self.found(place):
            return None if self.shared else Thing(AGAIN, AGAIN)
        t = self.at(place)
        had = t.done
        if self.session.taken(place):
            t = Thing(AGAIN, AGAIN)

        def done() -> None:
            self.set_found(place)
            had()
        t.done = done
        return t

    def owe(self, place: str) -> None:
        """Found, and to be had as soon as Link's hands are free."""
        if self.found(place):
            return
        if self.session.taken(place):
            self.set_found(place)
            self.session.had(place)
            return
        for i in range(OWED_MOST):
            if not self.get(OWED + 2 * i, "H"):
                self.set_found(place)
                self.put(OWED + 2 * i, "H", self.number[place] + 1)
                return

    def owed(self) -> Optional[Thing]:
        for i in range(OWED_MOST):
            n = self.get(OWED + 2 * i, "H")
            if 0 < n <= len(self.order):
                t = self.at(self.order[n - 1])
                had = t.done

                def done(at: int = OWED + 2 * i, had: Callable[[], None] = had) -> None:
                    self.put(at, "H", 0)
                    had()
                t.done = done
                return t
        return None

    def first(self, match: Tuple[Any, ...]) -> Optional[str]:
        names = [p for p in self.places.get(match, ()) if p in self.number]
        return next((p for p in names if not self.found(p)), names[-1] if names else None)

    def place_of(self, actor: int, item: int, room: int) -> Optional[str]:
        proc = self.get(actor + PROC, "h") if self.real(actor) else 0
        stage = self.stage()
        if proc == P_CHEST:
            flag = self.get(actor + PARAMS, "I") >> 7 & 0x1F
            if stage == "sea":
                where = self.get(actor + ACTOR_ROOM, "b")
                return self.first(("s", where, flag)) or self.first(("s", where, flag, item))
            if stage not in STAGES:
                return None
            n = STAGES.index(stage)
            if n in (0xF, 0x10):
                n = 0xE
            n, flag = {(0x14, 4): (0x14, 5), (0x1A, 0x16): (0x1A, 0x15), (0x1A, 0x17): (0x1A, 0x15),
                       (0x1B, 0x12): (0x1A, 0x15), (0x1C, 0x12): (0x1A, 0x15)}.get((n, flag), (n, flag))
            return self.first(("c", n, flag))
        if proc == P_SUNKEN:
            kind = self.get(actor + PARAMS, "I") >> 8 & 0xFF
            return self.first(({2: "w", 1: "o"}.get(kind, ""), room))
        if proc == P_LETTER:
            place = self.named.get(MAIL.get(self.mail or 0, ""))
            if place and not self.found(place):
                return place
            return next((p for p in (self.named.get(x) for x in MAIL.values()) if p and not self.found(p)
                         and number_of(ITEMS[self.original[p]]) == item), None)
        mine = actor == self.get(LINK, "I")
        where = self.get(STAGE + 0xA, "b")
        for place, _, tokens, number in self.special:
            if number != item or self.found(place):
                continue
            for token in tokens:
                if token[0] == "p":
                    want = int(token[1:], 16)
                    if proc != want and not (mine and self.find(want, PROC, "h")):
                        break
                elif token[0] == "n":
                    if proc != 0x177 or self.get(actor + 0x791, "B") != int(token[1:], 16):
                        break
                else:
                    name, _, number_ = token[1:].partition(":")
                    if name != stage or number_ and int(number_) not in (where, self.get(ROOM, "B")):
                        break
            else:
                return place
        return None

    # ── what's being held up: (kind, which place, what it looks like, the actor, what the game had there) ──
    def note(self) -> Tuple[int, int, int, int, int]:
        return struct.unpack(">5I", self.core.mem_get(NOTE, 20))

    def set_note(self, kind: int = NONE, n: int = 0, look: int = 0, process: int = 0, was: int = 0) -> None:
        self.core.mem_put(NOTE, struct.pack(">5I", kind, n, look, process, was))

    def coming(self) -> Optional[Thing]:
        kind, n, *_ = self.note()
        if kind == PLACE:
            return self.gift(self.order[n])
        return self.owed() if kind == OWING else self.session.next() if kind == CAME else None

    def drop(self) -> None:
        kind, _, _, process, _ = self.note()
        if kind in (OWING, CAME) and process:
            actor = self.find(process)
            if actor:
                self.on(actor + DEMO_FLAGS, 1)          # it's not had, then
            self.call(DELETE, process)
        self.set_note()

    # ── the game's own steps ──
    def on_present(self) -> bool:
        return False if self.core.reg(5) & 1 else self.made()

    def on_chest(self) -> bool:
        return self.made()

    def made(self) -> bool:
        """Something's about to be held up."""
        item = self.core.reg(4) & 0xFF
        if self.ours or item == 0xFF or not self.playing():
            return False
        self.drop()
        room = self.core.reg(6)
        place = self.place_of(self.core.reg(3) - POS, item, room - (1 << 32) if room >> 31 else room)
        t = self.gift(place)
        if t:
            self.set_note(PLACE, self.number[place], t.look, 0, item)
            self.core.set_reg(4, t.look)
        return False

    def on_exec(self) -> bool:
        """Something's had."""
        if self.ours or not self.playing():
            return False
        item = self.core.reg(3) & 0xFF
        kind, _, look, _, _ = self.note()
        if kind in (PLACE, OWING, CAME) and item == look:
            t = self.coming()
            self.set_note(ENDING if kind != PLACE else NONE)
            if t:
                self.have(t)
            return True
        if self.shared:
            place = self.only.get(item)
            if place in self.session.world.places and not self.found(place):
                self.set_found(place)
                self.session.had(place)
            return False
        if item == 0x08:                # a boss's, which the game remembers was taken
            return False
        self.take(item)
        return True

    def says(self, look: int) -> int:
        """The message for a thing."""
        more = self.get(S, "H") % 4
        return HEART_MORE + more if look == 7 and more else GOT_ITEM + look

    def on_message(self) -> bool:
        if not self.playing():
            return False
        number = self.core.reg(3) & 0xFFFF
        self.saying = None
        self.said = number
        if number in MAIL:
            self.mail = number
        if self.song and number == self.song[0]:
            self.saying, self.song = self.song[1], None
            return False
        kind, _, look, _, was = self.note()
        if kind in (PLACE, OWING, CAME):
            mine = [GOT_ITEM + look]
            if kind == PLACE:
                mine.append(GOT_ITEM + was)
            if 7 in (look, was):
                mine += range(HEART_MORE + 1, HEART_MORE + 4)
            if number in mine:
                t = self.coming()
                if t:
                    self.said = self.says(t.look)
                    self.core.set_reg(3, self.said)
                    self.saying = t.text
                return False
        if number == GOT_ITEM + SPIN and not self.shared:       # Orca's lesson: Link's shown it without there being a thing to take
            place = self.named.get("Orca - Give 10 Knight's Crests")
            t = self.gift(place)
            if t:
                self.saying = t.text or self.got(plain(self.session.item(place)[0]))
                self.have(t)
            else:
                self.take(SPIN)
            return False
        hints = self.session.hints
        if hints:
            who = self.find(self.get(TALKING, "I"))
            if who and self.get(who + PROC, "h") == P_FISHMAN:
                own = self.get(who + ANGLE_X, "H")
                if number == (1 if own in (0, 0xFFFF) else own):
                    text = hints.ask("Fishman %d" % self.get(ROOM, "B"))
                    if text:
                        self.saying = b"\n".join(plain(x, 60) for x in textwrap.wrap(text, WIDE)[:4]) + b"\0"
        return False

    def on_text(self) -> bool:
        if self.saying and self.get(self.core.reg(31) + 0xA, "H") == self.said:
            self.core.mem_put(TEXT_AT, self.saying[:TEXT_MOST - 1] + b"\0")
            self.core.set_reg(3, TEXT_AT)
        return False

    def on_song(self) -> bool:
        if self.ours or self.shared or not self.playing() or not DANCE <= self.core.reg(32) < DANCE_END:
            return False
        no = self.core.reg(4) & 0xFF
        place = self.named.get(SONGS.get(no, ""))
        if not place or place not in self.session.world.places:
            return False
        if self.found(place):
            return True
        t = self.gift(place)
        self.song = SONG_LEARNT + no, t.text or self.got(plain(self.session.item(place)[0]))
        self.have(t)
        return True

    def on_file(self) -> bool:
        """A file's chosen, and the game's about to start."""
        if self.shared:
            if self.get(MAGIC_AT, "I") != MAGIC:
                self.set_up()
            return False
        self.patch(ww_patches.code("dol", 0))
        if self.get(MAGIC_AT, "I") != MAGIC:
            self.set_up()
            self.put(self.core.reg(3) + 0x55F, "B", 0)
        return False

    def on_wipe(self) -> bool:
        self.put(MAGIC_AT, "I", 0)
        self.set_note()
        return False

    def patch(self, changes: List[Tuple[int, bytes]]) -> None:
        for at, data in changes:
            if self.core.mem_get(at, len(data)) != data:
                self.core.mem_put(at, data)

    def on_module(self) -> bool:
        if self.shared:
            return False
        control = self.core.reg(31)
        base, name = self.get(control + 0x10, "I"), self.string(self.get(control + 0x1C, "I"), 32)
        self.patch(ww_patches.code(name, base))
        return False

    def on_leave(self) -> bool:
        """Out of the fortress's tower the way leads back to sea: what's past it comes by the other way."""
        if self.playing() and not self.shared and self.stage() == "M2tower" and self.string(self.core.reg(3), 8) == "M2ganon":
            self.core.mem_put(SEA, b"sea\0")
            for r, v in ((3, SEA), (4, 0), (5, 1)):
                self.core.set_reg(r, v)
        return False

    def on_restart(self) -> bool:
        if self.shared or not self.playing():
            return False
        back = self.core.reg(32)
        for proc, after, where, regs in ((P_MEDLI, 0xDB8, MEDLI, (31, 30)), (P_MAKAR, 0x7D8, MAKAR, (28, 29))):
            base = self.module(proc)
            if not base or back != base + after:
                continue
            spot = where.get(self.get(SPAWN, "h"))
            if not spot:
                spot = (self.get(ROOM, "B"), self.get(LINK_TURN, "H"), *struct.unpack(">3f", self.core.mem_get(LINK_POS, 12)))
            room, turn, *xyz = spot
            self.core.mem_put(self.core.reg(5), struct.pack(">3fHb", *xyz, turn, room))
            signed = (turn - 0x10000 if turn & 0x8000 else turn) & 0xFFFFFFFF
            for r, v in ((6, signed), (7, room), (regs[0], signed), (regs[1], room)):
                self.core.set_reg(r, v)
        return False

    # ── every frame of Link's ──
    def comers(self, link: int) -> None:
        """What's had by getting somewhere."""
        stage = self.stage()
        pos = struct.unpack(">3f", self.core.mem_get(link + POS, 12))
        for where, spot, near, x in ARRIVALS:
            place = self.named.get(x)
            if place and stage == where and not self.found(place) and (
                    spot is None or sum((a - b) ** 2 for a, b in zip(pos, spot)) < near * near):
                self.owe(place)
        place = self.named.get("Master Sword Chamber")
        if place and stage == "kenroom" and self.get(WORKING + 4, "I") & 1 << 5:
            self.owe(place)
        if self.get(OCTO, "H"):
            self.put(OCTO, "H", 0)
            place = self.named.get("Big Octo Great Fairy")
            if place:
                self.owe(place)
        if stage == "sea" and not self.get(SHIP_SET, "B") and self.find(P_SHIP, PROC, "h"):
            self.put(SHIP_SET, "B", 1)
            self.call(SET_SHIP, 0, 44)

    def on_link(self) -> bool:
        if self.ours or not self.playing():
            return False
        link, event = self.core.reg(3), self.get(EVENT, "B")
        self.look_again -= 1
        if self.look_again < 0 and event == 0 and not self.shared:
            self.look_again = EXISTS_EVERY
            self.comers(link)
        if self.stage() == "Siren" and not self.shared:     # the statues keep to the room they were left in
            for a in self.actors():
                if self.get(a + PROC, "h") == P_OS and self.get(ROOM, "B") != self.get(a + ACTOR_ROOM, "B"):
                    self.put(a + 0x1E2, "B", 0xFF)
        kind, _, _, process, _ = self.note()
        if kind in (OWING, CAME, ENDING):
            self.free = 0
            if event == 0:
                if kind == ENDING:
                    self.set_note()
                elif self.find(process):
                    self.call(ORDER, link)
                elif not self.call(CREATING, process):
                    self.set_note()
            elif self.get(link + COMMAND, "H") == 4:
                if kind != ENDING:
                    self.put(PARTNER, "I", process)
                if self.call(END_CHECK, EVENT_MANAGER, DEFAULT_GETITEM):
                    self.on(EVENT_FLAGS, 8, "H")
            elif kind != ENDING:
                self.drop()
            return False
        busy = event != 0 or self.get(NEXT_STAGE + 0xC, "b") or self.get(PLAYER, "I") != self.get(LINK, "I")
        self.free = 0 if busy else self.free + 1
        if kind == PLACE and self.free > REST:
            self.set_note()
            kind = NONE
        if kind == NONE and self.get(STATUS + 4, "I") & SAILING:
            # holding it up would take the sail down
            t = self.session.next() if self.free > SAIL_REST else None
            if t:
                self.free = 0
                self.have(t)
                self.session.news.append(t.news)
        elif kind == NONE and self.free > REST and self.can:
            self.free = 0
            t, kind = self.owed(), OWING
            if not t:
                t, kind = self.session.next(), CAME
            if t:
                room = self.get(link + ACTOR_ROOM, "b") & 0xFFFFFFFF
                made = self.call(CREATE_CHEST, link + POS, t.look, 0xFFFFFFFF, room, 0, 0)
                if made not in (0, 0xFFFFFFFF):
                    self.set_note(kind, 0, t.look, made, t.look)
        return False

    def frame(self) -> None:
        link = self.get(LINK, "I")      # (Link's hands: said as Link moves, and forgotten before the next time)
        self.can = self.real(link) and bool(self.get(link + CAN, "H") & 8)
