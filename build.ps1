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
    Also produce xrRazom-<Config>-<commit>.zip in the repo's parent folder,
    containing the full deployable set (bin/ + gamedata/ + db/mods/). Runs
    alongside the regular deploy.

.PARAMETER MCM
    Also deploy the optional third-party "Mod Configuration Menu"
    ("3rd party mods\MCM\gamedata") loose into each install. Off by default; when
    omitted, MCM's scripts are pruned from the installs by the same keep-set rule
    that prunes FDDA/UA leftovers, so the game comes up with no ui_mcm at all.
    Requested but missing is a hard error, same as the other optional mods.
    NOTE: MCM also ships ui_main_menu.script, and that is the copy xrRazom's
    main-menu patch attaches to when MCM is present; without it the patch
    attaches to the base game's copy instead. Both are supported — this switch is
    how you choose which one a test run exercises. The -Zip artifact follows the
    switch, except under -NoDeploy (release), where MCM is always staged.

.PARAMETER FDDA
    Also pack the optional third-party "Food, Drug and Drinks Animations" cosmetic
    mod ("3rd party mods\FDDA\gamedata") into db/mods\10_fdda_gamedata.db0 in each
    install (and the -Zip artifact). Off by default. Skipped under -SkipGamedata.

.PARAMETER UA
    Also pack the optional third-party Ukrainian localization
    ("3rd party mods\UA localization\gamedata") into
    db/mods\11_ua_localization_gamedata.db0 in each install (and the -Zip
    artifact). Off by default. Skipped under -SkipGamedata. Ships the Ukrainian
    text/ukr string tables only; it does NOT change the installed game language
    (the localization.ltx override that forced ukr has been removed, so the
    base game's own language selection stays authoritative).

.PARAMETER ZipLabel
    Optional label for the -Zip artifact name: xrRazom-<Config>-<ZipLabel>.zip.
    Defaults to the short hash of the current HEAD commit when omitted (falling
    back to a yyyyMMdd-HHmmss timestamp outside a git checkout). CI passes the
    git tag or the manually entered build name here.

.PARAMETER NoDeploy
    Release mode: skip every deploy to the local test installs (exes, Steam/GNS
    runtime, MCM + scripts, OMF). The engine gamedata db0 is packed into
    _build\_db\ instead of the install's db/mods, and the three third-party
    mod db0s (FDDA / UA / xrMPE) are always packed there too, fresh from
    "3rd party mods\" sources — no -FDDA/-UA/-XrMPE switches needed
    (-SkipGamedata skips all packing and the zip reuses whatever _build\_db
    already holds). The -Zip stage takes every .db0 found in _build\_db\.
    Under -NoDeploy the zip also lands in _build\ (not the repo's parent
    folder) and missing networking DLLs are a hard error instead of a
    silent skip.

.PARAMETER Release
    Release mode driven by release.ps1: implies -NoDeploy and stages the complete
    deployable at _build\_release\ instead of zipping it. Builds every config
    unless -Config names one - "-Release -Config DX11-AVX" is the fast test
    build, and stages just that exe. Every third-party db0 is packed (same rule
    as -NoDeploy) and MCM lands in _optional\mcm\ rather than gamedata\, so
    release.ps1 decides per bundle what goes in. Rejects -Zip and -Remote. The
    staged tree is left on disk.

.PARAMETER XrMPE
    Also pack the optional third-party "xrMPE Animations (Anomaly-GAMMA VOL1.2)"
    third-person actor/NPC animation overhaul ("3rd party mods\xrMPE Animations
    (Anomaly-GAMMA VOL1.2)\gamedata") into db/mods\12_xrmpe_anims_gamedata.db0 in
    each install (and the -Zip artifact). Off by default. Skipped under
    -SkipGamedata. NOTE: this is a GLOBAL change — its OMF banks override base
    stalker/NPC animation for the real player and every NPC (the engine also still
    globs our modded_stalker_animations\*.omf on top), and its mod_system LTX
    retunes movement/weapon-pos game-wide (changes the co-op config fingerprint, so
    deploy to both installs — which this does). Evaluation/cosmetic only.

.PARAMETER Remote
    Also deploy to the peer install on the second test machine over SMB
    (\\192.168.88.210\d\Anomaly xrRazom Peer). It receives exactly what the local
    peer receives: exes, Steam/GNS runtime, db/mods archives, loose gamedata +
    scripts (with the same prune rule), OMF. An unreachable share is a hard error,
    and the switch is rejected under -NoDeploy — there is nothing to deploy then.

.EXAMPLE
    .\build.ps1
    .\build.ps1 -Config DX11
    .\build.ps1 -All
    .\build.ps1 -SkipBuild
    .\build.ps1 -SkipBuild -SkipGamedata -SkipSteamDeploy
    .\build.ps1 -Zip
    .\build.ps1 -SkipBuild -MCM
    .\build.ps1 -FDDA
    .\build.ps1 -SkipBuild -FDDA -UA
    .\build.ps1 -SkipBuild -XrMPE
    .\build.ps1 -NoDeploy -Zip
    .\build.ps1 -Release
    .\build.ps1 -Release -Config DX11-AVX
    .\build.ps1 -SkipBuild -Remote

.NOTES
    Machine-specific paths live in build.local.ps1 next to this script — see the
    "Machine configuration" block below for the settable names. It is gitignored
    and dot-sourced when present, so a checkout on a different box overrides only
    the lines that differ instead of forking this script.
#>
param(
    [string] $Config          = "DX11-AVX",
    [switch] $All,
    [switch] $SkipBuild,
    [switch] $SkipGamedata,
    [switch] $SkipSteamDeploy,
    [switch] $Force,
    [switch] $Zip,
    [switch] $MCM,
    [switch] $FDDA,
    [switch] $UA,
    [switch] $XrMPE,
    [switch] $NoDeploy,
    [switch] $Release,
    [switch] $Remote,
    [string] $ZipLabel = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# -Release is the composite release.ps1 drives: no deploy, and the full
# deployable staged (not zipped) at _build\_release, for release.ps1 to combine
# with the other worktree's. Compression stays -Zip's job.
if ($Release) {
    if ($Zip)    { throw "-Release stages _build\_release for release.ps1; use -Zip for a standalone dev zip." }
    if ($Remote) { throw "-Release is not a deploy; -Remote cannot be combined with it." }
    # Every config, unless one was named: "-Release -Config DX11-AVX" is the fast
    # test build. -Config's own default must not read as a choice.
    if (-not $PSBoundParameters.ContainsKey('Config')) { $All = $true }
    $NoDeploy = $true
}

# ── Machine configuration ────────────────────────────────────────────────────
# Defaults describe the primary dev machine. build.local.ps1 (gitignored, next to
# this script) is dot-sourced right after and overrides only what differs, so a
# second machine costs one small file instead of a forked copy of this script.

$HostRoot    = "D:\Games\Anomaly xrRazom"                # test install: host
$PeerRoot    = "D:\Games\Anomaly xrRazom Peer"           # test install: peer 1
$RemoteRoot  = "\\192.168.88.210\d\Anomaly xrRazom Peer" # -Remote: second machine, over SMB
$MSBuildPath = ""                                        # pin an MSBuild.exe; empty = auto-discover

# Bulk gitignored build inputs (~1 GB), so a second worktree points these back at
# the main checkout instead of duplicating them - see Initialize-MtWorktree in
# release.ps1. Defaults must sit above the dot-source to stay overridable.
$ThirdPartyMods = Join-Path $PSScriptRoot "3rd party mods"
$XrrBinDir      = Join-Path $PSScriptRoot "xrRazom\bin"

$LocalConfig = Join-Path $PSScriptRoot "build.local.ps1"
if (Test-Path -LiteralPath $LocalConfig) {
    . $LocalConfig
    Write-Host "Machine config: $LocalConfig" -ForegroundColor DarkGray
}

# ── Paths ────────────────────────────────────────────────────────────────────

$Root      = $PSScriptRoot                             # xray-monolith-xrRazom/
$Sln       = Join-Path $Root "src\engine.sln"
$BuildOut  = Join-Path $Root "_build\_game\bin_dbg"
$GameBin     = Join-Path $HostRoot "bin"
$GameData    = Join-Path $HostRoot "gamedata"
$SrcScripts  = Join-Path $Root "xrRazom\gamedata\scripts"
$EngineGamedata = Join-Path $Root "gamedata"
$McmGamedata = Join-Path $ThirdPartyMods "MCM\gamedata"
$FddaGamedata = Join-Path $ThirdPartyMods "FDDA\gamedata"
$UaGamedata  = Join-Path $ThirdPartyMods "UA localization\gamedata"
$XrmpeGamedata = Join-Path $ThirdPartyMods "xrMPE Animations (Anomaly-GAMMA VOL1.2)\gamedata"

$PeerBin     = Join-Path $PeerRoot "bin"
$PeerData    = Join-Path $PeerRoot "gamedata"

# db/mods folders (where packed mod archives land). Load order is alphabetical
# and last-registered wins (LocatorAPI), so 10_/11_ sort after 00_modded_exes
# and override base game data — same effect the loose deploy had.
$GameMods    = Join-Path $HostRoot "db\mods"
$PeerMods    = Join-Path $PeerRoot "db\mods"
$EngineDbName = "00_modded_exes_gamedata.db0"
$FddaDbName  = "10_fdda_gamedata.db0"
$UaDbName    = "11_ua_localization_gamedata.db0"
$XrmpeDbName = "12_xrmpe_anims_gamedata.db0"

$DeployBins  = @($GameBin,  $PeerBin)
$DeployDatas = @($GameData, $PeerData)
$DeployMods  = @($GameMods, $PeerMods)
if (-not $NoDeploy) {
    foreach ($p in @($HostRoot, $PeerRoot)) {
        if (-not (Test-Path -LiteralPath $p)) {
            throw "Test install not found: $p`nOverride HostRoot/PeerRoot in $LocalConfig if this machine differs."
        }
    }
}
if ($Remote) {
    if ($NoDeploy) { throw "-Remote is a deploy target; it cannot be combined with -NoDeploy." }
    if (-not (Test-Path -LiteralPath $RemoteRoot)) { throw "-Remote requested but the share is unreachable: $RemoteRoot" }
    $DeployBins  += (Join-Path $RemoteRoot "bin")
    $DeployDatas += (Join-Path $RemoteRoot "gamedata")
    $DeployMods  += (Join-Path $RemoteRoot "db\mods")
}

# Install name for progress lines. Remote targets are called out so a -Remote run
# does not print two identically labelled peer deploys.
function Get-InstallLabel([string]$path) {
    $leaf = Split-Path $path -Parent | Split-Path -Leaf
    if ($path.StartsWith("\\")) { return "remote $leaf" }
    return $leaf
}

# vswhere is the only discovery that survives a non-default install path or a
# different VS edition; it always sits under Program Files (x86) even when VS
# itself does not. Fixed paths remain as a fallback for boxes without it.
# amd64 MSBuild preferred: the 32-bit host's clr.dll (4.8.9337.0) AVs on any
# vcxproj evaluation on the primary dev machine (0xC0000005 at clr!+0x5b9f0,
# survives reboot). Host bitness does not affect build output — the v143
# toolchain is picked by the project, not the MSBuild process.
function Resolve-MSBuild {
    if ($MSBuildPath) {
        if (-not (Test-Path -LiteralPath $MSBuildPath)) {
            throw "MSBuildPath from $LocalConfig does not exist: $MSBuildPath"
        }
        return $MSBuildPath
    }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        foreach ($leaf in @("MSBuild\**\Bin\amd64\MSBuild.exe", "MSBuild\**\Bin\MSBuild.exe")) {
            $found = @(& $vswhere -latest -products '*' -requires Microsoft.Component.MSBuild -find $leaf)
            if ($found.Count) { return $found[0] }
        }
    }
    foreach ($p in @(
        "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\amd64\MSBuild.exe",
        "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe")) {
        if (Test-Path $p) { return $p }
    }
    return ""
}
$MSBuild = Resolve-MSBuild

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
    if (-not $MSBuild) {
        throw "MSBuild not found. Install VS 2022 Build Tools (workload VCTools + MSVC v143 + Windows11SDK.22621), or set MSBuildPath in $LocalConfig."
    }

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
    Write-Host "  [$(Get-InstallLabel $binPath)] Deploying $exeName ..." -ForegroundColor Gray
    Copy-Item $src $dest -Force
}

if ($NoDeploy) {
    Write-Host "`nSkipping test-environment deploy (-NoDeploy)" -ForegroundColor DarkYellow
} else {

Write-Host "`nDeploying to test environment ..." -ForegroundColor Cyan

# Exes
foreach ($binPath in $DeployBins) {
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
    foreach ($binPath in $DeployBins) {
        if (Test-Path $SteamApiSrc)   { Copy-Item $SteamApiSrc   $binPath -Force }
        if (Test-Path $SteamAppIdSrc) { Copy-Item $SteamAppIdSrc $binPath -Force }
        if (Test-Path $GnsDllSrc)     { Copy-Item $GnsDllSrc     $binPath -Force }
    }
}

} # end -NoDeploy gate

# ── Pack engine gamedata ──────────────────────────────────────────────────────

$Compressor   = Join-Path $Root "compressor"
$CompStaging  = Join-Path $Compressor "gamedata"
$CompressedDb = Join-Path $Compressor "gamedata.db0"
$LocalDbDir   = Join-Path $Root "_build\_db"
$DbOut        = if ($NoDeploy) { Join-Path $LocalDbDir $EngineDbName }
                else           { Join-Path $GameMods   $EngineDbName }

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

    $dbOutDir = Split-Path $DbOut -Parent
    if (-not (Test-Path $dbOutDir)) { New-Item -Path $dbOutDir -ItemType Directory -Force | Out-Null }
    Move-Item $CompressedDb $DbOut -Force
    if (-not $NoDeploy) {
        foreach ($mods in $DeployMods) {
            $copy = Join-Path $mods $EngineDbName
            if ($copy -eq $DbOut) { continue }            # host install: packed straight there
            if (-not (Test-Path $mods)) { New-Item -Path $mods -ItemType Directory -Force | Out-Null }
            Copy-Item $DbOut $copy -Force
        }
    }
    Remove-Item $CompStaging -Recurse -Force

    Write-Host "  -> $DbOut" -ForegroundColor Gray
}

