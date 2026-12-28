# The walk-in bays as airlocks. The observer reads the ramp, the doors and the player in the game, so the checks do not go
# by what the mod says about itself. Only the point to cross at comes from its log. Needs no keyboard.

$bayOpen,$bayOpening,$bayClosed,$bayClosing = 1,2,3,4
$sarah = 0x5986
$farAway = 60  # meters from the door
$technicians = '00252348','00252349'  # of the spaceport, who walk over the ramp
$stranger = $technicians[0]

function ConvertFrom-AirlockSample([uint32]$Bits) {
    if (!($Bits -band 0x1000)) { return }
    @{
        ramp=$Bits -band 7; outside=($Bits -shr 3) -band 7; inside=($Bits -shr 6) -band 7
        marked=[bool]($Bits -band 0x200); aboard=[bool]($Bits -band 0x400); unsafe=[bool]($Bits -band 0x800)
        alone=($Bits -band 0x2400) -eq 0x2400
        out=((($Bits -shr 13) -band 0x7FF)-1024)/50; up=(($Bits -shr 24)-128)/25
    }
}

function Wait-Airlock([string]$What,[scriptblock]$Until,[int]$Seconds = 15) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $last = $null
    do {
        $last = ConvertFrom-AirlockSample $maps.ShipObserver.ReadUInt32(48)
        if ($last -and (& $Until $last)) {
            Add-Evidence 'airlock' $What @{ seconds=[Math]::Round($timer.Elapsed.TotalSeconds,2); state=$last }
            Write-Host ("  {0}: {1:F2} s" -f $What,$timer.Elapsed.TotalSeconds)
            return $last
        }
        Start-Sleep -Milliseconds 15
    } while ($timer.Elapsed.TotalSeconds -lt $Seconds)
    $playerAir = $maps.ShipObserver.ReadUInt32(52) -band 1
    Add-Evidence 'airlock-timeout' $What @{ state=$last; unsafeAroundPlayer=$playerAir }
    throw "[failed] $What. Last seen: $($last | ConvertTo-Json -Compress), unsafe around the player: $playerAir"
}

function Wait-AirlockAtRest([string]$What) {
    Wait-Airlock $What { param($s) $s.ramp -eq $bayOpen -and $s.outside -eq $bayClosed -and $s.inside -eq $bayClosed -and !$s.marked } 25
}

# A mod's log from here on
function Get-AirlockLogMark([string]$Log = $modLog) { (Get-Content -Raw -LiteralPath (Join-Path $Run.logs "$Log.log")).Length }

function Wait-AirlockLog([int]$Mark,[string]$Pattern,[string]$Log = $modLog) {
    $path = Join-Path $Run.logs "$Log.log"
    $text = Wait-Observed "Log $Pattern" { (Get-Content -Raw -LiteralPath $path).Substring($Mark) } { param($t) $t -match $Pattern } 15
    [regex]::Match($text,$Pattern)
}

function Set-AirlockHeading([double]$Degrees) {
    Send-ShipCommand ('player.setangle z ' + (($Degrees+720) % 360).ToString('F3',[Globalization.CultureInfo]::InvariantCulture))
}

function Set-PlayerAxis([string]$Axis,[double]$Value) {
    Send-ShipCommand ("player.setpos $Axis " + $Value.ToString('F3',[Globalization.CultureInfo]::InvariantCulture))
}

# Through the doorway at the seam, with a single command for the axis that leads across.
function Step-ThroughBay([Text.RegularExpressions.Match]$Seam,[double]$Past) {
    $position = (Get-GameState).position
    $x = [double]$Seam.Groups[1].Value; $y = [double]$Seam.Groups[2].Value
    $dx = $x-$position.x; $dy = $y-$position.y
    if ([Math]::Abs($dx) -gt [Math]::Abs($dy)) {
        Set-PlayerAxis y $y
        Set-PlayerAxis x ($x+$Past*[Math]::Sign($dx))
    } else {
        Set-PlayerAxis x $x
        Set-PlayerAxis y ($y+$Past*[Math]::Sign($dy))
    }
}

