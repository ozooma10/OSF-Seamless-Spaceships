#requires -Version 7.2
<#
.SYNOPSIS
    Checks that a landed ship is still there after a save and a load, however soon after opening its bay the save comes.
.DESCRIPTION
    Puts a new ship at Cydonia, where the air is unsafe, and loads a save made in its bay: without touching the door, and some
    time after opening it. The door is opened by console and, for the game's own wait before a save, as the E key does it.
    With -Without, only the untouched door is checked, and the mod is not loaded. Submit it to the game queue. It needs no keyboard.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Build,  # folder with both DLLs and the assets
    [ValidatePattern('^[0-9A-Fa-f]{8}$')][string[]]$ShipLists = @('00055FBA','00055FBE'),  # Warwolf and Deimos 120LD Fore
    [string]$Cases = 'untouched,console 0,console 2000,console 8500,press 0,press 8500',  # with the milliseconds until the save
    [ValidateRange(1,5)][int]$Rounds = 1,  # saves and loads one after the other with the same ship
    [switch]$Without
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$env:OSF_GAME_RUN_ID) { throw 'Submit this to the game queue.' }

$modName = 'OSF Seamless Spaceships'
$modLog = 'Seamless Spaceships'
$project = Split-Path $PSScriptRoot -Parent
$harness = [IO.Path]::GetFullPath('..\OSF Test Harness',$project)
. "$harness\scripts\GameQueue.ps1"
. "$harness\scripts\Development.ps1"
. "$harness\scripts\Environment.ps1"
. "$harness\scripts\Reports.ps1"
. "$PSScriptRoot\profiling\ShipRoute.ps1"
. "$PSScriptRoot\profiling\AirlockRoute.ps1"
$script:AllowInteractive = $false
$script:ArtifactRoot = Join-Path $project 'artifacts\game-tests'
$Route = 'PackBays'  # for the ship route's commands
$maps = @{}
$Build = [IO.Path]::GetFullPath($Build,$project)
$cydonia = '000FC917'
$results = [Collections.Generic.List[object]]::new()

function Install-Build {
    $payload = "$ModRoot\$HarnessModName"
    Copy-Item -LiteralPath "$Build\ShipObserver.dll" -Destination "$payload\SFSE\Plugins"
    if ($Without) { return }
    Copy-Item -LiteralPath "$Build\$modName.dll","$Build\assets\$modName.ini" -Destination "$payload\SFSE\Plugins"
    foreach ($tree in 'Meshes','Geometries') { Copy-Tree "$Build\assets\$tree" "$payload\$tree" }
    Set-IniValue "$payload\SFSE\Plugins\$modName.ini" ShipTransitions bBayAirlock 1
}

function Connect-Observer {
    $loaded = @($game.Modules | Where-Object ModuleName -eq "$modName.dll")
    if ($Without) {
        if ($loaded.Count) { throw 'The mod is loaded.' }
    } else {
        $built = Get-FileSha256 "$Build\$modName.dll"
        if ($loaded.Count -ne 1 -or (Get-FileSha256 $loaded[0].FileName) -ne $built) { throw 'The game did not load this build.' }
        Add-Evidence 'module' $modName @{ sha256=$built }
    }
    $map = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting("Local\ShipObserver-$($game.Id)")
    $maps.ShipObserver = $map.CreateViewAccessor()
    $map.Dispose()
}

# In the clean save each time, because the game asks somebody to confirm a second new ship.
function Add-ShipAtCydonia([string]$List) {
    Restore-ShipGame $clean
    Send-ShipCommand "00023605.moveto $cydonia"
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $List"
    Start-Sleep -Seconds 6
    $script:ship = Get-ShipBay
    $script:outward = Get-BayOutwardYaw
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Stand-InBay
}

function Open-Door([string]$How) {
    if ($How -eq 'console') {
        Send-ShipCommand "$($ship.outside).activate player"
        return
    }
    $maps.ShipObserver.Write(4,[int]16)
    $null = Wait-Observed 'the press' { $maps.ShipObserver.ReadInt32(4) } { param($r) $r -eq 17 } 5
}

