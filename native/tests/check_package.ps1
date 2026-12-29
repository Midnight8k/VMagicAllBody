# Checks that the packaged app in dist\VMagicAllBody runs on its own: Qt, Visual Studio and the build
# folders are removed from PATH, then each subsystem is exercised through the packaged exe.
# Usage: powershell -ExecutionPolicy Bypass -File native\tests\check_package.ps1 [-Vrm <file.vrm>] [-App <folder instead of dist\VMagicAllBody>]
# Close VMagic All Body first: the start-up checks need to be the only copy running.
param([string]$Vrm = '', [string]$App = '')
$ErrorActionPreference = 'Stop'
$native = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path (Split-Path -Parent $native) 'dist\VMagicAllBody' }
$exe = Join-Path $app 'VMagicAllBody.exe'
if (-not (Test-Path $exe)) { throw "no package at $app; run tools\package.ps1 first" }
if (Get-Process VMagicAllBody -ErrorAction SilentlyContinue) { throw 'VMagic All Body is running; close it and run this again' }
$data = Join-Path $env:LOCALAPPDATA 'VMagicAllBody'
if (-not $Vrm) { $Vrm = Join-Path $native 'tests\data\VRM1_Constraint_Twist_Sample.vrm' }

# Only Windows itself on PATH.
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\Wbem"
Remove-Item Env:QT_PLUGIN_PATH -ErrorAction SilentlyContinue
Remove-Item Env:QT_QPA_PLATFORM_PLUGIN_PATH -ErrorAction SilentlyContinue

$results = [ordered]@{}
function Invoke-Packaged([string]$name, [string[]]$arguments, [scriptblock]$ok) {
    $output = & $exe @arguments 2>&1 | Out-String
    $passed = ($LASTEXITCODE -eq 0) -and (& $ok $output)
    $results[$name] = if ($passed) { 'PASS' } else { "FAIL (exit $LASTEXITCODE)`n$output" }
}

Invoke-Packaged 'solver self-test' @('--selftest') { param($o) $o -match '(\d+)/\1 passed' }
# The face must come with its expression scores (the blendshape model is shipped and loads).
Invoke-Packaged 'tracking models (ONNX Runtime + DirectML)' @('--image', (Join-Path $native 'tests\data\portrait.jpg'), '--seated') {
    param($o) $o -match '"device":"DirectML"' -and $o -match '"pose":\{' -and $o -match '"blendshapes":\[' }
$render = Join-Path $env:TEMP 'vmab_package_render.png'
Invoke-Packaged 'avatar rendering (OpenGL, JPEG/PNG textures)' @('--render', $Vrm, '--out', $render, '--pose', 'seated') {
    param($o) (Test-Path $render) -and $o -match 'rendered' }
# A good extension package is accepted, and one with a '\' in a name refused. Installing needs the user's yes.
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
function New-TestExtension([string]$file, [string]$program) {
    Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
    $zip = [System.IO.Compression.ZipFile]::Open($file, [System.IO.Compression.ZipArchiveMode]::Create)
    [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $native 'extensions\examples\wave\manifest.json'), 'manifest.json') | Out-Null
    $zip.CreateEntry($program).Open().Dispose()
    $zip.Dispose()
}
$extension = Join-Path $env:TEMP 'vmab_package_check.vmabext'
New-TestExtension $extension 'wave.exe'
Invoke-Packaged 'extension package check' @('--check-extension', $extension) { param($o)
    New-TestExtension $extension 'data\wave.exe'
    $o -match 'valid extension: com\.vmagicallbody\.wave' -and (& $exe '--check-extension' $extension 2>&1 | Out-String) -match 'not a valid extension' }
Remove-Item -LiteralPath $extension
# What the store offers can be installed.
$store = @(Get-ChildItem -LiteralPath (Join-Path $App 'store') -Filter '*.vmabext' -ErrorAction SilentlyContinue)
foreach ($name in 'theme-installer.vmabext', 'mcp-server.vmabext') {
    $results["the store has $name"] = if ($store.Name -contains $name) { 'PASS' } else { 'FAIL (missing)' }
}
foreach ($file in $store) {
    Invoke-Packaged "store: $($file.Name)" @('--check-extension', $file.FullName) { param($o) $o -match 'valid extension' }
}
Invoke-Packaged 'microphones (Qt Multimedia)' @('--probe-mics') { param($o) $o -match 'opened' }

