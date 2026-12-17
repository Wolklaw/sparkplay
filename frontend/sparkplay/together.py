"""Playing a seed with others, in the library: hosting one, joining one, and whose world is played.
The connections themselves are rando/net.py's."""

import os
import threading
import time
from typing import Dict, List, Optional, Tuple

import tkinter as tk

from . import APP_NAME, TEMPLE, native64
from .rando import net, seed as seeds, start
from .seed_panel import entry_box, file_name, unique_path
from .shared_widgets import T, GlitchPanel, GlitchText, Strip, WolkButton, calm, cased

LOOK_MS = 500
HOST_NEAR = 2.0             # seconds: a host that can be reached just like that has been by then
WAIT_FOR_HOST = 1800.0      # seconds for a host to be given the answer in


def world_names(seed: seeds.Seed) -> List[str]:
    """The seed's worlds, as they're picked from: whose, and which game if that's needed."""
    players, games = {w.player for w in seed.worlds}, {w.game for w in seed.worlds}
    out: List[str] = []
    for w in seed.worlds:
        name = seeds.GAMES[w.game] if len(players) == 1 else w.player if len(games) == 1 else \
            f"{w.player}: {seeds.GAMES[w.game]}"
        out.append(name if name not in out else f"{name} ({len(out) + 1})")
    return out


def get_ready(lib, seed: seeds.Seed, world: int) -> None:
    """The native code of the game that's going to be played: it's built once, which takes a while."""
    rom = next((g.path for g in lib.games if start.is_for(seed.worlds[world].game, g.info)), None)

    def do():
        what, key, _ = native64.state(rom, lib.settings)
        if what == "build":
            native64.start_build(os.path.abspath(rom), key)
    if rom:
        threading.Thread(target=do, daemon=True).start()


