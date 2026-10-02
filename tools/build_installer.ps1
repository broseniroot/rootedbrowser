<#
.SYNOPSIS
  Builds the full offline ROOTED installer (docs/INSTALLER-PLAN.md §11).

.DESCRIPTION
  1. stages the CMake build (tools/stage_installer.py: Node pin + SHA-256, manifest);
  2. compiles installer/rooted.iss with Inno Setup 6.7+ (ISCC.exe);
  3. writes dist\RootedSetup-<version>.exe.sha256 («<hash> *<file>», sha256sum format).
  Code signing is prepared but off (INSTALLER-PLAN §9): pass -Sign together with
  -SignTool "signtool sign /fd sha256 /tr http://timestamp.digicert.com /td sha256 /f cert.pfx /p ... $f"
  when a certificate exists.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\build_installer.ps1 -Build app\build\Release -NodeZip downloads\node-v24.21.0-win-x64.zip
#>
param(
  [Parameter(Mandatory = $true)][string]$Build,
  [string]$NodeZip,
  [string]$CefRoot,
  [string]$Out = "dist",
  [string]$Iscc,
  [string]$VersionOverride,
  [switch]$DownloadNode,
  [switch]$Sign,
  [string]$SignTool
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo

$pin = (Get-Content "tools\installer-runtime.json" -Raw | ConvertFrom-Json).node
if (-not $NodeZip) {
  $NodeZip = Join-Path "downloads" $pin.archive
  if (-not (Test-Path $NodeZip)) {
    if (-not $DownloadNode) { throw "Node archive $NodeZip not found (pass -NodeZip or -DownloadNode)" }
    New-Item -ItemType Directory -Force -Path "downloads" | Out-Null
    Write-Host "Downloading $($pin.url)"
    Invoke-WebRequest -Uri $pin.url -OutFile $NodeZip -UseBasicParsing
  }
}
$hash = (Get-FileHash $NodeZip -Algorithm SHA256).Hash.ToLowerInvariant()
if ($hash -ne $pin.sha256) { throw "Node archive SHA-256 $hash != pinned $($pin.sha256)" }

$stage = Join-Path $Out "stage"
$py = if (Get-Command py -ErrorAction SilentlyContinue) { "py" } else { "python" }
$stageArgs = @("tools\stage_installer.py", "--build", $Build, "--node-zip", $NodeZip, "--out", $stage, "--clean")
if ($CefRoot) { $stageArgs += @("--cef-root", $CefRoot) }
& $py @stageArgs
if ($LASTEXITCODE -ne 0) { throw "staging failed" }

# Inno skips files with the Hidden/System attribute; the staged set must be
# exactly the manifest (the installer verifies it again before committing).
Get-ChildItem $stage -Recurse -Force | Where-Object { $_.Attributes -band ([IO.FileAttributes]::Hidden -bor [IO.FileAttributes]::System) } |
  ForEach-Object { $_.Attributes = $_.Attributes -band -bnot ([IO.FileAttributes]::Hidden -bor [IO.FileAttributes]::System) }

if (-not $Iscc) {
  foreach ($c in @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe", "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe")) {
    if (Test-Path $c) { $Iscc = $c; break }
  }
}
if (-not $Iscc -or -not (Test-Path $Iscc)) { throw "ISCC.exe (Inno Setup 6.7+) not found; pass -Iscc" }

$isccArgs = @("/Qp", "/DStageDir=$((Resolve-Path $stage).Path)", "/DOutputDir=$((Resolve-Path $Out).Path)")
if ($VersionOverride) { $isccArgs += "/DAppVersionOverride=$VersionOverride" }
$isccArgs += "installer\rooted.iss"
& $Iscc @isccArgs
if ($LASTEXITCODE -ne 0) { throw "ISCC failed ($LASTEXITCODE)" }

$version = if ($VersionOverride) { $VersionOverride } else { (Get-Content (Join-Path $stage "rooted-version.txt") -Raw).Trim() }
$exe = Join-Path $Out "RootedSetup-$version.exe"
if ($Sign) {
  if (-not $SignTool) { throw "-Sign needs -SignTool" }
  $f = (Resolve-Path $exe).Path
  Invoke-Expression ($SignTool.Replace('$f', "`"$f`""))
  if ($LASTEXITCODE -ne 0) { throw "signing failed" }
}
$sum = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -Path "$exe.sha256" -Value "$sum *$(Split-Path -Leaf $exe)" -Encoding ascii -NoNewline
Write-Host "Built $exe"
Write-Host "SHA-256 $sum"
