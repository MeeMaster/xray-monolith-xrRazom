<#
.SYNOPSIS
    Build and deploy xrRazom to the test environment.

.PARAMETER Config
    Solution configuration to build. Default: DX11-AVX
    Valid values: DX8, DX8-AVX, DX9, DX9-AVX, DX10, DX10-AVX, DX11, DX11-AVX,
                  Release, Release-AVX, VerifiedDX11, ProfiledDX11

.PARAMETER All
    Build every standard configuration instead of a single one.

.PARAMETER SkipBuild
    Skip MSBuild and only run the deploy step (useful after IDE builds).

.PARAMETER PackGamedata
    Pack the modded-exes gamedata folder into db/mods/00_modded_exes.db0 using converter.exe.

.EXAMPLE
    .\build.ps1
    .\build.ps1 -Config DX11
    .\build.ps1 -All
    .\build.ps1 -SkipBuild
    .\build.ps1 -PackGamedata
    .\build.ps1 -SkipBuild -PackGamedata
#>
param(
    [string] $Config    = "DX11-AVX",
    [switch] $All,
    [switch] $SkipBuild,
    [switch] $PackGamedata
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# ── Paths ────────────────────────────────────────────────────────────────────

$Root      = $PSScriptRoot                             # xray-monolith-xrRazom/
$Prison    = Split-Path $Root -Parent                  # prison/
$Sln       = Join-Path $Root "src\engine.sln"
$BuildOut  = Join-Path $Root "_build\_game\bin_dbg"
$GameBin     = "D:\Games\Anomaly xrRazom\bin"
$GameData    = "D:\Games\Anomaly xrRazom\gamedata"
$GameScripts = Join-Path $GameData "scripts"
$SrcScripts  = Join-Path $Prison "xrRazom\gamedata\scripts"
$EngineGamedata = Join-Path $Root "gamedata"
$McmGamedata = Join-Path $Prison "MCM\gamedata"
$GnsSrc      = Join-Path $Prison "xrRazom\bin\GameNetworkingSockets.dll"

$MSBuild = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe"
if (-not (Test-Path $MSBuild)) {
    # VS full install path
    $MSBuild = "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
}

# Config → exe name mapping
$ExeMap = @{
    "DX8"          = "AnomalyDX8.exe"
    "DX8-AVX"      = "AnomalyDX8AVX.exe"
    "DX9"          = "AnomalyDX9.exe"
    "DX9-AVX"      = "AnomalyDX9AVX.exe"
    "DX10"         = "AnomalyDX10.exe"
    "DX10-AVX"     = "AnomalyDX10AVX.exe"
    "DX11"         = "AnomalyDX11.exe"
    "DX11-AVX"     = "AnomalyDX11AVX.exe"
    "Release"      = "AnomalyDX11.exe"
    "Release-AVX"  = "AnomalyDX11AVX.exe"
    "VerifiedDX11" = "VerifiedDX11.exe"
    "ProfiledDX11" = "AnomalyDX11.exe"
}

$AllConfigs = @("DX8","DX8-AVX","DX9","DX9-AVX","DX10","DX10-AVX","DX11","DX11-AVX")

# ── Build ────────────────────────────────────────────────────────────────────

function Build-Config([string]$cfg) {
    Write-Host "`nBuilding $cfg ..." -ForegroundColor Cyan
    & $MSBuild $Sln /p:Configuration=$cfg /p:WindowsTargetPlatformVersion=10.0.22621.0 /p:PlatformToolset=v143 /m /v:m
    if ($LASTEXITCODE -ne 0) { throw "MSBuild failed for $cfg (exit $LASTEXITCODE)" }
}

if (-not $SkipBuild) {
    if (-not (Test-Path $MSBuild)) { throw "MSBuild not found at: $MSBuild" }

    if ($All) {
        foreach ($cfg in $AllConfigs) { Build-Config $cfg }
    } else {
        if (-not $ExeMap.ContainsKey($Config)) {
            throw "Unknown config '$Config'. Valid: $($ExeMap.Keys -join ', ')"
        }
        Build-Config $Config
    }
}

# ── Deploy ───────────────────────────────────────────────────────────────────

function Deploy-Exe([string]$cfg) {
    $exeName = $ExeMap[$cfg]
    $src  = Join-Path $BuildOut $exeName
    $dest = Join-Path $GameBin  $exeName
    Write-Host "  Deploying $exeName ..." -ForegroundColor Gray
    Copy-Item $src $dest -Force
}

Write-Host "`nDeploying to test environment ..." -ForegroundColor Cyan

# Exes
if ($All) {
    foreach ($cfg in $AllConfigs) { Deploy-Exe $cfg }
} else {
    Deploy-Exe $Config
}

# gns.dll (GNS runtime — import lib links against this name)
Write-Host "  Deploying gns.dll ..." -ForegroundColor Gray
Copy-Item $GnsSrc (Join-Path $GameBin "gns.dll") -Force

# Engine gamedata (modded-exes scripts, shaders, configs) — deployed first so MCM/xrRazom can override.
Write-Host "  Deploying engine gamedata ..." -ForegroundColor Gray
Copy-Item (Join-Path $EngineGamedata "*") $GameData -Recurse -Force

# MCM — mirror entire gamedata tree (configs, textures, scripts) before our scripts.
Write-Host "  Deploying MCM ..." -ForegroundColor Gray
Copy-Item (Join-Path $McmGamedata "*") $GameData -Recurse -Force
$mcmScripts = Get-ChildItem (Join-Path $McmGamedata "scripts\*.script") -ErrorAction SilentlyContinue
Write-Host "  MCM deployed ($($mcmScripts.Count) scripts + configs + textures)." -ForegroundColor Gray

Write-Host "  Deploying xrRazom scripts ..." -ForegroundColor Gray
$scripts = Get-ChildItem (Join-Path $SrcScripts "*.script")
if ($scripts.Count -eq 0) { throw "No .script files found in $SrcScripts" }

# Prune: delete any .script owned by neither MCM nor xrRazom (stale from renames/deletes).
$keep = @{}
foreach ($f in $mcmScripts) { $keep[$f.Name] = $true }
foreach ($f in $scripts)    { $keep[$f.Name] = $true }
$pruned = 0
foreach ($existing in Get-ChildItem (Join-Path $GameScripts "*.script") -ErrorAction SilentlyContinue) {
    if (-not $keep.ContainsKey($existing.Name)) {
        Remove-Item $existing.FullName -Force
        Write-Host "    - pruned $($existing.Name)" -ForegroundColor DarkYellow
        $pruned++
    }
}

foreach ($f in $scripts) {
    Copy-Item $f.FullName (Join-Path $GameScripts $f.Name) -Force
    Write-Host "    $($f.Name)" -ForegroundColor DarkGray
}

Write-Host "  $($scripts.Count) xrRazom scripts deployed ($pruned pruned)." -ForegroundColor Gray

# ── Pack modded-exes gamedata ────────────────────────────────────────────────

if ($PackGamedata) {
    $ModdedExesGamedata = Join-Path $Root "gamedata"
    $Converter          = "D:\Games\Anomaly xrRazom\tools\converter.exe"
    $DbOut              = "D:\Games\Anomaly xrRazom\db\mods\00_modded_exes.db0"

    if (-not (Test-Path $ModdedExesGamedata)) { throw "Modded-exes gamedata not found: $ModdedExesGamedata" }
    if (-not (Test-Path $Converter))          { throw "converter.exe not found: $Converter" }

    Write-Host "`nPacking modded-exes gamedata ..." -ForegroundColor Cyan
    Push-Location (Split-Path $Converter)
    try {
        & $Converter -pack -xdb -out $DbOut $ModdedExesGamedata
        if ($LASTEXITCODE -ne 0) { throw "converter.exe failed (exit $LASTEXITCODE)" }
    } finally {
        Pop-Location
    }
    Write-Host "  -> $DbOut" -ForegroundColor Gray
}

Write-Host "`nDone." -ForegroundColor Green
