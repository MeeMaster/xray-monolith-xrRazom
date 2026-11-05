<#
    Packing gamedata folders into db/mods archives, with a shared cache.

    Callers ask for a db0 and get a path back; whether that meant running
    xrCompress or reusing the last one is not their problem. The cache lives at
    $Xrr.Db0Cache - one location for every worktree - so the same sources are
    never packed twice, and unchanged third-party mods are packed once ever
    rather than once per release.
#>

function Get-XrrSourceStamp {
    <#
        Cheap fingerprint of a source tree: newest write, file count, total bytes.

        Newest-write alone would miss a deletion - removing a file bumps nothing
        that survives - so count and size ride along. All three come out of one
        traversal, which is still orders of magnitude cheaper than hashing 5,600
        files, and the residual blind spot (a same-size edit backdated to an older
        timestamp) is not something normal editing produces.
    #>
    param([Parameter(Mandatory = $true)][string] $Path)

    if (-not (Test-Path -LiteralPath $Path)) {
        return [pscustomobject]@{ Newest = [datetime]::MinValue; Count = 0; Bytes = 0 }
    }
    $files = @(Get-ChildItem -LiteralPath $Path -Recurse -File -Force -ErrorAction SilentlyContinue)
    if (-not $files.Count) {
        return [pscustomobject]@{ Newest = [datetime]::MinValue; Count = 0; Bytes = 0 }
    }
    $m = $files | Measure-Object -Property Length -Sum
    return [pscustomobject]@{
        Newest = ($files | Measure-Object -Property LastWriteTimeUtc -Maximum).Maximum
        Count  = $m.Count
        Bytes  = [int64]$m.Sum
    }
}

function Test-XrrDb0Current {
    <# $true when the cached db0 still matches its recorded source stamp. #>
    param(
        [Parameter(Mandatory = $true)][string] $Db0Path,
        [Parameter(Mandatory = $true)][object] $Stamp
    )
    $stampPath = "$Db0Path.stamp"
    if (-not (Test-Path -LiteralPath $Db0Path))   { return $false }
    if (-not (Test-Path -LiteralPath $stampPath)) { return $false }
    try { $prev = Get-Content -Raw -LiteralPath $stampPath | ConvertFrom-Json } catch { return $false }
    return ($prev.Count -eq $Stamp.Count -and
            [int64]$prev.Bytes -eq $Stamp.Bytes -and
            [int64]$prev.NewestTicks -eq $Stamp.Newest.Ticks)
}

function Get-XrrDb0 {
    <#
        Return the path to a packed db0, running xrCompress only if the sources
        changed since the cached one was made.
    #>
    param(
        [Parameter(Mandatory = $true)][object] $Xrr,
        [Parameter(Mandatory = $true)][string] $Source,
        [Parameter(Mandatory = $true)][string] $Name,
        [string] $Label = '',
        [switch] $Force
    )

    if (-not $Label) { $Label = $Name }
    if (-not (Test-Path -LiteralPath $Source)) {
        throw "$Label - source gamedata not found: $Source"
    }

    $db0   = Join-Path $Xrr.Db0Cache $Name
    $stamp = Get-XrrSourceStamp -Path $Source

    if (-not $Force -and (Test-XrrDb0Current -Db0Path $db0 -Stamp $stamp)) {
        Write-Host "  $Label up to date ($($stamp.Count) files)" -ForegroundColor DarkGray
        return $db0
    }

    # The cache is shared, so two orchestrators can want the same archive at once.
    # Serialise on the archive name and re-check inside the lock: whoever loses
    # the race finds the work already done.
    $mutex = New-Object System.Threading.Mutex($false, "Global\xrr-db0-$($Name -replace '[^A-Za-z0-9_.-]', '_')")
    [void]$mutex.WaitOne()
    try {
        if (-not $Force -and (Test-XrrDb0Current -Db0Path $db0 -Stamp $stamp)) {
            Write-Host "  $Label packed by another run" -ForegroundColor DarkGray
            return $db0
        }

        Write-Host "  Packing $Label ($($stamp.Count) files, $([math]::Round($stamp.Bytes / 1MB)) MB) ..." -ForegroundColor Gray

        $staging = Join-Path $Xrr.Compressor 'gamedata'
        if (Test-Path $staging) { Remove-Item $staging -Recurse -Force }
        New-Item -Path $staging -ItemType Directory -Force | Out-Null
        Copy-Item (Join-Path $Source '*') $staging -Recurse -Force

        Push-Location $Xrr.Compressor
        try {
            # Out-Host, not bare: inside a function a native command's stdout joins
            # the return value, so the caller would get the compressor's chatter
            # concatenated with the path.
            # build_mod.ltx keeps every asset type, .tga included.
            & .\xrCompress.exe gamedata -ltx build_mod.ltx -pack -strong -1024 -db | Out-Host
            if ($LASTEXITCODE -ne 0) { throw "xrCompress failed for $Label (exit $LASTEXITCODE)" }
        } finally { Pop-Location }

        $packed = Join-Path $Xrr.Compressor 'gamedata.db0'
        if (-not (Test-Path $packed)) { throw "xrCompress produced no .db0 for $Label" }

        if (-not (Test-Path $Xrr.Db0Cache)) { New-Item -Path $Xrr.Db0Cache -ItemType Directory -Force | Out-Null }
        Move-Item $packed $db0 -Force
        Remove-Item $staging -Recurse -Force

        # Stamp last: a crash mid-pack leaves no stamp, so the next run repacks
        # rather than trusting a half-written archive.
        [pscustomobject]@{
            Source      = $Source
            NewestTicks = $stamp.Newest.Ticks
            Count       = $stamp.Count
            Bytes       = $stamp.Bytes
        } | ConvertTo-Json | Set-Content -LiteralPath "$db0.stamp" -Encoding utf8

        Write-Host "  -> $db0 ($([math]::Round((Get-Item $db0).Length / 1MB)) MB)" -ForegroundColor Gray
        return $db0
    } finally {
        $mutex.ReleaseMutex()
        $mutex.Dispose()
    }
}

function Get-XrrReleaseMods {
    <#
        Every third-party mod a release bundle can draw on, its archive packed
        or reused as needed. Returns rows carrying the mod's Bundle tier, so the
        caller filters by tier instead of restating which mod belongs where.
        A mod with no Db ships loose: its row has an empty Path and the caller
        stages Gamedata instead.
    #>
    param(
        [Parameter(Mandatory = $true)][object] $Xrr,
        [ValidateSet('Slim', 'Full')][string] $Tier = 'Full',
        [switch] $Force
    )

    $out = @()

    # Only what the requested tier ships: packing a Full-only mod for a Slim-only
    # release is the same waste this cache exists to remove.
    foreach ($row in ($XrrMods | Where-Object { ($Tier -eq 'Full' -and $_.Bundle -ne 'None') -or $_.Bundle -eq 'Slim' })) {
        $mod = Get-XrrMod -Key $row.Key -Xrr $Xrr
        $out += [pscustomobject]@{
            Key      = $mod.Key
            Bundle   = $mod.Bundle
            Db       = $mod.Db
            Dir      = $mod.Dir
            NoGamma  = $mod.NoGamma
            Gamedata = $mod.Gamedata
            Gamma    = $mod.Gamma
            Path     = $(if ($mod.Db) { Get-XrrDb0 -Xrr $Xrr -Source $mod.Gamedata -Name $mod.Db -Label $mod.Key -Force:$Force } else { '' })
        }
    }
    return $out
}
