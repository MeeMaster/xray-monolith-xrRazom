<#
.SYNOPSIS
    Assemble the ModDB pages from the shared section sources.

.DESCRIPTION
    Every section of every page lives once, in content.<lang>.html, delimited by
    "<!-- #id -->" markers. pages.psd1 says which sections each page carries and
    in which languages. This script concatenates them into out\ and checks what
    used to be checked by hand:

      - a page names a section the language it uses does not define  (error)
      - a section is defined but no page ever uses it                (warning)
      - an output has unbalanced block tags                          (error)
      - an output contains an HTML comment                           (error)

    ModDB renders HTML comments as visible text, so outputs carry none - not even
    a DO-NOT-EDIT banner. They are gitignored; the sources are what gets reviewed.

.PARAMETER Page
    Build only these pages instead of every entry in pages.psd1.

.PARAMETER Check
    Verify only - run every check and report, but write nothing. Exits non-zero
    if anything failed, so it works as a pre-commit gate.

.EXAMPLE
    .\Build-ModdbPages.ps1
    .\Build-ModdbPages.ps1 -Page page-slim
    .\Build-ModdbPages.ps1 -Check
#>
[CmdletBinding()]
param(
    [string[]] $Page,
    [switch]   $Check
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$root     = Split-Path -Parent $MyInvocation.MyCommand.Path
$outDir   = Join-Path $root 'out'
$manifest = Import-PowerShellDataFile (Join-Path $root 'pages.psd1')

$errors   = [System.Collections.Generic.List[string]]::new()
$warnings = [System.Collections.Generic.List[string]]::new()

# ── Load sections ────────────────────────────────────────────────────────────
# A marker line starts a section; it runs to the next marker or end of file.
function Read-Sections([string]$path) {
    $sections = [ordered]@{}
    $id = $null
    $buf = [System.Collections.Generic.List[string]]::new()
    foreach ($line in [System.IO.File]::ReadAllLines($path)) {
        if ($line -match '^<!--\s*#([a-z0-9-]+)\s*-->\s*$') {
            if ($id) { $sections[$id] = ($buf -join "`n").Trim("`n") }
            $id = $Matches[1]; $buf.Clear(); continue
        }
        if ($id) { $buf.Add($line) }
    }
    if ($id) { $sections[$id] = ($buf -join "`n").Trim("`n") }
    return $sections
}

$content = @{}
$sourceText = [ordered]@{}
foreach ($f in Get-ChildItem -Path $root -Filter 'content.*.html') {
    $lang = ($f.BaseName -split '\.')[1]
    $content[$lang] = Read-Sections $f.FullName
    # Kept for the comment check below: the preamble never reaches an output,
    # so a malformed comment there is only visible on the source file itself.
    $sourceText[$f.Name] = [System.IO.File]::ReadAllText($f.FullName)
    Write-Host ("  {0}: {1} sections" -f $f.Name, $content[$lang].Count) -ForegroundColor DarkGray
}
if ($content.Count -eq 0) { throw "No content.<lang>.html found in $root" }

# ── Checks that span the whole set ───────────────────────────────────────────
$pages = @(if ($Page) { $Page } else { $manifest.Keys })
foreach ($name in $pages) {
    if (-not $manifest.Contains($name)) { throw "pages.psd1 has no entry '$name'" }
}

$used = @{}
foreach ($name in $manifest.Keys) {
    $spec = $manifest[$name]
    foreach ($lang in $spec.Langs) {
        if (-not $content.ContainsKey($lang)) {
            $errors.Add("$name declares language '$lang' but content.$lang.html is missing")
            continue
        }
        foreach ($id in $spec.Sections) {
            $used["$lang/$id"] = $true
            if (-not $content[$lang].Contains($id)) {
                $errors.Add("$name needs section '#$id' but content.$lang.html does not define it")
            }
        }
    }
}
foreach ($lang in $content.Keys) {
    foreach ($id in $content[$lang].Keys) {
        if (-not $used.ContainsKey("$lang/$id")) {
            $warnings.Add("content.$lang.html defines '#$id' but no page uses it")
        }
    }
}

# ── Per-output checks ────────────────────────────────────────────────────────
function Test-TagBalance([string]$html, [string]$name) {
    foreach ($tag in 'blockquote', 'ul', 'ol', 'li', 'p', 'div', 'blockquote') {
        $open  = ([regex]::Matches($html, "<$tag[\s>]")).Count
        $close = ([regex]::Matches($html, "</$tag>")).Count
        if ($open -ne $close) {
            $errors.Add("$name : <$tag> unbalanced - $open open, $close close")
        }
    }
}

# A '-->' nested inside a comment closes it early and leaks the rest. Only the
# source preamble and section markers may hold comments, and neither is emitted.
function Test-MalformedComments([string]$html, [string]$name) {
    $stripped = [regex]::Replace($html, '<!--.*?-->', '', 'Singleline')
    if ($stripped -match '<!--|-->') {
        $errors.Add("$name : malformed HTML comment - a stray '<!--' or '-->'")
    }
}

function Test-NoComments([string]$html, [string]$name) {
    if ($html -match '<!--|-->') {
        $errors.Add("$name : HTML comment in output - ModDB shows it as text")
    }
}

foreach ($n in $sourceText.Keys) { Test-MalformedComments $sourceText[$n] $n }

# ── Assemble ─────────────────────────────────────────────────────────────────
if (-not $Check -and -not (Test-Path $outDir)) {
    New-Item -Path $outDir -ItemType Directory -Force | Out-Null
}

$utf8NoBom = [System.Text.UTF8Encoding]::new($false)

foreach ($name in $pages) {
    $spec = $manifest[$name]

    $blocks = foreach ($lang in $spec.Langs) {
        $parts = foreach ($id in $spec.Sections) {
            if ($content.ContainsKey($lang) -and $content[$lang].Contains($id)) { $content[$lang][$id] }
        }
        $parts -join "`n`n"
    }

    # Bilingual pages separate their language blocks with a double rule.
    $html = (($blocks) -join "`n`n<hr>`n<hr>`n`n") + "`n"

    Test-TagBalance $html $name
    Test-NoComments $html $name

    if (-not $Check) {
        $path = Join-Path $outDir "$name.html"
        [System.IO.File]::WriteAllText($path, $html, $utf8NoBom)
        Write-Host ("  {0,-12} {1,6} bytes  [{2}]  -> {3}" -f "$name.html", $html.Length, ($spec.Langs -join '+'), $spec.Target) -ForegroundColor Gray
    }
}

# ── Report ───────────────────────────────────────────────────────────────────
foreach ($w in $warnings) { Write-Host "  warn  $w" -ForegroundColor Yellow }
foreach ($e in $errors)   { Write-Host "  ERROR $e" -ForegroundColor Red }

if ($errors.Count) {
    Write-Host "`n$($errors.Count) error(s)." -ForegroundColor Red
    exit 1
}
Write-Host "`nOK$(if ($Check) { ' (check only, nothing written)' } else { " - $($pages.Count) page(s) in out\" })" -ForegroundColor Green
exit 0
