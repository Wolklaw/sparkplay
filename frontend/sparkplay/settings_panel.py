"""The settings window: pages down the left, the page's settings on the right, scrolling.

What a game's pause menu changes too is in paths.PLAYER_KEYS."""

import os
import shutil
import tkinter as tk
from tkinter import filedialog, messagebox

from . import APP_NAME, core64, native64, paths
from .scroll import Scrollbar
from .shared_widgets import T, GlitchPanel, GlitchText, Segmented, Strip, Toggle, WolkButton, calm, cased

SCALES = [("1x", "1"), ("2x", "2"), ("3x", "3"), ("4x", "4"), ("WINDOW", "window")]
MSAAS = [("OFF", 0), ("2x", 2), ("4x", 4), ("8x", 8)]
ANISOS = [("OFF", 0), ("2x", 2), ("4x", 4), ("8x", 8), ("16x", 16)]
PERCENT = [("OFF", 0), ("25%", 25), ("50%", 50), ("75%", 75), ("100%", 100)]
SPEEDS = [("50%", 50), ("75%", 75), ("100%", 100), ("150%", 150), ("200%", 200)]
TEXT = [("NORMAL", 0), ("2x", 1), ("3x", 2), ("5x", 4)]
SIZES = [(f"{p}%", p) for p in core64.LINK_SIZES]
MASKS = [("NONE", 0)] + [(core64.MM_MASK_NAMES[m - 1].upper(), m) for m in core64.MM_MASKS_OFFERED]
LATER = "These apply from the next launch. In game, the pause menu changes them too."

