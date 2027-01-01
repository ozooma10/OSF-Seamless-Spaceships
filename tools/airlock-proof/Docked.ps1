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
    $shipBase = @{ SilentRunner='00055FC1'; Stronghold='00055FC2'; Marathon='00055FBF' }[$HomeShip]
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $shipBase"
    Start-Sleep -Seconds 7
    $landed = Wait-Observed 'Landed ship' { Read-DockLine 'home=' } {
        param($row) $row -and $row.landed -eq 'true' -and $row.home3D -eq 'true'
    } 24
    $shipId = $landed.home
    if ('MessageBoxMenu' -in (Get-GameState).menus) {
        $null = $walkEvent.Set()
        $null = Wait-Observed 'Dismiss new ship notice' { Get-GameState } { param($s) 'MessageBoxMenu' -notin $s.menus } 7
    }
    # The route selects a station reference. Discover the berth from the live ship.
    $target = @{ TheEye='00012894'; TheDen='002AB7CF'; Trident='003120D5'; TheClinic='001DE8BE' }[$DockTarget]
    Send-ShipCommand ('cgf "Game.FastTravel" ' + $target)
    Start-Sleep -Seconds 5
    $null = Wait-Observed "Cell $($pad.cellFormId) (outside=True)" { Get-GameState } {
        param($s)
        $s.loaded -and !$s.snapshotStale -and $s.cellFormId -and $s.cellFormId -ne $pad.cellFormId
    } 180
    Send-ShipCommand "$shipId.InstantDock $target"
    Start-Sleep -Seconds 4
    Send-ShipCommand "player.moveto $shipId"
    $aboard = Wait-Observed 'In the home ship docked at the requested destination' { Read-DockLine 'home=' } {
        param($row)
        $row -and $row.home -eq $shipId -and $row.owner -eq $shipId -and $row.partner -eq $target -and
            $row.inSpace -eq 'true' -and $row.docked -eq 'true' -and $row.landed -eq 'false'
    } 45
    $stationPort = Wait-Observed 'Linked boarding door' { Read-DockLine "port=\w+ .*vessel=$($aboard.partner) peer=$($aboard.cell)" } { param($row) !!$row } 12
    $shipPort = Read-DockLine "port=$($aboard.cell) .*vessel=$shipId peer=$($stationPort.port)"
    if (!$shipPort -or $shipPort.port -eq $stationPort.port -or $shipPort.ref -eq $stationPort.ref) {
        throw '[blocked] Cannot identify both ends of the live docking pair.'
    }
    $Run.berth = @{ home=$shipId; partner=$aboard.partner; ship=$shipPort; station=$stationPort; orbit=$aboard.galaxy }
    Write-Host ($Run.berth | ConvertTo-Json -Compress)
    Start-Sleep -Seconds 3
}

function Test-DockState([string]$Side, [long]$After = 0) {
    $owner = @{ A=$Run.berth.home; B=$Run.berth.partner; Room='00000000' }[$Side]
    $row = Wait-Observed "Observe vessel in $Side" { Read-DockLine 'home=' } {
        param($r) $r -and $r.cell -eq $cells[$Side] -and [long]$r.tick -gt $After
    } 6
    $Run.dockStates += $row
    Assert-Test ($row.owner -eq $owner -and $row.home -eq $Run.berth.home -and
        $row.partner -eq $Run.berth.partner -and $row.docked -eq 'true' -and $row.inSpace -eq 'true' -and
        $row.landed -eq 'false' -and $row.galaxy -eq $Run.berth.orbit -and
        $row.linkA -eq $Run.berth.station.ref -and $row.linkB -eq $Run.berth.ship.ref) "Dock and stock doors remain linked in $Side" $row
    if ($Side -ne 'Room') {
        Assert-Test ($row.attached -eq 'true' -and $row.space -eq 'true' -and
            $row.home3D -eq 'true' -and $row.station3D -eq 'true' -and
            $row.parent -eq $Run.control[$Side].parent -and $row.stationParent -eq $Run.control[$Side].stationParent
        ) "Both exteriors are loaded and vessel parents match direct travel in $Side" $row
    }
}

