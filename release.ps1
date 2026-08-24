<#
.SYNOPSIS
    Assemble the public xrRazom release: Slim and/or Full-Bundle zips, for the
    single-threaded engine, the multi-threaded one, or both together.

.DESCRIPTION
    Combiner, not a builder: it prepares the MT worktree if needed, drives
    "build.ps1 -Release" in the worktrees the chosen variant needs, then composes
    the staged trees into zips. Everything about *what a deployable contains*
    lives in build.ps1's staging block; this script only decides what goes into
    which bundle.

    Under -Variant All the two worktree builds run in parallel, each logging to
    <tree>\_build\_release_build.log (follow one with Get-Content -Wait); a
    failure prints that tail. A single-worktree build runs inline instead, so it
    streams to the console.

    Bundle composition - the base is identical, so a Full player and a Slim
    player produce the same co-op config fingerprint and can play together:

      both   bin\ (8 exes + networking DLLs), gamedata\ (xrRazom),
             db\mods\00_modded_exes_gamedata.db0, db\mods\12_xrmpe_anims_gamedata.db0
      Full + db\mods\10_fdda_gamedata.db0, db\mods\11_ua_localization_gamedata.db0,
             and MCM merged into gamedata\

    xrMPE ships in BOTH on purpose: it is the only optional mod whose LTX reaches
    the merged pSettings that the fingerprint hashes (its mod_system_*.ltx files),
    so omitting it from one bundle would leave the two bundles unable to connect.
    FDDA, UA and MCM read their own .ltx through ini_file() or ship XML only, so
    they leave the fingerprint alone.

.PARAMETER Version
    Release version, matching XRR_MOD_VERSION in xrr_net_handshake.cpp. Every
    worktree in play is checked against it; a mismatch is a hard error, so a
    release cannot be cut from a tree that was never version-bumped.

.PARAMETER Variant
    Which engine ships. Default: All.
      All - ST exes in bin\, MT exes alongside in MT\bin\. Builds both worktrees.
      ST  - ST exes in bin\, no MT\ folder. The MT worktree is never touched.
      MT  - MT exes in bin\, no MT\ folder; everything comes from the MT
            worktree, so the ST engine is not built at all.
    ST and MT are name-suffixed (xrRazom-1.3-Slim-MT.zip); All is not, because it
    is the complete artifact.

.PARAMETER Bundle
    Which bundles to produce. Default: All (both).
      All | Slim | Full

.PARAMETER Config
    Build only this solution configuration (e.g. DX11-AVX) instead of all eight.
    A test seam: the zips are real but carry one exe, so they are marked
    "(partial)" in xrRazom-release.txt and the config lands in the file name.
    Never use it for an actual release.

.PARAMETER SkipBuild
    Reuse whatever the worktrees already have staged in _build\_release\ instead
    of rebuilding. For iterating on bundle composition.

.PARAMETER OutDir
    Where the zips land. Default: _build\_release_out\ in this worktree.

.EXAMPLE
    .\release.ps1 -Version 1.3
    .\release.ps1 -Version 1.3 -Variant ST
    .\release.ps1 -Version 1.3 -Variant MT -Bundle Full
    .\release.ps1 -Version 1.3 -SkipBuild
    .\release.ps1 -Version 1.3 -Config DX11-AVX      # fast end-to-end test

.NOTES
    The MT worktree is created on demand at $MtRoot from $MtBranch, with
    submodules initialised and a generated build.local.ps1 that inherits this
    worktree's machine config and redirects $ThirdPartyMods / $XrrBinDir back
    here - none of that comes with a worktree, and those two directories are
    ~1 GB of gitignored build input not worth a second copy. $MtRoot and
    $MtBranch are themselves overridable in build.local.ps1, like every other
    per-machine path.

    Nothing here fetches, pulls or merges. A release is cut from the commits the
    worktrees are already on; the gates only refuse to ship an inconsistent pair.
    Keeping develop-mt current - and retesting it - stays a deliberate step.
