function Read-DockLine([string]$Pattern) {
    $row = Get-Content -LiteralPath $observerLog -Tail 120 | Where-Object { $_ -match "\[Dock\] $Pattern" } | Select-Object -Last 1
    if (!$row) { return }
    $data = @{}
    foreach ($match in [regex]::Matches($row, '\b(\w+)=(\S+)')) { $data[$match.Groups[1].Value] = $match.Groups[2].Value }
    $data
}

function Enter-DockedShip {
    $start = (Get-GameState).cellFormId
    Send-ShipCommand 'player.moveto 00023604'
    $pad = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    Send-ShipCommand 'cqf 002C0FD8 SetHomeShip 00055FC1'
    Start-Sleep -Seconds 7
    $landed = Wait-Observed 'Landed ship' { Read-DockLine 'home=' } {
        param($row) $row -and $row.landed -eq 'true' -and $row.home3D -eq 'true'
    } 24
    $shipId = $landed.home
    if ('MessageBoxMenu' -in (Get-GameState).menus) {
        $null = $walkEvent.Set()
        $null = Wait-Observed 'Dismiss new ship notice' { Get-GameState } { param($s) 'MessageBoxMenu' -notin $s.menus } 7
    }
    Send-ShipCommand 'cgf "Game.FastTravel" 00012894'
    Start-Sleep -Seconds 5
    $null = Wait-Observed "Cell $($pad.cellFormId) (outside=True)" { Get-GameState } {
        param($s)
        $s.loaded -and !$s.snapshotStale -and $s.cellFormId -and $s.cellFormId -ne $pad.cellFormId
    } 180
    Send-ShipCommand "$shipId.InstantDock 00012894"
    Start-Sleep -Seconds 4
    Send-ShipCommand "player.moveto $shipId"
    $aboard = Wait-Observed 'In the home ship docked at The Eye' { Read-DockLine 'home=' } {
        param($row)
        $row -and $row.home -eq $shipId -and $row.owner -eq $shipId -and $row.partner -eq '00012894' -and
            $row.inSpace -eq 'true' -and $row.docked -eq 'true' -and $row.landed -eq 'false'
    } 45
    $shipPort = Wait-Observed 'Linked boarding door' { Read-DockLine "port=$($aboard.cell)" } { param($row) !!$row } 12
    $eyePort = Read-DockLine 'port=0001285B'
    if (!$eyePort) { throw 'Missing Eye port.' }
    $Run.berth = @{ home=$shipId; ship=$shipPort; station=$eyePort; orbit=$aboard.galaxy }
    Write-Host ($Run.berth | ConvertTo-Json -Compress)
    Start-Sleep -Seconds 3
}

function Test-DockState([string]$Side, [long]$After = 0) {
    $owner = @{ A=$Run.berth.home; B='00012894'; Room='00000000' }[$Side]
    $row = Wait-Observed "Observe vessel in $Side" { Read-DockLine 'home=' } {
        param($r) $r -and $r.cell -eq $cells[$Side] -and [long]$r.tick -gt $After
    } 6
    $Run.dockStates += $row
    Assert-Test ($row.owner -eq $owner -and $row.home -eq $Run.berth.home -and
        $row.partner -eq '00012894' -and $row.docked -eq 'true' -and $row.inSpace -eq 'true' -and
        $row.landed -eq 'false' -and $row.galaxy -eq $Run.berth.orbit -and
        $row.linkA -eq $Run.berth.station.ref -and $row.linkB -eq $Run.berth.ship.ref) "Dock and stock doors remain linked in $Side" $row
    if ($Side -ne 'Room') {
        Assert-Test ($row.attached -eq 'true' -and $row.space -eq 'true' -and
            $row.home3D -eq 'true' -and $row.station3D -eq 'true' -and
            $row.parent -eq $Run.control[$Side].parent -and $row.stationParent -eq $Run.control[$Side].stationParent
        ) "Both exteriors are loaded and vessel parents match direct travel in $Side" $row
    }
}

