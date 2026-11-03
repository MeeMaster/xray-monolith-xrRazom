# Read-only health digest of one Anomaly / xrRazom log: splits it into boot, load and
# per-level world segments, aggregates the periodic metrics per segment, and ranks
# error signatures and [xrRazom] message templates by how unusual they are across
# segments. The session is its own baseline: nothing here encodes a "healthy" value.
param(
    [Parameter(Mandatory = $true)][string]$Path,
    [int]$Top = 30
)

$ErrorActionPreference = 'Stop'
$ord = [StringComparer]::Ordinal

$reTs       = [regex]'^(?:[!*~#$-] )?\[(\d\d):(\d\d):(\d\d)\.(\d{3})\]'
$rePrefix   = [regex]'^(?:[!*~#$-] )?(?:\[\d\d:\d\d:\d\d\.\d{3}\]\s*)?'
$reHom      = [regex]'Loading HOM: (.*?)[\\/]bin[\\/]\.\.\\gamedata\\levels\\([^\\]+)\\level\.hom'
$reDisc     = [regex]'^- (?:\[[\d:.]+\])?\s*Disconnect\s*$'
$reFrame    = [regex]'\[xrr-frame\] win=(\d+)f dt: min=\S+ mean=\S+ median=([\d.]+) p99=([\d.]+) max=([\d.]+) 1%low=(\d+)fps stutters=(\d+) \| xrr: ([^|]*)'
$reXrrField = [regex]'(\w+)=([\d.]+)/([\d.]+)'
$reStutter  = [regex]'\[xrr-stutter\] dt=(\d+)ms'
$reRpc      = [regex]'\[RPC-stats\] (\d+) frames \((\d+) deferred\) \| (.*)'
$reRpcItem  = [regex]'([A-Z][A-Z0-9_]*):(\d+)\((\d+)B'
$reHeap     = [regex]'\[x-ray\]: process heap\[(\d+) K\]'
$reCommit   = [regex]'\[win32\]: .*committed\[(\d+) K\]'
$reTex      = [regex]'\[ D3D \]: textures\[(\d+) K\]'
$reGc       = [regex]'collectgarbage after=(\d+)Kb'
$reSaved    = [regex]'Game (.+?) is successfully saved to file'
$reLoaded   = [regex]'Game (.+?) is successfully loaded from file'
$reLoadLvl  = [regex]'LOAD_LEVEL \| (cross-level transition|same-level reload|gear bundle for a detached rejoin)'
$reEvent    = [regex]'HELLO accepted|\[Server\] (Player connected|Player disconnected|Client ready|EmitJoinSync|Spawned peer proxy|Released peer proxy)|JOIN_PRE_COMPLETE received|Sent SHOW_START|OnLoadLevel \| fresh rejoin|Creating new game|New game is successfully created'
$reRoot     = [regex]'^-----loading (.*?)[\\/]bin[\\/]\.\.\\gamedata\\configs\\system\.ltx'
$reCwd      = [regex]'steam init context: cwd="([^"]*)"'
$reLuaFrame = [regex]'^! \[[\d:.]+\]\s+\[LUA\]\s+\d+ : \['
$reDigits   = [regex]'\d+'
$reHex      = [regex]'0x[0-9a-fA-F]+'

function New-Segment([string]$kind, [string]$level, [int]$line, [double]$t) {
    [pscustomobject]@{
        Idx = 0; Kind = $kind; Level = $level; Start = $line; End = $line; T0 = $t; T1 = $t
        LiveLine = 0; LiveT = -1.0; Reasons = New-Object System.Collections.Generic.List[string]
        Medians = New-Object System.Collections.Generic.List[double]
        FrameN = 0; P99Max = 0.0; P99Line = 0; LowMin = 99999; LowLine = 0; DtMax = 0.0; DtLine = 0; Stutters = 0
        XrrMax = @{}; StutterN = 0; StallN = 0; StutterMax = 0; StutterLine = 0
        RpcN = 0; RpcFrames = 0; RpcDeferred = 0; RpcBytes = 0; RpcTypes = @{}
        Mem = New-Object System.Collections.Generic.List[string]
        GcLast = 0; GcMax = 0; GcLine = 0
        ErrLoad = 0; ErrLive = 0; Trace = 0
    }
}