# Further along the way the player came through, on the far side. In four runs the game took no setpos for the player any more
# after a crossing, three times on the first one after several loads. Test-BayRamp.ps1 is there to find out whether they can walk.
function Step-Onward([double]$Heading,[double]$Meters) {
    $position = (Get-GameState).position
    $dx = $Meters*[Math]::Sin($Heading); $dy = $Meters*[Math]::Cos($Heading)
    Set-PlayerAxis x ($position.x+$dx)
    Set-PlayerAxis y ($position.y+$dy)
}

# Looks through every frame of a cycle for a moment with a way from the cabin to the outside.
function Test-AirlockFrames([string]$What,[int]$First,[switch]$Marked) {
    $view = $maps.ShipObserver
    $count = $view.ReadInt32(0)-$First
    if ($count -lt 60) { throw "Only $count frames of $What" }
    $bytes = [byte[]]::new(16*$count)
    $null = $view.ReadArray(64+16L*$First,$bytes,0,$bytes.Length)
    $outsideMoved = $insideMoved = $false
    $breaches = 0; $marks = 0; $left = 0; $read = 0; $lowest = 99.0; $highest = -99.0; $farthest = -99.0
    for ($i=0; $i -lt $count; $i++) {
        $s = ConvertFrom-AirlockSample ([BitConverter]::ToUInt32($bytes,16*$i+8))
        if (!$s) { continue }
        $read++
        # A door that has just been loaded reports for a frame that it is closing. It only counts from when it opens.
        $outsideMoved = $s.outside -in $bayOpen,$bayOpening -or ($outsideMoved -and $s.outside -ne $bayClosed)
        $insideMoved = $s.inside -in $bayOpen,$bayOpening -or ($insideMoved -and $s.inside -ne $bayClosed)
        if ($s.ramp -ne $bayClosed -and ($outsideMoved -or $insideMoved)) { $breaches++ }
        if ($s.marked) { $marks++ }
        if ($s.alone -and $s.ramp -ne $bayClosed) { $left++ }
        if (!$s.aboard) {
            $lowest = [Math]::Min($lowest,$s.up); $highest = [Math]::Max($highest,$s.up); $farthest = [Math]::Max($farthest,$s.out)
        }
    }
    $seen = @{ frames=$count; read=$read; breaches=$breaches; marked=$marks; left=$left; lowest=$lowest; highest=$highest; farthest=$farthest }
    Write-Host "  $What $($seen | ConvertTo-Json -Compress)"
    $script:airlockChecks += @{ what=$What; seen=$seen }
    Assert-Test ($read -gt 0.9*$count) "$What was observed" $seen
    Assert-Test ($breaches -eq 0) "${What}: the ramp and a door were never open together" $seen
    Assert-Test ($left -eq 0) "${What}: the ramp never moved while Sarah was still in the bay" $seen
    if (!$Marked) { Assert-Test ($marks -eq 0) "${What}: the player never counted as inside an airlock" $seen }
}

# Only once per run. For a second ship the game shows a message that somebody would have to confirm.
function Add-AirlockShip {
    Send-ShipCommand 'player.moveto 00023604'
    Start-Sleep -Seconds 5
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $ShipList"
    Start-Sleep -Seconds 6
    $script:ship = Get-ShipBay
    if ($ship.base -notin $course.bases -or $ship.doorBase -ne $course.door) { throw "Wrong ship or bay for $ShipList" }
    $script:outward = Get-BayOutwardYaw
    # The game does not disable them. Without their AI they stay where they are put.
    foreach ($id in $technicians) {
        Send-ShipCommand "$id.tai"
        Set-ActorInBay $id $farAway
    }
}

# Suit Protocol only acts for somebody who wears a helmet.
function Add-AirlockSuit {
    foreach ($id in '001E2B18','001E2B17') {
        Send-ShipCommand "player.additem $id 1"
        Send-ShipCommand "player.equipitem $id"
    }
    Start-Sleep -Seconds 3
}

function Stand-InBay {
    # Twice, because the ramp pushes the player aside on the way up from below it.
    foreach ($i in 1,2) {
        Set-ShipPosition ($ship.x+2.2*[Math]::Sin($outward)) ($ship.y+2.2*[Math]::Cos($outward)) ($ship.z+0.2)
    }
    Set-AirlockHeading ($outward*180/[Math]::PI+180)
    Start-Sleep -Seconds 3
}

