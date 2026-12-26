# Builds the unit tests, runs them together with the app's own checks, and shows how much of src\ they cover.
# Usage: powershell -ExecutionPolicy Bypass -File native\tools\coverage.ps1 [-Minimum 80] [-Only unit|app] [-Open]
#   -Minimum   fail (exit code 1) below this percentage of lines
#   -Only      run only the unit tests, or only the app's own checks (--selftest and others)
#   -Open      open the report in the browser: every file, with the lines that no test runs
# Results, in ..\build-native-coverage\coverage: index.html, coverage.xml (Cobertura) and history.csv.
# src\app\SelfTest.cpp is left out: it is test code itself. With -Only unit, src\main.cpp is not counted either:
# only the app contains it.
param([double]$Minimum = 80, [ValidateSet('', 'unit', 'app')][string]$Only = '', [switch]$Open)
$ErrorActionPreference = 'Stop'

$native = Split-Path -Parent $PSScriptRoot
$build = Join-Path (Split-Path -Parent $native) 'build-native-coverage'
$out = Join-Path $build 'coverage'
$qtDir = if ($env:QT_DIR) { $env:QT_DIR } else { 'C:\Qt\6.10.3\msvc2022_64' }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
$cmakeDir = 'C:\Program Files\CMake\bin'
$collector = Join-Path $vsPath 'Common7\IDE\Extensions\Microsoft\CodeCoverage.Console\Microsoft.CodeCoverage.Console.exe'
if (-not (Test-Path $collector)) { throw "The coverage tool of Visual Studio is missing: $collector" }

