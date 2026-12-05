# Builds outrun.exe for the x86-64-v2 CPU baseline (GitHub issue #4).
#
#   powershell -ExecutionPolicy Bypass -File tools\Build-PortV2.ps1 -RuntimeDir <tools\Build-RuntimeV2.py output>
#       [-Prefix out\cpu-v2-20261203\sdk-app-v2] [-BuildDir out\build\cpu-v2-20261203] [-Jobs 12]
#
# The game's own code has no -march (x86-64 + SSE4.1 for the recompiled code), but
# it links static SDK libraries (SDL3, fmt, spdlog, volk, SPIRV-Tools) that were
# compiled with -march=x86-64-v3. This makes an SDK prefix that is
# out\sdk-frame-pacing-install (the prefix release-0.9 builds against: same headers,
# CMake files and app sources) with every library and runtime DLL swapped for its
# x86-64-v2 rebuild from -RuntimeDir, then configures and builds a NEW build folder
# with release-0.9's cache options. Never touches existing prefixes or build folders.
param(
  [Parameter(Mandatory)][string]$RuntimeDir,
  [string]$Prefix = 'out\cpu-v2-20261203\sdk-app-v2',
  [string]$BuildDir = 'out\build\cpu-v2-20261203',
  [int]$Jobs = 12
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
# The worktree keeps the project's out\ folder two levels up.
$project = if (Test-Path (Join-Path $root 'out\sdk-frame-pacing-install')) { $root } else { Split-Path -Parent (Split-Path -Parent $root) }
function Resolve-Out([string]$p) { if ([IO.Path]::IsPathRooted($p)) { $p } else { Join-Path $project $p } }
$RuntimeDir = Resolve-Out $RuntimeDir; $Prefix = Resolve-Out $Prefix; $BuildDir = Resolve-Out $BuildDir
$base = Join-Path $project 'out\sdk-frame-pacing-install'
foreach ($n in 'rexruntime.dll', 'rexgpu-xenos.dll', 'TracyClient.dll', 'rexruntime.lib', 'rexgpu-xenos.lib', 'TracyClient.lib') {
  if (-not (Test-Path (Join-Path $RuntimeDir $n))) { throw "$RuntimeDir has no $n" }
}
if (Test-Path $Prefix) { throw "$Prefix exists already; use a new folder" }
if (Test-Path $BuildDir) { throw "$BuildDir exists already; use a new folder" }

# 1. Prefix: the release prefix with the v2 libraries and DLLs.
& robocopy $base $Prefix /E /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw 'copying the SDK prefix failed' }
$swapped = @()
foreach ($lib in Get-ChildItem (Join-Path $RuntimeDir 'lib') -Filter *.lib) {
  $target = Join-Path $Prefix "lib\$($lib.Name)"
  if (Test-Path $target) { Copy-Item $lib.FullName $target -Force; $swapped += "lib\$($lib.Name)" }
}
foreach ($n in 'rexruntime.lib', 'rexgpu-xenos.lib', 'TracyClient.lib') {
  Copy-Item (Join-Path $RuntimeDir $n) (Join-Path $Prefix "lib\$n") -Force; $swapped += "lib\$n"
}
foreach ($n in 'rexruntime.dll', 'rexgpu-xenos.dll', 'TracyClient.dll') {
  Copy-Item (Join-Path $RuntimeDir $n) (Join-Path $Prefix "bin\$n") -Force; $swapped += "bin\$n"
}
# Libraries the prefix has but the game does not link stay as they were; list them.
$kept = Get-ChildItem (Join-Path $Prefix 'lib') -Filter *.lib | Where-Object { $swapped -notcontains "lib\$($_.Name)" } | ForEach-Object Name
"swapped for x86-64-v2: $($swapped -join ', ')"
"left as copied (not linked into outrun.exe): $($kept -join ', ')"

# 2. New build folder, release-0.9's options (out\build\player-logging-20261108).
$prefixCmake = $Prefix.Replace('\', '/')
& cmake -S $root -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang `
  '-DCMAKE_CXX_COMPILER=C:/Program Files/LLVM/bin/clang++.exe' "-DOUTRUN_SDK_PREFIX=$prefixCmake" `
  -DOUTRUN_SPATIAL_FILTERS=ON -DOUTRUN_NATIVE_RENDERER=ON `
  "-DOUTRUN_PLUME_DIR=$((Join-Path $project 'out\dependencies\plume').Replace('\', '/'))" `
  "-DOUTRUN_XENOSRECOMP_DIR=$((Join-Path $project 'out\dependencies\XenosRecomp').Replace('\', '/'))"
if ($LASTEXITCODE -ne 0) { throw 'configure failed' }
& cmake --build $BuildDir --target outrun --parallel $Jobs
if ($LASTEXITCODE -ne 0) { throw 'build failed' }
# The post-build step copies the prefix's DLLs; check they are the v2 ones.
foreach ($n in 'rexruntime.dll', 'rexgpu-xenos.dll', 'TracyClient.dll') {
  $a = (Get-FileHash (Join-Path $BuildDir $n)).Hash; $b = (Get-FileHash (Join-Path $RuntimeDir $n)).Hash
  if ($a -ne $b) { throw "$n next to outrun.exe is not the v2 one" }
}
"outrun.exe: $((Get-FileHash (Join-Path $BuildDir 'outrun.exe')).Hash)"
