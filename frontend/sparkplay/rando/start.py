"""Starting a seed: which of its worlds, and on which of the player's own games."""

import os
import signal
import sys
import threading
import time
from typing import List, Optional

from .. import APP_NAME, core64, coregc, gcsys, n64, paths
from . import net, play, seed as seeds

# the unchanged game a world is played on: (code, revision), as in the cartridge's header
N64_GAMES = {"oot": n64.OOT_10_US, "mm": n64.MM_US}
# or the disc's ID
GC_GAMES = {"tp": "GZ2E01", "ww": "GZLE01"}
NEEDS = {"oot": "Ocarina of Time for the N64 (USA, version 1.0)", "mm": "Majora's Mask for the N64 (USA)",
         "tp": "Twilight Princess for the GameCube (USA)", "ww": "The Wind Waker for the GameCube (USA)"}


def is_seed_path(path: str) -> bool:
    return path.lower().endswith(seeds.EXT)


def can_play(game: str) -> bool:
    """False for a game this version of Spark Play knows but doesn't play seeds of."""
    return game in play.RUNS and (game in N64_GAMES or game in GC_GAMES)


def no_core(game: str) -> str:
    """The console whose core this copy of Spark Play lacks, where a game needs it."""
    if game in GC_GAMES:
        return "" if coregc.available() else "GameCube"
    return "" if core64.available() else "N64"


def is_for(game: str, info: dict) -> bool:
    """Whether what a file says it is (n64.sniff, gcsys.sniff) is the game a world is played on."""
    if game in GC_GAMES:
        return info.get("id") == GC_GAMES[game] and not info.get("seed")
    want = N64_GAMES.get(game)
    return bool(want) and (info.get("code"), info.get("rev")) == want and info.get("crc") == n64.CRCS[want]


def game_of(info: Optional[dict]) -> Optional[str]:
    """The game of ours that a file is, if seeds can be made of it."""
    return next((g for g in NEEDS if info and can_play(g) and is_for(g, info)), None)


def not_for_seeds(info: dict) -> Optional[str]:
    """For another version of an N64 game seeds are made of, or a changed copy: what they need."""
    code, rev = info.get("code") or "", info.get("rev")
    for game, letters in (("oot", "ZL"), ("mm", "ZS")):
        if code[1:3] == letters and not is_for(game, info):
            if (code, rev) == N64_GAMES[game]:
                return "This is a changed copy of the game. A seed needs the original."
            return f"A seed needs {NEEDS[game]}."
    return None


def find(game: str, dirs: List[str]) -> Optional[str]:
    """The player's own copy of a game, in their game folders."""
    ours, sniff = (gcsys.is_gc_path, gcsys.sniff) if game in GC_GAMES else (n64.is_n64_path, n64.sniff)
    for d in dirs:
        for root, subs, files in os.walk(os.path.expanduser(d)):
            subs.sort()
            for f in sorted(files):
                path = os.path.join(root, f)
                if ours(f) and os.path.isfile(path):
                    info = sniff(path)
                    if info and is_for(game, info):
                        return path
    return None


def own_copy(game: str, settings: dict) -> Optional[str]:
    """The player's own copy of a game: the one they said is it (Temple of Time asks), or one in their game folders."""
    path = settings["roms"].get(game)
    if isinstance(path, str) and os.path.isfile(path):
        info = (gcsys if game in GC_GAMES else n64).sniff(path)
        if info and is_for(game, info):
            return path
    return find(game, settings["rom_dirs"])


def open_seed(path: str) -> Optional[seeds.Seed]:
    """None: couldn't, and why's been said."""
    try:
        return seeds.read(path)
    except (OSError, ValueError) as e:
        why = e.strerror if isinstance(e, OSError) else e
        print(f"spark-play: couldn't read {os.path.basename(path)}: {why}", file=sys.stderr)
        return None


def _answers(host: net.Host) -> None:
    """Lets in whoever's answer is typed."""
    for line in sys.stdin or ():
        if line.strip():
            try:
                ok = net.let_in(host, line)
            except OSError as e:
                print(f"spark-play: couldn't write that down: {e.strerror}", file=sys.stderr)
                continue
            print("Letting them in" if ok else "That isn't an answer to this invite", flush=True)


def host_main(path: str, slot: int) -> int:
    """Hosts a seed without the library, until it's stopped."""
    seed = open_seed(path)
    if not seed:
        return 2
    try:
        host = net.host(seed, slot)
    except OSError as e:
        print(f"spark-play: couldn't host it: {e.strerror}", file=sys.stderr)
        return 1
    going = [True]
    for sig in paths.stop_signals():
        signal.signal(sig, lambda *_: going.clear())
    end = time.monotonic() + 8
    while going and host.direct and not host.direct.asked and time.monotonic() < end:
        time.sleep(0.1)
    print(f"Hosting {seed.name}. The invite: {net.invite(host.invite)}", flush=True)
    if host.direct:
        print(f"Someone who isn't on your network gets an answer from their {APP_NAME}: paste it here.", flush=True)
        threading.Thread(target=_answers, args=(host,), daemon=True).start()
    here: List[str] = []
    while going:
        now = host.names()
        for n in now:
            if n not in here:
                print(f"{n} joined", flush=True)
        for n in here:
            if n not in now:
                print(f"{n} left", flush=True)
        here = now
        time.sleep(0.5)
    host.stop()
    return 0


def main(path: str, world: int, slot: int) -> int:
    """Plays a world of a seed (counted from 1; 0: the one picked in the library)."""
    name = os.path.basename(path)
    seed = open_seed(path)
    if not seed:
        return 2
    world = world or net.world_of(seed, slot) + 1
    if not 1 <= world <= len(seed.worlds):
        print(f"spark-play: {name} has {len(seed.worlds)} worlds", file=sys.stderr)
        return 2
    game = seed.worlds[world - 1].game
    if not can_play(game):
        print(f"spark-play: this version doesn't play {seeds.GAMES[game]} seeds yet", file=sys.stderr)
        return 2
    settings = paths.load_settings()
    rom = own_copy(game, settings)
    if not rom:
        print(f"spark-play: it's played on {NEEDS[game]}, which isn't among your games", file=sys.stderr)
        return 2
    from .. import player64, playergc
    player = playergc if game in GC_GAMES else player64
    code = player.main(rom, slot, settings, (seed, world - 1))
    return 1 if code == player.CANT_OPEN else code
