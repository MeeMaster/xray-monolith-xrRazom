<#
.SYNOPSIS
    Build and deploy xrRazom into the GAMMA (MO2) test environment.

.DESCRIPTION
    The GAMMA deploy model differs fundamentally from build.ps1's vanilla installs:

    HOST = the real GAMMA install: MO2 at D:\GAMMA (USVFS), gamePath D:\Anomaly.
      - exes + networking DLLs -> D:\Anomaly\bin        (exes load outside the VFS)
      - repo-root gamedata\    -> D:\Anomaly\gamedata   (LOOSE, merge/overwrite): our
        engine's modded-exes companion scripts are newer than the copies GAMMA ships
        loose in the same place (callbacks_gameobject etc.), so they must replace
        them — but as loose files they still lose to every MO2 mod, which is exactly
        right: GAMMA mods that deliberately override companion names (scopeRadii,
        fakelens, sim_squad_scripted, item_weapon) keep winning. No MO2 entry, no
        priority juggling — same layout GAMMA itself uses for the companion.
      - xrRazom\gamedata       -> D:\GAMMA\mods\xrRazom Co-op\gamedata, registered at
        TOP modlist priority so our overrides (ui_main_menu, tasks_stash, ...) win.
        This is the single MO2 entry an end user has to manage.
      - optional add-ons (-UA / -XrMPE) -> their own MO2 mods, so users can toggle
        them: "xrRazom UA Localization", "xrRazom xrMPE Animations".
      The co-op modlist entry is ensured idempotently on every run — the GAMMA
      launcher's "Install/Update" resets the modlist by design, and re-running this
      script self-heals it (it also restores original exes + loose companion files;
      re-running heals those too).

    PEER = a flattened install at D:\Games\Anomaly GAMMA Peer, launched directly
    WITHOUT MO2 (a second full GAMMA does not fit on disk, and one MO2 instance
    cannot drive two game processes). The flatten materializes the USVFS merge
    once: for every gamedata relpath the highest-priority enabled mod's copy wins
    (mods shadow the loose base gamedata, MO2 overwrite\ shadows everything).
    Files are NTFS hardlinks (same volume), so the ~130 GB mod set costs only
    filesystem metadata; appdata is a real copy because the peer writes there
    (logs, saves, user.ltx) and a hardlink would write through into the host
    install. A wrong/stale flatten cannot silently desync a session: the HELLO
    config fingerprint (CRC32 over merged pSettings) hard-rejects the peer at
    join.

    User always triggers the build manually — this script's build stage mirrors
    build.ps1 and is skipped with -SkipBuild for script-only changes.

.PARAMETER Config
    Solution configuration to build. Default: DX11-AVX.

.PARAMETER All
    Build every standard configuration instead of a single one.

.PARAMETER SkipBuild
    Skip MSBuild and only run the deploy stages.

.PARAMETER SkipFlatten
    Keep the existing peer flatten; only overlay xrRazom's own gamedata (and bin
    runtime) onto the peer — the fast path for script iteration. Our co-op mod is
    top priority, so a direct overlay always matches what a full flatten would
    resolve. Run a FULL flatten (no switch) after: changing the GAMMA modlist,
    updating any GAMMA mod, changing repo-root gamedata\ or the UA/xrMPE sources,
    or deleting one of our override scripts (the quick prune only covers
    xrr_*.script).

.PARAMETER SkipModlist
    Do not touch D:\GAMMA\profiles\<profile>\modlist.txt.

.PARAMETER UA
    Also deploy the Ukrainian localization ("3rd party mods\UA localization") as
    MO2 mod "xrRazom UA Localization" and enable it. Additive text\ukr tables only;
    does not change the game language and does not affect the config fingerprint.
    Without the switch, a previously deployed copy keeps whatever enabled state the
    user set in MO2.