function Get-Sig([string]$text) {
    $s = $rePrefix.Replace($text, '', 1)
    $s = $reHex.Replace($s, '0x#')
    $s = $reDigits.Replace($s, '#').Trim()
    if ($s.Length -gt 140) { $s = $s.Substring(0, 140) }
    $s
}

function Add-Count($dict, [int]$seg) {
    $c = 0
    [void]$dict.TryGetValue($seg, [ref]$c)
    $dict[$seg] = $c + 1
}

function Add-Hit($table, [string]$sig, [int]$seg, [int]$line, [bool]$live) {
    $e = $null
    if (-not $table.TryGetValue($sig, [ref]$e)) {
        $e = @{
            Hits = New-Object 'System.Collections.Generic.Dictionary[int,int]'
            LiveHits = New-Object 'System.Collections.Generic.Dictionary[int,int]'
            First = $line; Live = 0; Load = 0
        }
        $table[$sig] = $e
    }
    Add-Count $e.Hits $seg
    if ($live) { $e.Live++; Add-Count $e.LiveHits $seg } else { $e.Load++ }
}

$segs     = New-Object System.Collections.Generic.List[object]
$errSigs  = New-Object 'System.Collections.Generic.Dictionary[string,object]' $ord
$xrrTpl   = New-Object 'System.Collections.Generic.Dictionary[string,object]' $ord
$events   = New-Object System.Collections.Generic.List[string]
$fatal    = New-Object System.Collections.Generic.List[string]
$hdr      = [ordered]@{ Build = ''; Exes = ''; Started = ''; Root = ''; Cwd = ''; Closed = $false; CrashSave = ''; HostLines = 0; PeerLines = 0 }

$cur = New-Segment 'boot' '' 1 0
$segs.Add($cur)
$n = 0; $t = 0.0; $tPrevRaw = -1.0; $dayOff = 0.0; $prevText = ''; $fatalLeft = 0

