# The two flight plugins come from local installations or extracted archives, never the release.
function Install-FlightPlugins([string]$Destination) {
    foreach ($name in 'MaxQ','SoftLanding') {
        $build.hashes[$name] = Get-Digest "$FlightPlugins\$name.dll"
        Copy-Item -LiteralPath "$FlightPlugins\$name.dll","$FlightPlugins\$name.ini" -Destination $Destination
    }
    Set-IniValue "$Destination\MaxQ.ini" Takeoff bDebugLog 1
    Copy-Item -LiteralPath "$Destination\MaxQ.ini","$Destination\SoftLanding.ini" -Destination $Run.path
    Set-IniValue "$ProfileRoot\StarfieldPrefs.ini" Camera bAlwaysShowLanding 1
}

# Only this interactive route may refocus the game. A snapshot taken before
# focus returned can still report a paused game, so require a new frame.
function Wait-FlightGameplay([int]$TimeoutSeconds = 10) {
    $before = Get-GameState
    if ($before.pid -ne $Run.bench.session) { throw 'The test game changed.' }
    if (!$before.foreground) { $null = Invoke-Input 'focus' }
    if ('PauseMenu' -in $before.menus) {
        # Windows can pause the game during auto-load. Only dismiss that menu
        # if the owned game still shows it after regaining focus.
        $current = Get-GameState
        if ($current.pid -eq $Run.bench.session -and $current.foregroundPid -eq $current.pid -and
            $current.foreground -and $current.loaded -and !$current.snapshotStale -and
            'PauseMenu' -in $current.menus -and 'MessageBoxMenu' -notin $current.menus) {
            Send-Key 0x1B 80
        }
    }
    Wait-Observed 'Foreground gameplay in the test ship session' { Get-GameState } {
        param($s)
        $s.pid -eq $Run.bench.session -and $s.foregroundPid -eq $s.pid -and $s.foreground -and
            $s.loaded -and !$s.snapshotStale -and $s.tickCount -gt $before.tickCount -and
            'PauseMenu' -notin $s.menus -and 'MessageBoxMenu' -notin $s.menus
    } $TimeoutSeconds
}

function Save-FlightView([string]$Name) {
    $null = Wait-FlightGameplay
    $view = $maps.ShipObserver
    $view.Write(4,[int]4)
    $null = Wait-Observed "Camera sample for $Name" { $view.ReadInt32(4) } { param($status) $status -eq 5 } 5
    $state = Get-GameState
    $sample = @{
        camera=$view.ReadUInt32(48); depth=$view.ReadUInt32(52); top=$view.ReadUInt32(56)
        position=$state.position; cell=$state.cellFormId; menus=$state.menus; tick=$state.tickCount
    }
    Add-Evidence 'camera' $Name $sample
    Write-Host "$Name camera=$($sample.camera) stack=$($sample.depth) top=$($sample.top)"
    $null = Save-Capture $Name
}

function Send-FlightKey([int]$Key,[int]$Hold) {
    $null = Wait-FlightGameplay
    Send-Key $Key $Hold
}

function Enter-FlightShip($Ship) {
    if ($Boarding -in 'Cockpit','ThirdPerson') {
        Send-FlightKey 0x52 250  # R, Cockpit
    } else {
        # Without the plugin the same Board prompt moves the player inside at once.
        $climb = $Mode -eq 'Release' -and $Boarding -eq 'Ladder'
        $view = $maps.ShipObserver
        if ($climb) { $view.Write(4,[int]8) }
        Send-FlightKey 0x45 250
        if ($Mode -eq 'Release') {
            Start-Sleep -Seconds 3
            if ($climb) {
                # An open hatch needs another activation with auto-climb off.
                # Target the same ladder even if opening the lid moved the prompt.
                for ($attempt=0; $attempt -lt 2 -and $view.ReadInt32(4) -eq 8; $attempt++) {
                    $state = Wait-FlightGameplay
                    if ($state.cellFormId -eq $Ship.cell -or $view.ReadInt32(4) -ne 8) { break }
                    Send-ShipCommand "$($Ship.outside).activate player 1"
                    Start-Sleep -Seconds 2
                }
                $null = Wait-Observed 'Ladder traversal began' { $view.ReadInt32(4) } { param($status) $status -eq 9 } 6
            }
            Save-FlightView 'boarding'
            for ($step=0; $step -lt 16; $step++) {
                $state = Wait-FlightGameplay
                if ($state.cellFormId -eq $Ship.cell) { break }
                Send-Key 0x57 650  # W, walk or climb
            }
        }
    }
    $null = Wait-ShipCell $Ship.cell
    Start-Sleep -Seconds 5
    if ($Mode -eq 'Release') { $null = Wait-ShipLog 'Transition #1 COMPLETE landedExit=false .*loadMenu=false fader=false' }
    if ($Boarding -in 'Walk','Ladder') {
        Save-FlightView 'aboard'
        Enter-PilotSeat
    }
    Save-FlightView 'in-seat'
}

