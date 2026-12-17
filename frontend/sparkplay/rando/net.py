"""Playing a seed with others. Someone hosts it, the others join, and everyone's told what
anyone finds.

All there is to share is which places have been found. Everyone keeps their own list (seed.Found)
and nothing's ever taken off it, so being told of a place twice, late or in another order is fine,
and a game that loses the others can go on: the lists are made the same again when it's back.

The host and those who join talk in lines of JSON, over TCP where one can reach the other like
that (a home's own network, a forwarded port) and else through direct.py."""

import hashlib
import hmac
import json
import os
import queue
import secrets
import select
import socket
import threading
import time
from typing import Any, Callable, Dict, List, NamedTuple, Optional, Tuple

from .. import paths
from . import seed as seeds
from .direct import Addr, Direct

PORT = 27464
VERSION = 1
LETTERS = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"
CODE = 8                    # letters in a host's code
LONGEST = 16 << 20          # a line: a whole seed is sent as one
GREETING = 4096             # a line of someone's who hasn't given the code yet
MOST = 32                   # joined at once
PING, SILENT = 5.0, 20.0    # seconds: between signs of life, and without one before they're gone
SOON = 10.0                 # seconds to say hello in
AGAIN = 3.0                 # seconds before trying to reach the host again

OTHERS = 8                  # addresses of those who join that are remembered


class Invite(NamedTuple):
    """Where someone can be reached (the first that works), and a host's code. The answer that's sent
    back to a host is one too."""
    at: Tuple[Addr, ...]
    code: str


Where = Tuple[Invite, bool]         # and whether it's this computer

NO = {"code": "That's not the host's code any more. Ask for a new invite.",
      "seed": "The host is playing another seed.",
      "full": "Too many people have joined already.",
      "version": "The host has another version of the app."}


class Gone(Exception):
    """The other side closed, or says things that make no sense."""


class Refused(Exception):
    """The host won't have it. The text says why."""


class Wire:
    """A connection that lines of JSON go through."""

    def __init__(self, sock: socket.socket):
        self.sock, self.buf, self.longest = sock, bytearray(), LONGEST
        self.looked = 0                             # how far the buffer's been looked through
        sock.settimeout(SOON)
        if sock.family in (socket.AF_INET, socket.AF_INET6):
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    def send(self, **what: Any) -> None:
        try:
            self.sock.sendall(json.dumps(what).encode() + b"\n")
        except (OSError, ValueError) as e:          # ValueError: closed by the other thread
            raise Gone from e

    def read(self, wait: float) -> Optional[Dict[str, Any]]:
        """The next line, or None if there isn't one yet."""
        end = time.monotonic() + wait
        while True:
            at = self.buf.find(b"\n", self.looked)
            if at >= 0:
                line = bytes(self.buf[:at])
                del self.buf[:at + 1]
                self.looked = 0
                try:
                    d = json.loads(line)
                except (ValueError, RecursionError) as e:
                    raise Gone from e
                if not isinstance(d, dict):
                    raise Gone
                return d
            self.looked = len(self.buf)
            if self.looked > self.longest:
                raise Gone
            try:
                if not select.select([self.sock], [], [], max(0.0, end - time.monotonic()))[0]:
                    return None
                got = self.sock.recv(65536)
            except (OSError, ValueError) as e:
                raise Gone from e
            if not got:
                raise Gone
            self.buf += got

    def close(self) -> None:
        for f in (lambda: self.sock.shutdown(socket.SHUT_RDWR), self.sock.close):
            try:
                f()
            except OSError:
                pass


def proof(code: str, salt: str) -> str:
    """Shows that the code's known without saying it."""
    return hmac.new(code.upper().encode(), salt.encode(), hashlib.sha256).hexdigest()


def name_of(d: Dict[str, Any]) -> str:
    s = d.get("name")
    return "".join(c for c in s if c.isprintable())[:40] if isinstance(s, str) else ""


