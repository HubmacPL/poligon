# Drives a running editor from another program, as an agent does (poligon editor-command): changes,
# errors, pictures, a script, saving, a level changed on disk, a copy recovered after the editor was
# killed, and who may connect. Once without a window and, with -Window, once with one.
# Usage: editor_command_test.ps1 -Editor editor.exe -Tool poligon.exe -Folder FOLDER [-Window]
param([string]$Editor, [string]$Tool, [string]$Folder, [switch]$Window)
$ErrorActionPreference = 'Stop'
$failures = 0
function Expect([bool]$good, [string]$what) {
    if (-not $good) { Write-Host "FAIL: $what"; $script:failures++ }
}

if (Test-Path $Folder) { Remove-Item -Recurse -Force $Folder }
& $Tool new $Folder command_game | Out-Null
Expect ($LASTEXITCODE -eq 0) 'a project is made'
$level = Join-Path $Folder 'levels\start.level'
# Without the game's code (no module, no component of its own): nothing is built here.
$file = Join-Path $Folder 'command_game.poligon'
[IO.File]::WriteAllText($file, ((Get-Content $file) -notmatch '^module' -join "`n") + "`n")
[IO.File]::WriteAllText($level, ((Get-Content $level) -notmatch 'Spinner' -join "`n") + "`n")
$project = Join-Path $Folder 'command_game.poligon'
$data = Join-Path $Folder 'data'

