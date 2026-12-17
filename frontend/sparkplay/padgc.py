"""The GameCube controller layout on a modern pad, as pad64 is for the N64: which pad input
presses which GameCube button, and the player's own changes, kept in the settings file.

The sticks are the GameCube's sticks (the right one is the C stick) and aren't on the BUTTONS
page. In Twilight Princess, the right stick's click looks around and the left one's puts the iron
boots on and off (if that's turned on), unless they're buttons here. A trigger bound to L or R
passes its travel on, as the GameCube's own do.

The "nintendo_buttons" setting decides the face buttons: on a Nintendo-style pad they press what
they say (A is the right one), otherwise they sit where the GameCube pad has them (A the bottom
one, B left of it)."""

from typing import Dict, List, Optional, Tuple

from . import coregc as cg, pad64

SETTING = "gc_buttons"         # {"pad": {button: [input, ...]}}
KEY = "pad"

BUTTONS: Tuple[Tuple[str, int], ...] = (
    ("A", cg.A), ("B", cg.B), ("X", cg.X), ("Y", cg.Y), ("Z", cg.Z), ("L", cg.L), ("R", cg.R),
    ("START", cg.START),
    ("D-UP", cg.UP), ("D-DOWN", cg.DOWN), ("D-LEFT", cg.LEFT), ("D-RIGHT", cg.RIGHT),
)
BIT = dict(BUTTONS)
NEEDED = ("A", "B", "X", "Y", "Z", "L", "R", "START", "D-UP", "D-DOWN", "D-LEFT", "D-RIGHT")


def default(_layout: str, nintendo: bool) -> Dict[str, List[str]]:
    a, b, x, y = ("east", "south", "north", "west") if nintendo \
        else ("south", "west", "east", "north")
    return {"A": [a], "B": [b], "X": [x], "Y": [y], "Z": ["rb", "lb"], "L": ["lt"], "R": ["rt"],
            "START": ["start"], "D-UP": ["dup"], "D-DOWN": ["ddown"], "D-LEFT": ["dleft"],
            "D-RIGHT": ["dright"]}


def clean(given, nintendo: bool) -> Dict[str, List[str]]:
    """A layout from the settings file, checked as pad64.clean does."""
    if not isinstance(given, dict):
        return default(KEY, nintendo)
    out: Dict[str, List[str]] = {}
    taken = set()
    for name, _bit in BUTTONS:
        got = given.get(name, [])
        keep: List[str] = []
        for src in got if isinstance(got, list) else []:
            if src in pad64.INPUTS and src not in pad64.RSTICK and src not in taken \
                    and len(keep) < pad64.MAX_PER_BUTTON:
                keep.append(src)
                taken.add(src)
        out[name] = keep
    return out


def load(settings, nintendo: bool) -> Dict[str, Dict[str, List[str]]]:
    saved = settings.get(SETTING) if settings is not None and hasattr(settings, "get") else None
    saved = saved if isinstance(saved, dict) else {}
    return {KEY: clean(saved.get(KEY), nintendo)}


def bind(layout: Dict[str, List[str]], name: str, source: str, _which: str = KEY) -> Optional[str]:
    if source in pad64.RSTICK:
        return "THE RIGHT STICK CAN'T BE CHANGED"
    return pad64.bind(layout, name, source, "stick", NEEDED)


def bits(layout: Dict[str, List[str]]) -> Dict[str, int]:
    return pad64.bits(layout, BIT)


def remove_last(layout: Dict[str, List[str]], name: str) -> Optional[str]:
    return pad64.remove_last(layout, name, NEEDED)
