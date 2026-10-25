<#
.SYNOPSIS
    Run a scripted in-game test against the deployed host (and optionally peer)
    install, then collect and judge the logs.

.DESCRIPTION
    Dev-only. The runner, tools\xrr_test\modxml_xrr_test.script, is copied into
    each install for the run and removed afterwards; no stage copies tools\, so
    neither the runner nor this script can reach a release zip. A leftover copy
    is inert without -xrr_test on the command line, and the next build.ps1 deploy
    prunes it anyway.

    Each install gets appdata\xrr_test.ltx (its user.ltx plus forced test
    settings) via -ltx, so the user's own user.ltx is never written.

    The test file returns { save = "<host save>", host = fn(t), peer = fn(t) };
    see tools\xrr_test\README.md for the t API.

    Logs: each install's existing log is moved into the run folder before
    launch (the engine truncates it), and the fresh one is copied there after.

.PARAMETER Test
    Path to the test .lua file.

.PARAMETER Peer
    Also launch the peer install once the host reports READY.

.PARAMETER HostTarget / PeerTarget
    $XrrDeployTargets names from build.local.ps1. Default: host / peer.

.PARAMETER Exe
    Exe in the install's bin\. Default: AnomalyDX11AVX.exe.

.PARAMETER TimeoutSec
    Wall-clock limit for the whole run, load screens included; stragglers are killed.

.EXAMPLE
    .\test.ps1 -Test tools\xrr_test\tests\smoke.lua
    .\test.ps1 -Test tools\xrr_test\tests\smoke.lua -Peer
