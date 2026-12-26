# Downloads native dependencies from nuget.org and GitHub into native/third_party.
#   - Microsoft.ML.OnnxRuntime.DirectML : ONNX Runtime with the DirectML (DX12, any GPU vendor) execution provider
#   - Microsoft.AI.DirectML              : redistributable DirectML.dll matching ONNX Runtime's requirement
#   - miniz                              : reads extension packages, which are zip files
# Usage: powershell -ExecutionPolicy Bypass -File tools\fetch_deps.ps1
$ErrorActionPreference = 'Stop'
$OrtVersion = '1.24.4'
$DmlVersion = '1.15.4'
$MinizVersion = '3.1.2'
$MinizSha256 = 'f0446d863f9c19926ad9483c523fdc42e42b8d4a6a431d27e09d49c79a140d9a'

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

$miniz = Join-Path $tp 'miniz'
if (Test-Path $miniz) {
    Write-Host "miniz $MinizVersion already present"
} else {
    $url = "https://github.com/richgel999/miniz/releases/download/$MinizVersion/miniz-$MinizVersion.zip"
    $zip = Join-Path $env:TEMP "miniz-$MinizVersion.zip"
    Write-Host "Downloading $url"
    Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
    if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $MinizSha256) { throw "$zip is not the file it should be (wrong SHA-256)" }
    Expand-Archive -Path $zip -DestinationPath $miniz -Force
    Remove-Item $zip
}
Write-Host "Dependencies ready in $tp"