function Enter-PilotSeat {
    $view = $maps.ShipObserver
    $view.Write(4,[int]6)
    $null = Wait-Observed 'Pilot seat in the boarded cell' {
        $request = $view.ReadInt32(4)
        if ($request -eq -2) { throw 'Observer could not complete the seat scan.' }
        if ($request -eq -1) { $view.Write(4,[int]6) }
        $request
    } { param($status) $status -eq 7 } 20
    $seat = @{
        id='{0:X8}' -f $view.ReadUInt32(60)
        x=$view.ReadSingle(28); y=$view.ReadSingle(32); z=$view.ReadSingle(36); yaw=$view.ReadSingle(40)
    }
    Add-Evidence 'seat' 'PilotSeatFurniture' $seat
    # Shorten the walk through the hab. Stay in this cell and preserve the view after boarding.
    Set-ShipPosition ($seat.x-1.2*[Math]::Sin($seat.yaw)) ($seat.y-1.2*[Math]::Cos($seat.yaw)) ($seat.z+.1)
    Start-Sleep -Seconds 2
    Save-FlightView 'by-seat'
    Send-ShipCommand "$($seat.id).activate player"
    Start-Sleep -Seconds 9
}

function Invoke-Takeoff {
    Add-Evidence 'boarding' $Boarding @{ mode=$Mode }
    Start-Sleep -Seconds 4
    $start = (Wait-FlightGameplay).cellFormId
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 2
    $null = Wait-FlightGameplay
    Send-ShipCommand 'player.addperk 00010D73'
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $ShipList"
    Start-Sleep -Seconds 12
    # Loading the new home ship can stall the game for over 20 seconds.
    $null = Wait-FlightGameplay -TimeoutSeconds 60
    $ship = Get-ShipBay
    if ($Boarding -eq 'Ladder') {
        if ($ship.doorBase -ne '00144F86') { throw 'Expected the Nova ladder hatch.' }
        Set-ShipPosition -923.56 1617.78 -159.23
    } else {
        if ($ship.doorBase -ne '0016C025') { throw 'Expected the Stroud bay.' }
        Set-ShipPosition -918.72 1622.13 -159.23
    }
    # A console turn rotates the body but leaves the third-person camera
    # facing the old direction. Line up first, before selecting the test view.
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Start-Sleep -Seconds 1
    $pitch = if ($Boarding -eq 'Ladder') { -70 } else { 0 }
    Send-ShipCommand "player.setangle x $pitch"
    Send-ShipCommand 'player.setangle z 180'
    if ($Boarding -eq 'ThirdPerson') {
        Start-Sleep -Seconds 1
        Send-ShipCommand 'cgf "Game.ForceThirdPerson"'
    }
    Start-Sleep -Seconds 7
    Save-FlightView 'at-door'
    Enter-FlightShip $ship
    Send-FlightKey 0x20 1000  # Space, Take Off
    $log = Join-Path $Run.logs 'MaxQ.log'
    $null = Wait-Observed 'Max-Q finished the takeoff' {
        if ((Test-Path -LiteralPath $log) -and (Get-Item -LiteralPath $log).LastWriteTimeUtc -ge [datetime]::Parse($Run.startedAt).ToUniversalTime()) {
            Select-String -LiteralPath $log -SimpleMatch 'after the takeoff:' | Select-Object -Last 1 -ExpandProperty Line
        }
    } { param($line) !!$line } 75
    Start-Sleep -Seconds 2
    Save-FlightView 'in-orbit'
    Send-FlightKey 0x45 1000  # E, Get Up
    Start-Sleep -Seconds 7
    Save-FlightView 'on-foot'
    Test-FlightViews $Run.path $Run.logs
}

