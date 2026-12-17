"""Ocarina of Time or Majora's Mask running with a seed: what's the same in both.

Both games hand everything over the same way: something offers Link a row of a table, and Link
takes it, holds it up, and it goes into the save. Just before he takes it, the row is swapped for
what the seed has at that place, on a row of the table the game doesn't use. What belongs to
another world goes into nothing here, and says whose it is; what came from another world is
offered to Link from nowhere, as soon as he has his hands free.

Songs, and some other things, go straight into the save instead. Those are caught on their way in,
and what the seed has is owed to Link until he's free.

Some characters look at what Link has to know what they've given him. While it's their turn to
move, they're shown a save that says what they have given (Run.dress)."""

import importlib
import struct
import textwrap
from typing import Any, Callable, Dict, List, Optional, Tuple

from . import n64_looks
from .engine import settings_of
from .oot_items import GOOD, JUNK, KEY, Item

MARK = 0xF0                 # an item number the games don't have: one we hand over
WIDE = 32                   # letters in a line
REST = 15                   # of the game's own frames, from being free to being handed something


def unpacked(src: bytes) -> bytes:
    """One of the cartridge's packed files (Yaz0)."""
    size, out, i = int.from_bytes(src[4:8], "big"), bytearray(), 16
    while len(out) < size and i < len(src):
        flags, i = src[i], i + 1
        for k in range(7, -1, -1):
            if len(out) >= size:
                break
            if flags >> k & 1:
                out.append(src[i])
                i += 1
                continue
            back, n, i = ((src[i] & 15) << 8 | src[i + 1]) + 1, src[i] >> 4, i + 2
            if n:
                n += 2
            else:
                n, i = src[i] + 18, i + 1
            for _ in range(n):
                out.append(out[-back])
    return bytes(out)


def z64(data: bytes, magic: bytes = b"") -> bytes:
    """Part of a cartridge image in the console's own byte order; magic: how the image starts."""
    magic = magic or data[:4]
    if magic == b"\x37\x80\x40\x12":
        b = bytearray(data[:len(data) & ~1])
        b[0::2], b[1::2] = b[1::2], b[0::2]
        return bytes(b)
    if magic == b"\x40\x12\x37\x80":
        b = bytearray(data[:len(data) & ~3])
        b[0::4], b[1::4], b[2::4], b[3::4] = b[3::4], b[2::4], b[1::4], b[0::4]
        return bytes(b)
    return data


def read_rom(path: str, at: int, n: int) -> bytes:
    """Part of a cartridge image, in the console's byte order. b"": couldn't."""
    lo, hi = at & ~3, (at + n + 3) & ~3
    try:
        with open(path, "rb") as fh:
            magic = fh.read(4)
            fh.seek(lo)
            return z64(fh.read(hi - lo), magic)[at - lo:at - lo + n]
    except OSError:
        return b""


def files_of(table: bytes) -> Dict[int, Tuple[int, int, int]]:
    """The cartridge's list of its files: by where each starts, where it ends, where it is and where it ends packed."""
    out = {}
    for row in struct.iter_unpack(">4I", table[:len(table) & ~15]):
        if not row[1]:
            break
        out[row[0]] = row[1:]
    return out


def phys(a: int) -> int:
    return a & 0x1FFFFFFF


def plain(text: str, most: int = 30) -> bytes:
    """A name as the game's letters, not longer than a line."""
    text = "".join(c for c in text if " " <= c <= "~")
    return text[:most].strip().encode("ascii")


class Look:
    """How to draw an item of the other game's here: its object, and either this game's draw function that
    does the same as its own with its display lists, or which of them are opaque and which see-through."""

    def __init__(self, game: str, obj: int, func: int = 0, dls: Tuple[int, ...] = (),
                 parts: Optional[Tuple[Tuple[int, ...], Tuple[int, ...]]] = None):
        self.game, self.obj, self.func, self.dls, self.parts = game, obj, func, dls, parts


