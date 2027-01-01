#requires -Version 7.2
<#
.SYNOPSIS
    Check the native transition room between fixed interiors or a ship and station (-Docked).
    Use the game queue. The measured walks use the game's auto-move.
#>
[CmdletBinding()]
param(
    [switch]$Film,
    [switch]$Docked,
    [switch]$Survey,
    [string]$HarnessRoot = (Join-Path $PSScriptRoot '..\..\..\OSF Test Harness'),
    [ValidateSet('TheEye','TheDen','Trident','TheClinic')][string]$DockTarget = 'TheEye',
    [ValidateSet('SilentRunner','Stronghold','Marathon')][string]$HomeShip = 'SilentRunner',
    [ValidateRange(1,5)][int]$Rounds = 1,
    [switch]$DeckProfile,
    [switch]$WalkDeck,
    [switch]$ShipDeck,
    [ValidateSet('Inset','Extended','BothInset','Matched','Flush','Sloped','TrueDeck')][string]$ShipEdge,
    [switch]$MatchChamberLights,
    [switch]$ChamberCubemap,
    [switch]$ChamberSpaceCube,
    [switch]$ChamberEV2,
    [switch]$ChamberTonemap,
    [switch]$ChamberReflectionProbe,
    [switch]$ChamberCombined,
    [switch]$ChamberCombined5k,
    [switch]$AirlockVolumeParity,
    [switch]$AirlockLightParity,
    [switch]$AirlockEnvelopeParity,
    [switch]$AirlockTrueDeckParity,
    [switch]$AirlockContinuity,
    [switch]$WithCompanion,
    [switch]$Vertical,
    [switch]$SaveLoad,
    [switch]$TraceExposure,
    [switch]$TraceRenderState,
    [switch]$ExtendDen,
    [switch]$ExtendDenCrest,
    [switch]$DenDescent
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($Survey -and !$Docked) { throw '-Survey requires -Docked.' }
if ($WalkDeck -and !$DeckProfile) { throw '-WalkDeck requires -DeckProfile.' }
if ($ShipDeck -and !$WalkDeck) { throw '-ShipDeck requires -DeckProfile -WalkDeck.' }
$flushFilm = ($ShipEdge -in 'Flush','Sloped','TrueDeck') -and $Docked -and ($Film -or $ShipEdge -eq 'TrueDeck') -and $DockTarget -in 'TheDen','TheEye','Trident','TheClinic' -and !$Survey -and !$DeckProfile
$lighting = @($MatchChamberLights, $ChamberCubemap, $ChamberSpaceCube, $ChamberEV2, $ChamberTonemap, $ChamberReflectionProbe, $ChamberCombined, $ChamberCombined5k, $AirlockVolumeParity, $AirlockLightParity, $AirlockEnvelopeParity, $AirlockTrueDeckParity | Where-Object { $_ })
if ($lighting.Count -gt 1) {
    throw 'Choose only one chamber lighting control.'
}
if ($lighting.Count -and !$flushFilm) {
    throw 'Chamber lighting controls require the private -Docked -Film -ShipEdge Flush, Sloped or TrueDeck comparison (TheDen, TheEye or Trident).'
}
if ($TraceExposure -and $TraceRenderState) {
    throw 'Choose either -TraceExposure or -TraceRenderState.'
}
if ($AirlockContinuity -and !$AirlockLightParity -and !$AirlockEnvelopeParity -and !$AirlockTrueDeckParity) {
    throw '-AirlockContinuity requires -AirlockLightParity, -AirlockEnvelopeParity or -AirlockTrueDeckParity.'
}
if ($TraceExposure -and (!$flushFilm -or $ShipEdge -ne 'Flush' -or $DockTarget -ne 'TheDen' -or $MatchChamberLights -or $ChamberCubemap -or $ChamberSpaceCube -or $ChamberTonemap -or $ChamberReflectionProbe -or $ChamberCombined -or $ChamberCombined5k -or $AirlockVolumeParity -or $AirlockLightParity -or $AirlockEnvelopeParity -or $AirlockTrueDeckParity -or $AirlockContinuity)) {
    throw '-TraceExposure requires the private Flush Den film with original EV4 or -ChamberEV2.'
}
if ($TraceRenderState -and (!$flushFilm -or !$Film -or $MatchChamberLights -or $ChamberCubemap -or $ChamberEV2)) {
    throw '-TraceRenderState requires the private Flush, Sloped or TrueDeck film with original EV4, -ChamberTonemap, -ChamberSpaceCube, -ChamberReflectionProbe, -ChamberCombined, -ChamberCombined5k, -AirlockVolumeParity, -AirlockLightParity, -AirlockEnvelopeParity or -AirlockTrueDeckParity.'
}
if ($ShipEdge -and !$ShipDeck -and !$flushFilm) {
    throw '-ShipEdge requires the private -ShipDeck survey or Flush/Sloped/TrueDeck with -Docked -Film (TheDen, TheEye or Trident).'
}
$denModes = @($ExtendDen, $ExtendDenCrest, $DenDescent | Where-Object { $_ })
if ($denModes.Count -gt 1) { throw 'Choose only one Den survey mode.' }
if ($denModes.Count -and (!$WalkDeck -or $ShipDeck)) {
    throw 'Den walk modes require the separate station survey with -DeckProfile -WalkDeck.'
}
if ($DeckProfile -and (!$Docked -or $DockTarget -ne 'TheDen' -or $Survey -or $Film)) {
    throw 'Use -DeckProfile only with -Docked -DockTarget TheDen, without -Survey or -Film.'
}
if ($PSBoundParameters.ContainsKey('DockTarget') -and !$Docked) { throw '-DockTarget requires -Docked.' }
if ($WithCompanion -and (!$Docked -or $Survey -or $DeckProfile)) { throw '-WithCompanion requires -Docked without -Survey or -DeckProfile.' }
if ($Rounds -gt 1 -and (!$Docked -or $Survey -or $DeckProfile -or $Film)) { throw '-Rounds > 1 requires unfilmed -Docked without -Survey or -DeckProfile.' }
if ($HomeShip -ne 'SilentRunner' -and !$Docked) { throw '-HomeShip requires -Docked.' }
if ($Vertical -and (!$Docked -or $Film -or $Survey -or $DeckProfile -or $ShipEdge)) { throw '-Vertical requires unfilmed -Docked without -Survey, -DeckProfile or -ShipEdge.' }
if ($SaveLoad -and (!$Docked -or $Film -or $Survey -or $DeckProfile -or $Vertical)) { throw '-SaveLoad requires unfilmed -Docked without -Survey, -DeckProfile or -Vertical.' }
if (!$env:OSF_GAME_RUN_ID) { throw 'Use Submit-GameRun.ps1 for this live test.' }
$project = [IO.Path]::GetFullPath('..\..',$PSScriptRoot)
$bin = "$project\build\airlock-proof"
$plugin = if ($Docked) { 'OSFDockedRoom.esm' } else { 'OSFTransitionRoom.esm' }
$HarnessRoot = [IO.Path]::GetFullPath($HarnessRoot)
. "$HarnessRoot\scripts\Common.ps1"
. "$HarnessRoot\scripts\Environment.ps1"
. "$HarnessRoot\scripts\Reports.ps1"
. "$PSScriptRoot\..\profiling\ShipRoute.ps1"
if ($Docked) { . "$PSScriptRoot\Docked.ps1" }
if ($Film) {
    if (Test-Path -LiteralPath "$project\..\OSF Seamless\tools\live\Film.ps1") {
        . "$PSScriptRoot\..\..\..\OSF Seamless\tools\live\Film.ps1"
    } else {
        . "$PSScriptRoot\..\..\..\OSF Seamless Transitions\tools\live\Film.ps1"
    }
}
$Route = 'TransitionRoom'
$script:currentRound = 1
$script:AllowInteractive = $false
$script:ArtifactRoot = "$project\artifacts\game-tests"
$script:StateRoot = "$HarnessRoot\state\transition-room"
$script:Config.TestProfile = 'OSF Transition Room'
$script:ProfileRoot = "$($Config.MO2)\profiles\$($Config.TestProfile)"
$script:HarnessModName = 'OSF Transition Room - Payload'
$script:AutoLoadModName = 'OSF Transition Room - Loader'
$outputMod = 'OSF Transition Room - Output'
$required = @($outputMod,$HarnessModName,$AutoLoadModName)

function Initialize-RoomProfile {
    $source = "$($Config.MO2)\profiles\$($Config.SourceProfile)"
    $library = @(foreach ($line in Get-Content "$source\modlist.txt") {
        if ($line.StartsWith('+') -and (Test-Path -LiteralPath "$ModRoot\$($line.Substring(1))\SFSE\Plugins\versionlib-1-16-244-0.bin")) {
            $line.Substring(1)
        }
    })
    if ($library.Count -ne 1) { throw 'Need one enabled Address Library for 1.16.244.' }
    if ($TraceExposure -or $TraceRenderState) {
        # Only these offline images have verified offsets for the renderer calls.
        $exe = Join-Path $Config.Game 'Starfield.exe'
        $ids = "$ModRoot\$($library[0])\SFSE\Plugins\versionlib-1-16-244-0.bin"
        if ((Get-FileHash -LiteralPath $exe).Hash -ne '7E9ADB1414A8E1B325E5E1F097B9B17B78DEB7EEBEDA37A333351A43A60F9D28' -or
            (Get-FileHash -LiteralPath $ids).Hash -ne '299EA1B4DA35B42E9BF1B8ED94FA980694A4DCBEBFC7693201619C4C08FA49D8') {
            throw '[blocked] Unverified renderer build or Address Library.'
        }
    }
    if (!(Read-JsonFile "$FixtureRoot\fixture.json").validated) { throw 'The harness seed needs validation.' }
    New-TemporaryMO2Directory profiles $ProfileRoot
    foreach ($name in $required) { New-TemporaryMO2Directory mods "$ModRoot\$name" }
    foreach ($file in Get-ChildItem -LiteralPath $source -File | Where-Object Extension -In '.ini','.ccc') {
        Copy-Item -LiteralPath $file.FullName -Destination $ProfileRoot
    }
    Write-JsonFile "$ProfileRoot\.osf-test-harness.json" @{harnessRoot=$HarnessRoot}
    $required + $library | ForEach-Object { "+$_" } | Set-Content "$ProfileRoot\modlist.txt"
    $order = @($plugin)
    $override = if ($ChamberEV2) {
        'OSFChamberEV2.esm'
    } elseif ($ChamberTonemap) {
        'OSFChamberTonemap.esm'
    } elseif ($ChamberReflectionProbe) {
        'OSFChamberReflectionProbe.esm'
    } elseif ($ChamberCombined) {
        'OSFChamberCombined.esm'
    } elseif ($ChamberCombined5k) {
        'OSFChamberCombined5k.esm'
    } elseif ($AirlockVolumeParity) {
        'OSFAirlockVolumeParity.esm'
    } elseif ($AirlockLightParity) {
        'OSFAirlockLightParity.esm'
    } elseif ($AirlockEnvelopeParity) {
        'OSFAirlockEnvelopeParity.esm'
    } elseif ($AirlockTrueDeckParity) {
        'OSFAirlockTrueDeckParity.esm'
    } elseif ($ChamberSpaceCube) {
        'OSFChamberSpaceCube.esm'
    } elseif ($ChamberCubemap) {
        'OSFChamberCubemap.esm'
    } elseif ($MatchChamberLights) {
        'OSFChamberLights.esm'
    }
    if ($override) { $order += $override }
    $order | ForEach-Object { "*$_" } | Set-Content "$ProfileRoot\plugins.txt"
    $order | Set-Content "$ProfileRoot\loadorder.txt"
    $script:SaveRoot = Assert-ChildPath "$GameDocuments\OSFTestingFixture" "$GameDocuments\OSFTestingFixture\$($Run.id)"
    $Run.saveDirectory = $SaveRoot
    Write-JsonFile "$SaveRoot\.osf-test-harness.json" @{harnessRoot=$HarnessRoot}
    Set-IniValue "$ProfileRoot\settings.ini" General LocalSaves false
    Set-IniValue "$ProfileRoot\settings.ini" General LocalSettings true
    Set-IniValue "$ProfileRoot\settings.ini" custom_overwrites ($Config.Executable.Replace(' ','%20')) $outputMod
    foreach ($ini in 'Starfield.ini','StarfieldCustom.ini') {
        Set-IniValue "$ProfileRoot\$ini" General sLocalSavePath "OSFTestingFixture\$($Run.id)\"
        Set-IniValue "$ProfileRoot\$ini" General bAllowTransitionCells 1
    }
    foreach ($key in 'bSaveOnPause','bSaveOnTravel','bSaveOnWait','bSaveOnRest') {
        Set-IniValue "$ProfileRoot\StarfieldPrefs.ini" GamePlay $key 0
    }
    $payload = "$ModRoot\$HarnessModName"
    $plugins = "$payload\SFSE\Plugins"
    $loader = "$ModRoot\$AutoLoadModName\SFSE\Plugins"
    $null = New-Item -ItemType Directory -Path $plugins,$loader
    Copy-Item "$HarnessRoot\build\bin\OSFTestHarness.dll" $plugins
    Copy-Item "$ModRoot\OSF Testing - Auto Load\SFSE\Plugins\AutoStartSFSE.dll" $loader
    $room = if ($Vertical) { "$bin\vertical" } elseif ($ShipEdge) { "$bin\ship-edge\$ShipEdge" } else { $bin }
    # Pin the filmed control's observer and matching source beside the candidate
    # geometry so survey and companion builds can keep using their own observer.
    $observerBin = if ($flushFilm -and $Film -and !$WithCompanion) { $room } else { $bin }
    $observerSource = if ($flushFilm -and $Film -and !$WithCompanion) { $room } else { "$PSScriptRoot\observer" }
    $files = @{
        $plugin = "$room\$plugin"
        'SFSE\Plugins\RoomObserver.dll' = "$observerBin\RoomObserver.dll"
    }
    if ($WithCompanion) {
        $files['SFSE\Plugins\RoomCompanion.dll'] = "$bin\RoomCompanion.dll"
        Copy-Item "$PSScriptRoot\observer\RoomCompanion.cpp" $Run.path
    }
    if ($override) {
        $files[$override] = "$room\$override"
        Copy-Item "$PSScriptRoot\chamber_lights.py" $Run.path
    }
    if ($TraceExposure) {
        $files['SFSE\Plugins\RoomExposure.dll'] = "$bin\RoomExposure.dll"
        Copy-Item "$PSScriptRoot\observer\RoomExposure.cpp" $Run.path
    }
    if ($TraceRenderState) {
        $files['SFSE\Plugins\RoomRenderState.dll'] = "$bin\RoomRenderState.dll"
        Copy-Item "$PSScriptRoot\observer\RoomRenderState.cpp" $Run.path
    }
    if ($AirlockContinuity) {
        $files['SFSE\Plugins\RoomContinuity.dll'] = "$bin\RoomContinuity.dll"
        Copy-Item "$PSScriptRoot\observer\RoomContinuity.cpp" $Run.path
    }
    if ($ShipEdge) {
        $mesh = 'Meshes\OSFShipEdge\Floor.nif'
        $files[$mesh] = "$room\$mesh"
        $null = New-Item -ItemType Directory -Path "$payload\Meshes\OSFShipEdge"
        Copy-Item "$PSScriptRoot\ship_edge.py" $Run.path
        $Run.shipEdgeInsetMm = switch ($ShipEdge) {
            'Extended' { -250 }
            'Flush' { 0 }
            'Sloped' { 0 }
            'TrueDeck' { 0 }
            default { 200 }
        }
        $Run.chamberEdgeInsetMm = if ($ShipEdge -in 'BothInset','Matched') { 200 } else { 0 }
        if ($ShipEdge -in 'Matched','Flush') { $Run.sharedFloorTopMm = -5.273 }
        if ($ShipEdge -eq 'Sloped') { $Run.sharedFloorProfile = 'ramp-0-810mm-plateau-0mm' }
        if ($ShipEdge -eq 'TrueDeck') { $Run.sharedFloorProfile = 'stock-0mm-true-deck' }
    }
    $Run.hashes = @{}
    foreach ($file in $files.GetEnumerator()) {
        $name = Split-Path $file.Key -Leaf
        $target = Join-Path $payload $file.Key
        Copy-Item -LiteralPath $file.Value -Destination $target
        $Run.hashes[$name] = (Get-FileHash -LiteralPath $target).Hash
        if ($Run.hashes[$name] -ne (Get-FileHash -LiteralPath $file.Value).Hash) { throw "Wrong staged $name" }
    }
    $expectedFloorHash = if ($ShipEdge -eq 'Sloped') {
        'B7BA0506A2258E16613AF442B5B55401ED613B3F22906F207F8C69B96515CD3B'
    } elseif ($ShipEdge -eq 'TrueDeck') {
        '76E1D3986F976F34F0AC4C3B14A51C8AA6EF197266FC4B2EAC9A8FD449CB003F'
    } else {
        'CA04D81C773912CF4CB723308F802CEC95C026F2F0CB4E2C5432CA11679631F7'
    }
    if (($override -or $TraceExposure -or $TraceRenderState) -and (
        $Run.hashes[$plugin] -ne '397761C3BE427357B4B0A12BA45199EDF584E37C36E104DE4514FB33AA01C746' -or
        $Run.hashes['Floor.nif'] -ne $expectedFloorHash)) {
        throw '[blocked] Unexpected lighting comparison master or floor.'
    }
    if ($override) {
        $expected = if ($ChamberEV2) {
            'E468395D02F7C4DCA81C0F596B8EC8A4C8CBD3EFB7D6422BCBC5D7FCD5A69106'
        } elseif ($ChamberTonemap) {
            '6433BB6B6E5259579AD0111995BAF41CFF437D9663DCD828D86184D0979190C7'
        } elseif ($ChamberReflectionProbe) {
            'C2562E1DB8D55763D5572EAFEE0F6925D68E159D41486D61527922C3B4DF424A'
        } elseif ($ChamberCombined) {
            '4F4EE23CF17CB6D2C73BB2FC4A75BF5D6296FF74BFD94F27341D4EA8ED998308'
        } elseif ($ChamberCombined5k) {
            '513AA77D585D3FE1D0D71C82E4C02B64782AAD202F94541B227B613E92F32016'
        } elseif ($AirlockVolumeParity) {
            'A959704E29C253EB75822F7253EFB66B229620F29AD6F78C2CB562353F2906C7'
        } elseif ($AirlockLightParity) {
            '2658BAD819F14B981D2AE2EE7609E01FFD327FD1F2A0332A8CA16E6F979DA2F1'
        } elseif ($AirlockEnvelopeParity) {
            '1859834B1288DB856DB0D60AB67F6FD6EC0C5C889C268941CE3463302141A1BE'
        } elseif ($AirlockTrueDeckParity) {
            '083594CD937163282C536200CD8D11F2496051890656D19F63E79BDB8241DFB7'
        } elseif ($ChamberSpaceCube) {
            '59E552D5B054710790854B21E1959FAD646929249592EA6E08B16B6CE642EFD4'
        } elseif ($ChamberCubemap) {
            '351F56FAC22B44FD1401907E5B8DD1DAAD0BE8350F8AB0C15AF7E81275762E9C'
        } else {
            'A63E8EFFD9020AC762881594CDD0CD0FDFDEFBA770DA9FAA8E757D9772FB29DC'
        }
        if ($Run.hashes[$override] -ne $expected) {
            throw '[blocked] Unexpected lighting comparison payload.'
        }
        Copy-Item "$payload\$override" $Run.path
    }
    Copy-Item "$payload\$plugin",$PSCommandPath,"$PSScriptRoot\transition_room.py","$observerSource\RoomObserver.cpp",
        "$observerSource\Dock.h","$observerSource\Orbit.h","$PSScriptRoot\Docked.ps1",
        "$PSScriptRoot\deck_height.py" $Run.path
}

function Read-Room {
    if (!(Test-Path -LiteralPath $observerLog)) { return }
    $row = Get-Content -LiteralPath $observerLog -Tail 10 | Where-Object { $_ -match '\[Room\] cell=' } | Select-Object -Last 1
    if (!$row) { return }
    $fields = @{}
    foreach ($pair in [regex]::Matches($row,'\b(\w+)=(\S+)')) {
        $fields[$pair.Groups[1].Value] = $pair.Groups[2].Value
    }
    foreach ($key in 'A','B','RA','RB') {
        if (!$fields[$key]) { return }
        $id,$open,$link,$transition,$inside = $fields[$key].Split(':')
        $fields[$key] = @{ id=$id; open=[int]$open; link=$link; transition=$transition; inside=[int]$inside }
    }
    $fields
}

function Save-RoomState([string]$Name) {
    $state = Get-GameState
    $data = @{game=$state; observer=Read-Room}
    if ($Docked -and $Run.ContainsKey('kits')) { $data.local = Get-RoomPosition $state }
    $Run.stages[$Name] = $data
    Add-Evidence 'stage' $Name $data
    Write-Host "$Name $('{0:X8}' -f $state.cellFormId) $($state.position | ConvertTo-Json -Compress)"
    $null = Save-Capture $Name
}

function Wait-RoomCell([string]$Id,[string]$Phase) {
    $profiler = "$HarnessRoot\build\bin\OSFBootProfile.exe"
    $profile = "$($Run.path)\wait-$Phase.prof"
    $null = Wait-Observed $Phase {
        try { Get-GameState } catch {
            # Only retry a read. Never replay a door activation after failure.
            if ($_.Exception.Message -ne '[blocked] Game command status failed: Could not open JSON file') { throw }
            Start-Sleep -Milliseconds 150
            Get-GameState
        }
    } {
        param($s)
        if ($s.snapshotAgeMs -gt 950 -and (Test-Path $profiler) -and !(Test-Path $profile)) {
            $owned = Get-OwnedGame
            if ($owned) {
                # The profiler's end time is measured from process startup.
                $until = [Math]::Ceiling(((Get-Date) - $owned.StartTime).TotalSeconds + .6)
                & $profiler --pid $owned.Id --seconds $until --tick-ms 50 --wait-ms 100 --out $profile | Out-Host
            }
        }
        $s.loaded -and !$s.snapshotStale -and ('{0:X8}' -f $s.cellFormId) -eq $Id
    } 12
    $null = Wait-Observed "Observer agrees on $Id" { Read-Room } {
        param($r) $r -and $r.cell -eq $Id -and $r.loading -eq '0' -and $r.fader -eq '0'
    } 6
    Start-Sleep -Milliseconds 700
}

function Wait-RoomDoor([string]$Side,[int]$State) {
    $null = Wait-Observed "$Side state $State" { Read-Room } {
        param($r) $r -and $r[$Side].open -eq $State
    } 8
}

function Get-RoomPosition($State) {
    $p = $State.position
    if (!$Docked) { return $p }
    $cell = '{0:X8}' -f $State.cellFormId
    if ($cell -eq $cells.Room) { return $p }
    $kit = if ($cell -eq $cells.A) { $Run.kits.A } elseif ($cell -eq $cells.B) { $Run.kits.B } else { throw "Unexpected cell $cell" }
    $dx = $p.x - [double]$kit.x
    $dy = $p.y - [double]$kit.y
    $c = [Math]::Cos([double]$kit.yaw)
    $s = [Math]::Sin([double]$kit.yaw)
    @{x=$dx*$c-$dy*$s; y=$dx*$s+$dy*$c; z=$p.z-[double]$kit.z}
}

function Invoke-RoomWalk([string]$Side,[int]$Direction,[string]$Stage) {
    Wait-RoomDoor $Side 1
    $start = Get-GameState
    Assert-Test (!$start.snapshotStale -and (Get-RoomPosition $start).y*$Direction -lt -.6) "Facing the threshold at $Stage" $start.position
    $null = $walkEvent.Set()
    $null = Wait-Observed "Cross the open door at $Stage" { Get-GameState } {
        param($s)
        $s.loaded -and !$s.snapshotStale -and $s.cellFormId -eq $start.cellFormId -and (Get-RoomPosition $s).y*$Direction -gt 1
    } 7
    Start-Sleep -Milliseconds 700
}

function Invoke-RoomCrossing([string]$From,[string]$To,[int]$Sign,[switch]$Walk) {
    $phase = if ($Walk) { if ($script:currentRound -gt 1) { "r$($script:currentRound)-walk-$From" } else { "walk-$From" } } else { $From }
    $entry = $ids[$From]
    $exitDoor = $ids["R$To"]
    $heading = if ($Sign -eq 1) { 0 } else { 180 }
    if ($Docked) { $heading = ($heading + [double]$Run.kits[$From].yaw * 180 / [Math]::PI + 360) % 360 }
    # A half-turn at a rotated port can wrap close to zero. Keep exponents out of the console command.
    Send-ShipCommand ('player.setangle z ' + $heading.ToString('0.###############',[Globalization.CultureInfo]::InvariantCulture))
    Send-ShipCommand "player.setangle x 0"
    if (!$Walk) { Send-ShipCommand "player.setpos y $(-1.85*$Sign)" }
    Start-Sleep -Milliseconds 500
    Save-RoomState "$phase-start"
    $door = (Read-Room)[$From]
    Assert-Test ($door.id -eq $entry -and $door.link -eq $ids[$To] -and $door.transition -eq $cells.Room) "Endpoint $From has native transition data" $door
    if ($door.open -eq 1) {
        Send-ShipCommand "$entry.activate player"
        Wait-RoomDoor $From 3
    }
    Send-ShipCommand "$entry.activate player"
    Wait-RoomDoor $From 1
    Save-RoomState "$phase-open"
    Assert-Test (('{0:X8}' -f (Get-GameState).cellFormId) -eq $cells[$From]) 'Opening alone left the player in place'
    # Fit both native transfers inside the recorder's 30 seconds. Keep the
    # setup and destination screenshots outside the docked recording window.
    $clip = if ($Docked -and $Walk -and $Film) { Start-Film "crossing-$From" }
    try {
        if ($Walk) {
            if ($WithCompanion -and $From -eq 'A' -and $script:currentRound -eq 1) {
                # Ensure Sarah starts aboard the ship before the first round; never moveto her during the crossings.
                Send-ShipCommand '00005986.moveto player'
                Start-Sleep -Milliseconds 300
                $st = Get-GameState
                $kit0 = $Run.kits[$From]
                $yaw0 = [double]$kit0.yaw
                $c0 = [Math]::Cos($yaw0); $s0 = [Math]::Sin($yaw0)
                $pLoc0 = Get-RoomPosition $st
                $ci = [Globalization.CultureInfo]::InvariantCulture
                $s0x = [double]$kit0.x + ($pLoc0.x + 0.55) * $c0 + ($pLoc0.y - 1.10 * $Sign) * $s0
                $s0y = [double]$kit0.y - ($pLoc0.x + 0.55) * $s0 + ($pLoc0.y - 1.10 * $Sign) * $c0
                Send-ShipCommand ('00005986.setpos x ' + $s0x.ToString('F3',$ci))
                Send-ShipCommand ('00005986.setpos y ' + $s0y.ToString('F3',$ci))
                Send-ShipCommand ('00005986.setpos z ' + $st.position.z.ToString('F3',$ci))
                Start-Sleep -Milliseconds 250
            }
            Invoke-RoomWalk $From $Sign "$phase-in"
            if ($WithCompanion) {
                $pState = Get-GameState
                $kit = $Run.kits[$From]
                $yaw = [double]$kit.yaw
                $c = [Math]::Cos($yaw)
                $s = [Math]::Sin($yaw)
                # Place Sarah strictly inside TransitionCellBound (|x|<=0.70, localY*Sign in [0.75,3.25])
                # behind and beside the player (~0.70 m separation, no capsule push or camera occlusion),
                # and hold her AI package across the doorway pause just like production BayAirlock.
                $localX = 0.50
                $localY = 0.90 * $Sign
                $sx = [double]$kit.x + $localX * $c + $localY * $s
                $sy = [double]$kit.y - $localX * $s + $localY * $c
                $sz = $pState.position.z
                $ci = [Globalization.CultureInfo]::InvariantCulture
                Send-ShipCommand '00005986.setrestrained 1'
                Send-ShipCommand ('00005986.setpos x ' + $sx.ToString('F3',$ci))
                Send-ShipCommand ('00005986.setpos y ' + $sy.ToString('F3',$ci))
                Send-ShipCommand ('00005986.setpos z ' + $sz.ToString('F3',$ci))
                Start-Sleep -Milliseconds 300
            }
        } else {
            Send-ShipCommand "player.setpos y $(1.45*$Sign)"
            Start-Sleep -Milliseconds 1200
        }
        Save-RoomState "$phase-threshold"
        $state = Get-GameState
        $threshold = Get-RoomPosition $state
        $Run.floor[$phase] = $threshold.z
        Assert-Test ((Read-Room)[$From].inside -eq 1) "Native volume includes the player at $From"
        Assert-Test (('{0:X8}' -f $state.cellFormId) -eq $cells[$From] -and $threshold.y*$Sign -gt 1) 'Inside the projected chamber before closing' $state
        Send-ShipCommand "$entry.activate player"
        Wait-RoomCell $cells.Room "Native entry from $From"
        Save-RoomState "$phase-room"
        if ($Docked) { Test-DockState 'Room' }
        $localY = $threshold.y - 2*$Sign
        $inRoom = Get-RoomPosition (Get-GameState)
        Assert-Test ([Math]::Abs($inRoom.y - $localY) -lt .35 -and [Math]::Abs($inRoom.x) -lt .35) 'Entry preserved position relative to the near door' $inRoom
        $room = Read-Room
        Assert-Test ($room.RA.link -eq $ids.A -and $room.RB.link -eq $ids.B -and
            $room.RA.transition -eq $cells.Room -and $room.RB.transition -eq $cells.Room) 'Engine linked both chamber exits' $room
        Send-ShipCommand "$exitDoor.activate player"
        Wait-RoomCell $cells[$To] "Native exit to $To"
        Wait-RoomDoor $To 1
    } finally {
        if ($clip) { Stop-RoomFilm $clip }
    }
    if ($clip) { Test-RoomFilm $clip $From }
    Save-RoomState "$phase-arrival"
    $arrival = Get-RoomPosition (Get-GameState)
    $expectedX = if ($Docked) { 0 } else { -16*$Sign }
    Assert-Test ([Math]::Abs($arrival.y - ($localY - 2*$Sign)) -lt .35 -and [Math]::Abs($arrival.x - $expectedX) -lt .35) 'Exit preserved position relative to the far door' $arrival
    if ($Walk) {
        Invoke-RoomWalk $To $Sign "$phase-out"
        if ($WithCompanion) { Send-ShipCommand '00005986.setrestrained 0' }
        Save-RoomState "$phase-clear"
        Assert-Test ((Read-Room)[$To].inside -eq 0) "Player cleared the chamber on foot in $To"
        if ($Docked -and $To -eq 'B') { Test-DockState $To }
    }
}

function Test-RoomWalk([string]$From,[string]$To,[int]$Sign) {
    if ($Film) {
        $state = Get-GameState
        if (!$state.loaded -or $state.snapshotStale) { throw '[blocked] Need fresh gameplay to film the crossing.' }
    }
    if (!$Film -or $Docked) {
        Invoke-RoomCrossing $From $To $Sign -Walk
        return
    }
    $clip = Start-Film "crossing-$From"
    try {
        Invoke-RoomCrossing $From $To $Sign -Walk
    } finally {
        Stop-RoomFilm $clip
    }
    Test-RoomFilm $clip $From
}

function Stop-RoomFilm([string]$Clip) {
    Stop-Film $Clip
    if (!$script:Filming.WaitForExit(5000) -or $script:Filming.ExitCode -ne 0) {
        throw "[blocked] Recording failed in $Clip."
    }
}

function Test-RoomFilm([string]$Clip,[string]$From) {
    $recording = Read-JsonFile "$Clip\recording.json"
    $video = $recording.video
    $expected = 4L * $video.width * $video.height * $video.frames
    Assert-Test ($recording.completed -and $video.frames -gt 0 -and (Get-Item "$Clip\video.bgra").Length -eq $expected) "Captured walk from $From" $video
}

function Measure-RoomFloor {
    # Include transfer frames and excursions between screenshots, including the
    # first sample in the destination before the door finishes opening.
    $observations = Get-Content -LiteralPath $observerLog
    $Run.swaps = @($observations -match 'PositionPlayer from=')
    $Run.prevented = @($observations -match 'Prevented ')
    Assert-Test ($Run.prevented.Count -eq 0) 'No moves or nested transfers needed intervention' $Run.prevented
    if ($WithCompanion) {
        $compLog = "$($Run.logs)\RoomCompanion.log"
        $compLines = if (Test-Path -LiteralPath $compLog) { @(Get-Content -LiteralPath $compLog) } else { @() }
        $Run.companionTransfers = @($compLines -match '\[Companion\] Transferred ref=00005986 ')
        $baseLegs = @(
            "visitor=61439 from=$($cells.A) to=$($cells.Room) after=$($cells.Room)",
            "visitor=61386 from=$($cells.Room) to=$($cells.B) after=$($cells.B)",
            "visitor=61439 from=$($cells.B) to=$($cells.Room) after=$($cells.Room)",
            "visitor=61386 from=$($cells.Room) to=$($cells.A) after=$($cells.A)"
        )
        $expectedComp = 4 * $Rounds
        $legsOk = $Run.companionTransfers.Count -eq $expectedComp
        for ($i = 0; $legsOk -and $i -lt $expectedComp; $i++) {
            if (!$Run.companionTransfers[$i].Contains($baseLegs[$i % 4])) { $legsOk = $false }
        }
        Assert-Test $legsOk "Companion Sarah transferred natively across all $expectedComp airlock legs without deadlock" $Run.companionTransfers
    }
    $count = if ($Docked) { 4 * $Rounds } else { 8 }
    Assert-Test ($Run.swaps.Count -eq $count -and @($Run.swaps -match 'returned=true to=\w+ z=').Count -eq $count) "$count player transfers were recorded" $Run.swaps
    $pattern = $cells.Values -join '|'
    $tracking = !$Docked
    $heights = foreach ($line in $observations) {
        if ($line -match '\[Dock\] mounted=' ) { $tracking = $true }
        if ($tracking -and $line -match "\[Room\] (cell|PositionPlayer from)=($pattern) ") {
            foreach ($match in [regex]::Matches($line, ' z(?:Min|Max)?=(\S+)')) {
                [double]$match.Groups[1].Value
            }
        }
    }
    $range = $heights | Measure-Object -Minimum -Maximum
    $Run.floorRange = @{ min=$range.Minimum; max=$range.Maximum }
    if ($Docked) {
        $Run.floorLogLines = $observations.Count
        return $observations -join "`n"
    }
    $range
}

function Test-RoomFloor($measurement) {
    if (!$Docked -or $Rounds -gt 1) {
        $minZ = $Run.floorRange.min
        $maxZ = $Run.floorRange.max
        Assert-Test ($minZ -gt -.01 -and $maxZ -lt .01) "Height stayed within 10 mm across $Rounds round(s) (min=$([Math]::Round($minZ*1000,2)) mm max=$([Math]::Round($maxZ*1000,2)) mm)" $Run.floorRange
        return
    }
    # Run the same scorer as offline replay, on the frozen pre-undock observations.
    $request = @{result=$Run; log=$measurement} | ConvertTo-Json -Depth 30 -Compress
    $json = $request | & python -B -X utf8 "$($Run.path)\deck_height.py"
    if ($LASTEXITCODE -ne 0 -or !$json) { throw '[blocked] Cannot score deck evidence.' }
    $Run.floorCheck = $json | ConvertFrom-Json -AsHashtable
    $check = $Run.floorCheck
    if ($check.status -eq 'unverified') {
        throw "[blocked] Deck evidence incomplete. $($check.missing -join ', ')"
    }
    $message = if ($check.passed) {
        "Deck check $($check.status) with maximum error $($check.maxObservedErrorMm) mm"
    } else {
        $errorAt = $check.violation
        "Deck error $($errorAt.errorMm) mm during $($errorAt.phase) in cell $($errorAt.cell) at log line $($errorAt.line)"
    }
    Assert-Test ($check.passed -eq $true) $message $check
}

$lock = $null
$walkEvent = $null
$deckEvent = $null
$traceMap = $null
$traceView = $null
$outcome = 'blocked'
$message = 'Setup incomplete'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader,ModOrganizer -ErrorAction Ignore)) { throw 'Game or MO2 already open.' }
    $dir = Start-RunArtifacts $(if ($ShipDeck) { 'ShipDeckProfile' } elseif ($DeckProfile) { 'DenDeckProfile' } elseif ($Docked) { 'DockedTransitionRoom' } else { 'NativeTransitionRoom' })
    Write-Host "Artifacts $dir"
    $Run.stages = @{}
    $Run.floor = @{}
    $observerLog = "$($Run.logs)\RoomObserver.log"
    Initialize-RoomProfile
    $null = Start-TestGame -RequiredTestMods $required
    $game = Get-OwnedGame
    if (!$game -or $game.SessionId -ne (Get-Process -Id $PID).SessionId) { throw 'Unexpected session.' }
    $module = @($game.Modules | Where-Object ModuleName -eq 'RoomObserver.dll')
    if ($module.Count -ne 1 -or (Get-FileHash $module[0].FileName).Hash -ne $Run.hashes['RoomObserver.dll']) { throw 'Unexpected observer.' }
    if ($game.Modules.ModuleName -contains 'OSF Seamless Spaceships.dll') { throw 'Shipping plugin loaded.' }
    if ($TraceExposure -or $TraceRenderState) {
        $probeName = if ($TraceRenderState) { 'RoomRenderState.dll' } else { 'RoomExposure.dll' }
        $mapPrefix = if ($TraceRenderState) { 'Local\OSFRoomRenderState' } else { 'Local\OSFRoomExposure' }
        $probe = @($game.Modules | Where-Object ModuleName -eq $probeName)
        if ($probe.Count -ne 1 -or (Get-FileHash -LiteralPath $probe[0].FileName).Hash -ne $Run.hashes[$probeName]) {
            throw '[blocked] Unexpected renderer observer.'
        }
        $traceMap = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting(
            "$mapPrefix-$($game.Id)", [IO.MemoryMappedFiles.MemoryMappedFileRights]::Read)
        $traceView = $traceMap.CreateViewAccessor(0, 0, [IO.MemoryMappedFiles.MemoryMappedFileAccess]::Read)
        if ($traceView.ReadUInt32(4) -ne $game.Id -or $traceView.ReadInt64(8) -ne [Diagnostics.Stopwatch]::Frequency) {
            throw '[blocked] Wrong renderer observer process or incomplete hooks.'
        }
    }
    if ($AirlockContinuity) {
        $contMod = @($game.Modules | Where-Object ModuleName -eq 'RoomContinuity.dll')
        if ($contMod.Count -ne 1 -or (Get-FileHash -LiteralPath $contMod[0].FileName).Hash -ne $Run.hashes['RoomContinuity.dll']) {
            throw '[blocked] Unexpected RoomContinuity plugin.'
        }
    }
    if ($WithCompanion) {
        $compMod = @($game.Modules | Where-Object ModuleName -eq 'RoomCompanion.dll')
        if ($compMod.Count -ne 1 -or (Get-FileHash -LiteralPath $compMod[0].FileName).Hash -ne $Run.hashes['RoomCompanion.dll']) {
            throw '[blocked] Unexpected RoomCompanion plugin.'
        }
        $companionLog = "$($Run.logs)\RoomCompanion.log"
        $null = Wait-Observed 'Fresh companion deferral hooks' {
            if (Test-Path -LiteralPath $companionLog) {
                @(Get-Content -LiteralPath $companionLog | Where-Object { $_.Contains('[Companion] Hooks ready') }).Count -gt 0
            }
        } { param($ok) $ok -eq $true } 8
    }
    $Run.runtime = $game.MainModule.FileVersionInfo.FileVersion
    $walkEvent = [Threading.EventWaitHandle]::OpenExisting("Local\OSFTransitionWalk-$($game.Id)")
    if ($WalkDeck) {
        $deckEvent = [Threading.EventWaitHandle]::new($false, 'AutoReset', "Local\OSFDeckWalk-$($game.Id)")
    }
    $null = Wait-Observed 'Fresh room observer' {
        if ((Test-Path $observerLog) -and (Get-Item $observerLog).LastWriteTimeUtc -ge [datetime]::Parse($Run.startedAt).ToUniversalTime()) { Read-Room }
    } { param($s) [bool]$s } 8
    if (!$WithCompanion) {
        # The pinned seed has Sarah. Dismiss her before starting either solo route.
        Send-ShipCommand 'cqf 002A567C SetRoleInactive 00005986 0 0 0'
        Start-Sleep -Seconds 2
    }
    if ($Docked) {
        Invoke-DockedRoom
    } else {
        Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
        Send-ShipCommand 'coc OSFTransitionA'
        $a = Wait-Observed 'COC to the A marker' { Get-GameState } {
            param($s) $s.loaded -and !$s.snapshotStale -and ($s.cellFormId -band 0xFFFFFF) -eq 0x800
        } 35
        $prefix = ('{0:X8}' -f $a.cellFormId).Substring(0,2)
        $ids = @{A=$prefix+'000810';B=$prefix+'000811';RA=$prefix+'000812';RB=$prefix+'000813'}
        $cells = @{A=$prefix+'000800';B=$prefix+'000801';Room=$prefix+'000802'}
        Wait-RoomCell $cells.A 'Ready at A'
        $before = Read-Room
        Assert-Test ($before.RA.link -eq '00000000' -and $before.RB.link -eq '00000000') 'Neither chamber door starts linked' $before
        Invoke-RoomCrossing 'A' 'B' 1
        Invoke-RoomCrossing 'B' 'A' -1
        $Run.placedRoundTrip = $true
        # Walk clear of the last exit. No setpos commands on the second lap.
        Send-ShipCommand 'player.setangle z 180'
        Invoke-RoomWalk 'A' -1 'back in A'
        Test-RoomWalk 'A' 'B' 1
        Test-RoomWalk 'B' 'A' -1
        Test-RoomFloor (Measure-RoomFloor)
    }
    $outcome = 'passed'
    $message = if ($ShipDeck) {
        'Paired first-person walks and settled ship readings complete. No chamber transfers were requested.'
    } elseif ($WalkDeck) {
        'Paired walks over the station entrance complete. No chamber transfers were requested.'
    } elseif ($DeckProfile) {
        'Paired station height survey complete. This measures stationary collision only. The native walk was not scored.'
    } elseif ($Docked) { 'Dock scenario complete. Check the evidence separately.' } else { 'Two native round trips completed, including one on foot. Review the screenshots separately.' }
} catch {
    $message = "$($_.Exception.Message) $($_.ScriptStackTrace)"
    if ($message.StartsWith('[failed]')) { $outcome = 'failed' }
    Write-Warning $message
    if ($Session) {
        try { Save-RoomState 'last' } catch { Write-Warning $_ }
    }
} finally {
    try {
        if ($Session) {
            try { Stop-TestGame } catch { $outcome='blocked'; $message += " Stop failed. $_" }
        }
        if ($traceView) {
            try {
                if (!$game.HasExited) { throw 'Renderer still writing.' }
                $maxSamples = if ($TraceRenderState) { 65536 } else { 262144 }
                $sampleBytes = if ($TraceRenderState) { 896 } else { 56 }
                $traceFile = if ($TraceRenderState) { 'render-state.bin' } else { 'exposure.bin' }
                $count = $traceView.ReadInt32(0)
                if ($count -le 0 -or $count -gt $maxSamples) { throw "Invalid renderer sample count $count" }
                $bytes = [byte[]]::new(16 + $sampleBytes * $count)
                if ($traceView.ReadArray[byte](0, $bytes, 0, $bytes.Length) -ne $bytes.Length) { throw 'Short trace.' }
                [IO.File]::WriteAllBytes("$($Run.path)\$traceFile", $bytes)
            } catch {
                $outcome = 'blocked'
                $message += " Renderer trace unavailable. $_"
            }
        }
        if ($Run) {
            Finish-RunArtifacts $outcome $message
            if (!$Run['temporaryCleanup'] -or $Run.temporaryCleanup.status -ne 'removed') { $outcome = 'blocked' }
        }
    } finally {
        if ($traceView) { $traceView.Dispose() }
        if ($traceMap) { $traceMap.Dispose() }
        if ($deckEvent) { $deckEvent.Dispose() }
        if ($walkEvent) { $walkEvent.Dispose() }
        if ($lock) { $lock.Dispose() }
    }
}
exit @{passed=0;failed=1;blocked=2}[$outcome]
