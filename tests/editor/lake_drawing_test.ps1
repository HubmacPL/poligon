# Lakes drawn on a land in a running editor, driven as an agent drives it (poligon editor-command): Add land on a
# new project's level (its ground box goes), ground layers given with \n on the command line, a lake by commands
# or, with -Window, by clicks on the land (window.input) closed with Enter, a point dragged, depth and bed set,
# the land built with the water on it, saved beside the level, taken back by undo.
# Usage: lake_drawing_test.ps1 -Editor editor.exe -Tool poligon.exe -Folder FOLDER [-Window]
param([string]$Editor, [string]$Tool, [string]$Folder, [switch]$Window)
$ErrorActionPreference = 'Stop'
$failures = 0
function Expect([bool]$good, [string]$what) {
    if (-not $good) { Write-Host "FAIL: $what"; $script:failures++ } else { Write-Host "ok: $what" }
}

if (Test-Path $Folder) { Remove-Item -Recurse -Force $Folder }
& $Tool new $Folder lake_game | Out-Null
Expect ($LASTEXITCODE -eq 0) 'a project is made'
$level = Join-Path $Folder 'levels\start.level'
# Without the game's code: nothing is built here.
$project = Join-Path $Folder 'lake_game.poligon'
[IO.File]::WriteAllText($project, ((Get-Content $project) -notmatch '^module' -join "`n") + "`n")
[IO.File]::WriteAllText($level, ((Get-Content $level) -notmatch 'Spinner' -join "`n") + "`n")
$data = Join-Path $Folder 'data'

