#!/usr/bin/env bash
# Build Azahar (the 3DS engine) from source in a Fedora toolbox and make a copy that runs on
# the host: the binary, plus the Qt libraries and plugins the host lacks, found through
# $ORIGIN/lib. Result: third_party/azahar-dist.
#
#   bash packaging/bundle-azahar.sh            clone (first time), build, bundle
#   bash packaging/bundle-azahar.sh --bundle   only re-bundle an existing build
set -euo pipefail

TAG=2127.1
BOX=sparkplay-build
HERE=$(cd "$(dirname "$0")/.." && pwd)
TP="$HERE/third_party"
SRC="$TP/azahar" BUILD="$TP/azahar-build" DIST="$TP/azahar-dist"

if [[ ! -e /run/.toolboxenv ]]; then
    if ! toolbox list --containers | grep -qw "$BOX"; then
        toolbox create -y -i registry.fedoraproject.org/fedora-toolbox:45 "$BOX"
    fi
    exec toolbox run -c "$BOX" bash "$0" "$@"
fi

if [[ "${1:-}" != "--bundle" ]]; then
    sudo dnf install -y --setopt=install_weak_deps=False cmake ninja-build gcc-c++ git \
        pkgconf-pkg-config patchelf qt6-qtbase-devel qt6-qtbase-private-devel \
        qt6-qtmultimedia-devel qt6-qttools-devel qt6-linguist qt6-qtwayland qt6-qtsvg \
        qt6-qtimageformats libXext-devel libX11-devel wayland-devel libxkbcommon-devel \
        mesa-libGL-devel mesa-libEGL-devel vulkan-headers vulkan-loader-devel pipewire-devel \
        pulseaudio-libs-devel alsa-lib-devel jack-audio-connection-kit-devel libusb1-devel \
        systemd-devel openssl-devel glslang
    mkdir -p "$TP"
    [[ -d "$SRC" ]] || git clone --depth 1 --branch "$TAG" --recurse-submodules \
        --shallow-submodules https://github.com/azahar-emu/azahar "$SRC"
    # Spark Play's fixes to Azahar, applied once (a patch that reverses cleanly is already in).
    for p in "$HERE"/packaging/azahar-patches/*.patch; do
        [[ -e "$p" ]] || continue
        if git -C "$SRC" apply --reverse --check "$p" 2>/dev/null; then continue; fi
        git -C "$SRC" apply "$p"
    done
    # Web services (telemetry, public lobby), the update checker and Discord are left out;
    # FFmpeg is only for video dumping and this release wants exactly FFmpeg 7.
    cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_WEB_SERVICE=OFF \
        -DENABLE_QT_UPDATE_CHECKER=OFF -DENABLE_DISCORD_RPC=OFF -DENABLE_FFMPEG=OFF \
        -DCITRA_WARNINGS_AS_ERRORS=OFF -DENABLE_LTO=OFF -DENABLE_TESTS=OFF
    nice -n 10 ninja -C "$BUILD" azahar
fi

rm -rf "$DIST.new"
mkdir -p "$DIST.new/lib" "$DIST.new/plugins"
cp "$BUILD/bin/Release/azahar" "$DIST.new/azahar"
QT_PLUGINS=/usr/lib64/qt6/plugins
for dir in platforms wayland-shell-integration wayland-decoration-client \
           wayland-graphics-integration-client xcbglintegrations imageformats iconengines \
           platformthemes platforminputcontexts multimedia; do
    [[ -d "$QT_PLUGINS/$dir" ]] && cp -r "$QT_PLUGINS/$dir" "$DIST.new/plugins/"
done
# Drop plugins that pull in large stacks we don't need.
rm -f "$DIST.new"/plugins/platforms/{libqvnc,libqeglfs,libqlinuxfb,libqvkkhrdisplay,libqminimalegl}.so
rm -f "$DIST.new"/plugins/multimedia/libgstreamermediaplugin.so
rm -f "$DIST.new"/plugins/platformthemes/libqgtk3.so

# Copy every library the binary and the plugins need that the host doesn't already have.
mapfile -t objects < <(find "$DIST.new" -type f \( -name azahar -o -name '*.so' \))
declare -A copied=() onhost=()
# The host's libraries, by name, including private ones in subfolders (samba, pulseaudio, ...).
while read -r n; do onhost[$n]=1; done < <(find /run/host/usr/lib64 /run/host/usr/lib \
    -name '*.so*' \( -type f -o -type l \) -printf '%f\n' 2>/dev/null)
queue=("${objects[@]}")
while ((${#queue[@]})); do
    obj=${queue[0]}; queue=("${queue[@]:1}")
    while read -r name path; do
        [[ -n "$path" && -f "$path" ]] || continue
        [[ -n "${copied[$name]:-}" ]] && continue
        [[ -n "${onhost[$name]:-}" ]] && continue
        copied[$name]=1
        cp -L "$path" "$DIST.new/lib/$name"
        queue+=("$DIST.new/lib/$name")
    done < <(ldd "$obj" | awk '$2 == "=>" && $3 ~ /^\// {print $1, $3}')
done

patchelf --set-rpath '$ORIGIN/lib' "$DIST.new/azahar"
for f in "$DIST.new"/lib/*.so*; do patchelf --set-rpath '$ORIGIN' "$f"; done
find "$DIST.new/plugins" -name '*.so' -exec patchelf --set-rpath '$ORIGIN/../../lib' {} \;
printf '[Paths]\nPrefix = .\nPlugins = plugins\n' > "$DIST.new/qt.conf"
cp "$SRC/LICENSE.txt" "$DIST.new/LICENSE-azahar.txt"
echo "$TAG" > "$DIST.new/VERSION"

rm -rf "$DIST"
mv "$DIST.new" "$DIST"
echo "bundled into $DIST: ${#copied[@]} libraries, $(du -sh "$DIST" | cut -f1)"