def pairs(seed: seeds.Seed, d: Dict[str, Any]) -> List[Tuple[int, str]]:
    """The places a line says are found, less any that aren't in the seed."""
    out, got = [], d.get("found")
    for e in got if isinstance(got, list) else ():
        if isinstance(e, list) and len(e) == 2 and type(e[0]) is int and isinstance(e[1], str):
            if 0 <= e[0] < len(seed.worlds) and e[1] in seed.worlds[e[0]].places:
                out.append((e[0], e[1]))
    return out


class Sync:
    """One side of keeping two lists of what's found the same, over a wire."""

    def __init__(self, wire: Wire, found: seeds.Found, lock: threading.Lock):
        self.wire, self.found, self.lock = wire, found, lock
        self.known: set = set()                     # what the other side has
        self.heard = self.said = time.monotonic()

    def tell(self, **what: Any) -> None:
        self.wire.send(**what)
        self.said = time.monotonic()

    def turn(self, wait: float) -> Optional[Dict[str, Any]]:
        """Waits a moment for news and passes on ours. What the other side said, if it did."""
        d = self.wire.read(wait)
        now = time.monotonic()
        if d is not None:
            self.heard = now
            for e in pairs(self.found.seed, d):
                self.known.add(e)
                with self.lock:
                    self.found.add(*e)
        elif now - self.heard > SILENT:
            raise Gone
        with self.lock:
            self.found.read()
            new = [e for e in self.found.order if e not in self.known]
        if new:
            self.tell(found=new)
            self.known.update(new)
        elif now - self.said > PING:
            self.tell(ping=1)
        return d


# ── hosting ──
class Host:
    """Anyone with the code can join, and get the seed if they don't have it."""

    def __init__(self, seed: seeds.Seed, found: seeds.Found, name: str, code: str, port: int = PORT,
                 others: Optional[List[Addr]] = None):
        """others: who's let in from outside as well. None: only those who can reach it by TCP."""
        self.seed, self.found, self.name, self.code = seed, found, name, code
        self.lock = threading.Lock()                # the found list, and who's here
        self.here: Dict[Wire, str] = {}
        self.wires: set = set()                     # those who've not given the code yet too
        self.changes = 0                            # goes up as people come and go
        self.stopped = False
        self.sock = self._listen(port)
        self.port: int = self.sock.getsockname()[1]
        self.direct: Optional[Direct] = None
        if others is not None:
            try:
                self.direct = Direct(self.port, code, self._take)
                self.direct.expect(others)
            except OSError:
                pass                                # something else has that port
        threading.Thread(target=self._accept, daemon=True).start()

    @property
    def invite(self) -> Invite:
        at = [(address(), self.port)]
        if self.direct and self.direct.public:
            at.insert(0, self.direct.public)
        return Invite(tuple(at), self.code)

    @staticmethod
    def _listen(port: int) -> socket.socket:
        if socket.has_dualstack_ipv6():
            try:
                return socket.create_server(("", port), family=socket.AF_INET6, dualstack_ipv6=True)
            except OSError:
                pass                                # IPv6 may be turned off
        return socket.create_server(("", port))

    def names(self) -> List[str]:
        """Who's joined."""
        with self.lock:
            return sorted(set(self.here.values()))

    def stop(self) -> None:
        self.stopped = True
        try:
            self.sock.shutdown(socket.SHUT_RDWR)    # wakes accept up (on Linux; closing does on Windows)
        except OSError:
            pass
        self.sock.close()
        with self.lock:
            wires = list(self.wires)
        for w in wires:
            w.close()
        if self.direct:
            self.direct.close()

    def _accept(self) -> None:
        while not self.stopped:
            try:
                sock, _ = self.sock.accept()
            except OSError:
                time.sleep(0.1)
                continue
            self._take(sock)

    def _take(self, sock: socket.socket) -> None:
        try:
            wire = Wire(sock)
        except OSError:
            sock.close()
            return
        with self.lock:
            full = len(self.wires) >= MOST or self.stopped
            if not full:
                self.wires.add(wire)
        if full:
            wire.close()
            return
        threading.Thread(target=self._serve, args=(wire,), daemon=True).start()

    def _serve(self, wire: Wire) -> None:
        try:
            self._talk(wire)
        except Gone:
            pass
        finally:
            with self.lock:
                self.wires.discard(wire)
                if self.here.pop(wire, None) is not None:
                    self.changes += 1
            wire.close()

    def _talk(self, wire: Wire) -> None:
        salt, wire.longest = secrets.token_hex(16), GREETING
        wire.send(spark_play=VERSION, salt=salt)
        d = wire.read(SOON)
        if d is None:
            return
        said = d.get("proof")
        if not isinstance(said, str) or not hmac.compare_digest(said.encode(), proof(self.code, salt).encode()):
            time.sleep(1)                           # guessing takes a while
            wire.send(no="code")
            return
        want = d.get("seed")
        if want == "":
            wire.send(seed=self.seed.dump())
            wire.read(SOON)                         # they close once they have it
            return
        if want != self.seed.id:
            wire.send(no="seed")
            return
        wire.longest = LONGEST
        wire.send(ok=1)
        with self.lock:
            self.here[wire] = name_of(d) or "?"
            self.changes += 1
        sync, told = Sync(wire, self.found, self.lock), -1
        while not self.stopped:
            if told != self.changes:
                told = self.changes
                sync.tell(here=sorted({self.name, *self.names()}))
            sync.turn(0.3)


