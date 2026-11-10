<#
.SYNOPSIS
    GAMMA co-op profiling: tools\xrr_test\tests\gamma_coop_profile.lua with a peer on another GAMMA
    env (the solo phase runs before the peer is launched), an Optick capture at every measure
    point, then a summary per capture and a per-frame diff of each co-op phase against the solo one.

.DESCRIPTION
    Needs the ProfiledDX11 exe on both installs (build_gamma.ps1 -Config ProfiledDX11 -To host,<peer>),
    Mod Organizer closed on both PCs, and the remote test agent running for a remote peer. The test
    asks for a capture by writing xrr_prof_req_<run>_<phase> into the host's appdata\logs; this script
    answers with optick_capture.py and writes xrr_prof_started_ / xrr_prof_done_ beside it.
    Output: <Out>\gamma_coop_<stamp>\ - one .opt, .summary.txt and (co-op phases) .vs_P0.txt per
    phase, the test run's output, and measures.txt with every MEASURE / ARRIVAL line.

.EXAMPLE
    .\tools\optick\gamma_coop_profile.ps1
    .\tools\optick\gamma_coop_profile.ps1 -PeerEnv remote
#>
param(
    [string] $PeerEnv = 'remote',
    [string] $Out = (Join-Path $PSScriptRoot '..\..\_build\OptickCaptures'),
    [int] $TimeoutSec = 2400,
    [int] $CaptureSec = 10
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
. (Join-Path $root 'lib\xrr-common.ps1')
$xrr = Initialize-XrrBuild -Root $root -Quiet
$hostEnv = @($xrr.GammaEnvs | Where-Object { $_.Default })[0]
if (-not $hostEnv) { throw 'No Default row in $XrrGammaEnvs (build.local.ps1).' }
$logs = Join-Path $hostEnv.Game 'appdata\logs'
$dir = Join-Path $Out ('gamma_coop_' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $dir | Out-Null
$capture = Join-Path $PSScriptRoot 'optick_capture.py'
$test = 'tools\xrr_test\tests\gamma_coop_profile.lua'

function Clear-Requests {
    Get-ChildItem -LiteralPath $logs -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match '^xrr_prof_(req|started|done|state)_' } | Remove-Item -Force
}

# Runs test.ps1 with $TestArgs and serves the test's capture requests until it exits.
function Invoke-ProfiledRun([string] $Label, [string[]] $TestArgs) {
    Clear-Requests
    $outFile = Join-Path $dir "$Label.test.txt"
    $argv = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $root 'test.ps1'), '-Test', $test,
              '-Gamma', '-Exe', 'AnomalyDX11.exe', '-TimeoutSec', "$TimeoutSec") + $TestArgs
    Write-Host "[$Label] test.ps1 $($TestArgs -join ' ')" -ForegroundColor Cyan
    $p = Start-Process powershell -ArgumentList $argv -WorkingDirectory $root -NoNewWindow -PassThru `
                       -RedirectStandardOutput $outFile -RedirectStandardError "$outFile.err"
    $served = @{}
    while (-not $p.HasExited) {
        foreach ($req in @(Get-ChildItem -LiteralPath $logs -Filter 'xrr_prof_req_*' -File -ErrorAction SilentlyContinue)) {
            $name = $req.Name.Substring('xrr_prof_req_'.Length)
            if ($served.ContainsKey($name)) { continue }
            $served[$name] = $true
            $phase = ($name -split '_', 2)[1]
            Write-Host "[$Label] capturing $phase" -ForegroundColor Gray
            Set-Content -LiteralPath (Join-Path $logs "xrr_prof_started_$name") $phase
            # Through cmd: PowerShell 5.1 turns a native stderr line into a terminating error here.
            & cmd /c "python -I `"$capture`" $CaptureSec `"$(Join-Path $dir "$phase.opt")`" > `"$(Join-Path $dir "$phase.capture.txt")`" 2>&1"
            Set-Content -LiteralPath (Join-Path $logs "xrr_prof_done_$name") $phase
        }
        Start-Sleep -Milliseconds 300
    }
    Clear-Requests
    Get-Content -LiteralPath $outFile | Select-String -Pattern '=> (PASS|FAIL)|Logs:' | ForEach-Object { Write-Host "[$Label] $_" }
}

Invoke-ProfiledRun 'coop' @('-Peer', '-GammaPeerEnv', $PeerEnv)

Get-ChildItem -LiteralPath $dir -Filter '*.test.txt' | Get-Content |
    Select-String -Pattern 'MEASURE|ARRIVAL|stress:|peer placed|changing level|FAIL|ERROR' |
    ForEach-Object { $_.Line.Trim() } | Set-Content -LiteralPath (Join-Path $dir 'measures.txt')

Write-Host 'Analyzing ...' -ForegroundColor Cyan
Add-Type -Path (Join-Path $PSScriptRoot 'OptickZones.cs')
$solo = Join-Path $dir 'P0_solo.opt'
foreach ($opt in @(Get-ChildItem -LiteralPath $dir -Filter '*.opt')) {
    [OptickZones]::Summary($opt.FullName) | Set-Content -LiteralPath ($opt.FullName -replace '\.opt$', '.summary.txt')
    if ($opt.Name -ne 'P0_solo.opt' -and (Test-Path -LiteralPath $solo)) {
        [OptickZones]::Diff($solo, $opt.FullName, 40) | Set-Content -LiteralPath ($opt.FullName -replace '\.opt$', '.vs_P0.txt')
    }
}
Write-Host "Done: $dir" -ForegroundColor Green
