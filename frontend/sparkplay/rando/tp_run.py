"""Twilight Princess running with a seed.

Nearly everything the game hands over starts the same way: a chest, a character or something lying
about makes the item Link holds up (the "demo item"), and once its message has been read it goes into
the save. As it's made, it's swapped for what the seed has at that place. What's on its way is
noted in memory the game doesn't use, so that a saved state remembers it too.

What belongs to another world goes into nothing here, and says whose it is. What came from another
world, and what went straight into the save, is made for Link from nowhere as soon as he's free."""

import struct
import textwrap
from typing import Any, Callable, Dict, List, Optional, Tuple

from .n64_run import plain
from .tp_items import ITEMS, Item

S = 0x804061C0                          # the save, as it's played
NOTE, STAGE_AT, TEXT_AT, WHERE_AT = 0x80002E40, 0x80002E50, 0x80002E60, 0x80002FE0      # memory that's ours
TEXT_MOST = 0x180
STAGE, NEXT_STAGE = 0x8040AFC0, 0x8040AFCE
ACTORS = 0x803A35E0

# the game's own
CREATE_PRESENT, CREATE_CHEST, EXEC, ORDER, DELETE, CREATING = (
    0x8001BBE8, 0x8001BC74, 0x80097E8C, 0x8001B9D0, 0x80019CB8, 0x80020EA8)
MESSAGE, MESSAGE_TEXT, FIRST_BIT, SET_SWORD, SET_SHIELD = 0x802A78F4, 0x802A7ACC, 0x80033E60, 0x8021E530, 0x8021E5D4
SHADOW, SHARD, RUPEES_BACK, LINK, SET_STAGE = 0x8003422C, 0x80034270, 0x8011A6FC, 0x800C8700, 0x8002D554
CREATE, EXISTS_EVERY = 0x80019D98, 30
FLOW, FLOW_STARTS, FLOW_SHOWN = 0x8024A784, 0x8024A0D8, 0x8024A354      # where a conversation starts, and who asks that
FORTUNE, FEE, WIDE = 0x1780, 10, 32      # Fanadi: what's said before what she sees; what it takes; letters in a line
CHK_EVENT, CHK_EVENT_TOO = 0x8014CAAC, 0x80155634       # whether an event has happened, by its number
MINES_CLEAR, PILLARS_SPUN = 64, 0x169                   # two of them
LAYER, IS_SWITCH = 0x8002B434, 0x80035360
BOSS_ITEM = 0x8001C0D4                                  # something left behind
BOTTLE = 0x80033494                                     # an empty bottle into a slot for one
MAP_EVENT, PUT_DOWN, REMOVE = 0x8001B7B4, 0x8001CBA0, 0x80019C7C
NEW_FILE = range(0x802590F8, 0x802591C0)            # what starts a new file

# in the save
MAX_LIFE, LIFE, RUPEES, CLOTHES, SWORD, SHIELD, WOLF = 0x00, 0x02, 0x04, 0x13, 0x14, 0x15, 0x1E
TWILIGHTS, FIRST, SHADOWS, SHARDS, POES, NAME = 0x30, 0xCC, 0x109, 0x10A, 0x10C, 0x1B4
MEMORY, EVENTS, SPARE, HERE = 0x1F0, 0x7F0, 0x8F0, 0x958
KEYS, DUNGEON = 0x1C, 0x1D              # in a stage's memory
PARTNER, EVENT, LINK_AT = 0x4F98, 0x4FAD, 0x5DAC
# in an actor
PARAMS, COMMAND, HOME_ANGLE, POS = 0xB0, 0xF8, 0x4B6, 0x4D0

# the spare words: places found, items come in, "this file's ours", and what's owed (halves of words)
FOUND, COUNT, MAGIC_AT, OWED, OWED_MOST = 0, 15, 16, 17, 6
MAGIC = 0x53504B31

CHESTS, POE, LINK_NAME, LYING = (0xFB, 0xFC), (0x1DA, 0x1E1), 0xFD, (0x218, 0x21B)     # kinds of actors
ARBITER_POE, POE_DOING, POE_SWITCH = 0x1DA, 0x5B4, 0x5BD        # Arbiter's Grounds' own; what it's doing, its switch
REST = 15                               # frames, from being free to being handed something
AGAIN = 0x02                            # a blue rupee: what's had where everything's been had
GOT_ITEM = 0x65                         # the first message for getting an item

NONE, PLACE, OWING, CAME = range(4)     # what's on its way, and from where

# the game's stages, and the part of the save each has its chests and switches in
STAGES = """
D_MN01:12 D_MN01A:12 D_MN01B:12 D_MN04:11 D_MN04A:11 D_MN04B:11 D_MN05:10 D_MN05A:10 D_MN05B:10 D_MN06:15
D_MN06A:15 D_MN06B:15 D_MN07:16 D_MN07A:16 D_MN07B:16 D_MN08:17 D_MN08A:17 D_MN08B:17 D_MN08C:17 D_MN08D:17
D_MN09:18 D_MN09A:18 D_MN09B:18 D_MN09C:18 D_MN10:13 D_MN10A:13 D_MN10B:13 D_MN11:14 D_MN11A:14 D_MN11B:14
D_SB00:19 D_SB01:19 D_SB02:19 D_SB03:1a D_SB04:1a D_SB05:1b D_SB06:1b D_SB07:1b D_SB08:1b D_SB09:1b D_SB10:02
F_SP00:00 F_SP102:06 F_SP103:00 F_SP104:00 F_SP108:02 F_SP109:03 F_SP110:03 F_SP111:03 F_SP112:04 F_SP113:04
F_SP114:08 F_SP115:04 F_SP116:09 F_SP117:07 F_SP118:0a F_SP121:06 F_SP122:06 F_SP123:06 F_SP124:0a F_SP125:0a
F_SP126:04 F_SP127:0b F_SP128:03 F_SP200:06 R_SP01:00 R_SP107:01 R_SP108:02 R_SP109:03 R_SP110:03 R_SP116:09
R_SP127:0b R_SP128:03 R_SP160:09 R_SP161:09 R_SP209:03 R_SP300:18 R_SP301:01 S_MV000:1f"""
_STAGES = [s.split(":") for s in STAGES.split()]
INDEX = {name: n for n, (name, _) in enumerate(_STAGES)}
REGION = {name: int(r, 16) for name, r in _STAGES}

