function Send-ShipCommand([string]$Text) {
    Add-Evidence 'command' $Text @{ qpc=[Diagnostics.Stopwatch]::GetTimestamp() }
    try {
        $null = Invoke-ConsoleCommand $Text
    } catch {
        # This specific preflight rejection happens before the command is sent.
        # Never replay a command after a dispatch timeout or an unknown error.
        if ($Route -ne 'Takeoff' -or !$_.Exception.Message.StartsWith('[blocked] Console dispatch needs fresh loaded gameplay')) { throw }
        $null = Wait-FlightGameplay -TimeoutSeconds 30
        $null = Invoke-ConsoleCommand $Text
    }
}

function Wait-ShipCell([long]$Cell, [switch]$Outside) {
    Wait-Observed "Cell $Cell (outside=$Outside)" { Get-GameState } {
        param($s)
        $s.loaded -and !$s.snapshotStale -and $s.cellFormId -and (($s.cellFormId -eq $Cell) -xor $Outside.IsPresent)
    } 60
}

# Saves from the game's main update, as quicksaves and autosaves do. The console's save command saves from a background worker
# while actors still update, because the console menu is not there to pause the game. That can hang or crash it.
function Save-ShipGame {
    $before = @((Get-ChildItem -LiteralPath $SaveRoot -Filter '*.sfs' -File).BaseName)
    Send-ShipCommand 'cgf "Game.RequestSave"'
    Wait-Observed 'the save file' {
        (Get-ChildItem -LiteralPath $SaveRoot -Filter '*.sfs' -File).BaseName | Where-Object { $_ -notin $before } | Select-Object -First 1
    } { param($new) [bool]$new } 5
}

function Restore-ShipGame([string]$Save) {
    $maps.ShipObserver.Write(4,[int]0)
    Send-ShipCommand "load $Save"
    $null = Wait-Observed 'the load to start' { Get-GameState } { param($s) !$s.loaded -or $s.snapshotStale } 20
    $null = Wait-Observed 'the world after the load' { Get-GameState } { param($s) $s.loaded -and !$s.snapshotStale } 90
    Start-Sleep -Seconds 6
}

function Get-ShipBay {
    $view = $maps.ShipObserver
    $null = Wait-Observed 'Active home ship and paired bay doors' {
        $request = $view.ReadInt32(4)
        if ($request -eq -2) { throw 'Observer could not complete the bay scan.' }
        if ($request -in 0,-1) { $view.Write(4,[int]1) }
        $request
    } { param($status) $status -eq 3 } 25
    $ship = @{
        id='{0:X8}' -f $view.ReadUInt32(8)
        doorBase='{0:X8}' -f $view.ReadUInt32(12)
        outside='{0:X8}' -f $view.ReadUInt32(16)
        inside='{0:X8}' -f $view.ReadUInt32(20)
        cell=[long]$view.ReadUInt32(24)
        x=$view.ReadSingle(28); y=$view.ReadSingle(32); z=$view.ReadSingle(36); yaw=$view.ReadSingle(40)
        base='{0:X8}' -f $view.ReadUInt32(44)
    }
    Add-Evidence 'bay' 'Generated ship' $ship
    Write-Host ($ship | ConvertTo-Json -Compress)
    $ship
}

function Set-ShipPosition([double]$X,[double]$Y,[double]$Z) {
    foreach ($axis in 'x','y','z') {
        $value = (Get-Variable -Name $axis -ValueOnly).ToString('F3',[Globalization.CultureInfo]::InvariantCulture)
        Send-ShipCommand "player.setpos $axis $value"
    }
    $null = Wait-Observed 'Player near requested coordinates' { Get-GameState } {
        param($s)
        !$s.snapshotStale -and $s.loaded -and [Math]::Abs($s.position.x-$X) -lt 2 -and [Math]::Abs($s.position.y-$Y) -lt 2
    }
}

