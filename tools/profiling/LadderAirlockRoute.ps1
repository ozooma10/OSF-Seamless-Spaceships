# The ladder bays as airlocks, one ship after the other. The same checks as for the walk-in bays, but the player is put up
# through the open hatch and falls back down, as with a boost pack. The observer sees by its model whether a lid is open.
# Needs no keyboard.

# hinge is how far out from the hatch the ramp turns, and half how far it reaches to each side, as in kBayRamps.
$ladderBays = @(
    @{ name='Nova NG-6'; list='00055FC0'; hinge=3.35; half=1.54 }
    @{ name='Deimos 120LD Fore'; list='00055FBE'; hinge=3.81; half=1.76 }
    @{ name='Deimos 120LD Aft'; list='00055FC5'; hinge=3.81; half=1.76 }
    @{ name='Hope 4'; list='00055FC1'; hinge=6.64; half=3.30 }
)

# Where the player goes up and down, as the observer has logged it since the mark
function Read-LadderHatch([int]$Mark,[string]$Name) {
    if ($ship.doorBase -ne '00144F86') { throw "Not a ladder bay: $($ship.doorBase)" }
    $number = '([-\d.]+)'
    $seen = Wait-AirlockLog $Mark "Hatch ramp=0x([0-9A-F]+) inside=\($number,$number,$number\) landing=\($number,$number,$number\) turned=$number" 'ShipObserver'
    if ($seen.Groups[1].Value -eq '00000000') { throw "[failed] The ramp of $Name was not found" }
    $at = @($seen.Groups[2..7].Value | ForEach-Object { [double]$_ })
    $script:hatchInside = @{ x=$at[0]; y=$at[1]; z=$at[2] }
    $script:landing = @{ x=$at[3]; y=$at[4]; z=$at[5] }
    # Which way the landing is from the hatch, as seen in the bay
    $script:toLanding = [Math]::Atan2($at[3]-$at[0],$at[4]-$at[1])+[double]$seen.Groups[8].Value
}

function Add-LadderShip($Bay) {
    $mark = Get-AirlockLogMark 'ShipObserver'
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $($Bay.list)"
    Start-Sleep -Seconds 6
    $script:ship = Get-ShipBay
    $script:outward = Get-BayOutwardYaw
    Read-LadderHatch $mark $Bay.name
    # Two technicians of the spaceport walk over the ramp.
    foreach ($id in '00252348','00252349') { Send-ShipCommand "$id.disable" }
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Stand-InBay
    Set-Air $false
}

function Move-InBay([double]$Out) {
    Set-PlayerAxis x ($ship.x+$Out*[Math]::Sin($outward))
    Set-PlayerAxis y ($ship.y+$Out*[Math]::Cos($outward))
}

function Save-View([string]$What,[double]$Turn) {
    Set-AirlockHeading ($outward*180/[Math]::PI+$Turn)
    Start-Sleep -Milliseconds 700
    $null = Save-Capture $What
}

function Open-HatchFromBay {
    Wait-RampIsFree
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-Airlock 'Ramp starts to rise' { param($s) $s.ramp -eq $bayClosing } 5
    $null = Wait-Airlock 'Ramp is up' { param($s) $s.ramp -eq $bayClosed } 12
    $null = Wait-Airlock 'Outside hatch opens' { param($s) $s.outside -eq $bayOpen } 5
    $null = Wait-Airlock 'The player counts as inside' { param($s) $s.marked } 5
    $open = Wait-AirlockLog $mark '\[Ladder\] Hatch OPEN from=outside .*height=([\d.]+)'
    Start-Sleep -Milliseconds 1500
    [double]$open.Groups[1].Value
}

# Up through the open hatch in one go. A command takes half a second, and by then somebody in the middle has fallen back down.
# So this goes through at the edge, where the floor is right below.
function Step-UpHatch([double]$Height) {
    $mark = Get-AirlockLogMark
    $edge = 0.9
    Set-PlayerAxis x ($ship.x+$edge*[Math]::Sin($toLanding))
    Set-PlayerAxis y ($ship.y+$edge*[Math]::Cos($toLanding))
    Set-PlayerAxis z ($ship.z+$Height+0.3)
    $null = Wait-AirlockLog $mark '\[Ladder\] Hatch CROSSED to=inside'
    $null = Wait-Airlock 'Aboard' { param($s) $s.aboard } 8
    # On to where the game puts whoever comes in
    Set-PlayerAxis x $landing.x
    Set-PlayerAxis y $landing.y
}