GROVE, FISHING_HOLE = INDEX["F_SP117"], INDEX["F_SP127"]
MASTER_SWORD, CAMP_KEY = 0x29, 0xFC
PEDESTAL = (("g", GROVE, MASTER_SWORD), ("x", "Sacred Grove Pedestal Shadow Crystal"))
ARBITERS = ("r", 1, 0)
ARBITERS_DONE, CRYSTAL, ROD_MENDED, CASTLE_OPEN, MIRROR_MENDED = (
    (0x54, 0x20), (0x0D, 0x04), (0x25, 0x80), (0x42, 0x08), (0x2B, 0x08))   # events: byte, bit
CANNON_BROUGHT, CANNON_MENDED, SKY_BOOK = (0x31, 0x20), (0x3B, 0x08), 0xEB
CAT_HOME, TEMPLE_DONE, SNOWPEAK_DONE = (0x10, 0x01), (0x20, 0x04), (0x20, 0x08)
IMPAZ_HOME = 0x61                            # a switch, in the Hidden Village's part of the save
MIRROR_SCENE = 0xFFFFFF0A    # what starts it, by its parameters
MINES, LAST_SHARD = 3, 0xFB
YETA, MAP_GIVEN = 501, (0x0B, 0x10)
# Snowpeak Ruins: the pumpkin, the cheese, the map and the boss's key, and the switches of the lobby's doors
SOUP = ((0xF4, 0x12), (0xF5, 0x13), (MAP_GIVEN, 0x5D), ("boss key", 0x5D))
CHARM_GIVEN, MEMORY_BACK, CAMP_BURNT, STATUE_BACK = (0x22, 0x80), (0x23, 0x20), (0x0B, 0x40), (0x22, 0x04)
BAGS = 0x9C + 15                             # the three bomb bags' slots in the save
AURU, MEMO_READ = 0x29B, (0x26, 0x80)
PEDESTAL_SWORD, JOVANI_POE, JOVANI_SWITCH = 0x184, 0x1E1, 0x7C
JOVANI_CAT = (0x38, 0x40)               # his cat's itself again
JOVANI_FIRST, JOVANI_LAST = "Jovani 20 Poe Soul Reward", "Jovani 60 Poe Soul Reward"
RENADO = 0x250
PULLED = (0x39, 0x40)          # an event of the game's that it doesn't use: 0x1D1
# who'd have been gone by now: stage, room, kind of actor, its parameters, where, and the place they're for
COMERS = (
    ("F_SP103", 0, 0x10D, 0xFFFFF102, (1259.1, 1165.0, -1239.4), (0, 0xCCCD, 0), "Ordon Cat Rescue"),
    ("R_SP01", 5, 0x1AC, 0x00001883, (20.0, 10.0, -60.0), (0, 0x093E, 0), "Ordon Sword"),
    ("F_SP115", 0, AURU, 0x00001D01, (-116486.9, -13860.0, 58533.0), (0, 0xCCCD, 0), "Auru Gift To Fyer"),
    # (its own event's one the game never looks at; the usual one's behind Link)
    ("F_SP117", 1, PEDESTAL_SWORD, 0x000201D1, (0.0, 1700.0, -5435.0), (0, 0, 0), "Sacred Grove Pedestal Master Sword"),
    ("R_SP160", 5, JOVANI_POE, 0xFF030000 | JOVANI_SWITCH << 8, (4531.2, -30.0, 2632.0), (0, 0, 0), "Jovani House Poe"),
    # (Ilia remembering can come first in a seed, and he'd leave with that)
    ("R_SP109", 0, RENADO, 0x00FFFF06, (-100.0, 0.0, 400.0), (30, 0x8E39, 0), "Renado's Letter"),
)
# what's had straight from where it was left
LEFT = (("F_SP116", 0x21),)
# who gives something away: stage, their conversations, what must have happened (an event) or been had (an item), the
# place, the step of the game's own talk that it starts from (None: where it would have), and whether they hand it over
# themselves then
GIVERS = (
    ("R_SP01", (10, 79, 82), CAT_HOME, "Ordon Cat Rescue", 1736, True),
    ("R_SP01", (14,), None, "Uli Cradle Delivery", 392, False),
    ("R_SP109", (30,), TEMPLE_DONE, "Renado's Letter", 438, False),
    ("R_SP116", (1071,), 0x80, "Telma Invoice", 330, False),
    ("F_SP111", (52,), 0x91, "Gift From Ralis", 796, False),
    ("R_SP109", (32, 61), 0x83, "Ilia Memory Reward", None, False),
    ("F_SP128", (1,), MEMORY_BACK, "Ilia Charm", None, False),
    ("R_SP128", (2,), 0x82, "Ilia Charm", 58, False),
    ("F_SP115", (29,), None, "Auru Gift To Fyer", 443, False),
)
# what's had just by coming somewhere: stage, where (and how near; None: anywhere), what must have happened or been had, the place
ARRIVALS = (
    ("R_SP209", None, 0xE9, "Shad Dominion Rod"),
    ("R_SP209", None, 0xEA, "Shad Dominion Rod"),
    ("F_SP111", (21452.0, 525.0, -50.0, 400.0), None, "Rutelas Blessing"),
    ("F_SP111", (21100.0, 500.0, -50.0, 500.0), [SNOWPEAK_DONE, 0x91], "Gift From Ralis"),
    ("F_SP118", None, CAMP_BURNT, "Bulblin Guard Key"),
    ("F_SP118", None, (0x20, 0x10), "Bulblin Guard Key"),
    ("D_MN11", (294.0, 0.0, -337.0, 400.0), "boss key", "Snowpeak Ruins Mansion Map"),     # Yeta's gone by then
)
# what else a place being had makes so
THEN = {"Wooden Statue": STATUE_BACK, "Ilia Memory Reward": MEMORY_BACK, "Ilia Charm": CHARM_GIVEN}
CORO = (101, 102, 105, 109, 121, 123)
SWORDS = (0x49, 0x29, 0x28, 0x3F)       # the best first

