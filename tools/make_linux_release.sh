#!/usr/bin/env bash
# Builds the Linux portable release in out/release:
#   Outrun-Online-Arcade-XBLA-PC-Recomp-v<VERSION>-linux-x86_64.tar.gz holding one folder
#   "OutRun Online Arcade/" = "OutRun Online Arcade.sh" (launcher: imports the player's
#   own package on first start), README.txt, licenses/, resources/ (the game, its .so
#   files, the HD HUD art, the shipped pipeline list, defaults.toml, extract_stfs.py,
#   outrun_update.py, version.txt).
# Run after building out/build/linux-amd64-release (target outrun, native renderer on).
# Usage: tools/make_linux_release.sh [version] [sdk lib folder]
#   (defaults: the VERSION file; $OUTRUN_SDK_PREFIX/lib or out/sdk-install/lib)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:-$(tr -d ' \r\n' < "$ROOT/VERSION")}"
SDKLIB="${2:-${OUTRUN_SDK_PREFIX:-$ROOT/out/sdk-install}/lib}"
BUILD="$ROOT/out/build/linux-amd64-release"
PKG="$ROOT/packaging"
OUT="$ROOT/out/release"
NAME="Outrun-Online-Arcade-XBLA-PC-Recomp-v$VERSION-linux-x86_64"
STAGE="$OUT/staging-linux/OutRun Online Arcade"
RES="$STAGE/resources"

for f in "$BUILD/outrun" "$SDKLIB/librexgpu-xenos.so" "$SDKLIB/librexruntime.so" "$SDKLIB/libTracyClient.so"; do
  [ -f "$f" ] || { echo "missing $f - build first" >&2; exit 1; }
done

rm -rf "$OUT/staging-linux" "$OUT/$NAME.tar.gz"
mkdir -p "$RES" "$STAGE/licenses"

install -m 755 "$PKG/linux/OutRun Online Arcade.sh" "$STAGE/OutRun Online Arcade.sh"
install -m 644 "$PKG/recomplauncher.json" "$STAGE/recomplauncher.json"
sed "s/@VERSION@/$VERSION/g" "$PKG/linux/README.txt" > "$STAGE/README.txt"
cp "$PKG"/licenses/*.txt "$STAGE/licenses/"
# The Direct3D 12 allocator is Windows-only: its licence does not apply here. The FidelityFX FSR1 / CAS
# shaders (Image Filter) are in the SDK's Vulkan presenter when it is built with
# REXGLUE_OUTRUN_SPATIAL_FILTERS, and THIRD_PARTY_NOTICES.txt points at their licence files: they stay then.
rm -f "$STAGE/licenses/LICENSE-D3D12MemoryAllocator.txt"
# The steering wheel (igorgump's outrun-t598-wheel, DirectInput) is Windows-only too.
rm -f "$STAGE/licenses/LICENSE-outrun-t598-wheel.txt"
grep -aq guest_output_ffx "$SDKLIB/librexruntime.so" || rm -f "$STAGE/licenses/LICENSE-FidelityFX-"*.txt

install -m 755 "$BUILD/outrun" "$RES/"
install -m 644 "$SDKLIB/librexgpu-xenos.so" "$SDKLIB/librexruntime.so" "$SDKLIB/libTracyClient.so" "$RES/"
# The native renderer's shader compiler (DXC, HLSL -> SPIR-V on the player's PC):
# without it the game falls back to the classic renderer.
if [ -f "$BUILD/libdxcompiler.so" ]; then
  install -m 644 "$BUILD/libdxcompiler.so" "$RES/"
else
  echo "note: no libdxcompiler.so in the build: this release has the classic renderer only" >&2
  rm -f "$STAGE/licenses/LICENSE-DXC.txt"
fi
[ -f "$BUILD/native_pipelines.bin" ] && install -m 644 "$BUILD/native_pipelines.bin" "$RES/"
[ -d "$BUILD/hud" ] && cp -r "$BUILD/hud" "$RES/hud"
install -m 644 "$PKG/outrun.toml" "$RES/defaults.toml"
install -m 644 "$ROOT/tools/extract_stfs.py" "$RES/"
# Check for Updates > Update and "OutRun Online Arcade.sh --update" (download, checksum, install);
# version.txt tells it which version this folder holds.
install -m 644 "$ROOT/tools/outrun_update.py" "$RES/"
install -m 644 "$PKG/resources/outrun-icon.png" "$RES/"
printf '%s' "$VERSION" > "$RES/version.txt"

# Only $ORIGIN: the SDK build leaves its own folders in the libraries' search paths.
command -v patchelf >/dev/null 2>&1 || { echo "patchelf not found: install it" >&2; exit 1; }
for f in "$RES/outrun" "$RES"/*.so; do patchelf --set-rpath '$ORIGIN' "$f"; done
strip --strip-unneeded "$RES/outrun" 2>/dev/null || true

# Audit: no game data, no build-machine paths, nothing unexpected.
bad=0
for f in default.xex guest_image.bin; do
  if find "$STAGE" -name "$f" | grep -q .; then echo "AUDIT: $f must never ship" >&2; bad=1; fi
done
if find "$STAGE" -type d -name assets | grep -q .; then echo "AUDIT: an assets folder must never ship" >&2; bad=1; fi
if grep -rlaF -- "$HOME" "$STAGE" >/dev/null 2>&1; then
  echo "AUDIT: the builder's home folder ($HOME) appears in:" >&2; grep -rlaF -- "$HOME" "$STAGE" >&2; bad=1
fi
for f in "$RES/outrun" "$RES"/*.so; do
  rp="$(readelf -d "$f" | sed -n 's/.*\(RPATH\|RUNPATH\).*\[\(.*\)\]/\2/p')"
  [ -z "$rp" ] || [ "$rp" = '$ORIGIN' ] || { echo "AUDIT: $f search path $rp" >&2; bad=1; }
done
if grep -aq guest_output_ffx "$RES/librexruntime.so" && ! ls "$STAGE/licenses/LICENSE-FidelityFX-"*.txt >/dev/null 2>&1; then
  echo "AUDIT: the FidelityFX shaders ship without their licence files" >&2; bad=1
fi
# libmspack and FFmpeg (LGPL 2.1) are inside librexruntime.so: their licences and the note on their source ship.
for n in libmspack FFmpeg; do
  [ -f "$STAGE/licenses/LICENSE-$n-LGPL-2.1.txt" ] || { echo "AUDIT: LICENSE-$n-LGPL-2.1.txt missing" >&2; bad=1; }
  grep -q "^Source: https://github\.com/.*/$n" "$STAGE/licenses/THIRD_PARTY_NOTICES.txt" || { echo "AUDIT: $n source note missing" >&2; bad=1; }
done
# The AI texture upscaler (ncnn with glslang, the PBRify model, stb) is built into the game: its licences ship.
for n in ncnn glslang stb PBRify; do
  [ -f "$STAGE/licenses/LICENSE-$n.txt" ] || { echo "AUDIT: LICENSE-$n.txt missing" >&2; bad=1; }
done
[ "$bad" = 0 ] || { echo "Release audit failed." >&2; exit 1; }

(cd "$OUT/staging-linux" && tar --owner=0 --group=0 -czf "$OUT/$NAME.tar.gz" "OutRun Online Arcade")
echo "TAR:    $OUT/$NAME.tar.gz"
echo "Size:   $(du -sh "$OUT/$NAME.tar.gz" | cut -f1)"
echo "SHA256: $(sha256sum "$OUT/$NAME.tar.gz" | cut -d' ' -f1)"
