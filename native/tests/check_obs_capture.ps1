# Captures the popped-out avatar window the way OBS "Window Capture" does, in both background modes:
#   BitBlt        - copy from the window's device context (OBS capture method "BitBlt")
#   PrintWindow   - DWM-composed window content (closest stand-in for "Windows 10 (1903 and up)")
# and reports whether the avatar is visible in the captured image and what surrounds it.
# Only the app's own window is captured; nothing else on the desktop.
# Usage: powershell -ExecutionPolicy Bypass -File native\tests\check_obs_capture.ps1 -Vrm <file.vrm> [-OutDir <dir>]
param([Parameter(Mandatory = $true)][string]$Vrm, [string]$OutDir = $env:TEMP)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$exe = Join-Path $root 'build-native\VMagicAllBody.exe'
$qtDir = if ($env:QT_DIR) { $env:QT_DIR } else { 'C:\Qt\6.10.3\msvc2022_64' }
$env:PATH = "$qtDir\bin;$env:PATH"
$key = 'HKCU:\Software\VMagicAllBody\VMagicAllBody\avatarWindow'

Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System; using System.Drawing; using System.Runtime.InteropServices; using System.Text;
public static class ObsCap {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr h, out int pid);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int index);
  [DllImport("user32.dll")] static extern IntPtr GetWindowDC(IntPtr h);
  [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr h, IntPtr dc);
  [DllImport("user32.dll")] static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [DllImport("gdi32.dll")] static extern bool BitBlt(IntPtr dst, int x, int y, int w, int h, IntPtr src, int sx, int sy, int rop);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
  public static IntPtr Find(int pid, string title) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { int p; GetWindowThreadProcessId(h, out p); var sb = new StringBuilder(256); GetWindowText(h, sb, 256);
      if (p == pid && IsWindowVisible(h) && sb.ToString() == title) { found = h; return false; } return true; }, IntPtr.Zero);
    return found;
  }
  public static Bitmap Grab(IntPtr h, bool printWindow) {
    RECT r; GetWindowRect(h, out r);
    var bmp = new Bitmap(r.R - r.L, r.B - r.T);
    using (var g = Graphics.FromImage(bmp)) {
      IntPtr dst = g.GetHdc();
      if (printWindow) { PrintWindow(h, dst, 2); }            // PW_RENDERFULLCONTENT
      else { IntPtr src = GetWindowDC(h); BitBlt(dst, 0, 0, bmp.Width, bmp.Height, src, 0, 0, 0x00CC0020); ReleaseDC(h, src); }
      g.ReleaseHdc(dst);
    }
    return bmp;
  }
}
"@

function Describe([System.Drawing.Bitmap]$bmp) {
    $corner = $bmp.GetPixel(4, 4)
    # The avatar is visible if a fair share of pixels in the middle column differs from the corner colour.
    $differ = 0; $n = 0
    for ($y = [int]($bmp.Height * 0.2); $y -lt [int]($bmp.Height * 0.8); $y += 4) {
        $p = $bmp.GetPixel([int]($bmp.Width / 2), $y); $n++
        if ([Math]::Abs($p.R - $corner.R) + [Math]::Abs($p.G - $corner.G) + [Math]::Abs($p.B - $corner.B) -gt 60) { $differ++ }
    }
    $cornerText = if ($corner.R + $corner.G + $corner.B -lt 30) { 'black' } else { '#{0:X2}{1:X2}{2:X2}' -f $corner.R, $corner.G, $corner.B }
    return [pscustomobject]@{ Background = $cornerText; AvatarVisible = ($differ -gt $n * 0.3) }
}

$old = (Get-ItemProperty -Path $key -Name 'solidBackdrop' -ErrorAction SilentlyContinue).solidBackdrop
try {
    foreach ($solid in @($false, $true)) {
        New-Item -Path $key -Force | Out-Null
        Set-ItemProperty -Path $key -Name 'solidBackdrop' -Value ([int]$solid) -Type DWord
        $proc = Start-Process $exe -ArgumentList '--new-instance', '--avatar', "`"$Vrm`"", '--pop-out' -PassThru
        try {
            $h = [IntPtr]::Zero
            for ($i = 0; $i -lt 40 -and $h -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $h = [ObsCap]::Find($proc.Id, 'VMagic All Body avatar') }
            if ($h -eq [IntPtr]::Zero) { throw 'avatar window did not appear' }
            Start-Sleep -Seconds 2
            $mode = if ($solid) { 'solid' } else { 'transparent' }
            $layered = ([ObsCap]::GetWindowLong($h, -20) -band 0x80000) -ne 0
            foreach ($method in @('BitBlt', 'PrintWindow')) {
                $bmp = [ObsCap]::Grab($h, $method -eq 'PrintWindow')
                $file = Join-Path $OutDir "obs_${mode}_$method.png"
                $bmp.Save($file)
                $d = Describe $bmp
                '{0,-12} layered={1,-5} {2,-12} avatar visible: {3,-5} background: {4}' -f $mode, $layered, $method, $d.AvatarVisible, $d.Background
            }
        } finally {
            $main = [ObsCap]::Find($proc.Id, 'VMagic All Body')
            if ($main -ne [IntPtr]::Zero) { [ObsCap]::PostMessage($main, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
            if (-not $proc.WaitForExit(8000)) { $proc.Kill() }
        }
    }
} finally {
    if ($null -eq $old) { Remove-ItemProperty -Path $key -Name 'solidBackdrop' -ErrorAction SilentlyContinue }
    else { Set-ItemProperty -Path $key -Name 'solidBackdrop' -Value $old -Type DWord }
}
