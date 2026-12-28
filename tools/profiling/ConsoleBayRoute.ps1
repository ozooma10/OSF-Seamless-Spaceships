# Bays of mods with a console that moves the ramp, so it may also stay up while the ship stands there. The player goes through
# with the ramp down and up, in safe air and with the bay as an airlock. Needs no keyboard.

# The walks and the search for the bay use the observer for something else, and it needs a frame to change over.
function Watch-Bay {
    $maps.ShipObserver.Write(4,[int]13)
    Start-Sleep -Milliseconds 200
    Wait-Airlock 'The bay is in view' { param($s) !$s.unsafe } 5
}

function Get-RampAtRest {
    (Wait-Airlock 'The ramp stands still' { param($s) $s.ramp -in $bayOpen,$bayClosed } 12).ramp
}

function Find-RampConsole([int]$Mark,[string]$LocalId) {
    (Wait-AirlockLog $Mark "Switch 0x([0-9A-F]{8}) base=0x[0-9A-F]+0*$LocalId\b" 'ShipObserver').Groups[1].Value
}

function Set-RampByConsole([bool]$Down) {
    $goal = if ($Down) { $bayOpen } else { $bayClosed }
    if ((Get-RampAtRest) -eq $goal) { return }
    Send-ShipCommand "$rampConsole.activate player"
    $null = Wait-Airlock "The console brings the ramp $(if ($Down) { 'down' } else { 'up' })" { param($s) $s.ramp -eq $goal } 12
    # The game's path finding cannot keep up with a ramp that moves more often than every five seconds.
    Start-Sleep -Seconds 6
}

# Moves the ramp there and back, and returns where it was. The console learns as it loads which ship is the player's, and that
# can be too early for a ship that has only just come. After a load it knows.
function Test-RampConsole {
    $null = Watch-Bay
    $start = Get-RampAtRest
    try {
        Set-RampByConsole ($start -ne $bayOpen)
    } catch {
        if (!$_.Exception.Message.StartsWith('[failed] The console')) { throw }
        Write-Host '  The console does nothing yet, so once more after a load'
        Restore-ShipGame (Save-ShipGame)
        $script:ship = Get-ShipBay
        Stand-InBay
        $null = Watch-Bay
        Set-RampByConsole ((Get-RampAtRest) -ne $bayOpen)
    }
    Set-RampByConsole $true
    $start
}

function Test-RampBehindOpenDoor([string]$Name,$Bay) {
    $null = Watch-Bay
    Stand-InBay
    Set-RampByConsole $false
    Save-View "$Name-closed-bay" 0
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-Airlock 'The door opens behind the raised ramp' { param($s) $s.outside -eq $bayOpen -and $s.ramp -eq $bayClosed } 8
    if ($Bay.hatch) {
        $cleared = Wait-AirlockLog $mark 'Cleared the shaft: plugs=(\d+) hulls=(\d+)[^\r\n]*'
        Assert-Test ([int]$cleared.Groups[1].Value -and [int]$cleared.Groups[2].Value) "${Name}: the shaft and the hull of the bay are known" $cleared.Value
    }
    Start-Sleep -Milliseconds 1500
    Save-View "$Name-closed-bay-open-door" 180
    Set-RampByConsole $true
    $null = Wait-Airlock 'The door is still open' { param($s) $s.outside -eq $bayOpen } 1
    Save-View "$Name-ramp-down-again" 0
    if ($Bay.hatch) {
        # Another press would climb, so the player walks away instead.
        Set-ShipPosition ($ship.x+14*[Math]::Sin($outward)) ($ship.y+14*[Math]::Cos($outward)) ($ship.z-2.0)
    } else {
        Send-ShipCommand "$($ship.outside).activate player"
    }
    $null = Wait-AirlockAtRest 'The door is shut'
}

