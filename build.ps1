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

.PARAMETER SkipGamedata
    Skip packing the engine gamedata DB (xrCompress run). The existing
    00_modded_exes_gamedata.db0 in the install dir is left untouched.

.PARAMETER SkipSteamDeploy
    Skip copying steam_api64.dll + steam_appid.txt to the install bins.

.PARAMETER Zip
    Also produce xrRazom-<Config>-<timestamp>.zip in the repo's parent folder,
    containing the full deployable set (bin/ + gamedata/ + db/mods/). Runs
    alongside the regular deploy.

.PARAMETER FDDA
    Also deploy the optional third-party "Food, Drug and Drinks Animations"
    cosmetic mod ("3rd party mods\FDDA\gamedata") loose into each install, and
    fold it into the -Zip artifact. Off by default. Without this switch a build
    prunes FDDA's loose .script files from the installs.

.PARAMETER UA
    Also deploy the optional third-party Ukrainian localization
    ("3rd party mods\UA localization\gamedata") loose into each install, and
    fold it into the -Zip artifact. Off by default. Note: this sets the game
    language to ukr via localization.ltx.

.EXAMPLE
    .\build.ps1
    .\build.ps1 -Config DX11
    .\build.ps1 -All
    .\build.ps1 -SkipBuild
    .\build.ps1 -SkipBuild -SkipGamedata -SkipSteamDeploy
    .\build.ps1 -Zip
    .\build.ps1 -FDDA
    .\build.ps1 -SkipBuild -FDDA -UA
