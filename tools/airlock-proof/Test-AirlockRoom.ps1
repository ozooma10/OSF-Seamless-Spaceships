#requires -Version 7.2
<#
.SYNOPSIS
    Puts a rough room behind a docking door in a wall, walks the player in and out again, and takes pictures.
.DESCRIPTION
    A trial for docking doors that really open, not a check of what ships. It launches Starfield through the OSF Test Harness
    with a private build, in the background and without the keyboard. The room is one of the game's own small airlocks and its
    far end a copy of the docking door. It does this aboard the player's ship on the landing pad and aboard The Eye,
    where the wall behind the door is one body with the floor, so the player is carried through it.

    Needs the sibling repos OSF Seamless Transitions, for its live test tools, and OSF Test Harness.
    Build first with: xmake build airlock-proof

    Exit codes: 0 the player got in, stood there and got out in both places, 1 one of them failed, 2 the run was
    blocked. None of them says whether the pictures look right.
.PARAMETER Step
    own-ship or station. Both if left out.
#>
[CmdletBinding()]
param(
    [string[]]$Step = @(),
    [string]$PluginDll = (Join-Path $PSScriptRoot '..\..\build\airlock-proof\OSF Seamless Spaceships.dll'),
    [string]$HarnessRoot = '',
    [string]$ArtifactRoot = (Join-Path $PSScriptRoot '..\..\artifacts\airlock-proof')
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Background = $true  # for SeamlessSession.ps1: no key presses, and the game stays behind other windows
$liveTools = Join-Path $PSScriptRoot '..\..\..\OSF Seamless Transitions\tools\live'
. (Join-Path $liveTools 'SpaceshipsRun.ps1')
if (-not (Test-Path -LiteralPath $PluginDll)) { Exit-Blocked 'Build the private version first: xmake build airlock-proof' }
try {
    . (Join-Path $liveTools 'SeamlessEvidence.ps1')
    . (Join-Path $liveTools 'SeamlessSession.ps1')
    . (Join-Path $liveTools 'ShipTransitionCases.ps1')
    . (Join-Path $liveTools 'SpaceshipsRoute.ps1')
} catch {
    Exit-Blocked $_.Exception.Message
}

# The private build's own command file. See AirlockProof.h.
$diagDir = Join-Path $script:GameDocuments 'SFSE\OSFAirlockProof'

# Copied from AirlockProof.cpp.
$script:Formats.AirlockWalkEnded = '[Airlock] WALK_END why={} ms={} at=({},{},{})'
$script:Formats.AirlockPlace = 'place=({},{},{}) heading={}'
$script:Formats.AirlockRef = 'ref={} base={} loaded={} disabled={} pos=({},{},{}) yaw={}'
$script:Formats.AirlockPiece = 'piece added bodies={}'
$script:FormatPatterns.Clear()

# A Hopetech ship with its docking door in the front wall.
$script:RouteShips.Hope4 = @{ List = '00055FC1'; Kind = 'LandedVerticalBay'; Stand = @{ X = -930.45; Y = 1621.31; Z = -159.78 }; Yaw = 180 }
$script:EyeDoor = '0013093B'     # one of the four docking doors aboard The Eye that face its hall
$script:ViewBlocker = '00217134'
$script:EyeCovers = 'StsGenIntSegVarSmWallMidPlugE01a', 'Mesh119:70'  # the two sides of the plug in LdgExtHallSm3Way01, the hall it is in
$script:TestLight = '00079324'   # LGT_ShipInterior_Omni_NS_Warm_001_5k

$script:RoomModel = 'meshes/architecture/generic/airlocks/genairlock01/genairlock_intexsm01.nif'
$script:RoomHalfLength = 1.99
$script:DoorModel = 'meshes/ships/gen/interiors/animated/doors/shpgenintpersmwallmid_exlg_dockingdoor01/shpgenintpersmwallmid_exlg_dockingdoor01.nif'
$script:DoorModelYaw = -90       # its file has it turned, which the game drops when it places the door itself

function Invoke-Airlock([string]$Command) {
    $reply = Send-MailboxCommand $Command 15
    Add-Content -LiteralPath (Join-Path $script:Run.path 'airlock.txt') -Value $reply
    $reply
}

function Get-Place([string]$Door, [double]$X, [double]$Y, [double]$Z) {
    Get-RequiredMatch 'AirlockPlace' (Invoke-Airlock "at $Door $(Format-Number $X) $(Format-Number $Y) $(Format-Number $Z)")
}

# Puts the player at a place in the door's space. -Back looks into the room the door belongs to.
function Set-PlayerInDoorSpace([string]$Door, [double]$X, [double]$Y = 0, [double]$Up = 0.1, [switch]$Back) {
    $place = Get-Place $Door $X $Y $Up
    Set-PlayerAt $place.p1 $place.p2 $place.p3
    Set-Heading $Door -Back:$Back
}

function Set-Heading([string]$Door, [switch]$Back, [double]$Turn = 0, [double]$Pitch = 0) {
    $out = [double](Get-Place $Door 0 0 0).heading
    Set-PlayerView (($out + $Turn + ($Back ? 180 : 0) + 360) % 360) $Pitch
}

# Where the player is above or below the door's floor, and how far from a place in the door's space.
function Get-Offset([string]$Door, [double]$X) {
    $at = (Get-GameState).position
    $place = Get-Place $Door $X 0 0
    [pscustomobject]@{
        Up     = [Math]::Round($at.z - [double]$place.p3, 3)
        Meters = [Math]::Round((Get-GroundDistance $at @{ x = [double]$place.p1; y = [double]$place.p2 }), 3)
    }
}

# The game's own auto-walk first. If the player does not move with it, their speed is set instead.
function Invoke-Walk([string]$Door, [double]$ToX, [switch]$Glide) {
    foreach ($mode in ($Glide ? 'glide' : 'auto', 'push')) {
        $before = (Get-GameState).position
        $mark = Get-LogMark
        $reply = Invoke-Airlock ($Glide ? "glide $Door $(Format-Number $ToX)" : "walk $Door $(Format-Number $ToX) $mode")
        if ("$reply" -notmatch 'started') { throw "[failed] The player could not start to walk: $reply" }
        $ended = Wait-LogEvent 'AirlockWalkEnded' $mark { $true } 15
        $moved = Get-GroundDistance $before (Get-GameState).position
        Add-Evidence 'walk' "$mode to $ToX" @{ ended = $ended; meters = $moved }
        Write-Host ("  [Live] Walked {0:F2} m ({1}): {2} at x={3} y={4} z={5}" -f $moved, $mode, $ended.why, $ended.p3, $ended.p4, $ended.p5)
        if ($moved -gt 0.3) { break }
    }
    $ended
}

# Lets the player fall a little way. Somebody who hangs in the air, as in the pilot seat, would seem to stand on any floor.
function Test-Drop([string]$Door, [double]$X, [string]$What) {
    Set-PlayerInDoorSpace $Door $X -Up 0.7
    Start-Sleep -Seconds 2
    $landed = Get-Offset $Door $X
    Assert-Test ($landed.Up -gt -0.1 -and $landed.Up -lt 0.25 -and $landed.Meters -lt 0.5) "$What carries the player" $landed
    Write-Host "  [Live] Dropped at x=$($X): landed $($landed.Up) m above the door's floor"
}

# -IsWalledUp is for a doorway with a plug in it that is one model and one body with the hall itself.
function Test-Room([string]$Name, [string]$Door, [object[]]$Refs, [double]$WallEnd, [switch]$IsWalledUp) {
    $self = $Refs | Where-Object { $_.ref -eq $Door }
    # What the game has put right behind the door: a second door back to back, or a black panel.
    $behind = @($Refs | Where-Object {
        $_.ref -ne $Door -and $_.loaded -eq 'true' -and [Math]::Abs([double]$_.p7 - [double]$self.p7) -lt 0.5 -and
            [Math]::Sqrt([Math]::Pow([double]$_.p5 - [double]$self.p5, 2) + [Math]::Pow([double]$_.p6 - [double]$self.p6, 2)) -lt 1.0
    })
    Write-Host "  [Live] Door $Door with $($behind.Count) more right behind it"
    $middle = $WallEnd + $script:RoomHalfLength
    $inside = -1.4
    try {
        # Without this, nothing the player does or does not do in the room says anything about the room.
        Test-Drop $Door -2.4 'The floor in front of the door'
        $able = Invoke-Walk $Door $inside
        if ($able.why -ne 'arrived') { throw '[blocked] The player cannot walk, not even in front of the door.' }
        $null = Invoke-Airlock "near $Door 0.3"
        $null = Invoke-Airlock "drawn $Door 1.5"
        Set-PlayerInDoorSpace $Door $inside
        Start-Sleep -Seconds 1
        Try-SaveCapture "$Name-1-shut"
        $null = Invoke-Airlock "rays $Door -1 5"
        foreach ($ref in @($Door) + @($behind | ForEach-Object { $_.ref })) { $null = Invoke-Airlock "pass $ref" }
        $null = Invoke-Airlock "rays $Door -1 5"
        Try-SaveCapture "$Name-2-nothing-behind"

        $room = Get-RequiredMatch 'AirlockPiece' (Invoke-Airlock "piece $Door $(Format-Number $middle) 0 0 0 $script:RoomModel")
        Assert-Test ([int]$room.bodies -ge 1) 'The room has collision that is in the world' $room
        $end = Get-RequiredMatch 'AirlockPiece' (Invoke-Airlock "piece $Door $(Format-Number ($middle + $script:RoomHalfLength)) 0 0 $script:DoorModelYaw $script:DoorModel")
        Assert-Test ([int]$end.bodies -ge 1) 'The door at the far end has collision that is in the world' $end
        Start-Sleep -Milliseconds 500
        $null = Invoke-Airlock "rays $Door -1 5"
        $null = Invoke-Airlock "floor $Door -0.8 4"
        Try-SaveCapture "$Name-3-looking-in"
        foreach ($cover in ($IsWalledUp ? @($script:EyeCovers | ForEach-Object { "hide $Door $_" }) : @("hull $Door Docker", "hull $Door SMOD_Plug_Hope_Fore_Aft"))) {
            $null = Invoke-Airlock $cover
        }
        Start-Sleep -Milliseconds 500
        Try-SaveCapture "$Name-3b-looking-in-uncovered"

        $way = $IsWalledUp ? 'was carried' : 'walked'
        $in = Invoke-Walk $Door $middle -Glide:$IsWalledUp
        Assert-Test ($in.why -eq 'arrived') "The player $way through the doorway into the room" $in
        if ($in.why -ne 'arrived') { Set-PlayerInDoorSpace $Door $middle }  # what follows is still worth knowing
        Test-Drop $Door $middle 'The floor of the room'
        Try-SaveCapture "$Name-4-inside-far-end"
        Set-Heading $Door -Turn 90
        Try-SaveCapture "$Name-5-inside-side"
        Set-Heading $Door -Back
        Try-SaveCapture "$Name-6-inside-looking-back"
        Invoke-Console "player.placeatme $script:TestLight 1"
        Start-Sleep -Seconds 1
        Try-SaveCapture "$Name-7-with-a-light"
        Set-Heading $Door
        Try-SaveCapture "$Name-8-with-a-light-far-end"

        $far = Invoke-Walk $Door ($middle + 4)
        Assert-Test ($far.why -eq 'stuck' -and [double]$far.p3 -gt $middle + 0.3 -and [double]$far.p3 -lt $middle + $script:RoomHalfLength) 'The far end stops the player' $far
        if ($far.why -ne 'stuck') { Set-PlayerInDoorSpace $Door $middle }

        Set-Heading $Door -Back
        $out = Invoke-Walk $Door $inside -Glide:$IsWalledUp
        Assert-Test ($out.why -eq 'arrived') "The player $way back out of the room" $out
        Start-Sleep -Seconds 1
        $back = Get-Offset $Door $inside
        Assert-Test ([Math]::Abs($back.Up) -lt 0.2) 'The player stands on the floor of the first room again' $back
    } finally {
        if (Test-GameRunning) {
            Set-PlayerInDoorSpace $Door $inside
            $null = Invoke-Airlock 'clear'
            $null = Invoke-Airlock "rays $Door -1 5"
            Try-SaveCapture "$Name-9-taken-back"
        }
    }
}

function Get-DockingRefs([string]$Cell) { @(Get-FormatMatches 'AirlockRef' (Invoke-Airlock "list $Cell")) }

function Step-OwnShip {
    $ship = Use-Ship 'Hope4'
    Wait-Loaded $ship.Loading $ship.Seconds
    $refs = Invoke-Setup 'Could not get aboard' {
        Invoke-Console "player.moveto $($ship.Ref)"
        $null = Wait-InCell $ship.Cell
        Start-Sleep -Seconds 3
        Get-DockingRefs $ship.Cell
    }
    $door = $refs | Where-Object { $_.base -ne $script:ViewBlocker -and $_.loaded -eq 'true' } | Select-Object -First 1
    if (-not $door) { throw '[blocked] The ship has no docking door in a wall.' }
    # That was the pilot seat. Being sent to something aboard gets the player out of it, unlike a new position.
    Invoke-Console "player.moveto $($door.ref)"
    Start-Sleep -Seconds 2
    Test-Room 'ship' $door.ref $refs 0.02
}

function Step-Station {
    $refs = Invoke-Setup 'Could not get aboard The Eye' {
        Invoke-Console 'coc ssTheEyeInt'
        $null = Wait-Gameplay 'arrival aboard The Eye' { param($game) (Get-CellHex $game) -eq $script:EyeCell } 90
        Start-Sleep -Seconds 5
        Get-DockingRefs $script:EyeCell
    }
    Test-Room 'station' $script:EyeDoor $refs 0.16 -IsWalledUp
}

$script:Steps = [ordered]@{
    'startup'  = { Step-Startup }
    'own-ship' = { Step-OwnShip }
    'station'  = { Step-Station }
}
$script:KeyboardSteps = @()
$script:StepSeconds = @{ 'startup' = 20; 'own-ship' = 120; 'station' = 120 }

$requested = @(Read-StepNames $Step @($script:Steps.Keys))
$selected = @($script:Steps.Keys | Where-Object { -not $requested.Count -or $_ -eq 'startup' -or $_ -in $requested })
[IO.Directory]::CreateDirectory($diagDir) | Out-Null
Get-ChildItem -LiteralPath $diagDir -File | Where-Object { $_.Name -in 'commands.txt', 'commands.processing', 'responses.log' } | Remove-Item -Force
Invoke-SpaceshipsRun 'AirlockRoom' $selected
exit $script:FinalResult.ExitCode
