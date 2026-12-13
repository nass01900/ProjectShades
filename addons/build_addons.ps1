# Builds the Kerosene-format addons ShadesMenu hosts (World > Addons) and deploys them to scripts\ShadesAddons.
# Heavy Weight is GPL-3.0 and is built from its unchanged upstream source into its own DLL; ShadesMenu only loads it.
param([string]$OutDir = "")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$menu = Split-Path -Parent $root
if (-not $OutDir) {
    $OutDir = if ($env:SHVI_SCRIPTS_DIR) { $env:SHVI_SCRIPTS_DIR } else { Join-Path $menu "..\ScriptHookVI_v1.0_Public_Release\scripts" }
}
$sdk = Join-Path $menu "third_party\kerosene_sdk"
$build = Join-Path $menu "build\addons"
New-Item -ItemType Directory -Force -Path $build | Out-Null
$vsInst = "C:\Program Files (x86)\Microsoft Visual Studio\Installer"
$vswhere = Join-Path $vsInst "vswhere.exe"
if (-not (Test-Path $vswhere)) { throw "vswhere.exe not found; install VS 2022 Build Tools." }
$env:PATH = "$vsInst;$env:PATH"
$vcvars = Join-Path ((& $vswhere -latest -products * -property installationPath).Trim()) "VC\Auxiliary\Build\vcvars64.bat"

$src = Join-Path $root "heavy-weight"
$lib = Join-Path $build "ScriptHookVI_natives.lib"
$dll = Join-Path $build "HeavyWeight.dll"
$cmd = "`"$vcvars`" >nul && lib.exe /nologo /def:`"$src\ScriptHookVI_natives.def`" /machine:x64 /out:`"$lib`" >nul && " +
       "cl.exe /nologo /std:c++17 /O2 /EHsc /MT /LD /utf-8 /W3 /D_CRT_SECURE_NO_WARNINGS /I`"$sdk`" /I`"$sdk\vicehook`" " +
       "`"$src\heavy_weight.cpp`" `"$src\shades_shim.cpp`" /Fo`"$build\\`" /Fe`"$dll`" /link /NOLOGO /MAP:`"$build\HeavyWeight.map`" `"$lib`" user32.lib"
cmd.exe /c $cmd
if ($LASTEXITCODE -ne 0) { throw "Heavy Weight build failed with exit code $LASTEXITCODE" }

$dst = Join-Path $OutDir "ShadesAddons"
$data = Join-Path $dst "heavy-weight"
New-Item -ItemType Directory -Force -Path $data | Out-Null
try { Copy-Item $dll (Join-Path $dst "HeavyWeight.dll") -Force -ErrorAction Stop }
catch { Write-Host "NOTE: HeavyWeight.dll is in use (game running). The new build is at $dll" -ForegroundColor Yellow }
# Settings: never over a file the user may have edited
Get-ChildItem (Join-Path $src "settings") -File | ForEach-Object {
    $d = Join-Path $data $_.Name
    if (-not (Test-Path $d)) { Copy-Item $_.FullName $d }
}
foreach ($f in "LICENSE", "LICENCES.txt", "CREDITS.txt", "README.md", "heavy_weight.cpp", "heavy_weight.upstream-0.25.0.cpp.txt") { Copy-Item (Join-Path $src $f) (Join-Path $data $f) -Force }
Write-Host "Heavy Weight deployed to $dst" -ForegroundColor Green