#>
param(
    [Parameter(Mandatory = $true)][string] $Test,
    [switch] $Peer,
    [string] $HostTarget = 'host',
    [string] $PeerTarget = 'peer',
    [string] $Exe = 'AnomalyDX11AVX.exe',
    [int] $TimeoutSec = 600
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\lib\xrr-common.ps1"
. "$PSScriptRoot\lib\xrr-deploy.ps1"

$xrr     = Initialize-XrrBuild -Root $PSScriptRoot -Quiet
$runner  = Join-Path $PSScriptRoot 'tools\xrr_test\modxml_xrr_test.script'
$Test    = (Resolve-Path -LiteralPath $Test).Path
$stamp   = Get-Date -Format 'yyyyMMdd-HHmmss'
$outDir  = Join-Path $PSScriptRoot "_build\_test\$stamp-$([IO.Path]::GetFileNameWithoutExtension($Test))"
New-Item -ItemType Directory -Path $outDir -Force | Out-Null

# keypress_on_start would hold every run on "press any key" with game time frozen.
$forced = @{
    host = @('g_always_active on', 'keypress_on_start off', 'xrr_host_session on', 'xrr_host_steam off')
    peer = @('g_always_active on', 'keypress_on_start off')
}

$roles = @(@{ Role = 'host'; Target = $HostTarget })
if ($Peer) { $roles += @{ Role = 'peer'; Target = $PeerTarget } }

foreach ($r in $roles) {
    $t = @(Resolve-XrrDeployTargets -Xrr $xrr -Names $r.Target)[0]
    if ($t.IsRemote) { throw "Target '$($t.Name)' is remote; test.ps1 launches local installs only." }
    $r.Install = $t
    $r.ExePath = Join-Path $t.Bin $Exe
    $r.Log     = Join-Path $t.Root "appdata\logs\xray_$env:USERNAME.log"
    if (-not (Test-Path -LiteralPath $r.ExePath)) { throw "No $Exe in $($t.Bin)" }
}

function Read-SharedText([string] $Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return '' }
    $fs = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
    try { (New-Object IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Dispose() }
}

function Start-Role($r) {
    $appdata = Join-Path $r.Install.Root 'appdata'
    # Byte copy: user.ltx is ANSI and may carry a non-ASCII player name.
    $ltx = Join-Path $appdata 'xrr_test.ltx'
    Copy-Item -LiteralPath (Join-Path $appdata 'user.ltx') -Destination $ltx -Force
    Add-Content -LiteralPath $ltx -Value $forced[$r.Role] -Encoding ascii

    Copy-Item -LiteralPath $runner -Destination (Join-Path $r.Install.Gamedata 'scripts') -Force

    if (Test-Path -LiteralPath $r.Log) {
        Move-Item -LiteralPath $r.Log -Destination (Join-Path $outDir "$($r.Role)-previous.log") -Force
    }

    $argLine = "-ltx xrr_test.ltx -nointro -xrr_role $($r.Role) -xrr_peers $($roles.Count - 1) -xrr_test `"$Test`""
    Write-Host "[$($r.Role)] $($r.ExePath) $argLine" -ForegroundColor Cyan
    $r.Proc = Start-Process -FilePath $r.ExePath -ArgumentList $argLine -WorkingDirectory $r.Install.Bin -PassThru
    # Without a cached handle, ExitCode reads back $null once the process is gone.
    $null = $r.Proc.Handle
}

$deadline = (Get-Date).AddSeconds($TimeoutSec)
try {
    Start-Role $roles[0]

    if ($Peer) {
        Write-Host '[peer] waiting for host READY...' -ForegroundColor DarkGray
        while ((Read-SharedText $roles[0].Log) -notmatch '\[xrr_test\]\[host\] READY') {
            if ($roles[0].Proc.HasExited) { throw 'Host exited before READY.' }
            if ((Get-Date) -gt $deadline) { throw 'Timed out waiting for host READY.' }
            Start-Sleep -Seconds 2
        }
        Start-Role $roles[1]
    }

    foreach ($r in $roles) {
        $left = [int][Math]::Max(0, ($deadline - (Get-Date)).TotalMilliseconds)
        if (-not $r.Proc.WaitForExit($left)) {
            Write-Host "[$($r.Role)] still running at the deadline - killed" -ForegroundColor Red
            Stop-Process -Id $r.Proc.Id -Force
            $r.Killed = $true
        }
    }
}
finally {
    foreach ($r in $roles) {
        if ($r.Proc -and -not $r.Proc.HasExited) { Stop-Process -Id $r.Proc.Id -Force; $r.Killed = $true }
        Remove-Item -LiteralPath (Join-Path $r.Install.Gamedata 'scripts\modxml_xrr_test.script') -Force -ErrorAction SilentlyContinue
    }
}

$allOk = $true
foreach ($r in $roles) {
    $saved = Join-Path $outDir "$($r.Role).log"
    if (Test-Path -LiteralPath $r.Log) { Copy-Item -LiteralPath $r.Log -Destination $saved -Force }
    $lines = @(if (Test-Path -LiteralPath $saved) { Get-Content -LiteralPath $saved })

    Write-Host "`n== $($r.Role) ($saved)" -ForegroundColor Cyan
    $ours = @($lines | Where-Object { $_.Contains('[xrr_test][') })
    $ours | ForEach-Object {
        $color = if ($_ -cmatch '\] (FAIL|ERROR)') { 'Red' } elseif ($_ -cmatch '\] PASS') { 'Green' } else { 'Gray' }
        Write-Host "  $_" -ForegroundColor $color
    }
    $fatal = @($lines | Where-Object { $_ -cmatch 'FATAL ERROR' })
    $fatal | Select-Object -First 5 | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }

    $ok = -not $r.Killed -and -not $fatal.Count -and ($ours -cmatch "\[xrr_test\]\[$($r.Role)\] DONE ok ")
    # DONE ok precedes quit, so a crash in shutdown still follows it. Steam's crash
    # handler can end the process without xray's `at address` line or any exit trace.
    $closed  = [bool]($lines | Where-Object { $_.Contains('[xrLogger] InternalCloseLog called') })
    $code    = $r.Proc.ExitCode
    $crashed = $ok -and (-not $closed -or $code -ne 0)
    if ($crashed -or -not $ok) { $allOk = $false }
    $verdict = if ($crashed) {
        "CRASH at exit (log closed: $closed, exit code $(if ($null -eq $code) { 'unknown' } else { '0x{0:X8}' -f $code }))"
    } elseif ($ok) { 'PASS' } else { 'FAIL' }
    Write-Host "  => $verdict" -ForegroundColor $(if ($verdict -eq 'PASS') { 'Green' } else { 'Red' })
}

Write-Host "`nLogs: $outDir"
exit $(if ($allOk) { 0 } else { 1 })
