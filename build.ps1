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

.EXAMPLE
    .\build.ps1
    .\build.ps1 -Config DX11
    .\build.ps1 -All
    .\build.ps1 -SkipBuild
#>
param(
    [string] $Config    = "DX11-AVX",
    [switch] $All,
    [switch] $SkipBuild,
    [switch] $Force
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# ── Paths ────────────────────────────────────────────────────────────────────

$Root      = $PSScriptRoot                             # xray-monolith-xrRazom/
$Sln       = Join-Path $Root "src\engine.sln"
$BuildOut  = Join-Path $Root "_build\_game\bin_dbg"
$GameBin     = "D:\Games\Anomaly xrRazom\bin"
$GameData    = "D:\Games\Anomaly xrRazom\gamedata"
$GameScripts = Join-Path $GameData "scripts"
$SrcScripts  = Join-Path $Root "xrRazom\gamedata\scripts"
$EngineGamedata = Join-Path $Root "gamedata"
$McmGamedata = Join-Path $Root "MCM\gamedata"
$GnsSrc      = Join-Path $Root "xrRazom\bin\GameNetworkingSockets.dll"

$PeerBin     = "D:\Games\Anomaly xrRazom Peer\bin"
$PeerData    = "D:\Games\Anomaly xrRazom Peer\gamedata"
$PeerScripts = Join-Path $PeerData "scripts"
$PeerDbOut   = "D:\Games\Anomaly xrRazom Peer\db\mods\00_modded_exes_gamedata.db0"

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
    if ($Force) {
        Write-Host "`nForce: deleting intermediate .obj files for $cfg ..." -ForegroundColor Yellow
        $intDir = Join-Path $Root "_build\intermediate\Release-AVX"
        foreach ($proj in @("xrGame", "xrRazom")) {
            $dir = Join-Path $intDir $proj
            if (Test-Path $dir) {
                Get-ChildItem $dir -Filter "*.obj" | Remove-Item -Force
                Write-Host "  cleaned $proj .obj files" -ForegroundColor DarkYellow
            }
        }
    }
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

function Deploy-Exe([string]$cfg, [string]$binPath) {
    $exeName = $ExeMap[$cfg]
    $src  = Join-Path $BuildOut $exeName
    $dest = Join-Path $binPath  $exeName
    $label = Split-Path $binPath -Parent | Split-Path -Leaf
    Write-Host "  [$label] Deploying $exeName ..." -ForegroundColor Gray
    Copy-Item $src $dest -Force
}

Write-Host "`nDeploying to test environment ..." -ForegroundColor Cyan

# Exes
foreach ($binPath in @($GameBin, $PeerBin)) {
    if ($All) {
        foreach ($cfg in $AllConfigs) { Deploy-Exe $cfg $binPath }
    } else {
        Deploy-Exe $Config $binPath
    }
}

# GNS runtime + its dependencies (protobuf, crypto, ICU bundled alongside GNS)
Write-Host "  Deploying GNS runtime ..." -ForegroundColor Gray
$GnsBin = Split-Path $GnsSrc
foreach ($binPath in @($GameBin, $PeerBin)) {
    Copy-Item $GnsSrc (Join-Path $binPath "gns.dll") -Force
    foreach ($dll in @("libprotobuf.dll", "libcrypto-3-x64.dll", "icudt65.dll", "icuuc65.dll")) {
        $src = Join-Path $GnsBin $dll
        if (Test-Path $src) { Copy-Item $src $binPath -Force }
    }
}

# ── Pack engine gamedata ──────────────────────────────────────────────────────

$Compressor   = Join-Path $Root "compressor"
$CompStaging  = Join-Path $Compressor "gamedata"
$CompressedDb = Join-Path $Compressor "gamedata.db0"
$DbOut        = "D:\Games\Anomaly xrRazom\db\mods\00_modded_exes_gamedata.db0"

if (-not (Test-Path $EngineGamedata)) { throw "Engine gamedata not found: $EngineGamedata" }

Write-Host "  Packing engine gamedata ..." -ForegroundColor Gray

if (Test-Path $CompStaging) { Remove-Item $CompStaging -Recurse -Force }
New-Item -Path $CompStaging -ItemType Directory -Force | Out-Null
Copy-Item (Join-Path $EngineGamedata "*") $CompStaging -Recurse -Force

Push-Location $Compressor
try {
    & .\xrCompress.exe gamedata -ltx build_patch.ltx -pack -strong -1024 -db
    if ($LASTEXITCODE -ne 0) { throw "xrCompress.exe failed (exit $LASTEXITCODE)" }
} finally {
    Pop-Location
}

Move-Item $CompressedDb $DbOut -Force
Copy-Item $DbOut $PeerDbOut -Force
Remove-Item $CompStaging -Recurse -Force

Write-Host "  -> $DbOut" -ForegroundColor Gray

# ── Deploy MCM + xrRazom scripts ─────────────────────────────────────────────

function Deploy-Gamedata-To([string]$gameData, [string]$scriptsDir) {
    $label = Split-Path $gameData -Parent | Split-Path -Leaf

    Write-Host "  [$label] Deploying MCM ..." -ForegroundColor Gray
    Copy-Item (Join-Path $McmGamedata "*") $gameData -Recurse -Force
    $mcmScripts = Get-ChildItem (Join-Path $McmGamedata "scripts\*.script") -ErrorAction SilentlyContinue
    Write-Host "  [$label] MCM deployed ($($mcmScripts.Count) scripts + configs + textures)." -ForegroundColor Gray

    $SrcConfigs = Join-Path $Root "xrRazom\gamedata\configs"
    if (Test-Path $SrcConfigs) {
        Write-Host "  [$label] Deploying xrRazom configs ..." -ForegroundColor Gray
        Copy-Item (Join-Path $SrcConfigs "*") (Join-Path $gameData "configs") -Recurse -Force
    }

    Write-Host "  [$label] Deploying xrRazom scripts ..." -ForegroundColor Gray
    $xrrScripts = Get-ChildItem (Join-Path $SrcScripts "*.script")
    if ($xrrScripts.Count -eq 0) { throw "No .script files found in $SrcScripts" }

    $keep = @{}
    foreach ($f in $mcmScripts) { $keep[$f.Name] = $true }
    foreach ($f in $xrrScripts) { $keep[$f.Name] = $true }
    $pruned = 0
    foreach ($existing in Get-ChildItem (Join-Path $scriptsDir "*.script") -ErrorAction SilentlyContinue) {
        if (-not $keep.ContainsKey($existing.Name)) {
            Remove-Item $existing.FullName -Force
            Write-Host "    - pruned $($existing.Name)" -ForegroundColor DarkYellow
            $pruned++
        }
    }

    foreach ($f in $xrrScripts) {
        Copy-Item $f.FullName (Join-Path $scriptsDir $f.Name) -Force
        Write-Host "    $($f.Name)" -ForegroundColor DarkGray
    }

    Write-Host "  [$label] $($xrrScripts.Count) xrRazom scripts deployed ($pruned pruned)." -ForegroundColor Gray
}

Deploy-Gamedata-To $GameData $GameScripts
Deploy-Gamedata-To $PeerData $PeerScripts

# ── Deploy OMF animations ────────────────────────────────────────────────────

$OmfSrc = Join-Path $Root "xrRazom\gamedata\meshes\actors\modded_stalker_animations"
if (Test-Path $OmfSrc) {
    foreach ($gd in @($GameData, $PeerData)) {
        $OmfDst = Join-Path $gd "meshes\actors\modded_stalker_animations"
        if (-not (Test-Path $OmfDst)) {
            New-Item -Path $OmfDst -ItemType Directory -Force | Out-Null
        }
        Copy-Item (Join-Path $OmfSrc "*") $OmfDst -Force
        $label = Split-Path $gd -Parent | Split-Path -Leaf
        Write-Host "  [$label] OMF animations deployed." -ForegroundColor Gray
    }
}

Write-Host "`nDone." -ForegroundColor Green
