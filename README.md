# Spark Play

Game Boy, Game Boy Color, Game Boy Advance and 3DS emulator for Windows and Linux. Several
windows can run at once, each with its own save, and two (GB/GBC) or up to four (GBA) can be
cabled together for trades and battles. Bring your own games.

## Install

**Windows 10 and 11 (64-bit):** download `SparkPlay-Setup-<version>.exe` from
[Releases](https://github.com/Wolklaw/sparkplay/releases) and run it. It also adds a
`spark-play` command. Saves and settings go in `%APPDATA%\Spark Play` and stay there if you
uninstall. The installer isn't signed yet, so Windows SmartScreen will warn the first time.

**Linux:** needs Python 3 with tkinter and SDL3 (Fedora: `python3-tkinter SDL3`; Debian and
Ubuntu: `python3-tk libsdl3-0`). Download `SparkPlay-<version>-linux.tar.gz` from Releases,
unpack it and run `bash install.sh` in it. It installs for you only (no root): the app menu
entry, a `spark-play` command, and the 3DS engine (a 15 MB download, checked against
`packaging/downloads.env`). `bash install.sh --uninstall` removes it and keeps your saves.
From a git checkout it's the same, and it builds the cores with `make` and gcc first.

## Run

    spark-play                       library window
    spark-play play game.gba         one game
    spark-play play red.gb blue.gb --link --slots 1,2     two windows, cabled
    spark-play --self-test tests/roms/...                 headless check

From a checkout without installing, `bin/spark-play` does the same (it builds the cores first).

Games: `~/Games/ROMs` (add more folders in the library). Saves: `~/.local/share/spark-play/saves`
on Linux, `%APPDATA%\Spark Play\saves` on Windows (`Game.sav` is save 1, `Game.save2.sav` save
2, ...). The last five versions of each save are kept in `saves/backups`.

## Trading with yourself

Pick the game, choose save 1, then under LINK CABLE pick player 2's game (or the same game) and
save 2, and press Play linked. Two windows open with the cable already connected. In Pokémon, go to
the Pokémon Center link room in both windows.

## Keys (GB, GBC, GBA)

In game, Esc shows these. X = A, Z = B, A = L, S = R, Enter = Start, Backspace = Select, arrows.
Tab (hold) fast forward, Shift+F1-F4 save state, F1-F4 load state, F11 fullscreen, F12
screenshot. Gamepads work; with several pads, pad 1 drives window 1 and so on.

## Layout

- `core/` C11 cores behind one API (`spark_core.h`), built into `build/libsparkcore.so`
  (`sparkcore.dll` on Windows). `core/gb` Game Boy / Color, `core/gba` Game Boy Advance,
  `dispatch.c` picks one per ROM. `core/n3ds` is Spark Play's own 3DS core, built into
  `build/libspark3ds.so` (`spark3ds.dll`) behind `core/spark3ds.h`. `core/retro/host.c`
  (`libsparkretro`) runs Azahar's 3DS engine in a Spark Play window.
- `frontend/sparkplay` Python: SDL3 game windows (`player.py`; `player3ds_spark.py` on our 3DS
  core, `player3ds.py` on Azahar's), Tk library (`library.py`).
- `packaging/` the Linux menu entry and icons, the Windows build (`windows/`, `../build.ps1`,
  `../setup.iss`), and the pinned downloads (`downloads.env`).

## Building

    make                                              Linux cores
    make TARGET=windows CC=x86_64-w64-mingw32-gcc     Windows cores, from Linux
    sh tests/gb/run_all.sh; sh tests/gba/run_all.sh   checks (more with test ROMs in tests/roms)
    pwsh build.ps1                                    Windows installer (on Windows, Inno Setup 6)

Raising `VERSION` in `frontend/sparkplay/__init__.py` and pushing to main makes a release:
`.github/workflows/release.yml` builds both downloads and publishes them.

## 3DS

3DS games open in Spark Play's own window, with the same pause screen, fast forward, screenshots
and full screen as the other systems, set to New Nintendo 3DS XL mode.

In game: X = A, Z = B, S = X, A = Y, Q = L, W = R, 1 = ZL, 2 = ZR, Enter = Start, Backspace =
Select. Arrows move the circle pad, T F G H are the d-pad, and the mouse is the touch screen. F9
swaps the screens, F10 changes the layout. Gamepads work, with the right stick as the C-stick.

Games must be decrypted dumps: `.3ds`/`.cci`, `.cxi` or `.3dsx`. The library flags encrypted
ones and won't start them.

**The engine.** Games run on Spark Play's own 3DS core (`core/n3ds`), written from scratch.
It is new and incomplete:

- Tried so far: Ocarina of Time 3D and Majora's Mask 3D play their openings, Pokémon Y, Alpha
  Sapphire and Ultra Moon reach their intros. Super Mario Maker reaches its course editor and
  plays the editor tutorial.
- It isn't full speed yet: about 45 to 55 frames a second of the 3DS's 60 on a fast PC.
- Save states work (Shift+F1-F4 save, F1-F4 load). A state holds the whole console, so it
  is large: 7 to 25 MB, depending on the game. A state from another version of Spark Play
  may not load. Loading one also puts the game's own save back to how it was then.
- Saves are kept per console in `.../spark-play/3ds/consoleN/Spark/saves`, one file per
  game, with five backups.
- The core makes its own stand-ins for the console data games look for: a Mii database with
  a default Personal Mii named "Player", and the Mii resources archive (empty, since the real
  shapes are Nintendo's). Other system data titles can be read from
  `.../spark-play/3ds/system`, as `<title id>.app` or `.romfs` files dumped from your own
  3DS; a dump there replaces the stand-in for the same title. None is included.
- The text font is Spark Play's own, drawn from Noto (see `THIRD-PARTY.md`), so in-game text
  looks a little different from a real 3DS.

Azahar's engine (an open-source 3DS emulator, its libretro build loaded by
`core/retro/host.c`) is still there: for `.3dsx` homebrew, for files our core can't open, for
Playing together, and for every game if you turn off "3DS: Spark Play's own engine" in
Settings. Saves don't move between the two engines yet. The installers download Azahar's official
release build. To use your own build of it instead, `bash packaging/bundle-azahar.sh` (in a
Fedora toolbox) builds it into `third_party/`, and `install.sh` picks that up.

Each slot is a whole console: its own system memory, SD card (where Azahar saves), saves,
console ID and settings, in `.../spark-play/3ds/console1`, `console2`, ... Two windows can't share a
console, so pick another one for a second window.

**Playing together (trades, battles).** This still uses Azahar's own app and windows. Pick the
game and console 1, under LOCAL WIRELESS pick player 2's game and console 2, and press Play
together. Spark Play opens a local room on this PC (UDP port 24872) and two Azahar windows. In
each window choose Multiplayer > Direct Connect > Connect (the address is filled in), then use the
game's local wireless menu.

- The Windows installer includes Azahar's app. On Linux it's only there if you built it with
  `packaging/bundle-azahar.sh`.
- A room refuses two players with the same name, and every new console is called AZAHAR. Spark
  Play renames them CONSOLE 1, CONSOLE 2, ... but a console's name only exists after it has
  started once. So start each new console once on its own before playing together, or change
  the name in Emulation > Configure > System.
- The room listens on every network interface, so other devices on your network can reach it
  unless the firewall blocks the port.
- Not yet tried with a real game: the launch, consoles and room were checked, but no 3DS trade
  has been done through it, and none of it has been tried on Windows yet.

## License

MIT (`LICENSE`). The installers also bring Azahar (GPL), SDL3 and, on Windows, Microsoft's Visual
C++ runtime: see `THIRD-PARTY.md`.
