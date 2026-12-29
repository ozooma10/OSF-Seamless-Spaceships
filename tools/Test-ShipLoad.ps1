#requires -Version 7.2
<#
.SYNOPSIS
    Load one existing save aboard a ship in space from a fresh process, then reload it.
.DESCRIPTION
    Submit with the local game queue. Use the same Save, Observer and supporting mods for
    the control and the release. Pass the control's result.json with the release ZIP.
    The observer reads the home ship and the ship owning the player's cell independently.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Save,
    [Parameter(Mandatory)][ValidateSet('Orbit','Docked')][string]$Expected,
    [Parameter(Mandatory)][string]$Observer,
    [string]$With,
    [string]$Package,
    [string]$Control
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$env:OSF_GAME_RUN_ID) { throw 'Submit this to the game queue.' }
if ([bool]$Package -ne [bool]$Control) { throw 'Supply both Package and Control for a release run.' }

$project = Split-Path $PSScriptRoot -Parent
$harness = [IO.Path]::GetFullPath('..\OSF Test Harness',$project)
. "$harness\scripts\GameQueue.ps1"
. "$harness\scripts\Development.ps1"
. "$harness\scripts\Environment.ps1"
. "$harness\scripts\Reports.ps1"
. "$PSScriptRoot\profiling\ShipRoute.ps1"
$script:ArtifactRoot = Join-Path $project 'artifacts\game-tests'
$script:AllowInteractive = $false
$Route = 'ShipLoad'
$maps = @{}
$mod = 'OSF Seamless Spaceships.dll'
$flavor = if ($Package) { 'Release' } else { 'Control' }

function Set-ShipFixture {
    $source = Get-Item -LiteralPath $Save
    if ($source.Extension -ne '.sfs' -or $source.BaseName -notmatch '^[a-zA-Z0-9_-]+$') { throw 'Expected one save with a console-safe name.' }
    $script:FixtureRoot = Join-Path $Run.path 'seed'
    $target = New-Item -ItemType Directory -Path "$FixtureRoot\saves"
    $files = @(foreach ($ext in '.sfs','.osf','.sfse') {
        $file = [IO.Path]::ChangeExtension($source.FullName,$ext)
        if (Test-Path -LiteralPath $file) {
            $hash = Get-FileSha256 $file
            $copy = Copy-Item -LiteralPath $file -Destination $target.FullName -PassThru
            if ((Get-FileSha256 $copy.FullName) -ne $hash) { throw 'Save changed while being copied.' }
            @{ name=$copy.Name; sha256=$hash }
        }
    })
    Write-JsonFile "$FixtureRoot\fixture.json" @{sourceSave=$source.Name;validated=$false;files=$files}
    $Run.seed = $files
}

function Confirm-Module([string]$Name,[string]$Hash) {
    $found = @($game.Modules | Where-Object ModuleName -eq $Name)
    if (!$Hash) {
        if ($found.Count) { throw "Unexpected $Name in the control." }
    } elseif ($found.Count -ne 1 -or (Get-FileSha256 $found[0].FileName) -ne $Hash) {
        throw "Missing or unexpected $Name."
    }
    Add-Evidence 'module' $Name @{loaded=$found.Count;sha256=$Hash}
}

function Get-ShipLocation([string]$Phase) {
    $view = $maps.ShipObserver
    $view.Write(4,[int]18)
    $null = Wait-Observed "Ship observer $Phase" { $view.ReadInt32(4) } {
        param($status)
        if ($status -eq -2) { throw 'Ship observer could not read this location.' }
        $status -eq 19
    } 5
    # Bench::Capture::location follows the fixed-size timing buffer.
    $offset = 64 + 524288 * 16
    $row = [ordered]@{phase=$Phase}
    foreach ($key in 'home','base','cell','occupantShip','partner') {
        $row[$key] = '{0:X8}' -f $view.ReadUInt32($offset)
        $offset += 4
    }
    foreach ($key in 'inSpace','docked','landed','attached','player3D','home3D') {
        $row[$key] = [bool]$view.ReadUInt32($offset)
        $offset += 4
    }
    foreach ($key in 'x','y','z') {
        $row[$key] = $view.ReadSingle($offset)
        $offset += 4
    }
    $bytes = [byte[]]::new(256)
    $null = $view.ReadArray($offset,$bytes,0,$bytes.Length)
    $row.name = [Text.Encoding]::UTF8.GetString($bytes).TrimEnd([char]0)
    $state = Get-GameState
    if (!$state.loaded -or $state.snapshotStale -or $row.cell -ne ('{0:X8}' -f $state.cellFormId)) { throw 'No matching fresh player cell.' }
    $row.tick = $state.tickCount
    $Run.locations += $row
    Add-Evidence 'ship' $Phase $row
    Write-Host ($row | ConvertTo-Json -Compress)
    return $row
}

