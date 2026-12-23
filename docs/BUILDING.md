# Building from Source

## Windows

The port is built from your own `default.xex`, which the ReXGlue code generator translates into C++ (never committed). You'll need Visual Studio 2022 or later with the C++ tools, LLVM/Clang, CMake 3.25+, Ninja and Python 3.

1. `Import Game.bat`: imports your package into `private\assets` (ignored by git).
2. `tools\Setup-Sdk.ps1`: fetches ReXGlue at the pinned commit, applies `patches\`, then builds and installs it to `out\sdk-install`.
3. `tools\Get-NativeRendererDeps.ps1`: fetches Plume and XenosRecomp with their patches.
4. `Build PC Port.bat`: generates the code and builds `outrun.exe`.
5. `Make Release.bat`: builds the release ZIP (`tools\Make-Release.ps1`).

## Linux

See [LINUX.md](LINUX.md), and [LINUX-ARM64.md](LINUX-ARM64.md) for 64-bit ARM.
