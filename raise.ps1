Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class W2 {
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
}
'@
$h = [W2]::FindWindowW("RootedMainWindow", "Rooted")
if ($h -eq [IntPtr]::Zero) { Write-Output "not found"; exit 1 }
[W2]::ShowWindow($h, 9) | Out-Null
$topmost = [IntPtr]::new(-1)
$notop = [IntPtr]::new(-2)
[W2]::SetWindowPos($h, $topmost, 0, 0, 0, 0, 0x0003) | Out-Null  # NOMOVE|NOSIZE
[W2]::SetWindowPos($h, $notop, 0, 0, 0, 0, 0x0003) | Out-Null
Write-Output "raised $h"