function Test-LadderBoarding([string]$Name) {
    Write-Host "$Name boarding"
    $first = $maps.ShipObserver.ReadInt32(0)
    $height = Open-HatchFromBay
    Save-View "$Name-ramp-up" 0
    Save-View "$Name-hatch-open" 180
    Step-UpHatch $height
    $null = Wait-AirlockAtRest 'Hatch shut and the ramp is down again'
    $null = Save-Capture "$Name-aboard"
    $state = Get-GameState
    Assert-Test ($state.cellFormId -eq $ship.cell -and [Math]::Abs($state.position.z-$landing.z) -lt 0.6) "${Name}: the player stands aboard" $state.position
    Test-AirlockFrames "$Name boarding" $first -Marked
}

function Test-LadderLeaving([string]$Name) {
    Write-Host "$Name leaving"
    Wait-RampIsFree
    $first = $maps.ShipObserver.ReadInt32(0)
    Send-ShipCommand "$($ship.inside).activate player"
    $null = Wait-Airlock 'Ramp is up' { param($s) $s.ramp -eq $bayClosed } 12
    $null = Wait-Airlock 'Inside hatch opens' { param($s) $s.inside -eq $bayOpen } 5
    Start-Sleep -Milliseconds 1500
    Set-PlayerAxis x $hatchInside.x
    Set-PlayerAxis y $hatchInside.y
    $null = Wait-Airlock 'In the bay' { param($s) !$s.aboard } 8
    Start-Sleep -Milliseconds 700
    Move-InBay 2.0
    Save-View "$Name-in-bay" 0
    $null = Wait-AirlockAtRest 'Hatch shut and the ramp is down again'
    $null = Save-Capture "$Name-ramp-down"
    $s = Wait-Airlock 'The player stands in the bay' { param($s) !$s.aboard } 2
    Assert-Test ([Math]::Abs($s.up) -lt 0.4 -and [Math]::Abs($s.out-2.0) -lt 0.6) "${Name}: the ramp leaves the player where they stand" $s
    Test-AirlockFrames "$Name leaving" $first
}

# Nobody may be locked in: E climbs, so stepping back is the only way to shut the hatch from below.
function Test-LadderSecondThoughts([string]$Name) {
    Write-Host "$Name second thoughts"
    Stand-InBay
    $first = $maps.ShipObserver.ReadInt32(0)
    $null = Open-HatchFromBay
    Move-InBay 3.0
    Save-View "$Name-stepped-back" 180
    $null = Wait-Airlock 'Outside hatch shuts' { param($s) $s.outside -eq $bayClosed } 8
    $null = Wait-AirlockAtRest 'The ramp is down again'
    Test-AirlockFrames "$Name second thoughts" $first -Marked
}

function Test-LadderSave([string]$Name) {
    Write-Host "$Name saving and loading"
    Stand-InBay
    $null = Open-HatchFromBay
    $script:airlockSave = Save-ShipGame
    $null = Wait-AirlockAtRest 'At rest after the save'
    Restore-AirlockSave
    Stand-InBay
    Test-LadderBoarding "$Name-reloaded"
    Test-LadderLeaving "$Name-reloaded"
}

