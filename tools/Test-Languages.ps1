#requires -Version 7.2
<#
.SYNOPSIS
    Shows the settings page and the prompts of a ladder hatch in one of the game's languages.
.DESCRIPTION
    Plays the installed OSF Seamless Spaceships and OSF Settings in a private profile with a private save, and no other
    gameplay mods. Takes a screenshot of the page and of each prompt, which somebody has to read. The log of OSF Settings tells
    whether the game's language was found and whether a text is missing. Submit it to the game queue. It needs no keyboard.
    "Close" at an open walk-in door is not covered, because the crosshair does not find that door from the bay.
    Build its helpers first: xmake build ShipObserver, then xmake build SettingsProbe, without XSE_SF_MODS_PATH.
#>
[CmdletBinding()]
param([Parameter(Mandatory)][ValidatePattern('^[a-z]{2,4}$')][string]$Language)  # as in assets/translations
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$env:OSF_GAME_RUN_ID) { throw 'Submit this to the game queue.' }

$modName = 'OSF Seamless Spaceships'
$modLog = 'Seamless Spaceships'
$settingsName = 'OSF Settings'
$modId = 'seamlessspaceships'
$project = Split-Path $PSScriptRoot -Parent
$bin = "$project\build\windows\x64\releasedbg"
$harness = [IO.Path]::GetFullPath('..\OSF Test Harness',$project)
. "$harness\scripts\Common.ps1"
. "$harness\scripts\Environment.ps1"
. "$harness\scripts\Reports.ps1"
. "$PSScriptRoot\profiling\ShipRoute.ps1"
. "$PSScriptRoot\profiling\AirlockRoute.ps1"
. "$PSScriptRoot\profiling\LadderAirlockRoute.ps1"
$Route = 'Languages'  # for the ship route's commands
$maps = @{}
$script:AllowInteractive = $false
$script:ArtifactRoot = "$project\artifacts\game-tests"
$script:StateRoot = "$harness\state\ship-languages"
$script:Config.TestProfile = 'OSF Ship Languages'
$script:ProfileRoot = "$($Config.MO2)\profiles\$($Config.TestProfile)"
$script:HarnessModName = 'OSF Ship Languages - Payload'
$script:AutoLoadModName = 'OSF Ship Languages - Loader'
$outputMod = 'OSF Ship Languages - Output'
$required = @($outputMod,$HarnessModName,$AutoLoadModName)
$catalog = "SFSE\Plugins\OSF\Settings\translations\$Language\$modId.json"

function Initialize-LanguageProfile {
    $source = "$($Config.MO2)\profiles\$($Config.SourceProfile)"
    $library = @(foreach ($line in Get-Content "$source\modlist.txt") {
        if ($line.StartsWith('+') -and (Test-Path -LiteralPath "$ModRoot\$($line.Substring(1))\SFSE\Plugins\versionlib-1-16-244-0.bin")) {
            $line.Substring(1)
        }
    })
    if ($library.Count -ne 1) { throw 'Need one enabled Address Library for 1.16.244.' }
    New-TemporaryMO2Directory profiles $ProfileRoot
    foreach ($name in $required) { New-TemporaryMO2Directory mods "$ModRoot\$name" }
    foreach ($file in Get-ChildItem -LiteralPath $source -File | Where-Object Extension -In '.ini','.txt','.ccc') {
        Copy-Item -LiteralPath $file.FullName -Destination $ProfileRoot
    }
    Write-JsonFile "$ProfileRoot\.osf-test-harness.json" @{harnessRoot=$HarnessRoot}
    $required + $modName + $settingsName + $library | ForEach-Object { "+$_" } | Set-Content "$ProfileRoot\modlist.txt"
    $script:SaveRoot = Assert-ChildPath "$GameDocuments\OSFTestingFixture" "$GameDocuments\OSFTestingFixture\$($Run.id)"
    $Run.saveDirectory = $SaveRoot
    Write-JsonFile "$SaveRoot\.osf-test-harness.json" @{harnessRoot=$HarnessRoot}
    Set-IniValue "$ProfileRoot\settings.ini" General LocalSaves false
    Set-IniValue "$ProfileRoot\settings.ini" General LocalSettings true
    Set-IniValue "$ProfileRoot\settings.ini" custom_overwrites ($Config.Executable.Replace(' ','%20')) $outputMod
    foreach ($ini in 'Starfield.ini','StarfieldCustom.ini') {
        Set-IniValue "$ProfileRoot\$ini" General sLocalSavePath "OSFTestingFixture\$($Run.id)\"
        Set-IniValue "$ProfileRoot\$ini" General sLanguage $Language
    }
    foreach ($key in 'bSaveOnPause','bSaveOnTravel','bSaveOnWait','bSaveOnRest') {
        Set-IniValue "$ProfileRoot\StarfieldPrefs.ini" GamePlay $key 0
    }
    $plugins = "$ModRoot\$HarnessModName\SFSE\Plugins"
    $loader = "$ModRoot\$AutoLoadModName\SFSE\Plugins"
    $null = New-Item -ItemType Directory -Path $plugins,$loader
    Copy-Item "$HarnessRoot\build\bin\OSFTestHarness.dll" $plugins
    Copy-Item "$ModRoot\OSF Testing - Auto Load\SFSE\Plugins\AutoStartSFSE.dll" $loader
    Copy-Item "$bin\ShipObserver.dll","$bin\SettingsProbe.dll" $plugins
    # OSF Settings starts with nothing but the wish to open on the mod's page.
    $script:privateValues = "$($Run.path)\documents\My Games\Starfield\OSF\Settings"
    $null = New-Item -ItemType Directory -Path $privateValues
    Write-JsonFile "$privateValues\osfsettings.json" @{ formatVersion=1; values=@{ rememberLastPage=$true } }
    Write-JsonFile "$privateValues\internal.json" @{ recentLaunchers=@(); lastPage=@{ page="mod/$modId"; section='' } }
    [IO.File]::WriteAllText("$plugins\SettingsProbe.txt","$($Run.path)\documents")
}