function Get-ShipMarker {
    $state = Get-GameState
    if (!$state.loaded -or $state.snapshotStale -or 'MessageBoxMenu' -in $state.menus -or 'PauseMenu' -in $state.menus) {
        Add-Evidence 'blocked' 'Gameplay interrupted' $state
        throw 'Missing live gameplay'
    }
    $game = Get-OwnedGame
    @{
        cell=$state.cellFormId; position=$state.position; tick=$state.tickCount
        cpuMs=$game.TotalProcessorTime.TotalMilliseconds; privateBytes=$game.PrivateMemorySize64
        workingSet=$game.WorkingSet64; qpc=[Diagnostics.Stopwatch]::GetTimestamp()
    }
}

function Wait-ShipLog([string]$Pattern,[int]$Occurrence = 1) {
    $name = if ($Mode -eq 'Profile') { 'ShipProfile' } else { $modLog }
    $path = Join-Path $Run.logs "$name.log"
    $line = Wait-Observed "Ship event $Pattern" {
        if (!(Test-Path -LiteralPath $path) -or (Get-Item $path).LastWriteTimeUtc -lt [DateTime]::Parse($Run.startedAt).ToUniversalTime()) { return }
        $found = @(Get-Content -LiteralPath $path | Where-Object { $_ -match $Pattern })
        if ($found.Count -ge $Occurrence) { $found[$Occurrence-1] }
    } { param($text) !!$text } 20
    [regex]::Match($line,$Pattern)
}

function Invoke-BayCrossing([int]$Round) {
    Measure-ShipWindow 'open' $Round { Send-ShipCommand "$($ship.outside).activate player" }
    if ($packaged) {
        # The shipping log omits OPEN_HOLD and CROSSED. Replay the seam and
        # interior heading measured on the stock ship, after checking its pose.
        $dx = -899.47 - $ship.x
        $dy = 1617.05 - $ship.y
        $angle = 3.14
    } else {
        $seam = Wait-ShipLog 'Bay OPEN_HOLD dir=BoardDoor .*atSeam=true crossAt=\(([-\d.]+),([-\d.]+),' $Round
        $dx = [double]$seam.Groups[1].Value - $ship.x
        $dy = [double]$seam.Groups[2].Value - $ship.y
    }
    Measure-ShipWindow 'hold' $Round
    # Step over the plane on the dominant axis in a single command. A second
    # position command could land in the destination's coordinate system.
    if ([Math]::Max([Math]::Abs($dx),[Math]::Abs($dy)) -lt .1) { throw 'Cannot resolve seam direction.' }
    $axis = if ([Math]::Abs($dx) -gt [Math]::Abs($dy)) { 'x' } else { 'y' }
    $target = if ($axis -eq 'x') { $ship.x+$dx+.15*[Math]::Sign($dx) } else { $ship.y+$dy+.15*[Math]::Sign($dy) }
    $yaw = [Math]::Atan2($dx,$dy)*180/[Math]::PI
    Send-ShipCommand ('player.setangle z ' + $yaw.ToString('F3',[Globalization.CultureInfo]::InvariantCulture))
    Measure-ShipWindow 'board' $Round {
        Send-ShipCommand ('player.setpos ' + $axis + ' ' + $target.ToString('F3',[Globalization.CultureInfo]::InvariantCulture))
        $null = Wait-ShipCell $ship.cell
    }
    if (!$packaged) {
        $cross = Wait-ShipLog 'Bay CROSSED dir=BoardDoor .*heading=([-\d.]+)' $Round
        $angle = [double]$cross.Groups[1].Value
    }
    Measure-ShipWindow 'arrival' $Round
    $axis = if ([Math]::Abs([Math]::Sin($angle)) -gt .7) { 'x' } else { 'y' }
    $direction = if ($axis -eq 'x') { [Math]::Sin($angle) } else { [Math]::Cos($angle) }
    $back = (Get-GameState).position[$axis] - .65*[Math]::Sign($direction)
    Measure-ShipWindow 'exit' $Round {
        Send-ShipCommand ('player.setpos ' + $axis + ' ' + $back.ToString('F3',[Globalization.CultureInfo]::InvariantCulture))
        $null = Wait-ShipCell $ship.cell -Outside
    }
    if (!$packaged) { $null = Wait-ShipLog 'Bay CROSSED dir=ExitDoor' $Round }
    Measure-ShipWindow 'depart' $Round $leave
}

