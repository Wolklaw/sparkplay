<p align="center">
  <img src="docs/banner.png" alt="Spark Play: Game Boy to 3DS on your PC" width="720">
</p>

<p align="center">
  <b>A Game Boy, Game Boy Color, Game Boy Advance and 3DS emulator for Windows and Linux.</b><br>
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

Spark Play plays Game Boy, Game Boy Color, Game Boy Advance and 3DS games on your PC. Its Game Boy, Game Boy
Advance and 3DS emulators are written for Spark Play from scratch. Each game opens in its own window with its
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
| Servers it contacts | None. The Windows installer has everything in it. The Linux installer downloads Azahar's 3DS engine from GitHub once, checked against a SHA-256 hash | [`packaging/downloads.env`](packaging/downloads.env), and search the source for web addresses |
| Game Boy and GBA emulators | Our own, in C | [`core/gb`](core/gb), [`core/gba`](core/gba), and [Features](#features) for the test results |
| 3DS emulator | Our own, written from public documentation. Azahar's engine is kept for what ours can't run yet | [3DS](#3ds) |
| Games and console files | None included. You play your own dumps | [FAQ](#faq) |
| Source code | Open, MIT license | [LICENSE](LICENSE) |
| Cost | Free | |

## Getting started

On Linux? Go to [On Linux](#on-linux).

**You need:** Windows 10 or 11, 64-bit, and your own games (`.gb`, `.gbc`, `.gba`, `.zip`, or decrypted
`.3ds`, `.cci`, `.cxi` and `.3dsx`).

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

> Our 3DS emulator is on `main` and comes with the next release. Release 0.3.0 runs every 3DS game through
> Azahar's engine.

Where our emulator can't run something, Spark Play uses Azahar's engine, in the same Spark Play window: for
`.3dsx` homebrew, for files ours can't open, for Play Together, and for every game if you turn off
**3DS: Spark Play's own engine** in Settings. Saves move between the two, so a game keeps its progress
whichever one runs it.

### Several games at once

- Press **Play** again to open another window. Each window has its own save slot (1 to 4), so the same game
  can run twice with two different saves.
- With several controllers, pad 1 drives window 1, pad 2 window 2, and so on.
- Sound plays from the active window, or from every window if you turn that on in Settings.

### Saves

- Four save slots per game, and four save states (Shift+F1 to F4 to save, F1 to F4 to load).
- The last five versions of every save are kept in `saves/backups`, so a bad save can be undone.
- **Import .sav** brings in a save from another emulator or a cartridge dump.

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

- `core/` the emulators, in C11: `gb`, `gba`, `n3ds` (3DS), `dispatch.c` (picks one per game), and
  `retro/host.c` (runs Azahar's libretro build). Built into `build/libsparkcore.so` and
  `build/libspark3ds.so` (`sparkcore.dll` and `spark3ds.dll` on Windows).
- `frontend/sparkplay/` the Python app: `library.py` (the library window), `player.py` (Game Boy and GBA
  windows), `player3ds_spark.py` (3DS on our emulator), `player3ds.py` (3DS on Azahar's).
- `tests/` the Game Boy and GBA checks, and the 3DS emulator's unit tests and tools.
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
- The checks use the **Blargg**, **Mooneye**, **dmg-acid2** and **cgb-acid2** test ROMs.

[THIRD-PARTY.md](THIRD-PARTY.md) has the details and licenses.

## Code signing policy

Spark Play's Windows installer isn't code-signed yet, which is why Windows warns about an unknown publisher.
Releases are built only from this repository's `main` branch by the
[release workflow](.github/workflows/release.yml) on GitHub Actions.

## License

Spark Play is released under the [MIT License](LICENSE). The 3DS font is under the SIL Open Font License, and
the installers bring Azahar (GPL), SDL3 and, on Windows, Microsoft's Visual C++ runtime: see
[THIRD-PARTY.md](THIRD-PARTY.md).
