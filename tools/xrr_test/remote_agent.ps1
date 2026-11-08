<#
.SYNOPSIS
    Launch test.ps1 roles on this PC on behalf of another one, through files.

.DESCRIPTION
    Dev-only. Run it in your own desktop session (a game started over WinRM lands
    in session 0 with no desktop for D3D). test.ps1 keeps this file in
    <share root>\xrr_test_agent\ and drops jobs beside it, so the agent needs no
    configuration: {share} in a job means the folder above its own.

    Per job <id>: test.ps1 writes <id>.job (JSON: exe, args, cwd, and for MO2
    the game exe to track). The agent writes <id>.started (pid) or <id>.error,
    then <id>.exited (exit code); a <id>.kill file ends the process.
    agent.alive carries a timestamp and this file's hash every 2 s.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File D:\xrr_test_agent\remote_agent.ps1
#>
$ErrorActionPreference = 'Stop'
$dir   = $PSScriptRoot
$share = (Split-Path $dir -Parent).TrimEnd('\')
$hash  = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash

function Write-Atomic([string] $Path, [string] $Text) {
    [IO.File]::WriteAllText("$Path.tmp", $Text)
    Move-Item -LiteralPath "$Path.tmp" -Destination $Path -Force
}

function Expand([string] $s) { if ($s) { $s.Replace('{share}', $share) } else { $s } }

# Mirrors test.ps1's Start-Mo2Game: MO2 keeps running, the game is found by path.
function Start-AgentJob([object] $job) {
    $exe  = Expand $job.exe
    $game = Expand $job.game
    $name = { param($p) [IO.Path]::GetFileNameWithoutExtension($p) }
    $running = { @(Get-Process -Name (& $name $game) -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $game }) }
    if ($game -and (& $running).Count) { throw "$game is already running." }
    $launcherWas = @(Get-Process -Name (& $name $exe) -ErrorAction SilentlyContinue).Count

    $p = Start-Process -FilePath $exe -ArgumentList (Expand $job.args) -WorkingDirectory (Expand $job.cwd) -PassThru
    $launcher = $null
    if ($game) {
        if (-not $launcherWas) { $launcher = $p }
        $until = (Get-Date).AddSeconds(120)
        while (-not ($p = (& $running) | Select-Object -First 1)) {
            if ((Get-Date) -gt $until) { throw "$exe did not start $game within 120 s." }
            Start-Sleep -Seconds 1
        }
    }
    # Without a cached handle, ExitCode reads back $null once the process is gone.
    $null = $p.Handle
    return @{ Proc = $p; Launcher = $launcher }
}

$active = @{}
Write-Host "xrr_test agent: jobs in $dir, {share} = $share" -ForegroundColor Cyan
while ($true) {
    Write-Atomic (Join-Path $dir 'agent.alive') "$([DateTime]::UtcNow.ToString('o')) $hash"

    foreach ($f in @(Get-ChildItem -LiteralPath $dir -Filter '*.job' -File)) {
        $id   = $f.BaseName
        $base = Join-Path $dir $id
        if ($active.ContainsKey($id) -or (Test-Path "$base.started") -or (Test-Path "$base.error")) { continue }
        try {
            $job = Get-Content -LiteralPath $f.FullName -Raw | ConvertFrom-Json
            Write-Host "[$id] $(Expand $job.exe) $(Expand $job.args)" -ForegroundColor Cyan
            $active[$id] = Start-AgentJob $job
            Write-Atomic "$base.started" "$($active[$id].Proc.Id)"
        } catch {
            Write-Host "[$id] $_" -ForegroundColor Red
            Write-Atomic "$base.error" "$_"
        }
    }

    foreach ($id in @($active.Keys)) {
        $a    = $active[$id]
        $base = Join-Path $dir $id
        if (-not $a.Proc.HasExited -and (Test-Path "$base.kill")) {
            Write-Host "[$id] killed" -ForegroundColor Yellow
            Stop-Process -Id $a.Proc.Id -Force -ErrorAction SilentlyContinue
            $a.Proc.WaitForExit(10000) | Out-Null
        }
        if ($a.Proc.HasExited) {
            if ($a.Launcher -and -not $a.Launcher.HasExited) { Stop-Process -Id $a.Launcher.Id -Force -ErrorAction SilentlyContinue }
            Write-Atomic "$base.exited" "$($a.Proc.ExitCode)"
            Write-Host "[$id] exited $($a.Proc.ExitCode)" -ForegroundColor Gray
            $active.Remove($id)
        }
    }
    Start-Sleep -Milliseconds 500
}
