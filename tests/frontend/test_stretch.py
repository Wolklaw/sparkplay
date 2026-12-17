"""The sound made longer when a game can't keep up (core/stretch.h)."""

import ctypes as C
import math
import unittest

from sparkplay import core64, coregc

N = 800


def tone(start: int, n: int):
    """A steady 220 Hz, the right side half as loud."""
    out = []
    for i in range(start, start + n):
        v = int(8000 * math.sin(2 * math.pi * 220 * i / 48000))
        out += [v, v // 2]
    return out


class Stretch(unittest.TestCase):
    def calls(self):
        for module, name in ((core64, "s64_stretch"), (coregc, "sgc_stretch")):
            if module.available():
                yield getattr(module.lib(), name)

    def run_it(self, call, longer):
        past, out = (C.c_int16 * 2048)(), (C.c_int16 * (2 * (N + 1024)))()
        heard = []
        for k in range(12):
            n = call(past, (C.c_int16 * (2 * N))(*tone(k * N, N)), N, out, longer(k))
            heard.append(list(out[:2 * n]))
        return heard

    def test_untouched(self):
        for call in self.calls():
            heard = sum(self.run_it(call, lambda k: 0), [])
            self.assertEqual(heard, tone(0, 12 * N))

    def test_longer_without_a_click(self):
        for call in self.calls():
            heard = self.run_it(call, lambda k: k >= 4)
            for h in heard[4:]:
                self.assertTrue(N + 240 <= len(h) // 2 <= N + 1024)
            left = sum(heard, [])[0::2]
            steps = max(abs(a - b) for a, b in zip(left, left[1:]))
            self.assertLess(steps, 8000 * 2 * math.pi * 220 / 48000 * 1.25)


if __name__ == "__main__":
    unittest.main()
