<#
.SYNOPSIS
    Send one Lua chunk to a running tests\repl.lua session and print its reply.

.DESCRIPTION
    Dev-only. Start the session in the background first:
        .\test.ps1 -Test tools\xrr_test\tests\repl.lua -Peer -TimeoutSec 3600
    The chunk runs in the role's test coroutine with `t` in scope; an expression's
    value is printed, `print(...)` lines are collected, `stop()` ends that role.

.PARAMETER Code
    Lua source. Use -File for a chunk kept in a file.

.PARAMETER Role
    host or peer. Default: host.

.PARAMETER Run
    The test.ps1 run folder. Default: the newest one under _build\_test.

.EXAMPLE
    .\tools\xrr_test\repl.ps1 'level.name()'
    .\tools\xrr_test\repl.ps1 -Role peer 'XrrPlayers():GetPeerCount()'
    .\tools\xrr_test\repl.ps1 't.wait(3); return db.actor:position()'
    .\tools\xrr_test\repl.ps1 -Role peer 'stop()'
#>
param(
    [Parameter(Position = 0)][string] $Code = '',
    [string] $File = '',
    [ValidateSet('host', 'peer')][string] $Role = 'host',
    [string] $Run = '',
    [int] $TimeoutSec = 60
)

$ErrorActionPreference = 'Stop'
if ($File) { $Code = [IO.File]::ReadAllText((Resolve-Path -LiteralPath $File).Path) }
if (-not $Code) { throw 'Nothing to send: pass a chunk or -File.' }

if (-not $Run) {
    $Run = Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot '..\..\_build\_test') -Directory |
        Sort-Object Name | Select-Object -Last 1 -ExpandProperty FullName
    if (-not $Run) { throw 'No test.ps1 run under _build\_test.' }
}
$dir = Join-Path $Run "repl\$Role"
# A role on another PC serves its channel from that PC's share.
$link = "$dir.link"
if (Test-Path -LiteralPath $link) { $dir = (Get-Content -LiteralPath $link -Raw).Trim() }
if (-not (Test-Path -LiteralPath $dir)) { throw "$Run has no $Role REPL channel." }
$cmd   = Join-Path $dir 'cmd.lua'
$reply = Join-Path $dir 'reply.txt'

function Read-Shared([string] $Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return '' }
    $fs = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
    try { (New-Object IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Dispose() }
}

# The game only opens cmd.lua, so a rename publishes the chunk whole. No BOM: the
# runner matches the id at byte 0.
$id  = [DateTime]::UtcNow.Ticks
$tmp = "$cmd.tmp"
[IO.File]::WriteAllText($tmp, "--id=$id`n$Code`n", (New-Object Text.UTF8Encoding($false)))
Remove-Item -LiteralPath $cmd -Force -ErrorAction SilentlyContinue
Move-Item -LiteralPath $tmp -Destination $cmd

$until = (Get-Date).AddSeconds($TimeoutSec)
while ($true) {
    $text = Read-Shared $reply
    if ($text.StartsWith("--id=$id") -and $text -match "`n--end") { break }
    if ((Get-Date) -gt $until) {
        $taken = -not (Read-Shared $cmd).Trim()
        Remove-Item -LiteralPath $cmd -Force -ErrorAction SilentlyContinue
        if ($taken) { throw "No reply in $TimeoutSec s, but the chunk was taken: it is still running, or it rebuilt the VM (level change, save load) - wait for a new [xrr_test][$Role] READY in the log." }
        throw "Not picked up in $TimeoutSec s: the $Role is not serving (menu, load screen, finished, or not running repl.lua)."
    }
    Start-Sleep -Milliseconds 100
}
Remove-Item -LiteralPath $cmd -Force -ErrorAction SilentlyContinue

$lines = @($text -split "`r?`n")
$end   = [Array]::IndexOf($lines, '--end')
if ($end -gt 2) { $lines[2..($end - 1)] }
if ($lines[1] -ne 'ok') { exit 1 }
