#requires -Version 7.2
[CmdletBinding()]
param(
    [ValidateSet('Build','Control','Release','Profile')][string]$Mode = 'Build',
    [ValidateSet('Hatch','Bay','Dock','Ladder','Takeoff','Residency','Marathon','Airlock','LadderAirlock','PackBays')][string]$Route = 'Hatch',
    [string]$FrameProbe,
    [ValidateSet('Cockpit','ThirdPerson','Ladder','Walk')][string]$Boarding = 'Cockpit',
    [string]$FlightPlugins,
    [string]$PackageRoot,
    [ValidateRange(1,12)][int]$Rounds = 4,
    [ValidatePattern('^[0-9A-Fa-f]{8}$')][string]$ShipList,  # one with the door type of the route, or its usual one
    [ValidateRange(4,60)][int]$Seconds = 10,
    [string]$HarnessRoot = (Join-Path $PSScriptRoot '..\..\OSF Test Harness'),
    [string]$PinnedBuild,
    [string]$With,  # other MO2 mods to load for Airlock and Ladder, or the ship packs for PackBays, comma separated. Can be a folder except for Airlock.
    [string]$Bays,  # names from PackBays.json or of ladder bays, comma separated. All of them if left out.
    [switch]$ClosedOnly,
    [switch]$Interactive,
    [switch]$SkipBuild
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$bin = Join-Path $project 'build\windows\x64\releasedbg'
$modName = 'OSF Seamless Spaceships'
$modLog = 'Seamless Spaceships'
if (!$ShipList) {
    $ShipList = switch ($Route) {
        Bay { '00055FBF' }
        { $_ -in 'Marathon','Airlock' } { '00055FBF' }
        Residency { if ($ClosedOnly) { '00055FC2' } else { '00055FBF' } }
        default { '00055FC0' }
    }
}
$asset = Join-Path $project "assets\$modName.ini"
if ($PinnedBuild) {
    if (!$SkipBuild) { throw 'An archived build requires -SkipBuild.' }
    $bin = [IO.Path]::GetFullPath($PinnedBuild,$project)
    $asset = Join-Path $bin "assets\$modName.ini"
}
$manifest = Join-Path $bin 'benchmark.json'
$targets = @('ShipObserver','ShipProfile',$modName)
$takeoff = $Route -eq 'Takeoff'
$course = $Route -eq 'Marathon'
if ($course -and ($Mode -notin 'Release','Control' -or !$FrameProbe -or $Rounds -ne 1)) {
    throw 'Marathon uses -Mode Release or Control, -Rounds 1 and -FrameProbe <private OSFRFrameProbe.dll>.'
}
if ($course) {
    if ($Mode -eq 'Control' -and !$Interactive) { throw 'The unmodded ramp approach requires -Interactive.' }
    $courses = Get-Content -Raw -LiteralPath "$PSScriptRoot\profiling\BayCourses.json" | ConvertFrom-Json -AsHashtable
    $bayCourse = $courses[$ShipList.ToUpperInvariant()]
    if (!$bayCourse) { throw "No walk-in course for ship list $ShipList." }
}
$packBays = $Route -eq 'PackBays'
$airlock = $Route -in 'Airlock','LadderAirlock'
if (($packBays -or $airlock) -and $Mode -notin 'Build','Release') { throw 'The airlock routes and PackBays use -Mode Release.' }
if ($With -and !$packBays -and $Route -notin 'Airlock','Ladder') { throw '-With is only for Airlock, Ladder and PackBays.' }
if ($packBays -and $Mode -eq 'Release' -and !$With) { throw 'PackBays needs the ship packs in -With.' }
if ($Bays -and !$packBays -and $Route -ne 'LadderAirlock') { throw '-Bays is only for PackBays and LadderAirlock.' }
$others = @($With -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$packFolders = @($others | Where-Object { [IO.Path]::IsPathRooted($_) })
$others = @($others | Where-Object { $_ -notin $packFolders })
if ($packFolders -and !$packBays -and $Route -ne 'Ladder') { throw 'Only Ladder and PackBays take a folder in -With.' }
if ($Mode -eq 'Control' -and $Route -notin 'Hatch','Takeoff','Marathon') { throw 'No mod-absent control for this route.' }
if ((!$course -and $Interactive.IsPresent -ne ($Route -in 'Ladder','Takeoff')) -or ($Interactive -and $Mode -eq 'Build')) {
    throw 'Ladder and Takeoff require -Interactive. Marathon accepts it for a keyboard run.'
}
if (!$takeoff -and ($PackageRoot -or $FlightPlugins -or $PSBoundParameters.ContainsKey('Boarding'))) { throw 'Boarding, flight plugins and packaged builds are for Takeoff only.' }
if ($ClosedOnly -and $Route -ne 'Residency') { throw 'Use -ClosedOnly with -Route Residency.' }
if ($Route -eq 'Residency' -and ($Mode -notin 'Build','Profile' -or $Rounds -gt 6 -or $Seconds -gt 12)) {
    throw 'Residency uses Profile with up to six rounds and 12 seconds per window.'
}

function Get-Digest([string]$File) { (Get-FileHash -LiteralPath $File).Hash }

function Get-ModelHashes([string]$Root) {
    $models = @{}
    foreach ($file in Get-ChildItem "$Root\Meshes","$Root\Geometries" -Recurse -File) {
        $models[[IO.Path]::GetRelativePath($Root,$file.FullName)] = Get-Digest $file.FullName
    }
    return $models
}

if ($takeoff) {
    $ShipList = if ($Boarding -eq 'Ladder') { '00055FC0' } else { '00055FBA' }
    $Rounds = 1
    if (!$SkipBuild -or $PinnedBuild -or !$FlightPlugins -or $Mode -notin 'Control','Release' -or
        [bool]$PackageRoot -ne ($Mode -eq 'Release')) {
        throw 'Takeoff requires -SkipBuild, -FlightPlugins and either -Mode Control or -Mode Release -PackageRoot <mod folder>.'
    }
    $FlightPlugins = [IO.Path]::GetFullPath($FlightPlugins,$project)
    $build = @{ hashes = @{ ShipObserver=Get-Digest "$bin\ShipObserver.dll" } }
    if ($PackageRoot) {
        $PackageRoot = [IO.Path]::GetFullPath($PackageRoot,$project)
        $asset = "$PackageRoot\SFSE\Plugins\$modName.ini"
        $build.hashes[$modName] = Get-Digest "$PackageRoot\SFSE\Plugins\$modName.dll"
        $build.ini = Get-Digest $asset
        $build.models = Get-ModelHashes $PackageRoot
    }
} elseif (!$SkipBuild) {
    # Keep the build step private even if the developer has automatic deployment enabled.
    $previousMods = $env:XSE_SF_MODS_PATH
    Push-Location $project
    try {
        $env:XSE_SF_MODS_PATH = Join-Path $project 'build\benchmark-stage'
        xmake f -m releasedbg -y
        if ($LASTEXITCODE) { throw 'Cannot configure releasedbg.' }
        $build = @{ schema=2; revision = git rev-parse HEAD; hashes = @{}; pins = @(git submodule status --recursive) }
        foreach ($target in $targets) {
            xmake build -y $target
            if ($LASTEXITCODE) { throw "Build failed for $target" }
            $build.hashes[$target] = Get-Digest "$bin\$target.dll"
        }
        $build.ini = Get-Digest $asset
        $build.models = Get-ModelHashes (Split-Path $asset)
        $build | ConvertTo-Json | Set-Content -LiteralPath $manifest
    } finally {
        $env:XSE_SF_MODS_PATH = $previousMods
        Pop-Location
    }
}
if (!$takeoff) {
    $build = Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json -AsHashtable
    if ($build.schema -ne 2) { throw 'Rebuild with the game-drain sampler.' }
    foreach ($target in $targets) {
        if ((Get-Digest "$bin\$target.dll") -ne $build.hashes[$target]) { throw "Unpinned $target.dll" }
    }
    if ((Get-Digest $asset) -ne $build.ini) { throw 'Unpinned INI' }
}
if ($Route -eq 'Ladder' -and !$build.ContainsKey('models')) { throw 'This build predates ladder climbing.' }
if ($Mode -eq 'Build') { return }
$packaged = $Mode -eq 'Release' -and $build['target'] -eq 'release'
if ($packaged -and $Route -notin 'Hatch','Bay') { throw 'Shipping DLLs support the Hatch and Bay benchmarks.' }
if ($packaged -and $Route -eq 'Bay' -and $ShipList -ne '00055FBF') { throw 'The shipping Bay route requires ship list 00055FBF.' }

$HarnessRoot = [IO.Path]::GetFullPath($HarnessRoot)
. "$HarnessRoot\scripts\Common.ps1"
. "$HarnessRoot\scripts\Environment.ps1"
. "$HarnessRoot\scripts\Reports.ps1"
. "$PSScriptRoot\profiling\ShipRoute.ps1"
. "$PSScriptRoot\profiling\Takeoff.ps1"
. "$PSScriptRoot\profiling\AirlockRoute.ps1"
. "$PSScriptRoot\profiling\PackBayRoute.ps1"
. "$PSScriptRoot\profiling\LadderAirlockRoute.ps1"
. "$PSScriptRoot\profiling\ConsoleBayRoute.ps1"

$script:Config.TestProfile = 'OSF Ship Benchmark'
$script:HarnessModName = 'OSF Ship Benchmark - Payload'
$script:AutoLoadModName = 'OSF Ship Benchmark - Auto Load'
$outputMod = 'OSF Ship Benchmark - Output'
$script:StateRoot = Join-Path $HarnessRoot 'state\ship-benchmark'
$script:ArtifactRoot = Join-Path $project 'artifacts\game-tests'
$script:ProfileRoot = Join-Path $script:Config.MO2 "profiles\$($script:Config.TestProfile)"
$required = @($HarnessModName,$AutoLoadModName,$outputMod)
$enabled = @('ShipObserver')
if ($Mode -eq 'Profile') { $enabled += 'ShipProfile' }
if ($Mode -eq 'Release') { $enabled += $modName }
$maps = @{}

function Initialize-ShipBenchmark {
    $source = Join-Path $Config.MO2 "profiles\$($Config.SourceProfile)"
    $library = @(foreach ($line in Get-Content "$source\modlist.txt") {
        if ($line.StartsWith('+') -and (Test-Path "$ModRoot\$($line.Substring(1))\SFSE\Plugins\versionlib-1-16-244-0.bin")) {
            $line.Substring(1)
        }
    })
    if ($library.Count -ne 1) { throw 'Need one enabled Address Library for 1.16.244.' }
    New-TemporaryMO2Directory profiles $ProfileRoot
    foreach ($name in $required) { New-TemporaryMO2Directory mods "$ModRoot\$name" }
    foreach ($file in Get-ChildItem $source -File | Where-Object Extension -In '.ini','.txt','.ccc') {
        Copy-Item -LiteralPath $file.FullName -Destination $ProfileRoot
    }
    Write-JsonFile "$ProfileRoot\.osf-test-harness.json" @{harnessRoot=$HarnessRoot}
    foreach ($name in $others) { if (!(Test-Path -LiteralPath "$ModRoot\$name")) { throw "No MO2 mod $name" } }
    $required + $others + $library | ForEach-Object { "+$_" } | Set-Content "$ProfileRoot\modlist.txt"
    $script:SaveRoot = Assert-ChildPath "$GameDocuments\OSFTestingFixture" "$GameDocuments\OSFTestingFixture\$($Run.id)"
    $Run.saveDirectory = $SaveRoot
    Write-JsonFile "$SaveRoot\.osf-test-harness.json" @{harnessRoot=$HarnessRoot}
    Set-IniValue "$ProfileRoot\settings.ini" General LocalSaves false
    Set-IniValue "$ProfileRoot\settings.ini" General LocalSettings true
    Set-IniValue "$ProfileRoot\settings.ini" custom_overwrites ($Config.Executable.Replace(' ','%20')) $outputMod
    foreach ($file in 'Starfield.ini','StarfieldCustom.ini') {
        Set-IniValue "$ProfileRoot\$file" General sLocalSavePath "OSFTestingFixture\$($Run.id)\"
    }
    foreach ($key in 'bSaveOnPause','bSaveOnTravel','bSaveOnWait','bSaveOnRest') {
        Set-IniValue "$ProfileRoot\StarfieldPrefs.ini" GamePlay $key 0
    }
    if ($Route -in 'Residency','Marathon') {
        Set-IniValue "$ProfileRoot\StarfieldPrefs.ini" Display bDynamicResolutionEnabled 0
        Set-IniValue "$ProfileRoot\StarfieldCustom.ini" Camera bDisableAutoVanityMode 1
    }
    $plugins = "$ModRoot\$HarnessModName\SFSE\Plugins"
    $loader = "$ModRoot\$AutoLoadModName\SFSE\Plugins"
    $null = New-Item -ItemType Directory -Path $plugins,$loader
    Copy-Item "$HarnessRoot\build\bin\OSFTestHarness.dll" $plugins
    Copy-Item "$ModRoot\OSF Testing - Auto Load\SFSE\Plugins\AutoStartSFSE.dll" $loader
    foreach ($name in $enabled) {
        $from = if ($PackageRoot -and $name -eq $modName) { "$PackageRoot\SFSE\Plugins" } else { $bin }
        Copy-Item -LiteralPath "$from\$name.dll" $plugins
    }
    if ($takeoff) { Install-FlightPlugins $plugins }
    if ($packBays) { Install-PackShips }
    elseif ($packFolders) { foreach ($folder in $packFolders) { Copy-Tree $folder "$ModRoot\$HarnessModName" } }
    if ($course) {
        $receipt = Get-Content -Raw -LiteralPath (Join-Path (Split-Path $FrameProbe) 'result.json') | ConvertFrom-Json
        if ($receipt.outcome -ne 'pass' -or $receipt.hash -ne (Get-Digest $FrameProbe) -or
            $receipt.PSObject.Properties['passCapture']) { throw 'Expected the standalone frame probe.' }
        $build.hashes.OSFRFrameProbe = $receipt.hash
        Copy-Item -LiteralPath $FrameProbe -Destination "$plugins\OSFRFrameProbe.dll"
    }
    $Run.bench.staged = @{}
    foreach ($file in Get-ChildItem $plugins,$loader -Filter '*.dll') {
        $Run.bench.staged[$file.BaseName] = Get-Digest $file.FullName
    }
    if ($Mode -ne 'Control') {
        Copy-Item -LiteralPath $asset $plugins
        if ((Get-Digest "$plugins\$modName.ini") -ne $build.ini) { throw 'Wrong INI.' }
        if ($build.ContainsKey('models')) {
            $root = if ($PackageRoot) { $PackageRoot } else { Split-Path $asset }
            foreach ($tree in 'Meshes','Geometries') { Copy-Tree "$root\$tree" "$ModRoot\$HarnessModName\$tree" }
            $models = Get-ModelHashes "$ModRoot\$HarnessModName"
            if ($models.Count -ne $build.models.Count) { throw 'Wrong number of staged models.' }
            foreach ($key in $models.Keys) {
                if ($models[$key] -ne $build.models[$key]) { throw "Wrong model $key" }
            }
            $Run.bench.models = $models
            Set-IniValue "$ProfileRoot\StarfieldCustom.ini" Archive bInvalidateOlderFiles 1
            Set-IniValue "$ProfileRoot\StarfieldCustom.ini" Archive sResourceDataDirsFinal ''
            if ($Route -eq 'Hatch') {
                # Keep the direct-transfer workload identical across the ladder feature boundary.
                Set-IniValue "$plugins\$modName.ini" ShipTransitions bLadderHatchClimb 0
            }
            # Bays with a console are checked as airlocks too.
            if ($airlock -or ($packBays -and @($Run.bench.packShips.bays | Where-Object { $_.console }))) { Set-IniValue "$plugins\$modName.ini" ShipTransitions bBayAirlock 1 }
            # One press opens the hatch and climbs, as in 0.1.0.
            if ($Route -eq 'Ladder') { Set-IniValue "$plugins\$modName.ini" ShipTransitions bLadderHatchAutoClimb 1 }
        }
        $Run.bench.effectiveIni = Get-Digest "$plugins\$modName.ini"
        Copy-Item -LiteralPath "$plugins\$modName.ini" -Destination $Run.path
    } elseif (!$takeoff) {
        Copy-Item -LiteralPath $asset -Destination $Run.path
    }
    $Run.bench.address = Get-Digest "$ModRoot\$library\SFSE\Plugins\versionlib-1-16-244-0.bin"
    $Run.bench.prefs = Get-Digest "$ProfileRoot\StarfieldPrefs.ini"
    $Run.bench.display = @(Get-Content "$ProfileRoot\StarfieldPrefs.ini" | Where-Object {
        $_ -match '^(iSize |bDynamicResolution|uiFrameGeneration|bEnableVsync|fRenderResolution|uiUpscal|uGlobalRendererQuality)'
    })
}

function Connect-ShipBenchmark {
    $game = Get-OwnedGame
    if (!$game -or $game.SessionId -ne (Get-Process -Id $PID).SessionId) { throw 'Unexpected game session.' }
    $Run.bench.runtime = $game.MainModule.FileVersionInfo.FileVersion
    $Run.bench.loaded = @{}
    $names = $targets + @('OSFTestHarness','AutoStartSFSE','OSF Seamless Transitions','MaxQ','SoftLanding','OSFRFrameProbe') + @($Run.bench.staged.Keys)
    foreach ($name in $names | Select-Object -Unique) {
        $module = @($game.Modules | Where-Object ModuleName -EQ "$name.dll")
        if (!$Run.bench.staged.ContainsKey($name)) {
            if ($module.Count) { throw "Unexpected module $name" }
            continue
        }
        if ($module.Count -ne 1) { throw "Missing $name" }
        $digest = Get-Digest $module[0].FileName
        $Run.bench.loaded[$name] = $digest
        if ($digest -ne $Run.bench.staged[$name]) { throw "Unexpected payload for $name" }
        if ($build.hashes.ContainsKey($name) -and $digest -ne $build.hashes[$name]) { throw "Wrong loaded $name" }
    }
    foreach ($name in $enabled | Where-Object { $_ -ne $modName }) {
        $map = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting("Local\$name-$($game.Id)")
        $maps[$name] = $map.CreateViewAccessor()
        $map.Dispose()
    }
    $Run.bench.session = $game.Id
    Write-JsonFile "$($Run.path)\result.json" $Run
}

function Save-ShipTraces {
    foreach ($name in $maps.Keys) {
        $view = $maps[$name]
        try {
            $size = 64 + 16 * $view.ReadInt32(0)
            if ($size -le 64 -or $size -gt $view.Capacity) { throw "Empty or overflowed $name" }
            $bytes = [byte[]]::new($size)
            if ($view.ReadArray(0,$bytes,0,$size) -ne $size) { throw "Short read for $name" }
            [IO.File]::WriteAllBytes("$($Run.path)\$name.bin",$bytes)
        } finally { $view.Dispose() }
    }
}

$lock = $null
$frameMap = $frameView = $null
$outcome = 'blocked'
$message = 'Incomplete'
try {
    $lock = [IO.File]::Open("$HarnessRoot\state\runner.lock",'OpenOrCreate','ReadWrite','None')
    if (@(Get-GameProcess).Count -or (Get-Process sfse_loader -ErrorAction Ignore)) { throw 'Another session is active.' }
    $scenario = if ($takeoff) { "Ship-Takeoff-$Boarding-$Mode" } else { "Ship-$Route-$Mode" }
    $dir = Start-RunArtifacts $scenario
    Write-Host "Benchmark $dir"
    $Run.bench = @{
        schema=2; build=$build; mode=$Mode; route=$Route; shipList=$ShipList; seconds=$Seconds; rounds=$Rounds
        frequency=[Diagnostics.Stopwatch]::Frequency; runner=Get-Digest $PSCommandPath
        workload=Get-Digest "$PSScriptRoot\profiling\ShipRoute.ps1"
        cpu=(Get-CimInstance Win32_Processor).Name
        gpu=@(Get-CimInstance Win32_VideoController | Select-Object Name,DriverVersion)
        ram=[long](Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory
    }
    if ($Route -eq 'Residency') { $Run.bench.closedOnly = $ClosedOnly.IsPresent }
    if ($course) { $Run.bench.course = $bayCourse }
    if ($course -and $Interactive) {
        $driver = "$PSScriptRoot\profiling\MarathonInput.cs"
        $Run.bench.keyboard = Get-Digest $driver
        Copy-Item -LiteralPath $driver -Destination $dir
        Add-Type -Path $driver
    }
    if ($takeoff) {
        $Run.bench.boarding = $Boarding
        $Run.bench.takeoff = Get-Digest "$PSScriptRoot\profiling\Takeoff.ps1"
        Copy-Item "$PSScriptRoot\profiling\Takeoff.ps1" -Destination $dir
    }
    Initialize-ShipBenchmark
    if ($course) {
        $frameMap = [IO.MemoryMappedFiles.MemoryMappedFile]::CreateFromFile(
            "$dir\frames.bin",[IO.FileMode]::CreateNew,'Local\OSFRFrameProbe244',[long](48+65536*32))
        $frameView = $frameMap.CreateViewAccessor()
        $frameView.Write(0,[uint32]0x31524650)
    }
    Copy-Item $PSCommandPath,"$PSScriptRoot\profiling\ShipRoute.ps1","$PSScriptRoot\profiling\AirlockRoute.ps1","$PSScriptRoot\profiling\PackBayRoute.ps1","$PSScriptRoot\profiling\LadderAirlockRoute.ps1","$PSScriptRoot\profiling\ConsoleBayRoute.ps1" -Destination $dir
    $null = Start-TestGame -RequiredTestMods $required -RefocusAfterLoad:$Interactive
    Connect-ShipBenchmark
    if ($course -and ($frameView.ReadUInt32(4) -ne $Run.bench.session -or $frameView.ReadUInt32(8) -ne 1 -or
        $frameView.ReadUInt32(16) -or !$frameView.ReadUInt32(12))) { throw 'Invalid frame probe handshake.' }
    if ($takeoff) {
        Invoke-Takeoff
    } elseif ($Route -eq 'Airlock') {
        Invoke-AirlockRoute
    } elseif ($airlock) {
        Invoke-LadderAirlockRoute
    } elseif ($packBays) {
        Invoke-PackBayRoute
    } else {
        Invoke-ShipRoute
    }
    Start-Sleep -Milliseconds 500
    $outcome = 'passed'
    $message = if ($takeoff) { 'Check the view in orbit and on foot in the screenshots.' }
        elseif ($airlock) { 'All airlock checks passed. Look at the bay with the ramp up in the screenshots.' }
        elseif ($packBays) { 'All bay checks passed. Look for walls and gaps in the screenshots.' } else { 'Capture complete. Score the trace separately.' }
} catch {
    $message = "$($_.Exception.Message) $($_.ScriptStackTrace)"
    if (($takeoff -and $message.StartsWith('[camera]')) -or (($packBays -or $airlock -or $Route -eq 'Ladder') -and $message.StartsWith('[failed]'))) { $outcome = 'failed' }
    Write-Warning $message
    if ($Session) {
        try { $null = Save-Capture 'blocked' } catch { Write-Warning $_ }
    }
} finally {
    try {
        try { if ($Session) { Stop-TestGame } }
        catch { $outcome = 'blocked'; $message += " Stop failed. $_" }
        try { Save-ShipTraces }
        catch { $outcome = 'blocked'; $message += " Capture failed. $_" }
        if ($Run) {
            Finish-RunArtifacts $outcome $message
            if (!$Run.ContainsKey('temporaryCleanup') -or $Run.temporaryCleanup.status -ne 'removed') { $outcome = 'blocked' }
        }
    } finally {
        if ($frameView) { $frameView.Dispose() }
        if ($frameMap) { $frameMap.Dispose() }
        if ($lock) { $lock.Dispose() }
    }
}
if ($outcome -eq 'failed') { exit 1 }
if ($outcome -ne 'passed') { exit 2 }