function Connect-Game {
    foreach ($module in @{ mod=$modName; file=$modName },@{ mod=$settingsName; file='OSFSettings' }) {
        $installed = (Get-FileHash -LiteralPath "$ModRoot\$($module.mod)\SFSE\Plugins\$($module.file).dll").Hash
        $loaded = @($game.Modules | Where-Object ModuleName -eq "$($module.file).dll")
        if ($loaded.Count -ne 1 -or (Get-FileHash -LiteralPath $loaded[0].FileName).Hash -ne $installed) { throw "The game did not load the installed $($module.mod)." }
        Add-Evidence 'module' $module.mod @{ sha256=$installed }
    }
    if ((Read-SettingsLog) -notlike "*Settings user data: $privateValues*") { throw 'OSF Settings does not use the private folder.' }
    $map = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting("Local\ShipObserver-$($game.Id)")
    $maps.ShipObserver = $map.CreateViewAccessor()
    $map.Dispose()
    $script:probe = [Threading.EventWaitHandle]::OpenExisting("Local\SettingsProbe-$($game.Id)")
}

function Read-SettingsLog { Get-Content -Raw -LiteralPath "$($Run.logs)\$settingsName.log" }

function Get-PlayerFiles {
    $folder = "$GameDocuments\OSF\Settings"
    if (!(Test-Path -LiteralPath $folder)) { return '' }
    (Get-ChildItem -LiteralPath $folder -File -Recurse | Sort-Object FullName | ForEach-Object { "$($_.FullName) $((Get-FileHash -LiteralPath $_.FullName).Hash)" }) -join "`n"
}

function Enter-Bay([string]$List) {
    Send-ShipCommand "cqf 002C0FD8 SetHomeShip $List"
    Start-Sleep -Seconds 6
    $script:ship = Get-ShipBay
    $script:outward = Get-BayOutwardYaw
    # The game tells about the new ship if the save already has one.
    if ('MessageBoxMenu' -in (Get-GameState).menus) {
        $null = $probe.Set()
        $null = Wait-Observed 'The message is closed' { Get-GameState } { param($s) 'MessageBoxMenu' -notin $s.menus } 5
    }
    # Two technicians of the spaceport walk over the ramp.
    foreach ($id in $technicians) { Send-ShipCommand "$id.disable" }
    Send-ShipCommand 'cgf "Game.ForceFirstPerson"'
    Stand-InBay
}

