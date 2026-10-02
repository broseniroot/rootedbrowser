<#
.SYNOPSIS
  Installer scenario matrix on real Windows (CI windows-latest, VM, Windows Sandbox).
  Same scenarios as installer/tests/wine-tests.sh (INSTALLER-PLAN §8 «Тесты»).

.DESCRIPTION
  Needs three installers of increasing version built from a staging folder whose
  rooted.exe / rooted_module_host.exe are installer/tests/stub/rooted_stub.c
  (identical installer logic, no CEF window), plus stub/locker.exe:
    tools\build_installer.ps1 -Build <stub build> -VersionOverride 8.9.5.6 ...
  DESTRUCTIVE for ROOTED state of the current user: removes %LOCALAPPDATA%\Rooted,
  the ROOTED registry keys and installs. Run only on a test machine.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File installer\tests\run-installer-tests.ps1 -Dist dist -Locker dist\locker.exe -V1 8.9.5.5 -V2 8.9.5.6 -V3 8.9.5.7
#>
param(
  [Parameter(Mandatory = $true)][string]$Dist,
  [Parameter(Mandatory = $true)][string]$Locker,
  [string]$V1 = "8.9.5.5", [string]$V2 = "8.9.5.6", [string]$V3 = "8.9.5.7",
  [string]$Logs = "$env:TEMP\rooted-installer-tests",
  [string[]]$Only
)
$ErrorActionPreference = "Continue"
$Dist = (Resolve-Path $Dist).Path
$Locker = (Resolve-Path $Locker).Path
New-Item -ItemType Directory -Force -Path $Logs | Out-Null
$Guid = "741C8885-F600-4765-9047-06E02EA8C63A"
$UKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{$Guid}_is1"
$App = Join-Path $env:LOCALAPPDATA "Programs\Rooted"
$Prof = Join-Path $env:LOCALAPPDATA "Rooted"
$Docs = [Environment]::GetFolderPath("MyDocuments")
$Desk = [Environment]::GetFolderPath("Desktop")
$StartM = [Environment]::GetFolderPath("Programs")
# Folders Windows and the test harness change on their own; not part of the
# "nothing outside the install folder disappeared" check. On GitHub runners
# %TEMP% is an 8.3 short path (C:\Users\RUNNER~1\...) while Get-ChildItem returns
# long paths, so the temp folder is listed in both spellings.
$Volatile = @($env:TEMP, (Join-Path $env:LOCALAPPDATA "Temp"),
              (Join-Path $env:APPDATA "Microsoft\Windows\Recent\AutomaticDestinations"),
              (Join-Path $env:APPDATA "Microsoft\Windows\Recent\CustomDestinations"),
              # Shell/search caches Windows rotates in the background (seen on runners).
              (Join-Path $env:LOCALAPPDATA "Microsoft\Windows\Caches"),
              (Join-Path $env:LOCALAPPDATA "Microsoft\Windows\Explorer"),
              (Join-Path $env:LOCALAPPDATA "Microsoft\Windows\INetCache"))
$script:AppDir = $App
$script:Pass = 0; $script:Fail = 0; $script:Failed = @(); $script:Cur = ""

