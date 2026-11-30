# Spark Play

Game Boy, Game Boy Color and Game Boy Advance emulator, private and local, plus 3DS games
through Azahar (see 3DS). Several windows can run at once, each with its own save, and two
(GB/GBC) or up to four (GBA) can be cabled together for trades and battles.

## Run

    bin/spark-play                       library window (builds the cores first)
    bin/spark-play play game.gba         one game
    bin/spark-play play red.gb blue.gb --link --slots 1,2     two windows, cabled
    bin/spark-play --self-test tests/roms/...                 headless check

`bash install.sh` installs it for you (app menu, `spark-play` command); `--uninstall` removes it.

Games: `~/Games/ROMs` (add more folders in the library). Saves: `~/.local/share/spark-play/saves`
(`Game.sav` is save 1, `Game.save2.sav` save 2, ...). The last five versions of each save are kept
in `saves/backups`.

## Trading with yourself

Pick the game, choose save 1, then under LINK CABLE pick player 2's game (or the same game) and
save 2, and press Play linked. Two windows open with the cable already connected. In Pokémon, go to
the Pokémon Center link room in both windows.

## Keys

In game, Esc shows these. X = A, Z = B, A = L, S = R, Enter = Start, Backspace = Select, arrows.
Tab (hold) fast forward, Shift+F1-F4 save state, F1-F4 load state, F11 fullscreen, F12
screenshot. Gamepads work; with several pads, pad 1 drives window 1 and so on.

## Layout

- `core/` C11 cores behind one API (`spark_core.h`), built into `build/libsparkcore.so`.
  `core/gb` Game Boy / Color, `core/gba` Game Boy Advance, `dispatch.c` picks one per ROM.
- `frontend/sparkplay` Python: SDL3 game windows (`player.py`), Tk library (`library.py`).

## 3DS

3DS games run on Azahar, an open-source 3DS emulator, set to New Nintendo 3DS XL mode. Spark Play
builds it from source and launches it; the game itself runs in Azahar's own window and menus.

    bash packaging/bundle-azahar.sh      build Azahar (in a Fedora toolbox) into third_party/
    bash install.sh                      installs it with the rest, if it was built

Games must be decrypted dumps: `.3ds`/`.cci`, `.cxi` or `.3dsx`. The library flags encrypted
ones and won't start them.

Each slot is a whole console: its own system memory, SD card (where the game saves), console ID
and Azahar settings, in `~/.local/share/spark-play/3ds/console1`, `console2`, ... Two windows
can't share a console, so pick another one for a second window.

**Playing together (trades, battles).** Pick the game and console 1, under LOCAL WIRELESS pick
player 2's game and console 2, and press Play together. Spark Play opens a local room on this PC
(UDP port 24872) and two Azahar windows. In each window choose Multiplayer > Direct Connect >
Connect (the address is filled in), then use the game's local wireless menu.

- A room refuses two players with the same name, and every new console is called AZAHAR. Spark
  Play renames them CONSOLE 1, CONSOLE 2, ... but a console's name only exists after it has
  started once. So start each new console once on its own before playing together, or change
  the name in Emulation > Configure > System.
- The room listens on every network interface, so other devices on your network can reach it
  unless the firewall blocks the port.
- Not yet tried with a real game: the build, launch, consoles and room were checked, but no 3DS
  trade has been done through it.
