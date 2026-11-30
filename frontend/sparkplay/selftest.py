"""Headless check: the core library loads, and each given ROM boots and makes frames and sound.
No window is opened."""

import ctypes as C
import hashlib
import sys

from . import core


def main(args) -> int:
    lib = core.lib()
    print(f"core: {core.paths.core_library()}")
    ok = True
    for path in args:
        try:
            c = core.Core(core.read_rom(path))
        except (OSError, ValueError) as e:
            print(f"FAIL {path}: {e}")
            ok = False
            continue
        samples = 0
        for _ in range(300):
            c.run_frame()
            samples += c.audio()[1] // 4
        fb = C.string_at(c.framebuffer(), c.width * c.height * 4)
        state = c.state()
        c.load_state(state)
        print(f"ok   {core.SYSTEM_NAMES.get(c.system, '?'):3} {c.title!r:20} "
              f"frame {hashlib.sha1(fb).hexdigest()[:10]} sound {samples / 300:.0f}/frame "
              f"state {len(state)} B save {len(c.save_data())} B")
        c.close()
    del lib
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
