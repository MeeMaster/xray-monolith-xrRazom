<#
    Assembling a deployable tree: bin\ + gamedata\ + db\mods\.

    One function, no notion of who is asking. A dev zip is stage-then-zip; a
    release bundle is stage; a deploy is stage-then-copy-into-an-install. The
    variation lives in the arguments - which configs, which gamedata folders,
    which archives - so nothing downstream needs a flag saying which caller it is.
#>

function New-XrrStage {
    <#
        Build a deployable tree at -Dest and return that path.

        GamedataDirs are merged in order, so a later one overrides an earlier one:
        pass @($xrr.XrrGamedata) for a bundle without MCM, or
        @($xrr.XrrGamedata, $mcm) for one with it. That ordering is the whole of
        the Slim/Full difference on the loose side.

        Everything missing is an error rather than a warning. A deployable that is
        silently short an exe or a db0 is the failure that looks valid and answers
        a different question.
    #>
    param(
        [Parameter(Mandatory = $true)][object]   $Xrr,
        [Parameter(Mandatory = $true)][string]   $Dest,
        [Parameter(Mandatory = $true)][string[]] $Configs,
        [Parameter(Mandatory = $true)][string[]] $GamedataDirs,
        [string[]] $Db0Paths = @()
    )

    if (Test-Path $Dest) { Remove-Item $Dest -Recurse -Force }
    $bin  = Join-Path $Dest 'bin'
    $gd   = Join-Path $Dest 'gamedata'
    $mods = Join-Path $Dest 'db\mods'
    foreach ($d in @($bin, $gd, $mods)) { New-Item -Path $d -ItemType Directory -Force | Out-Null }

    foreach ($cfg in $Configs) {
        if (-not $XrrExeMap.Contains($cfg)) {
            throw "Unknown configuration '$cfg'. Known: $(($XrrExeMap.Keys) -join ', ')"
        }
        $src = Join-Path $Xrr.BuildOut $XrrExeMap[$cfg]
        if (-not (Test-Path -LiteralPath $src)) { throw "$cfg was not built: $src" }
        Copy-Item $src (Join-Path $bin $XrrExeMap[$cfg]) -Force
    }

    # Dual-transport networking runtime: steam_api64.dll (Steam SDK, preferred)
    # plus GameNetworkingSockets.dll (standalone LAN / direct-IP fallback).
    foreach ($f in $XrrRuntimeFiles) {
        $src = Join-Path $Xrr.XrrBinDir $f
        if (-not (Test-Path -LiteralPath $src)) { throw "Networking runtime missing from $($Xrr.XrrBinDir): $f" }
        Copy-Item $src $bin -Force
    }

    foreach ($dir in $GamedataDirs) {
        if (-not (Test-Path -LiteralPath $dir)) { throw "Gamedata source not found: $dir" }
        Copy-Item (Join-Path $dir '*') $gd -Recurse -Force
    }

    foreach ($db in $Db0Paths) {
        if (-not (Test-Path -LiteralPath $db)) { throw "Archive not found: $db" }
        Copy-Item $db $mods -Force
    }

    return $Dest
}

function Get-XrrStagedConfigs {
    <#
        Which configurations a staged tree actually contains, by exe name.

        Read from the tree rather than from whatever flags produced it: with a
        reused stage the two can disagree, and it is the tree that ships.
    #>
    param([Parameter(Mandatory = $true)][string] $Stage)

    $bin = Join-Path $Stage 'bin'
    if (-not (Test-Path -LiteralPath $bin)) { return @() }
    $present = @(Get-ChildItem -LiteralPath $bin -Filter *.exe -File | ForEach-Object { $_.Name })
    return @($XrrExeMap.Keys | Where-Object { $XrrExeMap[$_] -in $present -and $_ -in $XrrAllConfigs })
}