function Test-LadderCompanion([string]$Name,$Bay) {
    Write-Host "$Name with Sarah"
    Send-ShipCommand 'cqf 002A567C SetRoleActive 00005986 0'
    Start-Sleep -Seconds 2
    $foot = 12.5
    Set-ShipPosition ($ship.x+$foot*[Math]::Sin($outward)) ($ship.y+$foot*[Math]::Cos($outward)) ($ship.z-2.0)
    Send-ShipCommand '00005986.moveto player'
    Start-Sleep -Seconds 6
    Stand-InBay
    Start-Sleep -Seconds 8
    $first = $maps.ShipObserver.ReadInt32(0)
    $before = Get-SarahPlace
    Assert-Test ($before.at -eq 'outside') "${Name}: Sarah is at the bay" $before
    $height = Open-HatchFromBay
    $place = Get-SarahPlace
    Write-Host "  Sarah $($before | ConvertTo-Json -Compress), then $($place | ConvertTo-Json -Compress)"
    # Next to the ramp is fine too. They may still be on their way up from the ground.
    Assert-Test ($place.at -eq 'outside' -and ($place.out -lt $Bay.hinge -or [Math]::Abs($place.side) -gt $Bay.half)) "${Name}: Sarah is off the ramp" $place
    if ($place.out -lt $Bay.hinge) { $null = Wait-Observed 'Sarah counts as inside' { Get-SarahPlace } { param($p) $p.marked } 5 }
    Save-View "$Name-companion" 90
    Step-UpHatch $height
    $null = Wait-Observed 'Sarah aboard' { Get-SarahPlace } { param($p) $p.at -eq 'indoors' } 20
    Wait-SarahIsUnmarked
    $null = Wait-AirlockAtRest 'Hatch shut and the ramp is down again'
    Test-AirlockFrames "$Name-with-Sarah boarding" $first -Marked
}

function Test-LadderSafeAir([string]$Name) {
    Write-Host "$Name in safe air"
    Stand-InBay
    Set-Air $true
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-Airlock 'The hatch opens and the ramp stays down' { param($s) $s.outside -eq $bayOpen -and $s.ramp -eq $bayOpen } 8
    Start-Sleep -Seconds 2
    $null = Wait-Airlock 'The ramp is still down' { param($s) $s.outside -eq $bayOpen -and $s.ramp -eq $bayOpen } 1
    Set-ShipPosition ($ship.x+14*[Math]::Sin($outward)) ($ship.y+14*[Math]::Cos($outward)) ($ship.z-2.0)
    $null = Wait-AirlockAtRest 'Hatch shut'
    Set-Air $false
}

function Invoke-LadderAirlockRoute {
    $wanted = @($Bays -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    $chosen = @($ladderBays | Where-Object { !$wanted -or $_.name -in $wanted })
    if (!$chosen -or ($wanted -and $chosen.Count -ne $wanted.Count)) { throw "Choose from $($ladderBays.name -join ', ')." }
    $script:airlockChecks = @()
    $script:airlockFailures = @()
    $script:airlockGame = Get-OwnedGame
    $null = $airlockGame.Handle  # without it there is no exit code later
    Start-Sleep -Seconds 5
    $start = (Get-GameState).cellFormId
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    # The game asks somebody to confirm a second new ship, so every bay starts from this save.
    $clean = Save-ShipGame
    $isFirst = $true
    try {
        foreach ($bay in $chosen) {
            $name = $bay.name -replace '[^a-zA-Z0-9]+','-'
            Write-Host $bay.name
            if (!$isFirst) { Restore-ShipGame $clean }
            $isFirst = $false
            try {
                Add-LadderShip $bay
            } catch {
                Write-Warning "$name $($_.Exception.Message)"
                $script:airlockFailures += "$name $($_.Exception.Message)"
                if (!(Get-OwnedGame)) { throw }
                $null = Save-Capture "$name-ship-failed"
                continue
            }
            Invoke-AirlockCase "$name both ways" {
                Test-LadderBoarding $name
                Test-LadderLeaving $name
            }
            Invoke-AirlockCase "$name second thoughts" { Test-LadderSecondThoughts $name }
            Invoke-AirlockCase "$name safe air" { Test-LadderSafeAir $name }
            Invoke-AirlockCase "$name saves" { Test-LadderSave $name }
            Invoke-AirlockCase "$name companion" { Test-LadderCompanion $name $bay }
            $Run.bench.airlock = $script:airlockChecks
            $maps.ShipObserver.Write(4,[int]13)
            Start-Sleep -Milliseconds 500
        }
    } finally {
        $Run.bench.airlock = $script:airlockChecks
        # The game gets its rule back before it quits.
        $maps.ShipObserver.Write(4,[int]13)
        Start-Sleep -Milliseconds 500
    }
    if ($airlockFailures.Count) { throw "[failed] $($airlockFailures -join ' | ')" }
}
