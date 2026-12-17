"""The N64 controller layout on a modern pad: which pad input presses which N64 button, the two
default layouts (right stick as the C buttons, or as the free camera), and the player's own
changes, kept in the settings file.

Plain data, so it can be checked without a window or a pad. player64 turns a layout into the
table it reads input with (bits()), and the pause menu's BUTTONS page edits it (bind()).

Pad inputs are named by position, as SDL reports them: "south" is the bottom face button
(A on an Xbox pad, B on a Nintendo one). names() turns them into what's printed on the pad.

The "nintendo_buttons" setting the other players use (the right face button is A) decides the
default A and B: on a Nintendo-style pad A is the right button and B the bottom one, as Nintendo
Switch Online's N64 games have them. Otherwise A is the bottom button and B the left one, where
they sit on the N64 pad."""

from typing import Dict, List, Optional, Tuple

from . import core64 as c64

SETTING = "n64_buttons"        # {"stick": {button: [input, ...]}, "camera": {...}}
LAYOUTS = ("stick", "camera")  # free camera off / on
MAX_PER_BUTTON = 2

# the N64 buttons, in the order the BUTTONS page lists them: (name, bit)
BUTTONS: Tuple[Tuple[str, int], ...] = (
    ("A", c64.A), ("B", c64.B), ("Z", c64.Z), ("R", c64.R), ("L", c64.L), ("START", c64.START),
    ("C-UP", c64.CUP), ("C-DOWN", c64.CDOWN), ("C-LEFT", c64.CLEFT), ("C-RIGHT", c64.CRIGHT),
    ("D-UP", c64.DUP), ("D-DOWN", c64.DDOWN), ("D-LEFT", c64.DLEFT), ("D-RIGHT", c64.DRIGHT),
)
BIT = dict(BUTTONS)
# the ones a game can't do without: never left with nothing on the pad
NEEDED = ("A", "B", "Z", "R", "START", "C-UP", "C-DOWN", "C-LEFT", "C-RIGHT")

# pad inputs: SDL buttons by number, the triggers, the right stick's four ways
FACE = ("south", "east", "west", "north")
SDL_BUTTON = {"south": 0, "east": 1, "west": 2, "north": 3, "back": 4, "start": 6,
              "l3": 7, "r3": 8, "lb": 9, "rb": 10,
              "dup": 11, "ddown": 12, "dleft": 13, "dright": 14}
BUTTON_INPUT = {v: k for k, v in SDL_BUTTON.items()}
TRIGGERS = ("lt", "rt")
RSTICK = ("rs_up", "rs_down", "rs_left", "rs_right")
INPUTS = tuple(SDL_BUTTON) + TRIGGERS + RSTICK


def default(layout: str, nintendo: bool) -> Dict[str, List[str]]:
    """The layout a new player gets. The right stick is the C buttons, or with the free camera
    the camera: then the item buttons (C-Left, C-Down, C-Right) go on the two face buttons A and
    B leave free and the right shoulder, C-Up (first person) on the right stick's click, and the
    D-pad, which OoT and MM don't use, is all four C buttons as well."""
    a, b = ("east", "south") if nintendo else ("south", "west")
    # the two face buttons left: C-Left on the left-hand one when it is free, C-Down on the other
    c_left, c_down = ("west", "north") if nintendo else ("north", "east")
    out = {"A": [a], "B": [b], "Z": ["lt"], "R": ["rt"], "L": ["lb"], "START": ["start"],
           "C-LEFT": [c_left], "C-DOWN": [c_down]}
    if layout == "camera":
        out.update({"C-UP": ["r3", "dup"], "C-DOWN": [c_down, "ddown"],
                    "C-LEFT": [c_left, "dleft"], "C-RIGHT": ["rb", "dright"]})
    else:
        out.update({"R": ["rt", "rb"], "C-UP": ["rs_up"], "C-DOWN": [c_down, "rs_down"],
                    "C-LEFT": [c_left, "rs_left"], "C-RIGHT": ["rs_right"],
                    "D-UP": ["dup"], "D-DOWN": ["ddown"], "D-LEFT": ["dleft"],
                    "D-RIGHT": ["dright"]})
    return {name: list(out.get(name, [])) for name, _bit in BUTTONS}


def usable(layout: str, source: str) -> bool:
    """The free camera has the right stick, so its four ways press nothing then."""
    return not (layout == "camera" and source in RSTICK)


def clean(layout: str, given, nintendo: bool) -> Dict[str, List[str]]:
    """A layout from the settings file, checked: unknown names dropped, an input on one button
    only (the first one listed keeps it), at most MAX_PER_BUTTON each. Anything that isn't a
    layout gives the default."""
    if not isinstance(given, dict):
        return default(layout, nintendo)
    out: Dict[str, List[str]] = {}
    taken = set()
    for name, _bit in BUTTONS:
        got = given.get(name, [])
        keep = []
        for src in got if isinstance(got, list) else []:
            if src in INPUTS and usable(layout, src) and src not in taken \
                    and len(keep) < MAX_PER_BUTTON:
                keep.append(src)
                taken.add(src)
        out[name] = keep
    return out


