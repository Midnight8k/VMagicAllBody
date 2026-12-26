# Builds an optimised Release of the native app and packages it as a self-contained folder, a zip and an installer:
#   dist\VMagicAllBody\VMagicAllBody.exe   (double-click to run; no Qt or build tools needed)
#   dist\VMagicAllBody-<version>-win64.zip
#   dist\VMagicAllBody-<version>-setup.exe   (needs Inno Setup 6; skipped with a warning without it)
#   dist\symbols\VMagicAllBody-<version>.pdb   (keep it: it makes that version's crash reports readable)
#   dist\VMagicAllBody\StreamDeck\VMagicAllBody.streamDeckPlugin   (double-click to install in Stream Deck)
# Usage: powershell -ExecutionPolicy Bypass -File native\tools\package.ps1 [-Out <folder instead of dist>]
param([string]$Out = '')
$ErrorActionPreference = 'Stop'

$native = Split-Path -Parent $PSScriptRoot
$repo = Split-Path -Parent $native
$build = Join-Path $repo 'build-native-release'
$dist = if ($Out) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out) } else { Join-Path $repo 'dist' }
$app = Join-Path $dist 'VMagicAllBody'
$qtDir = if ($env:QT_DIR) { $env:QT_DIR } else { 'C:\Qt\6.10.3\msvc2022_64' }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
$cmakeDir = 'C:\Program Files\CMake\bin'

# Check before emptying the folder: a running copy would leave it half deleted.
if (Get-Process VMagicAllBody -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$app\*" }) {
    throw "VMagicAllBody is running from $app. Close it and run this again."
}

# The executable goes to the top of the folder (CMAKE_INSTALL_BINDIR=.), next to its DLLs and models.
$configure = ''
if (-not (Test-Path (Join-Path $build 'build.ninja'))) {
    $configure = "`"$qtDir\bin\qt-cmake.bat`" -S `"$native`" -B `"$build`" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_BINDIR=. && "
}
# Empty the previous package (its contents only: the folder itself may be open in Explorer).
if (Test-Path $app) { Get-ChildItem -Force $app | Remove-Item -Recurse -Force }
cmd /c "set `"PATH=$cmakeDir;%PATH%`" && `"$vcvars`" >nul 2>nul && $configure cmake --build `"$build`" && cmake --install `"$build`" --prefix `"$app`""
if ($LASTEXITCODE -ne 0) { throw "packaging failed ($LASTEXITCODE)" }
$version = (Select-String -Path (Join-Path $native 'CMakeLists.txt') -Pattern '^\s*VERSION\s+([0-9.]+)' | Select-Object -First 1).Matches[0].Groups[1].Value
$symbols = Join-Path $dist 'symbols'
New-Item -ItemType Directory -Force $symbols | Out-Null
Copy-Item -Force (Join-Path $build 'VMagicAllBody.pdb') (Join-Path $symbols "VMagicAllBody-$version.pdb")

# Stream Deck plugin: the .sdPlugin folder zipped (with the folder itself at the root, '/' separators).
# Entries are written one by one: Windows PowerShell's ZipFile.CreateFromDirectory writes '\' separators.
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$pluginSource = Get-Item (Join-Path $native 'streamdeck\com.vmagicallbody.control.sdPlugin')
$pluginDir = Join-Path $app 'StreamDeck'
New-Item -ItemType Directory -Force $pluginDir | Out-Null
$plugin = Join-Path $pluginDir 'VMagicAllBody.streamDeckPlugin'
if (Test-Path $plugin) { Remove-Item -Force $plugin }
$archive = [System.IO.Compression.ZipFile]::Open($plugin, [System.IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($file in Get-ChildItem -Recurse -File $pluginSource.FullName) {
        $entry = $pluginSource.Name + '/' + $file.FullName.Substring($pluginSource.FullName.Length + 1).Replace('\', '/')
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $entry,
            [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
    }
} finally {
    $archive.Dispose()
}

$zip = Join-Path $dist "VMagicAllBody-$version-win64.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $app -DestinationPath $zip -CompressionLevel Optimal

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
$setup = Join-Path $dist "VMagicAllBody-$version-setup.exe"
if ($iscc) {
    & $iscc /Qp "/DAppVersion=$version" "/DSourceDir=$app" "/DOutputDir=$dist" (Join-Path $native 'installer\VMagicAllBody.iss')
    if ($LASTEXITCODE -ne 0) { throw "building the installer failed ($LASTEXITCODE)" }
} else {
    Write-Warning 'No installer: Inno Setup 6 was not found (https://jrsoftware.org/isdl.php)'
}

$size = (Get-ChildItem -Recurse $app | Measure-Object -Property Length -Sum).Sum / 1MB
Write-Host ("Packaged {0} ({1:N0} MB)" -f $app, $size)
Write-Host ("Zip      {0} ({1:N0} MB)" -f $zip, ((Get-Item $zip).Length / 1MB))
if ($iscc) { Write-Host ("Setup    {0} ({1:N0} MB)" -f $setup, ((Get-Item $setup).Length / 1MB)) }
