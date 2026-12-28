#requires -Version 7.2
<#
.SYNOPSIS
    Puts the player and Sarah at the foot of the Warwolf's ramp, to try the landing bay as an airlock by hand.
.DESCRIPTION
    Plays an archived build with Suit Protocol in a private profile with a private save, in air that counts as unsafe.
    Submit it to the game queue with -Play. It sends no desktop input, but reads three keys while the game has focus.
    F8 puts a stranger on the ramp. F11 starts over at the foot of the ramp. F10 repeats the saves, loads and moves by console command after which the
    player could not be moved any more in some runs, and then hands over again, to see whether they can still walk.
    It ends when Starfield is closed.
#>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Build)  # folder with both DLLs and the assets. ShipObserver finds the bay and makes the air unsafe.
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$env:OSF_GAME_RUN_ID) { throw 'Submit this to the game queue with -Play.' }

$modName = 'OSF Seamless Spaceships'
$modLog = 'Seamless Spaceships'
$suitLog = 'Suit Protocol'
$others = $suitLog,'OSF Animation','OSF Settings 1.4.0'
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
$queue = New-GameQueueContext -QueueRoot $env:OSF_GAME_QUEUE_ROOT
$Build = [IO.Path]::GetFullPath($Build,$project)

# What the routes read
$Route = 'Airlock'
$Rounds = 1
$ShipList = '00055FBA'
$course = (Get-Content -Raw "$PSScriptRoot\profiling\BayCourses.json" | ConvertFrom-Json -AsHashtable)[$ShipList]
$hasSuit = $true
$logTime = '\[(\d\d:\d\d:\d\d\.\d+)\]'
$airlockChecks = @()
$maps = @{}

Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
public static class PlayKeys {
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    public static bool IsDown(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }
}
'@

function Install-Build {
    $payload = "$ModRoot\$HarnessModName"
    Copy-Item -LiteralPath "$Build\$modName.dll","$Build\ShipObserver.dll","$Build\assets\$modName.ini" -Destination "$payload\SFSE\Plugins"
    foreach ($tree in 'Meshes','Geometries') { Copy-Tree "$Build\assets\$tree" "$payload\$tree" }
    Set-IniValue "$payload\SFSE\Plugins\$modName.ini" ShipTransitions bBayAirlock 1
}

function Connect-Observer {
    $built = Get-FileSha256 "$Build\$modName.dll"
    $loaded = @($game.Modules | Where-Object ModuleName -eq "$modName.dll")
    if ($loaded.Count -ne 1 -or (Get-FileSha256 $loaded[0].FileName) -ne $built) { throw 'The game did not load this build.' }
    Add-Evidence 'module' $modName @{ sha256=$built }
    $map = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting("Local\ShipObserver-$($game.Id)")
    $maps.ShipObserver = $map.CreateViewAccessor()
    $map.Dispose()
}

function Show-Text([string]$Text) {
    Write-Host $Text
    Add-Evidence 'told' $Text $null
    try { $null = Invoke-ConsoleCommand "cgf `"Debug.Notification`" `"$Text`"" } catch { Write-Warning $_ }
}

function Enter-Bay {
    $start = (Get-GameState).cellFormId
    Start-Sleep -Seconds 5
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Add-AirlockShip
    Add-AirlockSuit
    Stand-InBay
    Set-Air $false
    Send-ShipCommand 'cqf 002A567C SetRoleActive 00005986 0'
    $foot = 12.5
    Set-ShipPosition ($ship.x+$foot*[Math]::Sin($outward)) ($ship.y+$foot*[Math]::Cos($outward)) ($ship.z-2.0)
    Set-AirlockHeading ($outward*180/[Math]::PI+180)
    Send-ShipCommand '00005986.moveto player'
    Start-Sleep -Seconds 4
    $script:airlockSave = Save-ShipGame
}

# Returns the key, or nothing once the game has been closed. The run keeps each state it reads, so it shows where the player went.
function Read-PlayKey {
    $keys = @{ stranger=0x77; next=0x79; again=0x7A }  # F8, F10 and F11
    $sinceState = [Diagnostics.Stopwatch]::StartNew()
    while (!$game.HasExited) {
        foreach ($name in $keys.Keys) {
            if (![PlayKeys]::IsDown($keys[$name]) -or !(Test-GameForeground $game.Id)) { continue }
            while ([PlayKeys]::IsDown($keys[$name])) { Start-Sleep -Milliseconds 30 }
            return $name
        }
        if ($sinceState.ElapsedMilliseconds -gt 500) {
            try { $null = Get-GameState } catch { if (!$game.HasExited) { Write-Warning $_ } }
            $sinceState.Restart()
        }
        Start-Sleep -Milliseconds 30
    }
}

# They have to be close before they can be put on the ramp.
function Add-Stranger {
    Send-ShipCommand "$stranger.moveto player"
    Start-Sleep -Seconds 1
    Set-ActorInBay $stranger 6.5 0.3
}

function Invoke-StuckTry {
    Show-Text 'Hands off for about four minutes, please. The game now saves, loads and moves you by itself.'
    Start-Sleep -Seconds 4
    Restore-AirlockSave
    try {
        Test-AirlockSaves $course.name
        Show-Text 'It did not get stuck this time. F10 tries again, F11 goes back to the ramp.'
    } catch {
        if ($game.HasExited) { return }
        Write-Warning "$_ $($_.ScriptStackTrace)"
        Show-Text 'Now please try to walk, jump and look around. Then F10 to try again, or close the game.'
    }
}

$lock = $null
$game = $null
$isPlaying = $false
$outcome = 'blocked'
$message = 'Setup incomplete.'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader,ModOrganizer -ErrorAction Ignore)) { throw 'Starfield or Mod Organizer is open.' }
    $dir = Start-RunArtifacts 'Play-BayRamp'
    Initialize-QuickProfile @{ mods=$others }
    Install-Build
    $null = Start-TestGame -RequiredTestMods $Run.deployedMods -RequireClosedMO2
    $game = Get-OwnedGame
    $null = $game.Handle  # without it there is no exit code later
    $airlockGame = $game
    Connect-Observer
    Enter-Bay
    # From here on the queue's time limit no longer counts.
    $null = Edit-ActiveRun $queue $env:OSF_GAME_RUN_ID { param($record) $record['handoffAtMs'] = Get-NowMs }
    $isPlaying = $true
    Publish-TestProgress 'Playing' $Session
    $hello = 'Walk up the ramp with Sarah close behind you and press E at the bay door. F8 stranger on the ramp, F11 start over.'
    Show-Text $hello
    while ($key = Read-PlayKey) {
        try {
            switch ($key) {
                'stranger' { Add-Stranger }
                'next' { Invoke-StuckTry }
                'again' { Restore-AirlockSave; Show-Text $hello }
            }
        } catch {
            if ($game.HasExited) { break }
            Write-Warning "$_ $($_.ScriptStackTrace)"
            Show-Text 'That did not work. F11 to start over, or close the game.'
        }
    }
    $game.WaitForExit()
    if ($game.ExitCode) {
        $outcome = 'failed'
        throw ('Starfield ended with code 0x{0:X8}.' -f $game.ExitCode)
    }
    $outcome = 'unverified'
    $message = 'Play session ended. Awaiting feedback.'
} catch {
    $message = "$($_.Exception.Message) $($_.ScriptStackTrace)"
    Write-Warning $message
} finally {
    try {
        if (!$isPlaying -and $script:Session) {
            try { Stop-TestGame } catch { Write-Warning "Could not close the game: $_" }
        }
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
exit @{ unverified=0; failed=1; blocked=2 }[$outcome]
