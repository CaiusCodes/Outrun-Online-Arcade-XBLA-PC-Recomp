# Release ZIP for OutRun Online Arcade PC (portable layout, no game files).
#
#   powershell -ExecutionPolicy Bypass -File tools\Make-Release.ps1 [-BuildDir out\build\win-amd64-release]
#       [-RuntimeDir <folder with the tested rexruntime.dll, rexgpu-xenos.dll, TracyClient.dll>] [-OutDir out\release]
#       [-AllowUntestedRuntime]
#
# Takes outrun.exe, native_pipelines.bin, hud\ and DXC from the build folder,
# the runtime DLLs from -RuntimeDir (default: out\release-runtime-0.9.3c, the
# 0.9 cohort - rexruntime.dll with xma_start_latency_us, the 0.9.0 GPU plugin and
# Tracy - rebuilt for the x86-64-v2 CPU baseline by tools\Build-RuntimeV2.py, issue #4,
# with rexruntime.dll relinked for the issue #15 stereo downmix by
# tools\Build-StereoDownmixRuntime.py),
# refuses other runtime DLLs unless -AllowUntestedRuntime, compiles the
# launcher from setup\ with the .NET Framework compiler, neutralises any
# build-machine paths left in the binaries (tools\Scrub-BuildPaths.py), refuses
# to package game files, settings, saves or user paths, and writes
# <OutDir>\Outrun-Online-Arcade-XBLA-PC-Recomp-v<VERSION>.zip (the name Check for
# Updates looks for) with its .sha256.
param(
  [string]$BuildDir = 'out\build\win-amd64-release',
  [string]$RuntimeDir = 'out\release-runtime-0.9.3c',
  [string]$OutDir = 'out\release',
  [switch]$AllowUntestedRuntime
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$version = (Get-Content -Raw (Join-Path $root 'VERSION')).Trim()
$build = (Resolve-Path $BuildDir).Path
$runtime = if ($RuntimeDir) { (Resolve-Path $RuntimeDir).Path } else { $build }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$out = (Resolve-Path $OutDir).Path
$stage = Join-Path $out 'OutRun Online Arcade'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
$res = Join-Path $stage 'resources'
New-Item -ItemType Directory -Path $res | Out-Null

# Game program, native renderer pieces and HUD art from the build.
foreach ($n in 'outrun.exe', 'native_pipelines.bin', 'dxcompiler.dll', 'dxil.dll') { Copy-Item (Join-Path $build $n) $res }
Copy-Item (Join-Path $build 'hud') (Join-Path $res 'hud') -Recurse
foreach ($n in 'rexruntime.dll', 'rexgpu-xenos.dll', 'TracyClient.dll') { Copy-Item (Join-Path $runtime $n) $res }
$exeVersion = (Get-Item (Join-Path $res 'outrun.exe')).VersionInfo.ProductVersion
if (-not $exeVersion.StartsWith($version)) { throw "outrun.exe is version $exeVersion, VERSION says $version" }
Copy-Item (Join-Path $root 'packaging\outrun.toml') (Join-Path $res 'defaults.toml')
Copy-Item (Join-Path $root 'packaging\resources\outrun.ico') $res
Copy-Item (Join-Path $root 'packaging\PORTABLE-README.txt') (Join-Path $stage 'README.txt')
Copy-Item (Join-Path $root 'packaging\licenses') $stage -Recurse
# RecompLauncher setup and settings (docs/RECOMPLAUNCHER.md), next to the launcher.
Copy-Item (Join-Path $root 'packaging\recomplauncher.json') $stage

# Launcher (importer, setup and updater). Its version (setup/AssemblyInfo.cs) follows VERSION: 0.9.4 -> 0.9.4.0,
# a letter as the fourth part (0.9.3c -> 0.9.3.3); the updater reads outrun.exe's version, not this one.
if ($version -notmatch '^(\d+)\.(\d+)\.(\d+)([a-z]?)$') { throw "VERSION $version is not like 0.9.4 or 0.9.3c" }
$assemblyVersion = '{0}.{1}.{2}.{3}' -f $Matches[1], $Matches[2], $Matches[3], $(if ($Matches[4]) { [int][char]$Matches[4] - 96 } else { 0 })
$assemblyInfo = Get-Content -Raw (Join-Path $root 'setup\AssemblyInfo.cs')
if ($assemblyInfo -notmatch "AssemblyVersion\(""$([regex]::Escape($assemblyVersion))""\)" -or
    $assemblyInfo -notmatch "AssemblyFileVersion\(""$([regex]::Escape($assemblyVersion))""\)") {
  throw "setup\AssemblyInfo.cs must say $assemblyVersion for VERSION $version"
}
$compiler = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$sources = @('StfsPackage.cs', 'GameValidation.cs', 'InstallEngine.cs', 'SetupForm.cs', 'SetupPreview.cs', 'AssemblyInfo.cs',
  'portable/PortableGame.cs', 'portable/Or2Converter.cs', 'portable/Or2XboxImage.cs', 'portable/Or2XboxModel.cs', 'portable/Or2XboxCourses.cs', 'portable/ExtraTexts.cs', 'portable/ExtraCoursesForm.cs', 'portable/ImportForm.cs', 'portable/LauncherArt.cs', 'portable/Updater.cs', 'portable/Program.cs') |
  ForEach-Object { Join-Path $root "setup/$_" }
$sources+=@(Get-ChildItem -LiteralPath (Join-Path $root 'setup/portable/launcher') -File|ForEach-Object{"/resource:$($_.FullName),launcher.$($_.Name)"})  # the launcher's pictures and fonts
$icon = Join-Path $root 'packaging\resources\outrun.ico'
$launcher = Join-Path $stage 'OutRun Online Arcade.exe'
& $compiler /nologo /target:winexe /platform:x64 /optimize+ /debug- /main:Outrun.Portable.Program "/out:$launcher" "/win32icon:$icon" `
  "/win32manifest:$root\setup\app.manifest" /reference:System.Core.dll /reference:System.Drawing.dll /reference:System.Windows.Forms.dll `
  /reference:System.IO.Compression.dll /reference:System.IO.Compression.FileSystem.dll /reference:System.Web.Extensions.dll `
  /reference:System.Net.Http.dll @sources
if ($LASTEXITCODE -ne 0) { throw 'launcher compile failed' }

# No build-machine folders in the binaries.
$binaries = Get-ChildItem $stage -Recurse -File -Include *.exe, *.dll | ForEach-Object { $_.FullName }
& python -I (Join-Path $root 'tools\Scrub-BuildPaths.py') @binaries
if ($LASTEXITCODE -ne 0) { throw 'a build path is left in a binary' }
# No IP addresses in the runtime's multiplayer log lines (players post their logs).
& python -I (Join-Path $root 'tools\Redact-NetplayLog.py') (Join-Path $res 'rexruntime.dll')
if ($LASTEXITCODE -ne 0) { throw 'netplay log strings not found in rexruntime.dll' }
# The tested runtime cohort, as staged (scrubbed and redacted): the 0.9 cohort
# rebuilt at -march=x86-64-v2 with the stereo downmix rexruntime (0.9.3c:
# out\release-runtime-0.9.3c, unscrubbed rexruntime 4D168980..., rexgpu-xenos
# E2881069..., Tracy B7079BB0...). 0.9.1-0.9.3b shipped rexruntime D40A8F36...
# (unscrubbed B665A892..., out\release-runtime-0.9-v2). The x86-64-v3 0.9
# pins were 5A5C5B01... / CF859704... / 801A0E4D....
$runtimePins = [ordered]@{
  'rexruntime.dll'   = '3E9F7B1AA56EC80F712F66D94482C2E5D90BD2D483359F1981AFC372C5A786E3'
  'rexgpu-xenos.dll' = '1BBCA730190E7EAD8E66E96413D057AC895A79D80963951EC8BA3B22ECFE85C8'
  'TracyClient.dll'  = 'B7079BB0D84ED311B8503F1AC2CBDA59FF96AE026223E5C83B0A899A09CB28EB' }
foreach ($n in $runtimePins.Keys) {
  $h = (Get-FileHash (Join-Path $res $n)).Hash
  if ($h -ne $runtimePins[$n] -and -not $AllowUntestedRuntime) { throw "$n is not the tested runtime ($h)" }
}
if (-not (Test-Path (Join-Path $stage 'licenses\LICENSE-darkuni-outrun-arcade-recomp.txt'))) { throw 'darkuni MIT licence missing' }
# libmspack and FFmpeg (LGPL 2.1) are inside rexruntime.dll: their licences and the note on their source ship.
foreach ($n in 'libmspack', 'FFmpeg') {
  if (-not (Test-Path (Join-Path $stage "licenses\LICENSE-$n-LGPL-2.1.txt"))) { throw "$n licence missing" }
  if (-not (Select-String -Path (Join-Path $stage 'licenses\THIRD_PARTY_NOTICES.txt') -Pattern "^Source: https://github\.com/.*/$n" -Quiet)) { throw "$n source note missing" }
}
# The AI texture upscaler (ncnn with glslang, the PBRify model, stb) is built into outrun.exe: its licences ship.
# The steering wheel code (Windows) is a port of igorgump's outrun-t598-wheel (The Unlicense): its credit ships.
if (-not (Test-Path (Join-Path $stage 'licenses\LICENSE-outrun-t598-wheel.txt'))) { throw 'wheel credit (igorgump) missing' }
# The launcher's two fonts (SIL Open Font License) are inside the launcher.
foreach ($n in 'ncnn', 'glslang', 'stb', 'PBRify', 'Kanit', 'Exo2') {
  if (-not (Test-Path (Join-Path $stage "licenses\LICENSE-$n.txt"))) { throw "$n licence missing" }
}

$hashes = [ordered]@{}
foreach ($n in 'outrun.exe', 'rexruntime.dll', 'rexgpu-xenos.dll', 'TracyClient.dll', 'dxcompiler.dll', 'dxil.dll', 'native_pipelines.bin') {
  $hashes[$n] = (Get-FileHash (Join-Path $res $n)).Hash
}
$manifest = [ordered]@{ schema = 1; product = 'OutRun Online Arcade'; version = $version; layout = 'portable-resources';
  titleId = '58410968'; supportedRevision = '0.0.1.5'; supportedXexSha256 = '1E97C08AF72DD19F674A03DA1B7DC15C8825EC2283F985D71DCC92B97B6775F0';
  originalContentIncluded = $false; runtimeFiles = $hashes }
$manifest | ConvertTo-Json -Depth 5 | Set-Content (Join-Path $res 'release-manifest.json') -Encoding UTF8

# Audit: no game files, player data or personal paths.
$files = @(Get-ChildItem $stage -Recurse -File | ForEach-Object { $_.FullName.Substring($stage.Length + 1).Replace('\', '/') }) | Sort-Object
$bad = $files | Where-Object { $_ -match '(?i)assets/|userdata|\.xex$|cache/|logs/|outrun\.toml$|resources/extra/|or2-manifest|pc-settings|multiplayer-settings|import-manifest|\.pdb$' }
if ($bad) { throw "forbidden in release: $bad" }
foreach ($f in $files) {
  $bytes = [IO.File]::ReadAllBytes((Join-Path $stage $f))
  $text = [Text.Encoding]::GetEncoding(28591).GetString($bytes)
  if ($text -match '(?i)[a-z]:[\\/]Users[\\/]|OneDrive') { throw "user path in $f" }
}
$sums = foreach ($n in $files) { (Get-FileHash (Join-Path $stage $n)).Hash + '  ' + $n }
[IO.File]::WriteAllLines((Join-Path $res 'SHA256SUMS.txt'), $sums, [Text.UTF8Encoding]::new($false))

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = Join-Path $out "Outrun-Online-Arcade-XBLA-PC-Recomp-v$version.zip"
if (Test-Path $zip) { Remove-Item $zip }
$a = [IO.Compression.ZipFile]::Open($zip, 'Create')
try {
  foreach ($n in ($files + 'resources/SHA256SUMS.txt')) {
    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($a, (Join-Path $stage $n), 'OutRun Online Arcade/' + $n, 'Optimal') | Out-Null
  }
} finally { $a.Dispose() }
$h = (Get-FileHash $zip).Hash
"$h  $(Split-Path $zip -Leaf)" | Set-Content "$zip.sha256" -Encoding ascii
"ZIP: $zip"
"SHA256: $h"
"Size MB: {0:N1}" -f ((Get-Item $zip).Length / 1MB)