$arguments = @("`"$project`"", '--data', "`"$data`"")
if (-not $Window) { $arguments += @('--headless', '--serve') } else { $arguments += @('--resolution', '1280x720') }
$log = Join-Path $Folder 'editor.log'
# Shown, not minimized: a minimized window has no room for the scene that the clicks go to (a few seconds on the screen).
$process = Start-Process -FilePath $Editor -ArgumentList $arguments -PassThru -WindowStyle $(if ($Window) { 'Normal' } else { 'Minimized' }) -RedirectStandardOutput $log -RedirectStandardError "$log.err"
$null = $process.Handle
for ($i = 0; $i -lt 600; $i++) {
    if ($process.HasExited) { break }
    if ([IO.Directory]::GetFiles('\\.\pipe\') -contains "\\.\pipe\poligon-editor-$($process.Id)") { break }
    Start-Sleep -Milliseconds 100
}
function Send([string[]]$words) {
    $text = & $Tool editor-command --pid $script:process.Id --json @words
    return $text | ConvertFrom-Json
}
# Until the land is built (a window builds on a thread of its own).
function Wait-Land {
    for ($i = 0; $i -lt 600; $i++) {
        $status = (Send 'land.status').message
        if ($status -eq 'shown') { return $true }
        Start-Sleep -Milliseconds 100
    }
    return $false
}
function Wait-Input {
    for ($i = 0; $i -lt 300 -and (Send 'window.input').data.left -gt 0; $i++) { Start-Sleep -Milliseconds 50 }
}
try {
    $added = Send 'land.add'
    Expect ($added.ok -and $added.message -match 'ground box taken away') "Add land takes the template's ground box away: $($added.message)"
    Expect (Wait-Land) 'the land is built'
    $entities = Send 'entity.list'
    Expect (-not (($entities.data | ConvertTo-Json -Depth 6) -match '"ground"')) 'no entity named ground is left'
    # \n typed on a command line is a line break in "lines".
    $layers = Send 'ground.set_layers', 'lines=ground ground/grass\ntile 3\nground ground/sand\ntile 3\nstrength 0'
    $got = Send 'land.get'
    Expect ($layers.ok -and ($got.data.ground_layers -join "`n") -match 'ground ground/sand') 'ground layers given with \n'
    Expect ((Send 'land.build').ok -and (Wait-Land)) 'built with them (ground layers wait for Build; lakes in a window do not)'

    $ground = (Send 'scene.ground', 'x=0', 'z=0').data.ground
    # A square lake 80 m across around the land's middle (world 0 0 is the map's 512 512).
    $corners = @(@(-40, -40), @(40, -40), @(40, 40), @(-40, 40))
    if ($Window) {
        Expect (Send 'view.set', 'position=0 +260 0', 'turn=0', 'tilt=-89.9').ok 'the view looks down on the land'
        Expect (Send 'water.draw', 'on=1').ok 'drawing a lake begins'
        $steps = @()
        foreach ($corner in $corners) {
            $pixel = Send 'view.window_point', "position=$($corner[0]) $ground $($corner[1])"
            Expect $pixel.data.shown "the corner $($corner -join ' ') is in the scene at $($pixel.message)"
            $steps += "click $($pixel.data.x) $($pixel.data.y); wait 3"
        }
        $steps += 'key Enter; wait 5'
        Expect (Send 'window.input', ('steps=' + ($steps -join '; '))).ok 'four clicks on the land and Enter'
        Wait-Input
    } else {
        $points = ($corners | ForEach-Object { "$($_[0] + 512) $($_[1] + 512)" }) -join ' '
        Expect (Send 'water.add_lake', "points=$points").ok 'a lake by its outline'
    }
    $lakes = Send 'water.lakes'
    $first = $lakes.data.lakes[0]
    $numbers = @($first.points -split ' ' | ForEach-Object { [double]$_ })
    Expect ($lakes.data.lakes.Count -eq 1 -and $numbers.Count -eq 8 -and [math]::Abs($numbers[0] - 472) -lt 3 -and [math]::Abs($numbers[1] - 472) -lt 3 -and
        [math]::Abs($numbers[4] - 552) -lt 3 -and $first.bed -eq 'natural') "one lake of four points where they were put, a natural bed: $($first.points)"

    # The first point moved 10 m out: dragged in the window, by a command without one.
    if ($Window) {
        Expect (Wait-Land) 'a window builds the land with the new lake by itself'
        Expect (Send 'water.select', 'lake=0').ok 'the lake is selected'
        $from = Send 'view.window_point', "position=$($numbers[0] - 512) $ground $($numbers[1] - 512)"
        $to = Send 'view.window_point', "position=$($numbers[0] - 522) $ground $($numbers[1] - 512)"
        Expect (Send 'window.input', "steps=wait 3; drag $($from.data.x) $($from.data.y) $($to.data.x) $($to.data.y); wait 5").ok 'its first point is dragged'
        Wait-Input
    } else {
        Expect (Send 'water.move_point', 'lake=0', 'point=0', "x=$($numbers[0] - 10)", "z=$($numbers[1])").ok 'its first point is moved'
    }
    $moved = @(((Send 'water.lakes').data.lakes[0].points -split ' ') | ForEach-Object { [double]$_ })
    Expect ([math]::Abs($moved[0] - ($numbers[0] - 10)) -lt 3 -and [math]::Abs($moved[1] - $numbers[1]) -lt 3) "the point moved 10 m west: $($moved[0]) $($moved[1])"
    Expect (Send 'water.set_lake', 'lake=0', 'depth=5', 'shore=8').ok 'its depth and shore'
    $wrong = Send 'water.set_lake', 'lake=0', 'bed=flat'
    Expect (-not $wrong.ok -and $wrong.error.argument -eq 'bed') 'a wrong bed is refused'

    if (-not $Window) { Expect (Send 'land.build').ok 'built' }
    Expect (Wait-Land) 'the land is built with the lake'
    $water = (Send 'water.lakes').data.water
    Expect ($water.Count -eq 1 -and $water[0].area -gt 5000 -and $water[0].depth -gt 4 -and $water[0].depth -lt 5.2) "the land has its water, 5 m deep: $($water | ConvertTo-Json -Compress)"

    # Painting far from the water builds nothing again; a bay dug through the shore is built with the water in it.
    Expect ((Send 'land.stroke', 'kind=raise', 'points=100 100', 'radius=10', 'strength=2').ok -and (Send 'land.status').message -eq 'shown') 'a hill far from the lake leaves the land up to date'
    Expect ((Send 'land.stroke', 'kind=raise', 'points=556 512 566 512', 'radius=10', 'strength=-2').ok -and (Send 'land.status').message -ne 'shown') 'a bay dug through its shore does not'
    if (-not $Window) { Expect (Send 'land.build').ok 'built again' }
    Expect (Wait-Land) 'the land is built with the bay'
    $bay = (Send 'water.lakes').data.water
    Expect ($bay.Count -eq 1 -and $bay[0].area -gt $water[0].area + 100) "the water fills the bay: $($water[0].area) -> $($bay[0].area) m2"
    Expect ((Send 'history.undo', 'steps=2').ok) 'the two strokes taken back'
    if (-not $Window) { Expect (Send 'land.build').ok 'built again' }
    Expect (Wait-Land) 'and built'
    Expect (Send 'level.save').ok 'saved'
    $file = Join-Path $Folder 'levels\start.water'
    Expect ((Test-Path $file) -and ((Get-Content $file -Raw) -match 'depth 5\s+shore 8\s+bed natural') -and ((Get-Content $level -Raw) -match 'land.water start.water')) 'the lakes are saved beside the level, which names them'
    Expect ((Send 'history.undo', 'steps=1').ok -and (Send 'water.lakes').data.lakes[0].depth -eq '') 'one step back takes the depth and shore back'
    Expect ((Send 'editor.info').data.unsaved) 'which is unsaved again'
} finally {
    $null = & $Tool editor-command --pid $process.Id editor.quit discard=1 2>&1
    if (-not $process.WaitForExit(30000)) { $process.Kill() }
}
if ($failures -gt 0) {
    Write-Host (Get-Content $log -Raw -ErrorAction SilentlyContinue)
    Write-Host "$failures check(s) failed"
    exit 1
}
Write-Host 'lakes drawn'
exit 0
