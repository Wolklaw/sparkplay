<p align="center">
  <img src="docs/banner.png" alt="Spark Play: Game Boy to 3DS on your PC" width="720">
</p>

<p align="center">
  <b>A Game Boy, Game Boy Color, Game Boy Advance, 3DS and N64 emulator for Windows and Linux.</b><br>
  Our own emulators, several games at once, and a link cable between them.
</p>

<p align="center">
  <a href="https://github.com/Wolklaw/sparkplay/releases/latest"><img alt="Latest release"
     src="https://img.shields.io/github/v/release/Wolklaw/sparkplay?label=release"></a>
  <a href="https://github.com/Wolklaw/sparkplay/releases"><img alt="Downloads"
     src="https://img.shields.io/github/downloads/Wolklaw/sparkplay/total"></a>
  <a href="LICENSE"><img alt="License" src="https://img.shields.io/github/license/Wolklaw/sparkplay"></a>
  <a href="https://github.com/Wolklaw/sparkplay/stargazers"><img alt="Stars"
     src="https://img.shields.io/github/stars/Wolklaw/sparkplay"></a>
</p>

<p align="center">
  <a href="https://github.com/Wolklaw/sparkplay/releases/latest"><b>Download for Windows</b></a> ·
  <a href="#on-linux"><b>Install on Linux</b></a><br>
  Windows 10 or 11 · SparkOS and other Linux with Python 3 and SDL3 · free · MIT license
</p>

<p align="center">
  <a href="#features">Features</a> ·
  <a href="#how-it-works">How it works</a> ·
  <a href="#using-it">Using it</a> ·
  <a href="#tips">Tips</a> ·
  <a href="#faq">FAQ</a> ·
  <a href="#building">Build it yourself</a>
</p>

---

