"""The native code cache's stamp: what it covers (frontend/sparkplay/native64.py)."""
import hashlib
import os
import pathlib
import tempfile
import unittest
import zipfile
from unittest import mock

from sparkplay import fetch, native64


class RecHeaders(unittest.TestCase):
    def test_include_tree(self):
        root = native64.tool_root()
        if not root:
            self.skipTest("no source tree")
        got = {os.path.relpath(f, os.path.join(root, "core")) for f in native64._rec_headers(os.path.join(root, "core"))}
        # what the translated code is compiled against, followed through its includes
        for need in ("n64/vr4300_rec.h", "n64/n64.h", "n64/vr4300.h", "n64/rsp.h", "n64/rdp.h"):
            self.assertIn(need, got)
        # an enhancement's header is not part of it: changing one keeps the translations
        self.assertNotIn("n64/oot_enh.h", got)
        self.assertTrue(all(os.path.exists(os.path.join(root, "core", f)) for f in got))


class Fetch(unittest.TestCase):
    """The compiler, on Windows."""

    def test_safe_rel(self):
        self.assertEqual(fetch.safe_rel("a/./b\\c"), "a/b/c")
        for bad in ("/etc/passwd", "../x", "a/../../x", "C:/x", ""):
            self.assertIsNone(fetch.safe_rel(bad), bad)

    def get(self, checksum=None):
        """What a download of a small zip leaves in TOOLS."""
        with tempfile.TemporaryDirectory() as d, mock.patch.object(fetch.paths, "TOOLS", os.path.join(d, "tools")):
            src = os.path.join(d, "x.zip")
            with zipfile.ZipFile(src, "w") as z:
                for name in ("w/bin/gcc.exe", "w/doc/skipped", "../out"):
                    z.writestr(name, "x")
            with open(src, "rb") as fh:
                right = hashlib.sha256(fh.read()).hexdigest()
            try:
                fetch.program("it", "it", pathlib.Path(src).as_uri(), checksum or right, lambda rel: "doc" in rel)
            finally:
                left = sorted(os.path.relpath(os.path.join(p, f), os.path.join(d, "tools")).replace(os.sep, "/")
                              for p, _, files in os.walk(os.path.join(d, "tools")) for f in files)
                self.assertEqual(sorted(os.listdir(d)), ["tools", "x.zip"])
                self.left = left

    def test_unpacked(self):
        self.get()
        self.assertEqual(self.left, ["it/w/bin/gcc.exe"])

    def test_another_file(self):
        with self.assertRaises(fetch.FetchError):
            self.get("0" * 64)
        self.assertEqual(self.left, [])


class Prune(unittest.TestCase):
    def run_prune(self, names, keep):
        """names: oldest first. What's left after a build of keep."""
        with tempfile.TemporaryDirectory() as d, mock.patch.object(native64, "DIR", d), \
                mock.patch.object(native64, "stamp", lambda: "new"):
            for i, n in enumerate(names):
                path = os.path.join(d, n)
                open(path, "w").close()
                os.utime(path, (1000 + i, 1000 + i))
            native64._prune(keep)
            return set(os.listdir(d))

    def test_seeds_never_cost_a_game(self):
        games = [g + "-new.so" for g in sorted(native64.GAMES)]
        seeds = [f"seed{i}-new.so" for i in range(5)]
        left = self.run_prune(games + seeds, "seed4")
        self.assertEqual(left, set(games) | set(seeds[2:]))

    def test_the_new_build_stays(self):
        seeds = [f"seed{i}-new.so" for i in range(5)]
        self.assertIn("seed0-new.so", self.run_prune(seeds, "seed0"))

    def test_old_converter(self):
        game = sorted(native64.GAMES)[0]
        left = self.run_prune([game + "-old.so", game + "-new.so", "seed0-old.so", "seed0-new.so"], "seed0")
        self.assertEqual(left, {game + "-new.so", "seed0-new.so"})


if __name__ == "__main__":
    unittest.main()
