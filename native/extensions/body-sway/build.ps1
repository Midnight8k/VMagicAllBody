# Copyright (c) 2026 Midnight8k
# SPDX-License-Identifier: MIT
# Makes the Body Sway package, which VMagic All Body can install. Needs only what Windows comes with.
# Usage: powershell -ExecutionPolicy Bypass -File build.ps1 [-Output <file.vmabext>] [-App <VMagicAllBody.exe>]
param([string]$Output = '', [string]$App = '')
$ErrorActionPreference = 'Stop'
$compiler = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (-not (Test-Path -LiteralPath $compiler)) { throw ".NET Framework 4 was not found: $compiler" }
$stage = Join-Path ([System.IO.Path]::GetTempPath()) ('body-sway-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    & $compiler /nologo /codepage:65001 /optimize+ /warnaserror+ /target:exe /platform:anycpu /reference:System.Web.Extensions.dll `
        "/out:$stage\body_sway.exe" "$PSScriptRoot\body_sway.cs"
    if ($LASTEXITCODE -ne 0) { throw 'body_sway.cs does not compile' }
    Copy-Item -LiteralPath "$PSScriptRoot\manifest.json", "$PSScriptRoot\..\LICENSE" -Destination $stage
    $options = @{ Folder = $stage }
    if ($Output) { $options.Output = $Output }
    if ($App) { $options.App = $App }
    & "$PSScriptRoot\..\pack_extension.ps1" @options
} finally {
    Remove-Item -Recurse -Force -LiteralPath $stage
}
