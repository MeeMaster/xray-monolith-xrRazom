<#
    Driving MSBuild over the solution.

    Kept apart from packing and staging because it is the one step that depends
    on nothing else.
#>

function Invoke-XrrCompile {
    <#
        Build each configuration in turn and return the exes produced.

        The eight solution configurations map onto two project configurations -
        Release and Release-AVX - differing only in which renderer project builds,
        so a full sweep costs two real compiles plus renderer deltas rather than
        eight. They share intermediate directories accordingly, which is also why
        they cannot be built concurrently within one worktree.
    #>
    param(
        [Parameter(Mandatory = $true)][object]   $Xrr,
        [Parameter(Mandatory = $true)][string[]] $Configs,
        [switch] $Force
    )

    if (-not $Xrr.MSBuild) {
        throw "MSBuild not found. Install VS 2022 Build Tools (VCTools + MSVC v143 + Windows11SDK.22621), or set `$MSBuildPath in $($Xrr.LocalConfig)."
    }
    if (-not (Test-Path -LiteralPath $Xrr.Sln)) { throw "Solution not found: $($Xrr.Sln)" }
    if (-not (Test-Path -LiteralPath (Join-Path $Xrr.Root '3rd party\gns\include\steam\steam_api.h'))) {
        throw "Steamworks SDK not installed. Download it from https://partner.steamgames.com/downloads/list, then run .\tools\setup_steamworks.ps1 -Sdk <zip or folder>."
    }

    foreach ($cfg in $Configs) {
        if (-not $XrrExeMap.Contains($cfg)) {
            throw "Unknown configuration '$cfg'. Known: $(($XrrExeMap.Keys) -join ', ')"
        }
    }

    if ($Force) {
        # Recompiles only our own projects, which is far cheaper than the engine. The
        # exe links with /LTCG:INCREMENTAL, which reuses code generated from its
        # .iobj/.ipdb; without them the link regenerates every function.
        Write-Host "Force: dropping xrGame/xrRazom object files and the exe's incremental LTCG state ..." -ForegroundColor Yellow
        $clean = @{ xrGame = @('*.obj'); xrRazom = @('*.obj'); xrEngine = @('*.iobj', '*.ipdb') }
        foreach ($proj in $clean.Keys) {
            Get-ChildItem (Join-Path $Xrr.Root '_build\intermediate') -Directory -ErrorAction SilentlyContinue |
                ForEach-Object {
                    $dir = Join-Path $_.FullName $proj
                    if (Test-Path $dir) {
                        foreach ($pattern in $clean[$proj]) {
                            Get-ChildItem $dir -Filter $pattern -ErrorAction SilentlyContinue | Remove-Item -Force
                        }
                        Write-Host "  cleaned $($_.Name)\$proj" -ForegroundColor DarkYellow
                    }
                }
        }
    }

    foreach ($cfg in $Configs) {
        Write-Host "`nBuilding $cfg ..." -ForegroundColor Cyan
        & $Xrr.MSBuild $Xrr.Sln /p:Configuration=$cfg /p:WindowsTargetPlatformVersion=10.0.22621.0 `
                       /p:PlatformToolset=v143 /m /v:m | Out-Host
        if ($LASTEXITCODE -ne 0) { throw "MSBuild failed for $cfg (exit $LASTEXITCODE)" }

        $exe = Join-Path $Xrr.BuildOut $XrrExeMap[$cfg]
        if (-not (Test-Path -LiteralPath $exe)) { throw "$cfg reported success but produced no exe: $exe" }
    }

    return @($Configs | ForEach-Object { Join-Path $Xrr.BuildOut $XrrExeMap[$_] })
}
