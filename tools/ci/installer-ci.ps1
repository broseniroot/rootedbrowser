# Steps of the installer CI (.github/workflows/installer.yml).
# The workflow wires the caches and artifacts and calls this script.
#   pwsh tools/ci/installer-ci.ps1 -Step offline|cef|inno|build|installer|stubtests|smoke
param([Parameter(Mandatory)][ValidateSet("offline", "cef", "inno", "build", "installer", "stubtests", "smoke")][string]$Step)
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"   # Invoke-WebRequest is 10x slower with the progress bar
Set-Location (Resolve-Path "$PSScriptRoot\..\..")

# Pinned tools (bump together with the hash).
$InnoVersion = "6.7.3"
$InnoTag     = "is-6_7_3"
$InnoSha256  = "9c73c3bae7ed48d44112a0f48e66742c00090bdb5bef71d9d3c056c66e97b732"
$Iscc        = "C:\IS6\ISCC.exe"

function CefDist {
  # Single source of truth: app/CMakeLists.txt (CEF_ROOT default).
  $m = Select-String -Path app/CMakeLists.txt -Pattern 'cef_engine/(cef_binary_[^"\s]+)' | Select-Object -First 1
  if (-not $m) { throw "CEF_ROOT not found in app/CMakeLists.txt" }
  $name = $m.Matches[0].Groups[1].Value
  if ($env:CEF_DIST -and $env:CEF_DIST -ne $name) { throw "CEF_DIST in the workflow ($env:CEF_DIST) differs from app/CMakeLists.txt ($name)" }
  $name
}
function Download($url, $out) {
  for ($i = 1; $i -le 3; $i++) {
    try { Invoke-WebRequest $url -OutFile $out; return } catch { Write-Warning "download failed ($i/3): $_"; Start-Sleep 10 }
  }
  throw "cannot download $url"
}
function Version { (Get-Content dist/stage/rooted-version.txt -Raw).Trim() }
function Check-Exit($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)" } }

