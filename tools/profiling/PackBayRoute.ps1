# Landing bays of installed ship packs, each on a ship from pack_ships.py. The player walks through every doorway that the mod
# holds open, with the game's own auto-move, so anything solid in it stops the test. Needs no keyboard.

function Install-PackShips {
    $payload = "$ModRoot\$HarnessModName"
    foreach ($folder in $packFolders) { Get-ChildItem -LiteralPath $folder -File | Copy-Item -Destination $payload }
    $folders = @($others | ForEach-Object { "$ModRoot\$_" }) + $packFolders
    $made = python -I "$PSScriptRoot\pack_ships.py" --data "$($Config.Game)\Data" --out $payload --only "$Bays" @($folders | ForEach-Object { '--pack',$_ })
    if ($LASTEXITCODE) { throw 'Cannot make the test ships.' }
    $Run.bench.packShips = $made | ConvertFrom-Json -AsHashtable
    $plugins = $Run.bench.packShips.plugins
    foreach ($file in 'plugins.txt','loadorder.txt') {
        $mark = if ($file -eq 'plugins.txt') { '*' } else { '' }
        $rest = @(Get-Content "$ProfileRoot\$file" | Where-Object { $_.TrimStart('*') -notin $plugins })
        $rest + @($plugins | ForEach-Object { "$mark$_" }) | Set-Content "$ProfileRoot\$file"
    }
}

function Add-PackShip($Bay) {
    $mark = Get-AirlockLogMark 'ShipObserver'
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $($Bay.list)"
    Start-Sleep -Seconds 6
    $script:ship = Get-ShipBay
    if ($ship.base.Substring(2) -ne $Bay.base) { throw "Wrong ship $($ship.base)" }
    $script:outward = Get-BayOutwardYaw
    if ($Bay.hatch) { Read-LadderHatch $mark $Bay.name }
    if ($Bay.console) { $script:rampConsole = Find-RampConsole $mark $Bay.console }
    # Two technicians of the spaceport walk over the ramp.
    foreach ($id in '00252348','00252349') { Send-ShipCommand "$id.disable" }
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Stand-InBay
}

# Returns how long the way took and how far from the door the player was at each look, as long as that could be read.
function Invoke-BayWalk([int]$Request) {
    $view = $maps.ShipObserver
    $view.Write(4,[int]11)
    Start-Sleep -Milliseconds 300
    $boards = $Request -eq 12
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $view.Write(4,[int]$Request)
    try {
        $way = @(do {
            Start-Sleep -Milliseconds 15
            $bits = $view.ReadUInt32(48)
            $isAboard = $bits -eq 7
            if ($bits -and !$isAboard) { (($bits -shr 18)-8192.0)/100 }
        } until (($bits -and $isAboard -eq $boards) -or $timer.Elapsed.TotalSeconds -gt 8))
    } finally {
        $view.Write(4,[int]11)
    }
    $seen = @{ seconds=[Math]::Round($timer.Elapsed.TotalSeconds,2); way=$way }
    Assert-Test ($isAboard -eq $boards) "Walked $(if ($boards) { 'aboard' } else { 'out' })" $seen
    $seen
}

# Inside, the doors stay open until the player is 30 m away or presses the one on this side again.
function Close-Bay([string]$Door,[double]$Heading,[string]$Shot) {
    Step-Onward $Heading 2.0
    Set-AirlockHeading ($Heading*180/[Math]::PI+180)
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$Door.activate player"
    $null = Wait-AirlockLog $mark 'player re-pressed bay Door B'
    Start-Sleep -Milliseconds 4500
    $null = Save-Capture $Shot
}

function Test-OpenBay([string]$Name) {
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=BoardDoor .*atSeam=true'
    $null = Wait-AirlockLog $mark 'Bay FAR_DOOR_OPENED'
    Start-Sleep -Milliseconds 1500
    $null = Save-Capture "$Name-open"
    Set-AirlockHeading ($outward*180/[Math]::PI+180)
    $in = Invoke-BayWalk 12
    $boarded = Wait-AirlockLog $mark 'Bay CROSSED dir=BoardDoor .*heading=([-\d.]+) pushedMeters=([-\d.]+) offTargetMeters=([-\d.]+)[^\r\n]*'
    $heading = [double]$boarded.Groups[1].Value
    $null = Wait-ShipCell $ship.cell
    Close-Bay $ship.inside $heading "$Name-aboard"

    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.inside).activate player"
    $null = Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=ExitDoor .*atSeam=true'
    $null = Wait-AirlockLog $mark 'Bay FAR_DOOR_OPENED'
    Start-Sleep -Milliseconds 1500
    $null = Save-Capture "$Name-exit-open"
    Set-AirlockHeading ($heading*180/[Math]::PI+180)
    $out = Invoke-BayWalk 15
    $left = Wait-AirlockLog $mark 'Bay CROSSED dir=ExitDoor .*pushedMeters=([-\d.]+) offTargetMeters=([-\d.]+)[^\r\n]*'
    $null = Wait-ShipCell $ship.cell -Outside
    Close-Bay $ship.outside $outward "$Name-outside"
    @{ in=$in; out=$out; boarded=$boarded.Value; left=$left.Value }
}

