# Builds the off-game UI harness (tools\ui_harness\out\ui_harness.exe): the real ShadesMenu sources (minus dllmain)
# + ScriptHookVI stubs + a GDI+ renderer. Run build.ps1 once first (it builds build\lua\lua54.lib).
#   .\build_harness.ps1                 incremental build (only .cpp files newer than their .obj)
#   .\build_harness.ps1 -Full           rebuild everything (use after a header change)
#   .\build_harness.ps1 -Run x.txt      build, then run script x.txt (screenshots go to out\shots)
#   .\build_harness.ps1 -Skip a,b       leave out src files a.cpp, b.cpp (e.g. someone else's half-written feature);
#                                       links with /FORCE:UNRESOLVED, so their code must not run in the script
param([string]$Run = "", [switch]$Full, [string[]]$Skip = @())
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Resolve-Path (Join-Path $here "..\..")
$sdk  = Resolve-Path (Join-Path $root "..\ScriptHookVI_v1.0_Public_Release\sdk")
$lua  = Join-Path $root "third_party\lua\src"
$luaLib = Join-Path $root "build\lua\lua54.lib"
$out  = Join-Path $here "out"
$obj  = Join-Path $out "obj"
New-Item -ItemType Directory -Force -Path $obj | Out-Null
if (-not (Test-Path $luaLib)) { throw "build\lua\lua54.lib missing - run build.ps1 once first" }

$py = Get-Command python -ErrorAction SilentlyContinue
if ($py) { & $py.Source (Join-Path $root "tools\gen_action_names.py") | Out-Null }

$vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = (& $vswhere -latest -products * -property installationPath).Trim()
$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"

$files = @(Get-ChildItem -Path (Join-Path $root "src") -Recurse -Filter "*.cpp" | Where-Object { $_.Name -ne "dllmain.cpp" -and ($Skip -notcontains $_.BaseName) })
$files += Get-Item (Join-Path $here "shvi_stubs.cpp")
if ($Skip -contains "addon_host_fx") { $files += Get-Item (Join-Path $here "stub_addon_host.cpp") }   # stand-in while skipped
$files += Get-Item (Join-Path $here "harness_main.cpp")

# one obj per source, named after the file (names are unique in src)
$stale = @()
$objs = @()
foreach ($f in $files) {
    $o = Join-Path $obj ($f.BaseName + ".obj")
    $objs += "`"$o`""
    if ($Full -or -not (Test-Path $o) -or ((Get-Item $o).LastWriteTime -lt $f.LastWriteTime)) { $stale += "`"$($f.FullName)`"" }
}
$flags = "/nologo /std:c++20 /utf-8 /EHa /W0 /MD /Od /Z7 /MP /DSHVI_BUILD_DLL /DSHADES_UI_HARNESS /I`"$sdk`" /I`"$(Join-Path $root 'src')`" /I`"$lua`""
$exe = Join-Path $out "ui_harness.exe"
Write-Host "Building UI harness ($($stale.Count) of $($files.Count) files to compile)..." -ForegroundColor Cyan
if ($stale.Count -gt 0) {
    $cc = "`"$vcvars`" >nul 2>nul && cl.exe /c $flags /Fo`"$obj\\`" $($stale -join ' ')"
    $log = cmd.exe /c $cc
    $errs = $log | Where-Object { $_ -match ": (fatal )?error" }
    if ($errs) { $errs | Select-Object -First 40 | ForEach-Object { Write-Host $_ }; throw "harness compile failed" }
}
$force = if ($Skip.Count -gt 0) { "/FORCE:UNRESOLVED" } else { "" }
$ln = "`"$vcvars`" >nul 2>nul && link.exe /nologo /DEBUG /INCREMENTAL:NO /STACK:8388608 $force /OUT:`"$exe`" $($objs -join ' ') `"$luaLib`" user32.lib gdi32.lib gdiplus.lib winmm.lib ole32.lib"
$llog = cmd.exe /c $ln
$lerr = $llog | Where-Object { $_ -match "error|LNK" } | Where-Object { -not ($Skip.Count -gt 0 -and $_ -match "LNK2019|LNK2001|LNK4088") }
if ($lerr) { $lerr | Select-Object -First 30 | ForEach-Object { Write-Host $_ } }
if (-not (Test-Path $exe)) { throw "harness link failed" }
Write-Host "Built $exe" -ForegroundColor Green

if ($Run) {
    $shots = Join-Path $out "shots"
    New-Item -ItemType Directory -Force -Path $shots | Out-Null
    Push-Location $out
    try {
        $script = (Resolve-Path (Join-Path $here $Run)).Path
        & $exe $script $shots
        Write-Host "harness exit code $LASTEXITCODE"
    } finally { Pop-Location }
}