# The GUI: the main window must appear and close cleanly.
$proc = Start-Process $exe -PassThru
$shown = $false
for ($i = 0; $i -lt 40 -and -not $shown; $i++) {
    Start-Sleep -Milliseconds 250
    $proc.Refresh()
    $shown = $proc.MainWindowTitle -eq 'VMagic All Body'
}
# While it runs, the Stream Deck control channel must answer with the app's state.
$remote = 'not tried'
if ($shown) {
    try {
        $ws = New-Object System.Net.WebSockets.ClientWebSocket
        $ws.ConnectAsync([Uri]'ws://127.0.0.1:39590', [Threading.CancellationToken]::None).Wait(3000) | Out-Null
        $buffer = New-Object byte[] 4096
        $segment = New-Object System.ArraySegment[byte] -ArgumentList (, $buffer)
        $receive = $ws.ReceiveAsync($segment, [Threading.CancellationToken]::None)
        $remote = if ($receive.Wait(3000)) { [Text.Encoding]::UTF8.GetString($buffer, 0, $receive.Result.Count) } else { 'no answer' }
        $ws.Dispose()
    } catch { $remote = $_.Exception.Message }
}
$results['Stream Deck control channel (port 39590)'] = if ($remote -match '"event":"state"') { 'PASS' } else { "FAIL ($remote)" }
# Starting it again must hand over to the running copy and exit.
$again = Start-Process $exe -PassThru
$handedOver = $again.WaitForExit(6000)
if (-not $handedOver) { $again.Kill() }
$results['second start hands over to the first'] = if ($shown -and $handedOver -and $again.ExitCode -eq 0 -and -not $proc.HasExited) { 'PASS' } else { "FAIL (exited $handedOver)" }
if ($shown) { $proc.CloseMainWindow() | Out-Null }
$exited = $proc.WaitForExit(8000)
if (-not $exited) { $proc.Kill() }
$results['main window opens and closes'] = if ($shown -and $exited -and $proc.ExitCode -eq 0) { 'PASS' } else { "FAIL (shown $shown, exited $exited)" }

# A windowed program (subsystem 2) opens no terminal; a console one (3) does.
$bytes = [System.IO.File]::ReadAllBytes($exe)
$subsystem = [BitConverter]::ToUInt16($bytes, [BitConverter]::ToInt32($bytes, 0x3C) + 0x5C)
$results['no terminal window'] = if ($subsystem -eq 2) { 'PASS' } else { "FAIL (subsystem $subsystem)" }

# Diagnostics: the run above is in the log, and a crash leaves a report.
$version = (Get-Item $exe).VersionInfo.ProductVersion
$log = Join-Path $data 'logs\VMagicAllBody.log'
$logText = if (Test-Path $log) { Get-Content -Raw $log } else { '' }
$results['log file'] = if ($version -and $logText -match "VMagic All Body $([regex]::Escape($version)) started" -and
    $logText -match 'Tracking models loaded') { 'PASS' } else { 'FAIL' }
$before = @(Get-ChildItem (Join-Path $data 'crashes') -Filter *.dmp -ErrorAction SilentlyContinue).FullName
$crash = Start-Process $exe -ArgumentList '--crash-test' -PassThru
if (-not $crash.WaitForExit(20000)) { $crash.Kill() }
$report = Get-ChildItem (Join-Path $data 'crashes') -Filter *.dmp -ErrorAction SilentlyContinue | Where-Object { $before -notcontains $_.FullName }
$results['crash report'] = if ($report -and $report.Length -gt 0) { 'PASS' } else { 'FAIL' }
$report | Remove-Item -Force # it was only a test

$licenses = 'THIRD-PARTY-NOTICES', 'LGPL-3.0', 'GPL-3.0', 'LGPL-2.1', 'Apache-2.0', 'ONNXRuntime-LICENSE', 'DirectML-LICENSE', 'miniz-LICENSE'
$missing = $licenses | Where-Object { -not (Test-Path (Join-Path $App "licenses\$_.txt")) }
$results['license texts'] = if ($missing) { "FAIL (missing $missing)" } else { 'PASS' }

# The Stream Deck plugin file: a zip with the .sdPlugin folder at its root and '/' separators.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$pluginFile = Join-Path $app 'StreamDeck\VMagicAllBody.streamDeckPlugin'
$entries = if (Test-Path $pluginFile) { $z = [System.IO.Compression.ZipFile]::OpenRead($pluginFile); $z.Entries.FullName; $z.Dispose() } else { @() }
$results['Stream Deck plugin file'] = if (($entries -contains 'com.vmagicallbody.control.sdPlugin/manifest.json') -and
    ($entries -contains 'com.vmagicallbody.control.sdPlugin/plugin.js') -and -not ($entries -like '*\*')) { 'PASS' } else { "FAIL ($($entries.Count) entries)" }

$results.GetEnumerator() | ForEach-Object { '{0,-48} {1}' -f $_.Key, $_.Value }
if ($results.Values | Where-Object { $_ -ne 'PASS' }) { exit 1 }
