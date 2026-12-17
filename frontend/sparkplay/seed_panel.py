"""The Make a seed window: our own randomizer's (rando/). Making one takes about a tenth of a
second, so it's done right here."""

import os
import re
import subprocess
import sys
from typing import Any, Dict, List, Optional

import tkinter as tk

from . import TEMPLE, paths
from .rando import engine, seed as seeds, start
from .scroll import Scrollbar
from .shared_widgets import T, GlitchPanel, GlitchText, Segmented, Strip, Toggles, WolkButton, calm, cased

PLAYER = "Player 1"
WHO = "who"              # the tab of who plays what
PLAYERS = 8              # at most
NAME_LONGEST = 20
CODE_LONGEST = 40


def open_path(path: str) -> None:
    """Opens a file or folder in the system's own app."""
    try:
        if sys.platform == "win32":
            os.startfile(path)  # type: ignore[attr-defined]
        elif sys.platform == "darwin":
            subprocess.Popen(["open", path])
        else:
            subprocess.Popen(["xdg-open", path], stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL, start_new_session=True)
    except OSError:
        pass


def unique_path(base: str, ext: str) -> str:
    """A file for a new seed, with -2, -3... if that name is taken."""
    os.makedirs(paths.RANDOMIZED, exist_ok=True)
    name, n = base, 1
    while os.path.exists(os.path.join(paths.RANDOMIZED, name + ext)):
        n += 1
        name = f"{base}-{n}"
    return os.path.join(paths.RANDOMIZED, name + ext)


def entry_box(parent, var: tk.StringVar, font, width=None) -> tk.Frame:
    box = tk.Frame(parent, bg=T["line2"], padx=1, pady=1)
    e = tk.Entry(box, textvariable=var, bg=T["panel2"], fg=T["text"], relief="flat",
                 insertbackground=T["accent"], font=font, highlightthickness=0,
                 disabledbackground=T["panel"], disabledforeground=T["dim"])
    if width:
        e.config(width=width)
    e.pack(fill="x", ipady=3, ipadx=4)
    box.entry = e
    return box


def file_name(name: str) -> str:
    """A seed's name as a file's: what no system's file names can have is left out."""
    out = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "", name).strip(" .")[:60].strip(" .")
    if re.fullmatch(r"(?i)(con|prn|aux|nul|com\d|lpt\d)(\..*)?", out):
        out = "_" + out
    return out or "Seed"


def names_in(text: str) -> List[str]:
    """The players' names, as typed with commas between. A ValueError says what's wrong with them."""
    names = [" ".join(n.split()) for n in text.split(",")]
    names = [n for n in names if n]
    for i, n in enumerate(names):
        if len(n) > NAME_LONGEST:
            raise ValueError(f"A name can be {NAME_LONGEST} letters long: {n[:NAME_LONGEST]}…")
        if n.casefold() in (m.casefold() for m in names[:i]):
            raise ValueError(f"Two players are called {n}")
    if len(names) > PLAYERS:
        raise ValueError(f"There can be {PLAYERS} players")
    return names or [PLAYER]


def make(name: str, code: str, chosen: Dict[str, Dict[str, Any]], players: str = "",
         plays: Optional[Dict[str, List[str]]] = None, original: bool = False) -> str:
    """Makes a seed of the games chosen (with their settings), each player playing all of them or what
    plays says, and writes it. original: nothing in it is anywhere else than it was. Where it is."""
    name = name.strip() or "Seed"
    plays = plays or {}
    who = [(p, g, s) for p in names_in(players) for g, s in chosen.items() if g in plays.get(p, chosen)]
    if original:
        seed = engine.original(name, [(p, g) for p, g, _s in who])
    else:
        seed = engine.make(name, who, code.strip()[:CODE_LONGEST])
    path = unique_path(file_name(name), seeds.EXT)
    seed.write(path)
    return path


ORIGINAL = ("The games as they were. What one of you finds, everyone playing the same game gets too. Players in different "
            "games see how the others are doing.")
ASKED = {"any": "Empty: just you. For multiplayer, everyone's names: Ann, Bob, Cleo.",
         "friends": "Everyone's names, yours too: Ann, Bob, Cleo.",
         "original": "Everyone's names, yours too: Ann, Bob, Cleo."}