function Invoke-DockedCrossings {
    $outside = (Get-GameState).cellFormId
    Send-ShipCommand 'cgf "Game.FastTravel" 00012894'
    Start-Sleep -Seconds 5
    $null = Wait-ShipCell $outside -Outside
    Send-ShipCommand "$($ship.id).InstantDock 00012894"
    Start-Sleep -Seconds 4
    Send-ShipCommand "player.moveto $($ship.id)"
    $null = Wait-ShipCell $ship.cell
    # The Eye loads when the player goes in. Builds up to 0.2.0 loaded it ahead.
    $partner = Wait-ShipLog 'PREMOUNT_(?:SKIP reason=SceneWaitsInside|OK) kind=DockedBoardPartner ship=0x00012894 .*?door=0x([0-9A-F]+)'
    $door = $partner.Groups[1].Value
    Send-ShipCommand "player.moveto $door"
    Start-Sleep -Seconds 8
    Measure-ShipWindow 'docked' 0
    for ($i=1; $i -le $Rounds; $i++) {
        Measure-ShipWindow 'station' $i {
            Send-ShipCommand "$door.activate player 1"
            $null = Wait-ShipCell 0x1285B
        }
        $back = (Wait-ShipLog 'PREMOUNT_OK kind=DockedReturnHome .*door=0x([0-9A-F]+)' $i).Groups[1].Value
        Measure-ShipWindow 'return' $i {
            Send-ShipCommand "$back.activate player 1"
            $null = Wait-ShipCell $ship.cell
        }
    }
}

# HangSeconds is how long the player stays still on the ladder before the first key.
function Invoke-ShipClimb([bool]$Up,[int]$Round,[int]$HangSeconds = 0) {
    if (!$Interactive -or $Route -ne 'Ladder') { throw 'Ladder input was not selected.' }
    $door = if ($Up) { $ship.outside } else { $ship.inside }
    $direction = if ($Up) { 'up' } else { 'down' }
    $key = if ($Up) { 0x57 } else { 0x53 }
    $side = if ($Up) { 'inside' } else { 'outside' }
    $log = Join-Path $Run.logs "$(if ($Mode -eq 'Profile') { 'ShipProfile' } else { $modLog }).log"
    $number = 2*$Round - [int]$Up
    $path = [Collections.Generic.List[object]]::new()
    $timer = [Diagnostics.Stopwatch]::new()
    # Where the player is from the foot of the ladder. False once the climb has ended.
    $follow = {
        $state = Get-GameState
        if (!$state.loaded -or $state.snapshotStale -or !$state.foreground -or
            $state.foregroundPid -ne $Run.bench.session -or $state.pid -ne $Run.bench.session -or
            'PauseMenu' -in $state.menus -or 'MessageBoxMenu' -in $state.menus) {
            throw 'Ladder input stopped. The owned gameplay window is no longer ready.'
        }
        $path.Add(@{ s=[Math]::Round($timer.Elapsed.TotalSeconds,2); up=[Math]::Round($state.position.z-$ship.z,2)
            aside=[Math]::Round([Math]::Sqrt([Math]::Pow($state.position.x-$ship.x,2)+[Math]::Pow($state.position.y-$ship.y,2)),2) })
        @(Select-String -LiteralPath $log -SimpleMatch '[Ladder] Climb ended').Count -lt $number
    }
    Send-ShipCommand "$door.activate player 1"
    $null = Wait-ShipLog "\[Ladder\] Climbing $direction at hatch" $Round
    $timer.Start()
    $isClimbing = & $follow
    while ($isClimbing -and $timer.Elapsed.TotalSeconds -lt $HangSeconds) {
        Start-Sleep -Milliseconds 250
        $isClimbing = & $follow
    }
    $null = Save-Capture "climb-$direction-$Round"
    for ($hold=0; $isClimbing -and $hold -lt 16; $hold++) {
        Send-Key $key 700
        $isClimbing = & $follow
    }
    Add-Evidence 'climb' $direction @{ round=$Round; hang=$HangSeconds; keys=$hold; ended=!$isClimbing; path=$path }
    if ($isClimbing) {
        $null = Save-Capture "stuck-$direction-$Round"
        throw "[failed] Stuck on the ladder going $direction in round $Round, $($path[-1].up) m up"
    }
    $ended = Wait-ShipLog '\[Ladder\] Climb ended after ([\d.]+) s, steppedOff=\w+ up=([-\d.]+)' $number
    Write-Host "Round $Round $direction took $($ended.Groups[1].Value) s with $hold keys"
    if ($Up -and [double]$ended.Groups[2].Value -lt 3) {
        $null = Save-Capture "left-behind-$Round"
        throw "[failed] The climb of round $Round ended $($ended.Groups[2].Value) m up, outside the ship"
    }
    $null = Wait-ShipLog "\[Ladder\] Hatch CROSSED to=$side" $Round
    $null = Wait-ShipCell $ship.cell -Outside:(!$Up)
}