# The pages made of nothing but settings: (key, name, what it does, default) for an on/off one.
Z64_GAME = [
    ("n64_fast_chests", "Fast chests", "Every chest opens with the short animation."),
    ("n64_fast_songs", "Fast songs", "After you play a song, its effect starts without the song "
     "being played back."),
    ("n64_fast_transform", "Fast mask changes", "Majora's Mask: the Deku, Goron and Zora masks go "
     "on and off in under 2 seconds."),
    ("n64_fast_push", "Fast block push", "Push and pull blocks move two to three "
     "times as fast, with a shorter rest between pushes."),
    ("n64_skip_intro", "Skip the intro", "From the Nintendo logo straight to the file select."),
    ("n64_skip_area_intros", "Skip area intros", "No camera pan over a place the first time you "
     "enter it. Story scenes and boss introductions still play."),
    ("n64_skip_cutscenes", "Start skips cutscenes", "Press Start in a cutscene to run through it at "
     "high speed, text included, up to a question or a song to play. Start again stops that. In "
     "Ocarina of Time, the ones that play as you enter an area are skipped whole."),
    ("n64_remember_save", "Start where saved", "Ocarina of Time: a loaded file starts at the "
     "entrance Link last came in by, not at his house or the Temple of Time. Dungeons and grottos "
     "work as in the game."),
    ("n64_autosave", "Autosave", "The file is saved a moment after Link comes into a new area. "
     "Ocarina of Time loads there with Start where saved on. Majora's Mask loads there, at that "
     "time, until the game saves the file itself, as with the Song of Time. Turned off, the last "
     "autosave loads once more."),
    ("n64_no_shake", "No camera shake", ""),
    ("n64_no_lowhp_beep", "No low-health beep", "In Ocarina of Time, Link also stops looking tired."),
    ("n64_no_navi_call", "No call from Navi or Tatl", "No \"Hey!\" when the C-up icon flashes. The talks Navi and Tatl start on their own wait for C-up too."),
    ("n64_full_detail_link", "Full-detail Link", "Ocarina of Time: the game never swaps Link for his "
     "low-detail model when he is a little away from the camera."),
    ("n64_far_actors", "Far actors", "People and objects past their draw distance are still drawn. "
     "They stand still until Link gets near, as the game only moves them then."),
]
Z64_DPAD = [
    ("n64_dpad_menus", "D-pad in menus", "It moves the cursor in the pause menu and the file select."),
    ("n64_dpad_equip", "D-pad boots and tunics", "Ocarina of Time, adult Link: left Iron Boots, right "
     "Hover Boots, up Goron Tunic, down Zora Tunic. Press again for the Kokiri ones."),
    ("n64_dpad_items", "D-pad masks and ocarina", "Majora's Mask: up Goron Mask, left Deku Mask, right "
     "Zora Mask, down the ocarina, whatever is on the C buttons."),
]
Z64_CHEATS = [
    ("n64_inf_health", "Infinite health", "Hearts fill back up after a hit. A hit that takes the last "
     "heart still kills."),
    ("n64_inf_magic", "Infinite magic", "The meter fills back up once a spell is done, if the file has "
     "magic."),
    ("n64_inf_ammo", "Infinite ammo", "Sticks, nuts, bombs, bombchus, arrows and seeds you have stay "
     "full."),
    ("n64_inf_rupees", "Infinite rupees", "The wallet stays full."),
    ("n64_inf_keys", "Infinite small keys", "Every dungeon with small keys has one, so each locked door "
     "opens."),
    ("n64_all_tokens", "All Gold Skulltula tokens", "The count is 100 in Ocarina of Time and 30 in each "
     "Spider House in Majora's Mask, so their rewards are there to take. The count stays when this is "
     "turned off."),
]
TP_GAME = [
    ("tp_fast_text", "Instant text", "Each text box is there at once, not letter by letter."),
    ("tp_rupees_once", "Rupee messages once", "Once you have had a colour of rupee, its message doesn't "
     "come back each time you load the file."),
    ("tp_no_lowhp_beep", "No low-health beep", ""),
    ("tp_quick_wolf", "D-pad down changes to the wolf and back", "Once you have the Shadow Crystal, "
     "wherever Midna would do it. Up still opens the item wheel."),
    ("tp_quick_boots", "Left stick click puts the iron boots on and off", "On the keyboard, B. They stay on "
     "until you take them off, and needn't be on an item button."),
    ("tp_autosave", "Autosave", "The file is saved a moment after Link comes into a new area or room. "
     "Loading it starts where the game's own save would."),
    ("tp_fast_climb", "Faster climbing", "Ladders, vines and fences."),
    ("tp_skip_logos", "Skip the logos", "From the health and safety screen to the title."),
]
TP_CHEATS = [
    ("tp_inf_health", "Infinite health", "Hearts fill back up after a hit. A hit that takes the last "
     "heart still kills."),
    ("tp_inf_oil", "Infinite lantern oil", ""),
    ("tp_inf_ammo", "Infinite ammo", "Arrows, slingshot pellets and bombs stay full. A bomb bag that's "
     "empty stays empty."),
    ("tp_inf_rupees", "Infinite rupees", "The wallet stays full."),
    ("tp_inf_keys", "Infinite small keys", "Every dungeon with small keys has one, so each locked door "
     "opens."),
    ("tp_all_poes", "All Poe souls", "The count is 60, so Jovani's rewards are there to take. The count "
     "stays when this is turned off."),
]
WW_CHEATS = [
    ("ww_inf_health", "Infinite health", "Hearts fill back up after a hit. A hit that takes the last "
     "heart still kills."),
    ("ww_inf_magic", "Infinite magic", "The meter stays full, once Link has magic."),
    ("ww_inf_ammo", "Infinite ammo", "Arrows and bombs stay full, once Link has the bow or the bombs."),
    ("ww_inf_rupees", "Infinite rupees", "The wallet stays full."),
    ("ww_inf_keys", "Infinite small keys", "Every dungeon with small keys has one, so each locked door "
     "opens."),
]