def new_code() -> str:
    return "".join(secrets.choice(LETTERS) for _ in range(CODE))


def address() -> str:
    """This computer's, on the network it's on. Nothing's sent to find out."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.connect(("192.0.2.1", 9))             # an address that's nobody's
            return s.getsockname()[0]
        except OSError:
            return "127.0.0.1"


# ── joining ──
def invite(to: Invite) -> str:
    """An invite as it's sent to the others: host:port#code, or more than one host with commas between."""
    return ",".join((f"[{h}]" if ":" in h else h) + ("" if p == PORT else f":{p}") for h, p in to.at) + "#" + to.code


def _read_at(where: str) -> Optional[Addr]:
    port = ""
    if where.startswith("["):
        host, _, rest = where[1:].partition("]")
        if rest[:1] not in ("", ":"):
            return None
        port = rest[1:]
    elif where.count(":") == 1:
        host, port = where.split(":")
    else:
        host = where
    if not host or (port and not (port.isascii() and port.isdigit() and 0 < int(port) < 65536)):
        return None
    return host, int(port or PORT)


def read_invite(text: str) -> Optional[Invite]:
    """What an invite says. None if it isn't one."""
    where, sharp, code = "".join(text.split()).partition("#")
    if not sharp or not code.isalnum() or not code.isascii():
        return None
    at = [_read_at(w) for w in where.split(",")[:OTHERS]]
    return Invite(tuple(a for a in at if a), code.upper()) if all(at) else None


def connect(to: Invite, direct: Optional[Direct] = None,
            stop: Optional[threading.Event] = None) -> Optional[socket.socket]:
    """The first way to the host that works."""
    def tcp(at: Addr) -> Optional[socket.socket]:
        try:
            return socket.create_connection(at, timeout=SOON)
        except (OSError, UnicodeError):
            return None

    ways: List[Callable[[], Optional[socket.socket]]] = [lambda at=at: tcp(at) for at in to.at]
    if direct:
        ways.append(lambda: direct.dial([a for a in to.at if is_ip(a[0])], SOON, stop))
    if len(ways) == 1:
        return ways[0]()
    got: "queue.Queue[Optional[socket.socket]]" = queue.Queue()
    lock, taken = threading.Lock(), []

    def go(way):
        s = way()
        with lock:
            if s and taken:
                s.close()
                s = None
            elif s:
                taken.append(s)
        got.put(s)
    for way in ways:
        threading.Thread(target=go, args=(way,), daemon=True).start()
    for _ in ways:
        s = got.get()
        if s:
            return s
    return None


def is_ip(host: str) -> bool:
    try:
        socket.inet_aton(host)
        return host.count(".") == 3
    except (OSError, UnicodeError):
        return False


