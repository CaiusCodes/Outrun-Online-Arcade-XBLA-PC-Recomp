# The extra courses imports (setup\portable\Or2Converter.cs, Or2Xbox*.cs, PortableGame.cs, ExtraCoursesForm.cs) with
# made-up stage files and a made-up disc image: no game, Coast 2 Coast or OutRun 2 files needed, about two minutes. The window
# is drawn invisible and never takes the focus. The real files: tools\compare_or2_import.py.
[CmdletBinding()]
param([string]$OutDir,[string]$Pictures)  # -Pictures: also saves the window in each state there
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
if(-not $OutDir){$OutDir=Join-Path $root ('out/extra-courses-tests/'+[Guid]::NewGuid().ToString('N'))}
if((Test-Path -LiteralPath $OutDir) -and (Get-ChildItem -LiteralPath $OutDir -Force|Select-Object -First 1)){throw "$OutDir must be new or empty."}
$test=(New-Item -ItemType Directory -Force -Path $OutDir).FullName
$compiler=Join-Path $env:WINDIR 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
$sources=@('StfsPackage.cs','GameValidation.cs','InstallEngine.cs','SetupForm.cs','SetupPreview.cs','LanConfig.cs','portable/PortableGame.cs','portable/Or2Converter.cs','portable/Or2XboxImage.cs','portable/Or2XboxModel.cs','portable/Or2XboxCourses.cs','portable/ExtraTexts.cs','portable/ExtraCoursesForm.cs','portable/ImportForm.cs','portable/LauncherArt.cs','portable/ExtraCoursesTests.cs')|ForEach-Object{Join-Path $root "setup/$_"}
$sources+=@(Get-ChildItem -LiteralPath (Join-Path $root 'setup/portable/launcher') -File|ForEach-Object{"/resource:$($_.FullName),launcher.$($_.Name)"})  # the launcher's pictures and fonts
& $compiler /nologo /target:exe /platform:x64 /define:OUTRUN_PORTABLE_TESTS /main:Outrun.Setup.ExtraCoursesTests "/out:$test/ExtraCoursesTests.exe" /reference:System.Core.dll /reference:System.Drawing.dll /reference:System.Windows.Forms.dll /reference:System.IO.Compression.dll /reference:System.IO.Compression.FileSystem.dll /reference:System.Web.Extensions.dll @sources
if($LASTEXITCODE -ne 0){throw 'Extra courses tests compilation failed.'}
if($Pictures){$env:OUTRUN_WINDOW_PICTURES=(New-Item -ItemType Directory -Force -Path $Pictures).FullName}
try{& "$test/ExtraCoursesTests.exe" "$test/data"}finally{$env:OUTRUN_WINDOW_PICTURES=$null}
if($LASTEXITCODE -ne 0){throw "Extra courses checks failed; evidence $test"}
Write-Output "Evidence: $test"
