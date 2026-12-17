"""The N64 pause menu: the game's switches, the picture settings, save states and the controls,
changed while the game is paused and kept in the settings file.

The menu itself is plain data (rows with a label, a value and what a press does), so it can be
driven and checked without a window; draw() puts it on an SDL renderer.

Commands, from the keyboard or a pad:
  up / down     pick a row (headings and notes are skipped; the list wraps)
  left / right  change the row's value one step
  ok            Enter or A: switch the row, or do what it says
  back          Esc or B: leave the controls page or a sub-page, or resume

A row's change() may return a Page: the menu then shows that page's rows (the BUTTONS page
does this) until back."""

import ctypes as C
from dataclasses import dataclass
from typing import Callable, List, Optional, Tuple

from . import player, sdl

ROW_H = 11            # row height, in 8 px font units
WIDTH = 36            # characters across, label and value together
RESUME, CONTROLS = "resume", "controls"


@dataclass
class Row:
    label: str
    value: Optional[Callable[[], str]] = None
    # what a press does: d is 0 for ok, -1 / +1 for left / right. It may return RESUME or
    # CONTROLS or a Page; anything else it returns is ignored.
    change: Optional[Callable[[int], Optional[str]]] = None
    steps: bool = False              # left / right step through values (drawn as < value >)
    live: Callable[[], bool] = lambda: True    # False: drawn dim, presses do nothing
    heading: bool = False
    note: bool = False               # more about the row above it: can't be picked either


@dataclass
class Page:
    """A page of rows a row opens: title shown at the top, rows built when it opens."""
    title: str
    build: Callable[[], List[Row]]
    hint: str = ""


def toggle(get: Callable[[], bool], put: Callable[[bool], None]) -> Callable[[int], None]:
    """A change() for an on/off row: ok flips it, right turns it on, left off."""
    def change(d: int) -> None:
        put(not get() if d == 0 else d > 0)
    return change


def choose(options: Tuple, get: Callable[[], object], put: Callable[[object], None],
           wrap: bool = False) -> Callable[[int], None]:
    """A change() that steps through options (ok steps forward and wraps)."""
    def change(d: int) -> None:
        cur = get()
        i = options.index(cur) if cur in options else 0
        if d == 0 or wrap:
            j = (i + (d or 1)) % len(options)
        else:
            j = max(0, min(len(options) - 1, i + d))
        if j != i:
            put(options[j])
    return change


def on_off(v: bool) -> str:
    return "ON" if v else "OFF"


class Menu:
    def __init__(self, build: Callable[[], List[Row]]):
        self.build = build
        self.rows: List[Row] = []
        self.at = 0
        self.top = 0
        self.page = "main"           # "main", CONTROLS, or a sub-page's title
        self.sub_hint = ""
        self.stack: List[Tuple] = []    # the pages under a sub-page: (page, rows, at, top, hint)

    def open(self) -> None:
        """Builds the rows again (what applies can change) and puts the cursor on the first."""
        self.rows = self.build()
        self.page = "main"
        self.sub_hint = ""
        self.stack = []
        self.at = self._next(-1, 1)
        self.top = 0

    def _push(self, page: Page) -> None:
        self.stack.append((self.page, self.rows, self.at, self.top, self.sub_hint))
        self.page, self.rows, self.sub_hint = page.title, page.build(), page.hint
        self.at = self._next(-1, 1)
        self.top = 0

    def _pop(self) -> None:
        self.page, self.rows, self.at, self.top, self.sub_hint = self.stack.pop()

    def _next(self, i: int, d: int) -> int:
        n = len(self.rows)
        for _ in range(n):
            i = (i + d) % n
            if not (self.rows[i].heading or self.rows[i].note):
                return i
        return 0

    def current(self) -> Optional[Row]:
        return self.rows[self.at] if self.rows else None

    def hint(self) -> str:
        return hint(self.page, self.sub_hint)

    def press(self, cmd: str) -> Optional[str]:
        """One command; returns RESUME when the menu should close."""
        if self.page == CONTROLS:
            if cmd in ("back", "ok"):
                self.page = "main"
            return None
        if not self.rows:
            return RESUME if cmd == "back" else None
        if cmd in ("up", "down"):
            self.at = self._next(self.at, -1 if cmd == "up" else 1)
            return None
        if cmd == "back":
            if self.stack:
                self._pop()
                return None
            return RESUME
        row = self.rows[self.at]
        if not row.change or not row.live():
            return None
        if cmd in ("left", "right"):
            if not row.steps and row.value is None:
                return None
            got = row.change(-1 if cmd == "left" else 1)
        elif cmd == "ok":
            got = row.change(0)
        else:
            return None
        if got == CONTROLS:
            self.page = CONTROLS
            return None
        if isinstance(got, Page):
            self._push(got)
            return None
        return RESUME if got == RESUME else None

    def view(self, fit: int) -> List[Tuple]:
        """What to draw, fit rows at most: (kind, label, value, selected, live) with kind
        "row", "heading", "note", "more_up" or "more_down". Moves the scroll so the cursor shows."""
        n = len(self.rows)
        fit = max(3, fit)
        if n <= fit:
            self.top = 0
        else:
            if self.at < self.top + 1:
                self.top = max(0, self.at - 1)
            elif self.at > self.top + fit - 2:
                self.top = min(n - fit, self.at - fit + 2)
            if all(r.heading or r.note for r in self.rows[self.at + 1:]) and self.at >= n - fit:
                self.top = n - fit          # the last one: what's under it shows too
            self.top = max(0, min(self.top, n - fit))
        out = []
        for i in range(self.top, min(n, self.top + fit)):
            r = self.rows[i]
            if r.heading:
                out.append(("heading", r.label, "", False, True))
                continue
            if r.note:
                out.append(("note", r.label, "", False, True))
                continue
            value = r.value() if r.value else ""
            sel = i == self.at
            live = r.live()
            if sel and live and r.steps and value:
                value = f"< {value} >"
            out.append(("row", r.label, value, sel, live))
        if self.top > 0:
            out.insert(0, ("more_up", "", "", False, True))
        if self.top + fit < n:
            out.append(("more_down", "", "", False, True))
        return out


