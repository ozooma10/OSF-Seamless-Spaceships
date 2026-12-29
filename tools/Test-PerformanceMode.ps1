#requires -Version 7.2
<#
.SYNOPSIS
    Measures what performance mode saves, with the largest ship the ship builder allows or with a small one.
.DESCRIPTION
    Puts the ship at New Atlantis in a private profile. With -Mode On or Off, the player walks up to the bay, boards, stays
    inside, leaves and walks away, and the frames of each step are recorded. With -Mode Held, the player stands still in the bay
    while the ship is open, shut and unloaded in turn. Compare runs with tools/profiling/score_performance_mode.py.
    Submit it to the game queue. It needs no keyboard.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Build,  # folder with the DLLs and the assets
    [Parameter(Mandatory)][ValidateSet('On','Off','Held')][string]$Mode,
    [Parameter(Mandatory)][string]$FrameProbe,  # OSFRFrameProbe.dll of OSF Rendering, with its result.json next to it
    [ValidateSet('Largest','Marathon')][string]$ShipName = 'Largest',
    [ValidateRange(1,6)][int]$Rounds = 2,  # with more, the idle camera can take over in a Held run
    [ValidateRange(4,12)][int]$Seconds = 6
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$env:OSF_GAME_RUN_ID) { throw 'Submit this to the game queue.' }

$modName = 'OSF Seamless Spaceships'
$modLog = 'Seamless Spaceships'
$project = Split-Path $PSScriptRoot -Parent
$harness = [IO.Path]::GetFullPath('..\OSF Test Harness',$project)
. "$harness\scripts\GameQueue.ps1"
. "$harness\scripts\Development.ps1"
. "$harness\scripts\Environment.ps1"
. "$harness\scripts\Reports.ps1"
. "$PSScriptRoot\profiling\ShipRoute.ps1"
. "$PSScriptRoot\profiling\AirlockRoute.ps1"
$script:AllowInteractive = $false
$script:ArtifactRoot = Join-Path $project 'artifacts\game-tests'
$Route = 'PerformanceMode'  # for the ship route's commands
$ClosedOnly = $false
$maps = @{}
$Build = [IO.Path]::GetFullPath($Build,$project)
$FrameProbe = [IO.Path]::GetFullPath($FrameProbe,$project)
$plugin = if ($Mode -eq 'Held') { 'ShipProfile' } else { $modName }
$frames = 65536
$standOut = 2.4  # meters from the door
$awayOut = 12.5
$rampOut = 8.5  # the auto-move does not get over the end of the ramp

function Install-Build {
    $payload = "$ModRoot\$HarnessModName"
    $receipt = Get-Content -Raw -LiteralPath (Join-Path (Split-Path $FrameProbe) 'result.json') | ConvertFrom-Json
    if ($receipt.outcome -ne 'pass' -or $receipt.hash -ne (Get-FileSha256 $FrameProbe)) { throw 'Expected the frame probe.' }
    Copy-Item -LiteralPath "$Build\ShipObserver.dll","$Build\$plugin.dll","$Build\assets\$modName.ini",$FrameProbe -Destination "$payload\SFSE\Plugins"
    foreach ($tree in 'Meshes','Geometries') { Copy-Tree "$Build\assets\$tree" "$payload\$tree" }
    Set-IniValue "$payload\SFSE\Plugins\$modName.ini" ShipTransitions bPerformanceMode ([int]($Mode -eq 'On'))
    Set-IniValue "$ProfileRoot\StarfieldCustom.ini" Camera bDisableAutoVanityMode 1
    # It would trade a lighter scene for more pixels instead of frame rate.
    Set-IniValue "$ProfileRoot\StarfieldPrefs.ini" Display bDynamicResolutionEnabled 0
    if ($ShipName -eq 'Marathon') { return @{ list='00055FBF'; base='0F2C63'; modules=36; habs=4 } }
    $made = python "$PSScriptRoot\profiling\big_ship.py" --data "$($Config.Game)\Data" --out $payload
    if ($LASTEXITCODE) { throw 'Cannot make the ship.' }
    $big = $made | ConvertFrom-Json -AsHashtable
    [IO.File]::WriteAllLines("$ProfileRoot\loadorder.txt",[string[]]$big.plugin)
    [IO.File]::WriteAllLines("$ProfileRoot\plugins.txt",[string[]]"*$($big.plugin)")
    $big
}

function Connect-Observers {
    $loaded = @($game.Modules)
    foreach ($name in 'ShipObserver',$plugin) {
        $module = @($loaded | Where-Object ModuleName -eq "$name.dll")
        $built = Get-FileSha256 "$Build\$name.dll"
        if ($module.Count -ne 1 -or (Get-FileSha256 $module[0].FileName) -ne $built) { throw "The game did not load $name of this build." }
        $Run.bench.hashes[$name] = $built
        if ($name -eq $modName) { continue }
        $map = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting("Local\$name-$($game.Id)")
        $maps[$name] = $map.CreateViewAccessor()
        $map.Dispose()
    }
    $Run.bench.session = $game.Id
    if ($frameView.ReadUInt32(4) -ne $game.Id -or $frameView.ReadUInt32(8) -ne 1 -or $frameView.ReadUInt32(16)) { throw 'The frame probe is not ready.' }
}