# ── Deploy MCM + xrRazom scripts ─────────────────────────────────────────────

function Deploy-Gamedata-To([string]$gameData) {
    $label = Get-InstallLabel $gameData
    $scriptsDir = Join-Path $gameData "scripts"

    # Opt-in, like the other third-party mods. The empty script set keeps MCM out
    # of the keep set below, so the prune loop removes what an earlier -MCM run
    # deployed — including its ui_main_menu.script, which the main-menu patch
    # attaches to when present.
    $mcmScripts = @()
    if ($MCM) {
        if (-not (Test-Path $McmGamedata)) { throw "MCM requested but not found: $McmGamedata" }
        Write-Host "  [$label] Deploying MCM ..." -ForegroundColor Gray
        Copy-Item (Join-Path $McmGamedata "*") $gameData -Recurse -Force
        $mcmScripts = @(Get-ChildItem (Join-Path $McmGamedata "scripts\*.script") -ErrorAction SilentlyContinue)
        Write-Host "  [$label] MCM deployed ($($mcmScripts.Count) scripts + configs + textures)." -ForegroundColor Gray
    } else {
        Write-Host "  [$label] MCM not requested (-MCM); its scripts will be pruned." -ForegroundColor Gray
    }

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
    if (-not (Test-Path $scriptsDir)) { New-Item -Path $scriptsDir -ItemType Directory -Force | Out-Null }

    $keep = @{}
    foreach ($f in $mcmScripts) { $keep[$f.Name] = $true }
    foreach ($f in $xrrScripts) { $keep[$f.Name] = $true }
    # FDDA/UA ship as packed db/mods archives (not loose), so their scripts are
    # NOT in the keep set — any left over from an older loose deploy get pruned.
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

if (-not $NoDeploy) {
    foreach ($gd in $DeployDatas) { Deploy-Gamedata-To $gd }
}

# ── Zip writer ───────────────────────────────────────────────────────────────
# Compress-Archive (PS 5.1) and .NET Framework's CreateFromDirectory both write
# entry names with '\', which the zip spec forbids (APPNOTE 4.4.17.1) — Linux
# extractors then produce one flat file literally named "dir\file". Write the
# entries ourselves so the separator is '/'.
function New-ZipFromDirectory([string]$sourceDir, [string]$zipPath) {
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    if (Test-Path $zipPath) { Remove-Item $zipPath -Force }
    $root = (Resolve-Path $sourceDir).Path.TrimEnd('\') + '\'
    $zip  = [System.IO.Compression.ZipFile]::Open($zipPath, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($f in Get-ChildItem -LiteralPath $sourceDir -Recurse -File -Force) {
            $rel = $f.FullName.Substring($root.Length).Replace('\', '/')
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $zip, $f.FullName, $rel, [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally { $zip.Dispose() }
}

# ── Pack optional third-party mods into db/mods ──────────────────────────────
# Opt-in only. Instead of deploying ~thousands of loose files, each mod's
# gamedata is packed into a single db/mods/NN_*.db0 (same mechanism as the
# modded-exes gamedata). build_mod.ltx keeps every asset type (incl. .tga the
# default build_patch.ltx drops). Skipped under -SkipGamedata (existing db kept).
# NB: $modGamedata must NOT be named $gameData — PowerShell variable names are
# case-insensitive and would shadow the script-scope $GameData install target.
function Pack-OptionalMod([string]$modName, [string]$modGamedata, [string]$dbFileName) {
    if (-not (Test-Path $modGamedata)) {
        throw "$modName requested but not found: $modGamedata"
    }
    Write-Host "  Packing $modName ..." -ForegroundColor Gray
    $staging = Join-Path $Compressor "gamedata"
    if (Test-Path $staging) { Remove-Item $staging -Recurse -Force }
    New-Item -Path $staging -ItemType Directory -Force | Out-Null
    Copy-Item (Join-Path $modGamedata "*") $staging -Recurse -Force

    Push-Location $Compressor
    try {
        & .\xrCompress.exe gamedata -ltx build_mod.ltx -pack -strong -1024 -db
        if ($LASTEXITCODE -ne 0) { throw "xrCompress failed for $modName (exit $LASTEXITCODE)" }
    } finally { Pop-Location }

    $packed = Join-Path $Compressor "gamedata.db0"
    if (-not (Test-Path $packed)) { throw "xrCompress produced no .db0 for $modName" }

    $dbTargets = if ($NoDeploy) { @($LocalDbDir) } else { $DeployMods }
    foreach ($mods in $dbTargets) {
        if (-not (Test-Path $mods)) { New-Item -Path $mods -ItemType Directory -Force | Out-Null }
        Copy-Item $packed (Join-Path $mods $dbFileName) -Force
        Write-Host "  -> $(Join-Path $mods $dbFileName)" -ForegroundColor Gray
    }
    Remove-Item $packed -Force
    Remove-Item $staging -Recurse -Force
}

if ($SkipGamedata) {
    if ($FDDA -or $UA -or $XrMPE) {
        Write-Host "  Skipping optional-mod pack (-SkipGamedata); existing db/mods kept." -ForegroundColor DarkYellow
    }
} else {
    # -NoDeploy release zips always carry the full third-party set, packed
    # fresh from "3rd party mods\" sources; deploy builds keep them opt-in.
    if ($FDDA  -or $NoDeploy) { Pack-OptionalMod "FDDA cosmetic mod"        $FddaGamedata  $FddaDbName }
    if ($UA    -or $NoDeploy) { Pack-OptionalMod "UA localization"          $UaGamedata    $UaDbName }
    if ($XrMPE -or $NoDeploy) { Pack-OptionalMod "xrMPE GAMMA animations"   $XrmpeGamedata $XrmpeDbName }
}

# ── Deploy OMF animations ────────────────────────────────────────────────────

$OmfSrc = Join-Path $Root "xrRazom\gamedata\meshes\actors\modded_stalker_animations"
if ((Test-Path $OmfSrc) -and (-not $NoDeploy)) {
    foreach ($gd in $DeployDatas) {
        $OmfDst = Join-Path $gd "meshes\actors\modded_stalker_animations"
        if (-not (Test-Path $OmfDst)) {
            New-Item -Path $OmfDst -ItemType Directory -Force | Out-Null
        }
        Copy-Item (Join-Path $OmfSrc "*") $OmfDst -Force
        Write-Host "  [$(Get-InstallLabel $gd)] OMF animations deployed." -ForegroundColor Gray
    }
}

# ── Stage the deployable (-Zip zips it, -Release leaves it on disk) ──────────

if ($Zip -or $Release) {
    if ($ZipLabel) {
        $label = $ZipLabel
    } else {
        $label = (& git -C $Root rev-parse --short HEAD 2>$null)
        if ($LASTEXITCODE -ne 0 -or -not $label) {
            $label = Get-Date -Format "yyyyMMdd-HHmmss"   # not a git checkout
        }
    }
    $cfgTag   = if ($All) { "all" } else { $Config }
    $zipName  = "xrRazom-$cfgTag-$label.zip"
    $zipDir   = if ($NoDeploy) { Join-Path $Root "_build" } else { Split-Path $Root -Parent }
    $zipOut   = Join-Path $zipDir $zipName
    $stage    = if ($Release) { Join-Path $Root "_build\_release" } else { Join-Path $Root "_build\_zip" }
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
        if (Test-Path $s) {
            Copy-Item $s $stageBin -Force
        } elseif ($NoDeploy) {
            # CI must not ship a zip without the networking runtime
            throw "Networking runtime missing from ${XrrBinDir}: $f"
        } else {
            Write-Host "  WARNING: $f not found in $XrrBinDir - zip will lack it." -ForegroundColor Yellow
        }
    }

    # MCM gamedata (scripts + configs + textures) — opt-in, but a release build
    # always ships it, same rule as the third-party db0s above.
    if ($MCM -or $NoDeploy) {
        if (-not (Test-Path $McmGamedata)) { throw "MCM requested but not found: $McmGamedata" }
        # -Release keeps MCM out of gamedata\ so release.ps1 can put it in the Full
        # bundle only; -Zip merges it in place, as before.
        $mcmDest = if ($Release) { Join-Path $stage "_optional\mcm" } else { $stageGd }
        if (-not (Test-Path $mcmDest)) { New-Item -Path $mcmDest -ItemType Directory -Force | Out-Null }
        Copy-Item (Join-Path $McmGamedata "*") $mcmDest -Recurse -Force
    } else {
        Write-Host "  MCM not requested (-MCM) - zip will ship without it." -ForegroundColor Yellow
    }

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

    if ($NoDeploy) {
        # Take every .db0 staged in _build\_db this run (engine gamedata + the
        # third-party mod db0s packed fresh from "3rd party mods\" sources).
        $dbs = @(Get-ChildItem (Join-Path $LocalDbDir "*.db0") -ErrorAction SilentlyContinue)
        if ($dbs.Count -eq 0) {
            Write-Host "  WARNING: no .db0 files in $LocalDbDir - zip will lack db/mods." -ForegroundColor Yellow
        }
        foreach ($db in $dbs) {
            Write-Host "  Staging $($db.Name) ..." -ForegroundColor Gray
            Copy-Item $db.FullName (Join-Path $stageDb $db.Name) -Force
        }
    } else {
        # Optional third-party mods — packed db/mods archives (reuse what the deploy
        # step just produced in the host install; may be stale under -SkipGamedata).
        foreach ($opt in @(
                @{ On = $FDDA;  Db = $FddaDbName },
                @{ On = $UA;    Db = $UaDbName },
                @{ On = $XrMPE; Db = $XrmpeDbName })) {
            if ($opt.On) {
                $src = Join-Path $GameMods $opt.Db
                if (Test-Path $src) {
                    Write-Host "  Staging $($opt.Db) ..." -ForegroundColor Gray
                    Copy-Item $src (Join-Path $stageDb $opt.Db) -Force
                } else {
                    Write-Host "  WARNING: packed $($opt.Db) not found - run without -SkipGamedata first." -ForegroundColor Yellow
                }
            }
        }

        # Engine gamedata DB - from the last successful pack (may be stale if -SkipGamedata)
        if (Test-Path $DbOut) {
            Copy-Item $DbOut (Join-Path $stageDb "00_modded_exes_gamedata.db0") -Force
        } else {
            Write-Host "  WARNING: no $DbOut on disk - zip will lack engine gamedata DB." -ForegroundColor Yellow
        }
    }

    if ($Release) {
        # Left on disk: release.ps1 reads this tree.
        Write-Host "  -> $stage" -ForegroundColor Green
    } else {
        Write-Host "  Compressing -> $zipOut" -ForegroundColor Gray
        New-ZipFromDirectory $stage $zipOut

        Remove-Item $stage -Recurse -Force

        Write-Host "  -> $zipOut" -ForegroundColor Green
    }
}

Write-Host "`nDone." -ForegroundColor Green