def fit_rows(ow: int, oh: int) -> int:
    """How many rows fit under the title and above the hint and the toast."""
    ui = max(1, min(ow, oh) // 240)
    y0 = 16 * ui + 16 * ui + 12 * ui
    return max(3, (oh - y0 - 44 * ui) // (ROW_H * ui))


def controls_layout(lines: List[str], width: int, height: int,
                    ui: int) -> Tuple[int, List[List[str]]]:
    """The text size and the columns for the controls page: one column at full size if it fits,
    else two (split at a blank line), else smaller text. Width and height are in pixels."""
    def fits(cols, size):
        tall = max(len(c) for c in cols) * ROW_H * size - 3 * size
        wide = sum(max((len(x) for x in c), default=0) for c in cols) * 8 * size \
            + (len(cols) - 1) * 4 * 8 * size
        return tall <= height and wide <= width

    # two columns split at a blank line, most even first
    blanks = sorted((i for i, x in enumerate(lines) if not x),
                    key=lambda i: abs(i - len(lines) / 2))
    twos = [[lines[:at], lines[at + 1:]] for at in blanks]
    for size in range(ui, 0, -1):
        if fits([lines], size):
            return size, [lines]
        for two in twos:
            if fits(two, size):
                return size, two
    return 1, [lines]


def hint(page: str, sub: str = "") -> str:
    if page == CONTROLS:
        return "ESC/B BACK"
    if page != "main":
        return sub or "ENTER/A CHANGE   ESC/B BACK"
    return "ENTER/A CHANGE   ESC/B RESUME"


def title(page: str) -> str:
    return "PAUSED" if page == "main" else page.upper()


def draw(r, ow: int, oh: int, page: str, rows: List[Tuple], help_lines: List[str],
         hint_text: Optional[str] = None) -> None:
    """The pause screen with the menu (or the controls page) over whatever is drawn."""
    S = sdl.lib()
    ui = max(1, min(ow, oh) // 240)
    S.SDL_SetRenderDrawColor(r, *player.BG, 215)
    S.SDL_RenderFillRect(r, C.byref(sdl.FRect(0, 0, ow, oh)))
    big = ui * 2
    x0 = 16 * ui
    player.ghost_text(r, x0, x0, title(page), player.ACCENT, big)
    y = x0 + 8 * big + 12 * ui
    right = min(ow - 24 * ui, x0 + (WIDTH + 2) * 8 * ui)
    if page == CONTROLS:
        room = oh - 44 * ui - y        # down to the hint
        size, columns = controls_layout(help_lines, ow - 2 * x0, room, ui)
        cx = x0
        for col in columns:
            cy = y
            for line in col:
                if cy + 8 * size > y + room:
                    break
                player.ghost_text(r, cx, cy, line, player.TEXT, size, ghost=False)
                cy += ROW_H * size
            cx += (max((len(x) for x in col), default=0) + 4) * 8 * size
    else:
        for kind, label, value, sel, live in rows:
            if kind == "more_up":           # drawn next to the first row
                player.ghost_text(r, right + 6 * ui, y, "^", player.MUTED, ui, ghost=False)
                continue
            if kind == "more_down":         # next to the last
                player.ghost_text(r, right + 6 * ui, y - ROW_H * ui, "v", player.MUTED, ui,
                                  ghost=False)
                continue
            if kind == "heading":
                player.ghost_text(r, x0, y + 2 * ui, label, player.MUTED, ui, ghost=False)
                ly = y + 6 * ui
                lx = x0 + (len(label) + 1) * 8 * ui
                if lx < right:
                    S.SDL_SetRenderDrawColor(r, *player.MUTED, 90)
                    S.SDL_RenderFillRect(r, C.byref(sdl.FRect(lx, ly, right - lx, ui)))
                y += ROW_H * ui
                continue
            if kind == "note":
                player.ghost_text(r, x0 + 20 * ui, y, label, player.MUTED, ui, ghost=False)
                y += ROW_H * ui
                continue
            if sel:
                S.SDL_SetRenderDrawColor(r, *player.SURFACE, 255)
                S.SDL_RenderFillRect(r, C.byref(sdl.FRect(x0 - 4 * ui, y - 2 * ui,
                                                          right - x0 + 8 * ui, 11 * ui)))
                S.SDL_SetRenderDrawColor(r, *player.ACCENT, 255)
                S.SDL_RenderFillRect(r, C.byref(sdl.FRect(x0 - 4 * ui, y - 2 * ui, 2 * ui, 11 * ui)))
            colour = (player.ACCENT if sel else player.TEXT) if live else player.MUTED
            player.ghost_text(r, x0 + 4 * ui, y, label, colour, ui, ghost=sel and live)
            if value:
                vx = right - len(value) * 8 * ui
                player.ghost_text(r, max(vx, x0 + (len(label) + 2) * 8 * ui), y, value,
                                  colour if sel else (player.TEXT if live else player.MUTED),
                                  ui, ghost=False)
            y += ROW_H * ui
    player.ghost_text(r, x0, oh - 40 * ui, hint(page) if hint_text is None else hint_text,
                      player.MUTED, ui, ghost=False)
