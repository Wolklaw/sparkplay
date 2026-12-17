#!/usr/bin/env bash
# Install Spark Play for you (no root): ~/.local/lib/spark-play, a spark-play command in
# ~/.local/bin, and an app menu entry.
#
#   bash install.sh [--user] [--no-3ds] [--no-test]    install (or update)
#   bash install.sh [--user] --uninstall              remove what install.sh put there
#
# --user     the only kind of install there is; accepted so the Spark Store and other
#            installers can say it
# --no-3ds   don't download the 3DS engine
# --no-test  skip the self-test at the end
#
# Needs Python 3 with tkinter and SDL3. The cores are built with make and a C compiler when
# there is one, otherwise the prebuilt ones in a release download (build/) are used.
#
# The 3DS engine is Azahar's own libretro build, downloaded from Azahar's releases and checked
# against packaging/downloads.env. If third_party/ has a local build (see README), that is used
# instead.
#
# Saves, save states and settings (~/.local/share/spark-play, ~/.config/spark-play) are never
# touched, by either.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
APP_ID=dev.wolklaw.SparkPlay
SLUG=spark-play
DATA=${XDG_DATA_HOME:-$HOME/.local/share}
CACHE=${XDG_CACHE_HOME:-$HOME/.cache}/$SLUG
LIB=$HOME/.local/lib/$SLUG
BIN=$HOME/.local/bin/$SLUG
MANIFEST=$LIB/installed-files
SIZES="16 22 24 32 48 64 128 256"

UNINSTALL=0
WANT_3DS=1
TEST=1
for arg in "$@"; do
  case "$arg" in
    --user) ;;
    --uninstall) UNINSTALL=1 ;;
    --no-3ds) WANT_3DS=0 ;;
    --no-test) TEST=0 ;;
    -h|--help) sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "install.sh: unknown option $arg (see --help)" >&2; exit 2 ;;
  esac
done

refresh() {
  command -v update-desktop-database >/dev/null && update-desktop-database -q "$DATA/applications" 2>/dev/null || true
}

