# Sourced by the scripts here. OUTRUN_ROOT holds rexglue-sdk, game, sdk-arm64 and dxc (as in docs/LINUX.md).
ROOT=${OUTRUN_ROOT:-$HOME/outrun}
GAME=${GAME:-$ROOT/game}
export ARM64_SYSROOT=${ARM64_SYSROOT:-/opt/arm64}
# The CPU, for toolchain.cmake and for the flags the scripts pass themselves.
export ARM64_FLAGS=${ARM64_FLAGS:-"-march=armv8.2-a+crypto+fp16+dotprod -mtune=cortex-a76"}
TOOLCHAIN=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/toolchain.cmake
# pkg-config must see the ARM64 root's libraries only.
arm64_pkg_config() {
  export PKG_CONFIG_LIBDIR=$ARM64_SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig:$ARM64_SYSROOT/usr/share/pkgconfig
  export PKG_CONFIG_SYSROOT_DIR=$ARM64_SYSROOT
}
