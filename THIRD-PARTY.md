# Third-party software in Spark Play

Spark Play's own code (the GB, GBC and GBA cores, the 3DS host in `core/retro`, and the Python
app) is under the MIT license in `LICENSE`. The installers also bring these, unchanged:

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