foreach ($line in [System.IO.File]::ReadLines($Path)) {
    $n++
    $m = $reTs.Match($line)
    if ($m.Success) {
        $raw = [int]$m.Groups[1].Value * 3600 + [int]$m.Groups[2].Value * 60 + [int]$m.Groups[3].Value + [int]$m.Groups[4].Value / 1000.0
        if ($tPrevRaw -ge 0 -and $raw -lt $tPrevRaw - 43200) { $dayOff += 86400 }
        $tPrevRaw = $raw; $t = $raw + $dayOff
        if ($cur.T0 -eq 0) { $cur.T0 = $t }
    }
    $cur.End = $n; $cur.T1 = $t
    $live = ($cur.Kind -eq 'world' -and $cur.LiveLine -gt 0)

    if ($fatalLeft -gt 0) {
        if ($line.Trim().Length -gt 0) { $fatal.Add("${n}: $line") }
        $fatalLeft--
        continue
    }

    if ($line.Contains('[xrr-stutter]')) {
        $cur.StutterN++
        if ($line.Contains('LOAD/STALL')) { $cur.StallN++; continue }
        $sm = $reStutter.Match($line)
        if ($sm.Success -and [int]$sm.Groups[1].Value -gt $cur.StutterMax) { $cur.StutterMax = [int]$sm.Groups[1].Value; $cur.StutterLine = $n }
        continue
    }
    if ($line.Contains('[xrr-frame]')) {
        $fm = $reFrame.Match($line)
        if ($fm.Success) {
            if ($cur.Kind -eq 'world' -and $cur.LiveLine -eq 0) { $cur.LiveLine = $n; $cur.LiveT = $t }
            $cur.FrameN++
            $cur.Medians.Add([double]$fm.Groups[2].Value)
            $p99 = [double]$fm.Groups[3].Value; $mx = [double]$fm.Groups[4].Value; $low = [int]$fm.Groups[5].Value
            if ($p99 -gt $cur.P99Max) { $cur.P99Max = $p99; $cur.P99Line = $n }
            if ($mx -gt $cur.DtMax) { $cur.DtMax = $mx; $cur.DtLine = $n }
            if ($low -lt $cur.LowMin) { $cur.LowMin = $low; $cur.LowLine = $n }
            $cur.Stutters += [int]$fm.Groups[6].Value
            foreach ($xf in $reXrrField.Matches($fm.Groups[7].Value)) {
                $k = $xf.Groups[1].Value; $v = [double]$xf.Groups[3].Value
                if (-not $cur.XrrMax.ContainsKey($k) -or $v -gt $cur.XrrMax[$k][0]) { $cur.XrrMax[$k] = @($v, $n) }
            }
        }
        continue
    }
    if ($line.Contains('[RPC-stats]')) {
        $rm = $reRpc.Match($line)
        if ($rm.Success) {
            $cur.RpcN++; $cur.RpcFrames += [int]$rm.Groups[1].Value; $cur.RpcDeferred += [int]$rm.Groups[2].Value
            foreach ($it in $reRpcItem.Matches($rm.Groups[3].Value)) {
                $b = [int]$it.Groups[3].Value; $cur.RpcBytes += $b
                $k = $it.Groups[1].Value
                if ($cur.RpcTypes.ContainsKey($k)) { $cur.RpcTypes[$k] += $b } else { $cur.RpcTypes[$k] = $b }
            }
        }
        continue
    }

    $hm = $reHom.Match($line)
    if ($hm.Success) {
        if (-not $hdr.Root) { $hdr.Root = $hm.Groups[1].Value }
        $cur = New-Segment 'world' $hm.Groups[2].Value $n $t
        $segs.Add($cur)
        continue
    }
    if ($reDisc.IsMatch($line)) {
        $cur.End = $n
        $cur = New-Segment 'load' '' $n $t
        $segs.Add($cur)
        continue
    }

    if ($n -lt 400) {
        if ($line.StartsWith("'xrCore' build")) { $hdr.Build = $line }
        elseif ($line.StartsWith('Modded Exes')) { $hdr.Exes = $line }
        elseif ($line.StartsWith('Game started:')) { $hdr.Started = $line }
        else { $rt = $reRoot.Match($line); if ($rt.Success -and -not $hdr.Root) { $hdr.Root = $rt.Groups[1].Value } }
    }

    if ($line.StartsWith('FATAL ERROR')) {
        $fatal.Add("${n}: $line"); $fatalLeft = 14
        continue
    }
    if ($line.Contains('InternalCloseLog called')) { $hdr.Closed = $true }

    if ($line.Contains('successfully')) {
        $sv = $reSaved.Match($line)
        if ($sv.Success) {
            $cur.Reasons.Add("saved '$($sv.Groups[1].Value)' @$n")
            if ($sv.Groups[1].Value -match 'crash|fatal') { $hdr.CrashSave = "'$($sv.Groups[1].Value)' @$n" }
        }
        $ld = $reLoaded.Match($line); if ($ld.Success) { $cur.Reasons.Add("loaded '$($ld.Groups[1].Value)' @$n") }
    }

    $isXrr = $line.Contains('[xrRazom]')
    if ($isXrr) {
        if ($line.Contains('[xrRazom][Server]')) { $hdr.HostLines++ }
        $isJoin = $line.Contains('JOIN_PRE_COMPLETE received')
        if ($isJoin) { $hdr.PeerLines++ }
        if (($isJoin -or $line.Contains('set_game_loaded(true)')) -and $cur.Kind -eq 'world' -and $cur.LiveLine -eq 0) {
            $cur.LiveLine = $n; $cur.LiveT = $t
        }
        if (-not $hdr.Cwd) { $cw = $reCwd.Match($line); if ($cw.Success) { $hdr.Cwd = $cw.Groups[1].Value } }
        $ll = $reLoadLvl.Match($line); if ($ll.Success) { $cur.Reasons.Add("$($ll.Groups[1].Value) @$n") }
        if ($line.Contains('[RPC-out]') -eq $false) { Add-Hit $xrrTpl (Get-Sig $line) ($segs.Count - 1) $n $live }
    }
    if ($reEvent.IsMatch($line)) {
        $s = $rePrefix.Replace($line, '', 1); if ($s.Length -gt 130) { $s = $s.Substring(0, 130) }
        $events.Add("s$($segs.Count - 1) ${n}: $s")
    }

    $isErr = $false; $sig = $null
    if ($line.StartsWith('! ')) {
        # "[LUA]  N : [Lua] file(line) : fn" rows are frames of the block above, not errors of their own
        if ($reLuaFrame.IsMatch($line)) { continue }
        $isErr = $true; $sig = Get-Sig $line
    }
    elseif ($line.StartsWith('stack traceback:')) {
        $cur.Trace++
        # a traceback under an error line is that error's stack, already counted
        if (-not ($prevText.StartsWith('! ') -or $prevText.Contains('LUA error') -or $prevText.Contains('SCRIPT RUNTIME ERROR'))) {
            $isErr = $true; $sig = 'TRACEBACK after: ' + (Get-Sig $prevText)
        }
    }
    elseif (-not $isXrr -and ($line.Contains('LUA error') -or $line.Contains('SCRIPT RUNTIME ERROR'))) { $isErr = $true; $sig = Get-Sig $line }
    if ($isErr) {
        if ($live) { $cur.ErrLive++ } else { $cur.ErrLoad++ }
        Add-Hit $errSigs $sig ($segs.Count - 1) $n $live
    }

    if ($line.Contains('process heap[')) { $mh = $reHeap.Match($line); if ($mh.Success) { $cur.Mem.Add("heap=$([math]::Round([long]$mh.Groups[1].Value/1024))M@$n") } }
    elseif ($line.Contains('committed[')) { $mc = $reCommit.Match($line); if ($mc.Success) { $cur.Mem.Add("commit=$([math]::Round([long]$mc.Groups[1].Value/1024))M@$n") } }
    elseif ($line.Contains('textures[')) { $mt = $reTex.Match($line); if ($mt.Success) { $cur.Mem.Add("tex=$([math]::Round([long]$mt.Groups[1].Value/1024))M@$n") } }
    elseif ($line.Contains('collectgarbage after=')) {
        $mg = $reGc.Match($line)
        if ($mg.Success) { $v = [long]$mg.Groups[1].Value; $cur.GcLast = $v; if ($v -gt $cur.GcMax) { $cur.GcMax = $v; $cur.GcLine = $n } }
    }

    if (-not [string]::IsNullOrWhiteSpace($line) -and -not $line.StartsWith('stack traceback:') -and -not $line.StartsWith("`t")) { $prevText = $line }
}