function Get-ShipGpuSample {
    # Sample outside the timed window. Windows exposes cumulative 100 ns
    # running time for each engine and PID, even in a background session.
    $prefix = "pid_$($Run.bench.session)_*"
    $times = @{}
    $engines = [Diagnostics.PerformanceCounterCategory]::new('GPU Engine').ReadCategory()
    foreach ($item in $engines['Running Time'].Values) {
        if ($item.InstanceName -like "$($prefix)engtype_3D") { $times[$item.InstanceName] = $item.RawValue }
    }
    $stamp = [Diagnostics.Stopwatch]::GetTimestamp()
    $memory = [Diagnostics.PerformanceCounterCategory]::new('GPU Process Memory').ReadCategory()
    $bytes = 0L
    foreach ($item in $memory['Dedicated Usage'].Values) {
        if ($item.InstanceName -like $prefix) { $bytes += $item.RawValue }
    }
    @{ qpc=$stamp; engines=$times; dedicatedBytes=$bytes }
}

function Wait-BayState([int]$Code) {
    $null = Wait-Observed "Bay state $Code" { $maps.ShipObserver.ReadInt32(48) } {
        param($observed) $observed -eq $Code
    } 20
}

function Get-BayOutwardYaw {
    # Positive thin axis faces the landing bay on these two exterior doors.
    switch ($ship.doorBase) {
        '0016C025' { $ship.yaw + [Math]::PI/2 }
        '001721E1' { $ship.yaw }
        '00144F86' { $ship.yaw }  # the observer gives the way to the ramp here
        default { throw 'Expected a Stroud or Taiyo walk-in bay or a ladder bay.' }
    }
}

