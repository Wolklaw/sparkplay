"""Dungeons behind each other's doors.

A game that can do it has DOORS, the dungeons that can change places, in groups, and what one of them
takes when the way to it isn't its own. A door is called after the dungeon that's behind it in the original."""

import random
import re
from typing import Any, Dict, List, Optional

Doors = Dict[str, str]          # which dungeon is behind which door


def rolled(groups: List[List[str]], rng: random.Random) -> Doors:
    out: Doors = {}
    for g in groups:
        out.update(zip(g, rng.sample(g, len(g))))
    return out


def known(groups: List[List[str]], doors: Any) -> Optional[Doors]:
    """The doors as a seed has them, if they can be that way."""
    if not isinstance(doors, dict) or doors.keys() != {d for g in groups for d in g}:
        return None
    if any({str(doors[d]) for d in g} != set(g) for g in groups):
        return None
    return {d: doors[d] for g in groups for d in g}


def behind(text: str, doors: Doors, need: Dict[str, str]) -> str:
    """A game's rules, with those dungeons behind those doors."""
    def line(m: "re.Match[str]") -> str:
        door, rule = m[1].strip(), (m[2] or "").strip()
        dungeon = doors.get(door, door)
        if dungeon == door:
            return m[0]
        return f"> {dungeon} | " + " and ".join(f"({r})" for r in (rule, need[dungeon]) if r)
    return re.sub(r"(?m)^> ([^|\n]+)(?:\|(.*))?$", line, text)