function Check([string]$what, [scriptblock]$cond) {
  $r = $false
  try { $r = [bool](& $cond) } catch { $r = $false }
  if ($r) { $script:Pass++; Write-Host "  ok   $what" }
  else { $script:Fail++; $script:Failed += "${script:Cur}: $what"; Write-Host "  FAIL $what" -ForegroundColor Red }
}
function RegVal($key, $name) { try { (Get-ItemProperty -Path $key -Name $name -ErrorAction Stop).$name } catch { $null } }
function Setup([string]$v, [string]$log, [string[]]$extra = @()) {
  $p = Start-Process -FilePath (Join-Path $Dist "RootedSetup-$v.exe") -PassThru -Wait `
    -ArgumentList (@("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$Logs\$log.log`"") + $extra)
  return $p.ExitCode
}
function Unins([string]$log, [string[]]$extra = @()) {
  $u = Join-Path $script:AppDir "installer\unins000.exe"
  $p = Start-Process -FilePath $u -PassThru -Wait -ArgumentList (@("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$Logs\$log.log`"") + $extra)
  # The uninstaller re-launches itself from %TEMP%; wait for that copy too.
  for ($i = 0; $i -lt 120; $i++) { if (-not (Get-Process | Where-Object { $_.ProcessName -like "_iu*" -or $_.ProcessName -like "unins*" })) { break }; Start-Sleep -Milliseconds 500 }
  return $p.ExitCode
}
function ManifestEntries { Get-Content (Join-Path $script:AppDir "installer\install-manifest.txt") | Where-Object { $_ -and -not $_.StartsWith("#") } | ForEach-Object { , ($_ -split "`t") } }
function ManifestOk {
  $ok = $true
  foreach ($e in ManifestEntries) {
    $f = Join-Path $script:AppDir $e[2]
    if (-not (Test-Path -LiteralPath $f -PathType Leaf)) { Write-Host "    missing $($e[2])"; $ok = $false; continue }
    if ((Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLowerInvariant() -ne $e[0]) { Write-Host "    hash $($e[2])"; $ok = $false }
  }
  return $ok
}
function Snapshot($root, $exclude) {
  Get-ChildItem -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue -Attributes !ReparsePoint |
    Where-Object { $p = $_.FullName; -not ($exclude | Where-Object { $p.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }) } |
    ForEach-Object { $_.FullName } | Sort-Object
}
function Junction($link, $target) { cmd /c mklink /J "`"$link`"" "`"$target`"" | Out-Null }
function FakeProfile([int]$schema = 1) {
  New-Item -ItemType Directory -Force -Path "$Prof\Default" | Out-Null
  Set-Content -Path "$Prof\.rooted-profile" -Value "{`"product`":`"ROOTED`",`"schema`":$schema,`"lastVersion`":`"$V1`"}" -NoNewline
  Set-Content -Path "$Prof\Default\Bookmarks" -Value "bookmarks"
}
function Reset {
  Get-Process rooted, rooted_module_host, locker -ErrorAction SilentlyContinue | Stop-Process -Force
  Get-Process node -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "*\Rooted\runtime\node\*" } | Stop-Process -Force
  Start-Sleep -Milliseconds 500
  foreach ($k in @("HKCU:\Software\Rooted", $UKey, "HKCU:\Software\Clients\StartMenuInternet\Rooted", "HKCU:\Software\Classes\RootedHTML",
                   "HKCU:\Software\Classes\RootedURL", "HKCU:\Software\Microsoft\Windows\CurrentVersion\App Paths\rooted.exe",
                   "HKLM:\Software\Rooted", "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{$Guid}_is1",
                   "HKLM:\Software\Clients\StartMenuInternet\Rooted", "HKLM:\Software\Classes\RootedHTML", "HKLM:\Software\Classes\RootedURL")) {
    Remove-Item -Path $k -Recurse -Force -ErrorAction SilentlyContinue
  }
  foreach ($root in @("HKCU:", "HKLM:")) { Remove-ItemProperty -Path "$root\Software\RegisteredApplications" -Name ROOTED -ErrorAction SilentlyContinue }
  Get-ChildItem "HKCU:\Software\Microsoft\Windows\CurrentVersion\RunOnce" -ErrorAction SilentlyContinue | Out-Null
  foreach ($d in @($App, $Prof, "$Docs\rooted-test", "C:\Games", "$env:ProgramFiles\Rooted", "$env:USERPROFILE\outside-target", "$env:USERPROFILE\Rooted")) {
    if (Test-Path -LiteralPath $d) { cmd /c rmdir /s /q "`"$d`"" | Out-Null }
  }
  Get-ChildItem $env:LOCALAPPDATA -Directory -Filter "Rooted.backup-*" -ErrorAction SilentlyContinue | ForEach-Object { cmd /c rmdir /s /q "`"$($_.FullName)`"" | Out-Null }
  Remove-Item "$Desk\Rooted.lnk", "$StartM\Rooted.lnk" -Force -ErrorAction SilentlyContinue
  $script:AppDir = $App
}

function T-Fresh {
  Reset
  Check "exit code 0" { (Setup $V1 fresh) -eq 0 }
  Check "rooted.exe installed" { Test-Path "$App\rooted.exe" }
  Check "files match manifest (sha256)" { ManifestOk }
  Check "file count = manifest + 5" { (Get-ChildItem $App -Recurse -File -Force).Count -eq (@(ManifestEntries).Count + 5) }
  Check "marker has appid" { (Get-Content "$App\.rooted-install") -contains "appid={$Guid}" }
  Check "no pending/backup folder" { -not (Test-Path "$App\.rooted-pending") -and -not (Test-Path "$App\.rooted-backup") }
  Check "uninstall key version" { (RegVal $UKey DisplayVersion) -eq $V1 }
  Check "ModifyPath -> RootedSetup.exe" { (RegVal $UKey ModifyPath) -like "*installer\RootedSetup.exe*" -and (Test-Path "$App\installer\RootedSetup.exe") }
  Check "InstallGuid = marker" { "install=$(RegVal 'HKCU:\Software\Rooted\Install' InstallGuid)" -in (Get-Content "$App\.rooted-install") }
  Check "handoff Pending=1, ProfileReused=0" { (RegVal 'HKCU:\Software\Rooted\Setup' Pending) -eq 1 -and (RegVal 'HKCU:\Software\Rooted\Setup' ProfileReused) -eq 0 }
  Check "browser registered" { (RegVal 'HKCU:\Software\RegisteredApplications' ROOTED) -eq 'Software\Clients\StartMenuInternet\Rooted\Capabilities' }
  Check "ProgID command" { (RegVal 'HKCU:\Software\Classes\RootedHTML\shell\open\command' '(default)') -like '*rooted.exe" -- "%1"' }
  Check "Start menu + desktop shortcuts" { (Test-Path "$StartM\Rooted.lnk") -and (Test-Path "$Desk\Rooted.lnk") }
  Check "shortcut AppUserModelID / target" { (New-Object -ComObject WScript.Shell).CreateShortcut("$StartM\Rooted.lnk").TargetPath -eq "$App\rooted.exe" }
  Check "profile not created by setup" { -not (Test-Path $Prof) }
}

function T-UninstallKeep {
  New-Item -ItemType Directory -Force -Path "$Docs\rooted-test" | Out-Null
  Set-Content "$Docs\rooted-test\doc.txt" "precious"
  Set-Content "$App\user-notes.txt" "mine"; Set-Content "$App\ui\user.css" "mine"
  Junction "$App\docs-link" "$Docs\rooted-test"
  FakeProfile
  Set-Content "$Desk\foreign.txt" "keep"
  $excl = @($App, "$StartM\Rooted.lnk", "$Desk\Rooted.lnk") + $Volatile
  $before = Snapshot $env:USERPROFILE $excl
  Start-Process "$App\rooted.exe" | Out-Null
  Start-Process "$App\rooted_module_host.exe" -ArgumentList "--host" | Out-Null
  Start-Process "$App\runtime\node\node.exe" -ArgumentList "-e", "setInterval(()=>{},1000)" -WindowStyle Hidden | Out-Null
  Start-Sleep 3
  Check "uninstall exit 0" { (Unins keep) -eq 0 }
  Check "rooted.exe and node removed" { -not (Test-Path "$App\rooted.exe") -and -not (Test-Path "$App\runtime\node\node.exe") }
  Check "user files kept" { (Test-Path "$App\user-notes.txt") -and (Test-Path "$App\ui\user.css") }
  Check "junction target untouched" { Test-Path "$Docs\rooted-test\doc.txt" }
  Check "profile kept" { Test-Path "$Prof\Default\Bookmarks" }
  Check "marker removed" { -not (Test-Path "$App\.rooted-install") }
  Check "uninstall key removed" { -not (Test-Path $UKey) }
  Check "browser registration removed" { -not (Test-Path 'HKCU:\Software\Clients\StartMenuInternet\Rooted') -and -not (RegVal 'HKCU:\Software\RegisteredApplications' ROOTED) }
  Check "OpenWithProgids value removed" { -not (RegVal 'HKCU:\Software\Classes\.html\OpenWithProgids' RootedHTML) }
  Check "shortcuts removed" { -not (Test-Path "$StartM\Rooted.lnk") -and -not (Test-Path "$Desk\Rooted.lnk") }
  Check "foreign desktop file kept" { Test-Path "$Desk\foreign.txt" }
  Check "Setup handoff key removed" { -not (Test-Path 'HKCU:\Software\Rooted\Setup') }
  Check "no ROOTED process left" { -not (Get-Process rooted, rooted_module_host -ErrorAction SilentlyContinue) }
  $after = Snapshot $env:USERPROFILE (@($App) + $Volatile)
  $gone = @(Compare-Object @($before) @($after) | Where-Object SideIndicator -eq "<=" | ForEach-Object InputObject)
  $gone | Select-Object -First 20 | ForEach-Object { Write-Host "    gone: $_" }
  Check "nothing outside the install folder disappeared" { $gone.Count -eq 0 }
  Check "journal written" { Get-ChildItem $env:TEMP -Filter "RootedUninstall-*.log" }
  Remove-Item "$Desk\foreign.txt" -Force
}

function T-ReinstallReuse {
  Check "exit 0" { (Setup $V1 reuse) -eq 0 }
  Check "same folder (Rooted, not Rooted\Rooted)" { (Test-Path "$App\rooted.exe") -and -not (Test-Path "$App\Rooted") }
  Check "user file still there" { Test-Path "$App\user-notes.txt" }
  Check "handoff ProfileReused=1" { (RegVal 'HKCU:\Software\Rooted\Setup' ProfileReused) -eq 1 }
  Check "no backup made" { -not (Get-ChildItem $env:LOCALAPPDATA -Directory -Filter "Rooted.backup-*") }
}

function T-DryRun {
  $before = Snapshot $App @()
  Unins dry @("/DRYRUN", "/DELETEPROFILE") | Out-Null
  Check "dry run deleted nothing" { -not (Compare-Object @($before) @(Snapshot $App @())) -and (Test-Path "$Prof\Default\Bookmarks") }
  Check "uninstall key still there" { Test-Path $UKey }
  $j = Get-ChildItem $env:TEMP -Filter "RootedUninstall-*.log" | Sort-Object LastWriteTime | Select-Object -Last 1
  Check "journal lists files and profile" { (Select-String -Path $j.FullName -Pattern "would delete: .*rooted.exe" -Quiet) -and (Select-String -Path $j.FullName -Pattern "would delete folder: " -Quiet) }
}

function T-UpgradeRunning {
  Remove-Item 'HKCU:\Software\Rooted\Setup' -Recurse -ErrorAction SilentlyContinue
  $guid = RegVal 'HKCU:\Software\Rooted\Install' InstallGuid
  Start-Process "$App\rooted.exe" -ArgumentList "--stubborn" | Out-Null
  Start-Sleep 2
  Check "exit 0" { (Setup $V2 upgrade) -eq 0 }
  Check "version $V2" { (RegVal $UKey DisplayVersion) -eq $V2 -and ((Get-Content "$App\.rooted-install") -contains "version=$V2") }
  Check "same InstallGuid" { (RegVal 'HKCU:\Software\Rooted\Install' InstallGuid) -eq $guid }
  Check "no first-run handoff on upgrade" { -not (RegVal 'HKCU:\Software\Rooted\Setup' Pending) }
  Check "files ok" { ManifestOk }
  Check "stubborn browser was terminated" { Select-String -Path "$Logs\upgrade.log" -Pattern "terminate pid" -Quiet }
}

function T-Downgrade {
  Check "older installer refused silently" { (Setup $V1 downgrade) -ne 0 }
  Check "still $V2" { (RegVal $UKey DisplayVersion) -eq $V2 }
  Check "/ALLOWDOWNGRADE accepted" { (Setup $V1 downgrade2 @("/ALLOWDOWNGRADE")) -eq 0 -and (RegVal $UKey DisplayVersion) -eq $V1 }
}

function T-ModifyRepair {
  Check "modify exit 0" { (Setup $V1 modify @('/TASKS="browser,transferext"')) -eq 0 }
  Check "node removed (component off)" { -not (Test-Path "$App\runtime\node\node.exe") }
  Check "desktop shortcut removed, Start kept" { -not (Test-Path "$Desk\Rooted.lnk") -and (Test-Path "$StartM\Rooted.lnk") }
  Check "files ok" { ManifestOk }
  Check "modify2 exit 0" { (Setup $V1 modify2 @('/TASKS="desktopicon,mcpnode,transferext"')) -eq 0 }
  Check "node back, browser registration removed" { (Test-Path "$App\runtime\node\node.exe") -and -not (Test-Path 'HKCU:\Software\Clients\StartMenuInternet\Rooted') }
  Set-Content "$App\rooted-logo.ico" "broken"; Remove-Item "$App\libcef.dll"
  Check "repair exit 0" { (Setup $V1 repair @('/TASKS="desktopicon,browser,mcpnode,transferext"')) -eq 0 }
  Check "repair restored files" { ManifestOk }
  Check "repair counted damage" { Select-String -Path "$Logs\repair.log" -Pattern "repair: 2 differed" -Quiet }
  Check "user file survived" { Test-Path "$App\user-notes.txt" }
}

function T-CommitFailure {
  $v = RegVal $UKey DisplayVersion
  $lock = Start-Process $Locker -ArgumentList "`"$App\resources.pak`"" -PassThru -WindowStyle Hidden
  Start-Sleep 1
  Check "exit code 9 on failed commit" { (Setup $V2 lockfail) -eq 9 }
  Check "version unchanged" { (RegVal $UKey DisplayVersion) -eq $v -and ((Get-Content "$App\.rooted-install") -contains "version=$v") }
  Check "no pending/backup left" { -not (Test-Path "$App\.rooted-pending") -and -not (Test-Path "$App\.rooted-backup") }
  # Hash only after the locker is gone: it holds resources.pak exclusively.
  Stop-Process $lock -Force; $lock.WaitForExit(10000) | Out-Null
  Check "old files intact" { ManifestOk }
}

function T-CleanProfileAndDelete {
  Check "uninstall exit 0" { (Unins keep2) -eq 0 }
  Check "clean install exit 0" { (Setup $V1 clean @("/PROFILE=clean")) -eq 0 }
  Check "backup Rooted.backup-* created" { Get-ChildItem $env:LOCALAPPDATA -Directory -Filter "Rooted.backup-*" | Where-Object { Test-Path "$($_.FullName)\Default\Bookmarks" } }
  Check "handoff ProfileReused=0" { (RegVal 'HKCU:\Software\Rooted\Setup' ProfileReused) -eq 0 }
  FakeProfile
  New-Item -ItemType Directory -Force "$env:USERPROFILE\outside-target" | Out-Null
  Set-Content "$env:USERPROFILE\outside-target\x.txt" "keep"
  Junction "$Prof\link-out" "$env:USERPROFILE\outside-target"
  Check "uninstall /DELETEPROFILE exit 0" { (Unins delete @("/DELETEPROFILE")) -eq 0 }
  Check "profile deleted" { -not (Test-Path $Prof) }
  Check "junction target outside the profile kept" { Test-Path "$env:USERPROFILE\outside-target\x.txt" }
  Check "backup of the old profile kept" { Get-ChildItem $env:LOCALAPPDATA -Directory -Filter "Rooted.backup-*" }
}

function T-ForbiddenDirs {
  Reset
  foreach ($d in @("$env:WINDIR\Rooted", "$Desk\Rooted", $env:LOCALAPPDATA, $Prof, "\\localhost\C$\Rooted")) {
    Check "refused: $d" { (Setup $V1 forbidden @("/DIR=`"$d`"")) -ne 0 }
  }
  Check "nothing registered" { -not (Test-Path $UKey) }
  # The home folder itself is never the target, but like any non-empty folder it
  # gets \Rooted appended (§8 rules 1-2, same as tools/installer_paths.py).
  $homeApp = Join-Path $env:USERPROFILE "Rooted"
  Check "home folder -> <home>\Rooted, not the home itself" { ((Setup $V1 home @("/DIR=`"$env:USERPROFILE`"")) -eq 0) -and (Test-Path "$homeApp\rooted.exe") -and -not (Test-Path "$env:USERPROFILE\rooted.exe") }
  $script:AppDir = $homeApp; Unins home-un | Out-Null; $script:AppDir = $App
  Check "<home>\Rooted removed" { -not (Test-Path $homeApp) -and -not (Test-Path $UKey) }
  # A non-empty drive root is not used itself: it becomes C:\Rooted (§8 rule 2).
  Check "C:\ adjusted to C:\Rooted" { ((Setup $V1 drive-root @('/DIR="C:\"')) -eq 0) -and (Test-Path "C:\Rooted\rooted.exe") }
  $script:AppDir = "C:\Rooted"; Unins drive-root-un | Out-Null
  Check "C:\Rooted removed" { -not (Test-Path "C:\Rooted") }
  $script:AppDir = $App; Setup $V1 base-elsewhere | Out-Null
  Check "installed copy is not moved by /DIR=" { ((Setup $V1 elsewhere @('/DIR="C:\Elsewhere\Rooted"')) -ne 0) -and -not (Test-Path "C:\Elsewhere\Rooted\rooted.exe") }
  Unins base-elsewhere-un | Out-Null
  New-Item -ItemType Directory -Force "C:\Games" | Out-Null; Set-Content "C:\Games\game.exe" "game"
  Check "foreign folder accepted" { (Setup $V1 foreign @('/DIR="C:\Games"')) -eq 0 }
  $script:AppDir = "C:\Games\Rooted"
  Check "installed into C:\Games\Rooted" { Test-Path "C:\Games\Rooted\rooted.exe" }
  Check "uninstall exit 0" { (Unins foreign-un) -eq 0 }
  Check "C:\Games\game.exe kept, Rooted removed" { (Test-Path "C:\Games\game.exe") -and -not (Test-Path "C:\Games\Rooted") }
}

function T-KilledMidway {
  Reset
  Setup $V1 base | Out-Null
  $p = Start-Process (Join-Path $Dist "RootedSetup-$V3.exe") -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/LOG=`"$Logs\killed.log`"" -PassThru
  for ($i = 0; $i -lt 240; $i++) { if (Test-Path "$App\.rooted-pending\runtime") { break }; Start-Sleep -Milliseconds 250 }
  Start-Sleep -Milliseconds 500
  Get-Process | Where-Object { $_.ProcessName -like "RootedSetup*" -or $_.Path -like "*\is-*.tmp\*" } | Stop-Process -Force
  Start-Sleep 1
  Check "old version still complete" { ManifestOk }
  Check "still $V1" { (RegVal $UKey DisplayVersion) -eq $V1 }
  Check "next run succeeds" { (Setup $V3 after-kill) -eq 0 -and (RegVal $UKey DisplayVersion) -eq $V3 }
  Check "leftover pending cleaned, files ok" { -not (Test-Path "$App\.rooted-pending") -and (ManifestOk) }
}

function T-AllUsers {
  Reset
  Check "exit 0" { (Setup $V1 allusers @("/ALLUSERS")) -eq 0 }
  $script:AppDir = "$env:ProgramFiles\Rooted"
  Check "installed to Program Files" { Test-Path "$env:ProgramFiles\Rooted\rooted.exe" }
  Check "HKLM uninstall key + browser registration" { (Test-Path "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{$Guid}_is1") -and (Test-Path 'HKLM:\Software\Clients\StartMenuInternet\Rooted') }
  Check "common Start menu shortcut" { Test-Path ([Environment]::GetFolderPath("CommonPrograms") + "\Rooted.lnk") }
  Check "marker mode=machine" { (Get-Content "$env:ProgramFiles\Rooted\.rooted-install") -contains "mode=machine" }
  Check "uninstall exit 0" { (Unins allusers-un) -eq 0 }
  Check "removed (files + HKLM)" { -not (Test-Path "$env:ProgramFiles\Rooted") -and -not (Test-Path 'HKLM:\Software\Clients\StartMenuInternet\Rooted') }
}

function T-HostileUninstall {
  # Tampered manifest, a junction in place of our folder, same-named processes elsewhere.
  Reset
  Setup $V1 hostile | Out-Null
  $out = "$env:USERPROFILE\outside-target"; $other = "C:\Other"
  New-Item -ItemType Directory -Force $out, $other | Out-Null
  Set-Content "$env:USERPROFILE\victim1.txt" v; Set-Content "C:\victim2.txt" v; Set-Content "$env:LOCALAPPDATA\victim3.txt" v
  Set-Content "$out\en-US.pak" v; Set-Content "$out\ru.pak" v
  Add-Content "$App\installer\install-manifest.txt" -Value @(
    "0`t1`t..\..\..\..\victim1.txt", "0`t1`tC:\victim2.txt", "0`t1`t\\?\C:\victim2.txt", "0`t1`truntime\..\..\..\victim3.txt",
    "0`t1`tlocales\..\..\..\victim3.txt", "0`t1`t/victim2.txt", "0`t1`t.", "0`t1`tinstaller\..", "0`t1`tC:victim2.txt")
  cmd /c rmdir /s /q "`"$App\locales`"" | Out-Null; Junction "$App\locales" $out
  Copy-Item "$App\rooted.exe" "$other\rooted.exe"; Copy-Item "$App\runtime\node\node.exe" "$other\node.exe"
  $r = Start-Process "$other\rooted.exe" -PassThru
  $n = Start-Process "$other\node.exe" -ArgumentList "-e", "setInterval(()=>{},1000)" -WorkingDirectory $other -PassThru -WindowStyle Hidden
  Start-Sleep 3
  Check "uninstall exit 0" { (Unins hostile-un) -eq 0 }
  Check "../ entry did not escape" { Test-Path "$env:USERPROFILE\victim1.txt" }
  Check "absolute / \\?\ / drive-relative entries ignored" { Test-Path "C:\victim2.txt" }
  Check "runtime\..\.. entry did not escape" { Test-Path "$env:LOCALAPPDATA\victim3.txt" }
  Check "files behind a junction in place of locales\ kept" { (Test-Path "$out\en-US.pak") -and (Test-Path "$out\ru.pak") }
  Check "our real files removed" { -not (Test-Path "$App\rooted.exe") -and -not (Test-Path "$App\runtime\node\node.exe") }
  Check "same-named processes elsewhere not killed" { -not $r.HasExited -and -not $n.HasExited }
  Check "the app is not left registered" { -not (Test-Path $UKey) }
  Stop-Process -Id $r.Id, $n.Id -Force -ErrorAction SilentlyContinue; Start-Sleep 1
  Remove-Item "$env:USERPROFILE\victim1.txt", "C:\victim2.txt", "$env:LOCALAPPDATA\victim3.txt" -Force -ErrorAction SilentlyContinue
  cmd /c rmdir /s /q "`"$other`"" | Out-Null
}

function T-ForeignMarker {
  # A marker from another installation => program files are kept.
  Reset
  Setup $V1 fm | Out-Null
  (Get-Content "$App\.rooted-install") -replace '^appid=.*', 'appid={00000000-0000-0000-0000-000000000000}' | Set-Content "$App\.rooted-install"
  Check "uninstall exit 0" { (Unins fm-un) -eq 0 }
  Check "program files kept with a foreign marker" { (Test-Path "$App\rooted.exe") -and (Test-Path "$App\runtime\node\node.exe") }
  Check "journal explains why" { Select-String -Path "$env:TEMP\RootedUninstall-*.log" -Pattern "NOT deleted|do not match" -Quiet }
}

$all = @("Fresh", "UninstallKeep", "ReinstallReuse", "DryRun", "UpgradeRunning", "Downgrade", "ModifyRepair", "CommitFailure",
         "CleanProfileAndDelete", "ForbiddenDirs", "KilledMidway", "AllUsers", "HostileUninstall", "ForeignMarker")
$run = if ($Only) { $Only } else { $all }
foreach ($t in $run) { $script:Cur = $t; Write-Host "== $t"; & "T-$t" }
Reset
Write-Host "passed: $script:Pass, failed: $script:Fail"
$script:Failed | ForEach-Object { Write-Host "  - $_" -ForegroundColor Red }
if ($script:Fail -gt 0) { exit 1 }
