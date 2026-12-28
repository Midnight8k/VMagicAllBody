# Copyright (c) 2026 Midnight8k
# SPDX-License-Identifier: MIT
# Makes a .vmabext package, which VMagic All Body can install, from a folder with a manifest.json.
# Usage: powershell -ExecutionPolicy Bypass -File pack_extension.ps1 <folder> [-Output <file.vmabext>] [-App <VMagicAllBody.exe>] [-Python <python.exe>]
#
# If the program that the manifest names is not in the folder but a Python script of the same name is
# (wave.py for wave.exe), it is turned into a program first. That needs PyInstaller: python -m pip install pyinstaller
#
# The finished package is checked by the app itself (--check-extension), so that what passes here can be installed.
param([Parameter(Mandatory = $true)][string]$Folder, [string]$Output = '', [string]$App = '', [string]$Python = 'python')
$ErrorActionPreference = 'Stop'
$Folder = (Resolve-Path -LiteralPath $Folder).ProviderPath.TrimEnd('\')
$manifestFile = Join-Path $Folder 'manifest.json'
if (-not (Test-Path -LiteralPath $manifestFile)) { throw "there is no manifest.json in $Folder" }
$manifest = [System.IO.File]::ReadAllText($manifestFile) | ConvertFrom-Json
$program = [string]$manifest.run.program
$themes = @($manifest.themes).Where({ $_ }) # a package has a program or themes
if (-not $manifest.id -or -not $manifest.version -or (-not $program -and -not $themes)) { throw 'manifest.json needs "id", "version" and "run.program" or "themes"' }
if (-not $Output) { $Output = "$($manifest.id)-$($manifest.version).vmabext" }
$Output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)

$work = Join-Path ([System.IO.Path]::GetTempPath()) ('vmabext-' + [guid]::NewGuid().ToString('N'))
$stage = Join-Path $work 'package'
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    # Everything in the folder but Python sources, earlier packages and hidden files.
    foreach ($file in Get-ChildItem -LiteralPath $Folder -Recurse -File) {
        $relative = $file.FullName.Substring($Folder.Length + 1)
        if ($relative -match '(^|\\)(__pycache__|\.[^\\]*)(\\|$)' -or $file.Extension -in '.py', '.vmabext') { continue }
        $target = Join-Path $stage $relative
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $target
    }

    $script = if ($program) { Join-Path $Folder ([System.IO.Path]::ChangeExtension($program, '.py')) }
    if ($program -and -not (Test-Path -LiteralPath (Join-Path $stage $program)) -and (Test-Path -LiteralPath $script)) {
        $name = [System.IO.Path]::GetFileNameWithoutExtension($program)
        Write-Host "Turning $name.py into a program..."
        # A folder rather than one file: that one would unpack itself anew at every start. With a console, so
        # that print() works; the app keeps its window hidden and writes the text to the extension's log.
        & $Python -m PyInstaller --noconfirm --log-level WARN --onedir --console --name $name `
            --paths (Join-Path $PSScriptRoot 'python') --distpath (Join-Path $work 'dist') `
            --workpath (Join-Path $work 'build') --specpath $work $script
        if ($LASTEXITCODE -ne 0) { throw "PyInstaller failed. Is it installed? $Python -m pip install pyinstaller" }
        $target = Split-Path -Parent (Join-Path $stage $program)
        New-Item -ItemType Directory -Force -Path $target | Out-Null
        Copy-Item -Recurse -Path (Join-Path $work "dist\$name\*") -Destination $target
    }
    if ($program -and -not (Test-Path -LiteralPath (Join-Path $stage $program))) { throw "the program $program is not in $Folder" }

    # Written entry by entry: Windows PowerShell's own zip commands use '\' in names, which the app refuses.
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $package = Join-Path $work 'package.vmabext'
    $zip = [System.IO.Compression.ZipFile]::Open($package, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($file in Get-ChildItem -LiteralPath $stage -Recurse -File -Force) {
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $file.FullName,
                $file.FullName.Substring($stage.Length + 1).Replace('\', '/'), [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally { $zip.Dispose() }

    if (-not $App) { # built from source, or installed
        $root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
        $App = @("$root\build-native-release\VMagicAllBody.exe", "$root\build-native\VMagicAllBody.exe", "$root\dist\VMagicAllBody\VMagicAllBody.exe",
            "$env:LOCALAPPDATA\Programs\VMagicAllBody\VMagicAllBody.exe") | Where-Object { Test-Path -LiteralPath $_ } | Get-Item | Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName
    }
    if ($App) {
        $env:QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES = '1' # an older app does not know the option
        $result = (cmd /c "`"$App`" --check-extension `"$package`" 2>&1" | Out-String).Trim()
        $good = $LASTEXITCODE -eq 0
        Remove-Item Env:QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES
        if ($result -match 'Unknown option') {
            Write-Warning "$App is too old to check packages, so this one is not checked."
        } elseif (-not $good) {
            throw "the app refuses this package: $result"
        } else {
            Write-Host $result
        }
    } else {
        Write-Warning 'VMagic All Body was not found, so the package is not checked. Name it with -App <VMagicAllBody.exe>.'
    }
    Move-Item -Force -LiteralPath $package -Destination $Output
    Write-Host ('{0} ({1:N1} MB)' -f $Output, ((Get-Item -LiteralPath $Output).Length / 1MB))
} finally {
    Remove-Item -Recurse -Force -LiteralPath $work
}
