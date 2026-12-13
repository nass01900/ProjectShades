param(
    [switch]$DebugBuild,
    [string]$SdkDir = "",
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $SdkDir) {
    $SdkDir = if ($env:SHVI_SDK_DIR) { $env:SHVI_SDK_DIR } else { Join-Path $root "..\ScriptHookVI_v1.0_Public_Release\sdk" }
}
if (-not $OutDir) {
    $OutDir = if ($env:SHVI_SCRIPTS_DIR) { $env:SHVI_SCRIPTS_DIR } else { Join-Path $root "..\ScriptHookVI_v1.0_Public_Release\scripts" }
}
$sdkDir = $SdkDir
$outDir = $OutDir
$buildDir = Join-Path $root "build"

New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw "vswhere.exe not found; install VS 2022 Build Tools." }
$vsPath = (& $vswhere -latest -products * -property installationPath).Trim()
$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found at $vcvars" }

# Keep log action names in sync with the ActionId enum (committed .inc is used if Python is missing)
$py = Get-Command python -ErrorAction SilentlyContinue
if ($py) {
    & $py.Source (Join-Path $root "tools\gen_action_names.py")
    if ($LASTEXITCODE -ne 0) { throw "gen_action_names.py failed" }
}

$sources = Get-ChildItem -Path (Join-Path $root "src") -Recurse -Filter "*.cpp" |
    Sort-Object FullName |
    ForEach-Object { "`"$($_.FullName)`"" }

# /Z7 = debug info stored in each .obj (no mspdbsrv.exe helper process, which antivirus can block and hang cl.exe)
$optFlag = if ($DebugBuild) { "/Od /Z7 /D_DEBUG" } else { "/O2 /Z7 /DNDEBUG" }
$stagedAsi = Join-Path $buildDir "ShadesMenu.asi"
$outAsi = Join-Path $outDir "ShadesMenu.asi"
$libPath = Join-Path $sdkDir "ScriptHookVI.lib"

# Lua 5.4 runtime (third_party\lua, MIT): compiled as plain C (setjmp/longjmp errors) into build\lua\lua54.lib.
# Rebuilt only when a Lua source/header is newer than the library or the optimisation flags changed.
$luaSrcDir = Join-Path $root "third_party\lua\src"
$luaObjDir = Join-Path $buildDir "lua"
$luaLib    = Join-Path $luaObjDir "lua54.lib"
$luaStamp  = Join-Path $luaObjDir "flags.txt"
if (-not (Test-Path (Join-Path $luaSrcDir "lua.h"))) { throw "Lua sources missing: $luaSrcDir" }
New-Item -ItemType Directory -Force -Path $luaObjDir | Out-Null
$luaNewest = (Get-ChildItem -Path $luaSrcDir -File | Measure-Object -Property LastWriteTimeUtc -Maximum).Maximum
$luaStale = (-not (Test-Path $luaLib)) -or ((Get-Item $luaLib).LastWriteTimeUtc -lt $luaNewest) -or
            (-not (Test-Path $luaStamp)) -or ((Get-Content $luaStamp -Raw).Trim() -ne $optFlag)
if ($luaStale) {
    Write-Host "Building Lua 5.4 runtime..." -ForegroundColor Cyan
    Get-ChildItem -Path $luaObjDir -Filter "*.obj" | Remove-Item -Force
    $luaCmd = "`"$vcvars`" >nul && cl.exe /nologo /c /TC /W3 /MD $optFlag /D_CRT_SECURE_NO_WARNINGS /Fo`"$luaObjDir\\`" `"$luaSrcDir\*.c`" && lib.exe /nologo /OUT:`"$luaLib`" `"$luaObjDir\*.obj`""
    cmd.exe /c $luaCmd
    if ($LASTEXITCODE -ne 0) { throw "Lua compilation failed with exit code $LASTEXITCODE" }
    Set-Content -Path $luaStamp -Value $optFlag -Encoding ascii
}

