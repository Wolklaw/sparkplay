"""spark-play                      the library window
spark-play play ROM [ROM ...]    play; several ROMs open one window each
    --link                       cable the windows together (trading, battles); for 3DS
                                 games, open a local room the windows can join
    --slots 1,2                  which save each window uses (default 1, 2, 3, ...); for 3DS
                                 games, which console
spark-play --self-test           load the cores and run each test ROM headless
"""

import argparse
import sys


def main(argv=None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    if argv and argv[0] == "play":
        ap = argparse.ArgumentParser(prog="spark-play play")
        ap.add_argument("roms", nargs="+")
        ap.add_argument("--link", action="store_true")
        ap.add_argument("--slots", default="")
        a = ap.parse_args(argv[1:])
        slots = [int(s) for s in a.slots.split(",") if s.strip().isdigit()]
        if len(a.roms) > 4:
            print("spark-play: four windows at most", file=sys.stderr)
            return 2
        from . import n3ds
        kinds = {n3ds.is_3ds_path(r) for r in a.roms}
        if kinds == {True}:
            return n3ds.main(a.roms, slots, a.link)
        if len(kinds) > 1:
            print("spark-play: 3DS games can't share a session with GB or GBA games",
                  file=sys.stderr)
            return 2
        from . import player
        return player.main(a.roms, slots, a.link)
    if argv and argv[0] in ("--self-test", "self-test"):
        from . import selftest
        return selftest.main(argv[1:])
    if argv and argv[0] in ("-h", "--help"):
        print(__doc__)
        return 0
    from . import library
    return library.main()


if __name__ == "__main__":
    sys.exit(main())