# The game uses first person in the cockpit as well as on foot. Check who
# has the pilot seat, and that the player actually left it. Also usable offline.
function Test-FlightViews([string]$Directory, [string]$Logs = "$Directory\logs") {
    $events = Get-Content -LiteralPath "$Directory\events.jsonl" | ConvertFrom-Json -AsHashtable
    $bay = @($events | Where-Object kind -eq 'bay')
    if ($bay.Count -ne 1) { throw 'Missing or ambiguous test ship.' }
    $ship = $bay[0].data
    $views = @{}
    foreach ($event in $events | Where-Object kind -eq 'camera') { $views[$event.name] = $event.data }
    $route = $events | Where-Object kind -eq 'boarding'
    $method = if ($route) { $route.name } else { 'Cockpit' }
    $required = @('at-door')
    if ($method -in 'Ladder','Walk') {
        if ($route.data.mode -eq 'Release') {
            $required += 'boarding'
            if ($method -eq 'Ladder' -and !($events | Where-Object { $_.kind -eq 'observed' -and $_.name -eq 'Ladder traversal began' })) {
                throw 'Missing climb evidence.'
            }
            if ($method -eq 'Walk') {
                $walk = $events | Where-Object {
                    $_.kind -eq 'input' -and $_.name -eq 'key' -and $_.data.vk -eq 0x57 -and
                        $_.data.foreground -and $_.data.ok -and $_.data.released
                }
                if (!$walk -or $views.boarding.cell -ne $views['at-door'].cell) { throw 'Missing walk through the open bay.' }
            }
        }
        $required += 'aboard','by-seat'
    }
    $required += 'in-seat','in-orbit','on-foot'
    $lastTick = -1
    foreach ($name in $required) {
        $picture = $events | Where-Object { $_.kind -eq 'screenshot' -and $_.name -eq $name }
        if (!$views[$name] -or !$picture -or (Get-FileHash -LiteralPath "$Directory\$name.png").Hash -ne $picture.data.sha256) {
            throw "Missing or mismatched evidence for $name."
        }
        if ($views[$name].tick -le $lastTick) { throw "Camera sample out of order at $name." }
        $lastTick = $views[$name].tick
    }

    $seat = $views['in-seat']
    $orbit = $views['in-orbit']
    $foot = $views['on-foot']
    $log = Get-Content -LiteralPath "$Logs\MaxQ.log" -Raw
    $parts = $log -split 'after the takeoff:.*held by Max-Q: no'
    if ($parts.Count -ne 2 -or
        $parts[0] -notmatch "the pilot is the player, the player's seat is taken and belongs to ship $($ship.id)\b") {
        throw 'No completed Max-Q takeoff with the player piloting the test ship.'
    }

    $doorCamera = if ($method -eq 'ThirdPerson') { 20 } else { 0 }
    if ($views['at-door'].camera -ne $doorCamera) { throw 'Unexpected initial boarding view.' }
    if ($method -in 'Ladder','Walk' -and ($views.aboard.cell -ne $ship.cell -or $views['by-seat'].cell -ne $ship.cell)) {
        throw 'Missing on-foot boarding.'
    }
    if ($seat.cell -ne $ship.cell -or $orbit.cell -ne $ship.cell -or $foot.cell -ne $ship.cell -or
        $parts[1] -notmatch "the player's seat isn't \(0\) and belongs to ship 0\b") {
        throw '[camera] The player did not finish on foot aboard the test ship.'
    }
    # With this fixture the unmodded cockpit always starts in first person.
    # The game restores the starting on-foot view when the player gets up.
    if ($seat.camera -ne 0 -or $orbit.camera -ne 0 -or $foot.camera -ne $doorCamera -or
        $seat.depth -or $orbit.depth -or $foot.depth) {
        throw "[camera] Expected 0 -> 0 -> $doorCamera with empty stacks. Views $($seat.camera), $($orbit.camera), $($foot.camera). Depths $($seat.depth), $($orbit.depth), $($foot.depth)."
    }
    Write-Host "Camera checks passed for $Directory. Review the screenshots for framing."
}