function Set-DockApproach {
    $port = $Run.berth.ship
    if ($Vertical) {
        Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
        Start-Sleep -Seconds 2
        Set-ShipPosition ([double]$port.x) ([double]$port.y - 1.20) ([double]$port.z + .20)
        Start-Sleep -Seconds 2
        Send-ShipCommand 'player.setangle z 0'
        Send-ShipCommand 'player.setangle x 0'
        Start-Sleep -Milliseconds 500
        return
    }
    $angle = [double]$port.yaw + [Math]::PI / 2
    Send-ShipCommand 'cgf "Game.ForceThirdPerson"'
    Start-Sleep -Seconds 1
    Send-ShipCommand "player.setangle z $($angle * 180 / [Math]::PI)"
    Send-ShipCommand 'player.setangle x 0'
    $approachDrop = if ($ShipEdge -eq 'TrueDeck') { .30 } else { .1 }
    Set-ShipPosition ([double]$port.x - 6.3*[Math]::Sin($angle)) ([double]$port.y - 6.3*[Math]::Cos($angle)) ([double]$port.z + $approachDrop)
    Start-Sleep -Seconds 2
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Start-Sleep -Seconds 2
    Send-ShipCommand "player.setangle z $($angle * 180 / [Math]::PI)"
    Start-Sleep -Milliseconds 500
}

function Mount-Dock {
    $port = $Run.berth.ship
    Set-DockApproach
    Save-RoomState 'stock-ship'
    if ($ShipDeck) {
        $p = $Run.stages.'stock-ship'.game.position
        $origin = $Run.deckProfile.origin
        Assert-Test ([Math]::Abs($p.z-$origin.z) -lt .001 -and [Math]::Abs($p.y-$origin.y+1.7) -lt .002 -and
            [Math]::Abs($p.x-$origin.x) -lt .002) 'Returned to the stock deck datum before mounting' $p
    }
    $null = $walkEvent.Set()
    $null = Wait-Observed 'Mounted in the live ship' { Read-DockLine "mounted=$($port.port)" } { param($r) !!$r } 10
    $Run.kits = @{A=Read-DockLine "mounted=$($port.port)"; B=Read-DockLine "mounted=$($Run.berth.station.port)"}
    Assert-Test ($Run.kits.A.vessel -eq $Run.berth.home -and $Run.kits.B.vessel -eq $Run.berth.partner -and
        $Run.kits.A.exterior -eq $Run.control.B.parent -and $Run.kits.B.exterior -eq $Run.control.A.stationParent
    ) 'Mounted pair and exterior parents match stock boarding' $Run.kits
    Start-Sleep -Seconds 2
}