def reach(to: Invite, seed_id: str, name: str, direct: Optional[Direct] = None,
          stop: Optional[threading.Event] = None) -> Tuple[Wire, Dict[str, Any]]:
    """Says hello to a host. What it answers."""
    sock = connect(to, direct, stop)
    if not sock:
        raise Gone
    try:
        wire = Wire(sock)
    except OSError as e:
        raise Gone from e
    try:
        hello = wire.read(SOON)
        if hello is None or not isinstance(hello.get("salt"), str):
            raise Gone
        if hello.get("spark_play") != VERSION:
            raise Refused(NO["version"])
        wire.send(proof=proof(to.code, hello["salt"]), seed=seed_id, name=name)
        d = wire.read(SOON * 3)
        if d is None:
            raise Gone
        if "no" in d:
            raise Refused(NO.get(str(d["no"]), "The host said no."))
        return wire, d
    except BaseException:
        wire.close()
        raise


def door(code: str, stun: Optional[Tuple[Addr, ...]] = None) -> Optional[Direct]:
    """What whoever joins connects through. On the same port every time if it's free: it's the one
    the host's been told of."""
    for port in (PORT, 0):
        try:
            return Direct(port, code, stun=stun)
        except OSError:
            pass
    return None


def answer(direct: Direct) -> Optional[Tuple[Addr, ...]]:
    """Where someone who joins can be reached, for the host to be told. None: not known yet."""
    if not direct.asked:
        return None
    return ((direct.public,) if direct.public else ()) + ((address(), direct.port),)


def get_seed(to: Invite, direct: Optional[Direct] = None, stop: Optional[threading.Event] = None) -> seeds.Seed:
    """The seed a host is playing."""
    wire, d = reach(to, "", "", direct, stop)
    wire.close()
    if not isinstance(d.get("seed"), str):
        raise Gone
    return seeds.load(d["seed"])


class Guest:
    """Keeps a game's list of what's found the same as the host's, for as long as it runs.

    find: where the host is now, or None; and whether it's this computer.
    The host's own game joins too, for the pause menu to say who's here, but it isn't told of
    connecting to itself."""

    def __init__(self, seed: seeds.Seed, found: seeds.Found, find: Callable[[], Optional[Where]], name: str):
        self.seed, self.found, self.find, self.name = seed, found, find, name
        self.state = "NOT CONNECTED"                # for the pause menu
        self.on = False
        self.here: List[str] = []
        self.news: List[str] = []
        self.stopped = threading.Event()
        self.wire: Optional[Wire] = None
        self.direct: Optional[Direct] = None
        self.door = ""                              # the code it's for
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def stop(self) -> None:
        """What was found last is passed on first, if it can be right away."""
        self.stopped.set()
        self.thread.join(1.5)
        if self.wire:
            self.wire.close()
        if self.direct:
            self.direct.close()

    def _door(self, to: Invite, ours: bool) -> Optional[Direct]:
        code = "" if ours else to.code
        if code != self.door:
            if self.direct:
                self.direct.close()
            self.door, self.direct = code, door(code, ()) if code else None
        return self.direct

    def _run(self) -> None:
        told = None
        while not self.stopped.is_set():
            where = self.find()
            if not where:
                self.state = "NOT CONNECTED"
                self.stopped.wait(AGAIN)
                continue
            to, ours = where
            try:
                self.wire, _ = reach(to, self.seed.id, self.name, self._door(to, ours), self.stopped)
                self.on, self.state, told = True, "HOSTING" if ours else "CONNECTED", None
                if not ours:
                    self.news.append("Connected to the host")
                sync = Sync(self.wire, self.found, threading.Lock())
                last = False
                while not last:
                    last = self.stopped.is_set()    # one more turn
                    d = sync.turn(0 if last else 0.3)
                    if d and isinstance(d.get("here"), list):
                        self._meet([str(x)[:40] for x in d["here"][:MOST + 1]])
                return
            except Refused as e:
                self.state = "NOT CONNECTED" if ours else "REFUSED"
                if not ours and told != str(e):
                    told = str(e)
                    self.news.append(told)
            except Gone:
                if self.on and not ours:
                    self.news.append("Lost the host: you can play on")
                self.state = "NOT CONNECTED" if ours else "REACHING THE HOST"
            finally:
                if self.wire:
                    self.wire.close()
                self.wire, self.on, self.here = None, False, []
            self.stopped.wait(AGAIN)

    def _meet(self, here: List[str]) -> None:
        old, self.here = self.here, here
        if old:
            self.news += [f"{n} joined" for n in here if n not in old] + [f"{n} left" for n in old if n not in here]