function Invoke-BayResidency {
    # Hold the loaded window independently of the normal walking prediction.
    $maps.ShipProfile.Write(4,[int]2)
    $angle = Get-BayOutwardYaw
    Set-ShipPosition ($ship.x+2*[Math]::Sin($angle)) ($ship.y+2*[Math]::Cos($angle)) ($ship.z+0.2)
    Start-Sleep -Seconds 4
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Start-Sleep -Seconds 1
    Send-ShipCommand 'player.setangle x 0'
    $yaw = ($angle*180/[Math]::PI + 180) % 360
    Send-ShipCommand ('player.setangle z ' + $yaw.ToString('F3',[Globalization.CultureInfo]::InvariantCulture))
    Start-Sleep -Seconds 5
    $maps.ShipObserver.Write(4,[int]10)
    Wait-BayState 2
    $states = @{ openBay=1; closed=2; detached=3 }
    $order = if ($ClosedOnly) { 'closed','detached' } else { 'openBay','closed','detached' }
    for ($i=1; $i -le $Rounds; $i++) {
        # Rotate the first state, then repeat the rotations in reverse.
        $direction = if ($i -le $order.Count) { 1 } else { -1 }
        for ($j=0; $j -lt $order.Count; $j++) {
            $name = $order[($i-1 + $direction*$j) % $order.Count]
            $code = $states[$name]
            $current = $maps.ShipObserver.ReadInt32(48)
            if ($current -notin 1,2,3) { throw 'Bay or camera became unstable.' }
            if ($current -ne $code) {
                # Change one variable at a time, always through closed + loaded.
                if ($current -eq 1) { Send-ShipCommand "$($ship.outside).activate player" }
                if ($current -eq 3) { $maps.ShipProfile.Write(4,[int]2) }
                Wait-BayState 2
                if ($code -eq 1) { Send-ShipCommand "$($ship.outside).activate player" }
                if ($code -eq 3) { $maps.ShipProfile.Write(4,[int]1) }
                Wait-BayState $code
            }
            Start-Sleep -Seconds 3
            if ($i -eq 1) {
                $null = Save-Capture $name
                Start-Sleep -Seconds 1
            }
            $null = Invoke-Input 'status'
            $gpuBefore = Get-ShipGpuSample
            Measure-ShipWindow $name $i
            $gpuAfter = Get-ShipGpuSample
            Add-Evidence 'gpu' $name @{round=$i; before=$gpuBefore; after=$gpuAfter}
            $null = Invoke-Input 'status'
        }
    }
}

function Measure-ShipWindow([string]$Name,[int]$Round,[scriptblock]$Action = {}) {
    Write-Host "Measuring $Name $Round"
    $before = Get-ShipMarker
    Add-Evidence 'start' $Name @{ round=$Round; before=$before }
    & $Action
    Start-Sleep -Seconds $(if ($Name -in 'board','exit','approach','depart','open','station','return') { 4 } else { $Seconds })
    $after = Get-ShipMarker
    Add-Evidence 'window' $Name @{ round=$Round; before=$before; after=$after }
    if ($after.tick -le $before.tick) { throw 'No game thread progress.' }
}

function Get-CoursePoint {
    $bits = $maps.ShipObserver.ReadUInt32(48)
    if (!$bits) { throw 'Lost course observations.' }
    @{ forward=(($bits -shr 18)-8192.0)/100; side=((($bits -shr 4) -band 16383)-8192.0)/100
       state=($bits -band 15); qpc=[Diagnostics.Stopwatch]::GetTimestamp() }
}

function Set-CourseHeading([double]$Turn) {
    $yaw = ($outwardYaw*180/[Math]::PI + $Turn + 360) % 360
    Send-ShipCommand ('player.setangle z ' + $yaw.ToString('F3',[Globalization.CultureInfo]::InvariantCulture))
    Start-Sleep -Milliseconds 350
}

function Set-CourseStart([double]$Forward,[double]$Side) {
    $sn = [Math]::Sin($outwardYaw)
    $cs = [Math]::Cos($outwardYaw)
    Set-ShipPosition ($ship.x+$Forward*$sn+$Side*$cs) ($ship.y+$Forward*$cs-$Side*$sn) ($pad.z+0.3)
    Start-Sleep -Seconds 4
    $point = Get-CoursePoint
    if ([Math]::Abs($point.forward-$Forward) -gt 1 -or [Math]::Abs($point.side-$Side) -gt 1 -or $point.state -ne 3) {
        throw "Missing detached starting point: $($point | ConvertTo-Json -Compress)"
    }
}

function Invoke-CourseAutoMove([bool]$Board,[bool]$Used,[string]$Axis,[double]$Goal,[int]$Sign) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $limit = if ($board) { 7 } else { 15 }
    $maps.ShipObserver.Write(4,[int]12)
    try {
        do {
            Start-Sleep -Milliseconds 12
            $point = Get-CoursePoint
            if ($point.state -eq 7) { break }
            if (!$board -and ($Goal-$point[$Axis])*$sign -lt 0.35) { break }
            if ($board -and !$used -and $point.forward -le 4.0) {
                $used = $true
                Send-ShipCommand "$($ship.outside).activate player"
            }
        } while ($timer.Elapsed.TotalSeconds -lt $limit)
    } finally {
        $maps.ShipObserver.Write(4,[int]11)
    }
    return $used
}

