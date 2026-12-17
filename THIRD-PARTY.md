# Third-party software in Spark Play

Spark Play's own code (the GB, GBC, GBA, 3DS, N64 and GameCube cores, the 3DS host in `core/retro`,
and the Python app) is under the MIT license in `LICENSE`. The installers also bring these, unchanged:

| What | Used for | License | Source |
| --- | --- | --- | --- |
| Azahar's libretro build (`azahar_libretro`) | Running 3DS games Spark Play's own 3DS core can't (homebrew `.3dsx`), or all of them when its own engine is turned off in Settings | GPL-2.0-or-later | https://github.com/azahar-emu/azahar (the release named in `packaging/downloads.env`) |
| Azahar's app (Windows installer only) | Play Together rooms for 3DS games | GPL-2.0-or-later, with Qt under LGPL-3.0 | https://github.com/azahar-emu/azahar (same release) |
| SDL3 (Windows installer only; on Linux the system's) | Game windows, sound, controllers | zlib | https://github.com/libsdl-org/SDL |
| Microsoft Visual C++ runtime (Windows installer, only when missing) | Azahar's app | Microsoft's redistributable license | https://aka.ms/vs/17/release/vc_redist.x64.exe |

Azahar is a separate program: Spark Play loads its libretro build as a library through the
libretro interface and starts its app as a separate process. Every Spark Play release has
Azahar's full source for the version it ships attached next to the installers
(`azahar-unified-source-<version>.tar.xz`).

The 3DS core's system font, `core/n3ds/font/sparkfont.bcfnt`, is drawn from Noto Sans and
Noto Sans CJK by `tools/make_3ds_font.py`. It is under the SIL Open Font License 1.1, not
MIT; `core/n3ds/font/LICENSE` has the notices and the license text.

The 3DS core's AAC decoder (`core/n3ds/aac.c`) is Spark Play's own code. Its Huffman
codebooks and scalefactor band tables (`core/n3ds/aac_tables.c`) are the ISO/IEC 14496-3
tables, converted by `tests/n3ds/gen_aac_tables.py` from the copies in the JAAD decoder
(public domain, https://github.com/DV8FromTheWorld/JAADec) and checked against the
PacketVideo AAC decoder's copies (Apache-2.0, from the Android Open Source Project). No
code from either is used.

## Seeds

Spark Play's own seeds (`frontend/sparkplay/rando`) are its own code. The list of Twilight Princess's places
and much of what it takes to reach them (`tp_logic.py`) come from the Twilight Princess Randomizer's
generator (https://github.com/zsrtp/Randomizer-Web-Generator). The list of The Wind Waker's places and what
it takes to reach them (`ww_logic.py`), and many of the small changes to the game's own code that a seed needs
(`ww_patches.py`), come from the Wind Waker Randomizer (https://github.com/LagoLunatic/wwrando). Both are under
this license:

> MIT License
>
> Copyright (c) 2023 zsrtp (Twilight Princess Modding & Development organization)
> Copyright (c) 2018 LagoLunatic
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

## The C compiler on Windows (downloaded, not included)

On Windows, native code for the N64 games is built on your PC with w64devkit 1.23.0, a portable GCC
(https://github.com/skeeto/w64devkit; its own files are public domain, GCC is GPL-3.0 with the runtime library exception).
Spark Play downloads it from GitHub the first time, checks it against the SHA-256 pinned in
`frontend/sparkplay/native64.py`, and keeps it in its `tools` folder.