Spark Play plays Game Boy, Game Boy Color, Game Boy Advance and 3DS games on your PC, and now N64 games (new,
see [N64](#n64)) and a few GameCube ones (early, see [GameCube](#gamecube-early)). Its Game Boy, Game Boy
Advance, 3DS, N64 and GameCube emulators are written for Spark Play from scratch. Each game opens in its own window with its
own save, so you can run two copies of the same game, cable them together and trade with yourself. There are
no ads, no accounts and no telemetry, and no games or console files are included: bring your own.

> Two windows of the same game, each on its own save, with the link cable already connected. That is the
> whole setup for trading with yourself.

<p align="center"><img src="docs/library.png" alt="The Spark Play library, with a Game Boy Advance game selected and two saves listed" width="820"></p>

## Why Spark Play

Here is what Spark Play does, and where you can check each point yourself.

| | Spark Play | Where to check |
|---|---|---|
| Ads | None | The source is in this repository |
| Account | None | Nothing in the app asks for one |
| Servers it contacts | None while you play on your own. Hosting or joining a [seed](#seeds) connects the players' PCs to each other, and asks a public STUN server (Cloudflare's or Google's) for your public address. The Windows installer has everything in it. The Linux installer downloads Azahar's 3DS engine from GitHub once. The [randomizers](#randomizers) are downloaded from GitHub (and, for Twilight Princess, nuget.org) only if you press Download. On Windows, [native code](#n64) downloads a C compiler from GitHub the first time. Every download is checked against a SHA-256 hash | [`packaging/downloads.env`](packaging/downloads.env), and search the source for web addresses |
| Game Boy and GBA emulators | Our own, in C | [`core/gb`](core/gb), [`core/gba`](core/gba), and [Features](#features) for the test results |
| 3DS emulator | Our own, written from public documentation. Azahar's engine is kept for what ours can't run yet | [3DS](#3ds) |
| Games and console files | None included. You play your own dumps | [FAQ](#faq) |
| Source code | Open, MIT license | [LICENSE](LICENSE) |
| Cost | Free | |

## Getting started

On Linux? Go to [On Linux](#on-linux).

**You need:** Windows 10 or 11, 64-bit, and your own games (`.gb`, `.gbc`, `.gba`, `.zip`, decrypted
`.3ds`, `.cci`, `.cxi` and `.3dsx`, N64 `.z64`, `.n64` and `.v64`, or GameCube `.rvz`, `.iso`, `.gcm` and
`.wia`).

**Then:**
1. Download `SparkPlay-Setup-<version>.exe` from the
   [latest release](https://github.com/Wolklaw/sparkplay/releases/latest).
2. Run it. Windows may warn that the app is from an unknown publisher, because it isn't code-signed.
   Choose **More info**, then **Run anyway**.
3. Open Spark Play, press **Add folder** and pick the folder your games are in.
4. Pick a game and press **Play**.

The installer also adds a `spark-play` command. Saves and settings go in `%APPDATA%\Spark Play` and stay
there if you uninstall.

### On Linux

Spark Play runs natively on Linux, with no Wine.

| System | Status |
|---|---|
| [SparkOS](https://github.com/Wolklaw/sparkos) | Works. Spark Play is developed and played on it |
| Other Linux with Python 3, tkinter and SDL3 | Should work. CI builds the emulators and runs their tests on Ubuntu on every change, but nobody has played on another distribution yet |

If you try another distribution, please report what you find.

**You need:** a 64-bit x86 PC, Python 3 with tkinter, and SDL3. On Fedora that's `python3-tkinter SDL3`,
and on Debian and Ubuntu `python3-tk libsdl3-0`.

**Then:**
1. Download `SparkPlay-<version>-linux.tar.gz` from the
   [latest release](https://github.com/Wolklaw/sparkplay/releases/latest) and unpack it.
2. Run `bash install.sh` in it.
3. Open **Spark Play** from your app menu, or run `spark-play`.

It installs for you only, with no root: the app menu entry, a `spark-play` command, and Azahar's 3DS engine
(a 15 MB download, checked against `packaging/downloads.env`; `--no-3ds` skips it).
`bash install.sh --uninstall` removes it and keeps your saves. From a git checkout it's the same, and it
builds the emulators with `make` and gcc first.

## Features

### Game Boy and Game Boy Color

- Our own emulator, checked against the Blargg test suites, dmg-acid2, cgb-acid2 and Mooneye's acceptance
  tests: 112 of 112 pass.
- Cartridges with no mapper, MBC1, MBC2, MBC3 (with its clock, and MBC30) and MBC5.
- Two windows can be cabled together, for trades and battles.

### Game Boy Advance

- Our own emulator, with a built-in replacement for the BIOS, so you don't need one. If you have a dump of
  your own, you can point Settings at it.
- Saves in SRAM, Flash (64 and 128 KB) and EEPROM (512 bytes and 8 KB), and the cartridge clock.
- Up to four windows can be cabled together.

### 3DS

Spark Play has its own 3DS emulator (`core/n3ds`), written from scratch from public documentation. It is new,
and not every game runs yet. What has been tried:

- **Ocarina of Time 3D** and **Majora's Mask 3D** play their openings.
- **Pokémon Y** reaches Professor Sycamore's introduction, with music (through our own AAC decoder).
  **Alpha Sapphire** reaches Professor Birch's introduction, and **Ultra Moon** gets to where you walk around.
- **Super Mario Maker** plays courses and saves them, with no files from a real console.

Its ARM code runs through a JIT that turns almost all of a game's instructions (99.4 to 100% in our tests)
into native x86-64 code. In a test without a window, Pokémon Y's first 3000 frames (50 seconds of play) took
21 s on an 8-core PC, 36 s on 4 cores and 63 s on 2 cores. So it runs faster than a 3DS on 4 cores and up,
and a little short of full speed on 2.

Not done yet: the fog and smoke some games draw with "gas" rendering, and full speed on 2-core PCs.

> Our 3DS emulator came in Spark Play 0.4.0. Earlier releases run every 3DS game through Azahar's engine.

Where our emulator can't run something, Spark Play uses Azahar's engine, in the same Spark Play window: for
`.3dsx` homebrew, for files ours can't open, for Play Together, and for every game if you turn off
**3DS: Spark Play's own engine** in Settings. Saves move between the two, so a game keeps its progress
whichever one runs it.

### N64

Spark Play has its own N64 emulator (`core/n64`), written from scratch. It is the newest part of Spark Play
and is early:

- Its CPU passes our 92 instruction checks and all 26 of Dillon's N64 CPU test ROMs. Its RSP and RDP pass
  our own checks.
- Ocarina of Time and Majora's Mask are what it has been tested on most, with scripted play: menus, Link's
  moves, items, songs, chests, cutscenes and area changes. Super Mario 64 (US) reaches its title screen.
  Nobody has played any of them through on it yet, so save often.
- Not exact yet: CPU timing, and parts of the RDP (YUV and detail textures, the chroma key and unusual
  blender modes). Expect some wrong drawing, and games that stop, above all outside those two.
- Saves in EEPROM (`.eep`), SRAM (`.sra`) and Flash (`.fla`), with the same four slots as other systems.
- `.z64`, `.n64` and `.v64` files.
- Two renderers: an accurate one (RDP emulation, at the N64's own resolution) and a fast GPU one (sharper,
  at a higher resolution, and still experimental). **Auto**, the default, uses the fast one for the
  versions of Ocarina of Time and Majora's Mask listed below and the accurate one for every other game.
  Settings, the pause menu and F9 pick one renderer for all games instead. If the fast one can't start,
  the accurate one is used.
- Anti-aliasing for the fast renderer (off, 2x, 4x or 8x; 4x by default) smooths the edges of 3D
  shapes. It works from 2x resolution up and only changes the picture you see, not what the game reads.
- **60 FPS** (off by default, fast renderer): games that run at 20 or 30 frames a second are shown at 60,
  with in-between pictures. The game runs as before; the picture comes about 1/30 of a second later, and
  the HUD isn't smoothed.
- **Native code** for Ocarina of Time and Majora's Mask (the versions listed below): the game's own code is
  translated on your computer from your own ROM, once, in the background, and kept in Spark Play's data folder
  (107 to 127 MB a game). It is on by default and only a few percent faster for now. Until it's ready, the
  game runs the same way in the interpreter. Linux needs gcc for it. On Windows, Spark Play downloads a C compiler
  ([w64devkit](https://github.com/skeeto/w64devkit), 190 MB unpacked); that has only been tried under Wine.
- Volume for every N64 game, in Settings and in the pause menu.
- A Rumble Pak in the controller (on by default): when a game runs its motor, your controller
  rumbles. Turn it off in Settings under **N64 controller** or in the pause menu.

On a controller, the right stick presses the C buttons, as on the N64 pad, except in the versions of
Ocarina of Time and Majora's Mask listed next, where it can turn the camera instead.

These versions have extra options, in Settings under **Ocarina of Time and Majora's Mask** and in the
game's pause menu:

- Ocarina of Time from the US GameCube disc (the N64 game the disc holds), and the disc's Master Quest
- Ocarina of Time 1.0 (US), the N64 cartridge
- Majora's Mask (US)

From Settings they apply from the next launch; from the pause menu they apply at once. Either way they are
saved for next time:

- **Free camera on the right stick** (on by default). The right stick turns the camera around Link and up or
  down; it stays where you leave it until you stop touching it for a few seconds or press Z, then the game's
  own camera takes over again. The camera comes in short of walls instead of going through them, and stops
  turning before it would reach Link's head. With it on,
  the C buttons move to the D-pad (also C-right on the right shoulder and C-up on R3). Options: invert either axis, and speed from
  50% to 200%. In first person and while aiming the slingshot, bow, hookshot or boomerang, the right stick
  aims too, alongside the left one (up looks up; the invert options apply). Limits: it only steers the
  normal follow camera (not in dungeons' fixed views or cutscenes), and it does not see moving objects such
  as platforms, only the level's own walls.
- **Text speed**: the game's, 2x, 3x or 5x. Pauses written into the text still happen.
- **Fast chests**: every chest opens with the short animation (the one the game uses for small items), so the
  item shows up about 5 seconds sooner on big items. Big chests still look big. Off by default.
- **Fast songs**: after you play a song on the ocarina, its name comes up and it takes effect right away;
  Link doesn't play it back first (about 5 seconds saved each time). In Majora's Mask it also shortens the
  trip back to the first day after the Song of Time: you see the clocks for about a second, then the
  white screen; Link's fall through the spiral of clocks is skipped (about 13 seconds saved). The swirl after
  the Song of Double Time is about 4 seconds shorter; the clock moves forward the same way. After the Song of
  Soaring and "Yes", Link's flight out in the red void is about 2.5 seconds shorter: the same steps, at
  twice the pace once the void has turned red. In Ocarina of Time the arrival after a warp song is about
  3 seconds shorter: the camera sweep is skipped and Link steps out of the light as usual (OoT Randomizer seeds already have no warp cutscenes). Off by default.
- **Fast mask changes** (Majora's Mask): putting on or taking off the Deku, Goron or Zora Mask gives you
  Link back after about 1.5 seconds instead of 4 to 6. The close-up of the mask and Link's scream are
  skipped; you still see the white flash and the new form. Off by default.
- **Skip area intros**: the first time you enter a place, the camera pan over it is skipped and you have
  Link right away (about 5 to 13 seconds saved each). In Ocarina of Time it covers the 14 pans found so
  far: Kakariko Village, the Graveyard, Lake Hylia, Zora's Domain, Zora's Fountain, Gerudo Valley,
  Gerudo's Fortress, the Desert Colossus, Death Mountain Trail, Goron City, Lon Lon Ranch, Hyrule Castle,
  the Temple of Time and Jabu-Jabu's Belly. In Majora's Mask, 17: the Southern Swamp, Woodfall, Deku Palace,
  Woodfall Temple, Snowhead, Snowhead Temple, the Goron Shrine, Romani Ranch, Gorman Track, Great Bay Coast,
  Zora Hall, Waterfall Rapids, Ikana Canyon, Ikana Graveyard, Stone Tower and Stone Tower Temple (both
  ways up). Story scenes and boss introductions still play. In Ocarina of Time the place's name card
  isn't shown when the pan is skipped; in Majora's Mask it still comes up, over the game. The OoT Randomizer
  seed it was tried on had no such pans to begin with. Off by default.
- **No camera shake** and **no low-health beep** (in Ocarina of Time this one also stops Link's tired pose
  at low health).
- **No call from Navi** (Tatl in Majora's Mask): no "Hey!" or "Listen!" when the C-up icon starts
  flashing. The icon still flashes, and pressing C-up still talks to her. In Ocarina of Time, the talks
  Navi starts on her own (the first time Link walks into some places) wait for C-up as well. Off by default.
- **Skip the intro**: the Nintendo logo goes straight to the file select. Off by default.
- **D-pad in menus**: the D-pad moves the cursor in the pause menu and the file select, as the stick does.
  During play it does what it did before (with the free camera on, the C buttons), and so does it while
  the ocarina is out. Text box choices still use the stick. Off by default.
- **D-pad boots and tunics** (Ocarina of Time): as adult Link, D-left puts on the Iron Boots, D-right the
  Hover Boots, D-up the Goron Tunic and D-down the Zora Tunic, without opening the pause menu. Press the
  same direction again to go back to the Kokiri ones. Only items you own; not during cutscenes, text or
  scene changes. With it on, the pad's D-pad is the N64 D-pad in play too, except while a text box or
  the ocarina is up; with the free camera layout the C buttons are still on the face buttons, RB and the
  right stick click. Off by default.
- **D-pad masks and ocarina** (Majora's Mask): in play, D-up puts on the Goron Mask, D-left the Deku
  Mask, D-right the Zora Mask and D-down takes out the ocarina, whatever is on the C buttons. Only items
  you have; the game decides the rest, as with a C button. For about a tenth of a second the item sits on
  C-left (the HUD shows it), then C-left gets its own item back. The D-pad works the same way as for the
  boots and tunics switch above. Off by default.
  An OoT Randomizer seed has D-pad shortcuts of its own: there the seed's work and this switch does nothing.
- **Start skips cutscenes**: press Start in a cutscene, or while Link holds up an item. It runs through at
  high speed, text included, until Link can move or something needs you (a question, a song to play); press
  Start again to stop. In Ocarina of Time, most of the ones that play as you enter an area are skipped whole.
  The game carries on as if you had watched it. Off by default.
- **Start where saved** (Ocarina of Time): a loaded file starts at the entrance Link last came in by, not at
  his house or the Temple of Time. Dungeons and grottos work as in the game. Off by default.
- **Autosave**: the file is saved a moment after Link comes into a new area. In Ocarina of Time it is the save
  the pause menu makes. In Majora's Mask it is like an owl statue's: loading it puts Link back at that area's
  entrance, at that time, as often as you like, until the game saves the file itself (as the Song of Time
  does). It starts once Link has first reached Clock Town; grottos and minigames aren't saved, and a real owl
  save isn't touched. Off by default.
- **Fast block push**: the ordinary push and pull blocks move two to three times as fast (a few special ones in Majora's Mask keep their own speed).
  Other moving blocks and statues keep their speed. Off by default.
- **Full-detail Link** (Ocarina of Time): Link isn't swapped for his low-detail model when he is a little
  away from the camera. Off by default.
- **Far actors**: people and objects past their draw distance are still drawn. They stand still until Link
  gets near, because the game only moves them then. Off by default.
- **Music and effects volume**, apart from each other.
- **Cheats**: infinite health (a hit that takes the last heart still kills), magic, ammo (for items you have)
  and rupees. All off by default.
- **Widescreen 16:9**, with the fast renderer only (F8 in game). The game draws a wider view; the HUD
  keeps its 4:3 shape, in the middle of the screen. Pause menu panels are drawn wider.

Other versions and regions don't have them yet. How they were checked: each option is tested on the games it
is for, in `tests/n64/hooks`, mostly in and around Kokiri Forest (Ocarina of Time, all three versions) and
South Clock Town (Majora's Mask). One Ocarina of Time Randomizer seed passes the same tests, apart from the
options the seed already covers itself. Nobody has played a whole game with them on.

### GameCube (early)

Spark Play has its own GameCube emulator (`core/gc`), written from scratch, and most of the work so far has
gone into **Twilight Princess** (US). It plays `.rvz`, `.iso`, `.gcm` and `.wia` discs.

For every game:

- **Resolution** up to 8 times the GameCube's, **anti-aliasing** and sharper textures at an angle. The graphics
  card draws the picture; there is a software renderer for cards that can't, but it's slow and draws less.
- **Save states**, and a memory card for each game, made on its first launch and kept in `saves`.
- The same [pause menu](#keys-n64) as the N64 games.

For The Wind Waker and Twilight Princess (the US discs, and seeds made from them), in Settings and in the pause
menu:

- **60 FPS**: the game draws 30 pictures a second, and Spark Play adds one in between each. Off by default.
- **Widescreen 16:9**: the game shows more at the sides; it isn't stretched. Off by default.
- **Autosave**: the file is saved a moment after Link comes into a new area. It's the game's own save, so loading
  it starts where that would. The file has to exist: answer Yes when the game asks to make one. Off by default.

For Twilight Princess only:

- **Draw further**: people and objects are drawn from further away. Off by default.
- **Free camera on the right stick**: up and down tilt the view, left and right turn it, with the directions and
  the speed up to you. Click the stick to look through Link's eyes. On by default.
- **Iron boots on the left stick's click** (B on the keyboard): on and off, without giving them an item button.
  Off by default.
- **Instant text**, **rupee messages only once**, **no low-health beep** and **skip the logos**. Off by default.
- **Music and effects volume**, apart from each other.
- **Cheats**: infinite health (a hit that takes the last heart still kills), lantern oil, ammo and rupees. All
  off by default.

What was tried, on one fast PC (Ryzen 7 7800X3D, Radeon RX 6800 class) running Linux. Slower
PCs haven't been. The Windows app has only been run under Wine, where Twilight Princess plays at 60 fps:

- **Twilight Princess**: the start of the story, saving in the game and loading that save after a restart, and a
  look at many places further on, on foot, as a wolf and on Epona. 60 fps with the options above on. Nobody has
  played it through.
- **Super Smash Bros. Melee**: the opening and its demo fights. **Pokemon Colosseum**: to the main menu, with a
  save file on its card. Both at full speed.
- **Ocarina of Time / Master Quest disc**: its game menu. The N64 game in it starts, but saving in it doesn't
  reach the card, so use save states. The N64 ROM on that disc plays better on Spark Play's N64 emulator.

Known gaps:

- Sound works for games with Nintendo's AX sound program and for Twilight Princess's own. Some effects are
  missing (reverb, surround) and some volumes are estimates.
- None of it has been compared with a real GameCube.

Controls are the same as N64, with C and V for the X and Y buttons, I J K L for the C stick, and R to look
through Link's eyes in Twilight Princess. On a controller the triggers are analog and the shoulder buttons are Z.

### Seeds

A seed is Spark Play's own randomizer, for **Ocarina of Time** (N64, version 1.0 US), **Majora's Mask** (N64, US),
**Twilight Princess** and **The Wind Waker** (both GameCube, US), or any of them as one: an item for one game can be
anywhere in the others. Press **Make a seed** in the library.

- Your game file stays as it is. A seed is a small file of its own, and items change places while the game runs.
- With several games in a seed, the pause menu takes you from one to the other.
- The pause menu lists what you can get now and what you've had, area by area.
- Gossip Stones give hints about the seed. In Twilight Princess the fortune teller in Castle Town does, in The
  Wind Waker the fishmen.
- **Multiplayer**: type everyone's names under PLAYERS and say who plays what. What you find can be for
  somebody else, and reaches them when you're both connected. You don't have to play at the same time.

To play one together:

1. One person picks the seed in the library and presses **Host**, then sends the others the invite. The library
   window has to stay open for as long as anyone is to stay connected.
2. Everyone else presses **Join a seed**, pastes the invite, and sends back the answer Spark Play shows. The host
   pastes it under THEIR ANSWER and presses **Let in**. On the same network that usually isn't needed.
3. Each person picks their name and plays their own copy of the game.

Invites and answers have your IP address in them, so send them privately. The connection goes straight from PC to PC, without
an account or a port to forward. Some routers don't allow that; then the host has to forward port
27464 (UDP and TCP), or everyone has to be on the same VPN.

What was checked: items crossing both ways between Ocarina of Time on Linux and Majora's Mask in the Windows app
under Wine, connecting through two simulated home routers, and four players on one PC, with one of the four games
each, getting items from each other. It hasn't been tried on a Windows PC or between two real homes, and nobody has
played a seed to the end. Dungeon entrances can be shuffled in the N64 games only, other entrances in none of them. Shops
stay as they are in the GameCube games.

Seeds made elsewhere play too: a `.patch` from tprandomizer.com plays from your own Twilight Princess disc, and a ROM
from an N64 randomizer opens like any other.

### Several games at once

- Press **Play** again to open another window. Each window has its own save slot (1 to 4), so the same game
  can run twice with two different saves.
- With several controllers, pad 1 drives window 1, pad 2 window 2, and so on.
- Sound plays from the active window, or from every window if you turn that on in Settings.

### Saves

- Four save slots per game, and four save states (Shift+F1 to F4 to save, F1 to F4 to load).
- The last five versions of every save are kept in `saves/backups`, so a bad save can be undone.
- **Import .sav** brings in a save from another emulator or a cartridge dump. For N64 games it's
  **Import save**, for `.eep`, `.sra` and `.fla` files.

### In every window

A pause screen with the keys on it, fast forward, full screen, screenshots (to `~/Pictures/Spark Play`), and
controllers. On 3DS also: four screen layouts (stacked, large first screen, side by side, one screen),
swapping the screens, the mouse as the touch screen, and the right stick as the C-stick.

## How it works

The emulators are C11 libraries behind one small API: `core/gb` for Game Boy and Game Boy Color, `core/gba`
for Game Boy Advance (both behind `core/spark_core.h`), and `core/n3ds` for 3DS (behind `core/spark3ds.h`).
The app is Python: the library window is Tk, and the game windows, sound and controllers are SDL3. Python
loads the emulators with `ctypes`, so there is no compiled Python module to match to your Python version.

Link cables run between windows on the same PC. Each 3DS "console" (a slot with its own system memory, SD
card, saves and console ID) lives in its own folder, `.../spark-play/3ds/console1`, `console2`, ... Two
windows can't share a console, so pick another one for a second window.

Azahar is a separate open-source 3DS emulator. Spark Play loads its libretro build as a library
(`core/retro/host.c`) and draws it in a Spark Play window, so the keys and pause screen are the same.

## Using it

### Keys (Game Boy, Game Boy Color, Game Boy Advance)

| Key | What it does |
|---|---|
| X / Z | A / B |
| A / S | L / R (Game Boy Advance) |
| Enter / Backspace | Start / Select |
| Arrows | D-pad |
| Tab (hold) | Fast forward |
| Shift+F1 to F4 / F1 to F4 | Save state / load state |
| F11 or Alt+Enter | Full screen |
| F12 | Screenshot |
| Esc or P | Pause (Esc shows these keys) |
| Ctrl+R, twice | Reset |

### Keys (3DS)

| Key | What it does |
|---|---|
| X / Z / S / A | A / B / X / Y |
| Q / W | L / R |
| 1 / 2 | ZL / ZR |
| Enter / Backspace | Start / Select |
| Arrows | Circle pad |
| T F G H | D-pad |
| Mouse | Touch screen |
| F9 | Swap the screens |
| F10 | Change the layout |

Fast forward, save states, full screen, screenshots and pause work as on the other systems.

### Keys (N64)

| Key | What it does |
|---|---|
| X / Z | A / B |
| A or Space | Z |
| Q / W | L / R |
| Enter | Start |
| Arrows | Control stick (hold Shift for half) |
| I J K L | C buttons |
| T F G H | D-pad |

Fast forward, save states, full screen and screenshots work as on the other systems. On a controller,
the left trigger is Z and the right stick presses the C buttons.

**Pause menu.** Esc or P (Guide, or Back + Start, on a controller) pauses the game and opens a menu. Up and
down pick a row, left and right change its value, Enter or A switches it, and Esc or B resumes; the left
stick and the D-pad move through it too. From it you can:

- change the Ocarina of Time, Majora's Mask and Twilight Princess options above (the versions that have them),
  at once;
- change the volume;
- change the resolution, anti-aliasing, 16:9 and 60 FPS (with the GPU renderer), the renderer (from
  the next launch) and full screen;
- save or load a state in slots 1 to 4, take a screenshot, change the buttons, turn rumble on or off,
  see the controls, reset (press twice) or quit.

What you change there is saved to the settings file, the same one the library's Settings window uses.

### Trading with yourself (Game Boy, Game Boy Color, Game Boy Advance)

1. Pick the game and save 1.
2. Under **LINK CABLE**, pick player 2's game (or the same game) and save 2.
3. Press **Play linked**. Two windows open with the cable connected.
4. In Pokémon, go to the Pokémon Center's link room in both windows.

### Playing together (3DS)

This still uses Azahar's own app and windows.

1. Pick the game and **CONSOLE** 1.
2. Under **LOCAL WIRELESS**, pick player 2's game and console 2, and press **Play together**.
3. Spark Play opens a local room on this PC (UDP port 24872) and two Azahar windows. In each, choose
   **Multiplayer > Direct Connect > Connect** (the address is filled in), then use the game's local wireless
   menu.

The Windows installer includes Azahar's app. On Linux it's only there if you built it with
`packaging/bundle-azahar.sh`. The room listens on every network interface, so other devices on your network
can reach it unless your firewall blocks the port. This has not been tried with a real 3DS trade yet, or on
Windows.

### From the command line

    spark-play                                        library window
    spark-play play game.gba                          one game
    spark-play play red.gb blue.gb --link --slots 1,2 two windows, cabled
    spark-play --self-test tests/roms/...             headless check

From a checkout without installing, `bin/spark-play` does the same (it builds the emulators first).

## Tips

- Games are found in `~/Games/ROMs` by default. **Add folder** adds more, and `.zip` files are read too.
- Controllers use the Nintendo layout by default (the right button is A). Turn that off in Settings if you'd
  rather the button marked A on an Xbox-style pad be A.
- Hold Tab through slow parts. Fast forward works on every system.
- Saves are plain files: `Game.sav` is save 1 and `Game.save2.sav` save 2, in
  `~/.local/share/spark-play/saves` on Linux and `%APPDATA%\Spark Play\saves` on Windows. Copy them anywhere.
- 3DS: start each new console once on its own before playing together. A room refuses two players with the
  same name, and a console only gets its CONSOLE N name after its first start.

## FAQ

<details>
<summary><b>Where do I get games?</b></summary>

From your own cartridges and your own 3DS. Spark Play includes no games, and no BIOS or system files from a
real console.
</details>

<details>
<summary><b>Why won't my 3DS game start?</b></summary>

3DS games must be decrypted dumps (`.3ds`, `.cci`, `.cxi` or `.3dsx`). The library marks encrypted ones and
won't start them. If a decrypted game doesn't run on our emulator, turn off **3DS: Spark Play's own engine**
in Settings to use Azahar's.
</details>

<details>
<summary><b>Do I need a Game Boy Advance BIOS?</b></summary>

No. Spark Play has its own replacement built in. If you'd rather use a dump of your own, set it in Settings.
</details>

<details>
<summary><b>Does a 3DS game need files from a real console?</b></summary>

No. Our 3DS emulator makes its own stand-ins for the console data games look for, such as the Mii database
(with a default Mii called "Player"), and has its own font drawn from Noto, so text looks a little different
from a real 3DS. If you have dumps from your own 3DS, put them in `.../spark-play/3ds/system` as
`<title id>.app` or `.romfs` and they replace the stand-ins.
</details>

<details>
<summary><b>Can I load a save state from an older version?</b></summary>

Game Boy and Game Boy Advance states, yes. A 3DS state holds the whole console (7 to 25 MB) and one from
another version of Spark Play may not load. Loading a 3DS state also puts the game's own save back to how it
was then.
</details>

<details>
<summary><b>Is it on macOS?</b></summary>

No. Windows and Linux only.
</details>

## Building

    make -B                                              Linux emulators
    make -B TARGET=windows CC=x86_64-w64-mingw32-gcc     Windows emulators, from Linux
    sh tests/gb/run_all.sh; sh tests/gba/run_all.sh      checks (more with test ROMs in tests/roms)
    pwsh build.ps1                                       Windows installer (on Windows, with Inno Setup 6)

Raising `VERSION` in `frontend/sparkplay/__init__.py` and pushing to `main` makes a release:
[`release.yml`](.github/workflows/release.yml) builds both downloads and publishes them.

To use your own build of Azahar instead of the downloaded one, `bash packaging/bundle-azahar.sh` (in a Fedora
toolbox) builds it into `third_party/`, and `install.sh` picks that up.

<details>
<summary><b>What's in the source</b></summary>

- `core/` the emulators, in C11: `gb`, `gba`, `n3ds` (3DS), `n64`, `gc` (GameCube, early), `dispatch.c` (picks one per game), and
  `retro/host.c` (runs Azahar's libretro build). Built into `build/libsparkcore.so`,
  `build/libspark3ds.so`, `build/libspark64.so` and `build/libsparkgc.so` (`sparkcore.dll`, `spark3ds.dll`,
  `spark64.dll` and `sparkgc.dll` on Windows).
- `frontend/sparkplay/` the Python app: `library.py` (the library window), `player.py` (Game Boy and GBA
  windows), `player3ds_spark.py` (3DS on our emulator), `player3ds.py` (3DS on Azahar's), `player64.py`
  (N64), `playergc.py` (GameCube), `settings_panel.py` (the Settings window), `rando/` and
  `seed_panel.py` (seeds, and the window that makes them).
- `tests/` the Game Boy and GBA checks, the 3DS and N64 emulators' unit tests and tools, and the
  randomizer tests (`python3 -m unittest discover -s tests/randomizer`, with `PYTHONPATH=frontend`).
- `packaging/` the Linux menu entry and icons, the Windows build, and the pinned downloads
  (`downloads.env`).
- `install.sh` the Linux installer.
</details>

## Credits

- **Azahar** (GPL-2.0-or-later) runs the 3DS games our emulator can't yet, and Play Together. Spark Play
  loads its libretro build and starts its app; every release has Azahar's full source attached.
- **SDL3** (zlib) for windows, sound and controllers.
- The 3DS font is drawn from **Noto Sans** and **Noto Sans CJK** (SIL Open Font License 1.1).
- The AAC tables come from the ISO/IEC 14496-3 standard, through the public-domain **JAAD** decoder.
- The checks use the **Blargg**, **Mooneye**, **dmg-acid2** and **cgb-acid2** test ROMs, and Dillon's N64
  CPU tests.
- The **Twilight Princess Randomizer**'s generator and the **Wind Waker Randomizer** (both MIT) are where much of what
  seeds know about those two games comes from.

[THIRD-PARTY.md](THIRD-PARTY.md) has the details and licenses.

## Code signing policy

Spark Play's Windows installer isn't code-signed yet, which is why Windows warns about an unknown publisher.
Releases are built only from this repository's `main` branch by the
[release workflow](.github/workflows/release.yml) on GitHub Actions.

## License

Spark Play is released under the [MIT License](LICENSE). The 3DS font is under the SIL Open Font License, and
the installers bring Azahar (GPL), SDL3 and, on Windows, Microsoft's Visual C++ runtime: see
[THIRD-PARTY.md](THIRD-PARTY.md).