def load(settings, nintendo: bool) -> Dict[str, Dict[str, List[str]]]:
    """Both layouts, from the settings (or the defaults)."""
    saved = settings.get(SETTING) if settings is not None and hasattr(settings, "get") else None
    saved = saved if isinstance(saved, dict) else {}
    return {lay: clean(lay, saved.get(lay), nintendo) for lay in LAYOUTS}


def bind(layout: Dict[str, List[str]], name: str, source: str,
         which: str = "stick", needed: Tuple[str, ...] = NEEDED) -> Optional[str]:
    """Puts source first on the N64 button name, takes it off any other button, and drops the
    button's second input if that makes more than MAX_PER_BUTTON. Returns None, or why not
    (and changes nothing)."""
    if name not in layout or source not in INPUTS:
        return "UNKNOWN BUTTON"
    if not usable(which, source):
        return "THE RIGHT STICK TURNS THE CAMERA"
    owner = next((n for n, srcs in layout.items() if source in srcs and n != name), None)
    if owner in needed and layout[owner] == [source]:
        return f"{owner} WOULD HAVE NO BUTTON"
    for n in layout:
        if source in layout[n]:
            layout[n].remove(source)
    layout[name].insert(0, source)
    del layout[name][MAX_PER_BUTTON:]
    return None


def bits(layout: Dict[str, List[str]], bit: Dict[str, int] = BIT) -> Dict[str, int]:
    """For reading input: pad input -> the console buttons it presses."""
    out: Dict[str, int] = {}
    for name, srcs in layout.items():
        for src in srcs:
            out[src] = out.get(src, 0) | bit[name]
    return out


def remove_last(layout: Dict[str, List[str]], name: str,
                needed: Tuple[str, ...] = NEEDED) -> Optional[str]:
    """Takes the button's last input off (a button the game needs keeps one)."""
    if not layout.get(name):
        return None
    if name in needed and len(layout[name]) == 1:
        return f"{name} NEEDS A BUTTON"
    layout[name].pop()
    return None


# ── names, as printed on the pad in hand ──
XBOX_FACE = {"south": "A", "east": "B", "west": "X", "north": "Y"}
NINTENDO_FACE = {"south": "B", "east": "A", "west": "Y", "north": "X"}
PS_FACE = {"south": "CROSS", "east": "CIRCLE", "west": "SQUARE", "north": "TRIANGLE"}
# SDL_GamepadButtonLabel
SDL_LABEL = {1: "A", 2: "B", 3: "X", 4: "Y", 5: "CROSS", 6: "CIRCLE", 7: "SQUARE", 8: "TRIANGLE"}
FAMILIES = {
    "xbox": {"lb": "LB", "rb": "RB", "lt": "LT", "rt": "RT", "l3": "LS CLICK", "r3": "RS CLICK",
             "back": "VIEW", "start": "MENU"},
    "nintendo": {"lb": "L", "rb": "R", "lt": "ZL", "rt": "ZR", "l3": "LS CLICK", "r3": "RS CLICK",
                 "back": "MINUS", "start": "PLUS"},
    "ps": {"lb": "L1", "rb": "R1", "lt": "L2", "rt": "R2", "l3": "L3", "r3": "R3",
           "back": "SHARE", "start": "OPTIONS"},
}
COMMON = {"dup": "D-PAD UP", "ddown": "D-PAD DOWN", "dleft": "D-PAD LEFT", "dright": "D-PAD RIGHT",
          "rs_up": "RS UP", "rs_down": "RS DOWN", "rs_left": "RS LEFT", "rs_right": "RS RIGHT"}


def family(sdl_type: int) -> Optional[str]:
    """SDL_GamepadType -> "xbox", "ps", "nintendo" (None: not known)."""
    if sdl_type in (2, 3):
        return "xbox"
    if sdl_type in (4, 5, 6):
        return "ps"
    if sdl_type in (7, 8, 9, 10):
        return "nintendo"
    return None


def names(fam: Optional[str], nintendo: bool, face: Optional[Dict[str, str]] = None) -> Dict[str, str]:
    """Input -> what to call it. face is what SDL says is printed on each face button, when it
    knows; else the family's, else the layout the nintendo setting describes."""
    fam = fam or ("nintendo" if nintendo else "xbox")
    out = dict(COMMON)
    out.update(FAMILIES[fam])
    out.update({"xbox": XBOX_FACE, "nintendo": NINTENDO_FACE, "ps": PS_FACE}[fam])
    if face:
        out.update({k: v for k, v in face.items() if v})
    return out


def describe(srcs: List[str], label: Dict[str, str]) -> str:
    return " / ".join(label.get(s, s.upper()) for s in srcs) if srcs else "-"