function Measure-DockedDeck([string]$Phase) {
    $side = if ($ShipDeck) { 'A' } else { 'B' }
    $port = if ($ShipDeck) { $Run.berth.ship } else { $Run.berth.station }
    # Use world coordinates throughout. Both measured ports face 270 degrees.
    if ([Math]::Abs([double]$port.yaw - 1.5*[Math]::PI) -gt .001) {
        throw '[blocked] Unexpected orientation for the recorded cross section.'
    }
    $cell = [Convert]::ToUInt32($port.port,16)
    $x = [double]$port.x
    $z = [double]$port.z
    if ($ShipDeck) {
        $origin = $Run.deckProfile.origin
        $z = $origin.z
        if ($Phase -eq 'mounted') {
            $kit = $Run.kits.A
            Assert-Test ([Math]::Abs([double]$kit.z-$z) -lt .001 -and [Math]::Abs([double]$kit.y-$origin.y) -lt .001 -and
                [Math]::Abs([double]$kit.x-$x) -lt .001 -and [Math]::Abs([double]$kit.yaw) -lt .001
            ) 'Mounted deck matches the stock measurement frame' $kit
            # Open once from outside. Never close the door or request travel.
            Wait-RoomDoor 'A' 3
            Send-ShipCommand "$($ids.A).activate player"
            Wait-RoomDoor 'A' 1
        }
        Save-RoomState "deck-$Phase"
        $points = foreach ($offset in -1.7,-1.7,-1.7,-1.7,-1.7,-.25,-.10,0,.10,.15,.1765,.20,.25,.3654,.50,.1765) {
            $origin.y + $offset
        }
    } elseif ([Math]::Abs([double]$port.y - 43.9) -gt .001 -or [Math]::Abs($x - 46) -gt .001) {
        throw '[blocked] Unexpected Den entrance for the recorded cross section.'
    } elseif ($WalkDeck) {
        # Start from the flat and the five recorded arrivals. Face into the
        # station as on the native exit. Never activate a fixture door here.
        if ($DenDescent) {
            # Full world Y from walk-A-arrival in 20261231-141957-491.
            $Run.deckProfile.arrivalY = 42.037628173828125
            $points = @($Run.deckProfile.arrivalY) * 16
        } elseif ($ExtendDenCrest) {
            # Bracket the 42.0376 m landing from 141957-491. Repeat the flat
            # and the last surveyed start at 42.047 m in both sweeps.
            $points = @(42.50,42.047,42.042,42.040,42.038,42.037,42.035,42.032) * 2
        } elseif ($ExtendDen) {
            # Bracket the 42.2268 m landing from 231117-418. Repeat the flat
            # and two previous starts to compare against the earlier survey.
            $points = @(42.50,42.240,42.227,42.222,42.215,42.200,42.183,42.156) * 2
        } else {
            $points = 42.50,42.183,42.156,42.131,42.063,42.047,42.50,42.183,42.156,42.047
        }
        Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
        Start-Sleep -Seconds 2
        Send-ShipCommand 'player.setangle z 180'
        Send-ShipCommand 'player.setangle x 0'
        Save-RoomState "deck-$Phase"
    } else {
        $points = 42.50,42.40,42.30,42.22,42.183,42.156,42.131,42.063,42.047,42.042,
                  42.00,41.96,41.917,41.85,41.75,41.66,41.54,41.50,41.40,42.042,42.156,42.50
    }
    foreach ($y in $points) {
        $walkPoint = $WalkDeck -and (!$ShipDeck -or $y -lt $origin.y - 1)
        $drop = if ($ShipDeck -and $walkPoint) { if ($ShipEdge -eq 'TrueDeck') { [double]$port.z + .30 } else { [double]$port.z + .1 } } else { $z + .20 }
        if ($DenDescent) {
            # Set-ShipPosition rounds to millimetres. Keep the same X, Y, Z
            # order and drop height, preserving the filmed submillimetre Y.
            $culture = [Globalization.CultureInfo]::InvariantCulture
            Send-ShipCommand ('player.setpos x ' + $x.ToString('F3',$culture))
            Send-ShipCommand ('player.setpos y ' + $y.ToString('R',$culture))
            Send-ShipCommand ('player.setpos z ' + $drop.ToString('F3',$culture))
        } else {
            Set-ShipPosition $x $y $drop
        }
        $samples = [Collections.Generic.List[object]]::new()
        $null = Wait-Observed "Settled $Phase deck at Y=$y" { Get-GameState } {
            param($s)
            $p = $s.position
            # The controller can slide on landing. Reject the wrong area here,
            # then pair settled world positions rather than commanded positions.
            if (!$s.loaded -or $s.snapshotStale -or $s.cellFormId -ne $cell -or $s.pauseRequestCount -or
                [Math]::Abs($p.x-$x) -gt .10 -or [Math]::Abs($p.y-$y) -gt .25 -or $p.z -ge $z+.19) {
                $samples.Clear()
                return $false
            }
            if ($samples.Count -and $s.tickCount -le $samples[-1].tick) { return $false }
            $sample = @{tick=$s.tickCount; time=$s.snapshotAtUtcMs; x=$p.x; y=$p.y; z=$p.z}
            $samples.Add($sample)
            foreach ($axis in 'x','y','z') {
                $range = $samples.$axis | Measure-Object -Minimum -Maximum
                if ($range.Maximum - $range.Minimum -gt .001) {
                    $samples.Clear()
                    $samples.Add($sample)
                    break
                }
            }
            $samples.Count -ge 3 -and $sample.time - $samples[0].time -ge 500
        } 6
        $at = $samples[-1]
        if ($DenDescent) {
            Assert-Test ([Math]::Abs($at.x-$x) -lt .00001 -and [Math]::Abs($at.y-$y) -lt .00001
            ) "Settled $Phase start matches the filmed landing within 0.01 mm" $at
        }
        $mm = [Math]::Round(($at.z-$z)*1000,3)
        $point = @{targetY=$y; x=$at.x; y=$at.y; heightMm=$mm; samples=$samples.ToArray()}
        $Run.deckProfile[$Phase] += $point
        Write-Host "$Phase target=$y Y=$([Math]::Round($at.y,5)) height=$mm mm"
        if ($ShipDeck -and $Phase -eq 'mounted') {
            Assert-Test ((Read-Room).A.open -eq 1) 'Ship test door remained open' $at
        }
        if ($walkPoint) {
            $Run.deckProfile.walks++
            $sequence = $Run.deckProfile.walks
            $null = $deckEvent.Set()
            $point.walk = Wait-Observed "Deck walk $sequence" { Read-DockLine "deckWalk=$sequence " } {
                param($r) [bool]$r
            } 6
            $walk = $point.walk
            Assert-Test ($walk.reached -eq 'true' -and $walk.cell -eq $port.port -and
                $walk.mounted -eq ($Phase -eq 'mounted').ToString() -and [int]$walk.samples -ge 3
            ) "Completed $Phase deck walk $sequence" $walk
            $null = Wait-Observed "Clear of the rise in $Phase" { Get-GameState } {
                param($s)
                $s.loaded -and !$s.snapshotStale -and $s.cellFormId -eq $cell -and
                    (($ShipDeck -and $s.position.y -gt $origin.y + .30) -or (!$ShipDeck -and $s.position.y -lt 41.35))
            } 4
            Start-Sleep -Milliseconds 500
        }
    }
    Test-DockState $side -After (Read-DockLine 'home=').tick
}

