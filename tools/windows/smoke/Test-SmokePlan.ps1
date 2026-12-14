#requires -Version 7.0
# Dry-run on any PowerShell 7 platform. No build, Windows calls or guest launch.
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$plan = Join-Path $PSScriptRoot 'NativeSmoke.ps1'
$guest = Join-Path $PSScriptRoot 'Guest.ps1'
function Parse-Script([string] $File) {
    $tokens = $null
    $errors = $null
    $tree = [System.Management.Automation.Language.Parser]::ParseFile(
        $File,[ref]$tokens,[ref]$errors)
    if ($errors.Count) { throw "$File parse failed: $errors" }
    return $tree
}
$null = Parse-Script $plan
$tree = Parse-Script $guest
$names = 'English','Russian','Legacy','Restore','Explicit','Private','Interrupted'
$cases = @(& $plan)
if ($cases.Count -ne $names.Count) { throw 'Expected seven dry-run cases.' }
$switch = $tree.FindAll({ param($n)
    $n -is [System.Management.Automation.Language.SwitchStatementAst]
}, $true)
if ($switch.Count -ne 1) { throw 'Expected one guest scenario switch.' }
$branches = @($switch[0].Clauses | ForEach-Object { $_.Item1.Value })
foreach ($name in $names) {
    $item = @($cases | Where-Object Scenario -CEQ $name)
    if ($item.Count -ne 1 -or $name -cnotin $branches) { throw "Missing or duplicate $name." }
    $config = ([xml]$item[0].Configuration).Configuration
    foreach ($feature in 'Networking','ClipboardRedirection','PrinterRedirection','AudioInput','VideoInput') {
        if ($config.$feature -cne 'Disable') { throw "$name enables $feature." }
    }
    $folders = @($config.MappedFolders.MappedFolder)
    if ($folders.Count -ne 1 -or $folders[0].HostFolder -cne 'C:\Sample & test\payload' -or
        $folders[0].SandboxFolder -cne 'C:\RootedSmoke' -or $folders[0].ReadOnly -cne 'true') {
        throw "$name has an unsafe folder mapping."
    }
    $cmd = "powershell.exe -NoLogo -NoProfile -NoExit -File C:\RootedSmoke\Guest.ps1 -Scenario $name"
    if ($config.LogonCommand.Command -cne $cmd) { throw "$name has an unexpected guest command." }
    Write-Host "PASS plan: $name"
}
if (-not $IsWindows) {
    try { & $plan -Build; throw 'Non-Windows build was not rejected.' }
    catch { if ($_.Exception.Message -notlike 'Build requires Windows x64.*') { throw } }
    try { & $guest -Scenario English; throw 'Non-guest launch was not rejected.' }
    catch { if ($_.Exception.Message -notlike 'Run only from a fresh Windows Sandbox*') { throw } }
    Write-Host 'PASS non-Windows refusals: build and guest'
}
