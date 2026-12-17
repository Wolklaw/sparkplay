"""Connecting two homes without setting up either's router.

A router lets in only what it's seen asked for. So both sides send to each other, over UDP, from
the port they told each other about: each router then takes what comes from the other side as an
answer. How the outside sees that port is asked of a public STUN server, which is told nothing.

What goes through is a stream, as TCP's is, handed over as one end of a socket pair: net.py needn't
know which of the two it has. Packets are signed with the host's code, and any that aren't are
left unanswered."""

import hashlib
import hmac
import ipaddress
import os
import queue
import select
import socket
import struct
import threading
import time
from typing import Callable, Dict, List, Optional, Tuple

Addr = Tuple[str, int]

STUN: Tuple[Addr, ...] = (("stun.cloudflare.com", 3478), ("stun.l.google.com", 19302))
COOKIE = 0x2112A442
STUN_SOON, STUN_TRIES, STUN_LATER = 1.0, 5, 120.0

PUNCH, OPEN, OPENED, DATA, END, RESET = range(6)
TAG, ID = 8, 8
HEAD = struct.Struct(">BB8sII")     # what, whether it's from the host, which stream, its number, and the next wanted
MOST = 1100                         # bytes of the stream in a packet
WINDOW = 64                         # packets that are on their way at once
KNOCK, KNOCK_FOR = 0.4, 10.0        # seconds between tries to reach a host, and before giving up
PUNCHES = 1.0                       # seconds between openings of the router for those expected
SLOWEST = 2.0                       # seconds before sending again, at most
SILENT = 25.0                       # seconds without a packet before a stream's over (net.py gives up sooner)
LINKS = 32
HELD = 24 << 20                     # bytes that net.py hasn't taken yet


def is_public(host: str) -> bool:
    try:
        return ipaddress.ip_address(host).is_global
    except ValueError:
        return False


def ask(tid: bytes) -> bytes:
    """A STUN request."""
    return struct.pack(">HHI", 1, 0, COOKIE) + tid


def answer(packet: bytes, tid: bytes) -> Optional[Addr]:
    """Where a STUN server says the request came from."""
    if len(packet) < 20 or packet[:2] != b"\x01\x01" or packet[4:8] != COOKIE.to_bytes(4, "big") \
            or packet[8:20] != tid:
        return None
    at = 20
    while at + 4 <= len(packet):
        kind, n = struct.unpack_from(">HH", packet, at)
        v = packet[at + 4:at + 4 + n]
        if kind == 0x20 and n == 8 and len(v) == 8 and v[1] == 1:
            port = int.from_bytes(v[2:4], "big") ^ COOKIE >> 16
            return socket.inet_ntoa((int.from_bytes(v[4:], "big") ^ COOKIE).to_bytes(4, "big")), port
        at += 4 + (n + 3 & ~3)
    return None


class Link:
    """One stream, as the thread of Direct sees it."""

    def __init__(self, ident: bytes, at: List[Addr], pipe: socket.socket):
        self.ident, self.at, self.pipe = ident, at, pipe
        pipe.setblocking(False)
        self.open = False
        self.opened = threading.Event()
        self.knocked = 0.0
        self.heard = time.monotonic()
        # what's sent: each packet that hasn't been taken yet, with when it was sent and how often
        self.out: Dict[int, list] = {}
        self.next_out = 0
        self.ended = False                  # net.py's end is closed, and the other side's been told so
        self.rtt = 0.15
        # what's come
        self.next_in = 0
        self.early: Dict[int, Tuple[int, bytes]] = {}
        self.held = bytearray()
        self.end_in = False                 # nothing more comes
        self.shut = False
        self.owes = False                   # an answer

    @property
    def over(self) -> bool:
        return self.ended and not self.out and self.shut