$configure = ''
if (-not (Test-Path (Join-Path $build 'build.ninja'))) {
    # Not optimised, so that every line keeps its own instructions.
    $configure = "`"$qtDir\bin\qt-cmake.bat`" -S `"$native`" -B `"$build`" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo " +
        "-DVMAB_COVERAGE=ON `"-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=/Zi /Od /Ob0 /DNDEBUG`" && "
}
cmd /c "set `"PATH=$cmakeDir;%PATH%`" && `"$vcvars`" >nul 2>nul && $configure cmake --build `"$build`""
if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }

New-Item -ItemType Directory -Force $out | Out-Null
$settings = Join-Path $out 'settings.xml'
@'
<Configuration><CodeCoverage>
  <EnableStaticNativeInstrumentation>False</EnableStaticNativeInstrumentation>
  <EnableDynamicNativeInstrumentation>True</EnableDynamicNativeInstrumentation>
  <ModulePaths><Include><ModulePath>.*\\VMagicAllBody\.exe$</ModulePath><ModulePath>.*\\tst_[^\\]*\.exe$</ModulePath></Include></ModulePaths>
  <Sources><Include><Source>.*\\native\\src\\.*</Source></Include><Exclude><Source>.*\\SelfTest\.cpp$</Source></Exclude></Sources>
</CodeCoverage></Configuration>
'@ | Set-Content -Encoding utf8 $settings

$xmlPath = Join-Path $out 'coverage.xml'
if (Test-Path $xmlPath) { Remove-Item -Force $xmlPath }
$env:DOTNET_COVERAGE_NOLOGO = '1'
$env:DOTNET_COVERAGE_TELEMETRY_OPTOUT = '1'
$tests = @('--test-dir', $build, '-j', '4', '--output-on-failure', '--no-tests=error')
if ($Only) { $tests += @('-L', $Only) }
& $collector collect --nologo -s $settings -f cobertura -o $xmlPath "$cmakeDir\ctest.exe" @tests | Out-Host
$testResult = $LASTEXITCODE
if (-not (Test-Path $xmlPath)) { throw 'no coverage was recorded' }

# Every test program contains the same sources: a line counts as covered when any of them ran it.
$files = @{}
$reader = [System.Xml.XmlReader]::Create($xmlPath)
try {
    $lines = $null
    while ($reader.Read()) {
        if ($reader.NodeType -ne [System.Xml.XmlNodeType]::Element) { continue }
        if ($reader.Name -eq 'class') {
            $name = ($reader.GetAttribute('filename') -replace '^.*\\native\\src\\', '').Replace('\', '/')
            if (-not $files.ContainsKey($name)) { $files[$name] = @{} }
            $lines = $files[$name]
        } elseif ($reader.Name -eq 'line') {
            $number = [int]$reader.GetAttribute('number')
            $lines[$number] = $lines[$number] -or ($reader.GetAttribute('hits') -ne '0')
        }
    }
} finally {
    $reader.Dispose()
}
$rows = foreach ($name in $files.Keys) {
    $all = $files[$name]
    $missed = @($all.Keys | Where-Object { -not $all[$_] } | Sort-Object)
    [pscustomobject]@{ File = $name; Lines = $all.Count; Missed = $missed.Count
        Percent = 100.0 * ($all.Count - $missed.Count) / $all.Count; MissedLines = $missed }
}
$rows = @($rows | Sort-Object @{ Expression = 'Missed'; Descending = $true }, File)
$total = ($rows | Measure-Object Lines -Sum).Sum
$covered = $total - ($rows | Measure-Object Missed -Sum).Sum
$percent = 100.0 * $covered / $total

$invariant = [Globalization.CultureInfo]::InvariantCulture
function Format-Percent([double]$Value) { $Value.ToString('0.0', $invariant) + '%' }

# The report: one row per file, which unfolds to the lines that nothing ran.
$html = New-Object Text.StringBuilder
[void]$html.Append(@"
<!DOCTYPE html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>Test coverage</title>
<style>:root{color-scheme:light dark}body{font:15px/1.5 system-ui;max-width:60rem;margin:2rem auto;padding:0 1rem}
summary,.head{display:grid;grid-template-columns:1fr 6rem 8rem;padding:.3rem 0;border-top:1px solid #8886}summary{cursor:pointer}
span{text-align:right}pre{overflow:auto;padding:.5rem 1rem;background:#8882;font:13px/1.45 Consolas,monospace}</style>
<h1>Test coverage: $(Format-Percent $percent)</h1><p>$covered of $total lines, $(Get-Date -Format 'yyyy-MM-dd HH:mm')$(if ($Only) { ", only the '$Only' tests" }).
Open a file to see the lines that no test runs.</p><div class="head"><b>File</b><span><b>Covered</b></span><span><b>Lines missed</b></span></div>
"@)
foreach ($row in $rows) {
    [void]$html.Append("<details><summary>$($row.File)<span>$(Format-Percent $row.Percent)</span><span>$($row.Missed) of $($row.Lines)</span></summary>")
    if ($row.Missed) {
        $source = [IO.File]::ReadAllLines((Join-Path $native "src\$($row.File)"))
        $text = foreach ($n in $row.MissedLines) { '{0,5}  {1}' -f $n, $source[$n - 1] }
        [void]$html.Append('<pre>' + [Net.WebUtility]::HtmlEncode($text -join "`n") + '</pre>')
    }
    [void]$html.Append("</details>`n")
}
[IO.File]::WriteAllText((Join-Path $out 'index.html'), $html.Append('</html>').ToString())

# Compare with the last run of the same tests.
$historyPath = Join-Path $out 'history.csv'
$kind = if ($Only) { $Only } else { 'all' }
$last = if (Test-Path $historyPath) { Import-Csv $historyPath | Where-Object { $_.Tests -eq $kind } | Select-Object -Last 1 }
if ($testResult -eq 0) {
    [pscustomobject]@{ Date = Get-Date -Format 's'; Tests = $kind; Percent = $percent.ToString('0.00', $invariant); Covered = $covered; Lines = $total } |
        Export-Csv -Append -NoTypeInformation -Encoding utf8 $historyPath
}

$rows | Format-Table File, @{ Label = 'Covered'; Expression = { Format-Percent $_.Percent }; Align = 'Right' }, Missed, Lines -AutoSize | Out-Host
$change = if ($last) { ' (last time {0}%)' -f $last.Percent } else { '' }
Write-Host ("Coverage: {0} of the lines, {1} of {2}{3}" -f (Format-Percent $percent), $covered, $total, $change)
Write-Host "Report:   $out\index.html"
if ($Open) { Invoke-Item (Join-Path $out 'index.html') }
if ($testResult -ne 0) { Write-Host 'FAILED: some tests failed, see above.'; exit 1 }
if ($percent -lt $Minimum) { Write-Host "FAILED: below the minimum of $Minimum%."; exit 1 }