function Measure-StockDock([switch]$Mounted) {
    if (!$Mounted) { $Run.control = @{} }
    Send-ShipCommand "player.moveto $($Run.berth.ship.ref)"
    Send-ShipCommand 'cgf "Game.ForceThirdPerson"'
    Start-Sleep -Seconds 4
    foreach ($side in 'B','A') {
        $door = if ($side -eq 'B') { $Run.berth.ship.ref } else { $Run.berth.station.ref }
        $owner = if ($side -eq 'B') { $Run.berth.partner } else { $Run.berth.home }
        Send-ShipCommand "$door.activate player 1"
        $null = Wait-ShipCell ([Convert]::ToUInt32($cells[$side],16))
        $row = Wait-Observed "Stock dock in $side" { Read-DockLine 'home=' } {
            param($r) $r -and $r.cell -eq $cells[$side] -and $r.owner -eq $owner -and $r.docked -eq 'true' -and
                $r.home -eq $Run.berth.home -and $r.partner -eq $Run.berth.partner -and
                $r.linkA -eq $Run.berth.station.ref -and $r.linkB -eq $Run.berth.ship.ref -and
                $r.galaxy -eq $Run.berth.orbit -and $r.attached -eq 'true' -and $r.space -eq 'true'
        } 12
        if ($Mounted) {
            Test-DockState $side -After $row.tick
        } else {
            $Run.control[$side] = $row
        }
        Write-Host "Control $side $($row.parent) $($row.stationParent)"
        Start-Sleep -Seconds 2
        Save-RoomState $(if ($Mounted) { "mounted-$side" } else { "control-$side" })
        if ($DeckProfile -and !$ShipDeck -and $side -eq 'B') {
            Measure-DockedDeck $(if ($Mounted) { 'mounted' } else { 'stock' })
        }
    }
}

function Invoke-RoomSave([string]$Tag) {
    $before = @((Get-ChildItem -LiteralPath $SaveRoot -Filter '*.sfs' -File -ErrorAction Ignore).BaseName)
    Send-ShipCommand 'cgf "Game.RequestSave"'
    $stem = Wait-Observed "Save file for $Tag" {
        Get-ChildItem -LiteralPath $SaveRoot -Filter '*.sfs' -File -ErrorAction Ignore |
            Where-Object { $_.BaseName -notin $before -and $_.Length -gt 0 } |
            Select-Object -First 1 -ExpandProperty BaseName
    } { param($s) [bool]$s } 15
    Start-Sleep -Seconds 2
    $stem
}

function Invoke-RoomLoad([string]$Stem, [string]$Tag) {
    Send-ShipCommand "load $Stem"
    $null = Wait-Observed "Load start for $Tag" { Get-GameState } { param($s) !$s.loaded -or $s.snapshotStale } 20
    $null = Wait-Observed "World ready after $Tag" { Get-GameState } { param($s) $s.loaded -and !$s.snapshotStale } 90
    Start-Sleep -Seconds 4
}