class Direct:
    """A UDP port that streams go through. A host's says who's expected, and is handed the streams
    they open (take); whoever joins dials."""

    def __init__(self, port: int, code: str, take: Optional[Callable[[socket.socket], None]] = None,
                 stun: Optional[Tuple[Addr, ...]] = None):
        self.key = hashlib.sha256(b"spark play direct " + code.upper().encode()).digest()
        self.take, self.host = take, take is not None
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            self.sock.bind(("", port))
        except OSError:
            self.sock.close()
            raise
        self.sock.setblocking(False)
        self.port: int = self.sock.getsockname()[1]
        self.public: Optional[Addr] = None      # how the outside sees the port
        self.varies = False                     # it looks different to everyone: this way won't work
        self.asked = False                      # the STUN servers have answered, or won't
        self.expected: List[Addr] = []          # whoever's to be let in
        self.links: Dict[bytes, Link] = {}
        self.todo: "queue.SimpleQueue[Callable[[], None]]" = queue.SimpleQueue()
        self.bell, self.ring = socket.socketpair()
        self.bell.setblocking(False)
        self.ring.setblocking(False)
        self.closed = False
        self.punched = 0.0
        self.servers: List[Addr] = []
        self.seen: Dict[Addr, Addr] = {}
        self.tid, self.tries, self.stun_at = os.urandom(12), 0, 0.0
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()
        threading.Thread(target=self._names, args=(STUN if stun is None else stun,), daemon=True).start()

    # ── for the other threads ──
    def close(self) -> None:
        self.closed = True
        self._wake()
        if threading.current_thread() is not self.thread:
            self.thread.join(2)

    def expect(self, at: List[Addr]) -> None:
        """Lets those at these addresses in."""
        def do():
            self.expected = list(dict.fromkeys(at))[:LINKS]
            self.punched = 0.0
        self._do(do)

    def dial(self, at: List[Addr], wait: float = KNOCK_FOR,
             stop: Optional[threading.Event] = None) -> Optional[socket.socket]:
        """A stream to the host at one of the addresses, or None."""
        ours, pipe = socket.socketpair()
        link = Link(os.urandom(ID), list(at), pipe)

        def add():
            self.links[link.ident] = link
        self._do(add)
        end = time.monotonic() + wait
        while not link.opened.wait(0.1):
            if time.monotonic() > end or self.closed or (stop and stop.is_set()):
                self._do(lambda: self._drop(link))
                ours.close()
                return None
        return ours

    def _do(self, what: Callable[[], None]) -> None:
        self.todo.put(what)
        self._wake()

    def _wake(self) -> None:
        try:
            self.ring.send(b"\0")
        except OSError:
            pass                            # it's awake, or gone

    def _names(self, servers: Tuple[Addr, ...]) -> None:
        got: List[Addr] = []
        for host, port in servers:
            try:
                got.append(socket.getaddrinfo(host, port, socket.AF_INET, socket.SOCK_DGRAM)[0][4][:2])
            except OSError:
                pass

        def do():
            self.servers = got
            self.asked = not got
        self._do(do)

    # ── its own thread ──
    def _run(self) -> None:
        try:
            while not self.closed:
                self._turn()
            for link in list(self.links.values()):      # what was said last still goes out
                self._read_pipe(link)
                self._send(RESET if link.ended else END, link, link.next_out)
        finally:
            self.closed = True
            for link in list(self.links.values()):
                self._drop(link)
            for s in (self.sock, self.bell, self.ring):
                s.close()

    def _turn(self) -> None:
        while True:
            try:
                self.todo.get_nowait()()
            except queue.Empty:
                break
        self._chores(time.monotonic())
        links = list(self.links.values())
        reads = [self.sock, self.bell] + [k.pipe for k in links
                                          if k.open and not k.ended and len(k.out) < WINDOW]
        writes = [k.pipe for k in links if k.held]
        try:
            ready, free, _ = select.select(reads, writes, [], 0.05 if links else 0.25)
        except (OSError, ValueError):
            ready, free = [], []
            time.sleep(0.05)
        if self.bell in ready:
            try:
                self.bell.recv(4096)
            except OSError:
                pass
        if self.sock in ready:
            for _ in range(256):
                try:
                    packet, at = self.sock.recvfrom(4096)
                except BlockingIOError:
                    break
                except OSError:             # Windows tells of a packet that wasn't let in this way
                    continue
                self._got(packet, at[:2])
        for link in links:
            if link.pipe in free:
                self._write_pipe(link)
            if link.pipe in ready:
                self._read_pipe(link)
            if link.owes:
                self._send(DATA, link, link.next_out)
                link.owes = False

    def _chores(self, now: float) -> None:
        if self.servers and now >= self.stun_at:
            if self.tries >= STUN_TRIES:
                self.asked, self.tries, self.stun_at = True, 0, now + STUN_LATER
                self.seen.clear()
            else:
                self.tries += 1
                self.stun_at = now + STUN_SOON
                for s in self.servers:
                    if s not in self.seen:
                        self._raw(ask(self.tid), s)
        if self.host and self.expected and now - self.punched >= PUNCHES:
            self.punched = now
            for at in self.expected:
                self._raw(self._pack(PUNCH, bytes(ID), 0, 0), at)
        for link in list(self.links.values()):
            if now - link.heard > SILENT and (self.host or link.open) or link.over:
                self._drop(link)
            elif not link.open:
                if now - link.knocked >= KNOCK:
                    link.knocked = now
                    for at in link.at:
                        self._raw(self._pack(OPEN, link.ident, 0, 0), at)
            else:
                for n, p in link.out.items():
                    again = min(SLOWEST, max(0.1, 2 * link.rtt) * 2 ** p[3])
                    if now - p[2] >= again:
                        p[2], p[3] = now, p[3] + 1
                        self._send(p[0], link, n, p[1])

    def _raw(self, packet: bytes, at: Addr) -> None:
        try:
            self.sock.sendto(packet, at)
        except (OSError, OverflowError):
            pass                            # it's as good as lost on the way

    def _pack(self, what: int, ident: bytes, n: int, want: int, data: bytes = b"") -> bytes:
        body = HEAD.pack(what, self.host, ident, n & 0xFFFFFFFF, want & 0xFFFFFFFF) + data
        return hmac.digest(self.key, body, "sha256")[:TAG] + body

    def _send(self, what: int, link: Link, n: int, data: bytes = b"") -> None:
        if link.at:
            self._raw(self._pack(what, link.ident, n, link.next_in, data), link.at[0])

    def _got(self, packet: bytes, at: Addr) -> None:
        if at in self.servers:
            seen = answer(packet, self.tid)
            if seen:
                self._seen(at, seen)
            return
        if len(packet) < TAG + HEAD.size:
            return
        body = packet[TAG:]
        if not hmac.compare_digest(packet[:TAG], hmac.digest(self.key, body, "sha256")[:TAG]):
            return
        what, from_host, ident, n, want = HEAD.unpack_from(body)
        if bool(from_host) == self.host:
            return                          # one of ours, sent back
        data = body[HEAD.size:]
        if what == PUNCH:
            for k in self.links.values():
                if not k.open and at not in k.at and len(k.at) < LINKS:
                    k.at.append(at)
            return
        link = self.links.get(ident)
        if not link and what == OPEN and self.take:
            link = self._welcome(ident, at)
        if not link:
            if what in (DATA, END):
                self._raw(self._pack(RESET, ident, 0, 0), at)
            return
        link.heard = time.monotonic()
        link.at = [at]
        if what == RESET:
            self._drop(link)
            return
        if not link.open:
            link.open = True
            link.opened.set()
        if what == OPEN:
            self._send(OPENED, link, 0)
        elif what in (DATA, END):
            self._taken(link, want)
            if what == END or data:
                link.owes = True
                if 0 <= n - link.next_in < WINDOW and len(link.held) < HELD:
                    link.early[n] = (what, data)
                while link.next_in in link.early:
                    kind, d = link.early.pop(link.next_in)
                    link.next_in += 1
                    link.held += d
                    link.end_in = link.end_in or kind == END
                self._write_pipe(link)

    def _seen(self, server: Addr, seen: Addr) -> None:
        self.seen[server] = seen
        self.public = seen
        if len(self.seen) >= len(self.servers):
            self.varies = len(set(self.seen.values())) > 1
            self.asked, self.tries, self.stun_at = True, 0, time.monotonic() + STUN_LATER
            self.seen = {}

    def _welcome(self, ident: bytes, at: Addr) -> Optional[Link]:
        if len(self.links) >= LINKS:
            return None
        ours, pipe = socket.socketpair()
        link = self.links[ident] = Link(ident, [at], pipe)
        link.open = True
        self.take(ours)
        return link

    def _taken(self, link: Link, want: int) -> None:
        """The other side has everything before this."""
        now = time.monotonic()
        for n in [n for n in link.out if n < want]:
            p = link.out.pop(n)
            if not p[3]:
                link.rtt += (now - p[2] - link.rtt) / 8

    def _put(self, link: Link, what: int, data: bytes) -> None:
        link.out[link.next_out] = [what, data, time.monotonic(), 0]
        self._send(what, link, link.next_out, data)
        link.next_out += 1
        link.owes = False

    def _read_pipe(self, link: Link) -> None:
        while len(link.out) < WINDOW and not link.ended:
            try:
                data = link.pipe.recv(MOST)
            except BlockingIOError:
                return
            except OSError:
                data = b""
            self._put(link, DATA if data else END, data)
            link.ended = not data

    def _write_pipe(self, link: Link) -> None:
        try:
            while link.held:
                del link.held[:link.pipe.send(link.held[:65536])]
        except BlockingIOError:
            return
        except OSError:                     # net.py's closed it, and doesn't care
            link.held.clear()
        if link.end_in and not link.shut:
            link.shut = True
            try:
                link.pipe.shutdown(socket.SHUT_WR)
            except OSError:
                pass

    def _drop(self, link: Link) -> None:
        if self.links.get(link.ident) is link:
            del self.links[link.ident]
        link.pipe.close()
