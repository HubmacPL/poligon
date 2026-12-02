# A game's code made, built, exchanged and played from the editor, by commands alone: a new project built
# at the editor's start, a new script given to an entity, code that does not compile and does not
# link, members added, retyped and removed with the level's values kept, and Play.
# Usage: editor_build_test.ps1 -Bin build\dev\bin -Folder FOLDER [-Window]
param([string]$Bin, [string]$Folder, [switch]$Window)
$ErrorActionPreference = 'Stop'
$failures = 0
function Expect([bool]$good, [string]$what) {
    if (-not $good) { Write-Host "FAIL: $what"; $script:failures++ }
}
$tool = Join-Path $Bin 'poligon.exe'
if (Test-Path $Folder) { Remove-Item -Recurse -Force $Folder }
& $tool new $Folder build_game | Out-Null
Expect ($LASTEXITCODE -eq 0) 'a project is made'
# A text editor that only writes down what it was asked to open.
$opened = Join-Path $Folder 'opened.txt'
$env:POLIGON_CODE_EDITOR = "cmd.exe /d /s /c `"echo {file}:{line}>`"$opened`"`""

$arguments = @("`"$Folder\build_game.poligon`"")
if (-not $Window) { $arguments += @('--headless', '--serve') }
$log = Join-Path $Folder 'editor.log'
$process = Start-Process -FilePath (Join-Path $Bin 'editor.exe') -ArgumentList $arguments -PassThru -WindowStyle Minimized -RedirectStandardOutput $log -RedirectStandardError "$log.err"
$null = $process.Handle
try {
    for ($i = 0; $i -lt 1200 -and -not $process.HasExited; $i++) {
        if ([IO.Directory]::GetFiles('\\.\pipe\') -contains "\\.\pipe\poligon-editor-$($process.Id)") { break }
        Start-Sleep -Milliseconds 100
    }
    function Send([string[]]$words) {
        $text = & $tool editor-command --pid $process.Id --json @words
        $script:code = $LASTEXITCODE
        return $text | ConvertFrom-Json
    }
    function Edit-File([string]$name, [string]$from, [string]$to) {
        $path = Join-Path $Folder "src\$name"
        $text = [IO.File]::ReadAllText($path)
        if (-not $text.Contains($from)) { throw "$name has no $from" }
        [IO.File]::WriteAllText($path, $text.Replace($from, $to))
    }
    # With a window the first build runs while the window is there.
    for ($i = 0; $i -lt 600; $i++) {
        if ((Send 'build.status').data.state -ne 'running') { break }
        Start-Sleep -Milliseconds 100
    }
    $info = Send 'editor.info'
    Expect ($info.data.entities -eq 6) 'the code is built at the start, and the level with its component opens'
    Expect ((Send 'entity.get', 'entity=sign').data.components.Spinner.degrees_per_second -eq '90') 'with the component''s value'

    # A new script, given to an entity once it is built.
    $script = Send 'script.new', 'name=BlackBear', 'entity=crate_1'
    Expect ($script.ok -and $code -eq 0 -and $script.data.state -eq 'succeeded') 'a script is made and built'
    Expect ((Test-Path "$Folder\src\scripts\black_bear.cpp") -and (Get-Content "$Folder\src\scripts.cpp" -Raw).Contains('RegisterBlackBear(scene);')) 'its files are there and it is called'
    Expect ((Send 'entity.get', 'entity=crate_1').data.components.BlackBear.speed -eq '1') 'the entity has it'
    Expect ((Send 'history.list').data.undo[0].command -eq 'component.add component=BlackBear entity=crate_1') 'as a step of the history'
    Expect ((Send 'describe', 'name=BlackBear').data.components[0].members[0].maximum -eq 100) 'and it is described'
    Expect (-not (Test-Path $opened)) 'nothing is opened for another program'
    $open = Send 'script.open', 'name=BlackBear'
    for ($i = 0; $i -lt 50 -and -not (Test-Path $opened); $i++) { Start-Sleep -Milliseconds 100 }
    Expect ($open.ok -and (Get-Content $opened -Raw).Contains('black_bear.cpp:1')) 'it is opened by its name'
    Remove-Item $opened -ErrorAction SilentlyContinue
    Expect (-not (Send 'script.open', 'name=Transform').ok) 'a component of the engine is no script'
    Expect (-not (Send 'script.new', 'name=BlackBear').ok) 'not twice'
    Expect (-not (Send 'script.new', 'name=black bear').ok) 'nor with a name that is none'
    $null = Send 'entity.set', 'entity=crate_1', 'member=BlackBear.speed', 'value=2.5'
    $null = Send 'entity.set', 'entity=sign', 'member=Spinner.degrees_per_second', 'value=33.25'

    # A member added: the others keep their values.
    Edit-File 'scripts\black_bear.h' 'float speed = 1.0f;' "bool hungry = true;`n    float speed = 1.0f;"
    Edit-File 'scripts\black_bear.cpp' '.member("speed", &BlackBear::speed)' '.member("hungry", &BlackBear::hungry).member("speed", &BlackBear::speed)'
    $built = Send 'build.run'
    $bear = (Send 'entity.get', 'entity=crate_1').data.components.BlackBear
    Expect ($built.ok -and $bear.speed -eq '2.5' -and $bear.hungry -eq '1') 'a member added: the old value stays, the new one has its default'
    Expect ((Send 'entity.get', 'entity=sign').data.components.Spinner.degrees_per_second -eq '33.25') 'and so does every other component'

    # It points at another entity and needs a component beside it.
    Edit-File 'scripts\black_bear.h' 'bool hungry = true;' "poligon::EntityRef home;`n    bool hungry = true;"
    Edit-File 'scripts\black_bear.cpp' '.member("hungry", &BlackBear::hungry)' '.member("home", &BlackBear::home).member("hungry", &BlackBear::hungry)'
    Edit-File 'scripts\black_bear.cpp' 'scene.RegisterComponent<BlackBear>();' "scene.RegisterComponent<BlackBear>();`n    scene.RequireComponent(`"BlackBear`", `"Light`");"
    Edit-File 'scripts\black_bear.cpp' 'const glm::vec3 forward' "(void)script.home.Get(it.world());`n            const glm::vec3 forward"
    Expect ((Send 'build.run').ok -and (Send 'entity.set', 'entity=crate_1', 'member=BlackBear.home', 'value=sign').ok) 'a member that points at an entity'
    $null = Send 'selection.set', 'entity=crate_1'
    Start-Sleep -Milliseconds 300
    Expect ((Send 'entity.get', 'entity=crate_1').data.components.BlackBear.home -eq 'sign') 'it does'
    Expect (@((Send 'level.check').data | Where-Object { $_.text -match 'needs a Light' }).Count -eq 1 -or (Send 'level.check').message -match 'needs a Light') 'the check says what it needs'
    Expect ((Send 'component.add', 'entity=crate_1', 'component=Light').ok -and -not (Send 'component.remove', 'entity=crate_1', 'component=Light').ok) 'which is not taken away once it is there'

    # Code that does not compile, and does not link: errors as data, nothing changes.
    $before = (Send 'level.text').data
    Edit-File 'scripts\black_bear.cpp' 'const glm::vec3 forward' 'const glm::vec3 forward = not_there; const glm::vec3 unused'
    $failed = Send 'build.run'
    Expect (-not $failed.ok -and $code -eq 1 -and $failed.error.file -match 'black_bear\.cpp$' -and $failed.error.line -gt 10) 'an error has its file and line'
    $first = $failed.data.errors[0]
    Expect ($first.code -match '^C\d+$' -and $first.text.Length -gt 3 -and -not $first.text.Contains([char]0xFFFD)) 'its code and its text, in letters that read'
    Expect ((Send 'level.text').data -ceq $before -and (Send 'entity.set', 'entity=crate_1', 'member=BlackBear.hungry', 'value=0').ok) 'the level stays and the old code goes on'
    $null = Send 'history.undo', 'steps=1'
    $open = Send 'files.open', "path=$($failed.error.file)", "line=$($failed.error.line)"
    for ($i = 0; $i -lt 50 -and -not (Test-Path $opened); $i++) { Start-Sleep -Milliseconds 100 }
    Expect ($open.ok -and (Get-Content $opened -Raw).Contains("black_bear.cpp:$($failed.error.line)")) 'the file is opened at the line'
    Expect (-not (Send 'files.open', 'path=src\nothing.cpp').ok) 'a file that is not there is not'
    Edit-File 'scripts\black_bear.cpp' 'const glm::vec3 forward = not_there; const glm::vec3 unused' 'extern int missing(); const int unused = missing(); (void)unused; const glm::vec3 forward'
    $failed = Send 'build.run'
    Expect (-not $failed.ok -and ($failed.data.errors | Where-Object { $_.code -eq 'LNK2019' })) 'so is a linker''s error'
    Edit-File 'scripts\black_bear.cpp' 'extern int missing(); const int unused = missing(); (void)unused; const glm::vec3 forward' 'const glm::vec3 forward'
    Edit-File '..\CMakeLists.txt' 'enable_testing()' "enable_testing()`nno_such_command()"
    $failed = Send 'build.run'
    Expect (-not $failed.ok -and $failed.error.file -match 'CMakeLists\.txt$' -and $failed.error.line -gt 20) 'and CMake''s'
    Edit-File '..\CMakeLists.txt' "enable_testing()`nno_such_command()" 'enable_testing()'

    # A member retyped and one removed: what still reads stays, the rest is named and left out.
    Edit-File 'scripts\black_bear.h' "bool hungry = true;`n    float speed = 1.0f;" 'glm::vec3 speed{0.0f, 0.0f, 7.0f};'
    Edit-File 'scripts\black_bear.cpp' '.member("hungry", &BlackBear::hungry).member("speed", &BlackBear::speed)' '.member("speed", &BlackBear::speed)'
    Edit-File 'scripts\black_bear.cpp' 'script.speed * it' 'script.speed.z * it'
    $built = Send 'build.run'
    Expect ($built.ok -and $built.data.left_out.Count -eq 1 -and $built.data.left_out[0] -match '^BlackBear\.speed 2\.5') 'a value of another type is left out and named'
    Expect ((Send 'entity.get', 'entity=crate_1').data.components.BlackBear.speed -eq '0 0 7') 'the member has its new default'
    Expect ((Send 'history.undo', 'steps=1').ok) 'steps made with the old code can be taken back'
    Expect ((Send 'entity.list').data.Count -eq 6) 'without losing an entity'
    $null = Send 'history.redo', 'steps=1'

    # Nothing to build; a build stopped.
    $again = Send 'build.run'
    Expect ($again.ok -and $again.data.left_out.Count -le 1) 'a build with nothing to do'
    Expect (-not (Send 'build.stop').ok) 'no build to stop'
    Edit-File 'scripts\black_bear.h' '// BlackBear:' '// Changed. BlackBear:'
    $running = Send 'build.run', 'wait=0'
    Expect ($running.ok -and $running.message -eq 'building') 'a build that is not waited for'
    Expect (-not (Send 'build.run').ok) 'one at a time'
    Expect ((Send 'build.stop').ok) 'it is stopped'
    for ($i = 0; $i -lt 100; $i++) {
        $state = (Send 'build.status').data.state
        if ($state -ne 'running') { break }
        Start-Sleep -Milliseconds 100
    }
    Expect ($state -eq 'stopped') 'and says so'
    Expect ((Send 'build.run').ok) 'the next one builds'

    # Twenty exchanges in a row (three with a window); the level stays as it is.
    $text = (Send 'level.text').data
    $count = 20
    if ($Window) { $count = 3 }
    for ($i = 1; $i -le $count; $i++) {
        [IO.File]::WriteAllText("$Folder\src\scripts\version.cpp", "extern `"C`" int version_$i() { return $i; }`n")
        $built = Send 'build.run'
        if (-not $built.ok) { break }
    }
    Expect ($built.ok -and $i -eq $count + 1 -and (Send 'level.text').data -ceq $text) 'exchanges in a row'
    Expect (@(Get-ChildItem "$Folder\.poligon_editor\modules" -Directory).Count -eq 1) 'one copy of the module is kept'

    # Play in the editor: the same game as the program's, by the tick; input, values, pictures, kept values, and
    # the code exchanged while it runs.
    $level = "$Folder\levels\compare.level"
    [IO.File]::WriteAllText($level, (Send 'level.text').data)
    $host_out = & (Join-Path $Bin 'poligon_game_host.exe') "$Folder\build\bin\build_game_module.dll" --project "$Folder\build_game.poligon" --level $level --headless --ticks 120
    $hash = (($host_out | Where-Object { $_ -match '^state_hash=' }) -replace 'state_hash=', '').Trim()
    $before = (Send 'level.text').data
    $start = Send 'play.start', 'paused=1', 'build=0'
    Expect ($start.ok -and $start.data.tick -eq 0 -and $start.data.paused) "a game is started at tick 0: $($start.error.reason)"
    $step = Send 'play.step', 'ticks=120'
    Expect ($step.data.tick -eq 120 -and $step.data.state_hash -eq $hash) "after 120 ticks it is in the state of the program's ($($step.data.state_hash), $hash)"
    Expect ((Send 'level.text').data -ceq $before) 'the level is not touched'
    Expect ((Send 'play.select', 'entity=player').ok -and -not (Send 'play.select', 'entity=nobody').ok) 'an entity of the game is shown in the inspector'
    Expect ((Send 'play.actions').data.name -contains 'forward') 'its actions are known'
    $from = ((Send 'play.get', 'entity=player').data.'Transform.position' -split ' ')[2]
    $null = Send 'play.input', 'action=forward', 'value=1'
    $null = Send 'play.step', 'ticks=30'
    $null = Send 'play.input'
    $to = ((Send 'play.get', 'entity=player').data.'Transform.position' -split ' ')[2]
    Expect ([math]::Abs([double]$to - [double]$from) -gt 0.3) 'the player walks when an action is held'
    Expect ((Send 'play.input', 'action=fly').error.allowed -contains 'jump') 'an action it has not: those it has'
    Expect ((Send 'play.picture', "path=$Folder\game.png", 'width=160', 'height=90').ok -and (Test-Path "$Folder\game.png")) 'a picture of it'
    Expect ((Send 'play.state', "path=$Folder\state.json").ok -and (Get-Content "$Folder\state.json" -Raw).Contains('player')) 'its state as JSON'
    Expect ((Send 'play.set', 'entity=crate_1', 'member=RigidBody.mass', 'value=77').ok -and (Send 'entity.get', 'entity=crate_1').data.components.RigidBody.mass -ne '77') 'a value is set in the game alone'
    Expect ((Send 'play.keep', 'entity=crate_1', 'member=RigidBody.mass').ok -and (Send 'entity.get', 'entity=crate_1').data.components.RigidBody.mass -eq '77') 'and kept in the level'
    Expect ((Send 'history.undo', 'steps=1').ok -and (Send 'level.text').data -ceq $before) 'as one step'
    Edit-File 'scripts\black_bear.cpp' 'script.speed.z * it' '2.0f * script.speed.z * it'
    Expect ((Send 'build.run').ok) 'new code is built while it runs'
    $status = Send 'play.status'
    Expect ($status.data.playing -and $status.data.tick -eq 150 -and (Send 'play.get', 'entity=crate_1').data.'RigidBody.mass' -eq '77') 'the game goes on with it from where it was'
    Expect ((Send 'play.step', 'ticks=5').data.tick -eq 155) 'tick by tick'
    Expect ((Send 'play.stop').ok -and -not (Send 'play.status').data.playing -and (Send 'level.text').data -ceq $before) 'it ends, and the level is as it was'
    Expect ((Send 'play.start', 'paused=1', "record=$Folder\walk.rec").ok) 'it is built and started again, recording'
    $null = Send 'play.input', 'action=forward', 'value=1'
    $recorded = (Send 'play.step', 'ticks=40').data.state_hash
    $null = Send 'play.stop'
    $null = Send 'play.start', 'paused=1', 'build=0', "replay=$Folder\walk.rec"
    Expect ((Send 'play.step', 'ticks=40').data.state_hash -eq $recorded) 'the recording played gives the same state'
    if ($Window) {
        $null = Send 'play.pause', 'on=0'
        Start-Sleep -Milliseconds 600
        Expect ((Send 'play.status').data.tick -gt 45) 'with a window time passes by itself'
        $null = Send 'play.pause', 'on=1'
    } else {
        Expect (-not (Send 'play.pause', 'on=0').ok) 'without a window it does not'
    }
    $null = Send 'play.stop'
    Expect ((Send 'play.start', 'paused=1', 'build=0', "state=$Folder\state.json", 'first_tick=145').ok -and (Send 'play.status').data.tick -eq 145 -and
            (Send 'play.get', 'entity=player').ok -and (Send 'play.step', 'ticks=5').data.tick -eq 150) 'the game goes on from a state dump'
    Expect (-not (Send 'play.start', 'paused=1', 'build=0', "state=$Folder\none.json").ok) 'a state dump that is not there'
    $null = Send 'play.stop'
    Expect (-not (Send 'play.step').ok) 'nothing to step then'

    # The game's keys, changed in the project's bindings; what its systems cost.
    $keys = (Send 'keys.list').data
    Expect (($keys | Where-Object { $_.action -eq 'forward' }).bindings -contains 'key W 1') 'the game''s own keys'
    Expect ((Send 'keys.bind', 'action=forward', 'key=Up', 'value=1').ok -and (Test-Path "$Folder\bindings.txt")) 'one is bound'
    Expect ((Send 'keys.bind', 'action=forward', 'key=Hyper').error.reason -match 'no key') 'a key that is none'
    Expect ((Send 'keys.bind', 'action=forward', 'key=gamepad_axis:LeftY', 'value=-1', 'dead_zone=0.2').ok -and
            ((Send 'keys.list').data | Where-Object { $_.action -eq 'forward' }).bindings -contains 'gamepad_axis LeftY -1 dead_zone=0.200000003') 'a gamepad''s stick is bound'
    Expect ((Send 'keys.bind', 'action=jump', 'key=joystick_hat:0:Up', 'device=1').ok -and
            ((Send 'keys.list').data | Where-Object { $_.action -eq 'jump' }).bindings -contains 'joystick_hat 0 Up 1 device=1') 'a joystick''s hat is bound'
    Expect ((Send 'keys.bind', 'action=forward', 'key=gamepad:Cross').error.reason -match 'no gamepad button') 'a gamepad button that is none'
    Expect ((Send 'keys.devices').ok) 'the controllers connected are listed'
    Expect ((Send 'keys.unbind', 'action=forward', 'binding=key W 1').ok -and ((Send 'keys.list').data | Where-Object { $_.action -eq 'forward' }).bindings -notcontains 'key W 1') 'one is taken away'
    Expect ((Send 'play.start', 'paused=1', 'build=0').ok) 'the game starts with them'
    $profile = Send 'profile.run', 'frames=10', 'width=160', 'height=90'
    Expect ($profile.data.tick_ms -gt 0 -and @($profile.data.systems.name -match 'poligon_scene').Count -gt 0) 'what its systems cost'
    $null = Send 'play.stop'
    Expect ((Send 'keys.reset').ok -and -not (Test-Path "$Folder\bindings.txt")) 'the game''s own again'

    # A sound, played twice and stopped.
    $wave = New-Object IO.MemoryStream
    $writer = New-Object IO.BinaryWriter $wave
    $writer.Write([Text.Encoding]::ASCII.GetBytes('RIFF')); $writer.Write([int](36 + 4410)); $writer.Write([Text.Encoding]::ASCII.GetBytes('WAVEfmt ')); $writer.Write([int]16); $writer.Write([int16]1); $writer.Write([int16]1)
    $writer.Write([int]22050); $writer.Write([int]44100); $writer.Write([int16]2); $writer.Write([int16]16); $writer.Write([Text.Encoding]::ASCII.GetBytes('data')); $writer.Write([int]4410); $writer.Write((New-Object byte[] 4410))
    [IO.File]::WriteAllBytes("$Folder\silence.wav", $wave.ToArray())
    Expect ((Send 'asset.import', "path=$Folder\silence.wav").ok -and (Send 'sound.stop').ok -and (Send 'sound.play', 'sound=silence').ok -and (Send 'sound.play', 'sound=silence').ok -and (Send 'sound.stop').ok) 'a sound is imported, played and stopped'
    $null = Send 'asset.remove', 'name=silence'

    # Buttons: commands in the middle of a frame, where no texture may be destroyed.
    if ($Window) {
        # A mouse and keys given: the command list opens by its shortcut, and Escape closes it.
        Expect (-not (Send 'window.input', 'steps=fly away').ok -and (Send 'window.input', 'steps=key Ctrl+P; wait 10; key Escape; wait 2; move 5 5; click 5 5; text x; real').ok) 'a mouse and keys are given'
        for ($i = 0; $i -lt 100 -and (Send 'window.input').data.left -gt 0; $i++) { Start-Sleep -Milliseconds 50 }
        Expect ((Send 'window.input').data.left -eq 0 -and -not $process.HasExited) 'and done'
        function Press([string]$command, [string]$until = '') {
            $escaped = $command.Replace('"', '\"')
            Expect ((Send 'window.press', "command=$escaped").ok) "pressed: $command"
            Start-Sleep -Milliseconds 400
            if ($until -ne '') {
                for ($i = 0; $i -lt 300 -and (Send $until).message -match 'running|building'; $i++) { Start-Sleep -Milliseconds 100 }
            }
            Expect (-not $process.HasExited) "the editor goes on after $command"
        }
        foreach ($folderName in 'Prefabs', 'Materials', 'Project') { Press "files.show folder=$folderName" }
        Press 'prefab.save entity=player name=pressed'
        Expect (Test-Path "$Folder\prefabs\pressed.prefab") 'a prefab is saved by a button'
        Press 'entity.add_prefab prefab=pressed'
        Press 'level.save'
        Press 'prefab.open prefab=pressed'
        Expect ((Send 'editor.info').message -match 'pressed.prefab') 'it is open'
        Press 'prefab.close'
        Press 'prefab.refresh'
        Press 'files.refresh'
        Press 'history.undo'
        Press 'material.new name=pressed'
        Press 'material.show name=pressed'
        Press 'entity.set_material entity=sign material=pressed'
        Press 'material.set name=pressed member=roughness value=0.3'
        Press 'shader.new name=pressed_shader'
        Press 'shader.build' 'shader.status'
        Press 'material.set name=pressed member=shader value=pressed_shader'
        Press 'material.set name=pressed member=blend value=Blend'
        Expect ((Send 'material.picture', 'name=pressed', "path=$Folder\pressed.png").ok) 'a material of a new shader, blended'
        [IO.File]::WriteAllText("$Folder\shaders\pressed_shader.material.hlsl", [IO.File]::ReadAllText("$Folder\shaders\pressed_shader.material.hlsl").Replace('#define MATERIAL_BLEND_OPTIONAL', '//'))
        Press 'shader.build' 'shader.status'
        Press 'project.cook'
        Press 'nav.build'
        Press 'play.start build=0'
        Press 'play.toggle' 'build.status'
        Press 'build.run' 'build.status'
        Press 'level.save'
        Press 'level.reload'
        Press 'level.new discard=1'
        Press 'level.open path=start.level discard=1'
        Press 'window.reset_layout'
        # Files deleted: a prefab that is used is not; undoing to a step that had it gives its entity back.
        $null = Send 'prefab.save', 'entity=sign', 'name=once', 'replace=0'
        Expect (Test-Path "$Folder\prefabs\once.prefab") 'a prefab nothing uses'
        $null = Send 'entity.add_prefab', 'prefab=once'
        $used = Send 'files.delete', 'path=prefabs/once.prefab', 'force=1'
        Expect (-not $used.ok -and $used.error.allowed[0] -match 'here' -and (Test-Path "$Folder\prefabs\once.prefab")) 'one that is used stays'
        $added = ((Send 'entity.list').data | Where-Object { $_.prefab -eq 'once' }).path
        $null = Send 'entity.delete', "entity=$added"
        Press 'files.delete path=prefabs/once.prefab'
        Expect (-not (Test-Path "$Folder\prefabs\once.prefab") -and (Send 'files.list').data.prefabs -notcontains 'once') 'it is deleted, and not in the list'
        $before = @((Send 'entity.list').data).Count
        Expect ((Send 'history.undo', 'steps=1').ok -and @((Send 'entity.list').data).Count -eq $before + 1) 'undone to when it was there: nothing is lost'
        $null = Send 'history.redo', 'steps=1'
        Expect (-not (Send 'files.delete', 'path=levels/start.level').ok -and -not (Send 'files.delete', 'path=build_game.poligon').ok -and -not (Send 'files.delete', 'path=src/scripts/spinner.cpp').ok -and
            -not (Send 'files.delete', "path=$env:WINDIR\win.ini").ok) 'what is open, the project, a script that is called and what is outside stay'
        Expect ((Send 'editor.info').ok) 'it still answers'
    }

    # The game's user interface: a document of the ui folder previewed and read again; the running game's own.
    New-Item -ItemType Directory -Force "$Folder\ui" | Out-Null
    $menu = '<rml><head><style>body { display: block; width: 100%; height: 100%; font-family: Arial; font-size: 20px; } button { display: block; width: 100px; height: 30px; }</style></head><body><button id="start">Start</button></body></rml>'
    [IO.File]::WriteAllText("$Folder\ui\menu.rml", $menu)
    Expect ((Send 'ui.preview', 'path=menu.rml').ok -and (Send 'ui.elements', 'width=320', 'height=180').message -match 'button #start box 0 0 100 30') 'a document previewed, its elements as text'
    Expect ((Send 'ui.picture', "path=$Folder\menu.png", 'width=320', 'height=180').ok -and (Test-Path "$Folder\menu.png")) 'a picture of it'
    [IO.File]::WriteAllText("$Folder\ui\menu.rml", $menu.Replace('Start', 'Begin'))
    Expect ((Send 'ui.reload').ok -and (Send 'ui.elements').message -match '"Begin"') 'read again after its file changed'
    Expect ((Send 'ui.debugger', 'on=1').ok -and (Send 'ui.debugger', 'on=0').ok) 'RmlUi''s debugger over it'
    Expect (-not (Send 'ui.preview', 'path=none.rml').ok) 'a document that is not there'
    $null = Send 'play.start', 'paused=1', 'build=0'
    for ($i = 0; $i -lt 50 -and -not (Send 'play.status').data.playing; $i++) { Start-Sleep -Milliseconds 100 }  # with a window it starts at the next frame
    Expect ((Send 'play.ui').ok -and (Send 'play.ui_click', 'id=start').error.reason -match 'no element') 'the running game has an interface (its folder is there)'
    $null = Send 'play.stop'

    # Play builds first, and starts the game with the level as it is here.
    $null = Send 'entity.add', 'name=only_here'
    Edit-File 'game.cpp' 'void OnCreateWorld() override {' "void OnStart() override {`n        if (GetScene().FindEntity(`"only_here`")) { std::ofstream(`"$($Folder.Replace('\', '/'))/played.txt`") << `"played`"; }`n    }`n    void OnCreateWorld() override {"
    Edit-File 'game.cpp' 'void OnTick(const poligon::TickInfo&) override {' "void OnTick(const poligon::TickInfo&) override {`n        Quit();"
    Edit-File 'game.cpp' '#include "poligon/core/input.h"' "#include <fstream>`n`n#include `"poligon/core/input.h`""
    Expect ((Send 'play.run').ok) 'the game is built and started'
    for ($i = 0; $i -lt 200 -and -not (Test-Path "$Folder\played.txt"); $i++) { Start-Sleep -Milliseconds 100 }
    Expect (Test-Path "$Folder\played.txt") 'it plays the level as it is in the editor'

    Expect ((Send 'level.save').ok -and (Send 'editor.quit').ok) 'saved and ended'
    Expect ($process.WaitForExit(20000) -and $process.ExitCode -eq 0) 'cleanly'
    Expect (-not (Test-Path "$Folder\.poligon_editor\modules") -or @(Get-ChildItem "$Folder\.poligon_editor\modules" -Directory).Count -eq 0) 'without a copy left'
} finally {
    if (-not $process.HasExited) { $process.Kill() }
    Remove-Item Env:\POLIGON_CODE_EDITOR
}
if ($failures -gt 0) { Write-Host "$failures check(s) failed"; Get-Content $log, "$log.err" -Tail 40; exit 1 }
Write-Host 'a game''s code is built and exchanged from the editor'
exit 0
