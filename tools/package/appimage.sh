#!/bin/bash
# Builds the Linux release on a Linux system (here: WSL Ubuntu 24.04): dist/polterscreen-<version>-<arch>.AppImage, where
# <arch> is this system's (x86_64 or aarch64; build the aarch64 one on an AArch64 Linux system).
#   tools/package/appimage.sh [build folder] [SDL2 source folder] [zstd source folder]
# Needs: cmake, ninja, g++, the Vulkan headers and loader (libvulkan-dev), glslc or glslangValidator, libpng and zlib
# headers, and SDL2: the system's (libsdl2-dev), or built statically from a source folder (the second argument; the
# emulator-based build's externals/sdl2/SDL is one); zstd the same way (libzstd-dev, or the third argument: the
# emulator-based build's externals/zstd). LINUXDEPLOY: the linuxdeploy AppImage (it collects libpng and
# the others the program links; the system keeps glibc, the Vulkan loader, X11, Wayland and the sound servers).
# LM_NETDEPS: online co-op's libraries (tools/build_netdeps.sh; default ~/polterscreen-netdeps, built there when missing).
# LM_JOBS: parallel compiles (default 8). The AppImage holds the program, recomp/ (the recompiler: the launcher
# builds the native code from the player's dump with it), recomplauncher.json (RecompLauncher's profile) and the
# licenses. No game code or data.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
build="${1:-$HOME/polterscreen-build}"
mkdir -p "$build" && build="$(cd "$build" && pwd)"   # (absolute: linuxdeploy runs from inside it)
sdl="${2:-}"
zstd="${3:-}"
jobs="${LM_JOBS:-8}"
arch="$(uname -m)"
case "$arch" in x86_64|aarch64) ;; *) echo "no AppImage for $arch (x86_64 or aarch64)" >&2; exit 1 ;; esac
linuxdeploy="${LINUXDEPLOY:-$HOME/samus-build/build/appimage-tools/linuxdeploy-$arch.AppImage}"
version="$(sed -n 's/^set(LM_NATIVE_VERSION "\([^"]*\)").*/\1/p' "$root/native/CMakeLists.txt" | tr -d '\r')"
[ -n "$version" ] || { echo "no LM_NATIVE_VERSION in native/CMakeLists.txt" >&2; exit 1; }
[ -x "$linuxdeploy" ] || { echo "no linuxdeploy at $linuxdeploy (set LINUXDEPLOY)" >&2; exit 1; }

netdeps="${LM_NETDEPS:-$HOME/polterscreen-netdeps}"
JOBS="$jobs" bash "$root/tools/build_netdeps.sh" "$netdeps"
cmake -S "$root/native" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release ${sdl:+-DLM_SDL2_SOURCE="$sdl"} \
      ${zstd:+-DLM_ZSTD_SOURCE="$zstd"} -DLM_NETDEPS="$netdeps"
ninja -C "$build" -j "$jobs" polterscreen

appdir="$build/AppDir"
rm -rf "$appdir"
mkdir -p "$appdir/usr/bin" "$appdir/usr/share/polterscreen" "$appdir/usr/share/applications" \
         "$appdir/usr/share/icons/hicolor/512x512/apps" "$appdir/usr/share/doc/polterscreen"
cp "$build/polterscreen" "$appdir/usr/bin/polterscreen"
strip -s "$appdir/usr/bin/polterscreen"
# the recompiler, where the launcher looks for it: usr/share/polterscreen/recomp/tools/lm/recomp/build_module.py
grep -v '^#' "$root/tools/lm/recomp/bundle_files.txt" | tr -d '\r' | while read -r file; do
  [ -n "$file" ] || continue
  mkdir -p "$appdir/usr/share/polterscreen/recomp/$(dirname "$file")"
  cp "$root/$file" "$appdir/usr/share/polterscreen/recomp/$file"
done
# the open-source 3DS system archives (native/runtime/sysdata.c: sysdata/ beside the program) and their notes
mkdir -p "$appdir/usr/bin/sysdata"
for file in mii.app.romfs bad_word_list.app.romfs shared_font.app.romfs README.md OFL-Montserrat.txt; do
  cp "$root/externals/open_source_archives/$file" "$appdir/usr/bin/sysdata/$file"
done
# RecompLauncher's profile (its Easy Setup), at the AppDir's root, where it reads it from the AppImage
cp "$root/recomplauncher.json" "$appdir/recomplauncher.json"
cp "$root/tools/package/README.txt" "$appdir/usr/share/doc/polterscreen/README.txt"
cp "$root/native/LICENSE" "$appdir/usr/share/doc/polterscreen/LICENSE-GPL-3.0.txt"
cp "$root/license.txt" "$appdir/usr/share/doc/polterscreen/LICENSE-GPL-2.0.txt"
cp "$root/externals/lm-imgui/LICENSE.txt" "$appdir/usr/share/doc/polterscreen/LICENSE-Dear-ImGui.txt"
cp "$root/native/runtime/shaders/fsr/LICENSE-AMD-FidelityFX.txt" "$appdir/usr/share/doc/polterscreen/"
cp "$root/native/runtime/drm_lease/LICENSE-MHGU-Recomp.txt" "$appdir/usr/share/doc/polterscreen/"   # the leased second display, MIT
for f in "$netdeps"/licenses/*; do cp "$f" "$appdir/usr/share/doc/polterscreen/LICENSE-online-$(basename "$f")"; done   # online co-op's libraries
if [ -n "$zstd" ]; then cp "$zstd/LICENSE" "$appdir/usr/share/doc/polterscreen/LICENSE-zstd.txt"   # zstd, BSD
elif [ -f /usr/share/doc/libzstd1/copyright ]; then cp /usr/share/doc/libzstd1/copyright "$appdir/usr/share/doc/polterscreen/LICENSE-zstd.txt"; fi
cp "$root/tools/package/polterscreen.png" "$appdir/usr/share/icons/hicolor/512x512/apps/polterscreen.png"
cat > "$appdir/usr/share/applications/polterscreen.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Polterscreen
Comment=Polterscreen $version: Luigi's Mansion's code built from your own dump, on one screen, without an emulator
Exec=polterscreen
Icon=polterscreen
Categories=Game;
Terminal=false
EOF

mkdir -p "$root/dist"
export APPIMAGE_EXTRACT_AND_RUN=1 OUTPUT="$root/dist/polterscreen-$version-$arch.AppImage"
rm -f "$OUTPUT"
(cd "$build" && "$linuxdeploy" --appdir "$appdir" --executable "$appdir/usr/bin/polterscreen" \
  --desktop-file "$appdir/usr/share/applications/polterscreen.desktop" \
  --icon-file "$appdir/usr/share/icons/hicolor/512x512/apps/polterscreen.png" \
  --exclude-library "libvulkan.so*" --output appimage)   # the system's Vulkan loader finds its own drivers
ls -la "$OUTPUT"