# A bay with a wall behind its door. The player has to arrive at the first press, with the door shut, and stay there.
function Test-WalledBay([string]$Name) {
    $seen = @{}
    foreach ($way in @{ to='aboard'; door=$ship.outside }, @{ to='outside'; door=$ship.inside }) {
        $mark = Get-AirlockLogMark
        Send-ShipCommand "$($way.door).activate player"
        $skip = Wait-AirlockLog $mark 'Bay HOLD_SKIP reason=(\w+)[^\r\n]*'
        Assert-Test ($skip.Groups[1].Value -eq 'UncutBayInteriorWall') "$Name keeps its door shut" $skip.Value
        $null = Wait-ShipCell $ship.cell -Outside:($way.to -eq 'outside')
        Start-Sleep -Seconds 1
        $arrived = (Get-GameState).position
        $null = Save-Capture "$Name-$($way.to)"
        Start-Sleep -Seconds 5
        $later = Get-GameState
        $moved = [Math]::Max([Math]::Abs($later.position.x-$arrived.x),[Math]::Abs($later.position.y-$arrived.y))
        Assert-Test ($moved -lt 0.3 -and ($later.cellFormId -eq $ship.cell) -eq ($way.to -eq 'aboard')) "$Name moves the player once" $later.position
        $log = (Get-Content -Raw -LiteralPath (Join-Path $Run.logs "$modLog.log")).Substring($mark)
        Assert-Test ($log -notmatch 'Bay OPEN_HOLD') "$Name is not held open"
        $seen[$way.to] = $skip.Value
    }
    $seen
}

function Test-PackBay($Bay) {
    $name = $Bay.name -replace '[^a-zA-Z0-9]+','-'
    $result = @{ name=$Bay.name; opens=$Bay.opens; passed=$false; message='' }
    try {
        Add-PackShip $Bay
        $result.seen = if ($Bay.console) { Test-ConsoleBay $name $Bay } elseif ($Bay.opens) { Test-OpenBay $name } else { Test-WalledBay $name }
        $result.passed = $true
    } catch {
        $result.message = $_.Exception.Message
        Write-Warning "$($Bay.name) $($result.message)"
        if (Get-OwnedGame) { try { $null = Save-Capture "$name-failed" } catch { Write-Warning $_ } }
    }
    $result
}

function Invoke-PackBayRoute {
    Start-Sleep -Seconds 5
    $start = (Get-GameState).cellFormId
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    # The game asks somebody to confirm a second new ship, so every bay starts from this save.
    $save = Save-ShipGame
    $results = @()
    $script:airlockChecks = @()
    $Run.bench.packBays = @{ results=@(); missing=$Run.bench.packShips.missing }
    foreach ($bay in $Run.bench.packShips.bays) {
        Write-Host "$($bay.name), expected $(if ($bay.opens) { 'open' } else { 'shut' })"
        if ($results) { Restore-ShipGame $save }
        $result = Test-PackBay $bay
        if ($result.message.StartsWith('[blocked]') -and (Get-OwnedGame)) {
            # The game hung for a moment, and the harness then sends no commands. That says nothing about the bay.
            Start-Sleep -Seconds 5
            Restore-ShipGame $save
            $result = Test-PackBay $bay
        }
        $results += $result
        $Run.bench.packBays.results = $results
        if (!(Get-OwnedGame)) { throw "[failed] The game ended at $($bay.name): $($result.message)" }
        $maps.ShipObserver.Write(4,[int]0)
    }
    $bad = @($results | Where-Object { !$_.passed })
    if ($bad) { throw "[failed] $(($bad | ForEach-Object { "$($_.name): $($_.message)" }) -join ' | ')" }
}