# ── what's remembered of a seed played with others ──
def _file(seed: seeds.Seed, slot: int) -> str:
    return os.path.join(seeds.FOLDER, seed.id + (f".save{slot}" if slot > 1 else "") + ".with")


def remembered(seed: seeds.Seed, slot: int) -> Dict[str, str]:
    """Of a seed and save: world, the one that's played here (counted from 1); invite, the host's if
    someone else is; code and port, ours if it's been hosted here."""
    try:
        with open(_file(seed, slot), encoding="utf-8") as fh:
            d = json.load(fh)
    except (OSError, ValueError):
        return {}
    return {k: v for k, v in d.items() if isinstance(v, str)} if isinstance(d, dict) else {}


def remember(seed: seeds.Seed, slot: int, **what: str) -> None:
    os.makedirs(seeds.FOLDER, exist_ok=True)
    d = {k: v for k, v in {**remembered(seed, slot), **what}.items() if v}
    paths.write_atomic(_file(seed, slot), json.dumps(d).encode())


def world_of(seed: seeds.Seed, slot: int) -> int:
    """The world that's played here (counted from 0)."""
    n = remembered(seed, slot).get("world", "")
    return int(n) - 1 if n.isdecimal() and 1 <= int(n) <= len(seed.worlds) else 0


def where(seed: seeds.Seed, slot: int) -> Optional[Where]:
    """The host a game joins."""
    d = remembered(seed, slot)
    to = read_invite(d.get("invite", ""))
    if to:
        return to, False
    to = read_invite(f"127.0.0.1:{d.get('port', '')}#{d.get('code', '')}")
    return (to, True) if to else None


def _others_file() -> str:
    return os.path.join(seeds.FOLDER, "others.with")


def others() -> List[Addr]:
    """Where those who've joined us from outside were, the last ones first."""
    try:
        with open(_others_file(), encoding="utf-8") as fh:
            d = json.load(fh)
    except (OSError, ValueError):
        return []
    return [(e[0], e[1]) for e in (d if isinstance(d, list) else []) if isinstance(e, list) and len(e) == 2
            and isinstance(e[0], str) and is_ip(e[0]) and type(e[1]) is int and 0 < e[1] < 65536][:OTHERS]


def let_in(h: Host, text: str) -> bool:
    """Takes the answer that someone who wants to join sent. False if it isn't one to this host's invite."""
    to = read_invite(text)
    at = [a for a in to.at if is_ip(a[0])] if to else []
    if not at or to.code != h.code.upper() or not h.direct or to.at == h.invite.at:
        return False
    new = list(dict.fromkeys(at + others()))[:OTHERS]
    os.makedirs(seeds.FOLDER, exist_ok=True)
    paths.write_atomic(_others_file(), json.dumps(new).encode())
    h.direct.expect(new)
    return True


def host(seed: seeds.Seed, slot: int) -> Host:
    """Hosts a seed. On the port it had the last time if that's free, so invites stay good."""
    d = remembered(seed, slot)
    name = seed.worlds[world_of(seed, slot)].player
    code, found = d.get("code") or new_code(), seeds.Found.for_slot(seed, slot)
    last = int(d["port"]) if d.get("port", "").isdecimal() else PORT
    for port in dict.fromkeys((last, PORT, 0)):
        try:
            h = Host(seed, found, name, code, port, others())
            break
        except (OSError, OverflowError):
            if not port:
                raise
    remember(seed, slot, code=code, port=str(h.port), invite="")
    return h
