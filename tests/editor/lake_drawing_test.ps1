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
    # A river east of the lake: its axis by three clicks and Enter (with a window) or by a command, then its middle
    # point's width dragged by its square to 10 m (or set), its levels at the source and the mouth given below the flat
    # land, so its bed is dug under them.
    $axis = @(@(100, -100), @(125, 0), @(150, 100))
    if ($Window) {
        Expect (Send 'water.draw', 'on=1', 'kind=river', 'width=6').ok 'drawing a river begins'
        $steps = @()
        foreach ($point in $axis) {
            $pixel = Send 'view.window_point', "position=$($point[0]) $ground $($point[1])"
            Expect $pixel.data.shown "the axis point $($point -join ' ') is in the scene"
            $steps += "click $($pixel.data.x) $($pixel.data.y); wait 3"
        }
        $steps += 'key Enter; wait 5'
        Expect (Send 'window.input', ('steps=' + ($steps -join '; '))).ok 'three clicks on the land and Enter'
        Wait-Input
        Expect (Wait-Land) 'a window builds the land with the new river by itself'
        # What the window built is the land's now: its patches too, not only its world file (the next opening and Play read them).
        $landFolder = Join-Path $Folder 'land'
        $quick = Get-ChildItem $landFolder -Directory -Force | Where-Object { $_.Name -like '.quick_*' } | Sort-Object LastWriteTime | Select-Object -Last 1
        $differ = @(Get-ChildItem $quick.FullName -Recurse -File | Where-Object {
            $other = Join-Path $landFolder $_.FullName.Substring($quick.FullName.Length + 1)
            -not (Test-Path $other) -or (Get-FileHash $_.FullName).Hash -ne (Get-FileHash $other).Hash })
        Expect ($null -ne $quick -and $differ.Count -eq 0) "the land's folder holds what the window built, patches too: $($differ.Count) files differ"
        # Its middle point's square, on its left edge (half its width out), dragged out to 5 m.
        $dx = $axis[2][0] - $axis[0][0]; $dz = $axis[2][1] - $axis[0][1]; $length = [math]::Sqrt($dx * $dx + $dz * $dz)
        $left = @((-$dz / $length), ($dx / $length))
        Expect (Send 'view.set', "position=125 +60 0", 'turn=0', 'tilt=-89.9').ok 'the view comes nearer to the river'
        $from = Send 'view.window_point', "position=$($axis[1][0] + 3 * $left[0]) $ground $($axis[1][1] + 3 * $left[1])"
        $to = Send 'view.window_point', "position=$($axis[1][0] + 5 * $left[0]) $ground $($axis[1][1] + 5 * $left[1])"
        Expect (Send 'water.select', 'river=0').ok 'the river is selected'
        Expect (Send 'window.input', "steps=wait 3; drag $($from.data.x) $($from.data.y) $($to.data.x) $($to.data.y); wait 5; real").ok 'its width is dragged'
        Wait-Input
    } else {
        $points = ($axis | ForEach-Object { "$($_[0] + 512) $($_[1] + 512) 6" }) -join ' '
        Expect (Send 'water.add_river', "points=$points").ok 'a river by its axis'
        Expect (Send 'water.set_river_point', 'river=0', 'point=1', 'width=10').ok 'its middle point 10 m wide'
    }
    $river = (Send 'water.rivers').data.rivers[0]
    $values = @($river.points -split ' ' | ForEach-Object { [double]$_ })
    Expect ($values.Count -eq 9 -and [math]::Abs($values[0] - 612) -lt 3 -and [math]::Abs($values[6] - 662) -lt 3 -and [math]::Abs($values[7] - 612) -lt 3 -and [math]::Abs($values[5] - 10) -lt 1.5) "three points where they were put, the middle 10 m wide: $($river.points)"
    Expect ((Send 'water.set_river_point', 'river=0', 'point=0', 'level=-1').ok -and (Send 'water.set_river_point', 'river=0', 'point=2', 'level=-3').ok) 'levels at the source and the mouth'
    $wrong = Send 'water.remove_river_point', 'river=0', 'point=7'
    Expect (-not $wrong.ok -and $wrong.error.argument -eq 'point') 'a point it does not have is refused'
    if (-not $Window) { Expect (Send 'land.build').ok 'built' }
    Expect (Wait-Land) 'the land is built with the river'
    $made = (Send 'water.rivers').data.rivers[0]
    Expect ([math]::Abs($made.source_level + 1) -lt 0.01 -and [math]::Abs($made.mouth_level + 3) -lt 0.01 -and $made.profile.Count -gt 10 -and $made.water -gt 1500) "its water falls from -1 to -3 m: $($made.source_level) to $($made.mouth_level), $($made.water) m2"
    $middle = $made.profile[[int]($made.profile.Count / 2)]
    Expect ($middle[2] -lt $middle[1] - 0.2) "its bed is under its water in the middle: $($middle -join ' ')"

    # A bay dug from the river's edge out past its ribbon (within its banks) fills with its water, and that water is drawn
    # (seen from above it is not the ground's color, as the flat ground farther out is).
    $dx = $axis[2][0] - $axis[0][0]; $dz = $axis[2][1] - $axis[0][1]; $length = [math]::Sqrt($dx * $dx + $dz * $dz)
    $out = @((-$dz / $length), ($dx / $length))
    $pit = @(($axis[1][0] + 9 * $out[0]), ($axis[1][1] + 9 * $out[1]))
    $mouth = @(($axis[1][0] + 4 * $out[0]), ($axis[1][1] + 4 * $out[1]))
    Expect ((Send 'land.stroke', 'kind=raise', "points=$($mouth[0] + 512) $($mouth[1] + 512) $($pit[0] + 512) $($pit[1] + 512)", 'radius=3', 'strength=-4').ok) 'a bay dug from the river'
    if (-not $Window) { Expect (Send 'land.build').ok 'built again' }
    Expect (Wait-Land) 'the land is built with the bay'
    $filled = (Send 'water.rivers').data.rivers[0].water
    Expect ($filled -gt $made.water + 10) "the river's water fills the bay: $($made.water) -> $filled m2"
    Add-Type -AssemblyName System.Drawing
    $blueness = {
        param([double]$x, [double]$z, [string]$name)
        $path = Join-Path $Folder "$name.png"
        $null = Send 'view.picture', "path=$path", "position=$x +25 $z", 'turn=0', 'tilt=-89.9'
        $picture = [System.Drawing.Bitmap]::new($path)
        $sum = 0
        for ($v = -2; $v -le 2; $v++) { for ($u = -2; $u -le 2; $u++) {
            $pixel = $picture.GetPixel([int]($picture.Width / 2) + $u, [int]($picture.Height / 2) + $v)
            $sum += [int]$pixel.B - [int]$pixel.R
        } }
        $picture.Dispose()
        return $sum / 25
    }
    $inPit = & $blueness $pit[0] $pit[1] 'pit'
    $onGround = & $blueness ($axis[1][0] + 30 * $out[0]) ($axis[1][1] + 30 * $out[1]) 'ground'
    Expect ($inPit -gt $onGround + 15) "the water in the bay is drawn: blue less red $inPit there, $onGround on the ground"
    Expect ((Send 'history.undo', 'steps=1').ok) 'the bay taken back'
    if (-not $Window) { Expect (Send 'land.build').ok 'built again' }
    Expect (Wait-Land) 'and built'

    Expect (Send 'level.save').ok 'saved'
    $file = Join-Path $Folder 'levels\start.water'
    Expect ((Test-Path $file) -and ((Get-Content $file -Raw) -match 'depth 5\s+shore 8\s+bank 0.3\s+bank_slope 8\s+bed natural\s+outline curved') -and ((Get-Content $level -Raw) -match 'land.water start.water') -and ((Get-Content $file -Raw) -match 'river\s+depth 1.5\s+bank 0.5\s+bank_slope 2\s+bed channel')) 'the lakes and the river are saved beside the level, which names them'
    Expect ((Send 'history.undo', 'steps=1').ok -and ((Send 'water.rivers').data.rivers[0].levels -split ' ')[2] -eq '-' -and (Send 'water.lakes').data.lakes[0].depth -eq '5') 'one step back takes the mouth''s level back, the lake stays'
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
