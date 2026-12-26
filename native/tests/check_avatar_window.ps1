# Launches the app with the avatar popped out and checks, through Win32, that the avatar window is a
# per-pixel-alpha layered window whose transparent pixels pass clicks through and whose avatar pixels
# do not. It only queries window handles; it takes no screenshot of the desktop.
# Usage: powershell -ExecutionPolicy Bypass -File native\tests\check_avatar_window.ps1 -Vrm <path.vrm>
param([Parameter(Mandatory = $true)][string]$Vrm)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$exe = Join-Path $root 'build-native\VMagicAllBody.exe'
$qtDir = if ($env:QT_DIR) { $env:QT_DIR } else { 'C:\Qt\6.10.3\msvc2022_64' }
$env:PATH = "$qtDir\bin;$env:PATH"

Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class AvatarWin {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int pid);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(POINT p);
  [DllImport("user32.dll")] public static extern IntPtr GetAncestor(IntPtr h, uint flags);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int index);
  public static IntPtr Find(int pid, string title) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { int p; GetWindowThreadProcessId(h, out p); var sb = new StringBuilder(256); GetWindowText(h, sb, 256);
      if (p == pid && IsWindowVisible(h) && sb.ToString() == title) { found = h; return false; } return true; }, IntPtr.Zero);
    return found;
  }
  public static IntPtr TopAt(int x, int y) { var p = new POINT { X = x, Y = y }; return GetAncestor(WindowFromPoint(p), 2); }
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
}
"@

$proc = Start-Process $exe -ArgumentList '--new-instance', '--avatar', "`"$Vrm`"", '--pop-out' -PassThru
try {
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $hwnd -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $hwnd = [AvatarWin]::Find($proc.Id, 'VMagic All Body avatar') }
    if ($hwnd -eq [IntPtr]::Zero) { throw 'avatar window did not appear' }
    Start-Sleep -Seconds 2 # let a few frames render
    $r = New-Object AvatarWin+RECT; [AvatarWin]::GetWindowRect($hwnd, [ref]$r) | Out-Null
    $layered = ([AvatarWin]::GetWindowLong($hwnd, -20) -band 0x80000) -ne 0   # GWL_EXSTYLE & WS_EX_LAYERED
    $corner = [AvatarWin]::TopAt($r.L + 4, $r.T + 4)                             # empty top-left corner
    $body = [AvatarWin]::TopAt([int](($r.L + $r.R) / 2), [int]($r.T + ($r.B - $r.T) * 0.45)) # torso
    $results = [ordered]@{
        'window size'                        = "$($r.R - $r.L) x $($r.B - $r.T)"
        'per-pixel alpha (WS_EX_LAYERED)'    = $layered
        'transparent corner clicks through'  = ($corner -ne $hwnd)
        'avatar body receives clicks'        = ($body -eq $hwnd)
    }
    $results.GetEnumerator() | ForEach-Object { '{0,-36} {1}' -f $_.Key, $_.Value }
    if (-not ($layered -and $corner -ne $hwnd -and $body -eq $hwnd)) { exit 1 }
} finally {
    # Close the *main* window (WM_CLOSE): it must also take the desktop avatar window down with it.
    $main = [AvatarWin]::Find($proc.Id, 'VMagic All Body')
    if ($main -ne [IntPtr]::Zero) { [AvatarWin]::PostMessage($main, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
    if (-not $proc.WaitForExit(8000)) { $proc.Kill(); 'closing the main window did NOT quit the app'; exit 1 } else { "closing the main window quits the app (exit code $($proc.ExitCode))" }
}
