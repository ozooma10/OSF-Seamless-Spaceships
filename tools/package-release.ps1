# Builds the release archives from the release target, which logs less than the normal build, and checks them:
#   build/release/OSF-Seamless-Spaceships-v<version>.zip  to publish, with SHA256SUMS.txt next to it. It only has the files
#                                                         the game needs, so link to the license where it is published.
#   build/release/OSF-Seamless-Spaceships-Docked-Airlock-v<version>.zip
#                                                         the plugin for bDockedAirlock, as an optional file. The mod itself
#                                                         has to do without any plugin.
#   build/symbols/v<version>/                             the matching PDB. Keep it, it is needed to read crash logs.
param(
    [switch]$SkipBuild,
    [switch]$SkipChecks
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$name = 'OSF Seamless Spaceships'

function Invoke-Checked([scriptblock]$Command, [string]$What) {
    & $Command
    if ($LASTEXITCODE -ne 0) { throw "$What failed with exit code $LASTEXITCODE" }
}

# Packs the stage and checks that exactly the expected files are in there.
function New-ReleaseArchive([string]$Stage, [string]$Zip, [string[]]$Expected) {
    Compress-Archive -Path "$Stage\*" -DestinationPath $Zip
    Remove-Item -Recurse -Force $Stage
    $archive = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $Zip).Path)
    try { $entries = $archive.Entries.FullName -replace '\\', '/' | Where-Object { $_ -notlike '*/' } } finally { $archive.Dispose() }
    if (Compare-Object $Expected $entries) { throw "Unexpected content: $($entries -join ', ')" }
    Write-Host "Packaged $Zip" -ForegroundColor Green
}

Push-Location $root
try {
    if ((Get-Content -Raw 'xmake.lua') -notmatch 'local version = "([^"]+)"') {
        throw 'xmake.lua has no version'
    }
    $version = $Matches[1]

    # The GPL asks for the source of exactly this build, so it has to be committed.
    if (git status --porcelain) { throw 'Commit or remove all changes first' }

    if (-not $SkipBuild) {
        Invoke-Checked { xmake f -m releasedbg -y } 'Configuration'
        Invoke-Checked { xmake build release } 'Build'
    }
    if (-not $SkipChecks) {
        Invoke-Checked { xmake test -v } 'Unit tests'
        Invoke-Checked { python tools/audit-hygiene.py } 'Audit'
    }

    $built = 'build\release-dll'
    $releaseDir = 'build\release'
    $stage = Join-Path $releaseDir 'stage'
    $symbols = "build\symbols\v$version"
    $zip = Join-Path $releaseDir "OSF-Seamless-Spaceships-v$version.zip"
    $airlockZip = Join-Path $releaseDir "OSF-Seamless-Spaceships-Docked-Airlock-v$version.zip"

    Remove-Item -Recurse -Force $stage, $zip, $airlockZip -ErrorAction Ignore
    $settings = "$stage\SFSE\Plugins\OSF\Settings"
    New-Item -ItemType Directory -Force "$settings\schemas", $symbols | Out-Null
    Copy-Item "$built\$name.dll", "assets\$name.ini" "$stage\SFSE\Plugins"
    Copy-Item 'assets\settings\seamlessspaceships.json' "$settings\schemas"
    Copy-Item -Recurse 'assets\translations' $settings
    Copy-Item -Recurse 'assets\Meshes', 'assets\Geometries' $stage
    Copy-Item "$built\$name.pdb" $symbols

    # git keeps the models and the translations, so anything else in those folders is not part of the release.
    $pieces = git ls-files assets/Meshes assets/Geometries | ForEach-Object { $_ -replace '^assets/', '' }
    $translations = git ls-files assets/translations | ForEach-Object { $_ -replace '^assets/', 'SFSE/Plugins/OSF/Settings/' }
    $expected = @("SFSE/Plugins/$name.dll", "SFSE/Plugins/$name.ini",
        'SFSE/Plugins/OSF/Settings/schemas/seamlessspaceships.json') + $pieces + $translations
    New-ReleaseArchive $stage $zip $expected

    New-Item -ItemType Directory -Force $stage | Out-Null
    Copy-Item "assets\$name.esm" $stage
    New-ReleaseArchive $stage $airlockZip @("$name.esm")

    Get-FileHash -Algorithm SHA256 $zip, $airlockZip | ForEach-Object { "$($_.Hash.ToLower())  $(Split-Path -Leaf $_.Path)" } |
        Set-Content (Join-Path $releaseDir 'SHA256SUMS.txt')
} finally {
    Pop-Location
}