function Add-Ship {
    $start = (Get-GameState).cellFormId
    Start-Sleep -Seconds 5
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $($big.list)"
    Start-Sleep -Seconds 10
    $script:ship = Get-ShipBay
    if ($ship.base.Substring(2) -ne $big.base) { throw "Wrong ship $($ship.base)" }
    $script:outward = Get-BayOutwardYaw
    $Run.bench.ship = $ship
    # Two technicians of the spaceport walk over the ramp.
    foreach ($id in '00252348','00252349') { Send-ShipCommand "$id.disable" }
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Send-ShipCommand 'player.setangle x 0'
}

function Stand-At([double]$Out) {
    foreach ($i in 1,2) {
        Set-ShipPosition ($ship.x+$Out*[Math]::Sin($outward)) ($ship.y+$Out*[Math]::Cos($outward)) ($ship.z+0.2)
    }
}

function Get-MetersOut { $bits = $maps.ShipObserver.ReadUInt32(48); if ($bits -and $bits -ne 7) { (($bits -shr 18)-8192.0)/100 } }

# With the game's own auto-move, because the mod loads the ship ahead for somebody who walks up to it.
function Step-ToDoor {
    $view = $maps.ShipObserver
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $view.Write(4,[int]12)
    try {
        do { Start-Sleep -Milliseconds 15; $meters = Get-MetersOut } until (($null -ne $meters -and $meters -le $standOut) -or $timer.Elapsed.TotalSeconds -gt 12)
    } finally { $view.Write(4,[int]11) }
    if ($null -eq $meters -or $meters -gt $standOut) { throw "The player did not get to the door, only to $meters m." }
}

function Step-Through([switch]$Aboard) {
    $view = $maps.ShipObserver
    $boards = $Aboard.IsPresent
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $view.Write(4,[int]$(if ($boards) { 12 } else { 15 }))
    try {
        do { Start-Sleep -Milliseconds 15; $bits = $view.ReadUInt32(48) } until (($bits -and ($bits -eq 7) -eq $boards) -or $timer.Elapsed.TotalSeconds -gt 8)
    } finally { $view.Write(4,[int]11) }
    if (!$bits -or ($bits -eq 7) -ne $boards) { throw "The player did not get $(if ($boards) { 'aboard' } else { 'out' })." }
}

# The auto-move ends in the doorway, where no door shuts. Two meters on, only performance mode shuts it.
function Step-Clear([double]$Heading) {
    $from = (Get-GameState).position
    Step-Onward $Heading 2.0
    $null = Wait-Observed 'two meters on' { (Get-GameState).position } { param($p) [Math]::Abs($p.x-$from.x)+[Math]::Abs($p.y-$from.y) -gt 1.5 } 5
}

function Set-Heading([double]$Radians) { Set-AirlockHeading ($Radians*180/[Math]::PI) }

# A still view. Memory is read outside the measured time.
function Measure-View([string]$Name,[int]$Round) {
    if ($Round -eq 1) { $null = Save-Capture $Name }
    $gpu = Get-ShipGpuSample
    Start-Sleep -Seconds 1
    $before = Get-ShipMarker
    Start-Sleep -Seconds $Seconds
    $after = Get-ShipMarker
    Add-Evidence 'window' $Name @{ round=$Round; before=$before; after=$after; dedicatedBytes=$gpu.dedicatedBytes }
    if ($after.tick -le $before.tick) { throw 'No game thread progress.' }
}

# Something that happens. Its frames count from the start until a while after the end.
function Measure-Step([string]$Name,[int]$Round,[scriptblock]$Action,[int]$After = 1500) {
    $before = [Diagnostics.Stopwatch]::GetTimestamp()
    & $Action
    Start-Sleep -Milliseconds $After
    Add-Evidence 'step' $Name @{ round=$Round; before=$before; after=[Diagnostics.Stopwatch]::GetTimestamp() }
}