# Through the airlock while the ramp is up from the start. Returns whether it is still up long after the door has shut.
function Test-KeptUpRamp([string]$Name,$Bay,[switch]$Leaving) {
    $way,$side,$dir = if ($Leaving) { 'leaving','inside','ExitDoor' } else { 'boarding','outside','BoardDoor' }
    Write-Host "$Name $way with the ramp up"
    Set-RampByConsole $false
    $first = $maps.ShipObserver.ReadInt32(0)
    $mark = Get-AirlockLogMark
    Send-ShipCommand "$($ship.$side).activate player"
    $null = Wait-Airlock "The $side door opens behind the raised ramp" { param($s) $s.$side -in $bayOpening,$bayOpen -and $s.ramp -eq $bayClosed } 8
    if ($Bay.hatch) {
        $open = Wait-AirlockLog $mark "\[Ladder\] Hatch OPEN from=$side .*height=([\d.]+)"
        Start-Sleep -Milliseconds 1500
        if ($Leaving) {
            Set-PlayerAxis x $hatchInside.x
            Set-PlayerAxis y $hatchInside.y
        } else {
            Step-UpHatch ([double]$open.Groups[1].Value)
        }
    } else {
        $seam = Wait-AirlockLog $mark "Bay OPEN_HOLD dir=$dir .*atSeam=true crossAt=\(([-\d.]+),([-\d.]+),"
        Start-Sleep -Seconds 1
        Step-ThroughBay $seam 0.15
    }
    $null = Wait-Airlock 'On the other side' { param($s) $s.aboard -ne $Leaving.IsPresent } 8
    if ($Leaving) {
        Start-Sleep -Milliseconds 700
        Move-InBay 2.0
    } elseif (!$Bay.hatch) {
        Step-Onward ([double](Wait-AirlockLog $mark 'Bay CROSSED dir=BoardDoor .*heading=([-\d.]+)').Groups[1].Value) 2.0
    }
    $null = Wait-Airlock 'Doors shut' { param($s) $s.outside -eq $bayClosed -and $s.inside -eq $bayClosed -and !$s.marked } 25
    Start-Sleep -Seconds 10
    $isUp = (Get-RampAtRest) -eq $bayClosed
    Write-Host "  The ramp is $(if ($isUp) { 'still up' } else { 'down now' })"
    $null = Save-Capture "$Name-$way-kept-up"
    Test-AirlockFrames "$Name $way with the ramp up" $first -Marked:(!$Leaving)
    $isUp
}

function Test-ConsoleBay([string]$Name,$Bay) {
    $hasSuit = $false  # for the checks of the airlock route
    $seen = @{}
    try {
        $mark = Get-AirlockLogMark
        $seen.upAfterLanding = (Test-RampConsole) -eq $bayClosed
        if (!$Bay.hatch) {
            $seen.rampDown = Test-OpenBay "$Name-ramp-down"
            $null = Watch-Bay
            Stand-InBay
            Set-RampByConsole $false
            $seen.rampUp = Test-OpenBay "$Name-ramp-up"
            $null = Watch-Bay
            Assert-Test ((Get-RampAtRest) -eq $bayClosed) "${Name}: the ramp stays up when the player goes through"
        }
        Test-RampBehindOpenDoor $Name $Bay
        $log = (Get-Content -Raw -LiteralPath (Join-Path $Run.logs "$modLog.log")).Substring($mark)
        Assert-Test ($log -notmatch '\[Airlock\] (START|STEP)') "${Name}: the mod leaves the ramp alone in safe air"

        Stand-InBay
        Set-Air $false
        if ($Bay.hatch) {
            Test-LadderBoarding $Name
            Test-LadderLeaving $Name
        } else {
            Test-AirlockBoarding $Name
            Test-AirlockLeaving $Name
        }
        Stand-InBay
        $seen.upAfterBoarding = Test-KeptUpRamp $Name $Bay
        $seen.upAfterLeaving = Test-KeptUpRamp $Name $Bay -Leaving
    } finally {
        # The game gets its rule for the air back.
        if (Get-OwnedGame) {
            $maps.ShipObserver.Write(4,[int]13)
            Start-Sleep -Milliseconds 500
        }
    }
    $seen
}