function Start-Editor {
    $arguments = @("`"$project`"", '--data', "`"$data`"")
    if (-not $Window) { $arguments += @('--headless', '--serve') }
    $log = Join-Path $Folder 'editor.log'
    $process = Start-Process -FilePath $Editor -ArgumentList $arguments -PassThru -WindowStyle Minimized -RedirectStandardOutput $log -RedirectStandardError "$log.err"
    $null = $process.Handle  # so that the exit code can be read
    for ($i = 0; $i -lt 600; $i++) {
        if ($process.HasExited) { break }
        if ([IO.Directory]::GetFiles('\\.\pipe\') -contains "\\.\pipe\poligon-editor-$($process.Id)") { return $process }
        Start-Sleep -Milliseconds 100
    }
    Write-Host (Get-Content $log, "$log.err" -Raw)
    throw 'the editor did not start'
}

# Runs a command; gives its result as an object. $script:code is the exit code.
function Send([string[]]$words) {
    $text = & $Tool editor-command --pid $script:process.Id --json @words
    $script:code = $LASTEXITCODE
    return $text | ConvertFrom-Json
}

# For commands that fail with a message on the error stream, which Windows PowerShell takes for an exception.
function Send-Quietly {
    $ErrorActionPreference = "Continue"
    $null = & $Tool editor-command @args 2>&1
    $script:code = $LASTEXITCODE
}

$process = Start-Editor
try {
    $info = Send 'editor.info'
    Expect ($info.ok -and $info.data.entities -eq 6 -and -not $info.data.unsaved -and $info.data.window -eq [bool]$Window) 'the editor says what is open'
    $list = & $Tool editor-command --list
    Expect (($list -join "`n") -match "$($process.Id) .*command_game.poligon") 'it is in the list of editors'
    Expect ((& $Tool editor-command --project $project selection.get) -eq 'nothing') 'and found by its project'

    $added = Send 'entity.add_prefab', 'prefab=crate', 'position=1 0.5 2'
    Expect ($added.ok -and $added.changes.Count -eq 1 -and $added.changes[0].what -eq 'added' -and $added.data.path -eq 'crate') 'an entity is added'
    $set = Send 'entity.set', 'entity=sign', 'member=Transform.position', 'value=-3 2.5 -8'
    Expect ($set.changes[0].where -eq 'sign.Transform.position' -and $set.changes[0].before -eq '-3 1.5 -8' -and $set.changes[0].after -eq '-3 2.5 -8') 'a value with spaces is one argument'
    $wrong = Send 'entity.set', 'entity=sign', 'member=RigidBody.kind', 'value=Floating'
    Expect (-not $wrong.ok -and $code -eq 1 -and $wrong.error.argument -eq 'value' -and $wrong.error.allowed -contains 'Dynamic') 'an error says what is allowed'
    $text = & $Tool editor-command --pid $process.Id history.list
    Expect ($text[0] -match '^ai: entity.add_prefab' -and $text.Count -eq 2) 'the history names the author, as text for people'
    Send-Quietly --pid $process.Id --author person entity.list
    Expect ($code -eq 1) 'nobody is "person" from outside'
    Send-Quietly --pid $process.Id entity.nothing
    Expect ($code -eq 1) 'an unknown command is exit code 1'
    Send-Quietly --pid 4 editor.info
    Expect ($code -eq 2) 'no editor is exit code 2'
    $undo = Send 'history.undo'
    Expect ($undo.ok -and $undo.message -match '^2 steps' -and -not (Send 'editor.info').data.unsaved) 'one undo takes back what the AI did'
    $null = Send 'history.redo'

    # What is seen.
    $picture = Join-Path $Folder 'picture.png'
    $taken = Send 'view.picture', "path=$picture", 'width=320', 'height=180', 'position=0 2 6', 'turn=0', 'tilt=-5'
    Expect ($taken.ok -and (Get-Item $picture).Length -gt 1000) 'a picture is taken from anywhere'
    $pick = Send 'view.pick', 'x=0.5', 'y=0.5', 'position=6 5 6', 'turn=0', 'tilt=-89'
    Expect ($pick.ok -and $pick.data.entity -eq 'ground') 'what is under a point of the picture'
    $bad = Send 'view.picture', "path=$picture", 'width=9'
    Expect (-not $bad.ok -and $bad.error.argument -eq 'width') 'a size out of its range is refused'
    $describe = Send 'describe'
    Expect ($describe.data.commands.Count -gt 60 -and $describe.data.components.Count -ge 11) 'describe lists everything'

    # Labels, a picture before and after, seen from an entity's camera, and the level check.
    $labeled = Send 'view.picture', "path=$picture", 'width=320', 'height=180', 'position=0 2 6', 'turn=0', 'tilt=-5', 'labels=1', 'colliders=1'
    $sign = $labeled.data.labels | Where-Object { $_.entity -eq 'sign' }
    Expect ($labeled.ok -and $sign -and $sign.box.Count -eq 4 -and $sign.box[0] -lt $sign.box[2]) 'a picture with names gives their boxes'
    $eyes = Send 'view.picture', "path=$Folder\a.png", 'width=320', 'height=180', 'camera=player/eyes'
    Expect ($eyes.ok) 'a picture from an entity''s camera'
    Expect ((Send 'view.picture', "path=$Folder\b.png", 'camera=sign').error.allowed -contains 'player/eyes') 'an entity without one: those with'
    $null = Send 'entity.place', 'entity=crate_1', 'position=3 0.5 -6'
    $null = Send 'view.picture', "path=$Folder\b.png", 'width=320', 'height=180', 'camera=player/eyes'
    $null = Send 'history.undo', 'steps=1'
    $same = Send 'picture.compare', "a=$Folder\a.png", "b=$Folder\a.png"
    $moved = Send 'picture.compare', "a=$Folder\a.png", "b=$Folder\b.png", "difference=$Folder\difference.png"
    Expect ($same.data.different_pixels -eq 0 -and $moved.data.different_pixels -gt 50 -and $moved.data.box.Count -eq 4 -and (Test-Path "$Folder\difference.png")) 'before and after are compared'
    $null = Send 'entity.place', 'entity=crate_1', 'position=0 0.5 -6'
    $null = Send 'history.undo', 'steps=1'
    $check = Send 'level.check'
    Expect ($check.ok -and @($check.data | Where-Object { $_.error }).Count -eq 0) 'the level has no errors'
    $null = Send 'component.add', 'entity=sign', 'component=RigidBody'
    $check = Send 'level.check'
    Expect ($check.data[0].where -eq 'sign' -and $check.data[0].kind -eq 'setup') 'an error is found, with its entity'
    $null = Send 'history.undo', 'steps=1'
    $copied = Send 'entity.copy_text', 'entity=crate_1'
    $pasted = Send 'entity.paste_text', "text=$($copied.data)", 'position=8 0.5 0'
    Expect ($pasted.ok -and $pasted.data.paths[0] -eq 'crate_1_2') 'entities are copied as text and pasted'
    $null = Send 'history.undo', 'steps=1'

    # A script, and the commands saved: run again they give the same level.
    $script = Join-Path $Folder 'script.txt'
    [IO.File]::WriteAllText($script, "poligon-commands 1`n# two lamps`nentity.add name=lamp position=`"0 3 0`"`ncomponent.add component=Light`nselection.duplicate`n")
    $ran = Send 'commands.run_script', "path=$script"
    Expect ($ran.ok -and $ran.message -eq '3 commands run') 'a script is run'
    [IO.File]::WriteAllText($script, "entity.add name=x`nentity.wrong`n")
    $failed = Send 'commands.run_script', "path=$script"
    Expect (-not $failed.ok -and $failed.error.line -eq 2 -and $failed.error.file -eq $script) 'a script that fails names its line'
    $null = Send 'history.undo', 'steps=1'
    $saved = Join-Path $Folder 'commands.txt'
    Expect ((Send 'history.save_commands', "path=$saved").ok) 'the commands are saved'
    $now = (Send 'level.text').data
    & $Editor $project --headless --data "$Folder\data2" --commands $saved --ticks 1 | Out-Null
    Expect ($LASTEXITCODE -eq 0) 'they run in an editor without a window'
    $copy = Join-Path $Folder 'levels\copy.level'
    [IO.File]::WriteAllText($saved, [IO.File]::ReadAllText($saved) + "level.save_as path=copy`n")
    & $Editor $project --headless --data "$Folder\data2" --commands $saved --ticks 1 | Out-Null
    Expect ([IO.File]::ReadAllText($copy) -ceq $now) 'and give the same level to the byte'

    # Saving, and a level changed on disk.
    Expect (-not (Send 'level.open', 'path=copy').ok) 'a level with unsaved changes is not left'
    Expect ((Send 'level.save').ok -and [IO.File]::ReadAllText($level) -ceq $now) 'the level is saved'
    Expect ((Send 'level.open', 'path=copy').ok -and (Send 'level.open', 'path=start').ok) 'another is opened, and the first again'
    $missing = Send 'level.open', 'path=nowhere'
    Expect (-not $missing.ok -and $missing.error.allowed -contains 'copy') 'a level that is not there: those that are'
    $null = Send 'entity.add', 'name=mine'
    [IO.File]::WriteAllText($level, $now + "entity from_outside`nend`n")
    if (-not $Window) {  # with a window the editor sees it by itself and asks the person
        Expect (-not (Send 'level.save').ok) 'a file another program changed is not written over'
        Expect ((Send 'level.reload').ok -and (Send 'entity.list').message -match 'from_outside') 'it is read again'
    } else {
        Expect ((Send 'level.save', 'overwrite=1').ok) 'a file another program changed is written over when told to'
    }
    [IO.File]::WriteAllText((Join-Path $Folder 'levels\broken.level'), "poligon-level 1`nentity a`n    NoSuch.member 3`nend`n")
    $before = (Send 'level.text').data
    $broken = Send 'level.open', 'path=broken', 'discard=1'
    Expect (-not $broken.ok -and $broken.error.line -eq 3 -and $broken.error.file -match 'broken.level' -and (Send 'level.text').data -ceq $before) 'a level that does not read is named with its line, and the open one stays'

    # Prefabs: saved from an entity, opened, changed, and back to the level; a file changed beside.
    $null = Send 'level.save', 'overwrite=1'
    $null = Send 'entity.add', 'name=totem', 'position=0 1 -3'
    $null = Send 'component.add', 'entity=totem', 'component=ShapeRenderer'
    Expect ((Send 'prefab.save', 'entity=totem', 'name=props/totem').ok -and (Test-Path "$Folder\prefabs\props\totem.prefab")) 'an entity is saved as a prefab'
    Expect ((Send 'files.list').data.prefabs -contains 'props/totem') 'and is among the files'
    Expect (-not (Send 'prefab.open', 'prefab=props/totem').ok) 'a level with unsaved changes is not left for a prefab'
    $null = Send 'history.undo', 'steps=3'
    $null = Send 'level.open', 'path=start', 'discard=1'
    $null = Send 'entity.add_prefab', 'prefab=props/totem', 'position=0 1 -3'
    $null = Send 'level.save'
    $open = Send 'prefab.open', 'prefab=props/totem'
    Expect ($open.ok -and (Send 'editor.info').data.entities -eq 1) 'a prefab is opened'
    Expect ((Send 'view.picture', "path=$picture", 'width=320', 'height=180').ok) 'and drawn'
    Expect (-not (Send 'play.run').ok) 'it is not played'
    $null = Send 'entity.set', 'entity=totem', 'member=ShapeRenderer.color', 'value=1 0 0 1'
    Expect ((Send 'level.save').ok -and (Send 'prefab.close').ok) 'saved, and back to the level'
    Expect ((Send 'entity.get', 'entity=totem').data.components.ShapeRenderer.color -eq '1 0 0 1') 'which has the change'
    [IO.File]::WriteAllText("$Folder\prefabs\props\totem.prefab", "poligon-prefab 1`nentity totem`n    ShapeRenderer.color 0 1 0 1`nend`n")
    for ($i = 0; $i -lt 50 -and (Send 'entity.get', 'entity=totem').data.components.ShapeRenderer.color -ne '0 1 0 1'; $i++) { Start-Sleep -Milliseconds 100 }
    Expect ((Send 'entity.get', 'entity=totem').data.components.ShapeRenderer.color -eq '0 1 0 1' -and -not (Send 'editor.info').data.unsaved) 'a prefab changed beside is seen by itself'
    $null = Send 'entity.delete', 'entity=totem'
    $null = Send 'level.save'

    # Materials and shaders: made, set, undone, given to an entity; a shader that does not compile names its line.
    $made = Send 'material.new', 'name=props/gold'
    Expect ($made.ok -and (Send 'material.set', 'name=props/gold', 'member=roughness', 'value=0.3').ok -and (Get-Content "$Folder\materials\props\gold.material") -contains 'roughness 0.3') 'a material is made and set'
    Expect ((Send 'material.set', 'name=props/gold', 'member=roughness', 'value=3').error.reason -match 'out of the range') 'a value out of its range is refused'
    Expect ((Send 'material.set', 'name=props/gold', 'member=rougness', 'value=1').error.allowed -contains 'roughness') 'an unknown one: those there are'
    Expect ((Send 'material.set', 'name=props/gold', 'member=color', 'value=1 0.8 0.3 1').ok -and (Send 'material.undo').ok -and (Get-Content "$Folder\materials\props\gold.material") -notcontains 'color 1 0.8 0.3 1' -and (Send 'material.redo').ok) 'a change is taken back and made again'
    Expect ((Send 'material.picture', 'name=props/gold', "path=$Folder\gold.png", 'size=64').ok -and (Test-Path "$Folder\gold.png")) 'a picture of it'
    Expect ((Send 'entity.set_material', 'entity=crate_1', 'material=props/gold').ok -and (Send 'material.list').data[0].used -eq 1) 'it is given to an entity'
    Expect ((Send 'entity.set_material', 'entity=crate_1', 'material=nothing').error.allowed -contains 'props/gold') 'one that is not there: those there are'
    $shader = Send 'shader.new', 'name=paint', 'material=painted'
    # A build folder with AddressSanitizer is no package: there is no shader tool beside its editor.
    if ($shader.ok -or $shader.error.reason -notmatch 'no shader tool') {
    Expect ($shader.ok) "a shader is made and built: $($shader.error.reason)"
    $described = Send 'material.describe', 'name=painted'
    Expect (@($described.data.members | Where-Object { $_.name -eq 'parameter.tint' -and $_.type -eq 'float3' }).Count -eq 1) 'its parameters are known'
    Expect ((Send 'material.set', 'name=painted', 'member=parameter.tint', 'value=1 0 0').ok -and -not (Send 'material.set', 'name=painted', 'member=parameter.tint', 'value=1').ok) 'a parameter is set, with as many numbers as it has'
    $null = Send 'entity.set_material', 'entity=crate_1', 'material=painted'
    $null = Send 'view.picture', "path=$Folder\before.png", 'width=160', 'height=90', 'camera=player/eyes'
    $source = "$Folder\shaders\paint.material.hlsl"
    $good = [IO.File]::ReadAllText($source)
    [IO.File]::WriteAllText($source, $good.Replace('    surface.roughness = material.roughness;', '    surface.roughness = material.rough;'))
    $wrong = [array]::FindIndex($good.Split("`n"), [Predicate[string]]{ $args[0] -match 'material.roughness' }) + 1
    $broken = Send 'shader.build', 'name=paint'
    Expect (-not $broken.ok -and $broken.error.file -match 'paint.material.hlsl' -and $broken.error.line -eq $wrong) "a shader that does not compile: its file and line ($($broken.error.file) $($broken.error.line) $wrong $($broken.error.reason))"
    Expect ((Send 'view.picture', "path=$Folder\same.png", 'width=160', 'height=90', 'camera=player/eyes').ok -and (Send 'picture.compare', "a=$Folder\before.png", "b=$Folder\same.png").data.different_pixels -lt 20) 'the old one is drawn meanwhile'
    [IO.File]::WriteAllText($source, $good.Replace('material.tint;', 'material.tint * float3(0.0, 0.0, 0.0) + float3(0.0, 1.0, 0.0);'))
    $rebuilt = Send 'shader.build', 'name=paint'
    Expect ($rebuilt.ok) 'and the changed one is built'
    Expect ((Send 'view.picture', "path=$Folder\after.png", 'width=160', 'height=90', 'camera=player/eyes').ok -and (Send 'picture.compare', "a=$Folder\before.png", "b=$Folder\after.png").data.different_pixels -gt 100) 'and drawn'
    [IO.File]::WriteAllText("$Folder\materials\painted.material", "poligon-material 1`nshader nothing`n")
    Start-Sleep -Milliseconds 1500
    Expect (@((Send 'level.check').data | Where-Object { $_.where -eq 'crate_1' -and $_.kind -eq 'missing_asset' }).Count -eq 1) 'the level check knows a material whose shader is missing'
    }
    $null = Send 'level.open', 'path=start', 'discard=1'

    # Models and textures changed beside are cooked and loaded again, also while a game runs.
    function Write-Box([double]$half) {
        $corners = foreach ($x in -1, 1) { foreach ($y in -1, 1) { foreach ($z in -1, 1) { "v $($x * $half) $($y * $half) $($z * $half)" } } }
        $faces = 'f 1 2 4 3', 'f 5 7 8 6', 'f 1 5 6 2', 'f 3 4 8 7', 'f 1 3 7 5', 'f 2 6 8 4'
        [IO.File]::WriteAllText("$Folder\assets\box.obj", ((@($corners) + $faces) -join "`n") + "`n")
    }
    Write-Box 0.3
    Copy-Item "$Folder\a.png" "$Folder\assets\paint.png"
    [IO.File]::AppendAllText("$Folder\assets\assets.txt", "`nmodel box`nsource box.obj`n`ntexture paint_color`nsource paint.png`nformat rgba8`n")
    for ($i = 0; $i -lt 80 -and (Send 'files.list').data.models -notcontains 'box'; $i++) { Start-Sleep -Milliseconds 100 }
    Expect ((Send 'files.list').data.models -contains 'box') 'a model added to the list is cooked by itself'
    $null = Send 'entity.add', 'name=box', 'model=box', 'position=0 1 -3'
    $null = Send 'material.new', 'name=textured'
    Expect ((Send 'material.set', 'name=textured', 'member=texture.base_color', 'value=paint_color').ok) 'a material takes a texture of the list'
    $null = Send 'entity.set_material', 'entity=box', 'material=textured'
    $null = Send 'view.picture', "path=$Folder\small.png", 'width=160', 'height=90', 'position=0 1 0', 'turn=0', 'tilt=0'
    Expect ((Send 'play.start', 'paused=1').ok -and (Send 'play.step', 'ticks=10').data.tick -eq 10) 'a game is started'
    Write-Box 0.8
    for ($i = 0; $i -lt 100 -and (Get-Content (Join-Path $Folder 'editor.log') -Raw) -notmatch 'loaded again:.* box'; $i++) { Start-Sleep -Milliseconds 100 }
    Expect ((Get-Content (Join-Path $Folder 'editor.log') -Raw) -match 'loaded again:.* box') 'a changed model is loaded again'
    Expect ((Send 'play.status').data.tick -eq 10 -and (Send 'play.step').data.tick -eq 11) 'the game goes on from its tick'
    $null = Send 'play.stop'
    $null = Send 'view.picture', "path=$Folder\large.png", 'width=160', 'height=90', 'position=0 1 0', 'turn=0', 'tilt=0'
    Expect ((Send 'picture.compare', "a=$Folder\small.png", "b=$Folder\large.png").data.different_pixels -gt 300) 'and shown'
    Copy-Item "$Folder\gold.png" "$Folder\assets\paint.png" -Force
    (Get-Item "$Folder\assets\paint.png").LastWriteTime = Get-Date
    for ($i = 0; $i -lt 100 -and (Get-Content (Join-Path $Folder 'editor.log') -Raw) -notmatch 'loaded again:.* paint_color'; $i++) { Start-Sleep -Milliseconds 100 }
    $null = Send 'view.picture', "path=$Folder\painted.png", 'width=160', 'height=90', 'position=0 1 0', 'turn=0', 'tilt=0'
    Expect ((Send 'picture.compare', "a=$Folder\large.png", "b=$Folder\painted.png").data.different_pixels -gt 100) 'so is a texture'
    $null = Send 'level.open', 'path=start', 'discard=1'

    # A file imported, its settings, what it holds, a pose; the sound of none; paths, triggers and the way on a
    # navigation mesh; the profiler; keys without a module.
    Copy-Item "$Folder\assets\box.obj" "$Folder\outside.obj"
    $imported = Send 'asset.import', "path=$Folder\outside.obj", 'name=props/outside'
    Expect ($imported.ok -and (Test-Path "$Folder\assets\props\outside\outside.obj") -and (Send 'files.list').data.models -contains 'props/outside') "a file is imported and cooked: $($imported.error.reason)"
    Expect ((Send 'asset.set', 'name=props/outside', 'setting=max_size', 'value=256').ok -and (Send 'asset.get', 'name=props/outside').data.lines -contains 'max_size 256') 'a setting is written into the list'
    $wrong = Send 'asset.set', 'name=props/outside', 'setting=max_size', 'value=big'
    Expect (-not $wrong.ok -and (Send 'asset.get', 'name=props/outside').data.lines -contains 'max_size 256') 'a wrong one changes nothing'
    $info = Send 'model.info', 'model=props/outside'
    Expect ($info.data.triangles -eq 12 -and [math]::Abs($info.data.size[0] - 1.6) -lt 0.01) 'what a model holds'
    Expect ((Send 'animation.picture', 'model=props/outside', "path=$Folder\pose.png", 'size=64').ok -and (Test-Path "$Folder\pose.png")) 'a picture of a pose'
    Expect ((Send 'animation.picture', 'model=props/outside', "path=$Folder\pose.png", 'clip=run').error.reason -match 'no clip') 'a clip it has not'
    Expect (-not (Send 'sound.play', 'sound=nothing').ok -and (Send 'asset.remove', 'name=props/outside').ok) 'a sound that is not there; an asset taken out'
    $null = Send 'level.open', 'path=start', 'discard=1'
    $built = Send 'nav.build'
    Expect ($built.ok -and $built.data.polygons -ge 1 -and (Test-Path "$Folder\levels\start.navmesh")) "a navigation mesh is built: $($built.error.reason)"
    $way = Send 'nav.path', 'from=-5 0 5', 'to=5 0 5'
    Expect ($way.data.reachable -and [math]::Abs($way.data.length - 10) -lt 1.5) 'the way on it'
    $null = Send 'entity.add', 'name=gate', 'position=2 1 2'
    Expect ((Send 'component.add', 'entity=gate', 'component=Trigger').ok -and (Send 'component.add', 'entity=gate', 'component=ParticleSource').ok) 'a trigger and particles'
    Expect ((Send 'component.add', 'entity=gate', 'component=PathFollower').ok -and @((Send 'level.check').data | Where-Object { $_.where -eq 'gate' -and $_.text -match 'PathFollower' }).Count -eq 1) 'a follower of no path is found'
    Expect ((Send 'view.picture', "path=$Folder\marks.png", 'width=160', 'height=90', 'paths=1', 'navmesh=1').ok) 'they are shown in a picture'
    $profile = Send 'profile.run', 'frames=5', 'width=160', 'height=90'
    Expect ($profile.data.frames -eq 5 -and $profile.data.whole_ms -gt 0) 'what frames cost'
    Expect (-not (Send 'keys.list').ok) 'no keys without the game''s code'
    $null = Send 'level.open', 'path=start', 'discard=1'

    # The editor killed with unsaved changes: the next one finds the copy.
    Expect ((Send 'level.save', 'overwrite=1').ok) 'saved'
    $null = Send 'entity.add', 'name=almost_lost'
    $lost = (Send 'level.text').data
    Expect ((Send 'level.autosave').ok) 'the copy is written'
    $process.Kill(); $process.WaitForExit()
    $process = Start-Editor
    Expect ((Send 'editor.info').data.recoverable) 'the next editor says there is a copy'
    Expect ((Send 'entity.list').message -notmatch 'almost_lost') 'the file is open, not the copy'
    $restored = Send 'recovery.restore'
    Expect ($restored.ok -and $restored.changes[0].where -eq 'almost_lost' -and (Send 'level.text').data -ceq $lost) 'the copy is taken, and what it adds is named'
    Expect ((Send 'history.undo').ok -and -not (Send 'editor.info').data.unsaved -and -not (Send 'editor.info').data.recoverable) 'one undo goes back to the file'

    # Nobody else on this machine may open the pipe, and nobody over the network.
    $pipe = New-Object IO.Pipes.NamedPipeClientStream('.', "poligon-editor-$($process.Id)", [IO.Pipes.PipeDirection]::InOut)
    $pipe.Connect(2000)
    $rules = $pipe.GetAccessControl().GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier])
    $me = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $allowed = @($rules | Where-Object { $_.AccessControlType -eq 'Allow' } | ForEach-Object { $_.IdentityReference.Value })
    $denied = @($rules | Where-Object { $_.AccessControlType -eq 'Deny' } | ForEach-Object { $_.IdentityReference.Value })
    Expect ($allowed.Count -eq 1 -and $allowed[0] -eq $me -and $denied -contains 'S-1-5-2') 'the pipe lets in this user alone, and nobody over the network'
    # A request that is none, and a client that goes away in the middle: the editor answers the next.
    $bytes = [Text.Encoding]::ASCII.GetBytes("nonsense`n")
    $pipe.Write($bytes, 0, $bytes.Length)
    $reader = New-Object IO.StreamReader($pipe)
    Expect ($reader.ReadLine() -match '^failed') 'a request that is none is refused'
    $bytes = [Text.Encoding]::ASCII.GetBytes('json entity.li')
    $pipe.Write($bytes, 0, $bytes.Length)
    $pipe.Dispose()
    Expect ((Send 'editor.info').ok) 'a client that goes away does not stop the next'

    $null = Send 'entity.add', 'name=unsaved'
    Expect (-not (Send 'editor.quit').ok) 'the editor does not end with unsaved changes'
    Expect ((Send 'editor.quit', 'discard=1').ok) 'unless told to'
    Expect ($process.WaitForExit(20000) -and $process.ExitCode -eq 0) 'it ends cleanly'
    Expect (@(Get-ChildItem (Join-Path $data 'autosave')).Count -eq 0) 'and leaves no copy'
} finally {
    if (-not $process.HasExited) { $process.Kill() }
}
if ($failures -gt 0) { Write-Host "$failures check(s) failed"; exit 1 }
Write-Host 'the editor is driven from outside'
exit 0
