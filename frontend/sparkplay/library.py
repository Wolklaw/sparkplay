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

from . import APP_NAME, VERSION, core, n3ds, paths, retro
from .shared_widgets import (T, MONO_FAMILIES, Glitch, GlitchPanel, GlitchText, MarkBase,
                             Segmented, Strip, Toggle, WolkButton)

SYSTEM_LABEL = {core.GB: "GB", core.GBC: "GBC", core.GBA: "GBA", n3ds.N3DS: "3DS"}
SYSTEM_NAME = {core.GB: "GAME BOY", core.GBC: "GAME BOY COLOR", core.GBA: "GAME BOY ADVANCE",
               n3ds.N3DS: "3DS  ·  RUNS AS NEW 3DS XL"}
SCAN_EXTS = core.ROM_EXTS + (".zip",) + n3ds.EXTS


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
                if n3ds.is_3ds_path(path):
                    info = n3ds.sniff(path)
                    if info:
                        seen.add(real)
                        out.append(Game(path, n3ds.N3DS, info))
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

        root.title(APP_NAME)
        root.configure(bg=T["bg"])
        root.geometry(f"{round(1000 * s)}x{round(640 * s)}")
        root.minsize(round(760 * s), round(500 * s))
        self.glitch = Glitch(root, not reduced_motion())
        self._build()
        self.rescan()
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
        box.pack(side="left", fill="x", expand=True)
        entry = tk.Entry(box, textvariable=self.search, bg=T["panel"], fg=T["text"],
                         insertbackground=T["accent"], relief="flat", font=self.f_body,
                         highlightthickness=0)
        entry.pack(fill="x", ipady=round(5 * s), ipadx=round(6 * s))
        entry.bind("<Down>", lambda _e: self._move(1))
        entry.bind("<Return>", lambda _e: self.play())
        self.filter = Segmented(bar, [("ALL", "all"), ("GB", "gb"), ("GBC", "gbc"),
                                      ("GBA", "gba"), ("3DS", "3ds")], "all", self._set_filter, self.f_label)
        self.filter.pack(side="right", padx=(round(8 * s), 0))
        listbox_edge = tk.Frame(left, bg=T["line"], padx=1, pady=1)
        listbox_edge.pack(fill="both", expand=True)
        self.list = tk.Listbox(listbox_edge, bg=T["panel"], fg=T["text"], font=self.f_body,
                               selectbackground=T["hover"], selectforeground=T["accent"],
                               activestyle="none", relief="flat", highlightthickness=0,
                               borderwidth=0, exportselection=False)
        self.list.pack(side="left", fill="both", expand=True)
        sb = tk.Scrollbar(listbox_edge, command=self.list.yview, bg=T["panel2"],
                          troughcolor=T["panel"], activebackground=T["line2"],
                          relief="flat", borderwidth=0, highlightthickness=0)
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

        self.l_link = self._label(inner, "LINK CABLE", ip)
        self.link_desc = tk.Label(inner, text="", bg=T["panel"], fg=T["muted"],
                                  font=self.f_small, anchor="w", justify="left")
        self.link_desc.pack(fill="x", padx=ip)
        row = tk.Frame(inner, bg=T["panel"])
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
        row = tk.Frame(inner, bg=T["panel"])
        row.pack(fill="x", padx=ip, pady=(round(6 * s), 0))
        self.l_p2_save = tk.Label(row, text="SAVE", bg=T["panel"], fg=T["muted"],
                                  font=self.f_label)
        self.l_p2_save.pack(side="left")
        self.p2_slots = Segmented(row, [(str(i), str(i)) for i in range(1, 5)], "2",
                                  self._set_p2_slot, self.f_label)
        self.p2_slots.pack(side="left", padx=(round(8 * s), 0))
        self.link_btn = WolkButton(row, "Play linked", self.play_linked, self.f_label)
        self.link_btn.pack(side="right")

        foot = tk.Frame(r, bg=T["bg"])
        foot.pack(fill="x", padx=pad, pady=round(10 * s))
        self.status = tk.Label(foot, text="", bg=T["bg"], fg=T["muted"], font=self.f_small,
                               anchor="w")
        self.status.pack(side="left", fill="x", expand=True)
        tk.Label(foot, text="ESC IN GAME: KEYS AND HOTKEYS", bg=T["bg"], fg=T["dim"],
                 font=self.f_label).pack(side="right")
        self.glitch.add(self.title, self.mark, self.strip)

    def _label(self, parent, text, ip):
        label = tk.Label(parent, text=text, bg=T["panel"], fg=T["dim"], font=self.f_label,
                         anchor="w")
        label.pack(fill="x", padx=ip, pady=(round(18 * self.scale), round(6 * self.scale)))
        return label

    def _wrap(self, e):
        w = max(100, e.width - round(32 * self.scale))
        for label in (self.d_name, self.d_file, self.d_save, self.play_hint, self.link_desc):
            label.config(wraplength=w)

    # ── data ──
    def rescan(self):
        dirs = self.settings["rom_dirs"]
        for d in dirs:
            if os.path.abspath(os.path.expanduser(d)) == paths.DEFAULT_ROMS:
                os.makedirs(paths.DEFAULT_ROMS, exist_ok=True)
        self.games = scan(dirs)
        names = [g.name for g in self.games]
        menu = self.p2_menu["menu"]
        menu.delete(0, "end")
        menu.add_command(label="Same game", command=lambda: self.p2.set(""))
        for g in self.games:
            menu.add_command(label=f"{SYSTEM_LABEL[g.system]:4} {g.name}",
                             command=lambda p=g.path: self.p2.set(p))
        self.p2.set("")
        self.refilter()
        shown = ", ".join(d.replace(paths.HOME, "~") for d in dirs) or "no folders"
        self.set_status(f"● {len(names)} GAMES  ·  {shown}")
        self.glitch.now()

    def _p2_label(self):
        g = next((g for g in self.games if g.path == self.p2.get()), None)
        self.p2_shown.set(g.name if g else "Same game")

    def refilter(self):
        q = self.search.get().strip().lower()
        want = {"gb": core.GB, "gbc": core.GBC, "gba": core.GBA,
                "3ds": n3ds.N3DS}.get(self.filter_system)
        recent = self.settings.get("recent", {})
        self.shown = [g for g in self.games
                      if (not q or q in g.name.lower()) and (want is None or g.system == want)]
        self.list.delete(0, "end")
        for g in self.shown:
            self.list.insert("end", f" {SYSTEM_LABEL[g.system]:4} {g.name}")
        if self.shown:
            last = max(self.shown, key=lambda g: recent.get(g.path, 0))
            i = self.shown.index(last) if recent.get(last.path) else 0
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

    def show(self):
        g = self.current()
        on = g is not None
        self.play_btn.set_enabled(on)
        self.link_btn.set_enabled(on)
        if not g:
            self.d_system.config(text="")
            if self.games:
                self.d_name.config(text="Nothing matches.")
                self.d_file.config(text="")
            else:
                self.d_name.config(text="No games yet.")
                self.d_file.config(text="Put .gb, .gbc, .gba (or .zip) or decrypted 3DS "
                                   ".3ds, .cci, .cxi, .3dsx files in "
                                   + paths.DEFAULT_ROMS.replace(paths.HOME, "~")
                                   + ", or add a folder.")
            self.d_save.config(text="")
            return
        self.d_system.config(text=SYSTEM_NAME[g.system])
        self.d_name.config(text=g.name)
        self.d_file.config(text=g.path.replace(paths.HOME, "~"))
        if g.system == n3ds.N3DS:
            self._show_3ds(g)
            return
        self.l_save.config(text="SAVE")
        self.l_p2_save.config(text="SAVE")
        self.import_btn.set_enabled(True)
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

    def set_status(self, text, bad=False):
        self.status.config(text=text, fg=T["pink"] if bad else T["muted"])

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
            paths.save_settings(self.settings)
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
        fam = lambda s: {core.GBA: "gba", n3ds.N3DS: "3ds"}.get(s, "gb")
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
                self.set_status(f"● {running} RUNNING" if running else
                                f"● {len(self.games)} GAMES")
            self.show()
        self.root.after(500, self._watch)

    def import_save(self):
        g = self.current()
        if not g:
            return
        src = filedialog.askopenfilename(parent=self.root, title="Import a save",
                                         filetypes=[("Saves", "*.sav *.srm *.sa1 *.dsv"),
                                                    ("All files", "*")])
        if not src:
            return
        dst = paths.save_path(g.path, self.slot)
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
            paths.save_settings(self.settings)
        self.rescan()

    def open_settings(self):
        Settings(self)