#>
param(
    [string] $Config          = "DX11-AVX",
    [switch] $All,
    [switch] $SkipBuild,
    [switch] $SkipGamedata,
    [switch] $SkipSteamDeploy,
    [switch] $Force,
    [switch] $Zip,
    [switch] $FDDA,
    [switch] $UA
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
$ThirdPartyMods = Join-Path $Root "3rd party mods"
$McmGamedata = Join-Path $ThirdPartyMods "MCM\gamedata"
$FddaGamedata = Join-Path $ThirdPartyMods "FDDA\gamedata"
$UaGamedata  = Join-Path $ThirdPartyMods "UA localization\gamedata"
$XrrBinDir   = Join-Path $Root "xrRazom\bin"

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

# Dual-transport networking:
#   steam_api64.dll          = Steam SDK (preferred P2P/SDR transport)
#   GameNetworkingSockets.dll = standalone fallback (LAN/direct-IP only, used when
#                              SteamAPI_Init fails — e.g. peer under Sandboxie).
# Built from source against the in-tree import lib (3rd party/gns/lib/x64), with
# OpenSSL + protobuf statically linked, so no separate dep DLLs ship alongside.
$SteamApiSrc    = Join-Path $XrrBinDir "steam_api64.dll"
$SteamAppIdSrc  = Join-Path $XrrBinDir "steam_appid.txt"
$GnsDllSrc      = Join-Path $XrrBinDir "GameNetworkingSockets.dll"
if ($SkipSteamDeploy) {
    Write-Host "  Skipping Steamworks runtime deploy (-SkipSteamDeploy)" -ForegroundColor DarkYellow
} else {
    Write-Host "  Deploying Steamworks + GNS runtime ..." -ForegroundColor Gray
    foreach ($binPath in @($GameBin, $PeerBin)) {
        if (Test-Path $SteamApiSrc)   { Copy-Item $SteamApiSrc   $binPath -Force }
        if (Test-Path $SteamAppIdSrc) { Copy-Item $SteamAppIdSrc $binPath -Force }
        if (Test-Path $GnsDllSrc)     { Copy-Item $GnsDllSrc     $binPath -Force }
    }
}

# ── Pack engine gamedata ──────────────────────────────────────────────────────

$Compressor   = Join-Path $Root "compressor"
$CompStaging  = Join-Path $Compressor "gamedata"
$CompressedDb = Join-Path $Compressor "gamedata.db0"
$DbOut        = "D:\Games\Anomaly xrRazom\db\mods\00_modded_exes_gamedata.db0"

if ($SkipGamedata) {
    Write-Host "  Skipping engine gamedata pack (-SkipGamedata)" -ForegroundColor DarkYellow
} else {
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
}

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

    $SrcTextures = Join-Path $Root "xrRazom\gamedata\textures"
    if (Test-Path $SrcTextures) {
        Write-Host "  [$label] Deploying xrRazom textures ..." -ForegroundColor Gray
        $texDst = Join-Path $gameData "textures"
        if (-not (Test-Path $texDst)) { New-Item -Path $texDst -ItemType Directory -Force | Out-Null }
        Copy-Item (Join-Path $SrcTextures "*") $texDst -Recurse -Force
    }

    Write-Host "  [$label] Deploying xrRazom scripts ..." -ForegroundColor Gray
    $xrrScripts = Get-ChildItem (Join-Path $SrcScripts "*.script")
    if ($xrrScripts.Count -eq 0) { throw "No .script files found in $SrcScripts" }

    $keep = @{}
    foreach ($f in $mcmScripts) { $keep[$f.Name] = $true }
    foreach ($f in $xrrScripts) { $keep[$f.Name] = $true }
    # When an optional mod is enabled, keep its loose third-party scripts (deployed
    # below) so the prune pass doesn't strip them. When disabled, they fall out of
    # the keep set and get pruned, cleanly removing a previous deploy of that mod.
    foreach ($optGd in @(
            @{ On = $FDDA; Path = $FddaGamedata },
            @{ On = $UA;   Path = $UaGamedata })) {
        if ($optGd.On) {
            foreach ($f in Get-ChildItem (Join-Path $optGd.Path "scripts\*.script") -ErrorAction SilentlyContinue) {
                $keep[$f.Name] = $true
            }
        }
    }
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

# ── Deploy optional third-party mods ─────────────────────────────────────────
# Loose gamedata, opt-in only. Copied after Deploy-Gamedata-To so any scripts
# they carry survive that pass's prune (FDDA scripts are kept there explicitly).
# NB: $modGamedata must NOT be named $gameData — PowerShell variable names are
# case-insensitive, so a $gameData param would shadow the script-scope $GameData
# install target and make the first copy target the mod's own source folder.
function Deploy-OptionalMod([string]$modName, [string]$modGamedata) {
    if (-not (Test-Path $modGamedata)) {
        throw "$modName requested but not found: $modGamedata"
    }
    foreach ($gd in @($GameData, $PeerData)) {
        $label = Split-Path $gd -Parent | Split-Path -Leaf
        Write-Host "  [$label] Deploying $modName ..." -ForegroundColor Gray
        Copy-Item (Join-Path $modGamedata "*") $gd -Recurse -Force
    }
}

if ($FDDA) { Deploy-OptionalMod "FDDA cosmetic mod" $FddaGamedata }
if ($UA)   { Deploy-OptionalMod "UA localization"   $UaGamedata }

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

# ── Zip artifacts ────────────────────────────────────────────────────────────

if ($Zip) {
    $ts       = Get-Date -Format "yyyyMMdd-HHmmss"
    $cfgTag   = if ($All) { "all" } else { $Config }
    $zipName  = "xrRazom-$cfgTag-$ts.zip"
    $zipOut   = Join-Path (Split-Path $Root -Parent) $zipName
    $stage    = Join-Path $Root "_build\_zip"
    $stageBin = Join-Path $stage "bin"
    $stageGd  = Join-Path $stage "gamedata"
    $stageDb  = Join-Path $stage "db\mods"

    Write-Host "`nStaging zip artifacts ..." -ForegroundColor Cyan

    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    foreach ($d in @($stageBin, (Join-Path $stageGd "scripts"), (Join-Path $stageGd "configs"), $stageDb)) {
        New-Item -Path $d -ItemType Directory -Force | Out-Null
    }

    # Exes - whichever configs were built this run
    $cfgsToStage = if ($All) { $AllConfigs } else { @($Config) }
    foreach ($cfg in $cfgsToStage) {
        $exeName = $ExeMap[$cfg]
        $src = Join-Path $BuildOut $exeName
        if (Test-Path $src) {
            Copy-Item $src (Join-Path $stageBin $exeName) -Force
        } else {
            Write-Host "  WARNING: built exe not found for ${cfg}: $src" -ForegroundColor Yellow
        }
    }

    # Dual-transport networking runtime: steam_api64.dll (Steam SDK, preferred) +
    # GameNetworkingSockets.dll (standalone LAN/direct-IP fallback, self-contained).
    # Always included in the zip, independent of -SkipSteamDeploy.
    foreach ($f in @("steam_api64.dll","steam_appid.txt","GameNetworkingSockets.dll")) {
        $s = Join-Path $XrrBinDir $f
        if (Test-Path $s) { Copy-Item $s $stageBin -Force }
    }

    # MCM gamedata (scripts + configs + textures)
    Copy-Item (Join-Path $McmGamedata "*") $stageGd -Recurse -Force

    # xrRazom configs
    $SrcConfigs = Join-Path $Root "xrRazom\gamedata\configs"
    if (Test-Path $SrcConfigs) {
        Copy-Item (Join-Path $SrcConfigs "*") (Join-Path $stageGd "configs") -Recurse -Force
    }

    # xrRazom textures (ping-tag icons etc.)
    $SrcTextures = Join-Path $Root "xrRazom\gamedata\textures"
    if (Test-Path $SrcTextures) {
        $texStage = Join-Path $stageGd "textures"
        New-Item -Path $texStage -ItemType Directory -Force | Out-Null
        Copy-Item (Join-Path $SrcTextures "*") $texStage -Recurse -Force
    }

    # xrRazom scripts
    Copy-Item (Join-Path $SrcScripts "*.script") (Join-Path $stageGd "scripts") -Force

    # OMF animations
    $OmfSrc = Join-Path $Root "xrRazom\gamedata\meshes\actors\modded_stalker_animations"
    if (Test-Path $OmfSrc) {
        $OmfStage = Join-Path $stageGd "meshes\actors\modded_stalker_animations"
        New-Item -Path $OmfStage -ItemType Directory -Force | Out-Null
        Copy-Item (Join-Path $OmfSrc "*") $OmfStage -Force
    }

    # Optional third-party mods (loose gamedata), only when their switch is set
    foreach ($opt in @(
            @{ On = $FDDA; Name = "FDDA cosmetic mod"; Path = $FddaGamedata },
            @{ On = $UA;   Name = "UA localization";   Path = $UaGamedata })) {
        if ($opt.On) {
            if (-not (Test-Path $opt.Path)) {
                throw "$($opt.Name) requested but not found: $($opt.Path)"
            }
            Write-Host "  Staging $($opt.Name) ..." -ForegroundColor Gray
            Copy-Item (Join-Path $opt.Path "*") $stageGd -Recurse -Force
        }
    }

    # Engine gamedata DB - from the last successful pack (may be stale if -SkipGamedata)
    if (Test-Path $DbOut) {
        Copy-Item $DbOut (Join-Path $stageDb "00_modded_exes_gamedata.db0") -Force
    } else {
        Write-Host "  WARNING: no $DbOut on disk - zip will lack engine gamedata DB." -ForegroundColor Yellow
    }

    Write-Host "  Compressing -> $zipOut" -ForegroundColor Gray
    if (Test-Path $zipOut) { Remove-Item $zipOut -Force }
    Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zipOut -CompressionLevel Optimal

    Remove-Item $stage -Recurse -Force

    Write-Host "  -> $zipOut" -ForegroundColor Green
}

Write-Host "`nDone." -ForegroundColor Green
