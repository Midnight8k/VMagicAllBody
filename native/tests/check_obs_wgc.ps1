# Pops the avatar out in both background modes and captures it with Windows Graphics Capture (what OBS
# "Window Capture" uses with the "Windows 10 (1903 and up)" or "Automatic" method). Builds the small
# capture tool on first use. Restores the saved background mode afterwards.
# Usage: powershell -ExecutionPolicy Bypass -File native\tests\check_obs_wgc.ps1 -Vrm <file.vrm> [-OutDir <dir>]
param([Parameter(Mandatory = $true)][string]$Vrm, [string]$OutDir = $env:TEMP, [string]$Exe = '')
$ErrorActionPreference = 'Stop'
$native = Split-Path -Parent $PSScriptRoot
$root = Split-Path -Parent $native
if (-not $Exe) { $Exe = Join-Path $root 'build-native\VMagicAllBody.exe' }
$qtDir = if ($env:QT_DIR) { $env:QT_DIR } else { 'C:\Qt\6.10.3\msvc2022_64' }
$env:PATH = "$qtDir\bin;$env:PATH"
$tool = Join-Path $root 'build-native\wgc_capture.exe'
if (-not (Test-Path $tool)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vcvars = Join-Path (& $vswhere -latest -products * -property installationPath) 'VC\Auxiliary\Build\vcvars64.bat'
    $src = Join-Path $PSScriptRoot 'wgc_capture.cpp'
    cmd /c "`"$vcvars`" >nul 2>nul && cd /d `"$(Split-Path $tool)`" && cl /nologo /std:c++20 /EHsc /O2 `"$src`" d3d11.lib dxgi.lib windowsapp.lib user32.lib >nul"
    if (-not (Test-Path $tool)) { throw 'could not build wgc_capture.exe' }
}
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class Wgc {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr h, out int pid);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int index);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
  public static IntPtr Find(int pid, string title) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { int p; GetWindowThreadProcessId(h, out p); var sb = new StringBuilder(256); GetWindowText(h, sb, 256);
      if (p == pid && IsWindowVisible(h) && sb.ToString() == title) { found = h; return false; } return true; }, IntPtr.Zero);
    return found;
  }
}
"@
$key = 'HKCU:\Software\VMagicAllBody\VMagicAllBody\avatarWindow'
$old = (Get-ItemProperty -Path $key -Name 'solidBackdrop' -ErrorAction SilentlyContinue).solidBackdrop
try {
    foreach ($solid in @($false, $true)) {
        New-Item -Path $key -Force | Out-Null
        Set-ItemProperty -Path $key -Name 'solidBackdrop' -Value ([int]$solid) -Type DWord
        $proc = Start-Process $Exe -ArgumentList '--avatar', "`"$Vrm`"", '--pop-out' -PassThru
        try {
            $h = [IntPtr]::Zero
            for ($i = 0; $i -lt 40 -and $h -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $h = [Wgc]::Find($proc.Id, 'VMagic All Body avatar') }
            if ($h -eq [IntPtr]::Zero) { throw 'avatar window did not appear' }
            Start-Sleep -Seconds 2
            $mode = if ($solid) { 'solid' } else { 'transparent' }
            $layered = ([Wgc]::GetWindowLong($h, -20) -band 0x80000) -ne 0
            $bmp = Join-Path $OutDir "wgc_$mode.bmp"
            $result = & $tool 'VMagic All Body avatar' $bmp
            '{0,-12} layered={1,-5} {2}' -f $mode, $layered, $result
            if (Test-Path $bmp) { $img = [System.Drawing.Image]::FromFile($bmp); $img.Save(($bmp -replace '\.bmp$', '.png'), [System.Drawing.Imaging.ImageFormat]::Png); $img.Dispose() }
        } finally {
            $main = [Wgc]::Find($proc.Id, 'VMagic All Body')
            if ($main -ne [IntPtr]::Zero) { [Wgc]::PostMessage($main, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
            if (-not $proc.WaitForExit(8000)) { $proc.Kill() }
        }
    }
} finally {
    if ($null -eq $old) { Remove-ItemProperty -Path $key -Name 'solidBackdrop' -ErrorAction SilentlyContinue }
    else { Set-ItemProperty -Path $key -Name 'solidBackdrop' -Value $old -Type DWord }
}