# New Atlantis has good air, so the observer changes the game's own rule for it while it watches with 14 instead of 13.
function Set-Air([bool]$Good) {
    $maps.ShipObserver.Write(4,[int]$(if ($Good) { 13 } else { 14 }))
    $null = Wait-Airlock "The air is $(if ($Good) { 'good' } else { 'unsafe' })" { param($s) $s.unsafe -ne $Good } 5
    $null = Wait-AirlockAtRest 'At rest'
}

# Keeps a failed check and goes on from the landing pad, so that one run shows as much as it can.
# What every thread of a game that stands still is waiting for. Needs WinDbg, and only looks.
function Save-FrozenThreads {
    if ($airlockGame.HasExited) {
        Write-Warning ('The game ended at {0:HH:mm:ss.fff} with code 0x{1:X8}. See logs\ShipCrash.txt' -f $airlockGame.ExitTime,$airlockGame.ExitCode)
        return
    }
    $state = Get-GameState
    if (!$state.snapshotStale) { return }
    $cdb = Get-Command cdbX64.exe -ErrorAction SilentlyContinue
    if (!$cdb) { Write-Warning 'The game stands still, and WinDbg is not installed to see why'; return }
    $path = Join-Path $Run.path 'frozen'
    & $cdb.Source -pv -p $state.pid -y $Run.path -c ".dump /mdit `"$path.dmp`"; .echo obstacle lock; dd Starfield+82d6e30 L2; ~*k 60; q" *> "$path.txt"
    Write-Host "  The game stands still. Its threads are in $path.txt"
}

function Invoke-AirlockCase([string]$Case,[scriptblock]$Do) {
    try {
        & $Do
        $script:airlockChecks += @{ what=$Case; passed=$true }
    } catch {
        $message = $_.Exception.Message
        Write-Warning "$Case $message"
        $script:airlockChecks += @{ what=$Case; passed=$false; message=$message }
        $script:airlockFailures += "$Case $message"
        Save-FrozenThreads
        $null = Save-Capture (($Case -replace '[^a-zA-Z0-9]+','-') + '-failed')
        Send-ShipCommand 'player.moveto 00023604'
        Start-Sleep -Seconds 8
        Stand-InBay
        Set-Air $false
    }
}

# The airlock leaves the ramp alone while a stranger walks there, and the pad has many of them.
function Wait-RampIsFree {
    $null = Wait-Observed 'no stranger on the ramp' { $maps.ShipObserver.ReadUInt32(56) } {
        param($who)
        if ($who -in 0,$sarah) { return $true }
        Write-Host ('  0x{0:X8} is on the ramp and has to go' -f $who)
        Send-ShipCommand ('{0:X8}.kill' -f $who)
        $false
    } 60
}

function Get-SarahPlace {
    $all = $maps.ShipObserver.ReadUInt32(52)
    $marked = [bool]($all -band 0x40000000)
    $bits = ($all -band 0x3FFFFFFF) -shr 1
    if ($bits -le 4) { return @{ at=@('not read','missing','disabled','not loaded','indoors')[$bits]; marked=$marked } }
    @{ at='outside'; marked=$marked; out=(($bits -band 0x7FF)-1024)/50; side=(($bits -shr 11)-128)/25; onRamp=$maps.ShipObserver.ReadUInt32(56) -eq $sarah }
}

function Set-ActorInBay([string]$Id,[double]$Out,[double]$Up = 0.0) {
    $spot = [ordered]@{ x=$ship.x+$Out*[Math]::Sin($outward); y=$ship.y+$Out*[Math]::Cos($outward); z=$ship.z+$Up }
    foreach ($axis in $spot.Keys) {
        Send-ShipCommand ("$Id.setpos $axis " + $spot[$axis].ToString('F3',[Globalization.CultureInfo]::InvariantCulture))
    }
}

function Open-AirlockFromOutside {
    Wait-RampIsFree
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-Airlock 'Ramp starts to rise' { param($s) $s.ramp -eq $bayClosing } 5
    $null = Wait-Airlock 'Ramp is up' { param($s) $s.ramp -eq $bayClosed } 12
    $null = Wait-Airlock 'Outside door opens' { param($s) $s.outside -in $bayOpening,$bayOpen } 5
    $null = Wait-Airlock 'The player counts as inside' { param($s) $s.marked } 5
    Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=BoardDoor .*atSeam=true crossAt=\(([-\d.]+),([-\d.]+),'
}

function Test-AirlockBoarding([string]$Name) {
    Write-Host "$Name boarding"
    $first = $maps.ShipObserver.ReadInt32(0)
    $mark = Get-AirlockLogMark
    if ($hasSuit) { $suitMark = Get-AirlockLogMark $suitLog }
    $seam = Open-AirlockFromOutside
    if ($hasSuit) {
        $off = Wait-AirlockLog $suitMark "$logTime.*\[Automatic\] action -> UNSEALED .*" $suitLog
        $up = Wait-AirlockLog $mark "$logTime.*\[Airlock\] STEP action=2 "
        Write-Host "  $off"
        Assert-Test ([TimeSpan]$off.Groups[1].Value -ge [TimeSpan]$up.Groups[1].Value) "${Name}: the helmet stays on until the ramp is up" @{ helmet=$off.Value; ramp=$up.Value }
    }
    Set-AirlockHeading ($outward*180/[Math]::PI)
    Start-Sleep -Milliseconds 700
    $null = Save-Capture "$Name-ramp-up"
    Set-AirlockHeading ($outward*180/[Math]::PI+180)
    Start-Sleep -Milliseconds 700
    $null = Save-Capture "$Name-door-open"
    # Again, in case somebody has touched the mouse. Beyond the door the way on is the way the player looks.
    Set-AirlockHeading ($outward*180/[Math]::PI+180)
    Step-ThroughBay $seam 0.15
    $null = Wait-Airlock 'Aboard' { param($s) $s.aboard } 8
    $script:aboardHeading = [double](Wait-AirlockLog $mark 'Bay CROSSED dir=BoardDoor .*heading=([-\d.]+)').Groups[1].Value
    Step-Onward $aboardHeading 2.0
    $null = Wait-AirlockAtRest 'Doors shut and the ramp is down again'
    Test-AirlockFrames "$Name boarding" $first -Marked
}

function Test-AirlockLeaving([string]$Name) {
    Write-Host "$Name leaving"
    Wait-RampIsFree
    $first = $maps.ShipObserver.ReadInt32(0)
    $mark = Get-AirlockLogMark
    if ($hasSuit) { $suitMark = Get-AirlockLogMark $suitLog }
    Send-ShipCommand "$($ship.inside).activate player"
    $null = Wait-Airlock 'Ramp is up' { param($s) $s.ramp -eq $bayClosed } 12
    $null = Wait-Airlock 'Inside door opens' { param($s) $s.inside -in $bayOpening,$bayOpen } 5
    $seam = Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=ExitDoor .*atSeam=true crossAt=\(([-\d.]+),([-\d.]+),'
    Start-Sleep -Seconds 1
    Step-ThroughBay $seam 0.15
    $null = Wait-Airlock 'In the bay' { param($s) !$s.aboard } 8
    Step-Onward $outward 1.8
    Set-AirlockHeading ($outward*180/[Math]::PI)
    Start-Sleep -Milliseconds 500
    $null = Save-Capture "$Name-in-bay"
    $null = Wait-AirlockAtRest 'Doors shut and the ramp is down again'
    $null = Save-Capture "$Name-ramp-down"
    if ($hasSuit) {
        $on = Wait-AirlockLog $suitMark "$logTime.*\[Automatic\] action -> SEALED .*" $suitLog
        $down = Wait-AirlockLog $mark "$logTime.*\[Airlock\] STEP action=4 "
        Write-Host "  $on"
        Assert-Test ([TimeSpan]$on.Groups[1].Value -le [TimeSpan]$down.Groups[1].Value) "${Name}: the helmet goes on before the ramp comes down" @{ helmet=$on.Value; ramp=$down.Value }
    }
    Test-AirlockFrames "$Name leaving" $first
}

function Test-AirlockSecondThoughts([string]$Name) {
    Write-Host "$Name second thoughts"
    Stand-InBay
    $first = $maps.ShipObserver.ReadInt32(0)
    $mark = Get-AirlockLogMark
    $null = Open-AirlockFromOutside
    Start-Sleep -Seconds 3
    if ($hasSuit) { $suitMark = Get-AirlockLogMark $suitLog }
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockAtRest 'Doors shut and the ramp is down again'
    if ($hasSuit) {
        $on = Wait-AirlockLog $suitMark "$logTime.*helmet presentation -> SEALED" $suitLog
        $down = Wait-AirlockLog $mark "$logTime.*\[Airlock\] STEP action=4 "
        # The ramp needs a moment before it lets any air in.
        $late = ([TimeSpan]$on.Groups[1].Value-[TimeSpan]$down.Groups[1].Value).TotalSeconds
        Write-Host "  Helmet on $late s after the ramp starts to come down"
        Assert-Test ($late -le 0.5) "${Name}: the helmet is on again when the ramp comes down" @{ helmet=$on.Value; ramp=$down.Value }
    }
    Test-AirlockFrames "$Name second thoughts" $first -Marked
}

function Wait-SarahIsUnmarked {
    $null = Wait-Observed 'Sarah does not count as inside any more' { Get-SarahPlace } { param($p) $p.at -ne 'not read' -and !$p.marked } 10
}

function Restore-AirlockSave {
    Restore-ShipGame $airlockSave
    $script:ship = Get-ShipBay
    # What was read before the load does not count any more.
    $maps.ShipObserver.Write(48,[uint32]0)
    $maps.ShipObserver.Write(56,[uint32]::MaxValue)
    $maps.ShipObserver.Write(4,[int]14)
    $null = Wait-AirlockAtRest 'At rest after the load'
    Wait-SarahIsUnmarked
}

function Save-InAirlock([string]$What,[int]$AfterMs) {
    $null = Open-AirlockFromOutside
    Start-Sleep -Milliseconds $AfterMs
    $script:airlockSave = Save-ShipGame
    $null = Wait-AirlockAtRest "At rest after $What"
}

function Test-AirlockSaves([string]$Name) {
    Write-Host "$Name saving and loading"
    Stand-InBay
    # Each move of the ramp within 5 s of the last one once doubled the game's notes on it, until it stood still at the tenth.
    # The game has also ended at one of the first saves, always less than 0.8 s after the inside door began to open.
    $delays = 0,250,500,750,0,250,500,750,1000,1500,2000,2500
    foreach ($i in 0..11) { Save-InAirlock "save $i" $delays[$i] }
    Restore-AirlockSave
    for ($round=2; $round -le $Rounds; $round++) {
        foreach ($i in 0,1) { Save-InAirlock "save $i of round $round" (200*$i) }
        Restore-AirlockSave
    }
    $null = Open-AirlockFromOutside
    Restore-AirlockSave
    # It still works
    Test-AirlockBoarding "$Name-reloaded"
    Test-AirlockLeaving "$Name-reloaded"
}

# The mod may bring Sarah in once. If they walked back to the ramp, it would do so again and again.
function Test-SarahComesInOnce([int]$Mark,[string]$What) {
    $text = (Get-Content -Raw -LiteralPath (Join-Path $Run.logs "$modLog.log")).Substring($Mark)
    $times = [regex]::Matches($text,'0x00005986 comes off the ramp').Count
    Assert-Test ($times -eq 1) "${What}: Sarah is brought in once" @{ times=$times }
}

# Whoever stood still for the ramp may walk again.
function Test-SarahIsFree([int]$Mark,[string]$What) {
    $text = (Get-Content -Raw -LiteralPath (Join-Path $Run.logs "$modLog.log")).Substring($Mark)
    $held = [regex]::Matches($text,'0x00005986 stands still').Count
    $freed = [regex]::Matches($text,'0x00005986 may walk again').Count
    Assert-Test ($held -and $held -eq $freed) "${What}: Sarah stood still and may walk again" @{ held=$held; freed=$freed }
}

# Sarah runs up from the ground to the player, and the ramp starts to rise while they are on it.
function Test-SarahRunning([string]$Name) {
    Stand-InBay
    Wait-RampIsFree
    Set-ActorInBay '00005986' 20 -2.0
    $null = Wait-Observed 'Sarah runs up the ramp' { Get-SarahPlace } { param($p) $p.onRamp } 15
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-Airlock 'Ramp starts to rise' { param($s) $s.ramp -eq $bayClosing } 5
    $places = Watch-SarahOffRamp "$Name with Sarah running up the ramp"
    Test-SarahComesInOnce $mark "$Name with Sarah running up the ramp"
    $still = @($places[4..15] | ForEach-Object { $_.out })
    $moved = ($still | Measure-Object -Maximum).Maximum-($still | Measure-Object -Minimum).Minimum
    Assert-Test ($moved -lt 0.2) "${Name}: Sarah stands still while the ramp rises" @{ meters=$moved; out=$still }
    $null = Wait-Airlock 'Outside door opens' { param($s) $s.outside -in $bayOpening,$bayOpen } 8
    Test-SarahIsFree $mark "$Name with Sarah running up the ramp"
    Start-Sleep -Seconds 3
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockAtRest 'Doors shut and the ramp is down again'

    # A save while they stand still does not keep it.
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockLog $mark '0x00005986 stands still'
    $script:airlockSave = Save-ShipGame
    Test-SarahIsFree $mark "$Name saved while the ramp rises"
    Restore-AirlockSave
    $before = Get-SarahPlace
    $foot = 16
    Set-ShipPosition ($ship.x+$foot*[Math]::Sin($outward)) ($ship.y+$foot*[Math]::Cos($outward)) ($ship.z-2.0)
    $null = Wait-Observed 'Sarah walks after the load' { Get-SarahPlace } { param($p) $p.at -eq 'outside' -and $p.out -gt $before.out+2 } 20
}

# Where Sarah is for the next six seconds. They may step on the ramp, but not stay there.
function Watch-SarahOffRamp([string]$What) {
    $places = @(for ($i=0; $i -lt 24; $i++) { Get-SarahPlace; Start-Sleep -Milliseconds 250 })
    for ($i=0; $i -lt 24; $i+=4) { Write-Host "  Sarah $($places[$i] | ConvertTo-Json -Compress)" }
    $script:airlockChecks += @{ what=$What; places=$places }
    $stays = @(1..23 | Where-Object { $places[$_].onRamp -and $places[$_-1].onRamp }).Count
    Assert-Test ($stays -eq 0 -and !@($places | Where-Object at -ne 'outside')) "${What}: Sarah does not stay on the ramp" $places
    $places
}

# Somebody steps on the ramp once it is on its way up.
function Test-AirlockRampTaken([string]$Name) {
    Write-Host "$Name with a stranger on the ramp"
    $onRamp = 6.5
    Stand-InBay
    # They have to be close before they can be put on the ramp.
    Send-ShipCommand "$stranger.moveto player"
    Start-Sleep -Seconds 2
    Set-ActorInBay $stranger 16 -2.0
    Start-Sleep -Seconds 1
    Wait-RampIsFree
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-Airlock 'Ramp starts to rise' { param($s) $s.ramp -eq $bayClosing } 5
    Set-ActorInBay $stranger $onRamp 0.3
    $null = Wait-Airlock 'Ramp is down again for the stranger' { param($s) $s.ramp -eq $bayOpen } 3
    $null = Wait-Airlock 'Outside door opens without the airlock' { param($s) $s.outside -in $bayOpening,$bayOpen -and !$s.marked } 3
    $null = Wait-AirlockLog $mark "STEP action=5 .*takenBy=0x$stranger"
    Start-Sleep -Seconds 3
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockAtRest 'Doors shut after the stranger'

    # And while they are there from the start, on both ways
    Set-ActorInBay $stranger $onRamp 0.3
    $null = Wait-Observed 'the stranger is on the ramp' { $maps.ShipObserver.ReadUInt32(56) } { param($who) $who -eq [uint32]"0x$stranger" } 10
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockLog $mark "Not at door .*somebody is on the ramp \(0x$stranger\)"
    $seam = Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=BoardDoor .*atSeam=true crossAt=\(([-\d.]+),([-\d.]+),'
    Start-Sleep -Seconds 2
    Step-ThroughBay $seam 0.15
    $null = Wait-Airlock 'Aboard' { param($s) $s.aboard } 8
    Step-Onward ([double](Wait-AirlockLog $mark 'Bay CROSSED dir=BoardDoor .*heading=([-\d.]+)').Groups[1].Value) 2.0
    # Without the airlock the door only shuts by itself further away than there is room for.
    $null = Wait-Observed 'Sarah aboard' { Get-SarahPlace } { param($p) $p.at -eq 'indoors' } 20
    Send-ShipCommand "$($ship.inside).activate player"
    $null = Wait-AirlockAtRest 'Doors shut behind the player'
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.inside).activate player"
    $null = Wait-AirlockLog $mark "Not at door .*somebody is on the ramp \(0x$stranger\)"
    Start-Sleep -Seconds 3
    Send-ShipCommand "$($ship.inside).activate player"
    $null = Wait-AirlockAtRest 'Doors shut again'
    Set-ActorInBay $stranger $farAway
    Start-Sleep -Seconds 1
    Test-AirlockLeaving "$Name-after-stranger"
}

# Somebody who follows the player stands on the ramp while the player is at the door.
function Test-AirlockCompanion([string]$Name) {
    Write-Host "$Name with Sarah"
    Send-ShipCommand 'cqf 002A567C SetRoleActive 00005986 0'
    Start-Sleep -Seconds 2

    $foot = 12.5
    Set-ShipPosition ($ship.x+$foot*[Math]::Sin($outward)) ($ship.y+$foot*[Math]::Cos($outward)) ($ship.z-2.0)
    Send-ShipCommand '00005986.moveto player'
    Start-Sleep -Seconds 6
    Stand-InBay
    Start-Sleep -Seconds 8
    # Once to change one's mind, with both of them in the bay
    $null = Open-AirlockFromOutside
    $null = Wait-Observed 'Sarah counts as inside' { Get-SarahPlace } { param($p) $p.marked } 15
    Start-Sleep -Seconds 3  # the mod keeps the door open while it still swings
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-Airlock 'Outside door shuts' { param($s) $s.outside -eq $bayClosed } 8
    Assert-Test (!(Get-SarahPlace).marked) "${Name}: Sarah does not count as inside when the ramp comes down" (Get-SarahPlace)
    $null = Wait-AirlockAtRest 'Doors shut and the ramp is down again'

    # Sarah steps on the ramp once it is on its way up.
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $answer = Wait-AirlockLog $mark '\[Airlock\] (START|Not at door)[^\r\n]*'
    Assert-Test ($answer.Groups[1].Value -eq 'START') "${Name}: the airlock works with a companion" $answer.Value
    $null = Wait-Airlock 'Ramp starts to rise' { param($s) $s.ramp -eq $bayClosing } 5
    Set-ActorInBay '00005986' 6.5 0.3
    $null = Watch-SarahOffRamp "$Name with Sarah on the rising ramp"
    $null = Wait-AirlockLog $mark '0x00005986 comes off the ramp'
    $null = Wait-Airlock 'Ramp is up with Sarah in the bay' { param($s) $s.ramp -eq $bayClosed } 8
    $null = Wait-Observed 'Sarah counts as inside' { Get-SarahPlace } { param($p) $p.marked } 5
    Start-Sleep -Seconds 3
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockAtRest 'Doors shut and the ramp is down again'

    # Sarah already stands there at the press.
    Set-ActorInBay '00005986' 6.5 0.3
    $first = $maps.ShipObserver.ReadInt32(0)
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $answer = Wait-AirlockLog $mark '\[Airlock\] (START|Not at door)[^\r\n]*'
    Assert-Test ($answer.Groups[1].Value -eq 'START') "${Name}: the airlock works with a companion on the ramp" $answer.Value
    $places = Watch-SarahOffRamp "$Name with Sarah on the ramp"
    Test-SarahComesInOnce $mark "$Name with Sarah on the ramp"
    Assert-Test (!$places[0].marked -and $places[-1].marked) "${Name}: Sarah counts as inside once the ramp is up" $places
    Set-AirlockHeading ($outward*180/[Math]::PI+90)
    Start-Sleep -Milliseconds 700
    $null = Save-Capture "$Name-companion"
    Set-AirlockHeading ($outward*180/[Math]::PI+180)
    Step-ThroughBay (Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=BoardDoor .*atSeam=true crossAt=\(([-\d.]+),([-\d.]+),') 0.15
    $null = Wait-Airlock 'Aboard' { param($s) $s.aboard } 8
    $script:aboardHeading = [double](Wait-AirlockLog $mark 'Bay CROSSED dir=BoardDoor .*heading=([-\d.]+)').Groups[1].Value
    Step-Onward $aboardHeading 2.0
    $null = Wait-Observed 'Sarah aboard' { Get-SarahPlace } { param($p) $p.at -eq 'indoors' } 20
    Wait-SarahIsUnmarked
    $null = Wait-AirlockAtRest 'Doors shut and the ramp is down again'
    Test-AirlockFrames "$Name-with-Sarah boarding" $first -Marked
    $mark = Get-AirlockLogMark
    Test-AirlockLeaving "$Name-with-Sarah"
    $came = Wait-AirlockLog $mark "$logTime.*\[Companions\] Coming in "
    $down = Wait-AirlockLog $mark "$logTime.*\[Airlock\] STEP action=4 "
    $wait = ([TimeSpan]$down.Groups[1].Value-[TimeSpan]$came.Groups[1].Value).TotalSeconds
    Write-Host "  The ramp starts to come down $wait s after Sarah is out"
    Assert-Test ($wait -ge 0) "${Name}: the ramp stays up until Sarah is out of the ship" @{ came=$came.Value; ramp=$down.Value }
}

function Test-SafeAir([string]$Name) {
    Write-Host "$Name in safe air"
    Stand-InBay
    Set-Air $true
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=BoardDoor'
    $null = Wait-Airlock 'The door opens and the ramp stays down' { param($s) $s.outside -eq $bayOpen -and $s.ramp -eq $bayOpen } 8
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockAtRest 'Doors shut'
    Set-Air $false
}

function Invoke-AirlockRoute {
    $courses = Get-Content -Raw -LiteralPath "$PSScriptRoot\BayCourses.json" | ConvertFrom-Json -AsHashtable
    $course = $courses[$ShipList.ToUpperInvariant()]
    if (!$course) { throw "No walk-in bay for ship list $ShipList." }
    $name = $course.name
    $script:airlockChecks = @()
    $script:airlockFailures = @()
    $script:airlockGame = Get-OwnedGame
    $null = $airlockGame.Handle  # without it there is no exit code later
    $suitLog = 'Suit Protocol'
    $hasSuit = $suitLog -in $others
    $logTime = '\[(\d\d:\d\d:\d\d\.\d+)\]'
    Start-Sleep -Seconds 5
    $start = (Get-GameState).cellFormId
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    try {
        Add-AirlockShip
        if ($hasSuit) { Add-AirlockSuit }
        Stand-InBay
        Set-Air $false
        Invoke-AirlockCase "$name both ways" {
            Test-AirlockBoarding $name
            Test-AirlockLeaving $name
        }
        Invoke-AirlockCase "$name second thoughts" { Test-AirlockSecondThoughts $name }
        Invoke-AirlockCase "$name companion" { Test-AirlockCompanion $name }
        Invoke-AirlockCase "$name running companion" { Test-SarahRunning $name }
        Invoke-AirlockCase "$name stranger" { Test-AirlockRampTaken $name }
        Invoke-AirlockCase "$name saves" { Test-AirlockSaves $name }
        Invoke-AirlockCase "$name safe air" { Test-SafeAir $name }
    } finally {
        $Run.bench.airlock = $script:airlockChecks
        # The game gets its rule back before it quits.
        $maps.ShipObserver.Write(4,[int]13)
        Start-Sleep -Milliseconds 500
    }
    if ($airlockFailures.Count) { throw "[failed] $($airlockFailures -join ' | ')" }
}