function Invoke-CourseLeg([string]$Name,[double]$Turn,[string]$Axis,[double]$Goal) {
    Set-CourseHeading $Turn
    if ($Interactive) {
        $status = Invoke-Input 'status'
        $state = Get-GameState
        if (!$script:AllowInteractive -or !$status.foreground -or $status.pid -ne $Run.bench.session -or
            !$state.foreground -or !$state.loaded -or $state.snapshotStale -or 'PauseMenu' -in $state.menus -or
            'MessageBoxMenu' -in $state.menus) { throw 'Missing foreground gameplay.' }
        $keys = [MarathonInput]::new($status.pid,$status.startFiletime,$status.hwnd)
    }
    $point = Get-CoursePoint
    $sign = [Math]::Sign($Goal-$point[$Axis])
    $board = $Name -in 'board','recovery'
    Write-Host "Starting $Name $($point.forward) $($point.side)"
    Add-Evidence 'course-start' $Name $point
    if ($Interactive) {
        $press = $keys.Run($maps.ShipObserver,$Name,($Axis -eq 'side'),$Goal,$sign)
        Add-Evidence 'course-input' $Name @{pid=$status.pid; forward=$press[0]; sprint=$press[1]; use=$press[2]; released=$press[3]}
        $used = $Name -eq 'recovery' -or $press[2] -gt 0
    } else {
        $used = Invoke-CourseAutoMove $board ($Name -eq 'recovery') $Axis $Goal $sign
    }
    Start-Sleep -Milliseconds 700
    $point = Get-CoursePoint
    Add-Evidence 'course-end' $Name $point
    Write-Host "Finished $Name $($point.forward) $($point.side) state $($point.state)"
    if ($board) {
        if ($Name -eq 'board' -and $used -and $point.state -eq 9) {
            # Keep the failed straight approach. Separately measure crossing once the leaf is clear.
            $null = Save-Capture 'caught'
            Set-ShipPosition ($ship.x+4*[Math]::Sin($outwardYaw)) ($ship.y+4*[Math]::Cos($outwardYaw)) ($ship.z+0.25)
            Start-Sleep -Seconds 2
            Invoke-CourseLeg recovery 180 forward 0
            return
        }
        if (!$used -or $point.state -ne 7) { throw 'Did not enter the cabin.' }
        $null = Wait-ShipCell $ship.cell
    } elseif ([Math]::Abs($point[$Axis]-$Goal) -gt 2) {
        throw "Did not reach $Name waypoint."
    }
}

function Invoke-MarathonCourse {
    if ($ship.base -notin $bayCourse.bases -or $ship.doorBase -ne $bayCourse.door) { throw 'Wrong ship or bay.' }
    $outwardYaw = Get-BayOutwardYaw
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Send-ShipCommand 'player.setangle x 0'
    $maps.ShipObserver.Write(4,[int]11)
    $control = $Mode -eq 'Control'
    if ($control) { Set-CourseStart 16 0 } else { Set-CourseStart 10 (-$bayCourse.left) }
    # Ship setup can outlast the foreground granted at load. Focus only before the first key.
    if ($Interactive -and !(Get-GameState).foreground) {
        $null = Invoke-Input 'focus'
        $null = Wait-Observed 'foreground before course' { Get-GameState } {
            param($s) $s.loaded -and !$s.snapshotStale -and $s.foreground
        } 10
    }
    if ($control) {
        # Stop at the activation distance. An ordinary load door has no walk-through crossing to measure.
        Invoke-CourseLeg ramp 180 forward 2.2
        $null = Save-Capture 'ramp'
        return
    }
    $lapError = $null
    try {
        Invoke-CourseLeg front 90 side $bayCourse.right
        Invoke-CourseLeg starboard 180 forward (-$bayCourse.back)
        Invoke-CourseLeg stern -90 side (-$bayCourse.left)
        Invoke-CourseLeg port 0 forward 10
    } catch {
        $lapError = $_.Exception.Message
        Write-Warning $lapError
        $null = Save-Capture 'lap-blocked'
    }
    if (!$Interactive) { Send-ShipCommand 'player.forceav speedmult 165' }
    Set-CourseStart 16 0
    Invoke-CourseLeg board 180 forward 0
    $null = Save-Capture 'aboard'
    if ($lapError) { throw $lapError }
}

