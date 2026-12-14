#requires -Version 7.0
<#
.SYNOPSIS
  Prepare a local Release build and read-only, offline Windows Sandbox tests.
  The default is a dry plan. -Build requires a prepared Windows development PC.
  No installer, Sandbox session or browser is launched on the host.
#>
[CmdletBinding()]
param(
  [switch] $Build,
  [string] $CefRoot,
  [string] $Generator = 'Visual Studio 17 2022'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$cases = 'English','Russian','Legacy','Restore','Explicit','Private','Interrupted'

function SandboxConfig([string]$Path,[string]$Scenario) {
    if ($Scenario -notin $cases) { throw 'Invalid scenario' }
    $safe = [System.Security.SecurityElement]::Escape($Path)
    [xml]$config = @"
<Configuration>
    <Networking>Disable</Networking>
    <ClipboardRedirection>Disable</ClipboardRedirection>
    <PrinterRedirection>Disable</PrinterRedirection>
    <AudioInput>Disable</AudioInput>
    <VideoInput>Disable</VideoInput>
    <MappedFolders>
        <MappedFolder>
            <HostFolder>$safe</HostFolder>
            <SandboxFolder>C:\RootedSmoke</SandboxFolder>
            <ReadOnly>true</ReadOnly>
        </MappedFolder>
    </MappedFolders>
    <LogonCommand>
        <Command>powershell.exe -NoLogo -NoProfile -NoExit -File C:\RootedSmoke\Guest.ps1 -Scenario $Scenario</Command>
    </LogonCommand>
</Configuration>
"@
    return $config
}

function Check([string]$Stage) {
    if ($LASTEXITCODE -ne 0) { throw "$Stage failed with code $LASTEXITCODE" }
}

if (-not $Build) {
    foreach ($name in $cases) {
        $config = SandboxConfig 'C:\Sample & test\payload' $name
        [pscustomobject]@{ Scenario=$name; Configuration=$config.OuterXml }
    }
    return
}
if (-not $IsWindows -or -not [Environment]::Is64BitOperatingSystem) {
    throw 'Build requires Windows x64. No build or install was attempted.'
}

$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$dist = 'cef_binary_144.0.34+g8fc21c8+chromium-144.0.7559.261_windows64_minimal'
if (-not $CefRoot) { $CefRoot = Join-Path $repo "cef_engine/$dist" }
$CefRoot = (Resolve-Path -LiteralPath $CefRoot).Path
$version = Get-Content -Raw -LiteralPath (Join-Path $CefRoot 'include/cef_version.h')
if ($version -notmatch '(?m)^#define CEF_VERSION "144\.0\.34\+g8fc21c8\+chromium-144\.0\.7559\.261"') {
    throw 'Use the pinned Windows x64 CEF 144.0.34 SDK.'
}
foreach ($tool in 'git','tar','cmake','python') {
    $null = Get-Command $tool -CommandType Application -ErrorAction Stop
}
# Only committed source is used. Never build over an existing installation.
$revision = git -C $repo rev-parse --verify HEAD
Check 'git rev-parse'
$work = Join-Path ([IO.Path]::GetTempPath()) ('RootedSmoke-' + [guid]::NewGuid().ToString('N'))
$src = Join-Path $work 'source'
$out = Join-Path $work 'build'
$payload = Join-Path $work 'payload'
$null = New-Item -ItemType Directory -Path $work
$null = New-Item -ItemType Directory -Path $src
$null = New-Item -ItemType Directory -Path $payload
Write-Host "Revision $revision. Disposable host workspace: $work"
$archive = Join-Path $work 'source.tar'
git -C $repo archive --format=tar --output=$archive $revision
Check 'source archive'
tar -xf $archive -C $src
Check 'extract committed source'
Push-Location -LiteralPath $src
try {
    python app/ui-source/build.py --check-api
    Check 'API contract'
    python app/ui-source/build.py app
    Check 'UI generation'
    cmake -S app -B $out -G $Generator -A x64 "-DCEF_ROOT=$CefRoot" -DROOTED_STT=OFF
    Check 'CMake configure'
    cmake --build $out --config Release --target rooted --parallel
    Check 'Release build'
    $release = Join-Path $out 'Release'
    foreach ($f in 'rooted.exe','rooted_module_host.exe','libcef.dll','icudtl.dat',
                     'ui/welcome.html','ui/settings.html','ui/import.html','ui/newtab.html') {
        if (-not (Test-Path -LiteralPath (Join-Path $release $f) -PathType Leaf)) {
            throw "Missing build output: $f"
        }
    }
    foreach ($file in Get-ChildItem -LiteralPath 'app/ui' -File) {
        $copy = Join-Path $release ('ui/' + $file.Name)
        if ((Get-FileHash -LiteralPath $file.FullName).Hash -ne (Get-FileHash -LiteralPath $copy).Hash) {
            throw "UI staging mismatch: $($file.Name)"
        }
    }
    if (Get-ChildItem -LiteralPath $release -Recurse -Force -Attributes ReparsePoint) {
        throw 'Unexpected link in Release; refusing to expose it to the guest.'
    }
    # The source checkout, SDK, archive and build tree are never mapped.
    Move-Item -LiteralPath $release -Destination (Join-Path $payload 'Release')
    Copy-Item -LiteralPath 'tools/windows/smoke/Guest.ps1' -Destination $payload
    foreach ($name in $cases) {
        $file = Join-Path $work "$name.wsb"
        (SandboxConfig $payload $name).Save($file)
        Write-Host "Prepared, not run: $file"
    }
    Set-Content -LiteralPath (Join-Path $work 'revision.txt') -Value $revision -Encoding ascii
} finally {
    Pop-Location
}
