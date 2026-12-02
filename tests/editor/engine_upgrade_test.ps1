# Versions of Poligon side by side and a game moved between them (docs/en/project.md, Engine versions).
# Two versions are made of this build folder in a folder of installed versions of the test's own
# (POLIGON_ENGINES): 0.8.0 and 0.9.0, the same programs and libraries (copies), each with a header
# of its own. The newer renames a function the game uses (its build fails with the file and line) and
# makes it return another number (the game's state hashes change). A project on the older is moved to
# the newer, back, to the newer again and fixed; the tests' saved values are refreshed; the editor of
# the wrong version takes the right one's; a project on a version that is not there is refused; a
# project without the line "engine" goes on as before; installed versions are never written over.
# Usage: engine_upgrade_test.ps1 -Bin build\dev\bin -Folder FOLDER
param([string]$Bin, [string]$Folder)
$ErrorActionPreference = 'Stop'
$failures = 0
function Expect([bool]$good, [string]$what) {
    if (-not $good) { Write-Host "FAIL: $what"; $script:failures++ } else { Write-Host "ok: $what" }
}
if (Test-Path $Folder) { Remove-Item -Recurse -Force $Folder }
$root = Join-Path $Folder 'engines'
$env:POLIGON_ENGINES = $root
$env:SDL_ASSERT = 'break'
$build = Split-Path -Parent $Bin

function New-Version([string]$version, [string]$header) {
    $folder = Join-Path $root $version
    $null = New-Item -ItemType Directory -Force "$folder\bin", "$folder\cmake", "$folder\include\poligon"
    $files = @(Get-ChildItem $Bin -Filter *.dll) + @('poligon.exe', 'editor.exe', 'poligon_game_host.exe' | ForEach-Object { Get-Item (Join-Path $Bin $_) })
    # Copies, not hard links: a link to a DLL another test has open could not be deleted at the next run.
    foreach ($file in $files) {
        Copy-Item $file.FullName "$folder\bin"
    }
    Copy-Item "$build\cmake\*" "$folder\cmake"
    # The version's own header, seen by the game's code.
    Add-Content "$folder\cmake\poligonConfig.cmake" "`nset_property(TARGET poligon_scene APPEND PROPERTY INTERFACE_INCLUDE_DIRECTORIES `"`${CMAKE_CURRENT_LIST_DIR}/../include`")"
    [IO.File]::WriteAllText("$folder\poligon-version.txt", "$version`n")
    [IO.File]::WriteAllText("$folder\include\poligon\upgrade_test.h", "#pragma once`nnamespace poligon {`n$header`n}`n")
    return $folder
}
$old = New-Version '0.8.0' 'inline float UpgradeTestScale() { return 1.0f; }'
$new = New-Version '0.9.0' 'inline float UpgradeTestFactor() { return 2.0f; }'

# What a tool prints: a line of JSON among what it says.
function Invoke-Tool([string]$tool, [string[]]$words) {
    $ErrorActionPreference = 'Continue'
    $script:said = & $tool @words 2>&1 | ForEach-Object { "$_" }
    $script:code = $LASTEXITCODE
}
function Upgrade([string]$version, [string]$by = $old) {
    Invoke-Tool "$by\bin\poligon.exe" @('upgrade', $version, $project, '--json')
    $line = $script:said | Where-Object { $_ -clike 'UPGRADE *' } | Select-Object -Last 1
    if (-not $line) { Write-Host ($script:said -join "`n"); return $null }
    return $line.Substring(8) | ConvertFrom-Json
}

Invoke-Tool "$old\bin\poligon.exe" @('engines', '--json')
$listed = ($script:said -join "`n") | ConvertFrom-Json
Expect ($script:code -eq 0 -and ($listed.versions | ForEach-Object { $_.version }) -join ',' -eq '0.8.0,0.9.0') 'both versions are listed'
Invoke-Tool "$old\bin\poligon.exe" @('--version')
Expect ("$($script:said)" -match '^poligon \d+\.\d+\.\d+ in .*0\.8\.0') "--version names the program's version and folder: $($script:said)"