$cmd = "`"$vcvars`" >nul && cl.exe /nologo /MP /std:c++20 /utf-8 /EHa /W3 /MD /LD $optFlag /I`"$sdkDir`" /I`"$(Join-Path $root 'src')`" /I`"$luaSrcDir`" /Fo`"$buildDir\\`" /Fe`"$stagedAsi`" $($sources -join ' ') `"$libPath`" `"$luaLib`" user32.lib winmm.lib /link /DEBUG /OPT:REF /OPT:ICF /PDB:`"$buildDir\ShadesMenu.pdb`" /MAP:`"$buildDir\ShadesMenu.map`""

Write-Host "Building ShadesMenu.asi (x64)..." -ForegroundColor Cyan
cmd.exe /c $cmd
if ($LASTEXITCODE -ne 0) {
    throw "Compilation failed with exit code $LASTEXITCODE"
}

$fi = Get-Item $stagedAsi
Write-Host ("Compiled & linked: {0} ({1:N0} bytes)" -f $fi.FullName, $fi.Length) -ForegroundColor Green

try {
    Copy-Item -Path $stagedAsi -Destination $outAsi -Force -ErrorAction Stop
    Write-Host ("Deployed to scripts: {0}" -f $outAsi) -ForegroundColor Green
} catch {
    # The running game locks the loaded .asi, but Windows still allows renaming it. Move it aside
    # (".asi.old" is not loaded by ScriptHookVI) and drop the new build in place, so an in-game
    # "Reload ASI Plugins" picks it up without restarting the game.
    try {
        $oldAsi = "$outAsi.old"
        if (Test-Path $oldAsi) { Remove-Item $oldAsi -Force -ErrorAction SilentlyContinue }
        Rename-Item -Path $outAsi -NewName ([System.IO.Path]::GetFileName($oldAsi)) -ErrorAction Stop
        Copy-Item -Path $stagedAsi -Destination $outAsi -Force -ErrorAction Stop
        Write-Host ("Deployed to scripts (game running: use Settings -> Reload ASI Plugins in game): {0}" -f $outAsi) -ForegroundColor Green
    } catch {
        Write-Host ("NOTE: {0} is currently locked by a running process (e.g., the game). Fresh binary is ready at {1} — unload/close the game and re-run build.ps1 or copy it over." -f $outAsi, $stagedAsi) -ForegroundColor Yellow
    }
}

$catalogDst = Join-Path $outDir "ShadesCatalog.json"
$catalogSrc = Join-Path $root "..\Contentfolder\Menyoo-DX12-v3.1.0-Windows-x64\config\names.json"
if ((-not (Test-Path $catalogDst)) -and (Test-Path $catalogSrc)) {
    Copy-Item -Path $catalogSrc -Destination $catalogDst -Force
    Write-Host ("Deployed external catalog: {0}" -f $catalogDst) -ForegroundColor Green
}

# ShadesData lists: copied when missing or when the shipped copy is newer
$dataDst = Join-Path $outDir "ShadesData"
New-Item -ItemType Directory -Force -Path $dataDst | Out-Null
Get-ChildItem -Path (Join-Path $root "samples\ShadesData") -File -ErrorAction SilentlyContinue | ForEach-Object {
    $dst = Join-Path $dataDst $_.Name
    if ((-not (Test-Path $dst)) -or ((Get-Item $dst).LastWriteTime -lt $_.LastWriteTime)) {
        Copy-Item -Path $_.FullName -Destination $dst -Force
        Write-Host ("Deployed data list: {0}" -f $dst) -ForegroundColor Green
    }
}

# Sample Lua scripts: copied once, never over a file of the same name (user edits are kept)
$luaScriptsDst = Join-Path $outDir "ShadesScripts\lua"
New-Item -ItemType Directory -Force -Path $luaScriptsDst | Out-Null
Get-ChildItem -Path (Join-Path $root "samples\lua") -Filter "*.lua" -ErrorAction SilentlyContinue | ForEach-Object {
    $dst = Join-Path $luaScriptsDst $_.Name
    if (-not (Test-Path $dst)) {
        Copy-Item -Path $_.FullName -Destination $dst
        Write-Host ("Deployed sample Lua script: {0}" -f $dst) -ForegroundColor Green
    }
}

# Hosted addons (Heavy Weight): their own DLLs, built from addons\ and deployed to scripts\ShadesAddons
try { & (Join-Path $root "addons\build_addons.ps1") -OutDir $outDir }
catch { Write-Host ("NOTE: addons were not rebuilt: {0}" -f $_.Exception.Message) -ForegroundColor Yellow }
