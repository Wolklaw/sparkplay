"""A scrollbar in the app's own colours. Tk's is drawn by Windows there, white whatever colours
it's given."""

import tkinter as tk
from typing import Callable, Optional

from .shared_widgets import T

THICK = 12          # how wide it is, and the shortest its handle gets, at 100% scaling
SHORTEST = 28


class Scrollbar(tk.Canvas):
    """Upright, and used like Tk's: command is the list's yview, set its yscrollcommand."""

    def __init__(self, parent: tk.Misc, command: Callable, scale: float = 1.0):
        super().__init__(parent, width=round(THICK * scale), height=1, bg=T["panel"],
                         highlightthickness=0, borderwidth=0, takefocus=0)
        self.command = command
        self.shortest = round(SHORTEST * scale)
        self.lo, self.hi = 0.0, 1.0
        self.over = False
        self.grab: Optional[int] = None         # where on the handle it's held
        self.handle = self.create_rectangle(0, 0, 0, 0, width=0, fill=T["line2"], state="hidden")
        self.bind("<Configure>", lambda _e: self._draw())
        self.bind("<Enter>", lambda _e: self._over(True))
        self.bind("<Leave>", lambda _e: self._over(False))
        self.bind("<Button-1>", self._press)
        self.bind("<B1-Motion>", self._drag)
        self.bind("<ButtonRelease-1>", self._release)
        self.bind("<MouseWheel>", lambda e: self._wheel(-1 if e.delta > 0 else 1))
        self.bind("<Button-4>", lambda _e: self._wheel(-1))
        self.bind("<Button-5>", lambda _e: self._wheel(1))

    def set(self, lo, hi) -> None:
        self.lo, self.hi = max(0.0, float(lo)), min(1.0, float(hi))
        self._draw()

    def get(self):
        return self.lo, self.hi

    def fits(self) -> bool:
        return self.hi - self.lo >= 0.9999

    def span(self):
        """The handle's top and length. A long list's is kept long enough to take hold of, so
        its top covers what's left of the bar rather than all of it."""
        full = max(1, self.winfo_height())
        length = min(full, max(self.shortest, round((self.hi - self.lo) * full)))
        room = 1.0 - (self.hi - self.lo)
        at = self.lo / room if room > 0 else 0.0
        return round(min(1.0, at) * (full - length)), length

    def _draw(self) -> None:
        if self.fits():
            self.itemconfig(self.handle, state="hidden")
            return
        y, length = self.span()
        w = self.winfo_width()
        edge = max(2, w // 4)
        self.coords(self.handle, edge, y + 2, w - edge, y + length - 2)
        self.itemconfig(self.handle, state="normal", fill=T["accent"] if self.grab is not None
                        else T["muted"] if self.over else T["line2"])

    def _over(self, on: bool) -> None:
        self.over = on
        self._draw()

    def _press(self, e) -> None:
        if self.fits():
            return
        y, length = self.span()
        if y <= e.y < y + length:
            self.grab = e.y - y
            self._draw()
        else:                                   # beside the handle: a page that way
            self.command("scroll", -1 if e.y < y else 1, "pages")

    def _drag(self, e) -> None:
        if self.grab is None or self.fits():
            return
        _y, length = self.span()
        room = max(1, self.winfo_height() - length)
        at = min(1.0, max(0.0, (e.y - self.grab) / room))
        self.command("moveto", at * (1.0 - (self.hi - self.lo)))

    def _release(self, _e) -> None:
        self.grab = None
        self._draw()

    def _wheel(self, d: int):
        if not self.fits():
            self.command("scroll", d * 2, "units")
        return "break"