class SeedPanel(tk.Toplevel):
    """kind: "any" (Spark Play's), or Temple of Time's "alone", "friends", or "original": friends, not randomized."""

    def __init__(self, lib, game: str, kind: str = "any"):
        super().__init__(lib.root, bg=T["bg"])
        self.lib, self.game, self.kind = lib, game, kind
        s = lib.scale
        self.title("Play with friends" if kind == "original" else "Make a seed")
        self.transient(lib.root)
        self.geometry(f"{min(round(780 * s), self.winfo_screenwidth() - 40)}x"
                      f"{min(round(840 * s), self.winfo_screenheight() - 80)}")
        self.minsize(round(680 * s), round(560 * s))
        saved = lib.settings.setdefault("randomizer", {}).get("own", {})
        saved = saved if isinstance(saved, dict) else {}
        self.known = lib.seedable() if kind == "alone" else [g for g in seeds.GAMES if start.can_play(g)]
        self.values = {}
        for g in self.known:
            kept = saved.get(g)
            self.values[g] = engine.settings_of(g, kept if isinstance(kept, dict) else None)
        kept = saved.get("games")
        kept = [g for g in self.known if g in kept] if isinstance(kept, list) else []
        self.games = kept if game in kept else [game]      # what the seed is made of
        self.plays: Dict[str, List[str]] = {}              # a player's games, where not all of them
        self.tab = game
        self.auto = self.called()
        self.name, self.code = tk.StringVar(value=self.auto), tk.StringVar()
        typed = saved.get("players")
        self.players = tk.StringVar(value=typed if isinstance(typed, str) and kind != "alone" else "")
        self.shown: Any = None
        self.segments: Dict[str, Segmented] = {}
        self._build()
        self.protocol("WM_DELETE_WINDOW", self.close)
        self.bind("<Escape>", lambda _e: self.close())
        self.say("● READY" if TEMPLE else f"● READY  ·  seeds go to {paths.RANDOMIZED.replace(paths.HOME, '~')}")
        self.after(450, lambda: self.winfo_exists() and self.heading.burst())

    def _build(self):
        lib, s = self.lib, self.lib.scale
        pad, ip = round(14 * s), round(18 * s)
        head = tk.Frame(self, bg=T["bg"])
        head.pack(fill="x", padx=pad, pady=(pad, round(6 * s)))
        self.heading = GlitchText(head, "PLAY WITH FRIENDS" if self.kind == "original" else "MAKE A SEED", lib.f_head,
                                  T["bg"])
        self.heading.pack(side="left")
        self.strip = Strip(self)
        self.strip.pack(fill="x", padx=pad)

        foot = tk.Frame(self, bg=T["bg"])
        foot.pack(side="bottom", fill="x", padx=pad, pady=round(10 * s))
        self.status = tk.Label(foot, text="", bg=T["bg"], fg=T["muted"], font=lib.f_small,
                               anchor="w", justify="left")
        self.go = WolkButton(foot, "Start" if self.kind == "original" else "Make seed", self.make, lib.f_head, variant="primary", pady=round(6 * s))
        self.go.pack(side="right")
        self.extra = tk.Frame(foot, bg=T["bg"])
        self.extra.pack(side="right", padx=(0, round(8 * s)))
        self.status.pack(side="left", fill="x", expand=True)
        self.status.bind("<Configure>", lambda e: self.status.config(wraplength=max(100, e.width)))

        self.panel = GlitchPanel(self, T["panel"])
        self.panel.pack(fill="both", expand=True, padx=pad, pady=(round(10 * s), 0))
        body = tk.Frame(self.panel.inner, bg=T["panel"])
        body.pack(fill="both", expand=True, padx=ip, pady=ip)
        body.columnconfigure(1, weight=1)

        def label(text, r):
            return self._label(body, text, r)

        label("NAME", 0)
        entry_box(body, self.name, lib.f_small).grid(row=0, column=1, sticky="ew", pady=round(4 * s))
        if self.kind != "original":
            label("CODE", 1)
            entry_box(body, self.code, lib.f_small).grid(row=1, column=1, sticky="ew", pady=round(4 * s))
            tk.Label(body, text="Empty: a new seed every time. The same code and settings make the same seed.",
                     bg=T["panel"], fg=T["dim"], font=lib.f_small, anchor="w").grid(row=2, column=1, sticky="w")
        if self.kind != "alone":
            label("PLAYERS", 3)
            entry_box(body, self.players, lib.f_small).grid(row=3, column=1, sticky="ew", pady=round(4 * s))
            tk.Label(body, text=ASKED[self.kind], bg=T["panel"], fg=T["dim"], font=lib.f_small, anchor="w").grid(
                row=4, column=1, sticky="w")
        label("GAMES", 5)
        self.pick = Toggles(body, [(seeds.GAMES[g], g) for g in self.known], self.games, self.change_games, lib.f_label)
        self.pick.grid(row=5, column=1, sticky="w", pady=round(4 * s))
        tk.Frame(body, bg=T["line"], height=1).grid(row=6, column=0, columnspan=2, sticky="ew", pady=round(12 * s))
        view = tk.Frame(body, bg=T["panel"])
        view.grid(row=7, column=0, columnspan=2, sticky="nsew")
        self.canvas = tk.Canvas(view, bg=T["panel"], highlightthickness=0, borderwidth=0, height=1)
        bar = Scrollbar(view, self.canvas.yview, s)
        bar.pack(side="right", fill="y")
        self.canvas.pack(side="left", fill="both", expand=True)
        self.canvas.config(yscrollcommand=bar.set)
        self.page = tk.Frame(self.canvas, bg=T["panel"])   # the settings of a game, or who plays what
        page = self.canvas.create_window(0, 0, window=self.page, anchor="nw")
        self.page.bind("<Configure>", lambda _e: self.canvas.config(scrollregion=self.canvas.bbox("all")))
        self.canvas.bind("<Configure>", lambda e: self.canvas.itemconfig(page, width=e.width))
        # a Toplevel is in the bind tags of everything in it
        self.bind("<MouseWheel>", lambda e: self._scroll(-1 if e.delta > 0 else 1))
        self.bind("<Button-4>", lambda _e: self._scroll(-1))
        self.bind("<Button-5>", lambda _e: self._scroll(1))
        self.page.columnconfigure(1, weight=1)
        body.rowconfigure(7, weight=1)
        self.help = tk.Label(body, text="", bg=T["panel"], fg=T["muted"],
                             font=lib.f_small, anchor="nw", justify="left", height=2)
        self.help.grid(row=8, column=0, columnspan=2, sticky="ew", pady=(round(12 * s), 0))
        self.help.bind("<Configure>", lambda e: self.help.config(wraplength=max(200, e.width - 4)))
        self._page()
        self.players.trace_add("write", lambda *_: self._page())
        lib.glitch.add(self.heading, self.strip, self.panel)

    def _scroll(self, d: int):
        if self.page.winfo_height() > self.canvas.winfo_height():
            self.canvas.yview_scroll(d * 2, "units")

    def _label(self, parent, text: str, r: int) -> tk.Label:
        s = self.lib.scale
        w = tk.Label(parent, text=text if text in self.names() else calm(text), bg=T["panel"], fg=T["dim"], font=self.lib.f_label, anchor="w")
        w.grid(row=r, column=0, sticky="w", padx=(0, round(18 * s)), pady=round(4 * s))
        return w

    def names(self) -> List[str]:
        try:
            return names_in(self.players.get())
        except ValueError:          # said when it's made
            return []

    def called(self) -> str:
        return " + ".join(seeds.GAMES[g] for g in self.games) + (" with friends" if self.kind == "original" else " seed")

    def _page(self):
        """What's under the line: a game's settings, or which player plays what."""
        lib, s, names = self.lib, self.lib.scale, self.names()
        if self.kind == "original":
            self.tab, tabs = WHO, []
        else:
            tabs = [(seeds.GAMES[g], g) for g in self.games]
            if len(tabs) > 1 and len(names) > 1:
                tabs.append(("Who plays what", WHO))
        if tabs and self.tab not in (v for _text, v in tabs):
            self.tab = self.game if self.game in self.games else self.games[0]
        shown = (self.tab, [v for _text, v in tabs], (names, list(self.games)) if self.tab == WHO else None)
        if shown == self.shown:
            return
        self.shown = shown
        for w in self.page.winfo_children():
            w.destroy()
        self.canvas.yview_moveto(0)
        self.segments = {}
        r = 0
        if len(tabs) > 1:
            self._label(self.page, "SETTINGS", 0).grid(pady=(round(4 * s), round(10 * s)))
            Segmented(self.page, tabs, self.tab, self.change_tab, lib.f_label).grid(
                row=0, column=1, sticky="w", pady=(round(4 * s), round(10 * s)))
            r = 1
        if self.tab == WHO:
            self.help.config(text=ORIGINAL if self.kind == "original" else
                             "What one player finds can be for any game of any player. Everyone's games are one seed, "
                             "whichever they play.")
            if len(self.games) < 2 or len(names) < 2:
                return
            for i, n in enumerate(names):
                self._label(self.page, n, r + i)
                seg = Toggles(self.page, [(seeds.GAMES[g], g) for g in self.games], self.plays_now(n),
                              lambda v, n=n: self.change_plays(n, v), lib.f_label)
                seg.grid(row=r + i, column=1, sticky="w", pady=round(2 * s))
            return
        self.help.config(text="Point at a setting to see what it does.")
        for i, c in enumerate(engine.game(self.tab).SETTINGS):
            label = self._label(self.page, cased(c.label), r + i)
            seg = Segmented(self.page, [(text, v) for v, text in c.options], self.values[self.tab][c.key],
                            lambda v, c=c: self.change(c, v), lib.f_label)
            seg.grid(row=r + i, column=1, sticky="w", pady=round(3 * s))
            self.segments[c.key] = seg
            for w in (seg, label, *seg.labels.values()):
                w.bind("<Enter>", lambda _e, c=c: self.help.config(text=c.help), add="+")

    def plays_now(self, name: str) -> List[str]:
        """The games of the seed a player plays."""
        return [g for g in self.games if g in self.plays.get(name, self.games)] or list(self.games)

    def change_plays(self, name: str, games: List[str]):
        self.plays[name] = games
        self.strip.burst()

    def change_tab(self, tab: str):
        self.tab = tab
        self._page()
        self.strip.burst()

    def change_games(self, games: List[str]):
        new = [g for g in games if g not in self.games]
        self.games = games
        self.plays = {}
        if new:
            self.tab = new[0]
        if self.name.get() == self.auto:
            self.name.set(self.called())
        self.auto = self.called()
        self._page()
        self.heading.burst()
        self.strip.burst()

    def say(self, text: str, bad: bool = False):
        self.status.config(text=calm(text), fg=T["pink"] if bad else T["muted"])
        self.panel.set_slip(bad)
        if bad:
            self.panel.burst(True)
            self.heading.burst(True)

    def change(self, c: engine.Choice, v: str):
        self.values[self.tab][c.key] = v
        self.help.config(text=c.help)
        self.strip.burst()

    def remember(self):
        mine = self.lib.settings.setdefault("randomizer", {})
        own = mine.get("own")
        mine["own"] = {**(own if isinstance(own, dict) else {}), **{g: dict(self.values[g]) for g in self.games},
                       "games": list(self.games)}
        if self.kind != "alone":
            mine["own"]["players"] = self.players.get()
        try:
            self.lib.save_settings()
        except OSError:
            pass

    def make(self):
        for w in self.extra.winfo_children():
            w.destroy()
        self.remember()
        try:
            if self.kind in ("friends", "original") and len(names_in(self.players.get())) < 2:
                raise ValueError("It takes two players at least: everyone's names, yours too, with commas between")
            path = make(self.name.get(), self.code.get(), {g: self.values[g] for g in self.games},
                        self.players.get(), {n: self.plays_now(n) for n in self.names()},
                        original=self.kind == "original")
        except engine.FillError as e:
            self.say(f"That didn't work: {e}. Try another code.", bad=True)
            return
        except ValueError as e:
            self.say(f"{e}.", bad=True)
            return
        except OSError as e:
            self.say(f"Couldn't write the seed: {e.strerror}", bad=True)
            return
        self.lib.rescan(select=path)
        self.say(f"● MADE  ·  {os.path.basename(path)}")
        s = self.lib.scale
        WolkButton(self.extra, "Play", lambda: self.lib.play_path(path), self.lib.f_head, variant="primary",
                   pady=round(6 * s)).pack(side="right")
        WolkButton(self.extra, "Folder", lambda: open_path(os.path.dirname(path)), self.lib.f_label).pack(
            side="right", padx=(0, round(8 * s)))
        self.go.set_text("Start another" if self.kind == "original" else "Make another")
        self.panel.burst(True)
        self.heading.burst()
        self.strip.burst()

    def close(self):
        self.remember()
        self.destroy()
