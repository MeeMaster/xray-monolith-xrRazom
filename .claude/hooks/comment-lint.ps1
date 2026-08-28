# PostToolUse gate for the comment conventions in CLAUDE.md.
#
# Scoped to lines the working tree adds on top of HEAD: pre-existing debt never
# blocks an edit, so the gate is a ratchet rather than a wall. Tier A exits 2
# (Claude must fix); Tier B rides back as advisory context.
#
# Any internal failure exits 0 - a broken hook must never block an edit.

$ErrorActionPreference = 'Continue'

try {
    $raw = [Console]::In.ReadToEnd()
    if (-not $raw) { exit 0 }
    $ev = $raw | ConvertFrom-Json

    $file = $ev.tool_input.file_path
    if (-not $file -or -not (Test-Path -LiteralPath $file -PathType Leaf)) { exit 0 }

    $ext = [IO.Path]::GetExtension($file).ToLowerInvariant()
    if ($ext -notin @('.h', '.hpp', '.c', '.cpp', '.script', '.lua')) { exit 0 }
    $isLua = $ext -in @('.script', '.lua')

    $dir = [IO.Path]::GetDirectoryName($file)
    $lines = @(Get-Content -LiteralPath $file)
    if ($lines.Count -eq 0) { exit 0 }

    # Outside a work tree there is no "added lines" notion - do not lint at all.
    if ((& git -C $dir rev-parse --is-inside-work-tree 2>$null) -ne 'true') { exit 0 }

    # Added = anything not yet in HEAD. An untracked file is added in full.
    $added = @{}
    $tracked = & git -C $dir ls-files -- $file 2>$null
    if (-not $tracked) {
        for ($i = 0; $i -lt $lines.Count; $i++) { $added[$i + 1] = $lines[$i] }
    }
    else {
        $ln = 0
        foreach ($d in (& git -C $dir diff -U0 HEAD -- $file 2>$null)) {
            if ($d -match '^@@ -\d+(?:,\d+)? \+(\d+)') { $ln = [int]$Matches[1]; continue }
            if ($d.StartsWith('+++')) { continue }
            if ($d.StartsWith('+')) { $added[$ln] = $d.Substring(1); $ln++ }
        }
    }
    if ($added.Count -eq 0) { exit 0 }

    function Get-CommentText([string]$line) {
        if ($isLua) {
            $i = $line.IndexOf('--')
            if ($i -ge 0) { return $line.Substring($i) }
            return $null
        }
        # Drop URLs first so "https://" is not read as a line comment.
        $l = [regex]::Replace($line, '[A-Za-z][A-Za-z0-9+.-]*://\S*', '')
        $i = $l.IndexOf('//')
        if ($i -ge 0) { return $l.Substring($i) }
        if ($l -match '/\*|^\s*\*(?!/)') { return $l }
        return $null
    }

    $CI = [Text.RegularExpressions.RegexOptions]::IgnoreCase
    $CS = [Text.RegularExpressions.RegexOptions]::None
    $SECT = [char]0xA7

    # Patterns measured against 21936 comment lines in this tree; see the
    # Tier A / Tier B split for why "phase", "pass" and "section" are absent
    # (all three are runtime vocabulary here, not process labels). "stage" is
    # Tier B for the same reason: tsk.stage is a real task field.
    $tierA = @(
        @{ rx = '\d{4}-\d{2}-\d{2}';       o = $CI; why = 'date in a comment' }
        @{ rx = '\b[0-9a-f]{8,40}\b';      o = $CS; why = 'commit ref in a comment' }
        @{ rx = "docs/|\.md\b|$SECT";      o = $CI; why = 'doc path or section ref (they rot)' }
        @{ rx = '\bwave[ -]?\d';           o = $CI; why = 'dev-process label' }
    )
    $tierB = @(
        @{ rx = '\bused to (be|live|sit|do|call|hold)\b|\bformerly\b|\bwas (previously|once)\b'
           o = $CI; why = 'reads like a tombstone for deleted code' }
        @{ rx = '\bduty[ -]?\d'; o = $CI; why = '"duty N" - a dev label unless it names a real invariant' }
        @{ rx = '\bstage[ -]?\d'; o = $CI; why = '"stage N" - a dev label unless it is a task stage' }
    )

    $blocks = @()
    $warns = @()
    foreach ($n in ($added.Keys | Sort-Object)) {
        $text = Get-CommentText $added[$n]
        if (-not $text) { continue }
        $trim = $text.Trim()
        foreach ($r in $tierA) {
            if ([regex]::IsMatch($text, $r.rx, $r.o)) { $blocks += "  ${n}: $($r.why)`n      $trim" }
        }
        foreach ($r in $tierB) {
            if ([regex]::IsMatch($text, $r.rx, $r.o)) { $warns += "  ${n}: $($r.why)`n      $trim" }
        }
    }

    # Long comment blocks: flag a run of 10+ comment lines this edit touched.
    $cmtRx = if ($isLua) { '^\s*--' } else { '^\s*(//|/\*|\*)' }
    $start = 0
    for ($i = 0; $i -le $lines.Count; $i++) {
        $isCmt = ($i -lt $lines.Count) -and ($lines[$i] -match $cmtRx)
        if ($isCmt) {
            if ($start -eq 0) { $start = $i + 1 }
            continue
        }
        if ($start -gt 0) {
            $len = $i - $start + 1
            if ($len -ge 10 -and ($added.Keys | Where-Object { $_ -ge $start -and $_ -le $i })) {
                $warns += "  ${start}-${i}: $len-line comment block - keep it to a few lines"
            }
            $start = 0
        }
    }

    if ($blocks.Count -gt 0) {
        $msg = @(
            "comment-lint: $($blocks.Count) new comment line(s) in $file break the CLAUDE.md conventions."
            ($blocks -join "`n")
            ''
            'No dates, no commit refs, no doc paths or section refs, no stage/wave labels.'
            'Name the mechanism instead - git and the plan docs already hold the history.'
            'Fix these lines, then continue.'
        ) -join "`n"
        if ($warns.Count -gt 0) { $msg += "`n`nAlso worth a look:`n" + ($warns -join "`n") }
        [Console]::Error.WriteLine($msg)
        exit 2
    }

    if ($warns.Count -gt 0) {
        $note = @(
            "comment-lint advisory for ${file}:"
            ($warns -join "`n")
            'Judgement call - fix if they are storytelling, keep if they carry the why.'
        ) -join "`n"
        @{ hookSpecificOutput = @{ hookEventName = 'PostToolUse'; additionalContext = $note } } |
            ConvertTo-Json -Depth 5 -Compress
    }
    exit 0
}
catch { exit 0 }