.PARAMETER XrMPE
    Also deploy "xrMPE Animations (Anomaly-GAMMA VOL1.2)" as MO2 mod "xrRazom xrMPE
    Animations" and enable it. GLOBAL third-person animation + movement/weapon-pos
    LTX overhaul — it competes with GAMMA's own animation stack and changes the
    config fingerprint, so every session member needs the same state. Off by
    default; same keep-user-state rule as -UA.

.PARAMETER Zip
    Also produce xrRazom-GAMMA-<Config>-<ZipLabel>.zip in the repo's parent folder:
    Anomaly\ (bin exes/DLLs + loose companion gamedata, copied into the game folder)
    + "GAMMA mods"\ (the co-op MO2 mod, plus UA/xrMPE mods when those switches are
    on) + README.txt with the two-step install guide. Staged fresh from repo
    sources.

.PARAMETER ZipLabel
    Optional label for the -Zip artifact name. Defaults to a timestamp.

.PARAMETER ProfileName
    MO2 profile whose modlist drives registration + flatten. Default: G.A.M.M.A

.PARAMETER Remote
    Also run the host deploy against the GAMMA install on the second test machine
    over SMB (MO2 \\192.168.88.210\d\GAMMA, gamePath \\192.168.88.210\d\Anomaly):
    exes + runtime DLLs, loose companion gamedata, the co-op MO2 mod (+ UA/xrMPE
    when switched), and the same idempotent modlist registration. Missing remote
    paths are a hard error. The peer flatten stays local — the remote machine
    launches its own GAMMA through its own MO2.

.EXAMPLE
    .\build_gamma.ps1                       # full: build + host deploy + full peer flatten
    .\build_gamma.ps1 -SkipBuild            # deploy + full peer flatten
    .\build_gamma.ps1 -SkipBuild -SkipFlatten     # script-only iteration (fast)
    .\build_gamma.ps1 -SkipBuild -UA        # + Ukrainian localization mod
    .\build_gamma.ps1 -SkipBuild -SkipFlatten -Remote   # + second machine
    .\build_gamma.ps1 -Zip -ZipLabel v0.9   # release artifact

.NOTES
    Machine-specific paths live in build.local.ps1 next to this script — the same
    file build.ps1 reads, see the "Machine configuration" block below for the
    settable names. It is gitignored and dot-sourced when present, so a checkout
    on a different box overrides only the lines that differ.