function Show-LadderPrompts {
    Enter-Bay '00055FC1'  # Hope 4
    Set-Air $false
    # Close to the ladder, with the crosshair on it
    Move-InBay 1.4
    Save-View 'prompt-1-open-and-jump' 155
    Send-ShipCommand "$($ship.outside).activate player"
    $null = Wait-Airlock 'Ramp starts to rise' { param($s) $s.ramp -eq $bayClosing } 5
    Start-Sleep -Milliseconds 300
    $null = Save-Capture 'prompt-2-raising-ramp'
    $null = Wait-Airlock 'Outside hatch opens' { param($s) $s.outside -eq $bayOpen } 15
    Start-Sleep -Milliseconds 1500
    $null = Save-Capture 'prompt-3-climb-and-lower-ramp'
    # Also gives the game its own rule for the air back.
    Set-ShipPosition ($ship.x+14*[Math]::Sin($outward)) ($ship.y+14*[Math]::Cos($outward)) ($ship.z-2.0)
    $maps.ShipObserver.Write(4,[int]13)
    Start-Sleep -Seconds 1
}

function Show-Page {
    $null = $probe.Set()
    $null = Wait-Observed 'The settings menu' { Get-GameState } { param($s) 'OSFSettingsMenu' -in $s.menus } 15
    Start-Sleep -Seconds 2
    if ((Read-SettingsLog) -match 'Settings .*osfsettings\.json: ') { throw 'OSF Settings did not read the private file.' }
    $null = Save-Capture 'page'
}

$lock = $null
$game = $null
$probe = $null
$playerFiles = $null
$outcome = 'blocked'
$message = 'Setup incomplete.'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader,ModOrganizer -ErrorAction Ignore)) { throw 'Starfield or Mod Organizer is open.' }
    if (!(Test-Path -LiteralPath "$ModRoot\$modName\$catalog")) { throw "The installed mod has no translation $Language." }
    $dir = Start-RunArtifacts "Languages-$Language"
    $playerFiles = Get-PlayerFiles
    Initialize-LanguageProfile
    Copy-Item -LiteralPath $PSCommandPath -Destination $dir
    $null = Start-TestGame -RequiredTestMods ($required + $modName + $settingsName) -AllowProductionSettings
    $game = Get-OwnedGame
    $null = $game.Handle  # without it there is no exit code later
    $script:airlockGame = $game
    Connect-Game
    $found = [regex]::Match((Read-SettingsLog),'Localization: game language=.*')
    Write-Host $found.Value
    $start = (Get-GameState).cellFormId
    Start-Sleep -Seconds 5
    Send-ShipCommand 'player.moveto 00023604'
    $null = Wait-ShipCell $start -Outside
    Start-Sleep -Seconds 5
    Send-ShipCommand 'startquest 002C0FD8'
    Start-Sleep -Seconds 1
    # One run shows as much as it can.
    $stopped = @(foreach ($part in 'LadderPrompts','Page') {
        try {
            $null = & "Show-$part"
        } catch {
            if ($game.HasExited) { throw }
            Write-Warning "$part $($_.Exception.Message) $($_.ScriptStackTrace)"
            Save-FrozenThreads
            try { $null = Save-Capture "stopped-$part" } catch { Write-Warning $_ }
            "$part $($_.Exception.Message)"
        }
    })
    $log = Read-SettingsLog
    Assert-Test ($found.Value -like "*language=$Language,*") "The game plays in $Language" $found.Value
    $missing = @([regex]::Matches($log,"Localization .*$modId.*") | ForEach-Object Value)
    Assert-Test (!$missing.Count) 'OSF Settings misses no text of the mod' $missing
    if ($stopped.Count) { throw "[failed] $($stopped -join ' | ')" }
    $outcome = 'passed'
    $message = "Read the page and the prompts in the screenshots. They should be in $Language."
} catch {
    $message = "$($_.Exception.Message) $($_.ScriptStackTrace)"
    if ($message.StartsWith('[failed]')) { $outcome = 'failed' }
    Write-Warning $message
} finally {
    try {
        if ($script:Session) { try { Stop-TestGame } catch { Write-Warning "Could not close the game: $_" } }
        if ($probe) { $probe.Dispose() }
        if ($maps.ContainsKey('ShipObserver')) { $maps.ShipObserver.Dispose() }
        if ($null -ne $playerFiles -and (Get-PlayerFiles) -cne $playerFiles) {
            $outcome = 'failed'
            $message += " The player's own OSF Settings files changed."
        }
        if ($script:Run) {
            Finish-RunArtifacts $outcome $message
            if (!$Run['temporaryCleanup'] -or $Run.temporaryCleanup.status -ne 'removed') { $outcome = 'blocked' }
        }
    } finally {
        if ($game) { $game.Dispose() }
        if ($lock) { $lock.Dispose() }
    }
}
Write-Host "$outcome $message"
exit @{ passed=0; failed=1; blocked=2 }[$outcome]
