param(
    [string]$Version = "v2.6.0",
    [string]$ScriptHookDir = "",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $ScriptHookDir) {
    $ScriptHookDir = Join-Path $root "..\ScriptHookVI_v1.0_Public_Release"
}
if (-not (Test-Path $ScriptHookDir)) {
    throw "ScriptHookVI directory not found at $ScriptHookDir (pass -ScriptHookDir)."
}

if (-not $SkipBuild) {
    & (Join-Path $root "build.ps1")
}

$asiSrc = Join-Path $root "build\ShadesMenu.asi"
if (-not (Test-Path $asiSrc)) {
    throw "ShadesMenu.asi not found at $asiSrc — run without -SkipBuild first."
}

$releaseDir = Join-Path $root "release"
$stageDir   = Join-Path $releaseDir "stage_ShadesMenu_$Version"
$zipPath    = Join-Path $releaseDir "ShadesMenu-$Version.zip"

if (Test-Path $stageDir) { Remove-Item $stageDir -Recurse -Force }
if (Test-Path $zipPath)  { Remove-Item $zipPath -Force }

$scriptsStage = Join-Path $stageDir "scripts"
$dataStage    = Join-Path $scriptsStage "ShadesData"
$macrosStage  = Join-Path $scriptsStage "ShadesScripts"
New-Item -ItemType Directory -Force -Path $scriptsStage, $dataStage, $macrosStage | Out-Null

# 1. ScriptHookVI runtime + MIT License
foreach ($f in @("ScriptHookVI.dll", "dinput8.dll", "xinput1_4.dll", "ScriptHookVI_Injector.exe")) {
    $src = Join-Path $ScriptHookDir $f
    if (-not (Test-Path $src)) { throw "Missing required ScriptHookVI runtime file: $src" }
    Copy-Item $src -Destination (Join-Path $stageDir $f) -Force
}
$shviLic = Join-Path $ScriptHookDir "LICENSE"
if (Test-Path $shviLic) {
    Copy-Item $shviLic -Destination (Join-Path $stageDir "LICENSE-ScriptHookVI.txt") -Force
}

# 2. ShadesMenu.asi + External Catalog + ShadesData .spack packs + Sample Macros
Copy-Item $asiSrc -Destination (Join-Path $scriptsStage "ShadesMenu.asi") -Force

$catalogSrc = Join-Path $ScriptHookDir "scripts\ShadesCatalog.json"
if (Test-Path $catalogSrc) {
    Copy-Item $catalogSrc -Destination (Join-Path $scriptsStage "ShadesCatalog.json") -Force
} else {
    Write-Warning "ShadesCatalog.json not found at $catalogSrc"
}

$dataSrc = Join-Path $ScriptHookDir "scripts\ShadesData"
if (Test-Path $dataSrc) {
    Get-ChildItem $dataSrc -Filter "*.spack" | Copy-Item -Destination $dataStage -Force
} else {
    Write-Warning "ShadesData directory not found at $dataSrc"
}

$macrosSrc = Join-Path $ScriptHookDir "scripts\ShadesScripts"
if (Test-Path $macrosSrc) {
    Get-ChildItem $macrosSrc -Filter "*.ms" | Copy-Item -Destination $macrosStage -Force
}

# Sample Lua scripts come from the repo (the deployed folder may hold the user's own scripts)
$luaStage = Join-Path $macrosStage "lua"
New-Item -ItemType Directory -Force -Path $luaStage | Out-Null
Get-ChildItem (Join-Path $root "samples\lua") -Filter "*.lua" -ErrorAction SilentlyContinue | Copy-Item -Destination $luaStage -Force

# Empty Hash Check Override list (comment header only); the menu also writes it on first start if missing
$configStage = Join-Path $scriptsStage "config"
New-Item -ItemType Directory -Force -Path $configStage | Out-Null
Copy-Item (Join-Path $root "samples\config\hash_overrides.txt") -Destination $configStage -Force -ErrorAction SilentlyContinue

# ShadesData text lists (locations, peds, vehicles, weapons, scenarios) and their licence notes come from the repo
Get-ChildItem (Join-Path $root "samples\ShadesData") -File -ErrorAction SilentlyContinue | Copy-Item -Destination $dataStage -Force

