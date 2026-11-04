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

.PARAMETER Gamma
    Run in the GAMMA environment instead: the host is the $XrrGammaEnvs row named
    -GammaEnv (default: the Default one), launched through its MO2 on the
    $XrrGammaProfile profile; the peer is the $XrrGammaPeerRoot flatten, launched
    directly. The runner then attaches to the host's game process. An MO2 this run
    started is closed at the end. Run build_gamma.ps1 first.

.PARAMETER Exe
    Exe in the install's bin\. Default: AnomalyDX11AVX.exe.

.PARAMETER TimeoutSec
    Wall-clock limit for the whole run, load screens included; stragglers are killed.

.PARAMETER Save
    Host save to load instead of the test file's own, e.g. the GAMMA fixture for a
    test written against a vanilla one.

.EXAMPLE
    .\test.ps1 -Test tools\xrr_test\tests\smoke.lua
    .\test.ps1 -Test tools\xrr_test\tests\smoke.lua -Peer
    .\test.ps1 -Test tools\xrr_test\tests\squad_rows.lua -Peer -Gamma
#>
param(
    [Parameter(Mandatory = $true)][string] $Test,
    [switch] $Peer,
    [string] $HostTarget = 'host',
    [string] $PeerTarget = 'peer',
    [switch] $Gamma,
    [string] $GammaEnv = '',
    [string] $Exe = 'AnomalyDX11AVX.exe',
    [int] $TimeoutSec = 600,
    [string] $Save = ''
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\lib\xrr-common.ps1"
. "$PSScriptRoot\lib\xrr-deploy.ps1"
. "$PSScriptRoot\lib\xrr-gamma.ps1"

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

function Resolve-GammaInstall([string] $Role) {
    if ($Role -eq 'host') {
        $e = @(Resolve-XrrGammaEnvs -Xrr $xrr -Names @($GammaEnv | Where-Object { $_ }))[0]
        if ($e.Game.StartsWith('\\')) { throw "GAMMA environment '$($e.Name)' is remote; test.ps1 launches local installs only." }
        return [pscustomobject]@{ Name = "gamma-$($e.Name)"; Root = $e.Game; Bin = $e.Bin; Gamedata = $e.Loose
                                  Mo2 = Join-Path $e.Mo2 'ModOrganizer.exe' }
    }
    $root = $xrr.GammaPeerRoot
    if (-not $root -or -not (Test-Path -LiteralPath $root)) { throw "No GAMMA peer install: set `$XrrGammaPeerRoot in $($xrr.LocalConfig)." }
    return [pscustomobject]@{ Name = 'gamma-peer'; Root = $root; Bin = Join-Path $root 'bin'
                              Gamedata = Join-Path $root 'gamedata'; Mo2 = $null }
}

foreach ($r in $roles) {
    $t = if ($Gamma) { Resolve-GammaInstall $r.Role } else { @(Resolve-XrrDeployTargets -Xrr $xrr -Names $r.Target)[0] }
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

    # tests\repl.lua takes its commands from here; other tests ignore it.
    $repl = Join-Path $outDir "repl\$($r.Role)"
    New-Item -ItemType Directory -Path $repl -Force | Out-Null

    $argLine = "-ltx xrr_test.ltx -nointro -xrr_role $($r.Role) -xrr_peers $($roles.Count - 1) -xrr_test `"$Test`" -xrr_repl `"$repl`""
    if ($Save) { $argLine += " -xrr_save `"$Save`"" }
    Write-Host "[$($r.Role)] $($r.ExePath) $argLine" -ForegroundColor Cyan
    if ($r.Install.Mo2) {
        Start-Mo2Game $r $argLine
    } else {
        $r.Proc = Start-Process -FilePath $r.ExePath -ArgumentList $argLine -WorkingDirectory $r.Install.Bin -PassThru
    }
    # Without a cached handle, ExitCode reads back $null once the process is gone.
    $null = $r.Proc.Handle
}

# MO2 starts the game inside its VFS and keeps running, so the role's process is
# the game's own, found by its path.
$script:mo2Started = $null
function Start-Mo2Game($r, [string] $argLine) {
    $name = [IO.Path]::GetFileNameWithoutExtension($r.ExePath)
    $running = { @(Get-Process -Name $name -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $r.ExePath }) }
    if ((& $running).Count) { throw "$($r.ExePath) is already running." }
    $mo2Name = [IO.Path]::GetFileNameWithoutExtension($r.Install.Mo2)
    $mo2Was  = @(Get-Process -Name $mo2Name -ErrorAction SilentlyContinue).Count
    # MO2 hands -a to the game as its whole command line: inner quotes are escaped.
    $escaped = $argLine.Replace('"', '\"')
    $mo2Args = "-p `"$($xrr.GammaProfile)`" run `"$($r.ExePath)`" -a `"$escaped`""
    Write-Host "[$($r.Role)] via $($r.Install.Mo2) $mo2Args" -ForegroundColor DarkGray
    $mo2 = Start-Process -FilePath $r.Install.Mo2 -ArgumentList $mo2Args -WorkingDirectory (Split-Path $r.Install.Mo2) -PassThru
    if (-not $mo2Was) { $script:mo2Started = $mo2 }
    $until = (Get-Date).AddSeconds(120)
    while (-not ($p = (& $running) | Select-Object -First 1)) {
        if ((Get-Date) -gt $until) { throw "MO2 did not start $($r.ExePath) within 120 s." }
        Start-Sleep -Seconds 1
    }
    $r.Proc = $p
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
    if ($script:mo2Started -and -not $script:mo2Started.HasExited) { Stop-Process -Id $script:mo2Started.Id -Force }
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
