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

function Save-FlightView([string]$Name) {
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
    $sample
}

function Send-FlightKey([int]$Key,[int]$Hold) {
    $state = Get-GameState
    if (!$state.loaded -or $state.snapshotStale -or !$state.foreground -or
        $state.foregroundPid -ne $Run.bench.session -or $state.pid -ne $Run.bench.session -or
        'PauseMenu' -in $state.menus -or 'MessageBoxMenu' -in $state.menus) {
        throw 'Input stopped because the owned game is no longer ready.'
    }
    Send-Key $Key $Hold
}

function Invoke-Takeoff {
    # Same pad, piloting perk and Stroud bay as the landed-cockpit route.
    Start-Sleep -Seconds 4
    $start = (Get-GameState).cellFormId
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 2
    Send-ShipCommand 'player.addperk 00010D73'
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $ShipList"
    Start-Sleep -Seconds 12
    $ship = Get-ShipBay
    Set-ShipPosition -918.72 1622.13 -159.23
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Start-Sleep -Seconds 1
    Send-ShipCommand 'player.setangle x 0'
    Send-ShipCommand 'player.setangle z 180'
    Start-Sleep -Seconds 7
    $null = Save-FlightView 'at-door'
    Send-FlightKey 0x52 120  # R, Cockpit
    $null = Wait-ShipCell $ship.cell
    Start-Sleep -Seconds 5
    $seat = Save-FlightView 'in-seat'
    if ($Mode -eq 'Release') { $null = Wait-ShipLog 'Transition #1 COMPLETE landedExit=false .*loadMenu=false fader=false' }
    Send-FlightKey 0x20 1600  # Space, Take Off
    $log = Join-Path $Run.logs 'MaxQ.log'
    $null = Wait-Observed 'Max-Q finished the takeoff' {
        if ((Test-Path -LiteralPath $log) -and (Get-Item -LiteralPath $log).LastWriteTimeUtc -ge [datetime]::Parse($Run.startedAt).ToUniversalTime()) {
            Select-String -LiteralPath $log -SimpleMatch 'after the takeoff:' | Select-Object -Last 1 -ExpandProperty Line
        }
    } { param($line) !!$line } 75
    Start-Sleep -Seconds 2
    $orbit = Save-FlightView 'in-orbit'
    Send-FlightKey 0x45 1600  # E, Get Up
    Start-Sleep -Seconds 7
    $foot = Save-FlightView 'on-foot'
    # PlayerCamera states from CommonLibSF. Keep both pictures even if the first check failed.
    if ($orbit.camera -ne 8 -or $foot.camera -notin 0,20 -or $foot.cell -ne $ship.cell) {
        throw "[camera] Expected flight then first or third person aboard. Observed $($seat.camera) -> $($orbit.camera) -> $($foot.camera)."
    }
}
