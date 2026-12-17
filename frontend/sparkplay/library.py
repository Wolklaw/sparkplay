"""The library window: your games, their saves, and the buttons that start them (alone, as
another instance, or cabled to a second window)."""

import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from collections import deque
from typing import Dict, List, Optional

import tkinter as tk
import tkinter.font as tkfont
from tkinter import filedialog, messagebox

from . import APP_NAME, TEMPLE, VERSION, core, core64, coregc, gcsys, n3ds, n64, paths, retro, seed_panel
from .rando import net, seed as seeds, start
from .scroll import Scrollbar
from .shared_widgets import (T, MONO_FAMILIES, Glitch, GlitchPanel, GlitchText, MarkBase,
                             Segmented, Strip, WolkButton, calm)
from .together import JoinPanel, Together

SEED = 7                # a seed of our own randomizer's (rando/), among the games
SYSTEM_LABEL = {core.GB: "GB", core.GBC: "GBC", core.GBA: "GBA", n3ds.N3DS: "3DS",
                n64.N64: "N64", gcsys.GC: "GC", SEED: "SEED"}
SYSTEM_NAME = {core.GB: "GAME BOY", core.GBC: "GAME BOY COLOR", core.GBA: "GAME BOY ADVANCE",
               n3ds.N3DS: "3DS  ·  RUNS AS NEW 3DS XL", n64.N64: "NINTENDO 64",
               gcsys.GC: "GAMECUBE  ·  " + gcsys.EARLY, SEED: "RANDOMIZER SEED"}
SCAN_EXTS = core.ROM_EXTS + (".zip",) + n3ds.EXTS + n64.EXTS + gcsys.EXTS + (seeds.EXT,)
N64_SAVES = (".eep", ".sra", ".fla")


class Mark(MarkBase):
    """A handheld: body, screen and a d-pad."""

    def shape(self, offset, colour, k, width):
        ox, oy = offset[0] * k, offset[1] * k
        self.create_rectangle(9 * k + ox, 4.5 * k + oy, 23 * k + ox, 27.5 * k + oy,
                              outline=colour, width=width)
        self.create_rectangle(12 * k + ox, 8 * k + oy, 20 * k + ox, 15 * k + oy,
                              outline=colour, width=width)
        self.create_line(12 * k + ox, 21.5 * k + oy, 16 * k + ox, 21.5 * k + oy,
                         fill=colour, width=width)
        self.create_line(14 * k + ox, 19.5 * k + oy, 14 * k + ox, 23.5 * k + oy,
                         fill=colour, width=width)
        self.create_rectangle(18.5 * k + ox, 20 * k + oy, 20 * k + ox, 21.5 * k + oy,
                              outline=colour, width=width)


def reduced_motion() -> bool:
    base = os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    try:
        with open(os.path.join(base, "spark", "appearance.json"), encoding="utf-8") as f:
            return json.load(f).get("animations", True) is False
    except (OSError, ValueError, AttributeError):
        return False


def detect_scale(root: tk.Tk) -> float:
    forced = os.environ.get("SPARK_PLAY_SCALE")
    if forced:
        try:
            return max(0.5, min(4.0, float(forced)))
        except ValueError:
            pass
    if shutil.which("xrdb"):
        try:
            out = subprocess.run(["xrdb", "-query"], capture_output=True, text=True,
                                 timeout=3).stdout
            m = re.search(r"^Xft\.dpi:\s*([0-9.]+)", out, re.M)
            if m:
                return max(1.0, min(4.0, float(m.group(1)) / 96))
        except (OSError, subprocess.SubprocessError, ValueError):
            pass
    return 1.0


def human_size(n: int) -> str:
    return f"{n // 1024} KB" if n >= 1024 else f"{n} B"


class Game:
    def __init__(self, path: str, system: int, info: Optional[dict] = None):
        self.path, self.system = path, system
        self.name = paths.stem(path)
        self.info = info or {}


def seed_game(path: str) -> Game:
    g = Game(path, SEED)
    try:
        g.info["seed"] = seeds.read(path)
        g.name = g.info["seed"].name or g.name
    except (OSError, ValueError) as e:
        g.info["problem"] = f"Can't be read: {getattr(e, 'strerror', None) or e}."
    return g


