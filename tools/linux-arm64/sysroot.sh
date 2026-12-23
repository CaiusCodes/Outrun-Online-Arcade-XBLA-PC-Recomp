#!/bin/bash
# The Ubuntu 24.04 ARM64 root the cross build links against (as root; needs mmdebstrap and ubuntu-keyring).
# Unpacked only: nothing ARM64 is run. (The xcb, drm, expat and zstd libraries are for building Turnip.)
set -e
. "$(dirname "$0")/env.sh"
[ -e "$ARM64_SYSROOT" ] && { echo "$ARM64_SYSROOT is already there"; exit 1; }
mmdebstrap --arch=arm64 --variant=extract --components=main,universe \
  --include=libc6-dev,libstdc++-13-dev,libgcc-13-dev,linux-libc-dev,libgtk-3-dev,libx11-dev,libx11-xcb-dev,libxss-dev,libvulkan-dev,libasound2-dev,libpulse-dev,libpipewire-0.3-dev,libxcursor-dev,libxi-dev,libxrandr-dev,libxkbcommon-dev,libxtst-dev,libudev-dev,libdbus-1-dev,libwayland-dev,libdrm-dev,libzstd-dev,zlib1g-dev,libexpat1-dev,libxshmfence-dev,libxcb-dri3-dev,libxcb-present-dev,libxcb-sync-dev,libxcb-randr0-dev,libxcb-shm0-dev,libxcb-xfixes0-dev,libxcb-keysyms1-dev \
  noble "$ARM64_SYSROOT" http://ports.ubuntu.com/ubuntu-ports
cd "$ARM64_SYSROOT"
for d in bin sbin lib; do [ -e $d ] || ln -s usr/$d $d; done
# Absolute links would point into the PC's own system.
find usr/lib -type l -lname '/*' | while read -r l; do
  t=$(readlink "$l"); [ -e ".$t" ] && ln -sfr ".$t" "$l"
done
echo "== SYSROOT-DONE $ARM64_SYSROOT"
