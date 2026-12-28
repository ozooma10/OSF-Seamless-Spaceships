#requires -Version 7.2
<#
.SYNOPSIS
    Puts the player into a ladder bay in New Atlantis, for a look at it by hand.
.DESCRIPTION
    Plays the installed mod in a private profile with a private save, and with no other gameplay mods. Sends no desktop input.
    Submit it to the game queue with -Play. It hands over once the player stands in the bay, and ends when Starfield is closed.
    Submit-GameRun -Mode Quick cannot do this, because it doesn't wait for a loading screen between two commands.
#>
[CmdletBinding()]
param([ValidateSet('Nova NG-6','Deimos 120LD Fore','Deimos 120LD Aft','Hope 4')][string]$Bay = 'Hope 4')
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$env:OSF_GAME_RUN_ID) { throw 'Submit this to the game queue with -Play.' }

$modName = 'OSF Seamless Spaceships'
# Where the foot of the hatch is once the game has landed the ship. It is the same every time.
$place = @{
    'Nova NG-6' = @{ list='00055FC0'; x=-923.559; y=1617.783; z=-159.234; yaw=1.5805 }
    'Deimos 120LD Fore' = @{ list='00055FBE'; x=-902.171; y=1617.076; z=-159.284; yaw=1.5792 }
    'Deimos 120LD Aft' = @{ list='00055FC5'; x=-911.277; y=1617.342; z=-159.284; yaw=-1.5624 }
    'Hope 4' = @{ list='00055FC1'; x=-930.452; y=1621.314; z=-159.784; yaw=1.5792 }
}[$Bay]

$harness = [IO.Path]::GetFullPath('..\..\OSF Test Harness',$PSScriptRoot)
. "$harness\scripts\GameQueue.ps1"
. "$harness\scripts\Development.ps1"
. "$harness\scripts\Environment.ps1"
. "$harness\scripts\Reports.ps1"
$script:AllowInteractive = $false
$script:ArtifactRoot = Join-Path (Split-Path $PSScriptRoot -Parent) 'artifacts\game-tests'
$queue = New-GameQueueContext -QueueRoot $env:OSF_GAME_QUEUE_ROOT

function Confirm-InstalledPlugin($Game) {
    $installed = Get-FileSha256 (Join-Path (Get-CheckModDirectory $modName) "SFSE\Plugins\$modName.dll")
    $loaded = @($Game.Modules | Where-Object ModuleName -eq "$modName.dll")
    if ($loaded.Count -ne 1 -or (Get-FileSha256 $loaded[0].FileName) -ne $installed) { throw 'The game did not load the installed plugin.' }
    Add-Evidence 'module' $modName @{ sha256=$installed }
}

function Enter-Bay {
    $isReady = { param($s) $s.loaded -and !$s.snapshotStale -and !$s.pauseRequestCount -and !$s.menus.Count }
    $start = (Get-GameState).cellFormId
    $null = Invoke-ConsoleCommand 'player.moveto 00023604'
    $null = Wait-Observed 'New Atlantis' { Get-GameState } { param($s) (& $isReady $s) -and $s.cellFormId -ne $start } 60
    Start-Sleep -Seconds 5
    $null = Invoke-ConsoleCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    $null = Invoke-ConsoleCommand "cqf 002C0FD8 SetHomeShip $($place.list)"
    Start-Sleep -Seconds 6
    $null = Invoke-ConsoleCommand 'cgf "Game.ForceFirstPerson"'
    # Between the hatch and the ramp, with the ladder ahead
    $out = 2.2
    $goal = [ordered]@{ x=$place.x+$out*[Math]::Sin($place.yaw); y=$place.y+$out*[Math]::Cos($place.yaw); z=$place.z+0.2 }
    foreach ($axis in $goal.Keys) {
        $null = Invoke-ConsoleCommand "player.setpos $axis $($goal[$axis].ToString('F3',[Globalization.CultureInfo]::InvariantCulture))"
    }
    $heading = ($place.yaw*180/[Math]::PI+540) % 360
    $null = Invoke-ConsoleCommand "player.setangle z $($heading.ToString('F3',[Globalization.CultureInfo]::InvariantCulture))"
    Start-Sleep -Seconds 3
    # Without the ship the player falls to the landing pad, two metres below.
    Wait-Observed "The player stands in the $Bay" { Get-GameState } {
        param($s)
        (& $isReady $s) -and [Math]::Abs($s.position.x-$goal.x) -lt 0.6 -and [Math]::Abs($s.position.y-$goal.y) -lt 0.6 -and
            [Math]::Abs($s.position.z-$place.z) -lt 0.4
    } 10
}

$lock = $null
$game = $null
$isPlaying = $false
$outcome = 'blocked'
$message = 'Setup incomplete.'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader,ModOrganizer -ErrorAction Ignore)) { throw 'Starfield or Mod Organizer is open.' }
    $dir = Start-RunArtifacts "Play-$($Bay -replace '[^a-zA-Z0-9]+','-')"
    Initialize-QuickProfile @{ mods=@($modName) }
    $null = Start-TestGame -RequiredTestMods $Run.deployedMods -RequireClosedMO2
    $game = Get-OwnedGame
    $null = $game.Handle  # without it there is no exit code later
    Confirm-InstalledPlugin $game
    $state = Enter-Bay
    Write-JsonFile "$dir\handoff.json" @{ state=$state; bay=$Bay }
    # From here on the queue's time limit no longer counts.
    $null = Edit-ActiveRun $queue $env:OSF_GAME_RUN_ID { param($record) $record['handoffAtMs'] = Get-NowMs }
    $isPlaying = $true
    Publish-TestProgress 'Playing' $Session
    Write-Host "Ready for you to play in the $Bay. Close Starfield when you are done."
    $game.WaitForExit()
    if ($game.ExitCode) {
        $outcome = 'failed'
        throw ('Starfield ended with code 0x{0:X8}.' -f $game.ExitCode)
    }
    $outcome = 'unverified'
    $message = 'Play session ended. Awaiting feedback.'
} catch {
    $message = $_.Exception.Message
    Write-Warning $message
} finally {
    try {
        if (!$isPlaying -and $script:Session) {
            try { Stop-TestGame } catch { Write-Warning "Could not close the game: $_" }
        }
        if ($script:Run) {
            Finish-RunArtifacts $outcome $message
            if (!$Run['temporaryCleanup'] -or $Run.temporaryCleanup.status -ne 'removed') { $outcome = 'blocked' }
        }
    } finally {
        if ($game) { $game.Dispose() }
        if ($lock) { $lock.Dispose() }
    }
}
exit @{ unverified=0; failed=1; blocked=2 }[$outcome]
