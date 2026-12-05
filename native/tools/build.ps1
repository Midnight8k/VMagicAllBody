# Configures (first run) and builds the native app out-of-tree in ..\build-native.
# Usage: powershell -ExecutionPolicy Bypass -File native\tools\build.ps1 [-Config RelWithDebInfo|Debug|Release]
param([string]$Config = 'RelWithDebInfo')
$ErrorActionPreference = 'Stop'

$native = Split-Path -Parent $PSScriptRoot
$build = Join-Path (Split-Path -Parent $native) 'build-native'
$qtDir = if ($env:QT_DIR) { $env:QT_DIR } else { 'C:\Qt\6.10.3\msvc2022_64' }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
$cmakeDir = 'C:\Program Files\CMake\bin'

$configure = ''
if (-not (Test-Path (Join-Path $build 'build.ninja'))) {
    $configure = "`"$qtDir\bin\qt-cmake.bat`" -S `"$native`" -B `"$build`" -G Ninja -DCMAKE_BUILD_TYPE=$Config && "
}
cmd /c "set `"PATH=$cmakeDir;%PATH%`" && `"$vcvars`" >nul 2>nul && $configure cmake --build `"$build`""
if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
Write-Host "Built $build\VMagicAllBody.exe"
