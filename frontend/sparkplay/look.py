"""Temple of Time's looks. Spark is the one every Spark app has; the others are plain: nothing slips, nothing tears.

apply() changes the colours the widgets are made with (shared_widgets.T and LOOK): windows open by then keep theirs,
so whoever changes the look builds them again. in_game() gives a game's pause menu the same colours."""

from dataclasses import dataclass
from typing import Any, Dict, Tuple

import tkinter as tk
import tkinter.font as tkfont

from . import shared_widgets as W

SANS = ("Segoe UI", "Inter", "Lato", "Cantarell", "Noto Sans", "Adwaita Sans", "DejaVu Sans", "Liberation Sans", "Arial")
SERIF = ("Palatino Linotype", "Georgia", "Noto Serif", "P052", "C059", "DejaVu Serif", "Liberation Serif", "Times New Roman")


@dataclass
class Look:
    name: str
    about: str
    colours: Dict[str, str]
    slip: bool = False
    caps: bool = False
    heads: Tuple[str, ...] = SANS
    body: Tuple[str, ...] = SANS
    #                   title head body small label
    sizes: Tuple[int, ...] = (26, 19, 14, 12, 12)


def _colours(**c: str) -> Dict[str, str]:
    """A plain look's colours: there are no channels to slip, so those are the accent."""
    return {"ch_a": c["accent"], "ch_b": c["accent"], "out_bg": c["bg"], "tile": c["panel2"],
            "danger": c["panel2"], "danger_line": c["pink"], "danger_hov": c["hover"], **c}


LOOKS = {
    "spark": Look("Spark", "Dark teal, with the glitch", dict(W.T), slip=True, caps=True,
                  heads=W.MONO_FAMILIES, body=W.MONO_FAMILIES, sizes=(22, 17, 13, 11, 10)),
    "temple": Look("Temple", "Dark stone and gold", _colours(
        bg="#14120e", panel="#1d1a14", panel2="#27231a", hover="#352f22", line="#3b3424", line2="#75663d",
        text="#f1e8d2", muted="#bcae8c", dim="#978a6b", accent="#dcb656", accent_hov="#f0d384", on_accent="#1a1405",
        pink="#ef8468", gold="#dcb656"), heads=SERIF),
    "forest": Look("Forest", "Deep green and cream", _colours(
        bg="#0e1812", panel="#14221a", panel2="#1b2e23", hover="#254030", line="#264032", line2="#4c7f60",
        text="#f0f3e2", muted="#a9c3ae", dim="#7fa08a", accent="#a3d977", accent_hov="#c3ee9f", on_accent="#0c1a0a",
        pink="#f5977a", gold="#e6cf7a")),
    "parchment": Look("Parchment", "Light paper and ink", _colours(
        bg="#ebe1ca", panel="#f5edda", panel2="#fcf7ea", hover="#e4d6b6", line="#d2c29c", line2="#9d895d",
        text="#2a2215", muted="#5c4f37", dim="#6c5d40", accent="#7c2d1c", accent_hov="#9c4030", on_accent="#fcf7ea",
        pink="#ad1f1a", gold="#8a6100"), heads=SERIF, body=SERIF, sizes=(27, 20, 15, 13, 13)),
}
DEFAULT = "spark"


def get(name: Any) -> Look:
    return LOOKS.get(name) or LOOKS[DEFAULT]


def apply(name: Any) -> Look:
    look = get(name)
    W.T.clear()
    W.T.update(look.colours)
    W.LOOK.update(slip=look.slip, caps=look.caps)
    return look


def fonts(root: tk.Misc, look: Look, scale: float) -> Dict[str, tkfont.Font]:
    """The look's fonts, by the names the windows know them by."""
    have = {n.lower(): n for n in tkfont.families(root)}

    def font(names, size, bold=False):
        family = next((have[n.lower()] for n in names if n.lower() in have), "TkDefaultFont")
        return tkfont.Font(root, family=family, size=-round(size * scale), weight="bold" if bold else "normal")

    title, head, body, small, label = look.sizes
    return {"f_title": font(look.heads, title, True), "f_head": font(look.heads, head, True),
            "f_body": font(look.body, body), "f_small": font(look.body, small), "f_label": font(look.body, label, True)}


def in_game(name: Any) -> None:
    from . import player
    look = get(name)

    def rgb(key):
        c = look.colours[key]
        return tuple(int(c[i:i + 2], 16) for i in (1, 3, 5))

    player.BG, player.SURFACE = rgb("bg"), rgb("panel2")
    player.ACCENT, player.TEXT, player.MUTED, player.PINK = rgb("accent"), rgb("text"), rgb("muted"), rgb("pink")
    player.CH_A, player.CH_B, player.SLIP = rgb("ch_a"), rgb("ch_b"), look.slip
