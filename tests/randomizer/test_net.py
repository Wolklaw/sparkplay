"""Playing a seed with others (rando/net.py): real connections, on this computer."""

import json
import os
import queue
import random
import socket
import tempfile
import threading
import time
import unittest
from unittest import mock

from sparkplay.rando import direct, net, seed as seeds


def two() -> seeds.Seed:
    return seeds.Seed("Two", "abc123", [
        seeds.World("Ann", "oot", {}, {"A": (1, "Bow"), "B": (0, "Bow"), "C": (1, "Bombs")}),
        seeds.World("Bob", "oot", {}, {"A": (0, "Hookshot"), "B": (1, "Hookshot")})])


def until(fn, secs=8.0):
    end = time.monotonic() + secs
    while time.monotonic() < end:
        if fn():
            return True
        time.sleep(0.02)
    return False


def at(host, port, code):
    return net.Invite(((host, port),), code)


class Case(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.dir, self.seed, self.open = d.name, two(), []
        keep = seeds.FOLDER, net.AGAIN
        seeds.FOLDER, net.AGAIN = d.name, 0.2
        self.addCleanup(lambda: (setattr(seeds, "FOLDER", keep[0]), setattr(net, "AGAIN", keep[1])))
        p = mock.patch.object(direct, "STUN", ())   # nothing's asked of anyone
        p.start()
        self.addCleanup(p.stop)

    def found(self, who):
        f = seeds.Found(self.seed, os.path.join(self.dir, who + ".found"))
        f.read()
        return f

    def host(self, port=0, code="GOODCODE"):
        h = net.Host(self.seed, self.found("Ann"), "Ann", code, port)
        self.addCleanup(h.stop)
        return h

    def guest(self, port, code="GOODCODE", name="Bob"):
        g = net.Guest(self.seed, self.found(name), lambda: (at("127.0.0.1", port, code), False), name)
        self.addCleanup(g.stop)
        return g

    def has(self, who, *want):
        return until(lambda: set(self.found(who).order) == set(want))


class Together(Case):
    def test_whats_found_before_and_during_gets_to_everyone(self):
        self.found("Ann").add(0, "A")
        self.found("Bob").add(1, "B")
        h = self.host()
        self.guest(h.port)
        self.guest(h.port, name="Cy")
        for who in ("Ann", "Bob", "Cy"):
            self.assertTrue(self.has(who, (0, "A"), (1, "B")), who)
        self.found("Bob").add(1, "A")       # as the game does, in its own list
        for who in ("Ann", "Bob", "Cy"):
            self.assertTrue(self.has(who, (0, "A"), (1, "B"), (1, "A")), who)
        self.assertEqual(self.found("Bob").received(1), [(0, "Bow")])

    def test_order_here_never_changes(self):
        """A save counts what it's had from the others: that mustn't mean other things later."""
        b = self.found("Bob")
        b.add(0, "C")
        self.found("Ann").add(0, "A")
        self.found("Ann").add(0, "C")
        self.guest(self.host().port)
        self.assertTrue(self.has("Bob", (0, "C"), (0, "A")))
        self.assertEqual(self.found("Bob").order, [(0, "C"), (0, "A")])

    def test_host_goes_and_comes_back(self):
        h = self.host()
        g = self.guest(h.port)
        self.assertTrue(until(lambda: g.on))
        h.stop()
        self.assertTrue(until(lambda: not g.on))
        self.found("Bob").add(1, "A")
        h = self.host(h.port)
        self.assertTrue(self.has("Ann", (1, "A")))
        self.assertTrue(until(lambda: g.on))

    def test_found_just_before_closing(self):
        h = self.host()
        g = self.guest(h.port)
        self.assertTrue(until(lambda: g.on))
        self.found("Bob").add(1, "A")
        g.stop()
        self.assertTrue(self.has("Ann", (1, "A")))

    def test_who_is_here(self):
        h = self.host()
        g = self.guest(h.port)
        self.assertTrue(until(lambda: g.here == ["Ann", "Bob"]))
        c = self.guest(h.port, name="Cy")
        self.assertTrue(until(lambda: "Cy joined" in g.news))
        self.assertEqual(h.names(), ["Bob", "Cy"])
        c.stop()
        self.assertTrue(until(lambda: "Cy left" in g.news))


class Getting(Case):
    def test_the_seed_comes_from_the_host(self):
        got = net.get_seed(at("127.0.0.1", self.host().port, "goodcode"))
        self.assertEqual(got.dump(), self.seed.dump())

    def test_wrong_code(self):
        h = self.host()
        with self.assertRaises(net.Refused):
            net.get_seed(at("127.0.0.1", h.port, "BADCODE"))
        g = self.guest(h.port, "BADCODE")
        self.assertTrue(until(lambda: g.state == "REFUSED"))
        self.assertEqual(h.names(), [])

    def test_another_seed(self):
        h = self.host()
        with self.assertRaises(net.Refused):
            net.reach(at("127.0.0.1", h.port, "GOODCODE"), "other", "Bob")

    def test_nobody_there(self):
        with socket.create_server(("127.0.0.1", 0)) as s:
            port = s.getsockname()[1]
        with self.assertRaises(net.Gone):
            net.get_seed(at("127.0.0.1", port, "GOODCODE"))


class Nonsense(Case):
    """Anyone can send the host anything: it has to carry on."""

    def raw(self, h, *lines, code=None):
        wire = net.Wire(socket.create_connection(("127.0.0.1", h.port), timeout=5))
        self.addCleanup(wire.close)
        salt = wire.read(5)["salt"]
        if code:
            wire.send(proof=net.proof(code, salt), seed=self.seed.id, name=["x"])
        for x in lines:
            try:
                wire.sock.sendall(x)
            except OSError:
                break
        return wire

    def shut(self, wire):
        try:
            while True:
                self.assertIsNotNone(wire.read(8), "still open")
        except net.Gone:
            pass

    def test_before_the_code(self):
        h = self.host()
        for x in (b"hello\n", b"[]\n", b"{}\n", b'{"proof":5}\n', b"\xff\xfe\n", b"[" * 4000 + b"\n",
                  b"x" * 200000, '{"proof":"é"}\n'.encode()):
            self.shut(self.raw(h, x))
        self.assertTrue(until(lambda: not h.wires))
        self.guest(h.port)
        self.assertTrue(until(lambda: h.names() == ["Bob"]))

    def test_after_the_code(self):
        h = self.host()
        bad = [[9, "A"], [0, "Z"], [-1, "A"], ["0", "A"], [True, "A"], [0, ["A"]], 4, None, [0], {}]
        w = self.raw(h, json.dumps({"found": bad + [[1, "A"]], "here": 4}).encode() + b"\n",
                     b'{"found": 7}\n', code="GOODCODE")
        self.assertTrue(self.has("Ann", (1, "A")))
        self.assertEqual(h.names(), ["?"])
        w.sock.sendall(b"nope\n")
        self.shut(w)


class Invites(unittest.TestCase):
    def test_there_and_back(self):
        for want in (at("192.168.1.5", net.PORT, "ABCD2345"), at("example.org", 99, "X"), at("fe80::1", net.PORT, "X"),
                     at("fe80::1", 1234, "X"), net.Invite((("1.2.3.4", 5), ("fe80::1", 6), ("b", net.PORT)), "X")):
            self.assertEqual(net.read_invite(net.invite(want)), want)
        self.assertEqual(net.read_invite("  1.2.3.4 # abcd \n"), at("1.2.3.4", net.PORT, "ABCD"))

    def test_what_isnt_one(self):
        for x in ("", "#", "a", "a#", "#ABC", "a:0#B", "a:x#B", "a:99999#B", "[::1]x#B", "a#B C!", "a:²#B", "a,#B", ",#B"):
            self.assertIsNone(net.read_invite(x), x)


class Remembering(Case):
    def test_kept_for_each_save(self):
        self.assertEqual((net.remembered(self.seed, 1), net.world_of(self.seed, 1), net.where(self.seed, 1)),
                         ({}, 0, None))
        net.remember(self.seed, 1, world="2", invite="a#B")
        self.assertEqual(net.world_of(self.seed, 1), 1)
        self.assertEqual(net.where(self.seed, 1), (at("a", net.PORT, "B"), False))
        self.assertEqual(net.remembered(self.seed, 2), {})
        net.remember(self.seed, 1, invite="", world="9")
        self.assertEqual(net.remembered(self.seed, 1), {"world": "9"})
        self.assertEqual(net.world_of(self.seed, 1), 0)

    def test_hosting_again_is_the_same_invite(self):
        with mock.patch.object(net, "PORT", 0):
            a = net.host(self.seed, 1)
            a.stop()
            b = net.host(self.seed, 1)
            self.addCleanup(b.stop)
        self.assertEqual((a.port, a.code), (b.port, b.code))
        self.assertEqual(net.where(self.seed, 1), (at("127.0.0.1", a.port, a.code), True))

    def test_the_hosts_own_game(self):
        with mock.patch.object(net, "PORT", 0):
            h = net.host(self.seed, 1)
            self.addCleanup(h.stop)
        g = net.Guest(self.seed, seeds.Found.for_slot(self.seed, 1), lambda: net.where(self.seed, 1), "Ann")
        self.addCleanup(g.stop)
        self.assertTrue(until(lambda: g.state == "HOSTING" and g.here == ["Ann"]))
        h.stop()
        self.assertTrue(until(lambda: g.state == "NOT CONNECTED"))
        self.assertEqual(g.news, [])


class Bad(direct.Direct):
    """Over a connection that loses a third of what's sent, and sends some twice or late."""

    def __init__(self, *a, **kw):
        self.dice, self.late = random.Random(7), []
        super().__init__(*a, **kw)

    def _raw(self, packet, at):
        if self.dice.random() < 0.33:
            return
        self.late.append((packet, at))
        if self.dice.random() < 0.8:
            for p in reversed(self.late):
                super()._raw(*p)
            if self.dice.random() < 0.9:
                self.late.clear()


class Straight(Case):
    """The way between two homes."""

    def pair(self, kind=direct.Direct, code="GOODCODE"):
        got = queue.Queue()
        h = kind(0, "GOODCODE", got.put, stun=())
        g = kind(0, code, stun=())
        self.addCleanup(h.close)
        self.addCleanup(g.close)
        return h, g, got

    def ends(self, kind=direct.Direct):
        h, g, got = self.pair(kind)
        a = g.dial([("127.0.0.1", h.port)])
        b = got.get(timeout=5)
        for s in a, b:
            s.settimeout(20)
            self.addCleanup(s.close)
        return a, b, h, g

    def read(self, s, n):
        out = b""
        while len(out) < n:
            d = s.recv(65536)
            if not d:
                break
            out += d
        return out

    def test_both_ways_and_the_end(self):
        for kind in direct.Direct, Bad:
            a, b, h, g = self.ends(kind)
            big = random.Random(1).randbytes(150_000)
            t = threading.Thread(target=a.sendall, args=(big,))
            t.start()
            b.sendall(b"hello")
            self.assertEqual(self.read(a, 5), b"hello")
            self.assertEqual(self.read(b, len(big)), big)
            t.join()
            a.sendall(b"last")
            a.close()
            self.assertEqual(self.read(b, 99), b"last")
            b.close()
            self.assertTrue(until(lambda: not h.links and not g.links, 30))

    def test_one_side_going_away(self):
        a, b, h, g = self.ends()
        g.close()
        self.assertEqual(b.recv(9), b"")

    def test_not_without_the_code(self):
        h, g, got = self.pair(code="OTHER")
        self.assertIsNone(g.dial([("127.0.0.1", h.port)], 1))
        self.assertTrue(got.empty() and not h.links)
        self.assertTrue(until(lambda: not g.links))

    def test_nonsense(self):
        h, g, got = self.pair()
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(s.close)
        for x in (b"", b"x", b"x" * 26, b"x" * 2000, g._pack(direct.DATA, b"12345678", 5, 5, b"hi"),
                  h._pack(direct.OPEN, b"12345678", 0, 0), g._pack(99, b"12345678", 0, 0)):
            s.sendto(x, ("127.0.0.1", h.port))
        self.assertIsNotNone(g.dial([("127.0.0.1", h.port)]))
        self.assertEqual(len(h.links), 1)

    def test_the_host_knocks_first(self):
        """Whoever joins may hear from the host at another address than the invite's."""
        h, g, got = self.pair()
        h.expect([("127.0.0.1", g.port)])
        self.assertIsNotNone(g.dial([("127.0.0.1", 9)]))

    def test_how_the_outside_sees_us(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.bind(("127.0.0.1", 0))
            d = direct.Direct(0, "X", stun=(("127.0.0.1", s.getsockname()[1]),))
            self.addCleanup(d.close)
            packet, who = s.recvfrom(99)
            mixed = bytes(x ^ y for x, y in zip(bytes((8, 8, 4, 4)), b"\x21\x12\xa4\x42"))
            say = b"\x80\x22\0\5hello\0\0\0" + b"\0\x20\0\x08\0\1" + (999 ^ 0x2112).to_bytes(2, "big") + mixed
            for tid in os.urandom(12), packet[8:20]:
                s.sendto(b"\1\1" + len(say).to_bytes(2, "big") + packet[4:8] + tid + say, who)
            self.assertTrue(until(lambda: d.asked))
            self.assertEqual((d.public, d.varies), (("8.8.4.4", 999), False))

    def test_a_seed_played_over_it(self):
        with mock.patch.object(net.socket, "create_connection", side_effect=OSError):      # no TCP from outside
            with mock.patch.object(net, "PORT", 0):
                h = net.host(self.seed, 1)
                self.addCleanup(h.stop)
            to = at("127.0.0.1", h.port, h.code)
            d = net.door(h.code)
            self.addCleanup(d.close)
            self.assertEqual(net.get_seed(to, d).id, self.seed.id)
            g = net.Guest(self.seed, self.found("Bob"), lambda: (to, False), "Bob")
            self.addCleanup(g.stop)
            self.assertTrue(until(lambda: g.state == "CONNECTED" and h.names() == ["Bob"]))
            self.found("Bob").add(0, "A")
            self.assertTrue(until(lambda: h.found.order == [(0, "A")]))
            g.stop()
            self.assertTrue(until(lambda: h.names() == []))

    def test_letting_someone_in(self):
        with mock.patch.object(net, "PORT", 0):
            h = net.host(self.seed, 1)
            self.addCleanup(h.stop)
        for x in ("", "1.2.3.4#NOTTHIS", "example.org#" + h.code, net.invite(h.invite)):
            self.assertFalse(net.let_in(h, x), x)
        self.assertTrue(net.let_in(h, f"1.2.3.4:5,192.168.0.2#{h.code.lower()}"))
        self.assertTrue(net.let_in(h, f"1.2.3.4:6#{h.code}"))
        self.assertEqual(net.others(), [("1.2.3.4", 6), ("1.2.3.4", 5), ("192.168.0.2", net.PORT)])
        self.assertTrue(until(lambda: h.direct.expected == net.others()))


if __name__ == "__main__":
    unittest.main()