function Test-Save([string]$List,[string]$How,[int]$AfterMs) {
    $case = "$List $How$(if ($How -ne 'untouched') { " $AfterMs ms" })"
    Write-Host $case
    $row = [ordered]@{ case=$case; ship=$null; saved=$false; shipAfterLoad=$null; message='' }
    try {
        Add-ShipAtCydonia $List
        $row.ship = $ship.id
        foreach ($round in 1..$Rounds) {
            if ($How -ne 'untouched') {
                Open-Door $How
                Start-Sleep -Milliseconds $AfterMs
            }
            try { $save = Save-ShipGame } catch {
                $row.message = "Round ${round}, no save: $($_.Exception.Message)"
                return
            }
            $row.saved = $true
            Start-Sleep -Seconds 5
            Restore-ShipGame $save
            $row.shipAfterLoad = $null
            try { $script:ship = Get-ShipBay } catch {
                $row.message = "Round ${round}, after the load: $($_.Exception.Message)"
                $null = Save-Capture ("$case-gone" -replace '[^a-zA-Z0-9]+','-')
                return
            }
            $row.shipAfterLoad = $ship.id
            if ($round -lt $Rounds) { Stand-InBay }
        }
    } catch {
        $row.message = $_.Exception.Message
        if ($game.HasExited) { throw }
    } finally {
        $results.Add($row)
        Write-Host "  $($row | ConvertTo-Json -Compress)"
    }
}

$lock = $null
$game = $null
$outcome = 'blocked'
$message = 'Setup incomplete.'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader,ModOrganizer -ErrorAction Ignore)) { throw 'Starfield or Mod Organizer is open.' }
    $dir = Start-RunArtifacts "BaySaves$(if ($Without) { '-Without' })"
    Initialize-QuickProfile @{ mods=@() }
    Install-Build
    $null = Start-TestGame -RequiredTestMods $Run.deployedMods -RequireClosedMO2
    $game = Get-OwnedGame
    $null = $game.Handle  # without it there is no exit code later
    Connect-Observer
    $start = (Get-GameState).cellFormId
    Start-Sleep -Seconds 5
    Send-ShipCommand "player.moveto $cydonia"
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    $clean = Save-ShipGame
    foreach ($list in $ShipLists) {
        foreach ($what in $(if ($Without) { 'untouched' } else { $Cases -split ',' })) {
            $how,$ms = $what.Trim() -split ' '
            Test-Save $list $how ([int]$ms)
        }
    }
    Write-JsonFile "$dir\saves.json" @($results)
    # Right after a real press the game itself does not save.
    $tooEarly = @($results | Where-Object { $_.case -like '* press 0 ms' })
    $wrong = @($results | Where-Object { $_ -notin $tooEarly -and $_.shipAfterLoad -ne $_.ship }) + @($tooEarly | Where-Object saved)
    $outcome = if ($wrong.Count) { 'failed' } else { 'passed' }
    $message = if ($wrong.Count) { "Wrong: $($wrong.case -join ', ')" } else { "$($results.Count) cases as expected." }
} catch {
    $message = "$($_.Exception.Message) $($_.ScriptStackTrace)"
    Write-Warning $message
} finally {
    try {
        if ($script:Session) { try { Stop-TestGame } catch { Write-Warning "Could not close the game: $_" } }
        if ($maps.ContainsKey('ShipObserver')) { $maps.ShipObserver.Dispose() }
        if ($script:Run) {
            Finish-RunArtifacts $outcome $message
            if (!$Run['temporaryCleanup'] -or $Run.temporaryCleanup.status -ne 'removed') { $outcome = 'blocked' }
        }
    } finally {
        if ($game) { $game.Dispose() }
        if ($lock) { $lock.Dispose() }
    }
}
Write-Host "$outcome $message"
exit @{ passed=0; failed=1; blocked=2 }[$outcome]
