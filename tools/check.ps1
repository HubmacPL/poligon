# Verification run. Exit code 0 means everything passed.
#
# Full check, before every commit: configure, build and test every preset.
#   powershell -ExecutionPolicy Bypass -File tools\check.ps1 [-Presets dev,analyze,asan]
#
# At the end of a stage of docs/en/editor_roadmap.md (the author's exception of 2026-11-30; the full check
# after stages 4, 6 and 9):
#   powershell -ExecutionPolicy Bypass -File tools\check.ps1 -Presets dev,analyze
#
# Quick check, while working: the dev preset only, testing what the change can touch.
#   powershell -ExecutionPolicy Bypass -File tools\check.ps1 -Quick
#   ... -Quick -Area render,physics    these areas (and what stands on them) instead of git diff
#   ... -Quick -Area all               every dev test
#   ... -Quick -Filter sky_            the tests whose names match (ctest -R)
param(
    # Analysis before the sanitizer: it only compiles and finds its mistakes in a third of the time.
    [string[]]$Presets = @('dev', 'analyze', 'asan'),
    [switch]$Quick,
    [string[]]$Area = @(),
    [string]$Filter = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

# Through powershell -File a list arrives as one string with commas.
$Presets = @($Presets -split ',')
$Area = @($Area -split ',')

. (Join-Path $PSScriptRoot 'dev_env.ps1')
. (Join-Path $PSScriptRoot 'engine_areas.ps1')

# Presets that only compile (static analysis has nothing to run).
$buildOnly = @('analyze')

# Test labels: the engine's areas and the toy game, which stands on all of them.
$labels = @($allowed.Keys) + 'game'

# Time of every step, printed at the end, also after a failure.
$stepTimes = New-Object System.Collections.ArrayList
$checkTimer = [System.Diagnostics.Stopwatch]::StartNew()

function Write-Timings {
    Write-Host "== step times"
    foreach ($step in $stepTimes) {
        Write-Host ("{0,8:N1} s  {1}" -f $step.Seconds, $step.Title)
    }
    Write-Host ("{0,8:N1} s  total" -f $checkTimer.Elapsed.TotalSeconds)
}

function Invoke-Step([string]$title, [scriptblock]$command) {
    Write-Host "== $title"
    $timer = [System.Diagnostics.Stopwatch]::StartNew()
    & $command
    $exitCode = $LASTEXITCODE
    [void]$stepTimes.Add([PSCustomObject]@{ Title = $title; Seconds = $timer.Elapsed.TotalSeconds })
    if ($exitCode -ne 0) {
        Write-Host "FAILED: $title (exit code $exitCode)"
        Write-Timings
        exit 1
    }
}

# An area, every area that may use it, and the toy game.
function Get-AreaWithUsers([string]$name) {
    $users = @($allowed.Keys | Where-Object { $allowed[$_] -contains $name })
    return @($name) + $users + 'game'
}

# What a changed file needs tested: labels, 'all', or nothing.
function Get-ChangedFileLabels([string]$path) {
    if ($path -match '\.md$' -or $path -match '^docs/' -or $path -eq 'LICENSE') {
        return @()
    }
    if ($path -match '^engine/src/render/shaders/common/' -or $path -match '^engine/include/') {
        return @('all')
    }
    if ($path -match '^engine/src/([a-z]+)/' -and $allowed.ContainsKey($Matches[1])) {
        return Get-AreaWithUsers $Matches[1]
    }
    if ($path -match '^(?:tests|examples)/([a-z]+)/' -and $labels -contains $Matches[1]) {
        return @($Matches[1])
    }
    if ($path -match '^game/') {
        return @('game')
    }
    return @('all')
}

# What -Quick tests: 'all', or the labels, sorted; empty when nothing needs a test.
function Get-QuickLabels {
    $wanted = @()
    if ($Area.Count -gt 0) {
        foreach ($name in $Area) {
            if ($name -eq 'all') {
                $wanted += 'all'
            } elseif ($labels -contains $name) {
                $wanted += Get-AreaWithUsers $name
            } else {
                Write-Host "FAILED: no area '$name'; there are: all, $($labels -join ', ')"
                exit 1
            }
        }
    } else {
        $files = @(git diff --name-only HEAD) + @(git ls-files --others --exclude-standard)
        if ($LASTEXITCODE -ne 0) {
            return @('all')
        }
        foreach ($file in $files) {
            $wanted += Get-ChangedFileLabels $file
        }
    }
    if ($wanted -contains 'all') {
        return @('all')
    }
    return @($wanted | Sort-Object -Unique)
}

Push-Location $root
try {
    Invoke-Step "engine layers" { powershell -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'check_layers.ps1') }
    if ($Quick) {
        $quickLabels = @(Get-QuickLabels)
        Invoke-Step "dev configure" { cmake --preset dev }
        Invoke-Step "dev build" { cmake --build --preset dev }
        if ($Filter -ne '') {
            $tested = "tests matching $Filter"
            Invoke-Step "dev test ($tested)" { ctest --preset dev -R $Filter --no-tests=error }
        } elseif ($quickLabels.Count -eq 0) {
            $tested = 'no tests, nothing changed that a test covers'
        } elseif ($quickLabels -contains 'all') {
            $tested = 'all dev tests'
            Invoke-Step "dev test ($tested)" { ctest --preset dev --no-tests=error }
        } else {
            $tested = "areas $($quickLabels -join ', ')"
            Invoke-Step "dev test ($tested)" { ctest --preset dev -L "^($($quickLabels -join '|'))$" --no-tests=error }
        }
    } else {
        foreach ($preset in $Presets) {
            Invoke-Step "$preset configure" { cmake --preset $preset }
            Invoke-Step "$preset build" { cmake --build --preset $preset }
            if ($buildOnly -notcontains $preset) {
                Invoke-Step "$preset test" { ctest --preset $preset }
            }
        }
    }
}
finally {
    Pop-Location
}

Write-Timings
if ($Quick) {
    Write-Host "CHECK QUICK PASSED: $tested"
    Write-Host "Before a commit run the full check: tools\check.ps1"
    exit 0
}
Write-Host "CHECK PASSED: $($Presets -join ', ')"
exit 0