def scan(dirs: List[str]) -> List[Game]:
    seen, out = set(), []
    for d in dirs:
        d = os.path.expanduser(d)
        for root, _dirs, files in os.walk(d):
            for f in files:
                if not f.lower().endswith(SCAN_EXTS):
                    continue
                path = os.path.join(root, f)
                real = os.path.realpath(path)
                if real in seen:
                    continue
                if start.is_seed_path(path):
                    seen.add(real)
                    out.append(seed_game(path))
                    continue
                if n3ds.is_3ds_path(path):
                    info = n3ds.sniff(path)
                    if info:
                        seen.add(real)
                        out.append(Game(path, n3ds.N3DS, info))
                    continue
                if n64.is_n64_path(path):
                    info = n64.sniff(path)
                    if info:
                        seen.add(real)
                        out.append(Game(path, n64.N64, info))
                    continue
                if gcsys.is_gc_path(path):
                    info = gcsys.sniff(path)
                    if info:
                        seen.add(real)
                        out.append(Game(path, gcsys.GC, info))
                    continue
                system = core.sniff_system(path)
                if system:
                    seen.add(real)
                    out.append(Game(path, system))
    out.sort(key=lambda g: g.name.lower())
    return out


class Library:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.settings = paths.load_settings()
        self.scale = detect_scale(root)
        families = {n.lower(): n for n in tkfont.families(root)}
        mono = next((families[w.lower()] for w in MONO_FAMILIES if w.lower() in families),
                    "TkFixedFont")
        s = self.scale

        def font(size, bold=False):
            return tkfont.Font(root, family=mono, size=-round(size * s),
                               weight="bold" if bold else "normal")

        self.f_title, self.f_head = font(22, True), font(17, True)
        self.f_body, self.f_small, self.f_label = font(13), font(11), font(10, True)
        self.games: List[Game] = []
        self.shown: List[Game] = []
        self.filter_system = "all"
        self.slot = 1
        self.p2_slot = 2
        self.procs: List[subprocess.Popen] = []
        self.fitted = 0         # the tallest the window has had to be
        self.fitting = None

        root.title(APP_NAME)
        root.configure(bg=T["bg"])
        root.geometry(f"{round(1000 * s)}x{round(640 * s)}")
        root.minsize(round(760 * s), round(500 * s))
        self.glitch = Glitch(root, not reduced_motion())
        self._build()
        self.rescan()
        root.protocol("WM_DELETE_WINDOW", self.close)
        root.after(500, self._watch)

    # ── layout ──
    def _build(self):
        s, r = self.scale, self.root
        pad = round(16 * s)
        head = tk.Frame(r, bg=T["bg"])
        head.pack(fill="x", padx=pad, pady=(pad, round(8 * s)))
        self.mark = Mark(head, round(34 * s), T["bg"])
        self.mark.pack(side="left")
        self.title = GlitchText(head, "SPARK PLAY", self.f_title, T["bg"])
        self.title.pack(side="left", padx=(round(10 * s), 0))
        tk.Label(head, text=f"v{VERSION}", bg=T["bg"], fg=T["dim"],
                 font=self.f_small).pack(side="left", padx=(round(6 * s), 0), pady=(round(8 * s), 0))
        WolkButton(head, "Settings", self.open_settings, self.f_label).pack(side="right")
        WolkButton(head, "Add folder", self.add_folder, self.f_label).pack(
            side="right", padx=(0, round(8 * s)))
        WolkButton(head, "Rescan", self.rescan, self.f_label).pack(side="right",
                                                                     padx=(0, round(8 * s)))
        WolkButton(head, "Join a seed", self.join_seed, self.f_label).pack(side="right", padx=(0, round(8 * s)))
        self.strip = Strip(r)
        self.strip.pack(fill="x", padx=pad)

        body = tk.Frame(r, bg=T["bg"])
        body.pack(fill="both", expand=True, padx=pad, pady=(round(12 * s), 0))
        body.columnconfigure(0, weight=5, uniform="c")
        body.columnconfigure(1, weight=4, uniform="c")
        body.rowconfigure(0, weight=1)

        # list side
        left = tk.Frame(body, bg=T["bg"])
        left.grid(row=0, column=0, sticky="nsew", padx=(0, round(12 * s)))
        bar = tk.Frame(left, bg=T["bg"])
        bar.pack(fill="x", pady=(0, round(8 * s)))
        self.search = tk.StringVar()
        self.search.trace_add("write", lambda *_: self.refilter())
        box = tk.Frame(bar, bg=T["line2"], padx=1, pady=1)
        box.pack(fill="x")
        entry = tk.Entry(box, textvariable=self.search, bg=T["panel"], fg=T["text"],
                         insertbackground=T["accent"], relief="flat", font=self.f_body,
                         highlightthickness=0)
        entry.pack(fill="x", ipady=round(5 * s), ipadx=round(6 * s))
        entry.bind("<Down>", lambda _e: self._move(1))
        entry.bind("<Return>", lambda _e: self.play())
        self.filter = Segmented(bar, [("ALL", "all"), ("GB", "gb"), ("GBC", "gbc"),
                                      ("GBA", "gba"), ("3DS", "3ds"), ("N64", "n64"), ("GC", "gc"),
                                      ("SEEDS", "seed")],
                                 "all", self._set_filter, self.f_label)
        self.filter.pack(anchor="w", pady=(round(8 * s), 0))
        listbox_edge = tk.Frame(left, bg=T["line"], padx=1, pady=1)
        listbox_edge.pack(fill="both", expand=True)
        self.list = tk.Listbox(listbox_edge, bg=T["panel"], fg=T["text"], font=self.f_body,
                               selectbackground=T["hover"], selectforeground=T["accent"],
                               activestyle="none", relief="flat", highlightthickness=0,
                               borderwidth=0, exportselection=False)
        self.list.pack(side="left", fill="both", expand=True)
        sb = Scrollbar(listbox_edge, self.list.yview, s)
        sb.pack(side="right", fill="y")
        self.list.config(yscrollcommand=sb.set)
        self.list.bind("<<ListboxSelect>>", lambda _e: self.show())
        self.list.bind("<Double-Button-1>", lambda _e: self.play())
        self.list.bind("<Return>", lambda _e: self.play())

        # detail side
        self.panel = GlitchPanel(body, T["panel"])
        self.panel.grid(row=0, column=1, sticky="nsew")
        inner = self.panel.inner
        ip = round(16 * s)
        self.d_system = tk.Label(inner, text="", bg=T["panel"], fg=T["accent"],
                                 font=self.f_label, anchor="w")
        self.d_system.pack(fill="x", padx=ip, pady=(ip, 0))
        self.d_name = tk.Label(inner, text="", bg=T["panel"], fg=T["text"], font=self.f_head,
                               anchor="w", justify="left", wraplength=round(340 * s))
        self.d_name.pack(fill="x", padx=ip, pady=(round(4 * s), 0))
        self.d_file = tk.Label(inner, text="", bg=T["panel"], fg=T["dim"], font=self.f_small,
                               anchor="w", justify="left", wraplength=round(340 * s))
        self.d_file.pack(fill="x", padx=ip)
        inner.bind("<Configure>", self._wrap)

        self.l_save = self._label(inner, "SAVE", ip)
        row = tk.Frame(inner, bg=T["panel"])
        row.pack(fill="x", padx=ip)
        self.slots = Segmented(row, [(str(i), str(i)) for i in range(1, 5)], "1",
                               self._set_slot, self.f_label)
        self.slots.pack(side="left")
        self.import_btn = WolkButton(row, "Import .sav", self.import_save, self.f_label)
        self.import_btn.pack(side="right")
        self.d_save = tk.Label(inner, text="", bg=T["panel"], fg=T["muted"], font=self.f_small,
                               anchor="w", justify="left")
        self.d_save.pack(fill="x", padx=ip, pady=(round(6 * s), 0))
        self.play_btn = WolkButton(inner, "Play", self.play, self.f_head, variant="primary",
                                   pady=round(8 * s))
        self.play_btn.pack(fill="x", padx=ip, pady=(round(12 * s), 0))
        self.play_hint = tk.Label(inner, text="", bg=T["panel"], fg=T["dim"], font=self.f_small,
                                  anchor="w", justify="left")
        self.play_hint.pack(fill="x", padx=ip, pady=(round(4 * s), 0))

        # the games seeds can be made of
        self.rando = tk.Frame(inner, bg=T["panel"])
        self.l_rando = tk.Label(self.rando, text="RANDOMIZER", bg=T["panel"], fg=T["dim"],
                                font=self.f_label, anchor="w")
        self.l_rando.pack(fill="x", pady=(round(18 * s), round(6 * s)))
        self.rando_desc = tk.Label(self.rando, text="", bg=T["panel"], fg=T["muted"],
                                   font=self.f_small, anchor="w", justify="left")
        self.rando_desc.pack(fill="x")
        self.seed_btn = WolkButton(self.rando, "Make a seed", self.make_seed, self.f_label)

        self.link = tk.Frame(inner, bg=T["panel"])
        self.link.pack(fill="x")
        self.l_link = self._label(self.link, "LINK CABLE", ip)
        self.link_desc = tk.Label(self.link, text="", bg=T["panel"], fg=T["muted"],
                                  font=self.f_small, anchor="w", justify="left")
        self.link_desc.pack(fill="x", padx=ip)
        row = tk.Frame(self.link, bg=T["panel"])
        row.pack(fill="x", padx=ip, pady=(round(8 * s), 0))
        tk.Label(row, text="PLAYER 2", bg=T["panel"], fg=T["muted"],
                 font=self.f_label).pack(side="left")
        self.p2 = tk.StringVar(value="")            # player 2's ROM path; "" = same game
        self.p2_shown = tk.StringVar(value="Same game")
        self.p2.trace_add("write", lambda *_: self._p2_label())
        self.p2_menu = tk.OptionMenu(row, self.p2_shown, "")
        self.p2_menu.config(bg=T["panel2"], fg=T["text"], activebackground=T["hover"],
                            activeforeground=T["accent"], highlightthickness=1,
                            highlightbackground=T["line2"], relief="flat", font=self.f_small,
                            anchor="w", indicatoron=False, width=1)
        self.p2_menu["menu"].config(bg=T["panel2"], fg=T["text"], activebackground=T["hover"],
                                    activeforeground=T["accent"], font=self.f_small)
        self.p2_menu.pack(side="left", fill="x", expand=True, padx=(round(8 * s), 0))
        row = tk.Frame(self.link, bg=T["panel"])
        row.pack(fill="x", padx=ip, pady=(round(6 * s), 0))
        self.l_p2_save = tk.Label(row, text="SAVE", bg=T["panel"], fg=T["muted"],
                                  font=self.f_label)
        self.l_p2_save.pack(side="left")
        self.p2_slots = Segmented(row, [(str(i), str(i)) for i in range(1, 5)], "2",
                                  self._set_p2_slot, self.f_label)
        self.p2_slots.pack(side="left", padx=(round(8 * s), 0))
        self.link_btn = WolkButton(row, "Play linked", self.play_linked, self.f_label)
        self.link_btn.pack(side="right")
        self.together = Together(inner, self)       # in its place for a seed

        foot = tk.Frame(r, bg=T["bg"])
        # given its room before the body, so a short window cuts that off instead
        foot.pack(side="bottom", fill="x", padx=pad, pady=round(10 * s), before=body)
        self.status = tk.Label(foot, text="", bg=T["bg"], fg=T["muted"], font=self.f_small,
                               anchor="w")
        self.status.pack(side="left", fill="x", expand=True)
        tk.Label(foot, text="ESC IN GAME: KEYS AND HOTKEYS", bg=T["bg"], fg=T["dim"],
                 font=self.f_label).pack(side="right")
        self.glitch.add(self.title, self.mark, self.strip)

    def _label(self, parent, text, ip):
        label = tk.Label(parent, text=calm(text), bg=T["panel"], fg=T["dim"], font=self.f_label,
                         anchor="w")
        label.pack(fill="x", padx=ip, pady=(round(18 * self.scale), round(6 * self.scale)))
        return label

    def _wrap(self, e):
        w = max(100, e.width - round(32 * self.scale))
        for label in (self.d_name, self.d_file, self.d_save, self.play_hint, self.link_desc,
                      self.rando_desc):
            label.config(wraplength=w)

    # ── data ──
    def rescan(self, select: Optional[str] = None):
        """Reads the game folders again; select picks that game in the list afterwards."""
        dirs = self.settings["rom_dirs"]
        for d in dirs:
            if os.path.abspath(os.path.expanduser(d)) == paths.DEFAULT_ROMS:
                os.makedirs(paths.DEFAULT_ROMS, exist_ok=True)
        # seeds the randomizer made show up even when their folder isn't in the list
        extra = [paths.RANDOMIZED] if os.path.isdir(paths.RANDOMIZED) else []
        self.games = scan(dirs + extra)
        names = [g.name for g in self.games]
        menu = self.p2_menu["menu"]
        menu.delete(0, "end")
        menu.add_command(label="Same game", command=lambda: self.p2.set(""))
        for g in self.games:
            menu.add_command(label=f"{SYSTEM_LABEL[g.system]:4} {g.name}",
                             command=lambda p=g.path: self.p2.set(p))
        self.p2.set("")
        self.refilter(select)
        shown = ", ".join(d.replace(paths.HOME, "~") for d in dirs) or "no folders"
        self.set_status(f"● {len(names)} GAMES  ·  {shown}")
        self.glitch.now()

    def _p2_label(self):
        g = next((g for g in self.games if g.path == self.p2.get()), None)
        self.p2_shown.set(g.name if g else "Same game")

    def refilter(self, select: Optional[str] = None):
        q = self.search.get().strip().lower()
        want = {"gb": core.GB, "gbc": core.GBC, "gba": core.GBA,
                "3ds": n3ds.N3DS, "n64": n64.N64, "gc": gcsys.GC, "seed": SEED}.get(self.filter_system)
        recent = self.settings.get("recent", {})
        self.shown = [g for g in self.games
                      if (not q or q in g.name.lower()) and (want is None or g.system == want)]
        self.list.delete(0, "end")
        for g in self.shown:
            self.list.insert("end", f" {SYSTEM_LABEL[g.system]:4} {g.name}")
        if self.shown:
            last = max(self.shown, key=lambda g: recent.get(g.path, 0))
            i = self.shown.index(last) if recent.get(last.path) else 0
            if select:
                real = os.path.realpath(select)
                i = next((j for j, g in enumerate(self.shown)
                          if os.path.realpath(g.path) == real), i)
            self.list.selection_set(i)
            self.list.see(i)
        self.show()

    def _set_filter(self, val):
        self.filter_system = val
        self.refilter()

    def _move(self, d):
        self.list.focus_set()
        sel = self.list.curselection()
        i = max(0, min(len(self.shown) - 1, (sel[0] if sel else -1) + d))
        self.list.selection_clear(0, "end")
        self.list.selection_set(i)
        self.show()

    def current(self) -> Optional[Game]:
        sel = self.list.curselection()
        return self.shown[sel[0]] if sel and sel[0] < len(self.shown) else None

    def _set_slot(self, val):
        self.slot = int(val)
        if self.slot == self.p2_slot:
            self.p2_slot = 2 if self.slot == 1 else 1
            self.p2_slots.set(str(self.p2_slot))
        self.show()

    def _set_p2_slot(self, val):
        self.p2_slot = int(val)

    def _fit(self):
        """Make the window tall enough for the game's side of it: how much that takes depends on
        the font. Only when it takes more than before, so a window made smaller stays so."""
        self.fitting = None
        r = self.root
        need = r.winfo_reqheight()
        if need <= self.fitted or r.state() != "normal":
            return
        self.fitted = need
        need = min(need, r.winfo_screenheight() - round(90 * self.scale))
        if need > r.winfo_height():
            r.geometry(f"{r.winfo_width()}x{need}")

    def show(self):
        if self.fitting is None:
            self.fitting = self.root.after(120, self._fit)
        g = self.current()
        on = g is not None
        self.play_btn.set_enabled(on)
        self.link_btn.set_enabled(on)
        seed = g.info.get("seed") if g and g.system == SEED else None
        if g and g.system == SEED:
            self.link.pack_forget()
        else:
            self.link.pack(fill="x")
        if self.together.show(seed, self.slot):
            self.together.pack(fill="x", padx=round(16 * self.scale))
        else:
            self.together.pack_forget()
        if not g:
            self.rando.pack_forget()
            self.d_system.config(text="")
            if self.games:
                self.d_name.config(text="Nothing matches.")
                self.d_file.config(text="")
            else:
                self.d_name.config(text="No games yet.")
                self.d_file.config(text="Put .gb, .gbc, .gba (or .zip), N64 .z64, .n64, "
                                   ".v64, GameCube .rvz, .iso, .gcm, .wia (and Twilight Princess .patch seeds) or "
                                   "decrypted 3DS .3ds, .cci, .cxi, .3dsx files in "
                                   + paths.DEFAULT_ROMS.replace(paths.HOME, "~")
                                   + ", or add a folder.")
            self.d_save.config(text="")
            return
        self.d_system.config(text=SYSTEM_NAME[g.system])
        self.d_name.config(text=g.name)
        self.d_file.config(text=g.path.replace(paths.HOME, "~"))
        if g.system not in (n64.N64, gcsys.GC):
            self.rando.pack_forget()
        if g.system == n3ds.N3DS:
            self._show_3ds(g)
            return
        if g.system == n64.N64:
            self._show_n64(g)
            return
        if g.system == gcsys.GC:
            self._show_gc(g)
            return
        if g.system == SEED:
            self._show_seed(g)
            return
        self.l_save.config(text="SAVE")
        self.l_p2_save.config(text="SAVE")
        self.import_btn.set_enabled(True)
        self.import_btn.set_text("Import .sav")
        self.play_hint.config(text="Press Play again for another window with its own save slot.",
                              fg=T["dim"])
        self.l_link.config(text="LINK CABLE")
        self.link_desc.config(text="Two windows cabled together, for trades and battles.")
        self.link_btn.set_text("Play linked")
        lines = []
        for i in range(1, 5):
            p = paths.save_path(g.path, i)
            if os.path.exists(p):
                st = os.stat(p)
                when = time.strftime("%Y-%m-%d %H:%M", time.localtime(st.st_mtime))
                lines.append(f"{i}  {human_size(st.st_size):>7}  {when}")
            elif i == self.slot:
                lines.append(f"{i}  empty")
        self.d_save.config(text="\n".join(lines))

    def _show_3ds(self, g: Game):
        """3DS: each slot is a whole console (its own system memory, SD card and saves)."""
        self.l_save.config(text="CONSOLE")
        self.l_p2_save.config(text="CONSOLE")
        self.import_btn.set_enabled(False)
        self.l_link.config(text="LOCAL WIRELESS")
        self.link_desc.config(text="Two windows on two consoles, in one local room. These open "
                              "in Azahar's own app; in each window: Multiplayer > Direct "
                              "Connect > Connect.")
        self.link_btn.set_text("Play together")
        lines = []
        for i in range(1, 5):
            if not n3ds.console_started(i):
                if i == self.slot:
                    lines.append(f"{i}  new console")
                continue
            name = n3ds.console_name(i) or f"console {i}"
            where = n3ds.game_save(g.info.get("title_id"), i, self.settings)
            if where:
                when = time.strftime("%Y-%m-%d %H:%M", time.localtime(os.path.getmtime(where)))
                lines.append(f"{i}  {name:<10}  save {when}")
            else:
                lines.append(f"{i}  {name:<10}  no save")
        self.d_save.config(text="\n".join(lines))
        problem = None
        together = None
        if g.info.get("encrypted"):
            problem = "This dump is encrypted. Only decrypted dumps run."
        elif not n3ds.play_engine(g.path, self.settings):
            problem = "The 3DS engine isn't installed. Run the installer again."
        if not problem and not (n3ds.engine() and retro.engine_library()
                                and retro.host_library()):
            together = "Play together for 3DS isn't installed in this copy."
        self.play_btn.set_enabled(problem is None)
        self.link_btn.set_enabled(problem is None and together is None)
        engine = ("Runs on Spark Play's own 3DS engine. "
                  if n3ds.play_engine(g.path, self.settings) == "spark" else "")
        self.play_hint.config(text=problem or together or engine + "For a second window, pick "
                              "another console and press Play again.",
                              fg=T["pink"] if problem else T["dim"])

    def _show_gc(self, g: Game):
        """GameCube: each slot is a memory card, and each game has its own."""
        self.l_save.config(text="MEMORY CARD")
        self.l_p2_save.config(text="MEMORY CARD")
        self.import_btn.set_enabled(False)
        self.l_link.config(text="LINK")
        self.link_desc.config(text="GameCube games don't link. Press Play again for another "
                              "window.")
        self.link_btn.set_text("Play linked")
        self.link_btn.set_enabled(False)
        info = g.info
        lines = [f"ID  {info.get('id', '?')}  {info.get('region', '')}"]
        for i in range(1, 5):
            p = paths.gc_card_path(g.path, i)
            if os.path.exists(p):
                when = time.strftime("%Y-%m-%d %H:%M", time.localtime(os.path.getmtime(p)))
                lines.append(f"{i}  card     {when}")
            elif i == self.slot:
                lines.append(f"{i}  new card")
        self.d_save.config(text="\n".join(lines))
        ok = coregc.available()
        self.play_btn.set_enabled(ok)
        if not ok:
            hint = "The GameCube core isn't built in this copy. Run the installer again."
        elif info.get("seed"):
            hint = "A randomized Twilight Princess. Your own disc has to be in the library too."
        elif start.game_of(info):
            hint = "Still new: save often. Save states work too (F1-F4)."
        else:
            hint = ("Twilight Princess and The Wind Waker are the GameCube games Spark Play is made for. "
                    "Others may not run properly.")
        self.play_hint.config(text=hint, fg=T["dim"] if ok else T["pink"])
        self._show_rando(start.game_of(info) if ok else None)

    def _show_seed(self, g: Game):
        """A seed: played on the player's own copy of the game, which stays as it is."""
        self.l_save.config(text=calm("SAVE"))
        self.import_btn.set_enabled(False)
        seed, problem = g.info.get("seed"), g.info.get("problem")
        lines = []
        if seed:
            self.d_system.config(text=SYSTEM_NAME[SEED] + "  ·  " + ", ".join(dict.fromkeys(
                seeds.GAMES[w.game].upper() for w in seed.worlds)))
            total = sum(len(w.places) for w in seed.worlds)
            for i in range(1, 5):
                found = seeds.Found.for_slot(seed, i)
                found.read()
                if found.order:
                    lines.append(f"{i}  {len(found.order):>3} of {total} places found")
                elif i == self.slot:
                    lines.append(f"{i}  not started")
            game = seed.worlds[net.world_of(seed, self.slot)].game
            if not start.can_play(game):
                problem = f"This version doesn't play {seeds.GAMES[game]} seeds yet."
            elif not any(start.is_for(game, x.info) for x in self.games if x.system != SEED):
                problem = f"It's played on {start.NEEDS[game]}: add yours {'under Play' if TEMPLE else 'to the library'}."
            elif start.no_core(game):
                problem = f"The {start.no_core(game)} core isn't built in this copy. Run the installer again."
        self.d_save.config(text="\n".join(lines))
        self.play_btn.set_enabled(problem is None)
        self.play_hint.config(text=problem or "Played on your own copy of the game, which stays as it is. Its saves "
                              "are its own.", fg=T["pink"] if problem else T["dim"])

    def _show_rando(self, game: Optional[str], hint: Optional[str] = None):
        """The RANDOMIZER part: a button for a game seeds can be made of, or why this copy can't."""
        if not game and not hint:
            self.rando.pack_forget()
            return
        self.rando_desc.config(text="Mixes up where everything in the game is. A seed is a small file, played on "
                               "your own copy, which stays as it is." if game else hint)
        if game:
            self.seed_btn.pack(anchor="w", pady=(round(8 * self.scale), 0))
        else:
            self.seed_btn.pack_forget()
        self.rando.pack(fill="x", padx=round(16 * self.scale), after=self.play_hint)

    def _show_n64(self, g: Game):
        """N64: the save is the cartridge's own chip (.eep, .sra or .fla, whichever it has)."""
        self.l_save.config(text="SAVE")
        self.l_p2_save.config(text="SAVE")
        self.import_btn.set_enabled(True)
        self.import_btn.set_text("Import save")
        self.l_link.config(text="LINK CABLE")
        self.link_desc.config(text="N64 games don't link. Press Play again for another window.")
        self.link_btn.set_text("Play linked")
        self.link_btn.set_enabled(False)
        lines = []
        for i in range(1, 5):
            base = os.path.splitext(paths.save_path(g.path, i))[0]
            found = [base + e for e in N64_SAVES if os.path.exists(base + e)]
            if found:
                st = os.stat(found[0])
                when = time.strftime("%Y-%m-%d %H:%M", time.localtime(st.st_mtime))
                lines.append(f"{i}  {human_size(st.st_size):>7}  {when}")
            elif i == self.slot:
                lines.append(f"{i}  empty")
        self.d_save.config(text="\n".join(lines))
        ok = core64.available()
        self.play_btn.set_enabled(ok)
        self.play_hint.config(text="Press Play again for another window with its own save slot."
                              if ok else "The N64 core isn't built in this copy. Run the "
                              "installer again.", fg=T["dim"] if ok else T["pink"])
        self._show_rando(start.game_of(g.info) if ok else None, start.not_for_seeds(g.info) if ok else None)

    def make_seed(self):
        g = self.current()
        game = start.game_of(g.info) if g and g.system != SEED else None
        if not game:
            return
        win = getattr(self, "seed_win", None)
        if win is not None and win.winfo_exists():
            if win.game == game:
                win.lift()
                win.focus_set()
                return
            win.close()
        self.seed_win = seed_panel.SeedPanel(self, game)

    def join_seed(self):
        win = getattr(self, "join_win", None)
        if win is not None and win.winfo_exists():
            win.lift()
            win.focus_set()
            return
        self.join_win = JoinPanel(self)

    def close(self):
        here = self.together.joined()
        if here and not messagebox.askyesno(
                APP_NAME, f"{', '.join(here)} joined what you're hosting. Closing this window stops that. Close it?",
                parent=self.root):
            return
        self.together.stop_all()
        self.root.destroy()

    def play_path(self, path: str):
        """Starts a seed by its file."""
        real = os.path.realpath(path)
        g = next((x for x in self.games if os.path.realpath(x.path) == real), None)
        if g:
            self._launch([g.path, "--slots", str(self.slot)], [g])

    def set_status(self, text, bad=False):
        self.status.config(text=calm(text), fg=T["pink"] if bad else T["muted"])

    # ── actions ──
    def _launch(self, args: List[str], games: List[Game]):
        try:
            proc = subprocess.Popen(paths.self_command() + ["play"] + args,
                                    env=paths.self_env(), stdout=subprocess.DEVNULL,
                                    stderr=subprocess.PIPE, start_new_session=True)
        except OSError as e:
            self.set_status(f"Couldn't start: {e.strerror}", bad=True)
            self.panel.set_slip(True)
            self.panel.burst(True)
            return
        proc.game_names = " + ".join(g.name for g in games)
        # Read the game's messages as they come: a pipe holds only 64 KB, and a game that
        # fills it (Azahar's engine logs a lot) stops dead until someone reads. Only the
        # last lines are kept, for the message shown if the game ends badly.
        proc.err_tail = deque(maxlen=40)
        proc.err_reader = threading.Thread(target=self._drain, args=(proc,), daemon=True)
        proc.err_reader.start()
        self.procs.append(proc)
        recent = self.settings.setdefault("recent", {})
        for g in games:
            recent[g.path] = int(time.time())
        self.settings["recent"] = dict(sorted(recent.items(), key=lambda kv: -kv[1])[:200])
        try:
            self.save_settings()
        except OSError:
            pass
        self.set_status(f"● PLAYING  {proc.game_names}")
        self.panel.set_slip(False)
        self.panel.burst()
        self.mark.burst()

    def play(self):
        g = self.current()
        if not g:
            return
        self._launch([g.path, "--slots", str(self.slot)], [g])

    def play_linked(self):
        g = self.current()
        if not g:
            return
        other = next((x for x in self.games if x.path == self.p2.get()), g)
        fam = lambda s: {core.GBA: "gba", n3ds.N3DS: "3ds", n64.N64: "n64",
                         gcsys.GC: "gc", SEED: "seed"}.get(s, "gb")
        if fam(other.system) != fam(g.system):
            self.set_status("A 3DS game can only meet another 3DS game." if "3ds" in
                            (fam(g.system), fam(other.system)) else
                            "A Game Boy game can't link with a GBA game.", bad=True)
            self.panel.set_slip(True)
            self.panel.burst(True)
            return
        if other.path == g.path and self.p2_slot == self.slot:
            self.set_status("Pick a different " + ("console" if g.system == n3ds.N3DS else "save")
                            + " for player 2.", bad=True)
            self.panel.burst(True)
            return
        self._launch([g.path, other.path, "--link", "--slots", f"{self.slot},{self.p2_slot}"],
                     [g, other])

    @staticmethod
    def _drain(proc):
        try:
            for line in proc.stderr:
                proc.err_tail.append(line)
        except (OSError, ValueError):
            pass

    def ready(self):
        self.set_status(f"● {len(self.games)} GAMES")

    def _watch(self):
        for proc in list(self.procs):
            code = proc.poll()
            if code is None:
                continue
            self.procs.remove(proc)
            proc.err_reader.join(timeout=1.0)   # the last lines still on their way
            err = b"".join(list(proc.err_tail)).decode("utf-8", "replace").strip()
            if code != 0:
                last = err.splitlines()[-1] if err else f"exit code {code}"
                self.set_status(f"{proc.game_names}: {last.replace('spark-play: ', '')}", bad=True)
                self.panel.set_slip(True)
                self.panel.burst(True)
            else:
                running = len(self.procs)
                if running:
                    self.set_status(f"● {running} RUNNING")
                else:
                    self.ready()
            self.show()
        self.root.after(500, self._watch)

    def import_save(self):
        g = self.current()
        if not g:
            return
        if g.system == SEED:
            return
        n64_game = g.system == n64.N64
        types = ("*.eep *.sra *.fla" if n64_game else "*.sav *.srm *.sa1 *.dsv")
        src = filedialog.askopenfilename(parent=self.root, title="Import a save",
                                         filetypes=[("Saves", types), ("All files", "*")])
        if not src:
            return
        dst = paths.save_path(g.path, self.slot)
        if n64_game:
            ext = os.path.splitext(src)[1].lower()
            if ext not in N64_SAVES:
                self.set_status("An N64 save is a .eep, .sra or .fla file (the kind of chip "
                                "the cartridge has).", bad=True)
                self.panel.burst(True)
                return
            dst = os.path.splitext(dst)[0] + ext
        if os.path.exists(dst) and not messagebox.askyesno(
                APP_NAME, f"Save {self.slot} of {g.name} already exists. Replace it?\n"
                "The current one is kept in saves/backups.", parent=self.root):
            return
        try:
            if os.path.exists(dst):
                from .player import backup_save
                backup_save(dst)
            with open(src, "rb") as fh:
                paths.write_atomic(dst, fh.read())
        except OSError as e:
            self.set_status(f"Import failed: {e.strerror}", bad=True)
            self.panel.burst(True)
            return
        self.set_status(f"● Imported into save {self.slot}")
        self.panel.burst()
        self.show()

    def add_folder(self):
        d = filedialog.askdirectory(parent=self.root, title="Add a games folder",
                                    initialdir=paths.HOME)
        if not d:
            return
        if d not in self.settings["rom_dirs"]:
            self.settings["rom_dirs"].append(d)
            self.save_settings()
        self.rescan()

    def save_settings(self):
        """Writes the settings, keeping what a running game changed in its own menu."""
        paths.refresh_player_keys(self.settings)
        paths.save_settings(self.settings)

    def open_settings(self):
        paths.refresh_player_keys(self.settings)
        from .settings_panel import Settings
        Settings(self)


def main() -> int:
    root = tk.Tk(className="spark-play")
    Library(root)
    root.mainloop()
    return 0
