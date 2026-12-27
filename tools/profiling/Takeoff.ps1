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

function Invoke-Takeoff {
    # Same pad, piloting perk and Stroud bay as the landed-cockpit route.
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
    Set-ShipPosition -918.72 1622.13 -159.23
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Start-Sleep -Seconds 1
    Send-ShipCommand 'player.setangle x 0'
    Send-ShipCommand 'player.setangle z 180'
    Start-Sleep -Seconds 7
    Save-FlightView 'at-door'
    Send-FlightKey 0x52 120  # R, Cockpit
    $null = Wait-ShipCell $ship.cell
    Start-Sleep -Seconds 5
    Save-FlightView 'in-seat'
    if ($Mode -eq 'Release') { $null = Wait-ShipLog 'Transition #1 COMPLETE landedExit=false .*loadMenu=false fader=false' }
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
    foreach ($name in 'in-seat','in-orbit','on-foot') {
        $picture = $events | Where-Object { $_.kind -eq 'screenshot' -and $_.name -eq $name }
        if (!$views[$name] -or !$picture -or (Get-FileHash -LiteralPath "$Directory\$name.png").Hash -ne $picture.data.sha256) {
            throw "Missing or mismatched evidence for $name."
        }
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

    if ($seat.cell -ne $ship.cell -or $orbit.cell -ne $ship.cell -or $foot.cell -ne $ship.cell -or
        $seat.tick -ge $orbit.tick -or $orbit.tick -ge $foot.tick -or
        $seat.camera -ne 0 -or $orbit.camera -ne 0 -or $foot.camera -notin 0,20 -or
        $parts[1] -notmatch "the player's seat isn't \(0\) and belongs to ship 0\b") {
        throw "[camera] Expected first-person flight then an on-foot view aboard. Observed $($seat.camera) -> $($orbit.camera) -> $($foot.camera)."
    }
    Write-Host "Camera checks passed for $Directory. Review the screenshots for framing."
}
