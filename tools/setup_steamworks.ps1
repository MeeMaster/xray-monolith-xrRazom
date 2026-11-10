<#
.SYNOPSIS
    Install the Steamworks SDK files a build needs into this checkout.

.DESCRIPTION
    The SDK is Valve's and is not in the repo. Valve serves it only behind a
    Steamworks partner login, so download it from
    https://partner.steamgames.com/downloads/list and pass the zip or its
    extracted folder. Copies sdk\public\steam\*.h to 3rd party\gns\include\steam\,
    steam_api64.lib to 3rd party\steamworks\lib\x64\ and steam_api64.dll to
    xrRazom\bin\, then checks the interface versions the code is written against.

.EXAMPLE
    .\tools\setup_steamworks.ps1 -Sdk C:\Downloads\steamworks_sdk.zip
#>
param(
    [Parameter(Mandatory = $true)][string] $Sdk
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

# GameNetworkingSockets.dll is built against the three networking interfaces;
# the other three are the ones the Steam transport calls.
$expected = [ordered]@{
    'isteamclient.h'             = 'SteamClient023'
    'isteamfriends.h'            = 'SteamFriends018'
    'isteamuser.h'               = 'SteamUser023'
    'isteamnetworkingsockets.h'  = 'SteamNetworkingSockets012'
    'isteamnetworkingutils.h'    = 'SteamNetworkingUtils004'
    'isteamnetworkingmessages.h' = 'SteamNetworkingMessages002'
}

$inc = Join-Path $root '3rd party\gns\include\steam'
$lib = Join-Path $root '3rd party\steamworks\lib\x64'
$bin = Join-Path $root 'xrRazom\bin'

$src = (Resolve-Path -LiteralPath $Sdk).Path
$tmp = $null
if (-not (Get-Item -LiteralPath $src).PSIsContainer) {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "xrr_steamworks_$PID"
    Expand-Archive -LiteralPath $src -DestinationPath $tmp -Force
    $src = $tmp
}
try {
    $api = Get-ChildItem -LiteralPath $src -Recurse -Filter 'steam_api.h' -File |
        Where-Object { $_.Directory.Name -eq 'steam' -and $_.Directory.Parent.Name -eq 'public' } |
        Select-Object -First 1
    if (-not $api) { throw "No public\steam\steam_api.h under $Sdk - is this the Steamworks SDK?" }
    $redist = Join-Path $api.Directory.Parent.Parent.FullName 'redistributable_bin\win64'
    foreach ($f in @('steam_api64.lib', 'steam_api64.dll')) {
        if (-not (Test-Path -LiteralPath (Join-Path $redist $f))) { throw "Missing $f in $redist" }
    }

    foreach ($d in @($inc, $lib, $bin)) { New-Item -Path $d -ItemType Directory -Force | Out-Null }
    Copy-Item (Join-Path $api.DirectoryName '*.h') $inc -Force
    Copy-Item (Join-Path $redist 'steam_api64.lib') $lib -Force
    Copy-Item (Join-Path $redist 'steam_api64.dll') $bin -Force
    Write-Host "Installed $(@(Get-ChildItem $inc -Filter *.h).Count) headers, steam_api64.lib and steam_api64.dll" -ForegroundColor Green
}
finally {
    if ($tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
}

$mismatch = @()
foreach ($h in $expected.Keys) {
    $m = Select-String -LiteralPath (Join-Path $inc $h) -Pattern '#define\s+\w+_INTERFACE_VERSION\s+"(\w+)"' | Select-Object -First 1
    $got = if ($m) { $m.Matches[0].Groups[1].Value } else { '(none)' }
    if ($got -ne $expected[$h]) { $mismatch += "  $h declares $got, the code expects $($expected[$h])" }
}
if ($mismatch) {
    Write-Warning ("This SDK release differs from the one the code was written against:`n" + ($mismatch -join "`n") +
        "`nA networking mismatch also needs a GameNetworkingSockets.dll built for it (README).")
} else {
    Write-Host 'Interface versions match.' -ForegroundColor Green
}