#>
param(
    [string] $Config = "DX11-AVX",
    [switch] $All,
    [switch] $SkipBuild,
    [switch] $Force,
    [switch] $SkipFlatten,
    [switch] $SkipModlist,
    [switch] $UA,
    [switch] $XrMPE,
    [switch] $Zip,
    [switch] $Remote,
    [string] $ZipLabel = "",
    [string] $ProfileName = "G.A.M.M.A"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# ── Machine configuration ────────────────────────────────────────────────────
# Defaults describe the primary dev machine. build.local.ps1 (gitignored, next to
# this script — shared with build.ps1) is dot-sourced right after and overrides
# only what differs, so a second machine costs one small file instead of a forked
# copy of this script.

$GammaRoot       = "D:\GAMMA"                     # MO2 root
$GameRoot        = "D:\Anomaly"                   # MO2 gamePath (matches ModOrganizer.ini)
$GammaPeerRoot   = "D:\Games\Anomaly GAMMA Peer"  # peer launches from here, no MO2
$RemoteGammaRoot = "\\192.168.88.210\d\GAMMA"     # -Remote: second machine, over SMB
$RemoteGameRoot  = "\\192.168.88.210\d\Anomaly"
$MSBuildPath     = ""                             # pin an MSBuild.exe; empty = auto-discover

$LocalConfig = Join-Path $PSScriptRoot "build.local.ps1"
if (Test-Path -LiteralPath $LocalConfig) {
    . $LocalConfig
    Write-Host "Machine config: $LocalConfig" -ForegroundColor DarkGray
}

# ── Paths ────────────────────────────────────────────────────────────────────

$Root       = $PSScriptRoot                            # xray-monolith-xrRazom/
$Sln        = Join-Path $Root "src\engine.sln"
$BuildOut   = Join-Path $Root "_build\_game\bin_dbg"
$XrrBinDir  = Join-Path $Root "xrRazom\bin"
$XrrGamedata    = Join-Path $Root "xrRazom\gamedata"   # co-op mod content
$EngineGamedata = Join-Path $Root "gamedata"           # modded-exes companion content
$ThirdPartyMods = Join-Path $Root "3rd party mods"
$UaGamedata     = Join-Path $ThirdPartyMods "UA localization\gamedata"
$XrmpeGamedata  = Join-Path $ThirdPartyMods "xrMPE Animations (Anomaly-GAMMA VOL1.2)\gamedata"

$GameBin    = Join-Path $GameRoot "bin"
$GameGd     = Join-Path $GameRoot "gamedata"
$ModsDir    = Join-Path $GammaRoot "mods"
$Modlist    = Join-Path $GammaRoot "profiles\$ProfileName\modlist.txt"

$CoopModName  = "xrRazom Co-op"
$UaModName    = "xrRazom UA Localization"
$XrmpeModName = "xrRazom xrMPE Animations"
# Pre-2026-07-19 layout shipped the companion as its own MO2 mod; now it goes loose.
$ObsoleteExesModName = "xrRazom Modded Exes Gamedata"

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
$RuntimeDlls = @("steam_api64.dll", "steam_appid.txt", "GameNetworkingSockets.dll")

# Fast hardlink creation (New-Item -ItemType HardLink is ~10x slower over 75k files).
# A type can never be unloaded, so a re-run in the same session must skip it.
if (-not ('Win32.Hardlink' -as [type])) {
Add-Type -Namespace Win32 -Name Hardlink -MemberDefinition @'
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool CreateHardLink(string lpFileName, string lpExistingFileName, IntPtr lpSecurityAttributes);
'@
}

# MCM's option cache, shipped by GAMMA as a mod but rewritten by the game at
# runtime - the one gamedata file the peer must own outright.
$McmStore = "configs\axr_options.ltx"

# Point the peer's co-op nickname at $nick. Latin-1 round-trips every byte
# unchanged, so the rest of the file survives whatever encoding it really is.
# The store is appdata\user.ltx, written by cfg_save as bare "<cvar> <value>"
# lines; a missing line just means the compiled default, which is the normal
# state on a peer that has never opened Options.
function Set-PeerNickname([string]$store, [string]$nick) {
    if (-not (Test-Path -LiteralPath $store)) { return }
    $enc = [Text.Encoding]::GetEncoding(28591)
    $txt = [IO.File]::ReadAllText($store, $enc)
    # [^\r\n] rather than .*$ - in multiline mode $ sits before the \n, so .*
    # would swallow the \r and silently rewrite that one line's ending.
    $rx = '(?m)^(xrr_player_name[ \t]+)[^\r\n]*'
    if ([regex]::IsMatch($txt, $rx)) {
        $new = [regex]::Replace($txt, $rx, ('${1}' + $nick))
    } else {
        if ($txt -and -not $txt.EndsWith("`n")) { $txt += "`r`n" }
        $new = $txt + "xrr_player_name $nick`r`n"
    }
    if ($new -ne $txt) { [IO.File]::WriteAllText($store, $new, $enc) }
    Write-Host "  peer nickname set to `"$nick`"" -ForegroundColor Gray
}

function Copy-Robocopy([string]$src, [string]$dst, [string[]]$extraArgs, [string]$what) {
    & robocopy $src $dst @extraArgs /NJH /NJS /NDL /NFL /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($what): exit $LASTEXITCODE" }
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

# ── Sanity checks ────────────────────────────────────────────────────────────

foreach ($p in @($GammaRoot, $GameRoot, $ModsDir, $Modlist)) {
    if (-not (Test-Path -LiteralPath $p)) { throw "GAMMA environment path missing: $p" }
}
if ((Split-Path $GammaRoot -Qualifier) -ne (Split-Path $GammaPeerRoot -Qualifier)) {
    throw "Peer root must be on the same volume as $GammaRoot (hardlinks)."
}
if ($Remote) {
    foreach ($p in @($RemoteGammaRoot, $RemoteGameRoot,
                     (Join-Path $RemoteGammaRoot "mods"),
                     (Join-Path $RemoteGammaRoot "profiles\$ProfileName\modlist.txt"))) {
        if (-not (Test-Path -LiteralPath $p)) { throw "Remote GAMMA path missing: $p" }
    }
}

# ── Build (mirrors build.ps1) ────────────────────────────────────────────────

function Build-Config([string]$cfg) {
    if ($Force) {
        Write-Host "`nForce: deleting intermediate .obj files for $cfg ..." -ForegroundColor Yellow
        $intDir = Join-Path $Root "_build\intermediate\Release-AVX"
        foreach ($proj in @("xrGame", "xrRazom")) {
            $dir = Join-Path $intDir $proj
            if (Test-Path $dir) { Get-ChildItem $dir -Filter "*.obj" | Remove-Item -Force }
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
    if ($All) { foreach ($cfg in $AllConfigs) { Build-Config $cfg } }
    else {
        if (-not $ExeMap.ContainsKey($Config)) { throw "Unknown config '$Config'. Valid: $($ExeMap.Keys -join ', ')" }
        Build-Config $Config
    }
}

$cfgsToDeploy = if ($All) { $AllConfigs } else { @($Config) }

# ── Host deploy ──────────────────────────────────────────────────────────────
# One GAMMA environment = MO2 root + gamePath. The local install is always
# deployed; -Remote runs the identical sequence against the second machine.

# modlist.txt: first mod line = HIGHEST priority (wins conflicts), '+' = enabled.
# Co-op mod is always forced enabled at the top. Optional mods are forced enabled
# when their switch is passed; otherwise whatever state the user set in MO2 is
# left untouched (stale lines whose folder is gone get dropped).
function Set-Modlist([string]$modlist, [string]$modsDir, [string]$label) {
    $out = New-Object System.Collections.Generic.List[string]
    $inserted = $false
    foreach ($l in [System.IO.File]::ReadAllLines($modlist)) {
        if ($l -in @("+$CoopModName", "-$CoopModName", "+$ObsoleteExesModName", "-$ObsoleteExesModName")) { continue }
        $out.Add($l)
        if (-not $inserted -and $l -match '^#') {       # right below MO2's header comment
            $out.Add("+$CoopModName")
            $inserted = $true
        }
    }
    if (-not $inserted) { $out.Insert(0, "+$CoopModName") }

    foreach ($opt in @(
            @{ Name = $UaModName;    On = [bool]$UA },
            @{ Name = $XrmpeModName; On = [bool]$XrMPE })) {
        $idx = $out.IndexOf("+$($opt.Name)")
        if ($idx -lt 0) { $idx = $out.IndexOf("-$($opt.Name)") }
        if ($opt.On) {
            if ($idx -ge 0) { $out[$idx] = "+$($opt.Name)" }
            else { $out.Insert($out.IndexOf("+$CoopModName") + 1, "+$($opt.Name)") }
        } elseif ($idx -ge 0 -and -not (Test-Path -LiteralPath (Join-Path $modsDir $opt.Name))) {
            $out.RemoveAt($idx)
        }
    }

    if (-not (Test-Path "$modlist.xrr-backup")) { Copy-Item $modlist "$modlist.xrr-backup" }
    [System.IO.File]::WriteAllLines($modlist, $out, (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "  [$label] modlist: +$CoopModName (top)$(if ($UA) { ", +$UaModName" })$(if ($XrMPE) { ", +$XrmpeModName" })" -ForegroundColor Gray
}

function Deploy-GammaEnv([string]$gammaRoot, [string]$gameRoot, [string]$label) {
    $binDir  = Join-Path $gameRoot "bin"
    $looseGd = Join-Path $gameRoot "gamedata"
    $modsDir = Join-Path $gammaRoot "mods"

    foreach ($cfg in $cfgsToDeploy) {
        $exeName = $ExeMap[$cfg]
        $src = Join-Path $BuildOut $exeName
        if (Test-Path $src) {
            Write-Host "  [$label bin] $exeName" -ForegroundColor Gray
            Copy-Item $src (Join-Path $binDir $exeName) -Force
        } else {
            Write-Host "  WARNING: built exe not found for ${cfg}: $src" -ForegroundColor Yellow
        }
    }
    foreach ($f in $RuntimeDlls) {
        $s = Join-Path $XrrBinDir $f
        if (Test-Path $s) { Copy-Item $s $binDir -Force }
        else { Write-Host "  WARNING: $f not found in $XrrBinDir" -ForegroundColor Yellow }
    }

    # Companion gamedata: loose merge over the copies GAMMA ships in the same place.
    # NOT /MIR - the loose gamedata also holds GAMMA's own base files (levels, shaders...).
    Write-Host "  [$label loose] modded-exes companion gamedata" -ForegroundColor Gray
    Copy-Robocopy $EngineGamedata $looseGd @("/E") "companion gamedata"

    # MO2 mod folders. /MIR keeps them exact mirrors of the repo (stale files pruned).
    Write-Host "  [$label MO2 mod] $CoopModName" -ForegroundColor Gray
    Copy-Robocopy $XrrGamedata (Join-Path (Join-Path $modsDir $CoopModName) "gamedata") @("/MIR") $CoopModName

    foreach ($opt in @(
            @{ On = [bool]$UA;    Name = $UaModName;    Src = $UaGamedata },
            @{ On = [bool]$XrMPE; Name = $XrmpeModName; Src = $XrmpeGamedata })) {
        if (-not $opt.On) { continue }
        if (-not (Test-Path -LiteralPath $opt.Src)) { throw "$($opt.Name) requested but source missing: $($opt.Src)" }
        Write-Host "  [$label MO2 mod] $($opt.Name)" -ForegroundColor Gray
        Copy-Robocopy $opt.Src (Join-Path (Join-Path $modsDir $opt.Name) "gamedata") @("/MIR") $opt.Name
    }

    # One-time migration from the two-entry layout
    $obsoleteDir = Join-Path $modsDir $ObsoleteExesModName
    if (Test-Path -LiteralPath $obsoleteDir) {
        Remove-Item -LiteralPath $obsoleteDir -Recurse -Force
        Write-Host "  [$label] removed obsolete MO2 mod '$ObsoleteExesModName' (companion is loose now)" -ForegroundColor DarkYellow
    }

    if ($SkipModlist) {
        Write-Host "  [$label] Skipping modlist registration (-SkipModlist)" -ForegroundColor DarkYellow
    } else {
        Set-Modlist (Join-Path $gammaRoot "profiles\$ProfileName\modlist.txt") $modsDir $label
    }
}

# Only the local MO2 is detectable; a remote one open on the other machine would
# rewrite its modlist.txt on exit just the same, hence the warning.
if (-not $SkipModlist) {
    $mo2Running = $null
    try { $mo2Running = Get-Process -Name "ModOrganizer" -ErrorAction Stop } catch {}
    if ($mo2Running) {
        throw "ModOrganizer is running - it would overwrite modlist.txt on exit. Close it and re-run (or use -SkipModlist)."
    }
    if ($Remote) {
        Write-Host "`nNOTE: close ModOrganizer on the remote machine too - it cannot be detected from here." -ForegroundColor Yellow
    }
}

Write-Host "`nDeploying to GAMMA host ..." -ForegroundColor Cyan
Deploy-GammaEnv $GammaRoot $GameRoot "host"

if ($Remote) {
    Write-Host "`nDeploying to remote GAMMA ($RemoteGameRoot) ..." -ForegroundColor Cyan
    Deploy-GammaEnv $RemoteGammaRoot $RemoteGameRoot "remote"
}

# ── Peer flatten ─────────────────────────────────────────────────────────────

function New-HardLinkTree([string]$srcRoot, [string]$dstRoot) {
    # Hardlink every file under srcRoot to the same relpath under dstRoot.
    $files = [System.IO.Directory]::EnumerateFiles($srcRoot, "*", [System.IO.SearchOption]::AllDirectories)
    $linked = 0; $copied = 0
    foreach ($f in $files) {
        $rel = $f.Substring($srcRoot.Length + 1)
        $dst = Join-Path $dstRoot $rel
        $dir = [System.IO.Path]::GetDirectoryName($dst)
        [void][System.IO.Directory]::CreateDirectory($dir)
        if ([Win32.Hardlink]::CreateHardLink($dst, $f, [IntPtr]::Zero)) { $linked++ }
        else { Copy-Item -LiteralPath $f -Destination $dst -Force; $copied++ }
    }
    return @($linked, $copied)
}

function Get-EnabledMods {
    # Returns enabled, non-separator mod names in LOW -> HIGH priority order
    # (modlist.txt is stored HIGH -> LOW, so reverse it).
    $names = @(foreach ($l in [System.IO.File]::ReadAllLines($Modlist)) {
        if ($l -match '^\+(.+)$' -and $l -notmatch '_separator$') { $Matches[1] }
    })
    [array]::Reverse($names)
    return $names
}

if ($SkipFlatten) {
    # Fast path: overlay only what this repo owns. Co-op mod is top priority, so a
    # direct overlay is always identical to a full re-flatten of those paths.
    Write-Host "`nPeer quick overlay (-SkipFlatten) ..." -ForegroundColor Cyan
    $peerGd = Join-Path $GammaPeerRoot "gamedata"
    if (-not (Test-Path $peerGd)) { throw "No peer flatten at $peerGd - run once without -SkipFlatten first." }

    Copy-Robocopy $XrrGamedata $peerGd @("/E") "peer overlay"

    # Prune xrr_* scripts we deleted from the repo (other stale overrides need a full flatten)
    $repoScripts = @{}
    foreach ($f in Get-ChildItem (Join-Path $XrrGamedata "scripts\*.script")) { $repoScripts[$f.Name] = $true }
    foreach ($f in Get-ChildItem (Join-Path $peerGd "scripts\xrr_*.script") -ErrorAction SilentlyContinue) {
        if (-not $repoScripts.ContainsKey($f.Name)) {
            Remove-Item $f.FullName -Force
            Write-Host "    - pruned $($f.Name)" -ForegroundColor DarkYellow
        }
    }
    Copy-Robocopy $GameBin (Join-Path $GammaPeerRoot "bin") @("/MIR") "peer bin"
    Write-Host "  peer overlay done." -ForegroundColor Gray
} else {
    Write-Host "`nFlattening peer install -> $GammaPeerRoot ..." -ForegroundColor Cyan
    $sw = [System.Diagnostics.Stopwatch]::StartNew()

    if (Test-Path $GammaPeerRoot) { Remove-Item $GammaPeerRoot -Recurse -Force }
    New-Item -Path $GammaPeerRoot -ItemType Directory -Force | Out-Null

    # Root files (fsgame.ltx etc.) - real copies, tiny
    Get-ChildItem $GameRoot -File | Copy-Item -Destination $GammaPeerRoot -Force

    # bin: real copy (exes get replaced independently per install later on)
    Copy-Robocopy $GameBin (Join-Path $GammaPeerRoot "bin") @("/MIR") "peer bin"

    # db / tools: hardlink clones (read-only at runtime, reads shared)
    foreach ($d in @("db", "tools")) {
        $src = Join-Path $GameRoot $d
        if (Test-Path $src) {
            Write-Host "  cloning $d\ ..." -ForegroundColor Gray
            $r = New-HardLinkTree $src (Join-Path $GammaPeerRoot $d)
            Write-Host "    $($r[0]) linked, $($r[1]) copied" -ForegroundColor DarkGray
        }
    }

    # appdata: real copy - the peer writes here (logs, saves, user.ltx), and a
    # hardlink would write through into the host install.
    # xrrazom_lan_id.bin is the install's network identity in GNS (no-Steam) mode;
    # copying the host's makes the peer claim the host's id, and the host then
    # drops its own join as a self-connection. Exclude it so the peer mints a
    # fresh one on first launch.
    $srcAppdata = Join-Path $GameRoot "appdata"
    if (Test-Path $srcAppdata) {
        Copy-Robocopy $srcAppdata (Join-Path $GammaPeerRoot "appdata") `
            @("/E", "/XF", "xrrazom_lan_id.bin") "peer appdata"
    }

    # gamedata: materialize the USVFS merge.
    # Layers low -> high: loose base gamedata (incl. our companion files), enabled
    # mods (low -> high priority), MO2 overwrite folder. Later layers overwrite
    # earlier keys; hashtable keys are case-insensitive, matching NTFS/VFS
    # semantics. MO2-hidden files (*.mohidden) do not participate.
    Write-Host "  resolving gamedata winners ..." -ForegroundColor Gray
    $win = @{}
    $layers = New-Object System.Collections.Generic.List[string]
    $layers.Add($GameGd)
    foreach ($m in Get-EnabledMods) {
        $gd = Join-Path (Join-Path $ModsDir $m) "gamedata"
        if (Test-Path -LiteralPath $gd) { $layers.Add($gd) }
    }
    $ow = Join-Path $GammaRoot "overwrite\gamedata"
    if (Test-Path $ow) { $layers.Add($ow) }

    foreach ($layer in $layers) {
        foreach ($f in [System.IO.Directory]::EnumerateFiles($layer, "*", [System.IO.SearchOption]::AllDirectories)) {
            if ($f.EndsWith(".mohidden", [System.StringComparison]::OrdinalIgnoreCase)) { continue }
            $win[$f.Substring($layer.Length + 1)] = $f
        }
    }

    Write-Host "  materializing $($win.Count) files ..." -ForegroundColor Gray
    $peerGd = Join-Path $GammaPeerRoot "gamedata"
    $linked = 0; $copied = 0
    foreach ($e in $win.GetEnumerator()) {
        $dst = Join-Path $peerGd $e.Key
        $dir = [System.IO.Path]::GetDirectoryName($dst)
        [void][System.IO.Directory]::CreateDirectory($dir)
        # Hardlinks are safe only because gamedata is read-only at runtime. The
        # MCM store is the exception - the game rewrites it - and a shared inode
        # would make every MCM change on either machine rewrite the other's
        # settings, in both directions.
        if ($e.Key -eq $McmStore) {
            Copy-Item -LiteralPath $e.Value -Destination $dst -Force; $copied++
        }
        elseif ([Win32.Hardlink]::CreateHardLink($dst, $e.Value, [IntPtr]::Zero)) { $linked++ }
        else { Copy-Item -LiteralPath $e.Value -Destination $dst -Force; $copied++ }
    }

    # The peer's appdata is a real copy of the host's, so it arrives carrying the
    # host's co-op nickname - and the host rejects a peer whose nickname matches
    # its own. Give the peer a distinct one here rather than leaving a manual
    # rename that has to be redone after every flatten.
    Set-PeerNickname (Join-Path $GammaPeerRoot "appdata\user.ltx") "Peer"
    $sw.Stop()
    Write-Host ("  flatten done: {0} linked, {1} copied, {2} layers, {3:N0}s" -f $linked, $copied, $layers.Count, $sw.Elapsed.TotalSeconds) -ForegroundColor Gray
}

# ── Zip artifact ─────────────────────────────────────────────────────────────
# End-user layout: "Anomaly" merges into the game folder (mandatory anyway for the
# exes; the companion gamedata rides along), "GAMMA mods" holds the MO2 entries.

if ($Zip) {
    $label   = if ($ZipLabel) { $ZipLabel } else { Get-Date -Format "yyyyMMdd-HHmmss" }
    $cfgTag  = if ($All) { "all" } else { $Config }
    $zipOut  = Join-Path (Split-Path $Root -Parent) "xrRazom-GAMMA-$cfgTag-$label.zip"
    $stage   = Join-Path $Root "_build\_zip_gamma"
    $stageBin  = Join-Path $stage "Anomaly\bin"
    $stageGd   = Join-Path $stage "Anomaly\gamedata"
    $stageMods = Join-Path $stage "GAMMA mods"

    Write-Host "`nStaging GAMMA zip ..." -ForegroundColor Cyan
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    New-Item -Path $stageBin -ItemType Directory -Force | Out-Null

    foreach ($cfg in $cfgsToDeploy) {
        $exeName = $ExeMap[$cfg]
        $src = Join-Path $BuildOut $exeName
        if (Test-Path $src) { Copy-Item $src (Join-Path $stageBin $exeName) -Force }
        else { Write-Host "  WARNING: built exe not found for ${cfg}: $src" -ForegroundColor Yellow }
    }
    foreach ($f in $RuntimeDlls) {
        $s = Join-Path $XrrBinDir $f
        if (Test-Path $s) { Copy-Item $s $stageBin -Force }
        else { Write-Host "  WARNING: $f not found in $XrrBinDir - zip will lack it." -ForegroundColor Yellow }
    }

    Copy-Robocopy $EngineGamedata $stageGd @("/E") "zip companion"
    Copy-Robocopy $XrrGamedata (Join-Path (Join-Path $stageMods $CoopModName) "gamedata") @("/E") "zip co-op mod"
    if ($UA)    { Copy-Robocopy $UaGamedata    (Join-Path (Join-Path $stageMods $UaModName)    "gamedata") @("/E") "zip UA mod" }
    if ($XrMPE) { Copy-Robocopy $XrmpeGamedata (Join-Path (Join-Path $stageMods $XrmpeModName) "gamedata") @("/E") "zip xrMPE mod" }

    [System.IO.File]::WriteAllText((Join-Path $stage "README.txt"), @"
xrRazom co-op - GAMMA edition
=============================

Install (2 steps):

1. Open the "Anomaly" folder from this zip and copy its contents into your
   Anomaly game folder (the folder GAMMA's Mod Organizer 2 uses as game path,
   e.g. C:\Anomaly). Merge folders and overwrite files when asked. This
   installs the co-op executables and updates the engine's companion scripts
   to the version those executables need.

2. Copy the folder(s) inside "GAMMA mods" into your GAMMA "mods" folder
   (e.g. C:\GAMMA\mods). Then in Mod Organizer 2: press F5 to refresh, tick
   "xrRazom Co-op" to enable it, and drag it to the very BOTTOM of the
   left-hand list (highest priority, so its files win).
   Optional add-ons, enable only if you want them:
     - "xrRazom UA Localization"  (Ukrainian text)
     - "xrRazom xrMPE Animations" (third-person animation overhaul; all
       players in a session must have the same state)

Play: launch the game through Mod Organizer 2 as usual. "Host" and "Join"
appear in the main menu.

Notes:
- After a GAMMA launcher "Install / Update" repeat both steps - the launcher
  restores the original executables and resets the mod list.
- Everyone in a session needs the same GAMMA mod setup: the game compares a
  config fingerprint on join and refuses mismatched installs.
"@)

    Write-Host "  Compressing -> $zipOut" -ForegroundColor Gray
    New-ZipFromDirectory $stage $zipOut
    Remove-Item $stage -Recurse -Force
    Write-Host "  -> $zipOut" -ForegroundColor Green
}

Write-Host "`nDone." -ForegroundColor Green
Write-Host "Host:  launch GAMMA through MO2 (profile '$ProfileName'). Gate: Host/Join buttons in main menu." -ForegroundColor Green
Write-Host "Peer:  launch $GammaPeerRoot\bin\<exe> directly (no MO2)." -ForegroundColor Green
if ($Remote) {
    Write-Host "Remote: launch GAMMA through its own MO2 on 192.168.88.210 (profile '$ProfileName')." -ForegroundColor Green
}

exit 0   # don't leak the last robocopy's exit code (1 = "files copied") as ours