# items the game has no model for, or not a right one: what they look like
LOOKS = {0x29: 0x28, 0x49: 0x28, 0x84: 0x83, 0xA5: 0x32}
# what another game's item looks like, when nothing here has its name
ALIKE = {"Hookshot": "Clawshot", "Bombs": "Bomb Bag", "Kokiri Sword": "Sword", "Razor Sword": "Sword",
         "Gilded Sword": "Sword", "Biggoron's Sword": "Sword", "Great Fairy's Sword": "Sword",
         "Deku Shield": "Wooden Shield", "Mirror Shield": "Hylian Shield", "Zora Tunic": "Zora Armor",
         "Goron Tunic": "Magic Armor", "Huge Rupee": "Silver Rupee", "Gold Rupee": "Orange Rupee"}
OTHER = {"key": 0x60, "good": 0x21, "junk": 0x01}

WHITE, RED, GREEN = (b"\x1a\x06\xff\0\0" + bytes([n]) for n in (0, 1, 2))

# A new file, as it starts: the prologue, the three twilights and what follows them are behind Link.
# Events are byte:bits; the stages' are their part of the save, and the bits in it.
START_EVENTS = """
03:82 06:29 0F:40 12:08 14:10 0A:2F 0F:68 40:88 41:18 07:A0 20:20 2C:10 1B:38 1C:20 5F:20 60:01 38:80 22:08
3B:40 2F:80 1C:10 39:02 10:02 0B:20 43:08 46:10 0C:10
04:04 45:10 4A:60 16:01 15:80
05:7F 06:10 0C:08
07:08 06:04
08:84 0C:02 0A:10
0C:01 1E:08
01:40 03:90 06:C0 07:02 15:01 20:01 5E:10 1D:40 22:01 23:10 28:40 37:04 38:06 3A:01 40:02 42:05 45:08 4A:10
3E:02 59:40 5D:40 25:02"""
FOREST_EVENTS = "06:02 0C:40 5E:10"         # the forest's open
START_STAGES = """
0: 57 7E 6B 44 46 68 A0 BA 61 62 60 4A 4C 4E 53 54 55 56 68 6E 75 7C 7D B8
1: 42 43 51 57 5A 5B 5C 7B
2: 46 47 98 63 48 60 61 7D 4E 62 95 BF BE 74 77 7C
3: 14 1A 1B 67 64 5E 1E BD B9 B3 97 A3 A4 42 A7 9A 99 49 83 8C
4: 7F 51 58 5F 67 6B 72 91 B0
6: 58 4C 7E 83 68 7C 72 40 4F B3 B4 B6 B7
7: 58 42 44 43
8: 45 5E 5F
9: 76 7F 7E 50 55 7D
A: 99 7F 53
10: 49 41 42 47 56 57 72 76 7C 7D 7E 85 83 B6
11: 43 44 45 46 47 4A 68 72 73 7A 80 81 84 85 88 8A 8B 8C BC BD BE BF
12: 46 7E 7F A5 A6 A7 AA B4
13: 5A 73 94 9C 9A
14: 83 A1 A7 AA AC AE B2 B4
15: 40 41 4A 4B 4C 4D 90 91 94 95 96 54
16: 64 65 66 67 6E
17: 94 64 4D 66 6F 70 72 78 79 95 9E B3
18: 4B 4F 8C 8D 77 82 99 A4 B7 B8"""
START_AT = ("F_SP103", 1, 1)                # in front of Link's house: stage, point, room


def matches() -> Dict[Tuple, List[str]]:
    """Which places the game's own gifts are at. More than one: the first that hasn't been had."""
    from .engine import settings_of
    from .tp import map_of
    out: Dict[Tuple, List[str]] = {}
    for p in map_of(settings_of("tp", None)).places.values():
        out.setdefault(p.match, []).append(p.name)
    return out


class Thing:
    """Something on its way into Link's hands. With an item, the game's own way of having that; else give
    is all that happens."""

    def __init__(self, look: int, item: Optional[int] = None, text: Optional[bytes] = None,
                 give: Optional[Callable[[], None]] = None):
        self.look, self.item, self.text, self.give = LOOKS.get(look, look), item, text, give
        self.done: Callable[[], None] = lambda: None    # what to do once it's had