for ($i = 0; $i -lt $segs.Count; $i++) { $segs[$i].Idx = $i }

function Fmt-T([double]$sec) {
    $s = $sec % 86400
    '{0:00}:{1:00}:{2:00}' -f [math]::Floor($s / 3600), [math]::Floor(($s % 3600) / 60), [math]::Floor($s % 60)
}
function Fmt-Dur([double]$sec) { if ($sec -lt 0) { return '-' }; '{0}m{1:00}s' -f [math]::Floor($sec / 60), [math]::Floor($sec % 60) }
function Median($list) {
    if ($list.Count -eq 0) { return 0 }
    $a = @($list | Sort-Object); $a[[int][math]::Floor(($a.Count - 1) / 2)]
}
function LiveMinutes($s) {
    if ($s.Kind -ne 'world') { return 0 }
    $from = $s.T0; if ($s.LiveT -ge 0) { $from = $s.LiveT }
    [math]::Max(1.0, ($s.T1 - $from) / 60.0)
}
function Dist($e) { (($e.Hits.GetEnumerator() | Sort-Object Key | ForEach-Object { "s$($_.Key):$($_.Value)" }) -join ' ') }

$role = 'solo'
if ($hdr.HostLines -gt 0) { $role = 'host' } elseif ($hdr.PeerLines -gt 0) { $role = 'peer' }
$term = 'NO close marker (hard exit or Alt-F4 - tail may be unflushed)'
if ($fatal.Count -gt 0) { $term = "FATAL ERROR at line $($fatal[0].Split(':')[0])" } elseif ($hdr.Closed) { $term = 'clean (InternalCloseLog)' }

