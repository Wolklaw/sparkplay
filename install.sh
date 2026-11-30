#!/usr/bin/env bash
# Install Spark Play for you (no root): ~/.local/lib/spark-play, a spark-play command in
# ~/.local/bin, and an app menu entry.
#
#   bash install.sh              build the cores and install
#   bash install.sh --uninstall  remove what install.sh put there
#
# Saves, save states and settings (~/.local/share/spark-play, ~/.config/spark-play) are never
# touched, by either.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
APP_ID=dev.wolklaw.SparkPlay
SLUG=spark-play
DATA=${XDG_DATA_HOME:-$HOME/.local/share}
LIB=$HOME/.local/lib/$SLUG
BIN=$HOME/.local/bin/$SLUG
MANIFEST=$LIB/installed-files
SIZES="16 22 24 32 48 64 128 256"

refresh() {
  command -v update-desktop-database >/dev/null && update-desktop-database -q "$DATA/applications" 2>/dev/null || true
}

if [ "${1:-}" = "--uninstall" ]; then
  if [ -f "$MANIFEST" ]; then
    while IFS= read -r p; do
      case "$p" in "$HOME"/*) rm -f -- "$p" ;; esac
    done < "$MANIFEST"
  fi
  rm -rf -- "$LIB"
  refresh
  echo "Spark Play removed. Your saves are still in ${DATA/#$HOME/\~}/$SLUG."
  exit 0
fi

[ "$(id -u)" != 0 ] || { echo "install.sh: run it as yourself, not root" >&2; exit 1; }
python3 -c 'import tkinter' 2>/dev/null || { echo "Spark Play needs Python 3 with tkinter" >&2; exit 1; }
python3 -c 'import ctypes.util, sys; sys.exit(0 if ctypes.util.find_library("SDL3") else 1)' \
  || { echo "Spark Play needs SDL3 (libSDL3.so.0)" >&2; exit 1; }

make -s -C "$here"

rm -rf -- "$LIB"
install -d "$LIB/sparkplay"
install -m 0644 "$here"/frontend/sparkplay/*.py "$LIB/sparkplay/"
install -m 0755 "$here/build/libsparkcore.so" "$LIB/sparkplay/"
# The 3DS engine, if it has been built (bash packaging/bundle-azahar.sh).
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

"$BIN" --self-test >/dev/null
echo "Spark Play installed in ${LIB/#$HOME/\~}. It's in the app menu; put games in ~/Games/ROMs."
