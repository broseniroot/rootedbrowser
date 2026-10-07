# Windows tests of rooted_codec_host (docs/MEDIA-CODECS-PLAN.md §9 step 5).
# Called from tools/ci/installer-ci.ps1 -Step build; can be run by hand:
#   pwsh tools/ci/codec-tests.ps1 -HostExe app\build\Release\rooted_codec_host.exe
# Reference clips are made with ffmpeg (testsrc2 + sine), transcoded with
# --file and checked with ffprobe / ffmpeg: frame count, monotonic pts,
# keyframes where the input has IDR, clean decode, audio length.
# Media Foundation decoders may be missing on Windows Server runners
# (Server-Media-Foundation feature): then decoding tests are SKIPped.
param(
  [Parameter(Mandatory)][string]$HostExe,
  [string]$Work = "$env:TEMP\rooted-codec-tests",
  [string]$Ffmpeg = ""
)
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"
$failures = 0
function Fail($msg) { Write-Host "FAIL $msg"; $script:failures++ }
function Ok($msg) { Write-Host "ok   $msg" }

New-Item -ItemType Directory -Force $Work | Out-Null
$hostExe = (Resolve-Path $HostExe).Path

# Decoders available?
$probe = & $hostExe --probe | ConvertFrom-Json
Write-Host "probe: $(ConvertTo-Json $probe -Compress)"
if (-not $probe.h264 -or -not $probe.aac) {
  $feature = Get-Command Get-WindowsFeature -ErrorAction SilentlyContinue
  if ($feature) {
    $f = Get-WindowsFeature Server-Media-Foundation -ErrorAction SilentlyContinue
    if ($f -and -not $f.Installed) {
      Write-Host "Server-Media-Foundation is not installed (installing needs a reboot)"
      try { Install-WindowsFeature Server-Media-Foundation | Out-Null } catch { Write-Warning "$_" }
    }
  }
  Write-Host "SKIP decoding tests: Media Foundation H.264/AAC decoders not available here"
  exit 0
}

# ffmpeg for reference clips and checks.
if (-not $Ffmpeg) {
  $cmd = Get-Command ffmpeg -ErrorAction SilentlyContinue
  if ($cmd) { $Ffmpeg = $cmd.Source }
}
if (-not $Ffmpeg) {
  $zip = Join-Path $Work "ffmpeg.zip"
  try {
    Invoke-WebRequest "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip" -OutFile $zip
    Expand-Archive $zip -DestinationPath (Join-Path $Work "ffmpeg") -Force
    $Ffmpeg = (Get-ChildItem (Join-Path $Work "ffmpeg") -Recurse -Filter ffmpeg.exe | Select-Object -First 1).FullName
  } catch { Write-Warning "cannot download ffmpeg: $_" }
}
if (-not $Ffmpeg) { Write-Host "SKIP: no ffmpeg"; exit 0 }
$Ffprobe = Join-Path (Split-Path $Ffmpeg) "ffprobe.exe"

function Packets($file, $stream) {
  & $Ffprobe -v error -select_streams $stream -show_entries packet=pts_time,flags -of csv=p=0 $file |
    ForEach-Object { $p = $_.Split(","); [pscustomobject]@{ t = [double]$p[0]; key = $p[1].StartsWith("K") } }
}

$cases = @(
  @{ name = "baseline-720p30-aaclc";  v = "-profile:v baseline -bf 0"; size = "1280x720";  rate = 30; a = "-c:a aac -ac 2";  mov = "frag_keyframe+empty_moov+default_base_moof" },
  @{ name = "main-720p60-aaclc";      v = "-profile:v main -bf 2";     size = "1280x720";  rate = 60; a = "-c:a aac -ac 2";  mov = "frag_keyframe+empty_moov+default_base_moof" },
  # HE-AAC needs libfdk_aac (not in GPL ffmpeg builds): AAC-LC 48 kHz mono instead.
  @{ name = "high-1080p30-aac48k-mono"; v = "-profile:v high -bf 3";   size = "1920x1080"; rate = 30; a = "-c:a aac -ar 48000 -ac 1"; mov = "frag_keyframe+empty_moov+default_base_moof" },
  @{ name = "high-1080p60-cmaf";      v = "-profile:v high -bf 0";     size = "1920x1080"; rate = 60; a = "-c:a aac -ac 2";  mov = "frag_every_frame+empty_moov+default_base_moof" },
  @{ name = "high-720p30-progressive"; v = "-profile:v high -bf 2";    size = "1280x720";  rate = 30; a = "-c:a aac -ac 2";  mov = "" }
)