if [ "$UNINSTALL" = 1 ]; then
  if [ -f "$MANIFEST" ]; then
    while IFS= read -r p; do
      case "$p" in "$HOME"/*) rm -f -- "$p" ;; esac
    done < "$MANIFEST"
  fi
  rm -rf -- "$LIB" "$CACHE"
  refresh
  echo "Spark Play removed. Your saves are still in ${DATA/#$HOME/\~}/$SLUG."
  exit 0
fi

[ "$(id -u)" != 0 ] || { echo "install.sh: run it as yourself, not root" >&2; exit 1; }
python3 -c 'import tkinter' 2>/dev/null || { echo "Spark Play needs Python 3 with tkinter" >&2; exit 1; }
python3 -c 'import ctypes.util, sys; sys.exit(0 if ctypes.util.find_library("SDL3") else 1)' \
  || { echo "Spark Play needs SDL3 (libSDL3.so.0)" >&2; exit 1; }

# The cores
if command -v make >/dev/null && command -v "${CC:-gcc}" >/dev/null; then
  make -s -C "$here" ARCH=native
elif [ -f "$here/build/libsparkcore.so" ] && [ -f "$here/build/libsparkretro.so" ] \
     && [ -f "$here/build/libspark3ds.so" ] && [ -f "$here/build/libspark64.so" ] \
     && [ -f "$here/build/libsparkgc.so" ]; then
  echo "No C compiler; using the prebuilt cores in build/"
else
  echo "install.sh: building the cores needs make and gcc (or use a release download, which has them built)" >&2
  exit 1
fi

# The 3DS engine: a local build, else Azahar's release (checked), else none
engine=""
if [ "$WANT_3DS" = 1 ]; then
  local_build="$here/third_party/azahar-retro-build/bin/Release/azahar_libretro.so"
  if [ -f "$local_build" ]; then
    engine=$local_build
  else
    # shellcheck source=packaging/downloads.env
    . "$here/packaging/downloads.env"
    zip="azahar-libretro-linux-x86_64-$AZAHAR_VERSION.zip"
    url="https://github.com/azahar-emu/azahar/releases/download/$AZAHAR_VERSION/$zip"
    good() { [ -f "$CACHE/$zip" ] && echo "$AZAHAR_ENGINE_LINUX_SHA256  $CACHE/$zip" | sha256sum -c --quiet - >/dev/null 2>&1; }
    mkdir -p "$CACHE"
    if ! good; then
      echo "Downloading the 3DS engine (Azahar $AZAHAR_VERSION, 15 MB)..."
      rm -f "$CACHE/$zip" "$CACHE/$zip.part"
      curl -fL --retry 3 --progress-bar -o "$CACHE/$zip.part" "$url" && mv "$CACHE/$zip.part" "$CACHE/$zip" \
        || rm -f "$CACHE/$zip.part"
    fi
    if good; then
      python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extract("azahar_libretro.so", sys.argv[2])' \
        "$CACHE/$zip" "$CACHE"
      engine=$CACHE/azahar_libretro.so
    else
      rm -f "$CACHE/$zip"
      echo "install.sh: couldn't get the 3DS engine (the download failed or didn't match its checksum)." >&2
      echo "            GB, GBC and GBA games still work; run install.sh again later for 3DS." >&2
    fi
  fi
fi

rm -rf -- "$LIB"
install -d "$LIB/sparkplay"
install -m 0644 "$here"/frontend/sparkplay/*.py "$LIB/sparkplay/"
install -d "$LIB/sparkplay/rando"
install -m 0644 "$here"/frontend/sparkplay/rando/*.py "$LIB/sparkplay/rando/"
install -m 0755 "$here/build/libsparkcore.so" "$here/build/libsparkretro.so" "$here/build/libspark3ds.so" \
  "$here/build/libspark64.so" "$here/build/libsparkgc.so" "$LIB/sparkplay/"
# The 3DS core's own system font (SIL Open Font License; its notices go with it)
install -m 0644 "$here/core/n3ds/font/sparkfont.bcfnt" "$LIB/sparkplay/"
install -m 0644 "$here/core/n3ds/font/LICENSE" "$LIB/sparkplay/sparkfont-LICENSE"
# The N64 converter and the headers it compiles against: with a C compiler on the machine, the app
# builds native code for Ocarina of Time and Majora's Mask from the player's own ROM, into the data folder
install -d "$LIB/native/tools/n64rec" "$LIB/native/core/n64"
install -m 0644 "$here/tools/n64rec/n64rec.py" "$LIB/native/tools/n64rec/"
install -m 0644 "$here"/core/n64/*.h "$LIB/native/core/n64/"
[ -z "$engine" ] || install -m 0755 "$engine" "$LIB/sparkplay/azahar_libretro.so"
# Azahar's own app, for Play Together, if it has been built (bash packaging/bundle-azahar.sh).
if [ -x "$here/third_party/azahar-dist/azahar" ]; then
  cp -a "$here/third_party/azahar-dist" "$LIB/sparkplay/azahar"
fi
python3 -m compileall -q "$LIB"
: > "$MANIFEST"

install -d "$(dirname "$BIN")"
cat > "$BIN" <<EOS
#!/bin/sh
PYTHONPATH="$LIB" exec /usr/bin/env python3 -m sparkplay "\$@"
EOS
chmod 0755 "$BIN"
echo "$BIN" >> "$MANIFEST"

desktop="$DATA/applications/$APP_ID.desktop"
install -d "$DATA/applications"
sed "s|^Exec=spark-play|Exec=\"$BIN\"|" "$here/packaging/$APP_ID.desktop" > "$desktop"
echo "$desktop" >> "$MANIFEST"
for size in $SIZES; do
  t="$DATA/icons/hicolor/${size}x${size}/apps/$APP_ID.png"
  install -Dm 0644 "$here/packaging/icons/$SLUG-$size.png" "$t"
  echo "$t" >> "$MANIFEST"
done
t="$DATA/icons/hicolor/scalable/apps/$APP_ID.svg"
install -Dm 0644 "$here/packaging/icons/$SLUG.svg" "$t"
echo "$t" >> "$MANIFEST"
refresh

[ "$TEST" = 0 ] || "$BIN" --self-test >/dev/null
echo "Spark Play installed in ${LIB/#$HOME/\~}. It's in the app menu; put games in ~/Games/ROMs."
if [ "$WANT_3DS" = 1 ] && [ -z "$engine" ]; then
  echo "3DS games won't start until the 3DS engine is installed."
fi
