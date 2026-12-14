#requires -Version 5.1
# Only for the offline read-only Windows Sandbox mapping created by NativeSmoke.ps1.
[CmdletBinding()]
param([Parameter(Mandatory)]
      [ValidateSet('English','Russian','Legacy','Restore','Explicit','Private','Interrupted')]
      [string] $Scenario)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# The product uses SHGetKnownFolderPath and HKCU; redirecting environment
# variables would not isolate them. Refuse to run on a normal desktop.
if ($env:OS -ne 'Windows_NT' -or $PSScriptRoot -ne 'C:\RootedSmoke' -or
    [Environment]::UserName -ne 'WDAGUtilityAccount') {
    throw 'Run only from a fresh Windows Sandbox using the generated .wsb file.'
}
$local = [Environment]::GetFolderPath('LocalApplicationData')
if ($local -ne 'C:\Users\WDAGUtilityAccount\AppData\Local') {
    throw 'Unexpected guest folder. Do not use a real profile.'
}
$dataDir = Join-Path $local 'Rooted'
$setup = 'HKCU:\Software\Rooted\Setup'
if ((Test-Path -LiteralPath $dataDir) -or (Test-Path -LiteralPath $setup) -or
    (Get-Process rooted -ErrorAction SilentlyContinue)) {
    throw 'Not a fresh Sandbox. Close it and open the .wsb file again.'
}
$bin = Join-Path $local ('RootedSmoke-' + [guid]::NewGuid().ToString('N'))
Copy-Item -LiteralPath 'C:\RootedSmoke\Release' -Destination $bin -Recurse
$exe = Join-Path $bin 'rooted.exe'
$localeFile = Join-Path $dataDir 'ui-locale.txt'
$designFile = Join-Path $dataDir 'design.json'

function Confirm-View([string]$Check) {
    Write-Host $Check -ForegroundColor Cyan
    if ((Read-Host 'Type PASS only if you verified this manually') -cne 'PASS') {
        throw 'Operator did not confirm the expected screen.'
    }
}
function Begin-Run([string]$Instruction,[string]$Argument = '') {
    Write-Host $Instruction -ForegroundColor Cyan
    $opts = @{FilePath=$exe; WorkingDirectory=$bin; PassThru=$true}
    if ($Argument) { $opts.ArgumentList=$Argument }
    $script:app = Start-Process @opts
    $timer = [Diagnostics.Stopwatch]::StartNew()
    do {
        Start-Sleep -Milliseconds 250
        $script:app.Refresh()
        if ($script:app.HasExited) { throw 'Browser exited before its window appeared.' }
        if ($timer.Elapsed.TotalSeconds -gt 60) { throw 'No window after 60 seconds.' }
    } until ($script:app.MainWindowHandle -ne [IntPtr]::Zero)
}
function End-Run {
    Write-Host 'Close all ROOTED windows in the guest normally. Do not close Sandbox yet.'
    if (-not $script:app.WaitForExit(90000)) { throw 'Browser is still running.' }
    if ($script:app.ExitCode -ne 0) { throw "Unexpected browser exit: $($script:app.ExitCode)" }
    if (Get-Process rooted -ErrorAction SilentlyContinue) { throw 'Another ROOTED process remains.' }
}
function Check-State([string]$Locale,[string]$State,[string]$Theme = '') {
    $expected = $Locale + ' ' + $State + [char]10
    if ([IO.File]::ReadAllText($localeFile) -cne $expected) {
        throw "Unexpected locale state; expected $Locale $State."
    }
    if ($Theme) {
        $design = [IO.File]::ReadAllText($designFile) | ConvertFrom-Json
        if ($design.appearance.theme -cne $Theme) { throw "Expected theme $Theme." }
    }
    Write-Host "Verified on disk: $Locale $State $Theme"
}
function Seed([string]$File,[string]$Value) {
    if (-not (Test-Path $dataDir)) { $null = New-Item -Type Directory -Path $dataDir }
    [IO.File]::WriteAllText((Join-Path $dataDir $File),$Value,[Text.Encoding]::ASCII)
}

Write-Host "Case: $Scenario. Do not submit an import, enable a service or open an external site."
switch ($Scenario) {
    'English' {
        Begin-Run 'Expect English selected by default. Continue, choose Light, then Skip.'
        Confirm-View 'English default, light New Tab; no import opened?'
        End-Run
        Check-State en-US done light
        Begin-Run 'Restart. Open Settings > General; check English and Light.'
        Confirm-View 'No second welcome, and saved English and Light are shown?'
        End-Run
        Check-State en-US done light
    }
    'Russian' {
        # The launch hint points to a deliberately absent source in this empty guest.
        $null = New-Item -Path $setup -Force
        $null = New-ItemProperty -Path $setup -Name Pending -PropertyType DWord -Value 1
        $null = New-ItemProperty -Path $setup -Name ImportFrom -PropertyType String -Value 'firefox'
        Begin-Run 'Select Russian, Dark, then open the import page. Stop there. Do not start an import.'
        Confirm-View 'Russian import selection visible, with no import in progress?'
        End-Run
        Check-State ru-RU done dark
        if ($null -ne (Get-ItemProperty -LiteralPath $setup -Name Pending -ErrorAction SilentlyContinue)) {
            throw 'Installer hint was not consumed.'
        }
        Begin-Run 'Restart. Do not restore previous tabs. Verify the Russian interface.'
        Confirm-View 'No welcome and no automatic import, Russian and Dark retained?'
        End-Run
        Check-State ru-RU done dark
    }
    'Legacy' {
        Seed '.rooted-profile' '{"product":"ROOTED","schema":1}'
        Begin-Run 'Expect Russian with no wizard. In Settings > General change the interface to English.'
        Confirm-View 'Existing profile was Russian. Changing to English worked without the wizard?'
        End-Run
        Check-State en-US done
        Begin-Run 'Restart. Verify the English interface.'
        Confirm-View 'English restored, with no wizard?'
        End-Run
        Check-State en-US done
    }
    'Restore' {
        Seed 'ui-locale.txt' ('en-US pending' + [char]10)
        Seed 'session.json' '{"tabs":["rooted://app/settings.html"]}'
        Begin-Run 'Expect the restore prompt first. Restore the saved local Settings tab.'
        Confirm-View 'The prompt was visible, Settings opened, and no wizard stole focus?'
        End-Run
        Check-State en-US pending
    }
    'Explicit' {
        Begin-Run 'Check the explicitly requested local Settings page, without a wizard.' 'rooted://app/settings.html'
        Confirm-View 'Only the requested Settings page opened in English?'
        End-Run
        Check-State en-US pending
    }
    'Private' {
        Begin-Run 'Expect a private window without a setup wizard.' '--rooted-private'
        Confirm-View 'Private New Tab, no wizard?'
        End-Run
        Check-State en-US pending
    }
    'Interrupted' {
        Begin-Run 'Select Russian, continue to the theme step, then stop without selecting a theme.'
        Confirm-View 'The theme step is Russian and the wizard is still open?'
        End-Run
        Check-State ru-RU pending
        Begin-Run 'Expect Russian setup again. Select System theme and Skip.'
        Confirm-View 'The wizard returned in Russian and the System theme could be saved?'
        End-Run
        Check-State ru-RU done system
    }
}
Write-Host "PASS: $Scenario (manual screen checks plus file checks). Close this Sandbox now." -ForegroundColor Green