function Mount-Dock {
    $port = $Run.berth.ship
    $angle = [double]$port.yaw + [Math]::PI / 2
    Send-ShipCommand 'cgf "Game.ForceThirdPerson"'
    Start-Sleep -Seconds 1
    Send-ShipCommand "player.setangle z $($angle * 180 / [Math]::PI)"
    Send-ShipCommand 'player.setangle x 0'
    Set-ShipPosition ([double]$port.x - 6.3*[Math]::Sin($angle)) ([double]$port.y - 6.3*[Math]::Cos($angle)) ([double]$port.z + .1)
    Start-Sleep -Seconds 2
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Start-Sleep -Seconds 2
    Send-ShipCommand "player.setangle z $($angle * 180 / [Math]::PI)"
    Start-Sleep -Milliseconds 500
    Save-RoomState 'stock-ship'
    $null = $walkEvent.Set()
    $null = Wait-Observed 'Mounted in the live ship' { Read-DockLine "mounted=$($port.port)" } { param($r) !!$r } 10
    $Run.kits = @{A=Read-DockLine "mounted=$($port.port)"; B=Read-DockLine 'mounted=0001285B'}
    Start-Sleep -Seconds 2
}

function Measure-StockDock {
    $Run.control = @{}
    Send-ShipCommand "player.moveto $($Run.berth.ship.ref)"
    Send-ShipCommand 'cgf "Game.ForceThirdPerson"'
    Start-Sleep -Seconds 4
    foreach ($side in 'B','A') {
        $door = if ($side -eq 'B') { $Run.berth.ship.ref } else { $Run.berth.station.ref }
        $owner = if ($side -eq 'B') { '00012894' } else { $Run.berth.home }
        Send-ShipCommand "$door.activate player 1"
        $null = Wait-ShipCell ([Convert]::ToUInt32($cells[$side],16))
        $row = Wait-Observed "Stock dock in $side" { Read-DockLine 'home=' } {
            param($r) $r -and $r.cell -eq $cells[$side] -and $r.owner -eq $owner -and $r.docked -eq 'true' -and
                $r.partner -eq '00012894' -and $r.attached -eq 'true' -and $r.space -eq 'true'
        } 12
        $Run.control[$side] = $row
        Write-Host "Control $side $($row.parent) $($row.stationParent)"
        Start-Sleep -Seconds 2
        Save-RoomState "control-$side"
    }
}

function Invoke-DockedRoom {
    Enter-DockedShip
    $before = Read-Room
    $prefix = $before.A.id.Substring(0,2)
    $ids = @{A=$prefix+'000810';B=$prefix+'000811';RA=$prefix+'000812';RB=$prefix+'000813'}
    $script:cells = @{A=$Run.berth.ship.port; B=$Run.berth.station.port; Room=$prefix+'000802'}
    Measure-StockDock
    if ($Survey) { return }
    $Run.dockStates = @()
    Test-DockState 'A'
    Mount-Dock
    Test-RoomWalk 'A' 'B' 1
    Test-RoomWalk 'B' 'A' -1
    # The game can break the link after PositionPlayer has returned.
    Start-Sleep -Seconds 5
    Save-RoomState 'settled-ship'
    Test-RoomFloor
    Test-DockState 'A' -After (Read-DockLine 'home=').tick

    # Ordinary undocking must still release the ship and both boarding doors.
    $Run.undockAfter = [long]$Run.dockStates[-1].tick
    Send-ShipCommand "$($Run.berth.home).InstantUndock"
    $Run.undocked = Wait-Observed 'Deliberate undock after the airlock return' { Read-DockLine 'home=' } {
        param($r)
        $r -and [long]$r.tick -gt $Run.undockAfter -and $r.home -eq $Run.berth.home -and
            $r.cell -eq $cells.A -and $r.owner -eq $Run.berth.home -and $r.inSpace -eq 'true' -and
            $r.docked -eq 'false' -and $r.partner -eq '00000000' -and
            $r.linkA -eq '00000000' -and $r.linkB -eq '00000000'
    } 15
}