"# log-health: $Path"
"lines=$n  role=$role  root=$($hdr.Root)  cwd=$($hdr.Cwd)"
"$($hdr.Build) | $($hdr.Exes) | $($hdr.Started)"
"termination: $term"
if ($hdr.CrashSave) { "crash save written: $($hdr.CrashSave)" }
""
"## Segments (world = Loading HOM .. Disconnect; live = first [xrr-frame] / set_game_loaded(true) / JOIN_PRE_COMPLETE after HOM)"
"seg kind   level                 lines            time               dur    live@   reasons"
foreach ($s in $segs) {
    $live = '-'; if ($s.LiveLine -gt 0) { $live = Fmt-Dur ($s.LiveT - $s.T0) }
    "{0,-3} {1,-6} {2,-21} {3,-16} {4}-{5} {6,-6} {7,-7} {8}" -f "s$($s.Idx)", $s.Kind, $s.Level, "$($s.Start)-$($s.End)", (Fmt-T $s.T0), (Fmt-T $s.T1), (Fmt-Dur ($s.T1 - $s.T0)), $live, ($s.Reasons -join '; ')
}
""
"## Per-segment health (frame: median-of-medians / worst p99 / worst 1%low / max dt; xrr: per-section worst max ms)"
foreach ($s in $segs) {
    if ($s.FrameN -eq 0 -and $s.StutterN -eq 0 -and $s.ErrLoad + $s.ErrLive -eq 0 -and $s.Mem.Count -eq 0) { continue }
    "s$($s.Idx) $($s.Kind) $($s.Level)"
    if ($s.FrameN -gt 0) {
        $xr = ($s.XrrMax.GetEnumerator() | Sort-Object { $_.Value[0] } -Descending | Select-Object -First 4 | ForEach-Object { '{0}={1}@{2}' -f $_.Key, $_.Value[0], $_.Value[1] }) -join ' '
        "  frame: n=$($s.FrameN) med=$(Median $s.Medians) p99max=$($s.P99Max)@$($s.P99Line) 1%low-min=$($s.LowMin)fps@$($s.LowLine) dtmax=$($s.DtMax)@$($s.DtLine) stutters=$($s.Stutters)"
        "  xrr:   $xr"
    }
    if ($s.StutterN -gt 0) { "  stutter lines=$($s.StutterN) load/stall=$($s.StallN) worst=$($s.StutterMax)ms@$($s.StutterLine)" }
    if ($s.RpcN -gt 0) {
        $mins = [math]::Max(1.0, ($s.T1 - $s.T0) / 60.0)
        $tt = ($s.RpcTypes.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 4 | ForEach-Object { "$($_.Key)=$([math]::Round($_.Value/1024))K" }) -join ' '
        "  rpc-in: frames=$($s.RpcFrames) deferred=$($s.RpcDeferred) $([math]::Round($s.RpcBytes/1024/$mins,1))K/min  top: $tt"
    }
    if ($s.Mem.Count -gt 3) { "  mem:   $(($s.Mem | Select-Object -First 3) -join ' ') | last: $(($s.Mem | Select-Object -Last 3) -join ' ')" }
    elseif ($s.Mem.Count -gt 0) { "  mem:   $($s.Mem -join ' ')" }
    if ($s.GcMax -gt 0) { "  lua-gc after: last=$([math]::Round($s.GcLast/1024))M max=$([math]::Round($s.GcMax/1024))M@$($s.GcLine)" }
    "  errors: load-phase=$($s.ErrLoad) live=$($s.ErrLive) tracebacks=$($s.Trace)"
}
""
"## Lifecycle events (s<seg> line: text)"
$events | Select-Object -First 120

