# PyInstaller build for Windows, run by build.ps1. Two exes in one folder so they share one Python:
# "Spark Play.exe" (windowed) and spark-play-cli.exe (console, for the `spark-play` command).
#
# Everything Spark Play loads sits next to the sparkplay package (see paths.py, sdl.py, retro.py and
# n3ds.py), so the DLLs and Azahar's app go into _internal\sparkplay. build.ps1 puts them in
# build\windows-libs first.
import os

ROOT = os.path.abspath(os.path.join(SPECPATH, "..", ".."))
LIBS = os.path.join(ROOT, "build", "windows-libs")
ICON = os.path.join(ROOT, "packaging", "icons", "spark-play.ico")
VERSION = os.path.join(ROOT, "build", "version_info.txt")

binaries = [(os.path.join(LIBS, name), "sparkplay")
            for name in ("sparkcore.dll", "sparkretro.dll", "spark3ds.dll", "spark64.dll", "sparkgc.dll", "SDL3.dll",
                         "azahar_libretro.dll")]
datas = [(os.path.join(LIBS, name), "sparkplay") for name in ("sparkfont.bcfnt", "sparkfont-LICENSE")]
if os.path.isdir(os.path.join(LIBS, "azahar")):
    datas.append((os.path.join(LIBS, "azahar"), os.path.join("sparkplay", "azahar")))
datas.append((os.path.join(LIBS, "THIRD-PARTY.md"), "."))
# The N64 converter and the headers it compiles against (native64.py): it's run from its file, and translates the
# player's own ROM
datas.append((os.path.join(ROOT, "tools", "n64rec", "n64rec.py"), os.path.join("native", "tools", "n64rec")))
datas.append((os.path.join(ROOT, "core", "n64", "*.h"), os.path.join("native", "core", "n64")))

# Every module, including the ones only imported inside functions, and the randomizer's, which are imported by name
PKG = os.path.join(ROOT, "frontend", "sparkplay")
hidden = ["sparkplay." + f[:-3] for f in os.listdir(PKG) if f.endswith(".py") and f != "__init__.py"]
hidden += ["sparkplay.rando." + f[:-3] for f in os.listdir(os.path.join(PKG, "rando"))
           if f.endswith(".py") and f != "__init__.py"]
hidden += ["argparse", "concurrent.futures", "concurrent.futures.thread", "struct"]      # what n64rec.py imports

found = Analysis([os.path.join(SPECPATH, "spark-play.py")], pathex=[os.path.join(ROOT, "frontend")],
                 binaries=binaries, datas=datas, hiddenimports=["sparkplay"] + hidden, noarchive=False)
pyz = PYZ(found.pure)


def program(name, console):
    return EXE(pyz, found.scripts, [], exclude_binaries=True, name=name, console=console, upx=False,
               icon=ICON, version=VERSION if os.path.exists(VERSION) else None)


COLLECT(program("Spark Play", console=False), program("spark-play-cli", console=True),
        found.binaries, found.datas, name="Spark Play", upx=False)