function Test-OnBoard($Sample) {
    $Sample.home -ne '00000000' -and $Sample.occupantShip -eq $Sample.home -and
        $Sample.inSpace -and !$Sample.landed -and $Sample.docked -eq ($Expected -eq 'Docked') -and
        (!$Sample.docked -or $Sample.partner -ne '00000000') -and $Sample.attached -and $Sample.player3D -and $Sample.name
}

$lock = $null
$outcome = 'blocked'
$message = 'Setup incomplete.'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader,ModOrganizer -ErrorAction Ignore)) { throw 'Game or MO2 already open.' }
    $dir = Start-RunArtifacts "ShipLoad-$Expected-$flavor"
    $Run.locations = @()
    $Run.expected = $Expected
    $Run.support = $With
    $Run.observer = Get-FileSha256 $Observer
    $Run.package = $null
    Set-ShipFixture
    $mods = @(if ($With) { $With -split ',' })
    Initialize-QuickProfile @{mods=$mods}
    $payload = "$ModRoot\$HarnessModName"
    $hash = $null
    if ($Package) {
        $baseline = Read-JsonFile $Control
        if ($baseline.outcome -ne 'passed' -or $baseline.temporaryCleanup.status -ne 'removed' -or $baseline.package -or
            $baseline.expected -ne $Expected -or $baseline.observer -ne $Run.observer -or $baseline.support -ne $With -or
            ($baseline.seed.sha256 -join ',') -ne ($Run.seed.sha256 -join ',')) { throw 'Expected a matching, clean control.' }
        $Run.control = $baseline.id
        $Run.package = Get-FileSha256 $Package
        [IO.Compression.ZipFile]::ExtractToDirectory($Package,$payload)
        $hash = Get-FileSha256 "$payload\SFSE\Plugins\$mod"
    }
    Copy-Item -LiteralPath $Observer -Destination "$payload\SFSE\Plugins\ShipObserver.dll"
    $null = Start-TestGame -RequiredTestMods $Run.deployedMods -RequireClosedMO2
    $game = Get-OwnedGame
    Confirm-Module 'ShipObserver.dll' $Run.observer
    Confirm-Module $mod $hash
    $map = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting("Local\ShipObserver-$($game.Id)")
    try { $maps.ShipObserver = $map.CreateViewAccessor() } finally { $map.Dispose() }
    $cold = Get-ShipLocation 'first'
    Start-Sleep -Seconds 8
    $settled = Get-ShipLocation 'settled'
    $null = Save-Capture 'settled'
    if (!$Package -and !(Test-OnBoard $settled)) { throw 'The control did not load aboard a ship in the requested state.' }
    $stem = [IO.Path]::GetFileNameWithoutExtension($Run.seed[0].name)
    if ((Get-FileSha256 "$SaveRoot\$stem.sfs") -ne $Run.seed[0].sha256) { throw 'Seed changed before reload.' }
    Restore-ShipGame $stem
    $again = Get-ShipLocation 'reload'
    $null = Save-Capture 'reload'
    $outcome = 'failed'
    Assert-Test ($settled.tick -gt $cold.tick) 'Gameplay advanced after startup'
    foreach ($sample in $Run.locations) {
        $expectedLocation = if ($Package) { $baseline.locations | Where-Object phase -eq $sample.phase } else { $settled }
        Assert-Test (Test-OnBoard $sample) "Aboard the home ship in $Expected ($($sample.phase))" $sample
        foreach ($key in 'base','name','partner') {
            Assert-Test ($sample[$key] -ceq $expectedLocation[$key]) "Same $key ($($sample.phase))"
        }
        $meters = [Math]::Sqrt([Math]::Pow($sample.x-$expectedLocation.x,2) + [Math]::Pow($sample.y-$expectedLocation.y,2) +
            [Math]::Pow($sample.z-$expectedLocation.z,2))
        Assert-Test ($meters -lt 1) "Within one metre of the reference position ($($sample.phase))" $meters
    }
    $outcome = 'passed'
    $message = "$Expected cold load and reload matched. Check both screenshots."
} catch {
    $message = "$($_.Exception.Message) $($_.ScriptStackTrace)"
    Write-Warning $message
} finally {
    try {
        if ($script:Session) {
            try { Stop-TestGame } catch { $outcome='blocked'; $message += " Stop failed: $_" }
        }
        if ($maps.ContainsKey('ShipObserver')) { $maps.ShipObserver.Dispose() }
        if ($script:Run) {
            Finish-RunArtifacts $outcome $message
            if (!$Run['temporaryCleanup'] -or $Run.temporaryCleanup.status -ne 'removed') { $outcome = 'blocked' }
        }
    } finally {
        if ($lock) { $lock.Dispose() }
    }
}
exit @{passed=0;failed=1;blocked=2}[$outcome]