class Thing:
    """Something on its way into Link's hands."""

    def __init__(self, row: bytes, text: Optional[bytes] = None, give: Optional[Callable[[], None]] = None,
                 use: int = 0):
        self.row, self.text, self.give = row, text, give
        self.use = use                                  # the row that's offered; 0: ours
        self.done: Callable[[], None] = lambda: None    # what to do once it's had
        self.look: Optional[Look] = None                # drawn as the other game's item


class Run:
    """One game running. What's where, what's found and what came in is the session's (play.py)."""

    # for each game to say
    VERSIONS: Dict[Tuple[str, int], Dict[str, Any]] = {}    # where things are, by the cartridge's code and revision
    TAKE_WORDS: List[int] = []
    ROW = AGAIN = 0             # our row of the table (one that's empty); what's given when a place has been had
    NOBODY = MODEL = 0          # memory the game doesn't use: what offers Link things, and models of them
    OFFERED, OFFERED_AS, OFFERED_BY, MODEL_AT = 0, "b", 0, 0    # in Link
    FOUND = OWED = COUNT = 0    # words of the save: a bit for every place, the same again, what's come in
    DRESSED: set = set()        # who's shown something
    ITEMS: Dict[str, Item] = {}
    OTHER: Dict[str, int] = {}  # what another game's item looks like, when nothing here is like it
    TEXT = 0                    # a text that's there, for ours to be said instead of
    WHITE = RED = GREEN = b""
    LINE = PAGE = b""           # between a text's lines, and its pages
    STONE = 0                   # a Gossip Stone
    WAYS: Dict[str, Tuple[int, int, int, int]] = {}     # a dungeon: the scene outside, the way in, its own, the way out
    GAME = ""                   # as n64_looks has it
    # the other game's items: where the draw that's Link holding one up comes back to; where its object goes then;
    # where the lists of display lists for those with no twin here go, one lot for each shelf and one for Link
    HELD_RA = HELD_AT = LISTS = 0
    OPAQUE = CLEAR = 0          # in what's being drawn: where the opaque and see-through display lists have got to
    SHOWN: Dict[str, int] = {}                          # where the way in goes first, to look at something
    LANDS: Dict[str, int] = {}                          # where coming out puts Link, if not where the way out says

    def __init__(self, core, session, places: Dict[Tuple, Any]):
        self.core, self.session, self.places = core, session, places
        self.at = self.VERSIONS[session.version]
        self.S, self.P = self.at["save"], self.at["play"]
        self.shared = session.seed.original     # not randomized: what it's about is who gets to a place first
        self.now: Optional[Thing] = None        # on our row, or offered
        self.saying: Optional[bytes] = None     # our text, for the message that's starting
        self.free = 0                           # frames Link has had his hands free
        self.order = list(session.world.places)         # the places, as the save counts them
        self.number = {p: n for n, p in enumerate(self.order)}
        self.shown: List[Tuple[int, int, int, int, str]] = []
        self.ways = self.ways_of(settings_of(session.world.game, session.world.settings).get("doors", {}))
        self.came_by: Optional[int] = None              # the scene Link's in, or is coming from
        self.turning = False                            # someone's having their turn
        self.actor = 0                                  # who it is, or was
        self.held_look: Optional[Look] = None           # what Link's holding up, if it's the other game's
        self.looks: Dict[Tuple[str, str], Optional[Look]] = {}
        self.objects: Dict[Tuple[str, int], Optional[bytes]] = {}
        self.roms: Dict[str, Optional[Tuple[str, Dict[int, Tuple[int, int, int]]]]] = {}
        self.own_files: Dict[int, Tuple[int, int, int]] = {}
        self.dressed_up = False                         # the spare draw entry is drawing something of ours
        core.hook(self.at["take"], self.TAKE_WORDS, self.on_take, ovl=True)
        core.hook(self.at["give"], [], self.on_give)
        core.hook(self.at["check"], [], self.on_check)
        core.hook(self.at["text"], [], self.on_text)
        core.hook(self.at["dma"], [], self.on_dma)
        core.hook(self.at["turn"], [], self.on_turn)
        for a in self.at["turned"]:
            core.hook(a, [], self.on_turned)
        if self.GAME in n64_looks.GAMES:
            core.hook(self.at["draw"], [], self.on_draw)

    # ── doors that lead elsewhere ──
    def ways_of(self, doors: Dict[str, str]) -> Dict[Tuple[int, int], int]:
        """By the scene Link's coming from and where the game would put him: where he goes."""
        out = {}
        for door, dungeon in doors.items():
            if door == dungeon:
                continue
            (outside, before, _, after), (_, there, inside, back) = self.WAYS[door], self.WAYS[dungeon]
            out[outside, before] = there
            if door in self.SHOWN:
                out[outside, self.SHOWN[door]] = there
            out[inside, back] = self.LANDS.get(door, after)
        return out

    def on_way(self) -> bool:
        """A scene's starting."""
        if self.came_by is not None and self.playing():
            there = self.ways.get((self.came_by, self.save(0, "I")))
            if there is not None:
                self.set_save(0, "I", there)
        self.came_by = None     # once, until Link's there
        return False

    # ── for each game to say ──
    def word(self, n: int) -> int:
        """One of the save's words that the game doesn't use."""
        raise NotImplementedError

    def set_word(self, n: int, v: int) -> None:
        raise NotImplementedError

    def playing(self) -> bool:
        raise NotImplementedError

    def thing(self, name: str) -> Thing:
        """One of this game's items, for this game."""
        raise NotImplementedError

    def message(self, *lines: bytes) -> bytes:
        raise NotImplementedError

    def place_of(self, actor: int, n: int) -> Optional[str]:
        """The place an actor's offer is at."""
        raise NotImplementedError

    def dress(self, who: int, scene: int, actor: int) -> None:
        raise NotImplementedError

    def given(self, n: int) -> Optional[str]:
        """The place of something that's going straight into the save. "": nobody's to have it."""
        raise NotImplementedError

    def as_it_was(self, place: str) -> bool:
        """Whether a place's gift is one to leave to the game, as it's what the game has there."""
        return False

    def busy(self, player: int) -> bool:
        """Link's in no state to be handed something."""
        return False

    def again(self, place: str, n: int) -> Optional[Thing]:
        """What's handed over where everything's been had."""
        return Thing(self.row(self.AGAIN), use=self.AGAIN)

    # ── the game's memory ──
    def get(self, a: int, f: str) -> Any:
        return struct.unpack(">" + f, self.core.mem_get(a, struct.calcsize(f)))[0]

    def put(self, a: int, f: str, v: Any) -> None:
        self.core.mem_put(a, struct.pack(">" + f, v))

    def save(self, at: int, f: str) -> Any:
        return self.get(self.S + at, f)

    def set_save(self, at: int, f: str, v: Any) -> None:
        self.put(self.S + at, f, v)

    def scene(self) -> int:
        return self.get(self.P + 0xA4, "H")

    def row(self, n: int) -> bytes:
        return self.core.mem_get(self.at["rows"] + (n - 1) * 6, 6)

    def bit(self, base: int, place: str) -> bool:
        n = self.number[place]
        return bool(self.word(self.nth(base, n // 32)) >> n % 32 & 1)

    def nth(self, base: int, w: int) -> int:
        """Which word of the save has a lot of places' bits."""
        return base + w

    def set_bit(self, base: int, place: str, on: bool = True) -> None:
        n = self.number[place]
        w = self.nth(base, n // 32)
        self.set_word(w, self.word(w) & ~(1 << n % 32) | on << n % 32)

    def found(self, place: str) -> bool:
        return place in self.number and self.bit(self.FOUND, place)

    def received(self) -> Optional[int]:
        """How many items from other worlds this file has had; None while no file is being played."""
        return self.word(self.COUNT) if self.playing() else None

    def set_received(self, n: int) -> None:
        self.set_word(self.COUNT, n)

    # ── what's handed over ──
    def held(self, t: Thing) -> Thing:
        """So that it's held up, whatever it is."""
        if t.use:
            t.row, t.use = bytes([t.row[0], t.row[1] & 0x9F]) + t.row[2:], 0
        return t

    def came(self, name: str, sender: str) -> Thing:
        """Something for this world, found in another."""
        t = self.held(self.thing(name))
        t.text = self.message(self.RED + plain(name) + self.WHITE,
                              b"came from " + self.GREEN + plain(sender, 24) + self.WHITE + b"!")
        return t

    def like(self, name: str) -> Optional[Item]:
        """This game's item that's the same as something of another world's, if there is one: the same name's
        the same thing, whichever game it's from."""
        item = self.ITEMS.get(name)
        if not item:
            for word in ("small_key", "boss_key", "compass", "map"):
                if name.lower().endswith(word.replace("_", " ")):
                    item = next(i for i in self.ITEMS.values() if i.word == word)
        return item

    def look(self, name: str, kind: str) -> bytes:
        """The row for something of another world's."""
        item = self.like(name)
        if not item:
            return self.row(self.OTHER[kind])
        if item.rows:
            return self.row(item.rows[0])
        if item.word == "item":
            return bytes([0, 0x80, item.args[1], self.TEXT]) + item.args[2].to_bytes(2, "big")
        return self.row(item.args[0])

    def shown_as(self, name: str, kind: str, game: str) -> Tuple[bytes, Optional[Look]]:
        """The row for something of another world's, and how it's drawn if it's the other game's item and
        nothing here is like it: with the spare draw entry, dressed as it (on_draw)."""
        r = self.look(name, kind)
        look = None if self.like(name) else self.foreign(name, game)
        if look:
            spare = n64_looks.GAMES[self.GAME]["spare"] + 1
            r = r[:2] + struct.pack("b", -spare if r[2] >= 0x80 else spare) + r[3:]
        return r, look

    def placed(self, place: str) -> Tuple[bytes, Optional[Look]]:
        """The row for what's at a place, and how it's drawn."""
        from .play import kind_of
        owner, name = self.session.world.places[place]
        game = self.session.seed.worlds[owner].game
        return self.shown_as(name, kind_of(game, name), game)

    def others(self, name: str, kind: str, owner: str, game: str) -> Thing:
        """Something of another world's, found here."""
        r, look = self.shown_as(name, kind, game)
        t = Thing(bytes([MARK, r[1] & 0x9F]) + r[2:], self.message(
            b"You found " + self.RED + plain(name, 24) + self.WHITE,
            b"for " + self.GREEN + plain(owner) + self.WHITE + b"!"))
        t.look = look
        return t

    # ── the other game's items, drawn as they are there ──
    def foreign(self, name: str, game: str) -> Optional[Look]:
        """How to draw an item of the other game's, if it can be: with the player's own copy of that game."""
        key = (game, name)
        if key not in self.looks:
            self.looks[key] = self.find_look(name, game)
        return self.looks[key]

    def find_look(self, name: str, game: str) -> Optional[Look]:
        if game == self.GAME or game not in n64_looks.GAMES or self.GAME not in n64_looks.GAMES:
            return None
        try:
            item = importlib.import_module(f".{game}_items", __package__).ITEMS.get(name)
        except ImportError:
            return None
        if not item:
            return None
        if item.word == "item":
            gid, obj = abs(struct.unpack("b", bytes([item.args[1]]))[0]) - 1, item.args[2]
        else:
            row = item.rows[0] if item.rows else item.args[0] if item.args else 0
            if row not in n64_looks.ROWS[game]:
                return None
            gid, obj = n64_looks.ROWS[game][row]
        func, dls = n64_looks.DRAWS[game][gid]
        twin = n64_looks.SAME.get((game, func))
        if twin:
            look = Look(game, obj, twin, dls)
        elif func in n64_looks.PARTS[game]:
            opa, xlu = n64_looks.PARTS[game][func]
            look = Look(game, obj, parts=(tuple(dls[i] for i in opa), tuple(dls[i] for i in xlu)))
        else:
            return None
        return look if self.object_of(game, obj) else None

    def rom(self, game: str) -> Optional[Tuple[str, Dict[int, Tuple[int, int, int]]]]:
        """The player's own copy of another game, and its list of files, if it's the version n64_looks is for."""
        if game not in self.roms:
            self.roms[game] = None
            ask = getattr(self.session, "roms", None)
            path = ask(game) if ask else None
            g = n64_looks.GAMES[game]
            head = read_rom(path, 0, 0x40) if path else b""
            if len(head) == 0x40 and (head[0x3B:0x3F].decode("ascii", "replace"), head[0x3F]) == g["version"]:
                self.roms[game] = path, files_of(read_rom(path, g["files"], 0x8000))
        return self.roms[game]

    def object_of(self, game: str, n: int) -> Optional[bytes]:
        """One of the objects of a game: what its models are drawn with."""
        key = (game, n)
        if key in self.objects:
            return self.objects[key]
        data = None
        if game == self.GAME:
            table, count = self.at["objects"]
            if not 0 < n < count:
                return None
            if not self.own_files:
                self.own_files = files_of(self.core.rom_get(self.at["files"], 0x8000))
            start = self.get(table + n * 8, "I")
            if start not in self.own_files:
                return None             # not yet: what's in memory isn't the game's code
            end, where, packed = self.own_files[start]
            data = unpacked(self.core.rom_get(where, packed - where)) if packed else self.core.rom_get(where, end - start)
        else:
            rom, span = self.rom(game), n64_looks.OBJECTS.get(game, {}).get(n)
            if rom and span and span[0] in rom[1]:
                end, where, packed = rom[1][span[0]]
                data = unpacked(read_rom(rom[0], where, packed - where)) if packed else read_rom(rom[0], where, end - span[0])
        self.objects[key] = data
        return data

    def wear(self, look: Optional[Look], obj: int, slot: int) -> None:
        """Before an item's drawn: the spare draw entry is to draw look (None: as the game has it), and what's
        drawn is drawn with the object at obj. Each shelf has a slot of its own, and Link one after those."""
        g = n64_looks.GAMES[self.GAME]
        entry = g["draws"] + g["spare"] * 0x24
        if look:
            func, dls = look.func, look.dls
            if look.parts:
                at = self.LISTS + slot * 0x100
                end = struct.pack(">II", 0xDF000000, 0)
                # still: what scrolls is told to do nothing (segments 8 and 9)
                head = struct.pack(">4I", 0xDB060020, phys(at), 0xDB060024, phys(at))

                def calls(parts: Tuple[int, ...]) -> bytes:
                    return head + b"".join(struct.pack(">II", 0xDE000000, d) for d in parts) + end
                self.core.mem_put(at, end.ljust(0x10, b"\0") + calls(look.parts[0]).ljust(0x70, b"\0") + calls(look.parts[1]))
                func, dls = g["both"], (phys(at + 0x10), phys(at + 0x80))
            self.core.mem_put(entry, struct.pack(">9I", func, *dls, *[0] * (8 - len(dls))))
            self.dressed_up = True
        else:
            self.undress_spare()
        drawing = self.get(self.P, "I")
        for end_at in (self.OPAQUE, self.CLEAR):        # what it's drawn with is there, not where the game has it
            to = self.get(drawing + end_at, "I")
            self.put(to, "Q", 0xDB060018 << 32 | phys(obj))
            self.put(drawing + end_at, "I", to + 8)

    def on_draw(self) -> bool:
        """An item about to be drawn: GetItem_Draw(play, which). What Link's holding up, if it's the other game's."""
        if self.core.reg(5) & 0xFFFF == n64_looks.GAMES[self.GAME]["spare"]:
            look = self.held_look if self.core.reg(31) == self.HELD_RA else None
            if look:
                self.wear(look, self.HELD_AT, 8)
            else:
                self.undress_spare()
        return False

    def undress_spare(self) -> None:
        """The spare draw entry as the game has it."""
        if self.dressed_up:
            g = n64_looks.GAMES[self.GAME]
            func, dls = n64_looks.DRAWS[self.GAME][g["spare"]]
            self.core.mem_put(g["draws"] + g["spare"] * 0x24, struct.pack(">9I", func, *dls, *[0] * (8 - len(dls))))
            self.dressed_up = False

    def got(self, what: bytes, colour: bytes) -> bytes:
        return self.message(b"You got " + colour + what + self.WHITE + b"!")

    def got_for(self, item: Item) -> bytes:
        """A dungeon's own: a key, its map or compass."""
        what = {"small_key": (b"a ", b"Small Key"), "boss_key": (b"the ", b"Boss Key"),
                "compass": (b"the ", b"Compass"), "map": (b"the ", b"Map")}[item.word]
        return self.message(b"You got " + what[0] + self.RED + what[1] + self.WHITE + b" for",
                            self.GREEN + plain(item.dungeon) + self.WHITE + b"!")

    def offer(self, player: int, t: Thing, chest: bool) -> None:
        self.now = t
        self.held_look = t.look
        if t.look:
            self.core.mem_put(self.HELD_AT, self.object_of(t.look.game, t.look.obj) or b"")
        if not t.use:
            self.core.mem_put(self.at["rows"] + (self.ROW - 1) * 6, t.row)
        n = t.use or self.ROW
        self.put(player + self.MODEL_AT, "I", self.MODEL)
        self.put(player + self.OFFERED, self.OFFERED_AS, -n if chest else n)

    def gift(self, place: Optional[str], n: int) -> Optional[Thing]:
        """What's at a place, for handing over. None: what the game has there."""
        if place not in self.number:
            return None
        if self.bit(self.FOUND, place):
            return None if self.shared else self.again(place, n)
        t = self.again(place, n) if self.session.taken(place) else self.session.at(place)
        if t:
            t.done = lambda: self.mark(place)
        return t

    def mark(self, place: str) -> None:
        """What was there's been had."""
        self.set_bit(self.FOUND, place)
        self.session.had(place)

    def owe(self, place: str) -> None:
        self.set_bit(self.FOUND, place)
        self.set_bit(self.OWED, place)

    def owed(self) -> Optional[Thing]:
        if not self.playing():
            return None
        for w in range((len(self.order) + 31) // 32):
            bits = self.word(self.nth(self.OWED, w))
            if bits:
                place = self.order[w * 32 + (bits & -bits).bit_length() - 1]
                t = self.held(self.session.at(place))
                had = t.done

                def done() -> None:
                    self.set_bit(self.OWED, place, False)
                    had()
                t.done = done
                return t
        return None

    # ── what the characters are shown ──
    def show(self, at: int, bits: int, value: int, place: str = "", keep: bool = False) -> None:
        """Bits of a word of the save, until the turn's over. With a place: if they're changed, that's
        something given there. Keep: they're put back even if what's shown is what's there."""
        real = self.save(at, "I")
        if real & bits != value or place or keep:
            self.set_save(at, "I", real & ~bits | value)
            self.shown.append((at, bits, real & bits, value, place))

    def show_byte(self, at: int, value: int, place: str = "", keep: bool = False) -> None:
        shift = 8 * (3 - at % 4)
        self.show(at & ~3, 0xFF << shift, value << shift, place, keep)

    def undress(self) -> None:
        for at, bits, real, value, place in reversed(self.shown):
            now = self.save(at, "I")
            if place and now & bits != value and not self.bit(self.FOUND, place):
                if self.session.taken(place):
                    self.mark(place)
                else:
                    self.owe(place)
            self.set_save(at, "I", now & ~bits | real)
        self.shown = []

    def on_turn(self) -> bool:
        ra = self.core.reg(31)
        if ra in self.at["turn_ra"]:
            self.turning, self.actor = True, self.core.reg(5)
        elif ra != self.at["start_ra"] or self.turning:
            return False                                # drawn, or brought in during someone's turn
        self.undress()
        actor = self.core.reg(5)
        who = self.get(actor, "H")
        if who in self.DRESSED:
            self.dress(who, self.scene(), actor)
        return False

    def on_turned(self) -> bool:
        self.undress()
        self.turning = False
        return False

    # ── hooks ──
    def on_take(self) -> bool:
        """Link is about to take what's offered, if anything is."""
        p = self.core.reg(4)
        n, actor = self.get(p + self.OFFERED, self.OFFERED_AS), self.get(p + self.OFFERED_BY, "I")
        if n and actor:
            self.free = 0
            if abs(n) == self.ROW and self.now:
                return False
            t = self.gift(self.place_of(actor, abs(n)), abs(n))
            if t:
                self.offer(p, t, n < 0)
            else:
                self.now = None
        elif abs(n) == self.ROW and not actor:          # he couldn't take it just then: again in a moment
            self.put(p + self.OFFERED, self.OFFERED_AS, 0)
            self.now, self.free = None, 0
        elif not n and not actor:
            self.free = 0 if self.busy(p) else self.free + 1
            t = None
            if self.free > REST:
                self.now = None                         # offered, and walked away from
                t = self.owed() or self.session.next()
            if t:
                self.core.mem_put(self.NOBODY, bytes(0x200))
                self.put(p + self.OFFERED_BY, "I", self.NOBODY)
                self.offer(p, t, False)
                self.free = 0
        return False

    def from_player(self) -> bool:
        lo, hi = self.at["player"]
        return lo <= self.core.reg(31) < hi

    def on_check(self) -> bool:
        """Is this something Link has already? Then he'd just pocket it: ours he always holds up."""
        if self.now and not self.now.use and self.core.reg(4) == self.now.row[0] and self.from_player():
            self.core.set_reg(2, 0xFF)
            return True
        return False

    def on_give(self) -> bool:
        """Into the save."""
        n, t = self.core.reg(5) & 0xFF, self.now
        if not self.from_player():
            place = self.given(n)
            if place is None or place and place not in self.number:
                return False
            if self.shared:
                if not place or self.bit(self.FOUND, place):
                    return False
                taken = self.session.taken(place)
                self.mark(place)
                if taken:
                    self.core.set_reg(2, 0xFF)
                else:
                    self.undress()                      # or what it changes is put back
                return taken
            if self.as_it_was(place):
                return False
            if place and not self.bit(self.FOUND, place):
                self.owe(place)
            self.core.set_reg(2, 0xFF)
            return True
        if not t or n != t.row[0] and not t.use:        # (bombs turn into rupees without a bag for them)
            return False
        self.now = None
        if t.give:
            t.give()
        t.done()
        if n == MARK:
            self.core.set_reg(2, 0xFF)
            return True
        return False

    def on_text(self) -> bool:
        self.saying = self.now.text if self.now and self.core.reg(31) in self.at["text_ra"] else None
        n, actor = self.core.reg(5) & 0xFFFF, self.core.reg(6)
        if not self.saying and self.session.hints and 0x80000000 <= actor < 0x80800000 \
                and self.get(actor, "H") == self.STONE and self.stone_says(n):
            x, z = self.get(actor + 8, "f"), self.get(actor + 0x10, "f")
            hint = self.session.hints.ask(f"{self.scene():x}:{x:.0f}:{z:.0f}")
            if hint:
                self.saying = self.pages(hint)
        return False

    def on_dma(self) -> bool:
        raise NotImplementedError

    def stone_says(self, n: int) -> bool:
        """Whether a text of a Gossip Stone's is one it tells something in."""
        raise NotImplementedError

    def pages(self, text: str) -> bytes:
        lines = [plain(x, WIDE) for x in textwrap.wrap(text, WIDE)]
        return self.message(self.PAGE.join(self.LINE.join(lines[i:i + 3]) for i in range(0, len(lines), 3)))

    def what(self, place: str) -> bytes:
        """What's at a place, in a few words."""
        owner, item = self.session.world.places[place]
        if owner != self.session.n:
            item = f"{self.session.seed.called(owner, self.session.n)}'s {item}"
        return plain(item)

    def frame(self) -> None:
        """After every frame."""
        self.came_by = self.scene() if self.playing() else None
