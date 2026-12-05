# Downloads native dependencies from nuget.org into native/third_party.
#   - Microsoft.ML.OnnxRuntime.DirectML : ONNX Runtime with the DirectML (DX12, any GPU vendor) execution provider
#   - Microsoft.AI.DirectML              : redistributable DirectML.dll matching ONNX Runtime's requirement
# Usage: powershell -ExecutionPolicy Bypass -File tools\fetch_deps.ps1
$ErrorActionPreference = 'Stop'
$OrtVersion = '1.24.4'
$DmlVersion = '1.15.4'

$root = Split-Path -Parent $PSScriptRoot
$tp = Join-Path $root 'third_party'
New-Item -ItemType Directory -Force $tp | Out-Null

function Get-NugetPackage([string]$id, [string]$version, [string]$dest) {
    if (Test-Path $dest) { Write-Host "$id $version already present"; return }
    $lower = $id.ToLowerInvariant()
    $url = "https://api.nuget.org/v3-flatcontainer/$lower/$version/$lower.$version.nupkg"
    $zip = Join-Path $env:TEMP "$lower.$version.zip"
    Write-Host "Downloading $url"
    Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
    Expand-Archive -Path $zip -DestinationPath $dest -Force
    Remove-Item $zip
}

Get-NugetPackage 'Microsoft.ML.OnnxRuntime.DirectML' $OrtVersion (Join-Path $tp "onnxruntime-directml")
Get-NugetPackage 'Microsoft.AI.DirectML' $DmlVersion (Join-Path $tp "directml")
Write-Host "Dependencies ready in $tp"
