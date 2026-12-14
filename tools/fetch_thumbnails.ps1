# ============================================================================
# Scene Studio thumbnails (scripts\ShadesData\thumbs)
#
# Downloads the asset pictures published by rage.tools (github.com/ragetools/rage.tools):
# 192 px renders of vehicles, peds, weapons and objects, 64 per sheet (8 x 8, WebP).
# About 135 MB. Runs once, outside the game: the game never touches the network.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\fetch_thumbnails.ps1
#
# Layout written:
#   thumbs\<kind>\<n>.webp      sheet n holds pictures n*64 .. n*64+63 of that kind
#   thumbs\index.bin            "SHTI" u32 version(1) u32 count | count x { u32 joaat(name), u32 kindChar<<24 | pictureIndex }
# The own renderer (src\engine\own_gfx.cpp) reads index.bin and loads sheets on demand.
# Re-running only downloads what is missing.
# ============================================================================
param(
    [string]$OutDir = (Join-Path $PSScriptRoot "..\..\ScriptHookVI_v1.0_Public_Release\scripts\ShadesData\thumbs"),
    [string[]]$Kinds = @("vehicles", "peds", "weapons", "objects"),
    [int]$Parallel = 12
)
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

Add-Type -TypeDefinition @"
public static class ShadesThumbHash {
    public static uint Joaat(string s) {
        uint h = 0;
        foreach (char ch in s.ToLowerInvariant()) { h += (byte)ch; h += h << 10; h ^= h >> 6; }
        h += h << 3; h ^= h >> 11; h += h << 15;
        return h;
    }
}
"@

$base = "https://raw.githubusercontent.com/ragetools/rage.tools/main"
$kindCode = @{ vehicles = [uint32][char]'V'; peds = [uint32][char]'P'; weapons = [uint32][char]'W'; objects = [uint32][char]'O' }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

$entries = New-Object System.Collections.Generic.List[uint32]
foreach ($kind in $Kinds) {
    $kdir = Join-Path $OutDir $kind
    New-Item -ItemType Directory -Force $kdir | Out-Null
    $listPath = Join-Path $kdir "names.json"
    if (-not (Test-Path $listPath)) { Invoke-WebRequest -UseBasicParsing -TimeoutSec 60 "$base/data/gta6/pictures/$kind.json" -OutFile $listPath }
    $names = Get-Content $listPath -Raw | ConvertFrom-Json
    $sheetCount = [int][math]::Ceiling($names.Count / 64)

    # Missing sheets -> one curl run, several at a time, each to a .part file first
    $cfg = New-Object System.Text.StringBuilder
    $missing = 0
    for ($si = 0; $si -lt $sheetCount; ++$si) {
        $sheet = Join-Path $kdir "$si.webp"
        if (Test-Path $sheet) { continue }
        [void]$cfg.AppendLine("url = `"$base/img/gta6/sheets/$kind/$si.webp`"")
        [void]$cfg.AppendLine("output = `"$($sheet.Replace('\','/')).part`"")
        ++$missing
    }
    Write-Host "[$kind] $($names.Count) pictures in $sheetCount sheets, $missing to download"
    if ($missing -gt 0) {
        $cfgPath = Join-Path $kdir "_fetch.cfg"
        [IO.File]::WriteAllText($cfgPath, $cfg.ToString())
        & curl.exe --silent --show-error --fail --retry 3 --parallel --parallel-max $Parallel --config $cfgPath
        Remove-Item $cfgPath -Force
        Get-ChildItem $kdir -Filter "*.webp.part" | ForEach-Object {
            if ($_.Length -gt 1024) { Move-Item -Force $_.FullName ($_.FullName -replace '\.part$', '') } else { Remove-Item $_.FullName -Force }
        }
    }
    $have = (Get-ChildItem $kdir -Filter "*.webp").Count
    if ($have -lt $sheetCount) { Write-Host "[$kind] WARNING: $have of $sheetCount sheets present (run again to fetch the rest)" }

    $code = $kindCode[$kind]
    for ($i = 0; $i -lt $names.Count; ++$i) {
        $entries.Add([ShadesThumbHash]::Joaat([string]$names[$i]))
        $entries.Add([uint32](($code -shl 24) -bor $i))
    }
}

$idx = Join-Path $OutDir "index.bin"
$fs = [IO.File]::Create($idx)
$bw = New-Object IO.BinaryWriter($fs)
$bw.Write([byte[]][char[]]"SHTI"); $bw.Write([uint32]1); $bw.Write([uint32]($entries.Count / 2))
foreach ($v in $entries) { $bw.Write([uint32]$v) }
$bw.Close()
$mb = [math]::Round(((Get-ChildItem $OutDir -Recurse -File | Measure-Object Length -Sum).Sum / 1MB), 1)
Write-Host "Done: $($entries.Count / 2) pictures indexed, $mb MB in $OutDir"
