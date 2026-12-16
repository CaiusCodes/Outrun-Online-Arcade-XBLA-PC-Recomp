#!/bin/bash
# Assemble OutRun.app from the macOS build. The game keeps its data next to
# its executable, so everything lives in Contents/MacOS for now.
# Usage: tools/macos/make-app.sh <dest-dir> [assets-dir]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DEST="${1:?destination folder}"; ASSETS="${2:-$ROOT/private/assets}"
APP="$DEST/OutRun.app"; BIN="$APP/Contents/MacOS"
mkdir -p "$BIN" "$APP/Contents/Resources"
cp "$ROOT/out/build/mac-arm64-release/outrun" "$BIN/"
for l in librexruntime librexgpu-xenos libTracyClient; do cp "$ROOT/out/sdk-install/lib/$l.dylib" "$BIN/"; done
for m in /opt/homebrew/lib/libMoltenVK.dylib /opt/homebrew/opt/molten-vk/lib/libMoltenVK.dylib; do
  [ -f "$m" ] && { install -m 644 "$m" "$BIN/libMoltenVK.dylib"; break; }; done
[ -f "$BIN/defaults.toml" ] || cp "$ROOT/tools/macos/defaults.toml" "$BIN/"
[ -f "$BIN/outrun.toml" ] || cp "$ROOT/tools/macos/outrun.toml" "$BIN/outrun.toml"
# COPY_ASSETS=1: a self-contained app with the game data inside (yours only:
# never share it); otherwise a link to the assets folder.
if [ "${COPY_ASSETS:-0}" = 1 ]; then
  [ -L "$BIN/assets" ] && rm "$BIN/assets"
  [ -d "$BIN/assets" ] || cp -R "$ASSETS" "$BIN/assets"
else
  [ -e "$BIN/assets" ] || ln -s "$ASSETS" "$BIN/assets"
fi
# Native renderer (gpu_native): DXC for its shaders, the boot pipeline list and the HD HUD art.
B="$ROOT/out/build/mac-arm64-release"
[ -f "$B/libdxcompiler.dylib" ] && install -m 755 "$B/libdxcompiler.dylib" "$BIN/"
[ -f "$ROOT/native/native_pipelines.bin" ] && cp "$ROOT/native/native_pipelines.bin" "$BIN/"
[ -d "$ROOT/native/hud" ] && { rm -rf "${BIN:?}/hud"; cp -R "$ROOT/native/hud" "$BIN/hud"; }
# App icon from tools/macos/icon.png (1024x1024).
if [ -f "$ROOT/tools/macos/icon.png" ]; then
  SET="$(mktemp -d)/OutRun.iconset"; mkdir -p "$SET"
  for z in 16 32 128 256 512; do
    sips -z $z $z "$ROOT/tools/macos/icon.png" --out "$SET/icon_${z}x${z}.png" >/dev/null
    sips -z $((z*2)) $((z*2)) "$ROOT/tools/macos/icon.png" --out "$SET/icon_${z}x${z}@2x.png" >/dev/null
  done
  iconutil -c icns "$SET" -o "$APP/Contents/Resources/OutRun.icns"; rm -rf "$(dirname "$SET")"
fi
cat > "$APP/Contents/Info.plist" <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleExecutable</key><string>outrun</string>
  <key>CFBundleIdentifier</key><string>io.github.outrun-recomp.macos</string>
  <key>CFBundleName</key><string>OutRun</string>
  <key>CFBundleIconFile</key><string>OutRun</string>
  <key>CFBundleDisplayName</key><string>OutRun Online Arcade</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.9.3</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>LSMinimumSystemVersion</key><string>26.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>LSApplicationCategoryType</key><string>public.app-category.racing-games</string>
  <key>GCSupportsControllerUserInteraction</key><true/>
</dict></plist>
PL
# No bundle seal: the game writes logs and saves next to its executable.
echo "$APP"
