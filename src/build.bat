@echo off
setlocal

set "REPO_ROOT=%~dp0.."
set "SLN=%~dp0engine.sln"
set "GAME_BIN=D:\Games\Anomaly xrRazom\bin"
set "GAME_SCRIPTS=D:\Games\Anomaly xrRazom\gamedata\scripts"
set "SRC_SCRIPTS=%REPO_ROOT%\..\xrRazom\gamedata\scripts"
set "GNS_DLL_SRC=%REPO_ROOT%\..\xrRazom\bin\GameNetworkingSockets.dll"

set "CONFIG=DX11-AVX"
set "SDK=10.0.20348.0"

set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio 14.0\VC\vcvarsall.bat"
set "MSBUILD=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe"

if not exist "%VCVARS%" goto :err_vcvars
if not exist "%MSBUILD%" goto :err_msbuild

echo.
echo === Setting up VS2015 x64 dev environment ===
call "%VCVARS%" amd64
if errorlevel 1 goto :err_devenv

set "SDK_BIN=C:\Program Files (x86)\Windows Kits\10\bin\%SDK%\x64"
set "SDK_BIN_NET=C:\Program Files (x86)\Windows Kits\10\bin\%SDK%\x86"
set "PATH=%SDK_BIN%;%SDK_BIN_NET%;%PATH%"

echo.
echo === Building %CONFIG% with v140 + Win10 SDK %SDK% ===
cd /d "%~dp0"
"%MSBUILD%" "engine.sln" /p:Configuration=%CONFIG% /p:Platform=x64 /p:WindowsTargetPlatformVersion=%SDK% /m /v:m
if errorlevel 1 goto :err_build

echo.
echo === Deploying exes ===
set "EXE_NAME=AnomalyDX11AVX.exe"
set "BUILD_OUT=%REPO_ROOT%\_build\_game\bin_dbg\%EXE_NAME%"
if not exist "%BUILD_OUT%" goto :err_noout
copy /y "%BUILD_OUT%" "%GAME_BIN%\%EXE_NAME%"

echo === Deploying gns.dll ===
copy /y "%GNS_DLL_SRC%" "%GAME_BIN%\gns.dll"

echo === Deploying Lua scripts (mirror and prune) ===
powershell -NoProfile -Command "& { $Src = '%SRC_SCRIPTS%'; $Dest = '%GAME_SCRIPTS%'; if (-not (Test-Path $Src)) { Write-Host '[ERROR] Source scripts not found at: ' $Src; return }; if (-not (Test-Path $Dest)) { New-Item -ItemType Directory -Path $Dest -Force | Out-Null }; $scripts = Get-ChildItem (Join-Path $Src '*.script'); if ($scripts.Count -eq 0) { Write-Host 'No scripts found in ' $Src; return }; $keep = @{}; foreach ($f in $scripts) { $keep[$f.Name] = $true }; foreach ($existing in Get-ChildItem (Join-Path $Dest '*.script') -ErrorAction SilentlyContinue) { if (-not $keep.ContainsKey($existing.Name)) { Remove-Item $existing.FullName -Force; Write-Host '  - pruned ' $existing.Name } }; foreach ($f in $scripts) { Copy-Item $f.FullName (Join-Path $Dest $f.Name) -Force; Write-Host '    ' $f.Name }; Write-Host '  ' $scripts.Count ' scripts deployed.' }"

echo.
echo === DONE ===
endlocal
exit /b 0

:err_vcvars
echo [ERROR] VS2015 vcvarsall not found: %VCVARS%
exit /b 1
:err_msbuild
echo [ERROR] MSBuild not found: %MSBUILD%
exit /b 1
:err_devenv
echo [ERROR] vcvarsall failed.
exit /b 1
:err_build
echo [ERROR] Build failed.
exit /b 1
:err_noout
echo [ERROR] Expected build output not found: %BUILD_OUT%
exit /b 1