class Together(tk.Frame):
    """The library's part for a seed with more than one world. It's beside the list, so it's the
    seed that's picked there that it's about; hosting goes on when another is."""

    def __init__(self, parent: tk.Misc, lib):
        super().__init__(parent, bg=T["panel"])
        self.lib, self.seed, self.slot = lib, None, 1
        self.hosts: Dict[Tuple[str, int], net.Host] = {}
        self.shown: object = None                   # what's known of the outside, in the window
        self.door_code = ""
        self.said: Dict[Tuple[str, int], List[str]] = {}
        s = lib.scale
        self.as_row = tk.Frame(self, bg=T["panel"])
        tk.Label(self.as_row, text=calm("PLAYING AS"), bg=T["panel"], fg=T["muted"], font=lib.f_label).pack(side="left")
        self.picked = tk.StringVar()
        self.menu = tk.OptionMenu(self.as_row, self.picked, "")
        self.menu.config(bg=T["panel2"], fg=T["text"], activebackground=T["hover"], activeforeground=T["accent"],
                         highlightthickness=1, highlightbackground=T["line2"], relief="flat", font=lib.f_small,
                         anchor="w", indicatoron=False, width=1)
        self.menu["menu"].config(bg=T["panel2"], fg=T["text"], activebackground=T["hover"],
                                 activeforeground=T["accent"], font=lib.f_small)
        self.menu.pack(side="left", fill="x", expand=True, padx=(round(8 * s), 0))

        self.box = tk.Frame(self, bg=T["panel"])
        tk.Label(self.box, text=calm("MULTIPLAYER"), bg=T["panel"], fg=T["dim"], font=lib.f_label, anchor="w").pack(
            fill="x", pady=(round(18 * s), round(6 * s)))
        top = tk.Frame(self.box, bg=T["panel"])
        top.pack(fill="x")
        self.state = tk.Label(top, text="", bg=T["panel"], fg=T["muted"], font=lib.f_small, anchor="w",
                              justify="left", width=1)
        self.state.pack(side="left", fill="x", expand=True)
        self.state.bind("<Configure>", self._wrap)
        self.stop_btn = WolkButton(top, "Stop hosting", self.stop, lib.f_label)
        self.invite = tk.StringVar()
        self.invite_box = tk.Frame(self.box, bg=T["panel"])
        box = entry_box(self.invite_box, self.invite, lib.f_body)
        box.entry.config(state="readonly", readonlybackground=T["panel2"])
        box.pack(side="left", fill="x", expand=True)
        self.copy_btn = WolkButton(self.invite_box, "Copy", self.copy, lib.f_label)
        self.note = tk.Label(self.box, text="", bg=T["panel"], fg=T["dim"], font=lib.f_small, anchor="w",
                             justify="left")
        self.back = tk.Frame(self.box, bg=T["panel"])
        tk.Label(self.back, text=calm("THEIR ANSWER"), bg=T["panel"], fg=T["dim"], font=lib.f_label, anchor="w").pack(
            fill="x", pady=(round(10 * s), round(4 * s)))
        self.answer = tk.StringVar()
        box = entry_box(self.back, self.answer, lib.f_body)
        box.entry.bind("<Return>", lambda _e: self.let_in())
        box.pack(side="left", fill="x", expand=True)
        WolkButton(self.back, "Let in", self.let_in, lib.f_label).pack(side="left", padx=(round(6 * s), 0))
        self.buttons = tk.Frame(self.box, bg=T["panel"])
        self.host_btn = WolkButton(self.buttons, "Host", self.host, lib.f_label)
        self.leave_btn = WolkButton(self.buttons, "Leave", self.leave, lib.f_label)
        self.answer_btn = WolkButton(self.buttons, "Copy answer", self.copy_answer, lib.f_label)
        self.door: Optional[net.Direct] = None      # while our address is being asked for
        self.note.bind("<Configure>", self._wrap)
        self.next_look = self.after(LOOK_MS, self._look)
        self.bind("<Destroy>", lambda e: e.widget is self and self.after_cancel(self.next_look))

    def _wrap(self, e):
        e.widget.config(wraplength=max(100, e.width))

    @property
    def mine(self) -> Optional[net.Host]:
        return self.hosts.get((self.seed.id, self.slot)) if self.seed else None

    def show(self, seed: Optional[seeds.Seed], slot: int) -> bool:
        """False: there's nothing to show of this seed."""
        self.seed, self.slot = seed, slot
        if not seed or len(seed.worlds) < 2:
            return False
        names, m = world_names(seed), self.menu["menu"]
        m.delete(0, "end")
        for i, name in enumerate(names):
            m.add_command(label=name, command=lambda i=i: self.pick(i))
        self.picked.set(names[net.world_of(seed, slot)])
        self.as_row.pack(fill="x", pady=(round(12 * self.lib.scale), 0))
        if len({w.player for w in seed.worlds}) > 1:
            self.box.pack(fill="x")
            self.refresh()
        else:
            self.box.pack_forget()
        return True

    def refresh(self):
        s, h = self.lib.scale, self.mine
        to = net.read_invite(net.remembered(self.seed, self.slot).get("invite", ""))
        for w in (self.invite_box, self.note, self.back, self.buttons, self.host_btn, self.stop_btn, self.copy_btn,
                  self.leave_btn, self.answer_btn):
            w.pack_forget()
        left = {"side": "left", "padx": (0, round(6 * s))}
        if h:
            names = ", ".join(h.names())
            self.state.config(text=calm("● HOSTING") + f"  ·  {names + ' joined' if names else 'nobody has joined yet'}",
                              fg=T["accent"])
            self.shown = self.outside()
            asking = h.direct and not h.direct.asked
            self.invite.set("Looking up your address" if asking else net.invite(h.invite))
            self.invite_box.pack(fill="x", pady=(round(6 * s), 0))
            if h.direct and (asking or h.direct.public):
                note = f"Send the invite to whoever you're playing with. If they're somewhere else, their {APP_NAME} " \
                       "gives them an answer to send back to you. Leave this window open while you play."
                if h.direct.varies:
                    note += f" Your network may not let them in: if it doesn't, forward port {h.port} to this computer."
            else:
                note = "Anyone on your network can join with this invite, for as long as this window is open. " \
                       f"Your internet address couldn't be found. Port {h.port} has to be forwarded to this " \
                       "computer for anyone else to join."
            self.note.config(text=note)
            self.note.pack(fill="x", pady=(round(4 * s), 0))
            if h.direct:
                self.back.pack(fill="x")
            if not asking:
                self.copy_btn.pack(side="left", padx=(round(6 * s), 0))
            self.stop_btn.pack(side="right")
            return
        elif to:
            self.state.config(text=f"Joined: {to.at[0][0]}. The game connects as you play, and what you find while "
                              "it can't is passed on later.", fg=T["muted"])
            self.note.config(text="If it no longer connects, send the host a new answer.")
            self.note.pack(fill="x", pady=(round(4 * s), 0))
            self.answer_btn.pack(**left)
            self.leave_btn.pack(**left)
        else:
            what = ("What one of you finds, everyone playing the same game gets too." if self.seed.original
                    else "What you find can be someone else's.")
            self.state.config(text=what + " Host it and send them the invite, or join someone who's hosting it.",
                              fg=T["muted"])
            self.host_btn.pack(**left)
        self.buttons.pack(fill="x", pady=(round(8 * s), 0))

    def _look(self):
        for key, h in self.hosts.items():
            names = h.names()
            old = self.said.get(key, [])
            if names != old:
                self.said[key] = names
                for n in names:
                    if n not in old:
                        self.lib.set_status(f"● {n} joined {h.seed.name}")
                if h is self.mine:
                    self.refresh()
                    self.lib.panel.burst()
        if self.mine and self.shown != self.outside():
            self.refresh()
        if self.door:
            at = net.answer(self.door)
            if at:
                self.clipboard_clear()
                self.clipboard_append(net.invite(net.Invite(at, self.door_code)))
                self.lib.set_status("● COPIED  ·  send it to the host")
                self.lib.strip.burst()
                self.door.close()
                self.door = None
        self.next_look = self.after(LOOK_MS, self._look)

    def outside(self) -> object:
        """What's known of how the outside sees what's hosted."""
        d = self.mine.direct if self.mine else None
        return d and (d.asked, d.public, d.varies)

    # ── actions ──
    def pick(self, i: int):
        self.remember(world=str(i + 1))
        get_ready(self.lib, self.seed, i)
        self.lib.show()
        self.lib.strip.burst()

    def remember(self, **what: str) -> bool:
        try:
            net.remember(self.seed, self.slot, **what)
            return True
        except OSError as e:
            self.fail(f"Couldn't write that down: {e.strerror}")
            return False

    def fail(self, text: str):
        self.lib.set_status(text, bad=True)
        self.lib.panel.burst(True)

    def host(self):
        if self.mine:
            return
        try:
            self.hosts[self.seed.id, self.slot] = net.host(self.seed, self.slot)
        except OSError as e:
            self.fail(f"Couldn't host it: {e.strerror}")
            return
        self.lib.set_status(f"● HOSTING  {self.seed.name}")
        self.lib.show()
        self.lib.panel.burst()
        self.lib.title.burst()

    def stop(self):
        h = self.hosts.pop((self.seed.id, self.slot), None)
        self.said.pop((self.seed.id, self.slot), None)
        if h:
            h.stop()
            self.lib.set_status(f"● NOT HOSTING  {self.seed.name}")
        self.lib.show()
        self.lib.panel.burst()

    def copy(self):
        self.clipboard_clear()
        self.clipboard_append(self.invite.get())
        self.lib.set_status("● COPIED")
        self.lib.strip.burst()

    def let_in(self):
        h = self.mine
        if not h:
            return
        try:
            ok = net.let_in(h, self.answer.get())
        except OSError as e:
            self.fail(f"Couldn't write that down: {e.strerror}")
            return
        if not ok:
            self.fail("That isn't an answer to this invite")
            return
        self.answer.set("")
        self.lib.set_status("● LETTING THEM IN")
        self.lib.panel.burst()

    def copy_answer(self):
        to = net.read_invite(net.remembered(self.seed, self.slot).get("invite", ""))
        if to and not self.door:
            self.door, self.door_code = net.door(to.code), to.code
            self.lib.set_status("● LOOKING UP YOUR ADDRESS")

    def leave(self):
        if self.remember(invite=""):
            self.lib.show()
            self.lib.panel.burst()

    def joined(self) -> List[str]:
        """Everyone who's joined something that's hosted here."""
        return sorted({n for h in self.hosts.values() for n in h.names()})

    def stop_all(self):
        for h in self.hosts.values():
            h.stop()
        self.hosts.clear()