$worlds = @($segs | Where-Object { $_.Kind -eq 'world' })

""
"## Memory trend (first Full Memory Stats sample of each world segment)"
foreach ($s in $worlds) {
    $first = @{}
    foreach ($m in $s.Mem) { $k = $m.Split('=')[0]; if (-not $first.ContainsKey($k)) { $first[$k] = $m } }
    if ($first.Count -gt 0) { "  s$($s.Idx) {0,-20} {1} {2} {3}" -f $s.Level, $first['commit'], $first['heap'], $first['tex'] }
}

function Rank-Table($table, [string]$title, [bool]$liveOnly) {
    ""
    "## $title"
    $rows = foreach ($kv in $table.GetEnumerator()) {
        $e = $kv.Value
        if ($liveOnly -and $e.Live -eq 0) { continue }
        # rates use live hits only: every level replays the same load-phase lines
        $liveSegs = @($e.LiveHits.Keys)
        $rated = @($liveSegs | ForEach-Object { [pscustomobject]@{ Seg = $_; N = $e.LiveHits[$_]; R = $e.LiveHits[$_] / (LiveMinutes $segs[$_]) } } | Sort-Object R)
        $spike = 0.0
        if ($rated.Count -ge 2 -and $rated[-1].N -ge 10) {
            $med = $rated[[int][math]::Floor(($rated.Count - 1) / 2)].R
            if ($med -gt 0) { $spike = $rated[-1].R / $med }
        }
        $flag = ''
        if ($worlds.Count -ge 3 -and $liveSegs.Count -eq 1 -and $e.Hits.Count -eq 1) { $flag = 'ONLY-IN' }
        elseif ($spike -ge 5) { $flag = "SPIKE x$([math]::Round($spike)) s$($rated[-1].Seg)" }
        [pscustomobject]@{ Sig = $kv.Key; E = $e; Flag = $flag; Total = $e.Live + $e.Load; Spike = $spike }
    }
    $rows = @($rows)
    "signatures=$($rows.Count)"
    $rows | Sort-Object @{ e = { if ($_.Flag) { 0 } else { 1 } } }, @{ e = { $_.Total }; Descending = $true } |
        Select-Object -First $Top | ForEach-Object {
            "[{0,-13}] x{1,-6} live={2,-6} first@{3,-7} {4}" -f $_.Flag, $_.Total, $_.E.Live, $_.E.First, $_.Sig
            "             $(Dist $_.E)"
        }
}

Rank-Table $errSigs 'Error signatures seen live (! lines, Lua errors, tracebacks) - flagged first, then by count' $true
$loadOnly = @($errSigs.GetEnumerator() | Where-Object { $_.Value.Live -eq 0 })
""
"## Load-phase-only error signatures: $($loadOnly.Count) signatures, $(($loadOnly | ForEach-Object { $_.Value.Load } | Measure-Object -Sum).Sum) lines (usually missing textures / ogg comments). Top 5:"
$loadOnly | Sort-Object { $_.Value.Load } -Descending | Select-Object -First 5 | ForEach-Object { "  x$($_.Value.Load) first@$($_.Value.First) $($_.Key)" }
Rank-Table $xrrTpl '[xrRazom] message templates - ONLY-IN one level or SPIKE in rate vs other levels, then by count' $false

if ($fatal.Count -gt 0) {
    ""
    "## FATAL block"
    $fatal
}