function Invoke-ShipRoute {
    Start-Sleep -Seconds 5
    Measure-ShipWindow 'idle' 0
    $start = (Get-GameState).cellFormId
    Send-ShipCommand 'player.moveto 00023604'
    $pad = (Wait-ShipCell $start -Outside).position
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $($Run.bench.shipList)"
    Start-Sleep -Seconds 5
    $ship = Get-ShipBay
    $Run.bench.ship = $ship
    if ($Route -eq 'Marathon') {
        Invoke-MarathonCourse
        return
    }
    if ($Route -eq 'Residency') {
        Invoke-BayResidency
        return
    }
    $expected = if ($Route -eq 'Bay') { '001721E1' } else { '00144F86' }
    if ($ship.doorBase -ne $expected) { throw 'Wrong bay type.' }

    $leave = { Set-ShipPosition ($pad.x+74.9) ($pad.y-92.4) ($pad.z+0.2) }
    $approach = { Set-ShipPosition $ship.x $ship.y $ship.z }
    if ($Route -eq 'Dock') {
        & $approach
        Start-Sleep -Seconds 8
        Invoke-DockedCrossings
        return
    }
    & $leave
    Start-Sleep -Seconds 6
    Measure-ShipWindow 'far' 0
    Measure-ShipWindow 'approach' 0 $approach
    Measure-ShipWindow 'near' 0
    Measure-ShipWindow 'depart' 0 $leave
    if ($Route -eq 'Bay') {
        if ($packaged -and ($ship.base -ne '000F2C63' -or [Math]::Abs($ship.x + 898.874) -gt .01 -or
            [Math]::Abs($ship.y - 1617.048) -gt .01 -or [Math]::Abs($ship.z + 159.184) -gt .01 -or
            [Math]::Abs($ship.yaw - 1.5792) -gt .001)) { throw 'Unexpected stock bay placement.' }
        for ($i=1; $i -le $Rounds; $i++) {
            Measure-ShipWindow 'approach' $i $approach
            Start-Sleep -Seconds 4
            Invoke-BayCrossing $i
        }
        return
    }
    Measure-ShipWindow 'approach' 1 $approach
    Start-Sleep -Seconds 4
    if ($Route -eq 'Ladder') {
        for ($i=1; $i -le $Rounds; $i++) {
            if ($With) {
                # Third and first person take turns. After one round of each, the player hangs on the ladder for a while first.
                Send-ShipCommand "cgf `"Game.Force$(if ($i % 2) { 'Third' } else { 'First' })Person`""
                Start-Sleep -Seconds 1
            }
            Measure-ShipWindow 'board' $i { Invoke-ShipClimb $true $i $(if ($With -and $i -gt 2) { 12 } else { 0 }) }
            if ($i -eq 1) { Measure-ShipWindow 'interior' 0 }
            Measure-ShipWindow 'exit' $i { Invoke-ShipClimb $false $i }
        }
        Measure-ShipWindow 'depart' 1 $leave
        return
    }
    for ($i=1; $i -le $Rounds; $i++) {
        Measure-ShipWindow 'board' $i {
            Send-ShipCommand "$($ship.outside).activate player 1"
            $null = Wait-ShipCell $ship.cell
        }
        if ($i -eq 1) { Measure-ShipWindow 'interior' 0 }
        Measure-ShipWindow 'exit' $i {
            Send-ShipCommand "$($ship.inside).activate player 1"
            $null = Wait-ShipCell $ship.cell -Outside
        }
        if ($i -lt $Rounds) { & $approach; Start-Sleep -Seconds 4 }
    }
}