# Hosted addon: Heavy Weight (GPL-3.0). Its DLL comes from the addon build; its licence files, source and stock
# settings come from the repo, never from the deployed folder (that one holds the user's own state and settings).
$hwDll = Join-Path $root "build\addons\HeavyWeight.dll"
if (Test-Path $hwDll) {
    $addonStage = Join-Path $scriptsStage "ShadesAddons"
    $hwStage    = Join-Path $addonStage "heavy-weight"
    New-Item -ItemType Directory -Force -Path $hwStage | Out-Null
    Copy-Item $hwDll -Destination (Join-Path $addonStage "HeavyWeight.dll") -Force
    $hwSrc = Join-Path $root "addons\heavy-weight"
    Get-ChildItem (Join-Path $hwSrc "settings") -File | Copy-Item -Destination $hwStage -Force
    foreach ($f in "LICENSE", "LICENCES.txt", "CREDITS.txt", "README.md", "heavy_weight.cpp", "heavy_weight.upstream-0.25.0.cpp.txt", "shades_shim.cpp") {
        Copy-Item (Join-Path $hwSrc $f) -Destination $hwStage -Force
    }
} else {
    Write-Warning "HeavyWeight.dll not found at $hwDll (run addons\build_addons.ps1); the zip will not include the addon."
}

# ShadesMenu's own licence and the third-party notices
foreach ($f in "LICENSE", "THIRD_PARTY_NOTICES.md") {
    $p = Join-Path $root $f
    if (Test-Path $p) { Copy-Item $p -Destination (Join-Path $stageDir ("ShadesMenu-" + $f)) -Force }
}

# 3. Clean consumer INSTALL.txt
@"
====================================================================
  SHADES MENU $Version — QUICK INSTALL & CONTROLS
====================================================================

INSTALL (3 STEPS):
  1. Extract ALL files & folders from this ZIP into your game folder
     (or your ScriptHookVI launcher folder) keeping the scripts\ folder intact.
  2. Launch the game normally (or run ScriptHookVI_Injector.exe).
  3. Press F4 or Insert (or RB + D-Pad Left on controller) to open ShadesMenu!

INCLUDED:
  - ScriptHookVI v1.0 runtime (MIT License, see LICENSE-ScriptHookVI.txt)
  - scripts\ShadesMenu.asi          (Compiled ShadesMenu plugin)
  - scripts\ShadesCatalog.json      (Peds, Vehicles, Weapons, Wardrobe, Tattoos, Missions)
  - scripts\ShadesData\*.spack      (26k+ Objects, 1,357 MLOs, 4,564 Timecycles, Attachments)
  - scripts\ShadesScripts\*.ms      (Sample macros: tactical_starter.ms, vice_city_flood.ms)
  - scripts\ShadesScripts\lua\*.lua (Sample Lua script: hello.lua - World > Lua Scripts)
  - scripts\ShadesData\*.txt        (Teleport locations and model name lists; add your own lines)
  - scripts\ShadesAddons\           (Heavy Weight addon, GPL-3.0, source and licence beside it)

LICENCE:
  ShadesMenu is free for noncommercial use (PolyForm Noncommercial 1.0.0, see ShadesMenu-LICENSE).
  It may not be sold or bundled into anything paid. Third-party parts: ShadesMenu-THIRD_PARTY_NOTICES.md.

CONTROLS:
  Open / Close Menu  : F4 / Insert  |  Controller: RB + D-Pad Left
  Navigate           : Arrow Keys / Mouse / Scroll  |  D-Pad
  Switch Tabs        : Q / E  |  LB / RB
  Select / Back      : Enter / Backspace (or Esc)  |  A / B (Cross / Circle)
  Global Search      : / or Ctrl+F
  Bookmark / Keybind : F2 (Star) / F3 (Bind Hotkey)
  Panic Reset        : Settings -> Panic Reset All Mods
"@ | Set-Content (Join-Path $stageDir "INSTALL.txt") -Encoding UTF8

$changelog = Join-Path $root "CHANGELOG.md"
if (Test-Path $changelog) { Copy-Item $changelog -Destination (Join-Path $stageDir "CHANGELOG.md") -Force }

# 4. Compress into single consumer ZIP (using .NET ZipFile — fast & works in headless/CI shells)
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory(
    $stageDir,
    $zipPath,
    [System.IO.Compression.CompressionLevel]::Optimal,
    $false
)
Remove-Item $stageDir -Recurse -Force

$fi = Get-Item $zipPath
Write-Host ("Packaged consumer release: {0} ({1:N2} MB)" -f $fi.FullName, ($fi.Length / 1MB)) -ForegroundColor Green
