<#
    Merges develop into develop-mt with a subject naming the develop tip it
    carried across, so the first-parent line reads as a sync log instead of a
    run of identical "Merge remote-tracking branch" commits.

        .\sync-mt.ps1                       # merge local develop
        .\sync-mt.ps1 -From origin/develop  # fetches first
#>
param([string]$From = 'develop')

$ErrorActionPreference = 'Stop'

$branch = (git rev-parse --abbrev-ref HEAD).Trim()
if ($branch -ne 'develop-mt') { throw "sync-mt: run this on develop-mt (currently on $branch)." }
if (git status --porcelain -uno) { throw "sync-mt: tracked changes present - commit or stash first." }

if ($From -like 'origin/*') { git fetch origin }

$sha = git rev-parse --short --verify "$From^{commit}"
if ($LASTEXITCODE -ne 0) { throw "sync-mt: '$From' does not resolve to a commit." }

$n = [int](git rev-list --count "HEAD..$($sha.Trim())").Trim()
if ($n -eq 0) { Write-Host "sync-mt: already up to date with $From ($($sha.Trim()))."; return }

git merge $From -m "sync(mt): $From through $($sha.Trim()) ($n commit$(if ($n -ne 1) { 's' }))"
if ($LASTEXITCODE -ne 0) {
    throw "sync-mt: merge stopped - resolve the conflicts, then 'git commit' to keep the message."
}