class JoinPanel(tk.Toplevel):
    """Takes an invite, gets the seed from whoever's hosting it, and asks which player you are."""

    def __init__(self, lib):
        super().__init__(lib.root, bg=T["bg"])
        self.lib, self.slot = lib, lib.slot
        s = lib.scale
        self.title("Join a friend" if TEMPLE else "Join a seed")
        self.transient(lib.root)
        self.geometry(f"{round(640 * s)}x{round(440 * s)}")
        self.minsize(round(560 * s), round(380 * s))
        self.text = tk.StringVar()
        self.seed: Optional[seeds.Seed] = None
        self.to: Optional[net.Invite] = None
        self.got: List[object] = []         # from the thread that gets the seed
        self.busy = False
        self.door: Optional[net.Direct] = None
        self.stop = threading.Event()
        self._build()
        self.bind("<Escape>", lambda _e: self.destroy())
        self.bind("<Destroy>", lambda e: e.widget is self and self.stop.set())
        self.after(450, lambda: self.winfo_exists() and self.heading.burst())

    def _build(self):
        lib, s = self.lib, self.lib.scale
        pad, ip = round(14 * s), round(18 * s)
        head = tk.Frame(self, bg=T["bg"])
        head.pack(fill="x", padx=pad, pady=(pad, round(6 * s)))
        self.heading = GlitchText(head, "JOIN A FRIEND" if TEMPLE else "JOIN A SEED", lib.f_head, T["bg"])
        self.heading.pack(side="left")
        tk.Label(head, text=calm(f"SAVE {self.slot}"), bg=T["bg"], fg=T["dim"], font=lib.f_label).pack(side="right")
        self.strip = Strip(self)
        self.strip.pack(fill="x", padx=pad)
        foot = tk.Frame(self, bg=T["bg"])
        foot.pack(side="bottom", fill="x", padx=pad, pady=round(10 * s))
        self.go = WolkButton(foot, "Join", self.join, lib.f_head, variant="primary", pady=round(6 * s))
        self.go.pack(side="right")
        self.status = tk.Label(foot, text="", bg=T["bg"], fg=T["muted"], font=lib.f_small, anchor="w",
                               justify="left")
        self.status.pack(side="left", fill="x", expand=True)
        self.status.bind("<Configure>", lambda e: self.status.config(wraplength=max(100, e.width)))
        self.panel = GlitchPanel(self, T["panel"])
        self.panel.pack(fill="both", expand=True, padx=pad, pady=(round(10 * s), 0))
        self.body = tk.Frame(self.panel.inner, bg=T["panel"])
        self.body.pack(fill="both", expand=True, padx=ip, pady=ip)
        tk.Label(self.body, text=calm("INVITE"), bg=T["panel"], fg=T["dim"], font=lib.f_label, anchor="w").pack(fill="x")
        box = entry_box(self.body, self.text, lib.f_body)
        box.pack(fill="x", pady=round(6 * s))
        box.entry.bind("<Return>", lambda _e: self.join())
        box.entry.focus_set()
        tk.Label(self.body, text="Whoever's hosting has it. It looks like 192.168.1.20#K7QX2MPA.", bg=T["panel"],
                 fg=T["dim"], font=lib.f_small, anchor="w").pack(fill="x")
        self.back = tk.Frame(self.body, bg=T["panel"])
        tk.Label(self.back, text=calm("YOUR ANSWER"), bg=T["panel"], fg=T["dim"], font=lib.f_label, anchor="w").pack(
            fill="x", pady=(round(16 * s), 0))
        row = tk.Frame(self.back, bg=T["panel"])
        row.pack(fill="x", pady=round(6 * s))
        self.answer = tk.StringVar()
        box = entry_box(row, self.answer, lib.f_body)
        box.entry.config(state="readonly", readonlybackground=T["panel2"])
        box.pack(side="left", fill="x", expand=True)
        WolkButton(row, "Copy", self.copy, lib.f_label).pack(side="left", padx=(round(6 * s), 0))
        hint = tk.Label(self.back, text=f"Send this to the host, who pastes it into their {APP_NAME}. You're let in "
                        "as soon as they have, so leave this window open.", bg=T["panel"], fg=T["dim"],
                        font=lib.f_small, anchor="w", justify="left")
        hint.pack(fill="x")
        hint.bind("<Configure>", lambda e: hint.config(wraplength=max(100, e.width)))
        self.who = tk.Frame(self.body, bg=T["panel"])
        self.who.pack(fill="both", expand=True, pady=(round(16 * s), 0))
        lib.glitch.add(self.heading, self.strip, self.panel)

    def say(self, text: str, bad: bool = False):
        self.status.config(text=calm(text), fg=T["pink"] if bad else T["muted"])
        self.panel.set_slip(bad)
        if bad:
            self.panel.burst(True)
            self.heading.burst(True)

    def join(self):
        if self.busy:
            return
        self.to = net.read_invite(self.text.get())
        if not self.to:
            self.say("That isn't an invite.", bad=True)
            return
        self.busy, self.got = True, []
        self.go.set_enabled(False)
        self.say("● REACHING THE HOST")
        self.door = net.door(self.to.code)
        self.since = time.monotonic()

        def get(to=self.to, got=self.got, door=self.door, stop=self.stop):
            try:
                while not stop.is_set():
                    try:
                        got.append(net.get_seed(to, door, stop))
                        break
                    except net.Gone as e:
                        if not door or time.monotonic() - self.since > WAIT_FOR_HOST:
                            got.append(e)
                            break
                        stop.wait(1)
            except (net.Refused, ValueError) as e:
                got.append(e)
            finally:
                if door:
                    door.close()
        threading.Thread(target=get, daemon=True).start()
        self._wait()

    def copy(self):
        self.clipboard_clear()
        self.clipboard_append(self.answer.get())
        self.say("● COPIED  ·  waiting for the host")
        self.strip.burst()

    def _wait(self):
        if not self.winfo_exists():
            return
        if not self.got:
            at = self.door and time.monotonic() - self.since > HOST_NEAR and net.answer(self.door)
            if at and not self.back.winfo_manager():
                self.answer.set(net.invite(net.Invite(at, self.to.code)))
                self.back.pack(fill="x", before=self.who)
                self.panel.burst()
                self.say("● WAITING FOR THE HOST")
            self.lib.root.after(100, self._wait)
            return
        self.busy = False
        self.go.set_enabled(True)
        self.back.pack_forget()
        got = self.got[0]
        if isinstance(got, seeds.Seed):
            self.ask(got)
        elif isinstance(got, net.Gone):
            self.say("Couldn't reach the host. Is it hosting now, and on a network this computer can get to?", bad=True)
        elif isinstance(got, net.Refused):
            self.say(str(got), bad=True)
        else:
            self.say(f"The host's seed can't be used: {got}.", bad=True)

    def ask(self, seed: seeds.Seed):
        self.seed = seed
        s, lib = self.lib.scale, self.lib
        for w in self.who.winfo_children():
            w.destroy()
        tk.Label(self.who, text=f"{cased(seed.name[:60])}: {cased('Who are you?')}", bg=T["panel"], fg=T["dim"],
                 font=lib.f_label, anchor="w").pack(fill="x", pady=(0, round(6 * s)))
        grid = tk.Frame(self.who, bg=T["panel"])
        grid.pack(fill="x")
        for i, name in enumerate(world_names(seed)):
            WolkButton(grid, name[:30], lambda i=i: self.be(i), lib.f_label).grid(
                row=i // 3, column=i % 3, sticky="ew", padx=(0, round(6 * s)), pady=(0, round(6 * s)))
        self.say("● FOUND IT")
        self.panel.burst(True)
        self.heading.burst()

    def be(self, world: int):
        seed, to = self.seed, self.to
        path = next((g.path for g in self.lib.games if getattr(g.info.get("seed"), "id", None) == seed.id), None)
        try:
            if not path:
                path = unique_path(file_name(seed.name), seeds.EXT)
                seed.write(path)
            net.remember(seed, self.slot, world=str(world + 1), invite=net.invite(to), code="", port="")
        except OSError as e:
            self.say(f"Couldn't write the seed: {e.strerror}", bad=True)
            return
        get_ready(self.lib, seed, world)
        self.lib.rescan(select=path)
        self.lib.set_status(f"● JOINED  {os.path.basename(path)}")
        self.lib.panel.burst(True)
        self.destroy()
