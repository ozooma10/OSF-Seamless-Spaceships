#requires -Version 7.2
<#
.SYNOPSIS
    Puts the player into one landing bay after another whose ramp has a console, to try them by hand.
.DESCRIPTION
    Plays an archived build and the installed ship pack in a private profile with a private save. The bays are those with a
    console in PackBays.json. Submit it to the game queue with -Play. It sends no desktop input, but reads two keys while the game has focus:
    F10 goes on, first from good to unsafe air in the same bay and then to the next bay. F11 starts the bay over.
    It ends when Starfield is closed.
#>
[CmdletBinding()]
param(
    [string]$Bays,  # names from PackBays.json, comma separated. All with a console if left out.
    [string]$Pack = 'Immersive Landing Ramps',
    [Parameter(Mandatory)][string]$Build  # folder with both DLLs and the assets. ShipObserver finds the bay and makes the air unsafe.
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$env:OSF_GAME_RUN_ID) { throw 'Submit this to the game queue with -Play.' }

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
$queue = New-GameQueueContext -QueueRoot $env:OSF_GAME_QUEUE_ROOT
$Build = [IO.Path]::GetFullPath($Build,$project)

Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
public static class PlayKeys {
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    public static bool IsDown(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }
}
'@

function Install-Bays {
    $payload = "$ModRoot\$HarnessModName"
    Copy-Item -LiteralPath "$Build\$modName.dll","$Build\ShipObserver.dll","$Build\assets\$modName.ini" -Destination "$payload\SFSE\Plugins"
    foreach ($tree in 'Meshes','Geometries') { Copy-Tree "$Build\assets\$tree" "$payload\$tree" }
    Set-IniValue "$payload\SFSE\Plugins\$modName.ini" ShipTransitions bBayAirlock 1  # does nothing until the air is unsafe
    $only = if ($Bays) { $Bays } else {
        @((Get-Content -Raw "$PSScriptRoot\profiling\PackBays.json" | ConvertFrom-Json -AsHashtable).bays | Where-Object { $_['console'] } | ForEach-Object { $_.name }) -join ','
    }
    $made = python -I "$PSScriptRoot\profiling\pack_ships.py" --data "$($Config.Game)\Data" --out $payload --only $only --pack (Get-CheckModDirectory $Pack)
    if ($LASTEXITCODE) { throw 'Cannot make the test ships.' }
    $ships = $made | ConvertFrom-Json -AsHashtable
    if ($ships.missing) { throw "Missing: $($ships.missing -join ', ')" }
    [IO.File]::WriteAllLines("$ProfileRoot\loadorder.txt",[string[]]$ships.plugins)
    [IO.File]::WriteAllLines("$ProfileRoot\plugins.txt",[string[]]@($ships.plugins | ForEach-Object { "*$_" }))
    @($ships.bays)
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
    try { $null = Invoke-ConsoleCommand "cgf `"Debug.Notification`" `"$Text`"" } catch { Write-Warning $_ }
}

function Wait-Gameplay {
    $null = Wait-Observed 'Gameplay without a menu' { Get-GameState } {
        param($s) $s.loaded -and !$s.snapshotStale -and !$s.pauseRequestCount -and !$s.menus.Count
    } 60
}

# In a clean save each time, because the game asks somebody to confirm a second new ship.
function Enter-Bay($Bay,[string]$Save) {
    if ($Save) {
        Set-BayAir $true
        Restore-ShipGame $Save
    }
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $($Bay.list)"
    Start-Sleep -Seconds 6
    $script:ship = Get-ShipBay
    if ($ship.base.Substring(2) -ne $Bay.base) { throw "Wrong ship $($ship.base)" }
    $script:outward = Get-BayOutwardYaw
    # Two technicians of the spaceport walk over the ramp.
    foreach ($id in '00252348','00252349') { Send-ShipCommand "$id.disable" }
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Stand-InBay
    Set-BayAir $true
}

# The observer changes the game's own rule for it, as in the airlock route.
function Set-BayAir([bool]$Good) {
    $maps.ShipObserver.Write(4,[int]$(if ($Good) { 13 } else { 14 }))
    Start-Sleep -Milliseconds 500
}

# Returns the key, or nothing once the game has been closed.
function Read-PlayKey {
    $keys = @{ next=0x79; again=0x7A }  # F10 and F11
    while (!$game.HasExited) {
        foreach ($name in $keys.Keys) {
            if (![PlayKeys]::IsDown($keys[$name]) -or !(Test-GameForeground $game.Id)) { continue }
            while ([PlayKeys]::IsDown($keys[$name])) { Start-Sleep -Milliseconds 30 }
            return $name
        }
        Start-Sleep -Milliseconds 30
    }
}

function Invoke-BayTour($Tour,[string]$Save) {
    $index = 0
    $isUnsafe = $false
    while ($key = Read-PlayKey) {
        Wait-Gameplay
        if ($key -eq 'next' -and !$isUnsafe) {
            Set-BayAir $false
            $isUnsafe = $true
            Add-Evidence 'bay' "$($Tour[$index].name), unsafe air" $null
            Show-Text "$($Tour[$index].name): the air is unsafe now, so the bay is an airlock. F10 for the next bay."
            continue
        }
        if ($key -eq 'next') { $index++ }
        if ($index -eq $Tour.Count) {
            Set-BayAir $true
            Show-Text 'That was the last bay. Close the game when you are done.'
            return
        }
        $isUnsafe = $false
        try { Enter-Bay $Tour[$index] $Save } catch {
            # The game may hang for a moment while it loads, and then takes no commands.
            if ($game.HasExited) { return }
            Write-Warning $_
            Start-Sleep -Seconds 5
            Enter-Bay $Tour[$index] $Save
        }
        Show-Bay $Tour $index
    }
}

function Show-Bay($Tour,[int]$Index) {
    Add-Evidence 'bay' "$($Tour[$Index].name), good air" $ship
    Show-Text "Bay $($Index+1) of $($Tour.Count): $($Tour[$Index].name). F10 when you are done here, F11 to start it over."
}

$lock = $null
$game = $null
$isPlaying = $false
$outcome = 'blocked'
$message = 'Setup incomplete.'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader,ModOrganizer -ErrorAction Ignore)) { throw 'Starfield or Mod Organizer is open.' }
    $dir = Start-RunArtifacts 'Play-RampBays'
    Initialize-QuickProfile @{ mods=@($Pack) }
    $tour = @(Install-Bays)
    $null = Start-TestGame -RequiredTestMods $Run.deployedMods -RequireClosedMO2
    $game = Get-OwnedGame
    $null = $game.Handle  # without it there is no exit code later
    Connect-Observer
    $start = (Get-GameState).cellFormId
    Start-Sleep -Seconds 5
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    $save = Save-ShipGame
    Enter-Bay $tour[0]
    Write-JsonFile "$dir\handoff.json" @{ bays=$tour; ship=$ship }
    # From here on the queue's time limit no longer counts.
    $null = Edit-ActiveRun $queue $env:OSF_GAME_RUN_ID { param($record) $record['handoffAtMs'] = Get-NowMs }
    $isPlaying = $true
    Publish-TestProgress 'Playing' $Session
    Show-Bay $tour 0
    try { Invoke-BayTour $tour $save } catch {
        if (!$game.HasExited) { Show-Text 'The next bay could not be set up. Close the game, please.' }
        Write-Warning $_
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