function Invoke-DockedRoom {
    Enter-DockedShip
    $before = Read-Room
    $prefix = $before.A.id.Substring(0,2)
    $ids = @{A=$prefix+'000810';B=$prefix+'000811';RA=$prefix+'000812';RB=$prefix+'000813'}
    $script:cells = @{A=$Run.berth.ship.port; B=$Run.berth.station.port; Room=$prefix+'000802'}
    $Run.dockStates = @()
    if ($DeckProfile) { $Run.deckProfile = @{stock=@(); mounted=@(); walks=0} }
    Measure-StockDock
    if ($Survey) { return }
    Test-DockState 'A'
    if ($ShipDeck) {
        Set-DockApproach
        $port = $Run.berth.ship
        $state = Get-GameState
        if (!$state.loaded -or $state.snapshotStale -or $state.cellFormId -ne [Convert]::ToUInt32($port.port,16) -or
            [Math]::Abs([double]$port.x+4) -gt .001 -or [Math]::Abs([double]$port.y-28.8253) -gt .001) {
            throw '[blocked] Unexpected Silent Runner approach for the recorded rise.'
        }
        $Run.deckProfile.origin = @{x=[double]$port.x; y=[double]$port.y-4.6; z=$state.position.z}
        Measure-DockedDeck 'stock'
    }
    Mount-Dock
    if ($DeckProfile) {
        if ($ShipDeck) { Measure-DockedDeck 'mounted' } else { Measure-StockDock -Mounted }
        # Direct boarding also calls PositionPlayer once the fixture is mounted.
        # The ship survey stays aboard. The Den survey uses the stock pair twice.
        $moves = @(Get-Content -LiteralPath $observerLog | Where-Object { $_.Contains('[Room] PositionPlayer ') })
        $expected = if ($ShipDeck) { $moves.Count -eq 0 } else {
            $moves.Count -eq 2 -and $moves[0] -match "from=$($cells.A) .*returned=true to=$($cells.B) " -and
                $moves[1] -match "from=$($cells.B) .*returned=true to=$($cells.A) "
        }
        Assert-Test $expected 'Survey avoided chamber transfers' $moves
        $profile = $Run.deckProfile
        $profile.pairs = @(for ($i=0; $i -lt $profile.stock.Count; $i++) {
            $a = $profile.stock[$i]
            $b = $profile.mounted[$i]
            $separation = 1000*[Math]::Sqrt([Math]::Pow($a.x-$b.x,2) + [Math]::Pow($a.y-$b.y,2))
            $delta = if ($separation -le 2) { [Math]::Round($b.heightMm-$a.heightMm,3) }
            @{targetY=$a.targetY; separationMm=$separation; deltaMm=$delta}
        })
        $matched = @($profile.pairs | Where-Object { $null -ne $_.deltaMm }).Count
        Assert-Test ($matched -eq $profile.stock.Count) "Matched $matched of $($profile.stock.Count) settled positions within 2 mm" $profile.pairs
        if ($ExtendDen -or $ExtendDenCrest) {
            $profile.arrivalY = if ($ExtendDenCrest) { 42.0376 } else { 42.2268 }
            foreach ($phase in 'stock','mounted') {
                $nearby = @($profile[$phase] | Where-Object { [Math]::Abs($_.y-$profile.arrivalY) -lt .020 })
                $bounds = $nearby | Measure-Object -Property y -Minimum -Maximum
                Assert-Test ($bounds.Count -ge 4 -and $bounds.Minimum -lt $profile.arrivalY -and $bounds.Maximum -gt $profile.arrivalY
                ) "Settled $phase positions bracket the filmed Den arrival within 20 mm" $nearby
            }
        }
        return
    }
    if ($Vertical) {
        # Vertical-to-horizontal L-chamber feasibility proof (Marathon 00009CF4 -> Room -> The Eye 00245B8E -> Room -> Marathon).
        $port = $Run.berth.ship
        $shaftZ = [double]$Run.kits.A.z + 5.00
        $ci = [Globalization.CultureInfo]::InvariantCulture
        # 1. Open vertical ceiling hatch 0x810 in Marathon; verify HandleOpen skips load screen and player stays in Marathon.
        $doorA = (Read-Room).A
        Assert-Test ($doorA.id -eq $ids.A -and $doorA.link -eq $ids.B -and $doorA.transition -eq $cells.Room) 'Vertical ceiling hatch A has native transition data' $doorA
        Assert-Test ($doorA.inside -eq 0) 'Standing on ship floor below ceiling hatch is outside elevated TransitionCellBound' $doorA
        Send-ShipCommand "$($ids.A).activate player"
        Wait-RoomDoor 'A' 1
        Save-RoomState 'vert-A-open'
        Assert-Test (('{0:X8}' -f (Get-GameState).cellFormId) -eq $cells.A) 'Opening vertical ceiling hatch left player in ship'
        # 2. Ascend vertically onto the elevated upper chamber deck (+5.00 m, setting Z first so player never drops into the lower ladder hole).
        Send-ShipCommand ('player.setpos z ' + ($shaftZ + 0.20).ToString('F3', $ci))
        Start-Sleep -Milliseconds 700
        Send-ShipCommand ('player.setpos y ' + ([double]$port.y).ToString('F3', $ci))
        Start-Sleep -Seconds 2
        Save-RoomState 'vert-A-threshold'
        $stA = Get-GameState
        Assert-Test ((Read-Room).A.inside -eq 1) 'Native TransitionCellBound includes player in elevated vertical shaft' $stA
        # 3. Close vertical hatch 0x810 -> native PositionPlayer into Chamber (z=0.0) and dual-exit link setup (VERT_HATCH + 00245B8E).
        Send-ShipCommand "$($ids.A).activate player"
        Wait-RoomCell $cells.Room 'Native vertical entry from A'
        Save-RoomState 'vert-A-room'
        Test-DockState 'Room'
        $rm = Read-Room
        Assert-Test ($rm.RA.link -eq $ids.A -and $rm.RB.link -eq $ids.B -and
            $rm.RA.transition -eq $cells.Room -and $rm.RB.transition -eq $cells.Room) 'Engine linked both vertical hatch RA and horizontal door RB' $rm
        # 4. Exit horizontally through RB (00245B8E) onto The Eye (z=2.0).
        Send-ShipCommand "$($ids.RB).activate player"
        Wait-RoomCell $cells.B 'Native horizontal exit to B'
        Wait-RoomDoor 'B' 1
        Save-RoomState 'vert-A-arrival'
        $eyeOutHeading = (([double]$Run.kits.B.yaw * 180 / [Math]::PI) % 360 + 360) % 360
        Send-ShipCommand ('player.setangle z ' + $eyeOutHeading.ToString('0.###############', $ci))
        Send-ShipCommand 'player.setangle x 0'
        Start-Sleep -Milliseconds 300
        Invoke-RoomWalk 'B' 1 'vert-A-out'
        Save-RoomState 'vert-A-clear'
        Test-DockState 'B'
        # 5. Return horizontally from The Eye through B -> Chamber -> vertical hatch RA (VERT_HATCH) -> Marathon upper shaft (+5.00 m).
        $eyeInHeading = ((180 + [double]$Run.kits.B.yaw * 180 / [Math]::PI) % 360 + 360) % 360
        Send-ShipCommand ('player.setangle z ' + $eyeInHeading.ToString('0.###############', $ci))
        Send-ShipCommand 'player.setangle x 0'
        Start-Sleep -Milliseconds 500
        if ((Read-Room).B.open -eq 1) {
            Send-ShipCommand "$($ids.B).activate player"
            Wait-RoomDoor 'B' 3
        }
        Send-ShipCommand "$($ids.B).activate player"
        Wait-RoomDoor 'B' 1
        Invoke-RoomWalk 'B' -1 'vert-B-in'
        Save-RoomState 'vert-B-threshold'
        Assert-Test ((Read-Room).B.inside -eq 1) 'Native TransitionCellBound includes player returning from B'
        Send-ShipCommand "$($ids.B).activate player"
        Wait-RoomCell $cells.Room 'Native return entry from B'
        Save-RoomState 'vert-B-room'
        Test-DockState 'Room'
        Send-ShipCommand "$($ids.RA).activate player"
        Wait-RoomCell $cells.A 'Native vertical exit back to A'
        Wait-RoomDoor 'A' 1
        Save-RoomState 'vert-B-arrival'
        $ret = Get-GameState
        Assert-Test ([Math]::Abs($ret.position.z - $shaftZ) -lt 0.25) 'Vertical return placed player cleanly on elevated shaft deck in ship' $ret.position
        Set-ShipPosition ([double]$port.x) ([double]$port.y - 1.20) ([double]$port.z + 0.20)
        Start-Sleep -Seconds 5
        Save-RoomState 'settled-ship'
        $observations = Get-Content -LiteralPath $observerLog
        $Run.swaps = @($observations -match 'PositionPlayer from=')
        $Run.prevented = @($observations -match 'Prevented ')
        Assert-Test ($Run.prevented.Count -eq 0) 'No moves or nested transfers needed intervention' $Run.prevented
        Assert-Test ($Run.swaps.Count -eq 4 -and @($Run.swaps -match 'returned=true to=\w+ z=').Count -eq 4) '4 vertical/horizontal player transfers were recorded' $Run.swaps
        Test-DockState 'A' -After (Read-DockLine 'home=').tick
        $Run.undockAfter = [long]$Run.dockStates[-1].tick
        Send-ShipCommand "$($Run.berth.home).InstantUndock"
        $Run.undocked = Wait-Observed 'Deliberate undock after vertical airlock return' { Read-DockLine 'home=' } {
            param($r)
            $r -and [long]$r.tick -gt $Run.undockAfter -and $r.home -eq $Run.berth.home -and
                $r.cell -eq $cells.A -and $r.owner -eq $Run.berth.home -and $r.inSpace -eq 'true' -and
                $r.docked -eq 'false' -and $r.partner -eq '00000000' -and
                $r.linkA -eq '00000000' -and $r.linkB -eq '00000000'
        } 15
        return
    }
    if ($SaveLoad) {
        $Run.saveLoad = [ordered]@{}
        # 1. Cross outbound Silent Runner -> Chamber -> The Eye with mounted airlock, continuity and companion.
        Test-RoomWalk 'A' 'B' 1
        # 2. Save while docked in The Eye with airlock mounted (Game.RequestSave, isolated SaveRoot), then reload.
        $endpointSave = Invoke-RoomSave 'endpoint'
        $Run.saveLoad.endpointSave = $endpointSave
        Write-Host "Saved endpoint: $endpointSave"
        $beforeLoadTick = [long](Read-DockLine 'home=').tick
        Invoke-RoomLoad $endpointSave 'endpoint'
        Save-RoomState 'save-endpoint-reloaded'
        Assert-Test (('{0:X8}' -f (Get-GameState).cellFormId) -eq $cells.B) 'Endpoint save reloaded into station B'
        $epReload = Wait-Observed 'Dock sample after endpoint reload' { Read-DockLine 'home=' } {
            param($r) $r -and $r.cell -eq $cells.B -and [long]$r.tick -gt $beforeLoadTick
        } 8
        $Run.saveLoad.endpointReloadDock = $epReload
        Assert-Test ($epReload.owner -eq $Run.berth.partner -and $epReload.home -eq $Run.berth.home -and
            $epReload.partner -eq $Run.berth.partner -and $epReload.docked -eq 'true' -and $epReload.inSpace -eq 'true' -and
            $epReload.landed -eq 'false' -and $epReload.galaxy -eq $Run.berth.orbit -and
            $epReload.attached -eq 'true' -and $epReload.space -eq 'true' -and
            $epReload.parent -eq $Run.control.B.parent -and $epReload.stationParent -eq $Run.control.B.stationParent -and
            $epReload.linkA -eq $Run.berth.station.ref -and $epReload.linkB -eq $Run.berth.ship.ref
        ) 'Endpoint reload preserved dock, orbit, parents and stock links in B' $epReload
        Write-Host "Endpoint reload 3D: home3D=$($epReload.home3D) station3D=$($epReload.station3D)"
        # 3. Walk into Chamber from B after endpoint reload, then test saving & reloading inside unowned Chamber.
        $ci = [Globalization.CultureInfo]::InvariantCulture
        $headingB = ((180 + [double]$Run.kits.B.yaw * 180 / [Math]::PI) % 360 + 360) % 360
        Send-ShipCommand ('player.setangle z ' + $headingB.ToString('0.###############', $ci))
        Send-ShipCommand 'player.setangle x 0'
        Start-Sleep -Milliseconds 500
        if ((Read-Room).B.open -eq 1) {
            Send-ShipCommand "$($ids.B).activate player"
            Wait-RoomDoor 'B' 3
        }
        Send-ShipCommand "$($ids.B).activate player"
        Wait-RoomDoor 'B' 1
        Invoke-RoomWalk 'B' -1 'save-chamber-in'
        Send-ShipCommand "$($ids.B).activate player"
        Wait-RoomCell $cells.Room 'Native entry into chamber after endpoint reload'
        Save-RoomState 'save-in-chamber-before'
        $Run.saveLoad.chamberBefore = @{
            dock = (Read-DockLine 'home=')
            room = (Read-Room)
        }
        $chamberSave = $null
        try {
            $chamberSave = Invoke-RoomSave 'chamber'
            $Run.saveLoad.chamberSave = $chamberSave
            Write-Host "Saved inside chamber: $chamberSave"
        } catch {
            $Run.saveLoad.chamberSaveBlocked = $_.Exception.Message
            Write-Host "Chamber save blocked: $($_.Exception.Message)"
        }
        if ($chamberSave) {
            $beforeChamberLoadTick = [long](Read-DockLine 'home=').tick
            Invoke-RoomLoad $chamberSave 'chamber'
            Save-RoomState 'save-in-chamber-after'
            $reloadedDock = Wait-Observed 'Dock sample after chamber reload' { Read-DockLine 'home=' } {
                param($r) $r -and [long]$r.tick -gt $beforeChamberLoadTick
            } 8
            $Run.saveLoad.chamberReloaded = @{
                cell = ('{0:X8}' -f (Get-GameState).cellFormId)
                dock = $reloadedDock
                room = (Read-Room)
            }
            Write-Host ("Chamber reloaded: " + ($Run.saveLoad.chamberReloaded | ConvertTo-Json -Depth 6 -Compress))
            # Probe exiting RA back to Silent Runner after in-chamber reload (diagnostic, non-fatal).
            try {
                Send-ShipCommand "$($ids.RA).activate player"
                Start-Sleep -Seconds 4
                Save-RoomState 'save-chamber-exit'
                $exitTick = [long](Read-DockLine 'home=').tick
                Start-Sleep -Seconds 2
                $Run.saveLoad.chamberAfterExit = @{
                    cell = ('{0:X8}' -f (Get-GameState).cellFormId)
                    dock = (Read-DockLine 'home=')
                    room = (Read-Room)
                    tick = $exitTick
                }
                Write-Host ("Chamber post-reload exit: " + ($Run.saveLoad.chamberAfterExit | ConvertTo-Json -Depth 6 -Compress))
            } catch {
                $Run.saveLoad.chamberAfterExitError = $_.Exception.Message
                Write-Host "Chamber post-reload exit error: $($_.Exception.Message)"
            }
        }
        # 4. Reload clean endpoint save and complete a full native return walk B -> Room -> A + deliberate undock.
        $beforeReturnLoadTick = [long](Read-DockLine 'home=').tick
        Invoke-RoomLoad $endpointSave 'endpoint-return'
        $epReload2 = Wait-Observed 'Dock sample after second endpoint reload' { Read-DockLine 'home=' } {
            param($r) $r -and $r.cell -eq $cells.B -and [long]$r.tick -gt $beforeReturnLoadTick
        } 8
        Assert-Test ($epReload2.docked -eq 'true' -and $epReload2.inSpace -eq 'true' -and $epReload2.attached -eq 'true' -and
            $epReload2.linkA -eq $Run.berth.station.ref -and $epReload2.linkB -eq $Run.berth.ship.ref
        ) 'Second endpoint reload preserved dock and links in B' $epReload2
        $script:currentRound = 2
        Test-RoomWalk 'B' 'A' -1
        Start-Sleep -Seconds 5
        Save-RoomState 'settled-ship'
        $observations = Get-Content -LiteralPath $observerLog
        $Run.swaps = @($observations -match 'PositionPlayer from=')
        $Run.prevented = @($observations -match 'Prevented ')
        Assert-Test ($Run.prevented.Count -eq 0) 'No moves or nested transfers needed intervention across save/load' $Run.prevented
        Test-DockState 'A' -After (Read-DockLine 'home=').tick
        $Run.undockAfter = [long]$Run.dockStates[-1].tick
        Send-ShipCommand "$($Run.berth.home).InstantUndock"
        $Run.undocked = Wait-Observed 'Deliberate undock after save/load round trip' { Read-DockLine 'home=' } {
            param($r)
            $r -and [long]$r.tick -gt $Run.undockAfter -and $r.home -eq $Run.berth.home -and
                $r.cell -eq $cells.A -and $r.owner -eq $Run.berth.home -and $r.inSpace -eq 'true' -and
                $r.docked -eq 'false' -and $r.partner -eq '00000000' -and
                $r.linkA -eq '00000000' -and $r.linkB -eq '00000000'
        } 15
        return
    }
    for ($script:currentRound = 1; $script:currentRound -le $Rounds; $script:currentRound++) {
        Test-RoomWalk 'A' 'B' 1
        Test-RoomWalk 'B' 'A' -1
    }
    # The game can break the link after PositionPlayer has returned.
    Start-Sleep -Seconds 5
    Save-RoomState 'settled-ship'
    # Freeze the walking measurements before undocking. A deck mismatch
    # still fails the run after the independent release check.
    $floorLog = Measure-RoomFloor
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
    Test-RoomFloor $floorLog
}
