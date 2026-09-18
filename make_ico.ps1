Add-Type -AssemblyName System.Drawing
$src = [System.Drawing.Image]::FromFile("C:\Users\tobol\Desktop\SenoOS\app\ui\logo-round.png")
$sizes = 16, 24, 32, 48, 64, 128, 256
$ms = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter($ms)
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
$entries = @()
foreach ($s in $sizes) {
  $bmp = New-Object System.Drawing.Bitmap $s, $s
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
  $g.DrawImage($src, 0, 0, $s, $s)
  $g.Dispose()
  $pngStream = New-Object System.IO.MemoryStream
  $bmp.Save($pngStream, [System.Drawing.Imaging.ImageFormat]::Png)
  $entries += ,@($s, $pngStream.ToArray())
  $bmp.Dispose()
  $pngStream.Dispose()
}
foreach ($p in $entries) {
  $dim = if ($p[0] -ge 256) { 0 } else { $p[0] }
  $bw.Write([byte]$dim); $bw.Write([byte]$dim); $bw.Write([byte]0); $bw.Write([byte]0)
  $bw.Write([uint16]1); $bw.Write([uint16]32)
  $bw.Write([uint32]$p[1].Length); $bw.Write([uint32]$offset)
  $offset += $p[1].Length
}
foreach ($p in $entries) { $bw.Write($p[1]) }
$bw.Flush()
[System.IO.File]::WriteAllBytes("C:\Users\tobol\Desktop\SenoOS\app\rooted.ico", $ms.ToArray())
$bw.Dispose(); $ms.Dispose(); $src.Dispose()
Write-Output "rooted.ico created"
