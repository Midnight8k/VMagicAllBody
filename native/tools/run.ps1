# Runs the development build with Qt's DLLs on PATH (no windeployqt step needed while developing).
# Usage: powershell -ExecutionPolicy Bypass -File native\tools\run.ps1 [-- app arguments, e.g. --selftest]
$native = Split-Path -Parent $PSScriptRoot
$exe = Join-Path (Split-Path -Parent $native) 'build-native\VMagicAllBody.exe'
$qtDir = if ($env:QT_DIR) { $env:QT_DIR } else { 'C:\Qt\6.10.3\msvc2022_64' }
$env:PATH = "$qtDir\bin;$env:PATH"
if ($args.Count -gt 0) {
    & $exe @args | Out-Host # piping makes PowerShell wait for a windowed app and keep its exit code
} else {
    & $exe
}
exit $LASTEXITCODE