function Invoke-Visit([int]$Round) {
    Write-Host "Round $Round"
    Stand-At $awayOut
    Set-Heading ($outward+[Math]::PI)
    Start-Sleep -Seconds 10
    Measure-View 'away' $Round
    Stand-At $rampOut
    Start-Sleep -Seconds 1

    $mark = Get-AirlockLogMark
    Measure-Step 'approach' $Round { Step-ToDoor } 300
    Measure-Step 'open' $Round {
        Send-ShipCommand "$($ship.outside).activate player"
        $null = Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=BoardDoor .*atSeam=true'
        $null = Wait-AirlockLog $mark 'Bay FAR_DOOR_OPENED'
    }
    Measure-Step 'board' $Round { Step-Through -Aboard }
    $heading = [double](Wait-AirlockLog $mark 'Bay CROSSED dir=BoardDoor .*heading=([-\d.]+)').Groups[1].Value
    $settings = [regex]::Matches((Get-Content -Raw -LiteralPath (Join-Path $Run.logs "$modLog.log")),'performanceMode=(true|false)')
    if (!$settings.Count -or ($settings[-1].Groups[1].Value -eq 'true') -ne ($Mode -eq 'On')) { throw "Performance mode is not $Mode." }

    Step-Clear $heading
    Measure-Step 'afterBoarding' $Round { Set-Heading $heading } 7000
    Measure-View 'inside' $Round
    Set-Heading ($heading+[Math]::PI)
    Start-Sleep -Seconds 2
    Measure-View 'insideToDoor' $Round

    $mark = Get-AirlockLogMark
    Measure-Step 'leave' $Round {
        if ($Mode -eq 'On') {
            # This opens the door only if it had shut.
            Send-ShipCommand "$($ship.inside).activate player"
            $null = Wait-AirlockLog $mark 'Bay OPEN_HOLD dir=ExitDoor .*atSeam=true'
            $null = Wait-AirlockLog $mark 'Bay FAR_DOOR_OPENED'
        }
        Step-Through
        $null = Wait-AirlockLog $mark 'Bay CROSSED dir=ExitDoor'
    }
    Step-Clear $outward
    Measure-Step 'afterLeaving' $Round { Set-Heading $outward } 8000
    Measure-View 'outside' $Round
    Set-Heading ($outward+[Math]::PI)
    Start-Sleep -Seconds 2
    Measure-View 'outsideToDoor' $Round
}

$lock = $frameMap = $frameView = $game = $null
$outcome = 'blocked'
$message = 'Setup incomplete.'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader,ModOrganizer -ErrorAction Ignore)) { throw 'Starfield or Mod Organizer is open.' }
    $dir = Start-RunArtifacts "PerformanceMode-$ShipName-$Mode"
    $Run.bench = @{
        mode=$Mode; shipName=$ShipName; rounds=$Rounds; seconds=$Seconds; frequency=[Diagnostics.Stopwatch]::Frequency; hashes=@{}
        cpu=(Get-CimInstance Win32_Processor).Name; gpu=@((Get-CimInstance Win32_VideoController).Name)
    }
    Initialize-QuickProfile @{ mods=@() }
    $big = Install-Build
    $Run.bench.made = $big
    $Run.bench.display = @(Get-Content "$ProfileRoot\StarfieldPrefs.ini" | Where-Object { $_ -match '^(iSize |bDynamicResolution|uiFrameGeneration|bEnableVsync|fRenderResolution|uiUpscal|uGlobalRendererQuality)' })
    $frameMap = [IO.MemoryMappedFiles.MemoryMappedFile]::CreateFromFile("$dir\frames.bin",[IO.FileMode]::CreateNew,'Local\OSFRFrameProbe244',[long](48+$frames*32))
    $frameView = $frameMap.CreateViewAccessor()
    $frameView.Write(0,[uint32]0x31524650)
    $null = Start-TestGame -RequiredTestMods $Run.deployedMods -RequireClosedMO2
    $game = Get-OwnedGame
    $null = $game.Handle  # without it there is no exit code later
    Connect-Observers
    Add-Ship
    if ($Mode -eq 'Held') {
        Invoke-BayResidency
    } else {
        $maps.ShipObserver.Write(4,[int]11)
        for ($i=1; $i -le $Rounds; $i++) { Invoke-Visit $i }
    }
    Start-Sleep -Milliseconds 500
    if ($frameView.ReadUInt32(12) -gt $frames) { throw 'Too many frames for the probe.' }
    $outcome = 'passed'
    $message = 'Captured. Compare the runs with score_performance_mode.py.'
} catch {
    $message = "$($_.Exception.Message) $($_.ScriptStackTrace)"
    Write-Warning $message
    if ($game -and !$game.HasExited) { try { $null = Save-Capture 'blocked' } catch { Write-Warning $_ } }
} finally {
    try {
        if ($script:Session) { try { Stop-TestGame } catch { $outcome = 'blocked'; Write-Warning "Could not close the game: $_" } }
        foreach ($name in @($maps.Keys)) {
            $bytes = [byte[]]::new(64+16*[Math]::Min($maps[$name].ReadInt32(0),524288))
            $null = $maps[$name].ReadArray(0,$bytes,0,$bytes.Length)
            [IO.File]::WriteAllBytes("$dir\$name.bin",$bytes)
            $maps[$name].Dispose()
        }
        if ($script:Run) {
            Finish-RunArtifacts $outcome $message
            if (!$Run['temporaryCleanup'] -or $Run.temporaryCleanup.status -ne 'removed') { $outcome = 'blocked' }
        }
    } finally {
        foreach ($open in $frameView,$frameMap,$game,$lock) { if ($open) { $open.Dispose() } }
    }
}
Write-Host "$outcome $message"
exit @{ passed=0; failed=1; blocked=2 }[$outcome]
