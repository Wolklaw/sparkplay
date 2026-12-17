"""Twilight Princess seeds (.patch files): reading one, and the disc's file list with it added."""
import os
import struct
import tempfile
import unittest
import zipfile

from sparkplay import gcseed

FILES = {"mod.rel": b"mod" * 10, "boot.rel": b"boot", "seed.bin": b"TPRMySeed\0" + bytes(40),
         "patch.asm": b"0x80003100:\nu32 0x60000000\nu32 0x1\n\n0x80004000:\nu32 0x4E800020\n"}


class SeedTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def seed(self, name="Tpr-us-MySeed-x.patch", **change):
        path = os.path.join(self.tmp.name, name)
        with zipfile.ZipFile(path, "w") as z:
            for n, data in {**FILES, **change}.items():
                if data is not None:
                    z.writestr(n, data)
        return path

    def test_sniff(self):
        got = gcseed.sniff(self.seed())
        self.assertEqual((got["id"], got["seed"], got["where"]), ("GZ2E01", "MySeed", "us"))
        self.assertEqual(gcseed.sniff(self.seed("Tpr-eu-a-b.patch"))["id"], "GZ2P01")
        self.assertEqual(gcseed.sniff(self.seed("TP-Rando-1.patch"))["id"], "GZ2E01")

    def test_not_a_seed(self):
        self.assertIsNone(gcseed.sniff(self.seed("Tpr-wus-a-b.patch")))       # the Wii's
        self.assertIsNone(gcseed.sniff(self.seed(**{"mod.rel": None})))
        self.assertIsNone(gcseed.sniff(self.seed(**{"seed.bin": b"XYZ"})))
        self.assertIsNone(gcseed.sniff(os.path.join(self.tmp.name, "none.patch")))
        text = os.path.join(self.tmp.name, "text.patch")
        with open(text, "w") as fh:
            fh.write("--- a\n+++ b\n")
        self.assertIsNone(gcseed.sniff(text))

    def test_read(self):
        code, files = gcseed.read(self.seed())
        self.assertEqual(code, {0x80003100: bytes.fromhex("6000000000000001"),
                                0x80004000: bytes.fromhex("4e800020")})
        self.assertEqual(files["boot.rel"], b"boot")

    def test_code_that_means_nothing_is_refused(self):
        for bad in (b"u32 0x1\n", b"0x80003100:\nu16 0x1\n", b"rm -rf\n"):
            with self.assertRaises(ValueError, msg=bad):
                gcseed.read(self.seed(**{"patch.asm": bad}))

    def test_files_added_to_the_disc(self):
        names = b"a.bin\0"
        fst = struct.pack(">III", 1 << 24, 0, 2) + struct.pack(">III", 0, 0x10000, 5) + names
        new, changes, end = gcseed._add_files(fst, {"x": b"hello", "y": b"!"}, 0x20000)
        count = struct.unpack(">I", new[8:12])[0]
        self.assertEqual(count, 5)                       # root, a.bin, the folder, x, y
        e = [struct.unpack(">III", new[i * 12:i * 12 + 12]) for i in range(count)]
        text = new[count * 12:]
        name = [text[w & 0xFFFFFF:].split(b"\0")[0] for w, _a, _b in e]
        self.assertEqual(name[1:], [b"a.bin", b"mod", b"x", b"y"])
        self.assertEqual(e[2], (1 << 24 | 6, 0, 5))
        self.assertEqual([x[1:] for x in e[3:]], [(0x20000, 5), (0x28000, 1)])
        self.assertEqual(changes, [(0x20000, b"hello"), (0x28000, b"!")])
        self.assertEqual(end, 0x30000)
        with self.assertRaises(ValueError):
            gcseed._add_files(fst[:13], {}, 0)


if __name__ == "__main__":
    unittest.main()