class Run:
    def __init__(self, core, session, places: Dict[Tuple, List[str]]):
        self.core, self.session, self.places = core, session, places
        self.order = list(session.world.places)         # the places, as the save counts them
        self.number = {p: n for n, p in enumerate(self.order)}
        self.settings = session.world.settings
        self.shared = session.seed.original     # not randomized: what it's about is who gets to a place first
        self.ours = False                   # the game's doing something because we've asked it to
        self.free = 0                       # frames Link has been free
        self.look_again = 0                 # frames until there's a look at who should be here
        self.poe = 0                        # a Poe whose soul the game has yet to count
        self.saying: Optional[bytes] = None
        self.said = 0                       # the last message
        for at, fn in ((CREATE_PRESENT, self.on_create), (CREATE_CHEST, self.on_create_chest), (EXEC, self.on_exec),
                       (MESSAGE, self.on_message), (MESSAGE_TEXT, self.on_text), (SHADOW, self.on_shadow),
                       (SHARD, self.on_shard), (RUPEES_BACK, self.on_rupees), (FIRST_BIT, self.on_first_bit),
                       (SET_SWORD, self.on_sword), (SET_STAGE, self.on_set_stage), (LINK, self.on_link), (FLOW, self.on_flow),
                       (CHK_EVENT, self.on_chk_event), (LAYER, self.on_layer),
                       (MAP_EVENT, self.on_map_event), (BOSS_ITEM, self.on_left), (BOTTLE, self.on_bottle),
                       (CHK_EVENT_TOO, self.on_chk_event)):
            core.hook(at, fn)

    # ── the game's memory ──
    def get(self, a: int, f: str) -> Any:
        return struct.unpack(">" + f, self.core.mem_get(a, struct.calcsize(">" + f)))[0]

    def put(self, a: int, f: str, v: Any) -> None:
        self.core.mem_put(a, struct.pack(">" + f, v))

    def save(self, at: int, f: str) -> Any:
        return self.get(S + at, f)

    def set_save(self, at: int, f: str, v: Any) -> None:
        self.put(S + at, f, v)

    def on(self, at: int, bits: int) -> None:
        """Bits of a byte of the save."""
        v = self.save(at, "B")
        if v & bits != bits:
            self.set_save(at, "B", v | bits)

    def event(self, e: Tuple[int, int]) -> bool:
        return bool(self.save(EVENTS + e[0], "B") & e[1])

    def set_event(self, e: Tuple[int, int]) -> None:
        self.on(EVENTS + e[0], e[1])

    def had_item(self, item: int) -> bool:
        return bool(self.save(FIRST + item // 32 * 4, "I") >> item % 32 & 1)

    def set_had(self, item: int) -> None:
        at = FIRST + item // 32 * 4
        self.set_save(at, "I", self.save(at, "I") | 1 << item % 32)

    def stage(self) -> str:
        return self.core.mem_get(STAGE, 8).split(b"\0")[0].decode("ascii", "replace")

    def memory(self, region: int) -> int:
        """Where a part of the game's chests, switches and keys are: for the one Link's in, not in the save yet."""
        return HERE if REGION.get(self.stage()) == region else MEMORY + region * 0x20

    def switch(self, n: int) -> None:
        """One of the switches of the part of the game Link's in."""
        self.on(HERE + 8 + (n >> 5) * 4 + 3 - (n >> 3 & 3), 1 << (n & 7))

    def playing(self) -> bool:
        return self.save(LINK_AT, "I") != 0 and self.save(NAME, "B") != 0 and self.word(MAGIC_AT) == MAGIC

    def word(self, n: int) -> int:
        """One of the save's words that the game doesn't use."""
        return self.save(SPARE + n * 4, "I")

    def set_word(self, n: int, v: int) -> None:
        self.set_save(SPARE + n * 4, "I", v)

    def found(self, place: str) -> bool:
        n = self.number.get(place)
        return n is not None and bool(self.word(FOUND + n // 32) >> n % 32 & 1)

    def set_found(self, place: str) -> None:
        n = self.number[place]
        self.set_word(FOUND + n // 32, self.word(FOUND + n // 32) | 1 << n % 32)
        if place in THEN and not self.shared:
            self.set_event(THEN[place])

    def received(self) -> Optional[int]:
        """How many items from other worlds this file has had; None while no file is being played."""
        return self.word(COUNT) if self.playing() else None

    def set_received(self, n: int) -> None:
        self.set_word(COUNT, n)

    # ── what's handed over ──
    def message(self, *lines: bytes) -> bytes:
        return b"\x1a\x05\0\0\x01" + b"\n".join(lines) + b"\x1a\x05\0\0\x02\0"

    def got(self, what: bytes, colour: bytes = RED) -> bytes:
        return self.message(b"You got " + colour + what + WHITE + b"!")

    def thing(self, name: str) -> Thing:
        """One of this game's items, for this game."""
        item = ITEMS[name]
        if item.rows:
            row = next((r for r in item.rows if not self.had_item(r)), item.rows[-1])
            return Thing(row, row)
        return getattr(self, "word_" + item.word)(item)

    def word_rod(self, item: Item) -> Thing:
        if not self.had_item(item.args[0]):
            return Thing(item.args[0], item.args[0])
        return Thing(item.args[1], None, self.message(b"The " + RED + b"Dominion Rod" + WHITE + b" has its", b"power back!"),
                     lambda: self.set_event(ROD_MENDED))

    def word_bag(self, item: Item) -> Thing:
        return Thing(item.args[0], item.args[0])

    def add_key(self, region: int) -> None:
        at = self.memory(region) + KEYS
        self.set_save(at, "B", min(self.save(at, "B") + 1, 99))

    def word_gate(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got(plain(item.name)), lambda: self.add_key(2))

    def word_camp(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got(plain(item.name)), lambda: self.set_had(CAMP_KEY))

    def word_crystal(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.message(b"You got the " + RED + plain(item.name) + WHITE + b"!",
                                                      b"Midna can turn you into a wolf now."),
                     lambda: self.set_event(CRYSTAL))

    def collect(self, item: Item, at: int, most: int) -> Thing:
        def give() -> None:
            v = self.save(at, "B")
            n = next((n for n in range(most) if not v >> n & 1), None)
            if n is not None:
                self.on(at, 1 << n)
        n = bin(self.save(at, "B") & (1 << most) - 1).count("1")
        return Thing(item.args[0], None, self.message(b"You got a " + RED + plain(item.name) + WHITE + b"!",
                                                      b"You have %d of %d." % (min(n + 1, most), most)), give)

    def word_shadow(self, item: Item) -> Thing:
        return self.collect(item, SHADOWS, 3)

    def word_shard(self, item: Item) -> Thing:
        return self.collect(item, SHARDS, 4)

    def word_poe(self, item: Item) -> Thing:
        def give() -> None:
            n = min(self.save(POES, "B") + 1, 60)
            self.set_save(POES, "B", n)
            if n >= 20:
                self.set_event(JOVANI_CAT)
        n = self.save(POES, "B")
        return Thing(item.args[0], None, self.message(b"You got a " + RED + b"Poe Soul" + WHITE + b"!", b"That makes %d." % (n + 1)), give)

    def word_heart(self, item: Item) -> Thing:
        def give() -> None:
            life = min(self.save(MAX_LIFE, "H") + 5, 100)
            self.set_save(MAX_LIFE, "H", life)
            self.set_save(LIFE, "H", life // 5 * 4)
        return Thing(item.args[0], None, self.got(plain(item.name)), give)

    def got_for(self, item: Item, a: bytes, what: bytes) -> bytes:
        """A dungeon's own: a key, its map or compass."""
        return self.message(b"You got " + a + RED + what + WHITE + b" for", GREEN + plain(item.dungeon) + WHITE + b"!")

    def word_small_key(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got_for(item, b"a ", b"Small Key"), lambda: self.add_key(0x10 + item.args[1]))

    def has_of(self, item: Item, bit: int) -> Callable[[], None]:
        return lambda: self.on(self.memory(0x10 + item.args[1]) + DUNGEON, bit)

    def word_map(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got_for(item, b"the ", b"Map"), self.has_of(item, 1))

    def word_compass(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got_for(item, b"the ", b"Compass"), self.has_of(item, 2))

    def word_boss_key(self, item: Item) -> Thing:
        return Thing(item.args[0], None, self.got_for(item, b"the ", b"Boss Key"), self.has_of(item, 4))

    def word_key_shard(self, item: Item) -> Thing:
        """Three of them make the Goron Mines' boss key."""
        first = item.args[0]
        n = sum(self.had_item(first + i) for i in range(3))

        def give() -> None:
            self.set_had(next((first + i for i in range(3) if not self.had_item(first + i)), first))
            if all(self.had_item(first + i) for i in range(3)):
                self.has_of(item, 4)()
        return Thing(first + min(n, 2), None, self.message(b"You got a " + RED + b"Key Shard" + WHITE + b" for",
                                                           GREEN + plain(item.dungeon) + WHITE + b"!",
                                                           b"You have %d of 3." % min(n + 1, 3)), give)

    def came(self, name: str, sender: str) -> Thing:
        """Something for this world, found in another."""
        t = self.thing(name)
        t.text = self.message(RED + plain(name) + WHITE, b"came from " + GREEN + plain(sender, 24) + WHITE + b"!")
        return t

    def look(self, name: str, kind: str) -> int:
        """What something of another world's looks like. The same name's the same thing, whichever game it's from."""
        item = ITEMS.get(ALIKE.get(name, name))
        if not item:
            for word in ("small_key", "boss_key", "compass", "map"):
                if name.lower().endswith(word.replace("_", " ")):
                    item = next(i for i in ITEMS.values() if i.word == word)
        if not item:
            return OTHER["key" if name.startswith("Bottle") else kind]
        return item.rows[0] if item.rows else item.args[0]

    def others(self, name: str, kind: str, owner: str, game: str) -> Thing:
        """Something of another world's, found here."""
        return Thing(self.look(name, kind), None, self.message(b"You found " + RED + plain(name, 24) + WHITE,
                                                               b"for " + GREEN + plain(owner) + WHITE + b"!"))

    def gift(self, place: Optional[str]) -> Optional[Thing]:
        """What's at a place, for handing over. None: what the game has there."""
        if place not in self.number:
            return None
        if self.found(place):
            return None if self.shared else Thing(AGAIN, AGAIN)
        t = Thing(AGAIN, AGAIN) if self.session.taken(place) else self.session.at(place)

        def done() -> None:
            self.set_found(place)
            self.session.had(place)
        t.done = done
        return t

    def owing(self) -> List[int]:
        """What's owed: places' numbers, and one more."""
        return [self.save(SPARE + OWED * 4 + i * 2, "H") for i in range(OWED_MOST)]

    def owe(self, place: str) -> None:
        if self.found(place):
            return
        self.set_found(place)
        if self.session.taken(place):
            self.session.had(place)
            return
        for i, n in enumerate(self.owing()):
            if not n:
                self.set_save(SPARE + OWED * 4 + i * 2, "H", self.number[place] + 1)
                return

    def owed(self) -> Optional[Thing]:
        if not self.playing():
            return None
        for i, n in enumerate(self.owing()):
            if 0 < n <= len(self.order):
                t = self.session.at(self.order[n - 1])
                had = t.done

                def done() -> None:
                    self.set_save(SPARE + OWED * 4 + i * 2, "H", 0)
                    had()
                t.done = done
                return t
        return None

    # ── what's on its way: kind, which place, its looks, and the process that is it ──
    def note(self) -> Tuple[int, int, int, int]:
        return struct.unpack(">IIII", self.core.mem_get(NOTE, 16))

    def set_note(self, kind: int = NONE, n: int = 0, look: int = 0, process: int = 0) -> None:
        self.core.mem_put(NOTE, struct.pack(">IIII", kind, n, look, process))

    def coming(self) -> Optional[Thing]:
        kind, n, _, _ = self.note()
        if kind == PLACE:
            return self.gift(self.order[n]) if n < len(self.order) else None
        if kind == OWING:
            return self.owed()
        return self.session.next() if kind == CAME else None

    def drop(self) -> None:
        """What was on its way from nowhere isn't any more: something else is."""
        kind, _, _, process = self.note()
        if kind in (OWING, CAME) and process:
            self.call(DELETE, process)
        self.set_note()

    def call(self, at: int, *args: int) -> int:
        was, self.ours = self.ours, True
        try:
            return self.core.call(at, *args)
        finally:
            self.ours = was

    # ── where things are ──
    def first(self, match: Tuple) -> Optional[str]:
        names = self.places.get(match)
        return next((p for p in names if not self.found(p)), names[-1]) if names else None

    def place_of(self, actor: int, item: int, how: int) -> Optional[str]:
        """The place something's being handed over at."""
        stage = INDEX.get(self.stage())
        if stage is None:
            return None
        who, params = self.get(actor + 8, "h"), self.get(actor + PARAMS, "I")
        if who in CHESTS:
            n = params >> 6 & 0x3F
            return (self.first(("e", stage, params)) or self.first(("c", stage, n))
                    or self.first(("c", stage, n, self.get(actor + HOME_ANGLE, "H") >> 8)))
        if who == ARBITER_POE:                              # (the first one only becomes who it is as it's met)
            return self.first(("p", stage, self.get(actor + POE_SWITCH, "B")))
        if who in POE:
            return self.first(("p", stage, params >> 8 & 0xFF))
        if who == LINK_NAME and how:
            return None                     # he's showing something he has
        if 0xC0 <= item <= 0xD7:
            return self.first(("b", item))
        lying = self.first(("i", stage, params >> 8 & 0xFF)) if who in LYING else None
        return lying or self.first(("g", stage, item))

    # ── hooks ──
    def on_create(self) -> bool:
        return self.made(self.core.reg(5) & 0xFF)

    def on_create_chest(self) -> bool:
        return self.made(0)

    def made(self, how: int) -> bool:
        """Something for Link to hold up is about to be made."""
        item = self.core.reg(4) & 0xFF
        if self.ours or item == 0xFF or not self.playing():
            return False
        actor = self.core.reg(3) - POS
        kind, _, look, _ = self.note()
        if kind == PLACE and item == look and self.get(actor + 8, "h") == LINK_NAME:
            return False                                # (some make it twice: again when Link holds it up)
        self.drop()
        place = self.place_of(actor, item, how)
        t = self.gift(place)
        if t:
            if self.get(actor + 8, "h") == ARBITER_POE:
                self.poe = actor                        # counted later
            elif self.get(actor + 8, "h") in POE:       # counted already
                self.set_save(POES, "B", max(self.save(POES, "B") - 1, 0))
            if item == 0x75 and place == JOVANI_FIRST and self.save(POES, "B") >= 60:
                self.owe(JOVANI_LAST)               # he's cured at once, and never asks for the rest
            if item == 0x22:
                self.on(HERE + DUNGEON, 0x10)           # the boss's heart has been had, whatever it was
            self.set_note(PLACE, self.number[place], t.look)
            self.core.set_reg(4, t.look)
        return False

    def on_left(self) -> bool:
        """Charlo's heart piece comes down, and Link has it in his hands straight away."""
        item = self.core.reg(4) & 0xFF
        if not self.ours and self.playing() and (self.stage(), item) in LEFT:
            self.drop()
            place = self.first(("g", INDEX[self.stage()], item))
            if self.gift(place):
                self.set_note(PLACE, self.number[place], item)
        return False

    def on_bottle(self) -> bool:
        """A bottle on the hook in the Fishing Hole goes straight into the save."""
        if self.ours or not self.playing() or self.stage() != "F_SP127":
            return False
        place = self.first(("g", FISHING_HOLE, 0x60))
        if place not in self.number:
            return False
        self.owe(place)
        return True

    def on_exec(self) -> bool:
        """Into the save."""
        if self.ours or not self.playing():
            return False
        item = self.core.reg(3) & 0xFF
        kind, _, look, _ = self.note()
        if kind and item == look:
            t = self.coming()
            self.set_note()
            if t:
                self.have(t)
            return True
        stage = INDEX.get(self.stage(), -1)
        place = self.first(("i", FISHING_HOLE, 0x80) if (stage, item) == (FISHING_HOLE, 0x21) else ("g", stage, item))
        if (stage, item) == (GROVE, MASTER_SWORD):
            return self.pulled()
        if (stage, item) == (MINES, LAST_SHARD):        # Gor Liggs hands over the whole key too: that's his place
            return True
        if place in self.number and not self.found(place):
            self.owe(place)
            return True
        return False

    def have(self, t: Thing) -> None:
        if t.give:
            t.give()
        if t.item is not None:
            switches, statue = self.save(HERE + 8, "I"), self.save(EVENTS + STATUE_BACK[0], "B")
            self.call(EXEC, t.item)
            if t.item == 0x82:              # the statue would send the wolves that have it away
                self.set_save(EVENTS + STATUE_BACK[0], "B", statue)
            if t.item == 0x3F:              # the wooden sword does something in the room it's found in
                self.set_save(HERE + 8, "I", switches)
            if t.item in (0x2A, 0x2B, 0x2C) and self.save(SHIELD, "B") == 0xFF:
                self.call(SET_SHIELD, t.item, 0)
        t.done()

    def on_message(self) -> bool:
        """A message is about to be said."""
        was, self.said = self.said, self.core.reg(4)
        self.saying = None
        if was == FORTUNE and self.session.hints and self.stage() == "R_SP160":
            self.saying = self.fortune()
            return False
        kind, _, look, _ = self.note()
        if kind and self.core.reg(4) in self.says(look):
            t = self.coming()
            if t and t.text:
                self.saying = t.text[:TEXT_MOST]
            elif t and t.item is not None and t.item != look:
                self.core.set_reg(4, GOT_ITEM + t.item)
        return False

    def fortune(self) -> bytes:
        """What Fanadi sees in the crystal."""
        text, good = self.session.hints.fortune()
        if not good:                        # the money back
            self.set_save(RUPEES, "H", self.save(RUPEES, "H") + FEE)
        return b"\n".join(plain(line, 40) for line in textwrap.wrap(text, WIDE)[:6]) + b"\0"

    @staticmethod
    def says(look: int) -> Tuple[int, ...]:
        """The messages for getting an item."""
        return {0x21: (0x86, 0x9C, 0x9D, 0x9E, 0x9F), 0x23: (0x5C0,), 0x70: (0x6E,), 0xE0: (0x4CF, 0x4D0),
                0x33: (0x151,)}.get(look, ()) + (GOT_ITEM + look, GOT_ITEM + look + 0x5DC)

    def on_text(self) -> bool:
        if self.saying:
            self.core.mem_put(TEXT_AT, self.saying)
            self.put(self.core.reg(31) + 0x18, "I", TEXT_AT)
            self.saying = None
        return False

    def reward(self, match: Tuple) -> bool:
        place = self.first(match)
        if self.ours or place not in self.number:
            return False
        self.owe(place)
        return True

    def on_shadow(self) -> bool:
        return self.core.reg(4) < 3 and self.reward(("r", 0, self.core.reg(4)))

    def on_shard(self) -> bool:
        n = self.core.reg(4)
        if n == 0:                          # the game's own look at whether it's been had: so is ours (frame)
            return not self.ours and self.first(ARBITERS) in self.number
        return self.reward(("r", 1, n))

    def on_rupees(self) -> bool:
        """Whether rupees go back into the chest, there being no room for them: they don't."""
        if self.shared:
            return False
        self.core.set_reg(3, 0)
        return True

    def pulled(self) -> bool:
        """The Master Sword, out of its pedestal."""
        if not any(self.first(m) in self.number for m in PEDESTAL):
            return False
        for m in PEDESTAL:
            place = self.first(m)
            if place in self.number:
                self.owe(place)
        return True

    def at_pedestal(self) -> bool:
        return not self.ours and self.stage() == "F_SP117" and self.playing()

    def on_first_bit(self) -> bool:
        return self.core.reg(4) & 0xFF == MASTER_SWORD and self.at_pedestal() and self.pulled()

    def on_sword(self) -> bool:
        return self.core.reg(3) & 0xFF == MASTER_SWORD and self.at_pedestal() and self.pulled()

    def on_map_event(self) -> bool:
        """A scene's about to start. The Master Sword's isn't there in the grove of the end: it just comes out."""
        sword = self.core.reg(3)
        if not sword or self.get(sword + 8, "h") != PEDESTAL_SWORD or not self.at_pedestal() or not self.pulled():
            return False
        self.set_event(PULLED)
        self.call(PUT_DOWN, sword)
        self.call(REMOVE, sword)
        self.core.set_reg(3, 1)
        return True

    # ── conversations ──
    def so(self, after: Any) -> bool:
        """Whether something has happened, or an item's been had."""
        if isinstance(after, list):
            return all(self.so(a) for a in after)
        if after == "boss key":
            return bool(self.save(HERE + DUNGEON, "B") & 4)
        return after is None or (self.event(after) if isinstance(after, tuple) else self.had_item(after))

    def on_flow(self) -> bool:
        """Where a conversation starts. What some give, they'd have given in what's behind Link already, or only
        in an order that a seed doesn't keep to."""
        if self.core.reg(32) not in (FLOW_STARTS, FLOW_SHOWN) or self.shared or not self.playing():
            return False
        stage, flow = self.stage(), self.core.reg(4) & 0xFFFF
        if stage == "R_SP109" and flow == 361 and "Barnes Bomb Bag" in self.number:
            if not self.found("Barnes Bomb Bag"):
                self.core.set_reg(3, 1149)      # Barnes's bag is for sale to whoever has bags already, too
                return True
            if not any(self.save(BAGS + i, "B") != 0xFF for i in range(3)):
                self.core.set_reg(3, 1158)      # and only once
                return True
        if self.core.reg(32) != FLOW_STARTS:
            return False
        if stage == "F_SP108" and flow in CORO and not self.save(WOLF, "B"):
            for place, gives in (("Coro Lantern", 121), ("Coro Gate Key", 105)):
                if place in self.number and not self.found(place):
                    self.core.set_reg(4, gives)
                    break
        if stage == "F_SP115" and flow == 1 and self.had_item(0x90) and not self.event(MEMO_READ):
            self.core.set_reg(4, 2)         # Fyer asks for the memo, even if its slot has something else in it by now
        if stage == "D_MN11" and flow == YETA and not self.event(MAP_GIVEN) and not self.save(WOLF, "B"):
            self.core.set_reg(4, 516)       # Yeta's map comes first, whatever Link's found for the soup
        if stage == "F_SP128" and flow == 2 and not self.event(CHARM_GIVEN):
            self.core.set_reg(3, 28)        # Impaz's thanks, which the City being open already would skip
            return True
        for where, flows, after, place, step, hands in GIVERS:
            if stage == where and flow in flows and place in self.number and not self.found(place):
                if self.so(after):
                    if not hands:
                        self.owe(place)
                    if place in THEN:
                        self.set_event(THEN[place])
                    if step is not None:
                        self.core.set_reg(3, step)
                        return True
        return False

    def on_chk_event(self) -> bool:
        """A character looks at whether something has happened. Barnes sells bombs from the
        start, and Auru's at the lake for as long as he has something."""
        e = self.core.reg(3)
        if e not in (MINES_CLEAR, PILLARS_SPUN) or self.shared or not self.playing():
            return False
        stage = self.stage()
        if e == MINES_CLEAR and stage == "R_SP109" and self.get(STAGE + 10, "b") == 1:
            self.core.set_reg(3, 1)
            return True
        if e == PILLARS_SPUN and stage == "F_SP115" and "Auru Gift To Fyer" in self.number:
            self.core.set_reg(3, int(self.found("Auru Gift To Fyer")))
            return True
        return False

    def on_layer(self) -> bool:
        """What a stage has in it, by how far along the game is: the Sacred Grove is as it is in the end, with the
        road to the past."""
        if self.shared or self.core.reg(5) < 0x80000000 or self.word(MAGIC_AT) != MAGIC:
            return False
        if self.core.mem_get(self.core.reg(3), 8) != b"F_SP117\0":
            return False
        self.core.set_reg(3, 2)
        return True

    # ── a new file ──
    def on_set_stage(self) -> bool:
        if self.core.reg(32) in NEW_FILE:
            self.set_up()
            if self.shared:
                return False
            stage, point, room = START_AT
            self.core.mem_put(STAGE_AT, stage.encode() + b"\0")
            for i, v in enumerate((STAGE_AT, point, room, 0xFFFFFFFF)):
                self.core.set_reg(3 + i, v)
        return False

    def set_up(self) -> None:
        self.core.mem_put(S + SPARE, bytes(0x50))
        self.set_word(MAGIC_AT, MAGIC)
        self.set_note()
        if self.shared:
            return
        events = START_EVENTS + (" " + FOREST_EVENTS if self.settings.get("forest") == "open" else "")
        for e in events.split():
            at, bits = (int(x, 16) for x in e.split(":"))
            self.set_event((at, bits))
        for line in START_STAGES.strip().splitlines():
            region, bits = line.split(":")
            for x in bits.split():
                n = int(x, 16)
                self.on(MEMORY + int(region, 16) * 0x20 + (n >> 3), 0x80 >> (n & 7))
        self.core.mem_put(S + TWILIGHTS, bytes([0x0F, 0x0F]))
        self.set_save(CLOTHES, "B", 0x2F)
        self.set_had(0x2F)

    # ── who should be here ──
    def comers(self, link: int) -> None:
        stage, room = self.stage(), self.get(link + POS + 0x12, "b")
        for where, r, who, params, pos, angle, place in COMERS:
            if (stage, room) == (where, r) and not self.found(place):
                if who == JOVANI_POE:       # (counts even if Poes aren't in the seed)
                    if self.call(IS_SWITCH, S, JOVANI_SWITCH, room):
                        continue
                elif place not in self.number:
                    continue
                elif who == RENADO and not self.event(MEMORY_BACK):
                    continue
                if not self.find(who, 8, "h"):
                    self.core.mem_put(WHERE_AT, struct.pack(">fffHHH", *pos, *angle))
                    self.call(CREATE, who, params, WHERE_AT, room, WHERE_AT + 12, 0, 0xFFFFFFFF)

        if stage == "F_SP125" and not self.event(MIRROR_MENDED):   # the City's end isn't what mends the mirror
            scene = self.find(MIRROR_SCENE, PARAMS)
            if scene:
                self.call(REMOVE, scene)

        x, y, z = struct.unpack(">fff", self.core.mem_get(link + POS, 12))
        for where, spot, after, place in ARRIVALS:
            if stage == where and place in self.number and not self.found(place) and self.so(after):
                px, py, pz, r = spot or (x, y, z, 1.0)
                if (x - px) ** 2 + (y - py) ** 2 + (z - pz) ** 2 < r * r:
                    self.owe(place)

    def find(self, process: int, at: int = 4, f: str = "I") -> int:
        """Something that was made, if it's there by now."""
        node = self.get(ACTORS, "I")
        for _ in range(2000):
            if not node:
                return 0
            actor = self.get(node + 0xC, "I")
            if self.get(actor + at, f) == process:
                return actor
            node = self.get(node + 8, "I")
        return 0

    def on_link(self) -> bool:
        """Link's turn to move."""
        if self.ours or not self.playing():
            return False
        link, event = self.core.reg(3), self.save(EVENT, "B")
        self.look_again -= 1
        if self.look_again < 0 and event == 0 and not self.shared:
            self.look_again = EXISTS_EVERY
            self.comers(link)
        kind, _, _, process = self.note()
        if kind in (OWING, CAME):
            self.free = 0
            if event == 0:
                if self.find(process):
                    self.call(ORDER, link, 0, 0)
                elif not self.call(CREATING, process):
                    self.set_note()
            elif self.get(link + COMMAND, "H") == 4:
                self.set_save(PARTNER, "I", process)
            else:
                self.drop()
            return False
        self.free = self.free + 1 if event == 0 and not self.get(NEXT_STAGE + 0xE, "b") else 0
        if event == 0 and kind == PLACE and self.free > REST:
            self.set_note()                 # never came to be
            kind = NONE
        if kind == NONE and self.free > REST:
            self.free = 0
            t, kind = self.owed(), OWING
            if not t:
                t, kind = self.session.next(), CAME
            if t:
                room = self.get(link + POS + 0x12, "b")
                made = self.call(CREATE_CHEST, link + POS, t.look, 0xFFFFFFFF, room & 0xFFFFFFFF, 0, 0)
                if made not in (0, 0xFFFFFFFF):
                    self.set_note(kind, 0, t.look, made)
        return False

    # ── every frame ──
    def frame(self) -> None:
        if not self.playing():
            return
        if self.poe and self.get(self.poe + 8, "h") != ARBITER_POE:
            self.poe = 0
        if self.poe and self.get(self.poe + POE_DOING, "I") in (9, 10):         # the game's counted it now
            self.poe = 0
            self.set_save(POES, "B", max(self.save(POES, "B") - 1, 0))
        if self.shared:
            return
        place = self.first(ARBITERS)
        if place in self.number and self.event(ARBITERS_DONE) and not self.found(place):
            self.owe(place)
        if self.stage() == "F_SP118":       # the camp's gates shut again when Link leaves: its key's for good
            self.set_save(HERE + KEYS, "B", int(self.had_item(CAMP_KEY)))
        if self.stage() == "F_SP128" and self.event(CHARM_GIVEN):    # Impaz goes indoors, without Link having to leave first
            self.switch(IMPAZ_HOME)
        if self.stage() == "D_MN11":        # Yeta's doors open with what they're for, whichever is found first
            for item, door in SOUP:
                if self.so(item):
                    self.switch(door)
        sword = self.save(SWORD, "B")
        if sword in SWORDS and not self.had_item(sword):
            self.set_save(SWORD, "B", next((s for s in SWORDS if self.had_item(s)), 0xFF))
        shadows, shards = self.save(SHADOWS, "B") & 7 == 7, self.save(SHARDS, "B") & 15 == 15
        castle, palace = self.settings.get("castle"), self.settings.get("palace")
        if castle == "open" or castle == "rewards" and shadows and shards:
            self.set_event(CASTLE_OPEN)
        if palace == "open" or shards:
            self.set_event(MIRROR_MENDED)
        if self.had_item(SKY_BOOK):         # Shad, Midna and Fyer's three trips with the sky cannon are spared
            self.set_event(CANNON_BROUGHT)
            self.set_event(CANNON_MENDED)