switch ($Step) {
  "offline" {
    python -m pip install --quiet pillow; Check-Exit "pip"
    python app/tests/installer_stage1_offline.py; Check-Exit "installer_stage1_offline"
    python app/tests/installer_iss_offline.py;    Check-Exit "installer_iss_offline"
  }
  "cef" {
    $name = CefDist
    if (Test-Path "cef_engine/$name/Release/libcef.dll") { Write-Host "CEF ${name}: cached"; break }
    New-Item -ItemType Directory -Force cef_engine | Out-Null
    Download "https://cef-builds.spotifycdn.com/$([uri]::EscapeDataString("$name.tar.bz2"))" cef.tar.bz2
    tar -xjf cef.tar.bz2 -C cef_engine; Check-Exit "tar"
    Remove-Item cef.tar.bz2
    if (-not (Test-Path "cef_engine/$name/Release/libcef.dll")) { throw "CEF archive has an unexpected layout" }
  }
  "inno" {
    if (Test-Path $Iscc) { Write-Host "Inno Setup: already installed"; break }
    Download "https://github.com/jrsoftware/issrc/releases/download/$InnoTag/innosetup-$InnoVersion.exe" is.exe
    $h = (Get-FileHash is.exe -Algorithm SHA256).Hash.ToLower()
    if ($h -ne $InnoSha256) { throw "Inno Setup checksum mismatch: $h" }
    $p = Start-Process .\is.exe -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/ALLUSERS", "/DIR=C:\IS6" -Wait -PassThru
    if ($p.ExitCode -ne 0 -or -not (Test-Path $Iscc)) { throw "Inno Setup not installed (exit $($p.ExitCode))" }
    Remove-Item is.exe
  }
  "build" {
    $null = CefDist   # fails early if the workflow and CMakeLists disagree
    # rooted_codec_host needs libvpx + opus from vcpkg (preinstalled on GitHub
    # runners as VCPKG_INSTALLATION_ROOT). If that configure fails, build
    # without the codec host: rooted.exe must never depend on it.
    $configured = $false
    $vcpkg = if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } elseif ($env:VCPKG_INSTALLATION_ROOT) { $env:VCPKG_INSTALLATION_ROOT } else { "" }
    if ($vcpkg -and (Test-Path "$vcpkg/scripts/buildsystems/vcpkg.cmake")) {
      cmake -S app -B app/build -A x64 "-DCMAKE_TOOLCHAIN_FILE=$vcpkg/scripts/buildsystems/vcpkg.cmake" `
        -DVCPKG_TARGET_TRIPLET=x64-windows-static "-DVCPKG_MANIFEST_DIR=$((Get-Location).Path)"
      if ($LASTEXITCODE -eq 0) { $configured = $true } else {
        Write-Warning "configure with vcpkg failed: building without rooted_codec_host"
        Remove-Item -Recurse -Force app/build -ErrorAction SilentlyContinue
      }
    }
    if (-not $configured) { cmake -S app -B app/build -A x64; Check-Exit "cmake configure" }
    cmake --build app/build --config Release --parallel; Check-Exit "cmake build"
    if (-not (Test-Path app/build/Release/rooted.exe)) { throw "rooted.exe was not built" }
    # Exercise the Windows branch of the workspace test with installed Edge.
    # This complements the Windows smoke test of the native build.
    npm ci --prefix app/tests --no-audit --no-fund; Check-Exit "Playwright dependencies"
    node app/tests/workspace_edge_browser.mjs; Check-Exit "Edge workspace"
    if (Test-Path app/build/Release/rooted_codec_host.exe) {
      & tools/ci/codec-tests.ps1 -HostExe app/build/Release/rooted_codec_host.exe -Work "$env:RUNNER_TEMP/codec-tests"
      if ($LASTEXITCODE -ne 0) {
        if ($env:ROOTED_CODEC_TESTS_STRICT -eq "1") { throw "codec tests failed" }
        Write-Warning "CODEC TESTS FAILED (non-fatal until the owner's first check, MEDIA-CODECS-PLAN §9 step 5)"
        $global:LASTEXITCODE = 0  # non-fatal: the step must not fail on the leftover exit code
      }
    } else { Write-Warning "rooted_codec_host.exe was not built (no vcpkg): H.264/AAC compatibility is off in this build" }
  }
  "installer" {
    & tools/build_installer.ps1 -Build app/build/Release -DownloadNode -CefRoot "cef_engine/$(CefDist)" -Iscc $Iscc
    Get-ChildItem dist/RootedSetup-*.exe | ForEach-Object { "{0}  {1:N1} MB" -f $_.Name, ($_.Length / 1MB) }
  }
  "stubtests" {
    # Stub rooted.exe: same window class/arguments the installer relies on.
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
    $stub = "dist-test\build"
    New-Item -ItemType Directory -Force $stub | Out-Null
    Copy-Item app/build/Release/* $stub -Recurse -Force
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /O2 /DUNICODE /D_UNICODE installer\tests\stub\rooted_stub.c /Fe:$stub\rooted.exe user32.lib advapi32.lib /link /SUBSYSTEM:WINDOWS && cl /nologo /O2 installer\tests\stub\locker.c /Fe:dist-test\locker.exe"
    Check-Exit "stub build"
    Copy-Item "$stub\rooted.exe" "$stub\rooted_module_host.exe" -Force
    $v = Version
    $p = $v.Split("."); $p[3] = [string]([int]$p[3] + 1); $v2 = $p -join "."
    $p[3] = [string]([int]$p[3] + 1); $v3 = $p -join "."
    foreach ($ver in @($v, $v2, $v3)) {
      & tools/build_installer.ps1 -Build $stub -Out dist-test -DownloadNode -Iscc $Iscc -VersionOverride $ver
    }
    & installer/tests/run-installer-tests.ps1 -Dist dist-test -Locker dist-test\locker.exe -V1 $v -V2 $v2 -V3 $v3 -Logs "$env:RUNNER_TEMP\rooted-installer-tests"
    Check-Exit "installer scenario tests"
  }
  "smoke" {
    $v = Version
    $setup = "dist\RootedSetup-$v.exe"
    $actual = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLowerInvariant()
    if ((Get-Content "$setup.sha256" -Raw).Trim() -ne "$actual *$(Split-Path $setup -Leaf)") {
      throw "Installer checksum mismatch"
    }
    Write-Host "Verified setup SHA-256 $actual"
    $p = Start-Process "dist\RootedSetup-$v.exe" -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/LOG=`"$env:TEMP\smoke.log`"" -Wait -PassThru
    if ($p.ExitCode -ne 0) { Get-Content "$env:TEMP\smoke.log" -Tail 40; throw "install failed: $($p.ExitCode)" }
    $app = "$env:LOCALAPPDATA\Programs\Rooted"
    if (-not (Test-Path "$app\rooted.exe") -or -not (Test-Path "$app\runtime\node\node.exe")) { throw "files missing" }
    & "$app\runtime\node\node.exe" --version
    Check-Exit "bundled Node"
    $manifest = Get-Content "dist/stage/installer/install-manifest.json" -Raw | ConvertFrom-Json
    foreach ($entry in $manifest.files | Where-Object { $_.path -like 'licenses\*' }) {
      $installed = Join-Path $app $entry.path
      if ((Get-FileHash $installed -Algorithm SHA256).Hash -ne $entry.sha256) {
        throw "Installed notice differs from manifest: $($entry.path)"
      }
      Write-Host "Verified $($entry.path)"
    }
    # Only exercise the installed GUI on an ephemeral Actions runner.
    if ($env:GITHUB_ACTIONS -eq "true") {
      $browser = Start-Process "$app\rooted.exe" -PassThru
      try {
        $deadline = (Get-Date).AddSeconds(60)
        do {
          Start-Sleep -Milliseconds 750
          $browser.Refresh()
          if ($browser.HasExited) { throw "ROOTED exited during startup ($($browser.ExitCode))" }
          $ready = $browser.MainWindowHandle -ne 0 -and $browser.Responding
          if ($ready) {
            $renderer = Get-CimInstance Win32_Process -Filter "ParentProcessId = $($browser.Id)" |
              Where-Object { $_.Name -eq "rooted.exe" -and $_.CommandLine -match '--type=renderer' }
          }
        } until (($ready -and $renderer) -or (Get-Date) -gt $deadline)
        if (-not ($ready -and $renderer)) { throw "No responsive ROOTED window with a CEF renderer" }
        Start-Sleep -Seconds 3
        $browser.Refresh()
        if ($browser.HasExited -or -not $browser.Responding) { throw "ROOTED stopped responding" }
        Write-Host "Installed ROOTED window and CEF renderer started"
        if (-not $browser.CloseMainWindow() -or -not $browser.WaitForExit(30000)) {
          throw "ROOTED did not close normally"
        }
      } finally {
        if (-not $browser.HasExited) { $browser.Kill($true) }
        $browser.Dispose()
      }
    }
    $size = (Get-ChildItem $app -Recurse -File | Measure-Object Length -Sum).Sum
    "installed size: {0:N0} MB" -f ($size / 1MB)
    $p = Start-Process "$app\installer\unins000.exe" -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES" -Wait -PassThru
    Start-Sleep 5
    if (Test-Path "$app\rooted.exe") { throw "uninstall left rooted.exe" }
  }
}