class Settings(tk.Toplevel):
    def __init__(self, lib: Library):
        super().__init__(lib.root, bg=T["panel"])
        self.lib = lib
        s = lib.scale
        ip = round(16 * s)
        self.title("Spark Play settings")
        self.transient(lib.root)
        st = lib.settings

        def label(text):
            tk.Label(self, text=text, bg=T["panel"], fg=T["dim"], font=lib.f_label,
                     anchor="w").pack(fill="x", padx=ip, pady=(ip, round(6 * s)))

        label("GAME FOLDERS")
        self.dirs = tk.Frame(self, bg=T["panel"])
        self.dirs.pack(fill="x", padx=ip)
        self._dirs()
        label("GBA BIOS")
        row = tk.Frame(self, bg=T["panel"])
        row.pack(fill="x", padx=ip)
        self.bios = tk.Label(row, bg=T["panel"], fg=T["text"], font=lib.f_small, anchor="w")
        self.bios.pack(side="left", fill="x", expand=True)
        WolkButton(row, "Clear", self._clear_bios, lib.f_label).pack(side="right")
        WolkButton(row, "Choose", self._pick_bios, lib.f_label).pack(side="right",
                                                                     padx=(0, round(6 * s)))
        self._bios_text()
        label("CONTROLS AND SOUND")
        Toggle(self, "Pad: right button is A (Nintendo layout)", st.get("nintendo_buttons", True),
               lambda v: self._set("nintendo_buttons", v), lib.f_label).pack(anchor="w", padx=ip)
        Toggle(self, "Sound from every window, not just the active one",
               st.get("audio_all_windows", False),
               lambda v: self._set("audio_all_windows", v), lib.f_label).pack(
            anchor="w", padx=ip, pady=(round(6 * s), 0))
        Toggle(self, "3DS: Spark Play's own engine (off: Azahar's)",
               st.get("3ds_engine", "spark") == "spark",
               lambda v: self._set("3ds_engine", "spark" if v else "azahar"), lib.f_label).pack(
            anchor="w", padx=ip, pady=(round(6 * s), 0))
        tk.Label(self, text="Saves: " + paths.SAVES.replace(paths.HOME, "~"),
                 bg=T["panel"], fg=T["dim"], font=lib.f_small, anchor="w").pack(
            fill="x", padx=ip, pady=(ip, ip))

    def _set(self, key, val):
        self.lib.settings[key] = val
        paths.save_settings(self.lib.settings)

    def _dirs(self):
        for w in self.dirs.winfo_children():
            w.destroy()
        lib = self.lib
        for d in lib.settings["rom_dirs"]:
            row = tk.Frame(self.dirs, bg=T["panel"])
            row.pack(fill="x", pady=(0, round(4 * lib.scale)))
            tk.Label(row, text=d.replace(paths.HOME, "~"), bg=T["panel"], fg=T["text"],
                     font=lib.f_small, anchor="w").pack(side="left", fill="x", expand=True)
            WolkButton(row, "Remove", lambda d=d: self._remove(d), lib.f_label,
                       variant="danger").pack(side="right")

    def _remove(self, d):
        self.lib.settings["rom_dirs"].remove(d)
        paths.save_settings(self.lib.settings)
        self._dirs()
        self.lib.rescan()

    def _bios_text(self):
        b = self.lib.settings.get("gba_bios")
        self.bios.config(text=b.replace(paths.HOME, "~") if b else
                         "Built-in replacement (a dump from your own GBA is more exact)")

    def _pick_bios(self):
        p = filedialog.askopenfilename(parent=self, title="GBA BIOS (16 KB)",
                                       filetypes=[("BIOS", "*.bin *.rom *.bios"), ("All", "*")])
        if not p:
            return
        if os.path.getsize(p) != 16384:
            messagebox.showerror(APP_NAME, "A GBA BIOS is exactly 16 KB; this file isn't.",
                                 parent=self)
            return
        os.makedirs(paths.BIOS_DIR, exist_ok=True)
        dst = os.path.join(paths.BIOS_DIR, "gba_bios.bin")
        shutil.copyfile(p, dst)
        self._set("gba_bios", dst)
        self._bios_text()

    def _clear_bios(self):
        self._set("gba_bios", "")
        self._bios_text()


def main() -> int:
    root = tk.Tk(className="spark-play")
    Library(root)
    root.mainloop()
    return 0
