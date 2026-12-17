"""spark-play                      the library window
spark-play play ROM [ROM ...]    play; several ROMs open one window each
    --link                       cable the windows together (trading, battles); for 3DS
                                 games, open a local room the windows can join
    --slots 1,2                  which save each window uses (default 1, 2, 3, ...); for 3DS
                                 games, which console
spark-play play SEED.sparkseed   play a randomizer seed
    --world 2                    which of its worlds (default: the one picked in the library)
    --slots 2                    which save
spark-play play ROM --original   a Zelda as it was on its console, whatever the settings say
spark-play host SEED.sparkseed   let others join a seed, without the library open
    --slot 2                     which save
spark-play --self-test           load the cores and run each test ROM headless
"""

import argparse
import os
import sys


def main(argv=None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    if argv and argv[0] == "play":
        ap = argparse.ArgumentParser(prog="spark-play play")
        ap.add_argument("roms", nargs="+")
        ap.add_argument("--link", action="store_true")
        ap.add_argument("--slots", default="")
        ap.add_argument("--world", type=int, default=0)
        ap.add_argument("--original", action="store_true")
        a = ap.parse_args(argv[1:])
        if a.original:
            os.environ["SPARK_PLAY_ORIGINAL"] = "1"     # see paths.load_settings
        slots = [int(s) for s in a.slots.split(",") if s.strip().isdigit()]
        if len(a.roms) > 4:
            print("spark-play: four windows at most", file=sys.stderr)
            return 2
        from .rando import start
        if any(start.is_seed_path(r) for r in a.roms):
            if len(a.roms) > 1:
                print("spark-play: a seed is played by itself", file=sys.stderr)
                return 2
            return start.main(a.roms[0], a.world, (slots or [1])[0])
        from . import gcsys, n3ds, n64
        kinds = {"3ds" if n3ds.is_3ds_path(r) else "n64" if n64.is_n64_path(r)
                 else "gc" if gcsys.is_gc_path(r) else "gb" for r in a.roms}
        if kinds == {"3ds"}:
            return n3ds.main(a.roms, slots, a.link)
        if kinds == {"n64"}:
            return n64.main(a.roms, slots, a.link)
        if kinds == {"gc"}:
            return gcsys.main(a.roms, slots, a.link)
        if len(kinds) > 1:
            print("spark-play: 3DS, N64 and GameCube games can't share a session with other systems' "
                  "games", file=sys.stderr)
            return 2
        from . import player
        return player.main(a.roms, slots, a.link)
    if argv and argv[0] == "host":
        ap = argparse.ArgumentParser(prog="spark-play host")
        ap.add_argument("seed")
        ap.add_argument("--slot", type=int, default=1, choices=range(1, 5))
        a = ap.parse_args(argv[1:])
        from .rando import start
        return start.host_main(a.seed, a.slot)
    if len(argv) == 3 and argv[0] == "native-build":       # what native64.start_build runs
        from . import native64
        return native64.build_main(argv[1], argv[2])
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
