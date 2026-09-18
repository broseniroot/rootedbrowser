Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class Win32Rect {
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string title);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("shell32.dll")] public static extern IntPtr ExtractAssociatedIcon(IntPtr h, string path, ref int index);
  public struct RECT { public int L, T, R, B; }
}
'@
$h = [Win32Rect]::FindWindowW("RootedMainWindow", "Rooted")
if ($h -eq [IntPtr]::Zero) { Write-Output "window not found"; exit }
$w = New-Object Win32Rect+RECT
$c = New-Object Win32Rect+RECT
[Win32Rect]::GetWindowRect($h, [ref]$w) | Out-Null
[Win32Rect]::GetClientRect($h, [ref]$c) | Out-Null
Write-Output ("window: {0}x{1} at ({2},{3})" -f ($w.R - $w.L), ($w.B - $w.T), $w.L, $w.T)
Write-Output ("client: {0}x{1}" -f ($c.R - $c.L), ($c.B - $c.T))
$idx = 0
$icon = [Win32Rect]::ExtractAssociatedIcon([IntPtr]::Zero, "C:\Users\tobol\Desktop\SenoOS\build\Release\rooted.exe", [ref]$idx)
if ($icon -ne [IntPtr]::Zero) { Write-Output "exe icon: OK (embedded)" } else { Write-Output "exe icon: MISSING" }