#>
param(
    [Parameter(Mandatory = $true)][string] $Version,
    [ValidateSet("All", "ST", "MT")][string] $Variant = "All",
    [ValidateSet("All", "Slim", "Full")][string] $Bundle = "All",
    [string] $Config = "",
    [switch] $SkipBuild,
    [string] $OutDir = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# ── Machine configuration ────────────────────────────────────────────────────

$Root     = $PSScriptRoot
$MtRoot   = Join-Path (Split-Path $Root -Parent) "xray-monolith-xrRazom-mt"
$MtBranch = "develop-mt"

$LocalConfig = Join-Path $Root "build.local.ps1"
if (Test-Path -LiteralPath $LocalConfig) {
    . $LocalConfig
    Write-Host "Machine config: $LocalConfig" -ForegroundColor DarkGray
}

if (-not $OutDir) { $OutDir = Join-Path $Root "_build\_release_out" }

$HandshakeCpp = "src\xrGame\xrRazom\net\xrr_net_handshake.cpp"

$EngineDb = "00_modded_exes_gamedata.db0"
$FddaDb   = "10_fdda_gamedata.db0"
$UaDb     = "11_ua_localization_gamedata.db0"
$XrmpeDb  = "12_xrmpe_anims_gamedata.db0"

$SlimDbs = @($EngineDb, $XrmpeDb)
$FullDbs = @($EngineDb, $FddaDb, $UaDb, $XrmpeDb)

# Variant decides which worktrees are in play, and which one the shared half of a
# bundle (gamedata + db0s) comes from. Under -Variant MT that is the MT tree, so
# the ST engine is never built - the gates below prove the trees agree on
# everything but the exe.
$UseSt = $Variant -ne "MT"
$UseMt = $Variant -ne "ST"

# ── Helpers ──────────────────────────────────────────────────────────────────

function Get-TreeIdentity([string]$tree, [string]$label) {
    $cpp = Join-Path $tree $HandshakeCpp
    if (-not (Test-Path -LiteralPath $cpp)) { throw "$label worktree has no $HandshakeCpp - is $tree an xrRazom checkout?" }
    $text = Get-Content -Raw -LiteralPath $cpp

    $m = [regex]::Match($text, 'XRR_MOD_VERSION\s*=\s*"([^"]+)"')
    if (-not $m.Success) { throw "$label - cannot read XRR_MOD_VERSION from $cpp" }
    $modVersion = $m.Groups[1].Value

    $m = [regex]::Match($text, 'XRR_PROTOCOL_VERSION\s*=\s*(\d+)')
    if (-not $m.Success) { throw "$label - cannot read XRR_PROTOCOL_VERSION from $cpp" }
    $proto = [int]$m.Groups[1].Value

    $commit = (& git -C $tree rev-parse --short HEAD)
    if ($LASTEXITCODE -ne 0) { throw "$label - not a git checkout: $tree" }
    $branch = (& git -C $tree rev-parse --abbrev-ref HEAD)
    $dirty  = [bool](& git -C $tree status --porcelain)

    return [pscustomobject]@{
        Label      = $label
        Tree       = $tree
        ModVersion = $modVersion
        Protocol   = $proto
        Commit     = $commit
        Branch     = $branch
        Dirty      = $dirty
    }
}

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

# The MT worktree is disposable infrastructure, so it is created on demand - but
# never updated. What ships is whatever $MtBranch already points at, checked by
# the gates below; a fetch or merge here would change the release under itself.
function Initialize-MtWorktree {
    if (-not (Test-Path -LiteralPath $MtRoot)) {
        Write-Host "MT worktree missing - creating $MtRoot on $MtBranch ..." -ForegroundColor Yellow
        & git -C $Root worktree add $MtRoot $MtBranch
        if ($LASTEXITCODE -ne 0) { throw "git worktree add failed: $MtRoot ($MtBranch)" }
    }
    # A worktree gets neither the gitignored files nor the submodules. optick is
    # not optional - PROFILER_OPTICK is defined in every xrCore configuration -
    # and "3rd party mods"\ + xrRazom\bin\ are ~1 GB of build input that must be
    # shared, not copied, so the MT tree's machine config inherits this one's and
    # then redirects those two paths.
    $mtLocal = Join-Path $MtRoot "build.local.ps1"
    $marker  = "# Generated by release.ps1"
    if (-not (Test-Path -LiteralPath $mtLocal) -or
        -not (Select-String -LiteralPath $mtLocal -SimpleMatch $marker -Quiet)) {
        # No "+" inside the array literal: "," binds tighter, so $marker + "a","b"
        # would concatenate $marker with the stringified array.
        $lines = @(
            "$marker - do not hand-edit; delete it to regenerate.",
            "# The MT worktree inherits the main worktree's machine config, then shares",
            "# its gitignored bulk build inputs instead of duplicating them.")
        if (Test-Path -LiteralPath $LocalConfig) { $lines += ". `"$LocalConfig`"" }
        $lines += "`$ThirdPartyMods = `"$(Join-Path $Root '3rd party mods')`""
        $lines += "`$XrrBinDir      = `"$(Join-Path $Root 'xrRazom\bin')`""
        Set-Content -LiteralPath $mtLocal -Encoding utf8 -Value $lines
        Write-Host "  wrote the MT worktree's build.local.ps1 (shares this tree's bulk inputs)" -ForegroundColor Gray
    }
    $optick = Join-Path $MtRoot "src\3rd party\optick-git"
    if (-not (Get-ChildItem -LiteralPath $optick -Force -ErrorAction SilentlyContinue)) {
        Write-Host "  initialising submodules (optick) ..." -ForegroundColor Gray
        & git -C $MtRoot submodule update --init
        if ($LASTEXITCODE -ne 0) { throw "git submodule update --init failed in $MtRoot - the MT build needs optick." }
    }
}

# ── Identity + compatibility gates ───────────────────────────────────────────

# This worktree is always read, even under -Variant MT: it is the reference the
# MT tree is checked against.
$st = Get-TreeIdentity $Root "ST"
$mt = $null
if ($UseMt) {
    Initialize-MtWorktree
    $mt = Get-TreeIdentity $MtRoot "MT"
}

Write-Host "Variant $Variant, bundle $Bundle, version $Version" -ForegroundColor Cyan
if ($Config) {
    Write-Host "  PARTIAL BUILD: $Config only - test artifact, not a release." -ForegroundColor Yellow
}
foreach ($t in @($st, $mt)) {
    if (-not $t) { continue }
    $flag = if ($t.Dirty) { "  [DIRTY]" } else { "" }
    Write-Host ("  {0}: {1} @ {2}  mod v{3}, protocol {4}{5}" -f $t.Label, $t.Branch, $t.Commit, $t.ModVersion, $t.Protocol, $flag) -ForegroundColor Cyan
    Write-Host "      $($t.Tree)" -ForegroundColor DarkGray
    if ($t.ModVersion -ne $Version) {
        throw "$($t.Label) is at XRR_MOD_VERSION $($t.ModVersion), not $Version. Bump it in $HandshakeCpp, or pass the version it really is."
    }
    if ($t.Dirty) {
        Write-Host "      WARNING: uncommitted changes - this release will not be reproducible from $($t.Commit)." -ForegroundColor Yellow
    }
}

if ($UseMt) {
    if ($st.Protocol -ne $mt.Protocol) {
        throw "Protocol mismatch: ST is $($st.Protocol), MT is $($mt.Protocol). Merge $($st.Branch) into $MtBranch - ST and MT players must share one protocol."
    }
    # Agreeing on version, protocol and gamedata is not enough: a develop-mt that
    # is behind on src\ ships exes missing the fixes the ST exes have, under the
    # same version and protocol. Nothing downstream would catch that.
    & git -C $Root merge-base --is-ancestor $st.Commit $mt.Commit
    if ($LASTEXITCODE -ne 0) {
        $behind = (& git -C $Root rev-list --count "$($mt.Commit)..$($st.Commit)")
        throw "MT is missing $behind commit(s) from $($st.Branch) @ $($st.Commit). Merge and retest before releasing:`n    git -C $MtRoot merge $($st.Branch)"
    }
    # One gamedata ships for both exes, so the two trees have to agree on it. If
    # they ever diverge, the release would silently pair MT exes with ST scripts.
    & git -C $Root diff --quiet $st.Commit $mt.Commit -- gamedata xrRazom/gamedata
    if ($LASTEXITCODE -ne 0) {
        & git -C $Root diff --stat $st.Commit $mt.Commit -- gamedata xrRazom/gamedata
        throw "ST and MT gamedata differ (diff above). The release ships one gamedata for both exes - merge $($st.Branch) into $MtBranch first."
    }
    Write-Host "  MT contains the ST release commit; gamedata identical." -ForegroundColor DarkGray
}

# ── Build ────────────────────────────────────────────────────────────────────

$buildTrees = @()
if ($UseSt) { $buildTrees += $st }
if ($UseMt) { $buildTrees += $mt }

function Get-BuildArgs([object]$t) {
    $buildScript = Join-Path $t.Tree "build.ps1"
    if (-not (Test-Path -LiteralPath $buildScript)) { throw "$($t.Label) worktree has no build.ps1: $buildScript" }
    if (-not (Test-Path -LiteralPath (Join-Path $t.Tree "build.local.ps1"))) {
        Write-Host "  NOTE: $($t.Label) has no build.local.ps1 - inheriting build.ps1 defaults." -ForegroundColor DarkYellow
    }
    $a = @($buildScript, "-Release")
    if ($Config) { $a += @("-Config", $Config) }
    return $a
}

$toBuild = @()
foreach ($t in $buildTrees) {
    if ($SkipBuild) {
        $stage = Join-Path $t.Tree "_build\_release"
        if (-not (Test-Path -LiteralPath $stage)) { throw "-SkipBuild, but $($t.Label) has nothing staged: $stage" }
        Write-Host "`n$($t.Label): reusing staged tree (-SkipBuild)" -ForegroundColor DarkYellow
        continue
    }
    $toBuild += $t
}

if ($toBuild.Count -eq 1) {
    # One tree: run inline so the build streams to the console as it goes.
    $t = $toBuild[0]
    Write-Host "`n=== Building $($t.Label) ($($t.Branch)) ===" -ForegroundColor Cyan
    $a = Get-BuildArgs $t
    & $a[0] @($a[1..($a.Count - 1)])   # build.ps1 throws on failure; ErrorActionPreference carries it up
}
elseif ($toBuild.Count -gt 1) {
    # Two trees, and they cannot collide: each has its own _build\, and the shared
    # "3rd party mods"\ + xrRazom\bin\ are read-only inputs. Overlapping them is
    # worth it because /m leaves cores idle whenever the project graph serialises
    # - the other tree fills those stretches. Output goes to per-tree logs, since
    # two live streams interleaved are unreadable.
    $running = @()
    foreach ($t in $toBuild) {
        $a   = Get-BuildArgs $t
        $log = Join-Path $t.Tree "_build\_release_build.log"
        $dir = Split-Path $log -Parent
        if (-not (Test-Path $dir)) { New-Item -Path $dir -ItemType Directory -Force | Out-Null }
        $psArgs = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File") + $a
        $proc = Start-Process powershell.exe -ArgumentList $psArgs -PassThru -NoNewWindow `
                    -RedirectStandardOutput $log -RedirectStandardError "$log.err"
        # Touching .Handle caches it; without that ExitCode reads back empty once
        # the process is gone and every build looks like a failure.
        $null = $proc.Handle
        $running += [pscustomobject]@{ Label = $t.Label; Log = $log; Proc = $proc }
        Write-Host "`n=== Building $($t.Label) ($($t.Branch)) -> $log" -ForegroundColor Cyan
    }
    Write-Host "  running in parallel; follow one with: Get-Content -Wait <log>" -ForegroundColor DarkGray

    while ($running | Where-Object { -not $_.Proc.HasExited }) {
        Start-Sleep -Seconds 15
        $line = ($running | ForEach-Object {
            $tail = if ($_.Proc.HasExited) { "done ($($_.Proc.ExitCode))" }
                    else { (Get-Content -LiteralPath $_.Log -Tail 1 -ErrorAction SilentlyContinue) }
            if ($tail -and $tail.Length -gt 48) { $tail = $tail.Substring(0, 48) + "..." }
            "$($_.Label): $tail"
        }) -join "   |   "
        Write-Host "  $line" -ForegroundColor DarkGray
    }

    foreach ($r in $running) {
        $r.Proc.WaitForExit()
        if ($r.Proc.ExitCode -ne 0) {
            Write-Host "`n--- tail of $($r.Log) ---" -ForegroundColor Yellow
            Get-Content -LiteralPath $r.Log -Tail 40 -ErrorAction SilentlyContinue
            Get-Content -LiteralPath "$($r.Log).err" -Tail 20 -ErrorAction SilentlyContinue
            throw "$($r.Label) build failed (exit $($r.Proc.ExitCode)). Full log: $($r.Log)"
        }
        Write-Host "  $($r.Label) build OK" -ForegroundColor Green
    }
}

# Shared half of every bundle - gamedata, db0s, and (unless the MT exes ship
# beside them under -Variant All) the exes too.
$BaseRoot  = if ($Variant -eq "MT") { $MtRoot } else { $Root }
$BaseStage = Join-Path $BaseRoot "_build\_release"
$MtStage   = if ($Variant -eq "All") { Join-Path $MtRoot "_build\_release" } else { "" }
foreach ($p in @($BaseStage, $MtStage)) {
    if ($p -and -not (Test-Path -LiteralPath $p)) { throw "Expected staged tree missing: $p" }
}

# ── Assemble ─────────────────────────────────────────────────────────────────

$Work = Join-Path $Root "_build\_release_work"
if (Test-Path $Work) { Remove-Item $Work -Recurse -Force }
if (-not (Test-Path $OutDir)) { New-Item -Path $OutDir -ItemType Directory -Force | Out-Null }

function New-Bundle([string]$name, [string[]]$dbs, [bool]$withMcm) {
    Write-Host "`n=== $name ===" -ForegroundColor Cyan
    $dest = Join-Path $Work $name
    New-Item -Path $dest -ItemType Directory -Force | Out-Null

    Copy-Item (Join-Path $BaseStage "bin")      $dest -Recurse -Force
    Copy-Item (Join-Path $BaseStage "gamedata") $dest -Recurse -Force

    if ($withMcm) {
        $mcm = Join-Path $BaseStage "_optional\mcm"
        if (-not (Test-Path $mcm)) { throw "MCM missing from the staged tree: $mcm" }
        Copy-Item (Join-Path $mcm "*") (Join-Path $dest "gamedata") -Recurse -Force
        Write-Host "  + MCM" -ForegroundColor Gray
    }

    $destMods = Join-Path $dest "db\mods"
    New-Item -Path $destMods -ItemType Directory -Force | Out-Null
    foreach ($db in $dbs) {
        $src = Join-Path $BaseStage "db\mods\$db"
        if (-not (Test-Path $src)) { throw "Staged db0 missing: $src" }
        Copy-Item $src $destMods -Force
        Write-Host "  + $db" -ForegroundColor Gray
    }

    if ($Variant -eq "All") {
        # MT exes carry the SAME filenames as the ST ones, so they cannot share
        # bin\ - they ship beside it and the player swaps them in.
        $destMtBin = Join-Path $dest "MT\bin"
        New-Item -Path $destMtBin -ItemType Directory -Force | Out-Null
        Copy-Item (Join-Path $MtStage "bin\*.exe") $destMtBin -Force
        Set-Content -LiteralPath (Join-Path $dest "MT\HOW-TO-INSTALL.txt") -Encoding utf8 -Value @(
            "Multi-threaded engine build (experimental).",
            "",
            "To use it:  copy MT\bin\*.exe over bin\, replacing the single-threaded exes.",
            "To go back: restore bin\ from this archive.",
            "",
            "gamedata\ and db\mods\ are shared by both engines - leave them as they are.",
            "MT and ST players can join the same session."
        )
        Write-Host "  + MT\bin ($(@(Get-ChildItem $destMtBin -File).Count) exes)" -ForegroundColor Gray
    }

    $stLine = if ($UseSt) { "ST engine     $($st.Branch) @ $($st.Commit)$(if ($st.Dirty) { ' (dirty)' })" }
              else        { "ST engine     not included" }
    $mtLine = if ($UseMt) { "MT engine     $($mt.Branch) @ $($mt.Commit)$(if ($mt.Dirty) { ' (dirty)' })" }
              else        { "MT engine     not included" }
    # Describe the bundle, not the request: with -SkipBuild the stage can hold
    # fewer exes than the flags imply, and the manifest must not paper over that.
    $exeCount = @(Get-ChildItem (Join-Path $dest "bin") -Filter *.exe -File).Count
    $cfgLine  = if ($exeCount -eq 8) { "all 8 (DX8..DX11-AVX)" }
                else { "PARTIAL - $exeCount exe(s)$(if ($Config) { ", $Config" })" }
    if ($exeCount -ne 8 -and -not $Config) {
        Write-Host "  WARNING: $exeCount exe(s) staged, expected 8 - stale stage?" -ForegroundColor Yellow
    }
    $incl   = ($dbs -join ', ') + $(if ($withMcm) { ', MCM' } else { '' })
    Set-Content -LiteralPath (Join-Path $dest "xrRazom-release.txt") -Encoding utf8 -Value @(
        "xrRazom $Version - $name ($Variant)",
        "",
        "protocol      $($st.Protocol)",
        $stLine,
        $mtLine,
        "configs       $cfgLine",
        "included      $incl"
    )

    # "All" is the complete artifact and stays unsuffixed; every narrowed cut says
    # so in the name, so a test zip can never be mistaken for a release one.
    $suffix = ""
    if ($Variant -ne "All") { $suffix += "-$Variant" }
    if ($Config)            { $suffix += "-$Config" }
    $zip = Join-Path $OutDir "xrRazom-$Version-$name$suffix.zip"
    Write-Host "  Compressing -> $zip" -ForegroundColor Gray
    New-ZipFromDirectory $dest $zip
    $mb = [math]::Round((Get-Item $zip).Length / 1MB, 1)
    Write-Host "  -> $zip  ($mb MB)" -ForegroundColor Green
}

if ($Bundle -ne "Full") { New-Bundle "Slim"        $SlimDbs $false }
if ($Bundle -ne "Slim") { New-Bundle "Full-Bundle" $FullDbs $true  }

Remove-Item $Work -Recurse -Force

Write-Host "`nDone. Artifacts in $OutDir" -ForegroundColor Green