# A new project on the older version names it, and the folder only when it is not that version installed.
$game = Join-Path $Folder 'my game'
Invoke-Tool "$old\bin\poligon.exe" @('new', $game, 'ug')
$project = "$game\ug.poligon"
$lines = Get-Content $project
Expect ($script:code -eq 0 -and $lines -contains 'engine 0.8.0' -and -not ($lines -match '^engine_folder')) 'poligon new names the version'
Expect ((Get-Content "$game\CMakeUserPresets.json" -Raw) -match '0\.8\.0') 'the presets are made for it'
$spinner = "$game\src\scripts\spinner.cpp"
$code = [IO.File]::ReadAllText($spinner).Replace('#include "scripts/spinner.h"', "#include `"scripts/spinner.h`"`n#include `"poligon/upgrade_test.h`"")
$code = $code.Replace('* it.delta_time();', '* it.delta_time() * poligon::UpgradeTestScale();')
[IO.File]::WriteAllText($spinner, $code)
$line = ([IO.File]::ReadAllLines($spinner) | Select-String -SimpleMatch 'UpgradeTestScale').LineNumber

# Built and tested where it is: its state saved.
$report = Upgrade '0.8.0'
Expect ($script:code -eq 0 -and $report.ok -and $report.built -and $report.tests.Count -eq 2 -and @($report.failed_tests).Count -eq 0) 'the game builds and its two tests pass'
Expect ((Test-Path "$game\tests\expected\level_start.Debug.hash") -and (Test-Path "$game\tests\expected\replay_walk.Debug.hash")) 'their first run saved the state'
$saved = [IO.File]::ReadAllText("$game\tests\expected\level_start.Debug.hash").Trim()

# To the newer: the game does not build; it stays on the newer, with the error's file and line.
$report = Upgrade '0.9.0'
Expect ($script:code -eq 1 -and $report.switched -and -not $report.ok -and -not $report.built) 'the upgrade to a version that breaks the game is not ok'
Expect (($script:said -match 'upgrade: by .*0\.9\.0\\bin\\poligon\.exe').Count -gt 0) "the newer version's poligon.exe made it"
$found = @($report.errors | Where-Object { $_.file -like '*spinner.cpp' -and $_.line -eq $line })
Expect ($found.Count -gt 0) "the compiler's error has spinner.cpp and line $line"
Expect (($script:said -match 'spinner\.cpp\(\d+,\d+\): error').Count -gt 0 -and @($report.to_do).Count -gt 0) 'it is printed as the compiler does, and listed to fix'
Expect ((Get-Content $project) -contains 'engine 0.9.0' -and (Get-Content "$game\CMakeUserPresets.json" -Raw) -match '0\.9\.0') 'the project is on the newer version, whole'

# Back by the same command.
$report = Upgrade '0.8.0' $new
Expect ($script:code -eq 0 -and $report.ok -and $report.from -eq '0.9.0' -and (Get-Content $project) -contains 'engine 0.8.0') 'back on the older version, the game builds and its tests pass'
Expect (@($report.tests | Where-Object { $_.hash_changed }).Count -eq 0) 'with the state it had'

# The editor of the wrong version starts the right one; with that one gone, it refuses and says what to do.
Invoke-Tool "$new\bin\editor.exe" @($project, '--headless', '--ticks', '2')
Expect ($script:code -eq 0 -and ($script:said -match 'is on Poligon 0\.8\.0: starting .*0\.8\.0\\bin\\editor\.exe').Count -gt 0 -and ($script:said -match '6 entities').Count -gt 0) 'the editor of 0.9.0 starts that of 0.8.0, which opens the level'
Rename-Item $old "$old.away"
Invoke-Tool "$new\bin\editor.exe" @($project, '--headless', '--ticks', '2')
Expect ($script:code -eq 2 -and ($script:said -match 'is on Poligon 0\.8\.0, which is not installed.*poligon upgrade').Count -gt 0) 'with 0.8.0 gone the editor refuses, saying why and what to do'
Rename-Item "$old.away" $old

# A build folder of Poligon in place of the version, and back, one command each.
Invoke-Tool "$old\bin\poligon.exe" @('engine-folder', $build, $project)
Expect ($script:code -eq 0 -and ($lines = Get-Content $project) -contains 'engine 0.8.0' -and ($lines -match '^engine_folder ').Count -eq 1) 'engine-folder puts the build folder in place of the version'
Invoke-Tool "$old\bin\poligon.exe" @('engine', $project, '--json')
Expect ((($script:said -join "`n") | ConvertFrom-Json).folder -eq (Resolve-Path $build).Path) 'and the project is built against it'
Invoke-Tool "$old\bin\poligon.exe" @('engine-folder', 'off', $project)
Expect ($script:code -eq 0 -and -not ((Get-Content $project) -match '^engine_folder') -and (Get-Content "$game\CMakeUserPresets.json" -Raw) -match '0\.8\.0') 'engine-folder off goes back to the version'

# To the newer again, the game fixed: it builds, and its tests show the state it comes to now.
$report = Upgrade '0.9.0'
Expect ($script:code -eq 1 -and -not $report.built) 'the newer version breaks the game again'
[IO.File]::WriteAllText($spinner, [IO.File]::ReadAllText($spinner).Replace('UpgradeTestScale', 'UpgradeTestFactor'))
$report = Upgrade '0.9.0' $new
$changed = @($report.tests | Where-Object { $_.hash_changed -and -not $_.passed })
Expect ($script:code -eq 1 -and $report.built -and @($report.failed_tests).Count -eq 2 -and $changed.Count -eq 2) 'fixed, it builds, and both tests fail on another state'
Expect ($changed[0].hash_before -ne '' -and $changed[0].hash_after -ne '' -and (@($report.tests | Where-Object { $_.name -eq 'ug_level_start' }).hash_before -eq $saved)) 'with the hashes before and after'
Expect ((@($report.to_do) -match 'ug_update_expected').Count -eq 2) 'the report says how to keep a meant change'
$ErrorActionPreference = 'Continue'
$null = & cmake --build "$game\build" --target ug_update_expected 2>&1
$ErrorActionPreference = 'Stop'
$report = Upgrade '0.9.0' $new
Expect ($script:code -eq 0 -and $report.ok -and @($report.failed_tests).Count -eq 0) 'after the saved values are refreshed, the upgrade is ok'

# The same by the editor's commands: its version, then the game moved (here back, where it does not build).
$commands = Join-Path $Folder 'commands.txt'
[IO.File]::WriteAllText($commands, "engine.version`nengine.upgrade version=0.8.0 wait=1`n")
Invoke-Tool "$new\bin\editor.exe" @($project, '--headless', '--ticks', '2', '--commands', $commands)
$text = $script:said -join "`n"
Expect ($text -match 'this editor: Poligon \d+\.\d+\.\d+ in .*0\.9\.0' -and $text -match 'the project: Poligon 0\.9\.0' -and $text -match 'installed: 0\.8\.0, 0\.9\.0') 'engine.version names the editor, the project and what is installed'
Expect ($text -match 'upgrade: the game is on Poligon 0\.8\.0, with \d+ to fix' -and (Get-Content $project) -contains 'engine 0.8.0') 'engine.upgrade moves the game and says what is to be fixed'
Invoke-Tool "$new\bin\poligon.exe" @('upgrade', '0.9.0', $project, '--no-test')
Expect ($script:code -eq 0 -and (Get-Content $project) -contains 'engine 0.9.0') 'and back, without the tests'

# An installed version is never written over, and a build folder is not installed.
$package = Join-Path $Folder 'package'
$null = New-Item -ItemType Directory -Force "$package\tools", "$package\cmake", "$package\lib\release"
foreach ($file in @(Get-ChildItem $Bin -Filter *.dll) + @(Get-Item "$Bin\poligon.exe")) { Copy-Item $file.FullName "$package\tools" }
[IO.File]::WriteAllText("$package\cmake\poligonConfig.cmake", "# a package`n")
[IO.File]::WriteAllText("$package\poligon-version.txt", "0.9.0`n")
Invoke-Tool "$package\tools\poligon.exe" @('install')
Expect ($script:code -eq 1 -and ($script:said -match 'never written over').Count -gt 0) 'a version that is installed is not written over'
[IO.File]::WriteAllText("$package\poligon-version.txt", "0.7.0`n")
Invoke-Tool "$package\tools\poligon.exe" @('install')
Invoke-Tool "$old\bin\poligon.exe" @('engines')
Expect ((Test-Path "$root\0.7.0\tools\poligon.exe") -and ($script:said -join ' ') -match '0\.7\.0.*0\.8\.0.*0\.9\.0') 'another version is installed beside them'
Invoke-Tool "$old\bin\poligon.exe" @('install')
Expect ($script:code -eq 1 -and ($script:said -match 'no poligon-dev package').Count -gt 0) 'a build folder is not installed'

# A project without the line "engine" goes on as before: no version is asked for.
$lines = Get-Content $project | Where-Object { $_ -notmatch '^engine' }
[IO.File]::WriteAllLines($project, [string[]]$lines)
Invoke-Tool "$new\bin\editor.exe" @($project, '--headless', '--ticks', '2')
Expect ($script:code -eq 0 -and ($script:said -match 'starting').Count -eq 0 -and ($script:said -match '6 entities').Count -gt 0) 'a project without the line opens in any editor'
Invoke-Tool "$new\bin\poligon.exe" @('engine', $project)
Expect ($script:code -eq 0 -and ($script:said -match 'names no version').Count -gt 0) 'poligon engine says it names none'

if ($failures -gt 0) {
    Write-Host "$failures failed"
    exit 1
}
Write-Host 'engine versions and upgrades work'
exit 0