class Settings(tk.Toplevel):
    PAGES = ("General", "N64", "Zelda 64", "GameCube", "Twilight Princess")

    def __init__(self, lib, page: int = 0):
        super().__init__(lib.root, bg=T["bg"])
        self.lib = lib
        s = lib.scale
        self.pad = round(14 * s)
        self.title(f"{APP_NAME} settings")
        self.transient(lib.root)
        self.geometry(f"{min(round(820 * s), self.winfo_screenwidth() - 40)}x"
                      f"{min(round(640 * s), self.winfo_screenheight() - 80)}")
        self.minsize(round(640 * s), round(400 * s))
        self.page = page
        self._build()
        self.bind("<Escape>", lambda _e: self.close())
        self.protocol("WM_DELETE_WINDOW", self.close)
        self.draw()

    # layout

    def _build(self):
        lib, s, pad = self.lib, self.lib.scale, self.pad
        head = tk.Frame(self, bg=T["bg"])
        head.pack(fill="x", padx=pad, pady=(pad, round(6 * s)))
        self.heading = GlitchText(head, "SETTINGS", lib.f_head, T["bg"])
        self.heading.pack(side="left")
        strip = Strip(self)
        strip.pack(fill="x", padx=pad)
        tk.Label(self, text="Saves: " + paths.SAVES.replace(paths.HOME, "~"), bg=T["bg"],
                 fg=T["dim"], font=lib.f_small, anchor="w").pack(
            side="bottom", fill="x", padx=pad, pady=(round(6 * s), round(10 * s)))
        self.panel = GlitchPanel(self, T["panel"])
        self.panel.pack(fill="both", expand=True, padx=pad, pady=(round(10 * s), 0))
        self.tabs = tk.Listbox(self.panel.inner, bg=T["panel2"], fg=T["muted"], font=lib.f_label,
                               selectbackground=T["accent"], selectforeground=T["on_accent"],
                               activestyle="none", relief="flat", highlightthickness=0,
                               borderwidth=0, exportselection=False,
                               width=max(map(len, self.PAGES)) + 3)
        self.tabs.pack(side="left", fill="y")
        for p in self.PAGES:
            self.tabs.insert("end", " " + cased(p))
        self.tabs.selection_set(self.page)
        self.tabs.bind("<<ListboxSelect>>", lambda _e: self._tab())
        tk.Frame(self.panel.inner, bg=T["line"], width=1).pack(side="left", fill="y")
        self.canvas = tk.Canvas(self.panel.inner, bg=T["panel"], highlightthickness=0, borderwidth=0)
        sb = Scrollbar(self.panel.inner, self.canvas.yview, s)
        sb.pack(side="right", fill="y")
        self.canvas.pack(side="left", fill="both", expand=True)
        self.canvas.config(yscrollcommand=sb.set)
        self.sheet = tk.Frame(self.canvas, bg=T["panel"])
        sheet = self.canvas.create_window(0, 0, window=self.sheet, anchor="nw")
        self.sheet.bind("<Configure>", lambda _e: self.canvas.config(
            scrollregion=self.canvas.bbox("all")))
        self.canvas.bind("<Configure>", lambda e: self.canvas.itemconfig(sheet, width=e.width))
        # a Toplevel is in the bind tags of everything in it
        self.bind("<MouseWheel>", lambda e: self._scroll(e, -1 if e.delta > 0 else 1))
        self.bind("<Button-4>", lambda e: self._scroll(e, -1))
        self.bind("<Button-5>", lambda e: self._scroll(e, 1))
        lib.glitch.add(self.heading, strip, self.panel)

    def _scroll(self, e, d: int):
        if e.widget is not self.tabs and self.sheet.winfo_height() > self.canvas.winfo_height():
            self.canvas.yview_scroll(d * 2, "units")

    def close(self):
        self.destroy()

    def _tab(self):
        sel = self.tabs.curselection()
        if sel and sel[0] != self.page:
            self.page = sel[0]
            self.draw()
            self.panel.burst()

    def pages(self):
        return self.general, self.n64, self.zelda64, self.gamecube, self.twilight

    def draw(self):
        for w in self.sheet.winfo_children():
            w.destroy()
        self.pages()[self.page]()
        tk.Frame(self.sheet, bg=T["panel"], height=self.pad).pack()
        self.canvas.yview_moveto(0)

    # what a page is made of

    def _set(self, key, val):
        paths.refresh_player_keys(self.lib.settings)
        self.lib.settings[key] = val
        paths.save_settings(self.lib.settings)

    def label(self, text):
        tk.Label(self.sheet, text=calm(text), bg=T["panel"], fg=T["dim"], font=self.lib.f_label,
                 anchor="w").pack(fill="x", padx=self.pad, pady=(self.pad, round(4 * self.lib.scale)))

    def note(self, text, indent=0) -> tk.Label:
        w = tk.Label(self.sheet, text=text, bg=T["panel"], fg=T["muted"], font=self.lib.f_small,
                     anchor="w", justify="left")
        w.bind("<Configure>", lambda e: w.config(wraplength=max(200, e.width - 4)))
        w.pack(fill="x", padx=(self.pad + indent, self.pad), pady=(round(2 * self.lib.scale), 0))
        return w

    def flip(self, text, value, put, help=""):
        s = self.lib.scale
        Toggle(self.sheet, text, bool(value), put, self.lib.f_label).pack(
            anchor="w", padx=self.pad, pady=(round(6 * s), 0))
        if help:
            self.note(help, round(26 * s))

    def flips(self, items, default=False):
        for key, text, help in items:
            self.flip(text, self.lib.settings.get(key, default),
                      lambda v, k=key: self._set(k, bool(v)), help)

    def choice(self, text, options, value, put):
        row = tk.Frame(self.sheet, bg=T["panel"])
        row.pack(fill="x", padx=self.pad, pady=(round(6 * self.lib.scale), 0))
        tk.Label(row, text=text, bg=T["panel"], fg=T["text"], font=self.lib.f_small,
                 anchor="w").pack(side="left")
        Segmented(row, options, value, put, self.lib.f_label).pack(side="right")

    def picked(self, key, text, options, default):
        """A choice kept under key; anything else saved there shows as the default."""
        v = self.lib.settings.get(key, default)
        if v not in [o[1] for o in options]:
            v = default
        self.choice(text, options, v, lambda v: self._set(key, v))

    def stepper(self, key, text, options, default):
        """A choice from a list too long for a row of pills: < and > step through it, round."""
        vals = [o[1] for o in options]
        v = self.lib.settings.get(key, default)
        at = [vals.index(v if v in vals else default)]
        row = tk.Frame(self.sheet, bg=T["panel"])
        row.pack(fill="x", padx=self.pad, pady=(round(6 * self.lib.scale), 0))
        tk.Label(row, text=text, bg=T["panel"], fg=T["text"], font=self.lib.f_small,
                 anchor="w").pack(side="left")
        shown = tk.Label(row, bg=T["panel"], fg=T["text"], font=self.lib.f_label,
                         width=max(len(o[0]) for o in options) + 2)

        def step(d):
            at[0] = (at[0] + d) % len(options)
            shown.config(text=calm(options[at[0]][0]))
            self._set(key, vals[at[0]])

        WolkButton(row, ">", lambda: step(1), self.lib.f_label, padx=8, pady=2).pack(side="right")
        shown.pack(side="right")
        WolkButton(row, "<", lambda: step(-1), self.lib.f_label, padx=8, pady=2).pack(side="right")
        shown.config(text=calm(options[at[0]][0]))

    def percent(self, key, text):
        """A volume. The pause menu steps by 10%: the nearest of ours lights up."""
        try:
            v = max(0, min(100, int(self.lib.settings.get(key, 100))))
        except (TypeError, ValueError):
            v = 100
        self.choice(text, PERCENT, min((p for _t, p in PERCENT), key=lambda p: abs(p - v)),
                    lambda v: self._set(key, v))

    # the pages

    def general(self):
        lib, s, st = self.lib, self.lib.scale, self.lib.settings
        self.label("GAME FOLDERS")
        self.dirs = tk.Frame(self.sheet, bg=T["panel"])
        self.dirs.pack(fill="x", padx=self.pad)
        self._dirs()
        self.label("GBA BIOS")
        row = tk.Frame(self.sheet, bg=T["panel"])
        row.pack(fill="x", padx=self.pad)
        WolkButton(row, "Clear", self._clear_bios, lib.f_label).pack(side="right")
        WolkButton(row, "Choose", self._pick_bios, lib.f_label).pack(side="right",
                                                                     padx=(0, round(6 * s)))
        self.bios = tk.Label(row, bg=T["panel"], fg=T["text"], font=lib.f_small, anchor="w")
        self.bios.pack(side="left", fill="x", expand=True)
        self._bios_text()
        self.label("CONTROLS AND SOUND")
        self.flip("Pad: right button is A (Nintendo layout)", st.get("nintendo_buttons", True),
                  lambda v: self._set("nintendo_buttons", v))
        self.flip("Sound from every window, not just the active one",
                  st.get("audio_all_windows", False),
                  lambda v: self._set("audio_all_windows", v))
        self.label("3DS")
        self.flip("Spark Play's own engine (off: Azahar's)",
                  st.get("3ds_engine", "spark") == "spark",
                  lambda v: self._set("3ds_engine", "spark" if v else "azahar"))

    def n64(self):
        st = self.lib.settings
        self.label("PICTURE")
        mode = str(st.get("n64_renderer", "auto")).strip().lower()
        if mode not in ("auto", "fast", "accurate"):
            mode = "auto"
        self.choice("Renderer", [("AUTO", "auto"), ("FAST GPU", "fast"), ("ACCURATE", "accurate")],
                    mode, self._set_renderer)
        self.n64_note = self.note("")
        self._n64_note(mode)
        self.picked("n64_scale", "Resolution", SCALES, "window")
        self.picked("n64_msaa", "Anti-aliasing (2x resolution and up)", MSAAS, 4)
        self.flips([
            ("n64_interp", "60 FPS", "In-between pictures for games that run at 20 or 30 fps. Fast "
             "renderer."),
            ("n64_widescreen", "Widescreen 16:9", "Ocarina of Time and Majora's Mask, the versions "
             "on the Zelda 64 page. Fast renderer.")])
        self.label("SPEED")
        self.flips([("n64_native", "Native code", "Ocarina of Time and Majora's Mask, US versions; "
                     "built on this PC.")], True)
        self.note(native64.summary(), round(26 * self.lib.scale))
        self.label("SOUND AND CONTROLLER")
        self.percent("n64_volume", "Volume")
        self.flips([("n64_rumble", "Rumble Pak", "The controller rumbles when the game asks.")], True)
        self.note(LATER).pack_configure(pady=(self.pad, 0))

    def zelda64(self):
        self.label("OCARINA OF TIME AND MAJORA'S MASK")
        self.note("For Ocarina of Time from the US GameCube disc (also its Master Quest), Ocarina of "
                  "Time 1.0 (US) and Majora's Mask (US). Other versions don't have these options yet. "
                  "Resolution, anti-aliasing, 60 FPS and 16:9 are on the N64 page.")
        self.label("CAMERA")
        self.flips([("n64_freecam", "Free camera on the right stick", "On a controller the C buttons "
                     "move to the D-pad (also C-Right on the right shoulder and C-Up on the right "
                     "stick click). The game's camera takes over again after a few seconds without "
                     "the stick. In first person and while aiming, the right stick aims too.")], True)
        self.flips([("n64_cam_invert_x", "Invert camera left/right", ""),
                    ("n64_cam_invert_y", "Invert camera up/down", "")])
        self.picked("n64_cam_speed", "Camera speed", SPEEDS, 100)
        self.label("SOUND")
        self.percent("n64_music_volume", "Music volume")
        self.percent("n64_sfx_volume", "Effects volume")
        self.label("GAME")
        self.picked("n64_fast_text", "Text speed", TEXT, 0)
        self.flips(Z64_GAME)
        self.label("D-PAD")
        self.flips(Z64_DPAD)
        self.label("CHEATS")
        self.flips(Z64_CHEATS)
        self.label("MASKS AND SIZE")
        self.stepper("n64_mm_mask", "Majora's Mask mask in Ocarina of Time", MASKS, 0)
        mm = core64.mm_rom_path(self.lib.settings)
        self.note("Link wears it, child or adult. Three work as in Majora's Mask: the Bunny Hood "
                  "makes him run half again as fast (it isn't drawn), the Blast Mask makes an "
                  "explosion at his face when you press B (it hurts him too, and works again after "
                  "two seconds), the Giant's Mask makes him twice as big (up to 300%). The others "
                  "are only a look. An Ocarina of Time mask he puts on shows instead and stops the "
                  "Bunny Hood and Blast Mask. The Great Fairy's Mask can't be drawn yet. " +
                  (f"The masks come from {os.path.basename(mm)}." if mm else
                   "Drawing them needs a Majora's Mask ROM (N64, US) in a game folder, and none is "
                   "there: only the Bunny Hood works without it."))
        self.picked("n64_link_size", "Link's size", SIZES, 100)
        self.note("Ocarina of Time and Majora's Mask. Only how big he looks: the game still treats "
                  "him as his usual size.")
        self.note(LATER).pack_configure(pady=(self.pad, 0))

    def gamecube(self):
        st = self.lib.settings
        self.label("PICTURE")
        self.choice("Renderer", [("GPU", "gpu"), ("SOFTWARE", "software")],
                    "software" if st.get("gc_renderer") == "software" else "gpu",
                    lambda v: self._set("gc_renderer", v))
        self.note("The software one is slow and draws less: only for a graphics card the other "
                  "doesn't start on. The rest of these need the GPU one.")
        self.picked("gc_scale", "Resolution", SCALES, "window")
        self.picked("gc_msaa", "Anti-aliasing", MSAAS, 4)
        self.picked("gc_aniso", "Texture filtering at an angle", ANISOS, 16)
        self.label("THE WIND WAKER AND TWILIGHT PRINCESS")
        self.flips([
            ("gc_interp", "60 FPS", "Both games draw 30 pictures a second. This adds one in between "
             "each."),
            ("gc_widescreen", "Widescreen 16:9", "More to see at the sides, not a stretched picture."),
            ("ww_autosave", "Autosave in The Wind Waker", "The file is saved a moment after Link comes "
             "into a new area. Twilight Princess's is on its own page.")])
        self.note("For the US discs, and randomizer seeds made from them.")
        self.label("THE WIND WAKER: CHEATS")
        self.flips(WW_CHEATS)
        self.note("Twilight Princess's are on its own page.")
        self.label("SOUND AND CONTROLLER")
        self.percent("gc_volume", "Volume")
        self.flips([("gc_rumble", "Rumble", "The controller rumbles when the game asks.")], True)
        self.note(LATER).pack_configure(pady=(self.pad, 0))

    def twilight(self):
        self.label("TWILIGHT PRINCESS")
        self.note("For the US GameCube disc, and randomizer seeds made from it. Resolution, 60 FPS and "
                  "widescreen are on the GameCube page.")
        self.label("PICTURE")
        self.flips([
            ("tp_far", "Draw further", "People and objects are drawn from further away.")])
        self.label("CAMERA")
        self.flips([("tp_freecam", "Free camera on the right stick", "Up and down tilt the camera, and "
                     "right turns the view right, as in the Zelda 64 games. Click the stick to look "
                     "through Link's eyes. Off: the GameCube game's own camera.")], True)
        self.flips([("tp_cam_invert_x", "Invert camera left/right", ""),
                    ("tp_cam_invert_y", "Invert camera up/down", "")])
        self.picked("tp_cam_speed", "Camera speed", SPEEDS, 100)
        self.label("SOUND")
        self.percent("tp_music_volume", "Music volume")
        self.percent("tp_sfx_volume", "Effects volume")
        self.label("GAME")
        self.flips(TP_GAME)
        self.label("CHEATS")
        self.flips(TP_CHEATS)
        self.note(LATER).pack_configure(pady=(self.pad, 0))

    # what they do

    def _set_renderer(self, mode):
        self._set("n64_renderer", mode)
        self._n64_note(mode)

    def _n64_note(self, mode):
        self.n64_note.config(text={
            "auto": "Auto: the fast GPU renderer for the Ocarina of Time and Majora's Mask "
                    "versions on the Zelda 64 page, the accurate one for other games. Resolution and "
                    "widescreen apply to the fast one. In game: F8 widescreen, F10 resolution, F9 renderer "
                    "for the next launch.",
            "fast": "The fast GPU renderer for every game (experimental outside Ocarina of Time "
                    "and Majora's Mask). In game: F8 widescreen, F10 resolution, F9 renderer for "
                    "the next launch.",
        }.get(mode, "Resolution and widescreen need the fast renderer. The accurate one draws at "
                    "the N64's own 320x240."))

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
        self.lib.save_settings()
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
