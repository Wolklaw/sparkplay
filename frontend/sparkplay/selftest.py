"""Headless check: the core library loads, and each given ROM boots and makes frames and sound.
No window is opened."""

import ctypes as C
import hashlib
import sys

from . import TEMPLE, core


def libraries() -> bool:
    """SDL, the 3DS host and the 3DS engine: found and loadable (nothing is started)."""
    from . import retro, sdl
    ok = True
    try:
        sdl.lib()
        print(f"sdl:  {sdl.path()}")
    except OSError as e:
        print(f"FAIL sdl: {e}")
        ok = False
    if TEMPLE:
        return cores() and ok               # it plays N64 and GameCube games only
    try:
        retro.Host()
        print(f"3ds host: {retro.host_library()}")
    except (OSError, AttributeError) as e:
        print(f"FAIL 3ds host: {e}")
        ok = False
    print(f"3ds engine: {retro.engine_library() or 'not installed'}")
    from . import core3ds
    try:
        core3ds.lib()
        print(f"3ds core: {core3ds.library_path()}")
    except (OSError, AttributeError) as e:
        print(f"FAIL 3ds core: {e}")
        ok = False
    ok = cores() and ok
    font = core3ds.font_path()
    print(f"3ds font: {font}" if font else "FAIL 3ds font: sparkfont.bcfnt not found")
    return ok and bool(font)


def cores() -> bool:
    """The N64 and GameCube cores."""
    from . import coregc, core64
    ok = True
    for name, mod in (("n64 core", core64), ("gamecube core", coregc)):
        try:
            mod.lib()
            print(f"{name}: {mod.library_path()}")
        except (OSError, AttributeError) as e:
            print(f"FAIL {name}: {e}")
            ok = False
    return ok


def main(args) -> int:
    if TEMPLE:
        return 0 if libraries() else 1
    lib = core.lib()
    print(f"core: {core.paths.core_library()}")
    ok = libraries()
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