foreach ($c in $cases) {
  $src = Join-Path $Work "$($c.name).mp4"
  $out = Join-Path $Work "$($c.name)-out"
  $ffargs = @("-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=size=$($c.size):rate=$($c.rate)",
            "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100", "-t", "6",
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-g", "$(2 * $c.rate)") + $c.v.Split(" ") + $c.a.Split(" ")
  if ($c.mov) { $ffargs += @("-movflags", $c.mov) }
  & $Ffmpeg @ffargs $src
  if ($LASTEXITCODE -ne 0) { Fail "$($c.name): ffmpeg could not make the clip"; continue }
  $env:ROOTED_CODEC_DEBUG = "1"
  $res = & $hostExe --file $src $out --chunk 65536 2> "$out.log" | ConvertFrom-Json
  Remove-Item Env:ROOTED_CODEC_DEBUG
  if (-not $res.ok) { Fail "$($c.name): host error $($res.error)"; continue }
  $vin = Packets $src "v"; $vout = Packets "$out.video.webm" "v"
  # ffmpeg's frag_every_frame muxer sometimes writes two samples with the same
  # time; the host keeps one frame per timestamp and puts a keyframe after the
  # resulting hole (MSE would skip to the next keyframe otherwise).
  $tin = @($vin | ForEach-Object { [math]::Round($_.t, 3) } | Sort-Object -Unique)
  if ([math]::Abs($vout.Count - $tin.Count) -gt 1) { Fail "$($c.name): $($vout.Count) video frames, input $($tin.Count)" } else { Ok "$($c.name): $($vout.Count) video frames" }
  $step = 1.0 / $c.rate
  $holes = @(); for ($i = 1; $i -lt $tin.Count; $i++) { if ($tin[$i] - $tin[$i - 1] -gt 1.4 * $step) { $holes += [math]::Round($tin[$i], 2) } }
  $kinList = @($vin | Where-Object key | ForEach-Object { [math]::Round($_.t, 2) })
  $koutList = @($vout | Where-Object key | ForEach-Object { [math]::Round($_.t, 2) })
  $kin = $kinList -join " "; $kout = $koutList -join " "
  $missing = @($kinList | Where-Object { $koutList -notcontains $_ })
  $extra = @($koutList | Where-Object { $kinList -notcontains $_ -and $holes -notcontains $_ })
  # Every input IDR must stay a keyframe (seeking, quality switches). Extra
  # keyframes are valid VP9 and only cost bitrate: reported, not failed.
  if ($missing.Count) { Fail "$($c.name): keyframes $kout, input IDR $kin" }
  elseif ($extra.Count) { Write-Host "note $($c.name): extra keyframes at $($extra -join ' ') (input IDR $kin)" }
  else { Ok "$($c.name): keyframes at IDR ($kout)" }
  if (Test-Path "$out.log") {
    Get-Content "$out.log" | Select-Object -First 12 | ForEach-Object { Write-Host "     host: $_" }
  }
  $sorted = $vout | ForEach-Object t
  $mono = $true; for ($i = 1; $i -lt $sorted.Count; $i++) { if ($sorted[$i] -le $sorted[$i - 1]) { $mono = $false } }
  if (-not $mono) { Fail "$($c.name): video pts not monotonic" }
  & $Ffmpeg -v error -i "$out.video.webm" -f null - 2>&1 | Tee-Object -Variable decodeErrors | Out-Null
  if ($decodeErrors) { Fail "$($c.name): VP9 decode errors" } else { Ok "$($c.name): VP9 decodes cleanly" }
  $aout = Packets "$out.audio.webm" "a"
  $alen = if ($aout.Count) { $aout[-1].t + 0.02 - $aout[0].t } else { 0 }
  if ([math]::Abs($alen - 6.0) -gt 0.1) { Fail "$($c.name): audio length $alen s" } else { Ok "$($c.name): audio $([math]::Round($alen,3)) s, $($aout.Count) Opus packets" }
  Write-Host "     $($c.name): transcoded in $($res.seconds) s (6 s of media)"
}

if ($failures) { Write-Host "$failures codec test(s) failed"; exit 1 }
Write-Host "codec tests passed"
exit 0
