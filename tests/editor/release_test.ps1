# A game's release made from its project by "poligon release" and by the editor's command: what is in it, that
# it plays the same somewhere else with the project gone, the program's version and icon, errors with their
# file and line, and that a release that fails leaves the one before as it was.
# Usage: release_test.ps1 -Bin build\dev\bin -Folder FOLDER -LandLevel FILE
param([string]$Bin, [string]$Folder, [string]$LandLevel)
$ErrorActionPreference = 'Stop'
$failures = 0
function Expect([bool]$good, [string]$what) {
    if (-not $good) { Write-Host "FAIL: $what"; $script:failures++ }
}
$tool = Join-Path $Bin 'poligon.exe'
$game = Join-Path $Folder 'my hunt'  # a space in the path
$away = Join-Path $Folder 'away'
if (Test-Path $Folder) { Remove-Item -Recurse -Force $Folder }
& $tool new $game hunt | Out-Null
Expect ($LASTEXITCODE -eq 0) 'a project is made'
$project = "$game\hunt.poligon"

# A model, a shader, a material, a second level with land, an icon, credits.
[IO.File]::WriteAllText("$game\assets\box.obj", "v -1 0 -1`nv 1 0 -1`nv 0 2 0`nv 0 0 1`nf 1 3 2`nf 2 3 4`nf 4 3 1`nf 1 2 4`n")
[IO.File]::WriteAllText("$game\assets\assets.txt", "poligon-assets 1`n`nmodel props/box`nsource box.obj`n")
$null = New-Item -ItemType Directory -Force "$game\shaders", "$game\release_files\credits", "$game\cooked\props"
[IO.File]::WriteAllText("$game\release_files\credits\credits.txt", "made by a test`n")
[IO.File]::WriteAllText("$game\cooked\props\stale.pmodel", 'not in the list any more')
# Without plants, which are slow in a Debug build.
$level = [IO.File]::ReadAllText($LandLevel)
[IO.File]::WriteAllText("$game\levels\land.level", $level.Substring(0, $level.IndexOf("plant procedural")) + $level.Substring($level.IndexOf("entity crate")))
Copy-Item "$game\levels\start.level" "$game\levels\start.play.level"
[IO.File]::AppendAllText("$game\levels\start.level", "entity box`n    Transform.position 3 0 -4`n    ModelRenderer.model props/box`nend`n")
Add-Type -AssemblyName System.Drawing
$bitmap = New-Object Drawing.Bitmap 100, 100
for ($i = 0; $i -lt 100; $i++) { for ($k = 0; $k -lt 100; $k++) { $bitmap.SetPixel($i, $k, [Drawing.Color]::FromArgb(255, 200, 30, 30)) } }
$bitmap.Save("$Folder\icon.png")
$bitmap.Dispose()

# What the tool prints: a line of JSON among what it says.
function Release([string[]]$words) {
    $ErrorActionPreference = 'Continue'
    $script:said = & $tool release $project --preset dev --json --ticks 60 @words 2>&1 | ForEach-Object { "$_" }
    $script:code = $LASTEXITCODE
    return ($script:said | Where-Object { $_ -clike 'RELEASE *' }).Substring(8) | ConvertFrom-Json
}

# The project's settings and a shader by the editor's commands, then the release.
$log = Join-Path $Folder 'editor.log'
$env:POLIGON_CODE_EDITOR = 'cmd.exe /d /s /c "rem"'
$process = Start-Process -FilePath (Join-Path $Bin 'editor.exe') -ArgumentList "`"$project`"", '--headless', '--serve' -PassThru -WindowStyle Hidden -RedirectStandardOutput $log -RedirectStandardError "$log.err"
$null = $process.Handle
try {
    for ($i = 0; $i -lt 1200 -and -not $process.HasExited; $i++) {
        if ([IO.Directory]::GetFiles('\\.\pipe\') -contains "\\.\pipe\poligon-editor-$($process.Id)") { break }
        Start-Sleep -Milliseconds 100
    }
    function Send([string[]]$words) {
        return & $tool editor-command --pid $process.Id --json @words | ConvertFrom-Json
    }
    Expect ((Send 'project.set', 'setting=title', 'value=The \"Great\" Hunt').ok -and (Send 'project.set', 'setting=version', 'value=1.2.3').ok) 'a title and a version'
    Expect ((Send 'project.set', 'setting=company', 'value=Test').ok -and (Get-Content $project) -contains 'company Test') 'are written into the project'
    Expect (-not (Send 'project.set', 'setting=version', 'value=one').ok -and (Get-Content $project) -contains 'version 1.2.3') 'a wrong version changes nothing'
    Expect ((Send 'project.set', 'setting=icon', 'value=none.ico').error.reason -match 'no file' -and (Send 'project.set', 'setting=start_level', 'value=levels/none.level').error.reason -match 'no file') 'nor a file that is not there'
    Expect ((Send 'project.icon', "picture=$Folder\icon.png").ok -and (Test-Path "$game\icon.ico") -and (Send 'project.get').data.icon -eq 'icon.ico') 'an icon is made of a picture'
    Expect ((Send 'shader.new', 'name=glow').ok) 'a shader is made'
    $null = Send 'entity.add', 'name=unsaved'
    Expect ((Send 'release.build').error.reason -match 'not saved') 'no release of a level that is not saved'
    $null = Send 'history.undo', 'steps=1'
    $null = Send 'level.save'
    Expect (-not (Send 'release.stop').ok -and (Send 'release.status').data.state -eq 'none') 'none is being made'
    Expect ((Send 'release.build', 'preset=dev', 'wait=0').message -eq 'making the release' -and (Send 'release.status').data.state -eq 'running') 'one is begun'
    Expect (-not (Send 'release.build').ok -and (Send 'release.stop').ok) 'one at a time; it is stopped'
    for ($i = 0; $i -lt 100 -and (Send 'release.status').data.state -eq 'running'; $i++) { Start-Sleep -Milliseconds 100 }
    Expect ((Send 'release.status').data.state -eq 'stopped') 'and says so'
    $made = Send 'release.build', 'preset=dev', 'zip=1'
    $report = $made.data.report
    Expect ($made.ok -and $report.ok -and $report.version -eq '1.2.3' -and $report.levels.Count -eq 2) "the editor makes the release: $($made.error.reason)"
    $null = Send 'editor.quit', 'discard=1'
    Expect ($process.WaitForExit(20000) -and $process.ExitCode -eq 0) 'the editor ends'
} finally {
    if (-not $process.HasExited) { $process.Kill() }
    Remove-Item Env:\POLIGON_CODE_EDITOR
}

$release = "$game\release\hunt-1.2.3-windows-x64"
Expect ($report.folder -eq $release -and (Test-Path "$release\hunt.exe")) 'it is where it should be'
foreach ($file in 'hunt.poligon', 'cooked.pak', 'levels\start.level', 'levels\land.level', 'prefabs\crate.prefab', 'land\editor_test.pworld', 'flecs.dll', 'README.txt',
         'credits\credits.txt', 'licenses\poligon.txt', 'licenses\THIRD_PARTY_LICENSES.md', 'licenses\sdl3.txt') {
    $there = Test-Path "$release\$file"
    if ($file -eq 'flecs.dll') { $there = @(Get-ChildItem $release -Filter 'flecs*.dll').Count -eq 1 }
    Expect $there "it holds $file"
}
foreach ($file in 'src', 'CMakeLists.txt', 'assets', 'cooked', 'poligon_dev.dll', 'hunt_module.dll', 'levels\start.play.level', 'icon.ico', 'shaders', '..\hunt-1.2.3-windows-x64.new', '..\hunt-1.2.3-windows-x64.cooked') {
    Expect (-not (Test-Path "$release\$file")) "it does not hold $file"
}
Expect (Test-Path "$release.pdb") 'the symbols are beside it'
$version = (Get-Item "$release\hunt.exe").VersionInfo
Expect ($version.ProductName -eq 'The "Great" Hunt' -and $version.ProductVersion -eq '1.2.3' -and $version.FileMinorPart -eq 2 -and $version.CompanyName -eq 'Test') "the program's version: $($version.ProductName) $($version.ProductVersion)"
$icon = [Drawing.Icon]::ExtractAssociatedIcon("$release\hunt.exe").ToBitmap()
$middle = $icon.GetPixel(16, 16)
Expect ($middle.R -gt 180 -and $middle.G -lt 60 -and $middle.B -lt 60) "its icon: $middle"
$bytes = [IO.File]::ReadAllBytes("$release\hunt.exe")
Expect ($bytes[[BitConverter]::ToInt32($bytes, 60) + 92] -eq 2) 'it opens no console'

# Played where its archive was unpacked, the project gone.
Expect ($report.configuration -ne 'Debug' -or @($report.warnings -match 'Debug').Count -eq 1) 'a Debug build is warned of'
Expect (Test-Path $report.archive) 'there is an archive'
$null = New-Item -ItemType Directory $away
& "$env:SystemRoot\System32\tar.exe" -x -f $report.archive -C $away
Move-Item $game "$Folder\gone"
try {
    $program = "$away\hunt-1.2.3-windows-x64\hunt.exe"
    foreach ($level in $report.levels) {
        $output = & $program --headless --ticks 120 --level "$away\hunt-1.2.3-windows-x64\$($level.name)" | Out-String
        Expect ($output.Contains("state_hash=$($level.state_hash)")) "$($level.name) plays the same elsewhere"
    }
    $output = & $program --headless --ticks 120 --dump-frame "$Folder\frame.png" | Out-String
    Expect ($output.Contains(($report.levels | Where-Object { $_.name -eq 'levels/start.level' }).state_hash) -and (Test-Path "$Folder\frame.png")) 'and begins with its first level'
} finally {
    Move-Item "$Folder\gone" $game
}
$pak = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$release\cooked.pak"))
Expect (-not $pak.Contains('not in the list any more')) 'what the asset list does not name is not in the archive'

# By the command line, a level fewer.
Remove-Item "$game\levels\land.level"
$again = Release
Expect ($code -eq 0 -and $again.ok -and @($again.levels).Count -eq 1 -and $again.folder -eq $release -and -not (Test-Path "$release\land")) "the command line makes it again: $($again.error)"
Expect (@($said -match 'where it was built').Count -eq 1) 'and says what it does'

# Errors: the release before stays as it was.
$before = Get-Item "$release\hunt.exe" | ForEach-Object LastWriteTimeUtc
$source = "$game\src\game.cpp"
$text = [IO.File]::ReadAllText($source)
[IO.File]::WriteAllText($source, $text + "`nint broken = not_there;`n")
$failed = Release
Expect ($code -eq 1 -and -not $failed.ok -and $failed.errors[0].code -eq 'C2065' -and $failed.errors[0].file -match 'game\.cpp$' -and $failed.errors[0].line -gt 10) 'an error of the compiler, with its place'
Expect (@($said -match 'game\.cpp\(\d+,\d+\): error C2065').Count -eq 1) 'also as text'
[IO.File]::WriteAllText($source, $text)
$shader = [IO.File]::ReadAllText("$game\shaders\glow.material.hlsl")
[IO.File]::WriteAllText("$game\shaders\glow.material.hlsl", $shader.Replace('texel.a *', 'nothing *'))
$failed = Release
Expect (-not $failed.ok -and $failed.errors[0].file -match 'glow' -and $failed.errors[0].line -gt 5) 'one of the shader compiler'
[IO.File]::WriteAllText("$game\shaders\glow.material.hlsl", $shader)
[IO.File]::WriteAllText("$game\assets\assets.txt", "poligon-assets 1`n`nmodel props/box`nsource none.obj`n")
Expect ((Release).error -match 'none\.obj') 'an asset whose file is not there'
[IO.File]::WriteAllText("$game\assets\assets.txt", "poligon-assets 1`n`nmodel props/box`nsource box.obj`n")
[IO.File]::WriteAllText("$game\levels\wrong.level", "poligon-level 1`n`nentity a`n    Nothing.value 1`nend`n")
$failed = Release
Expect (-not $failed.ok -and $failed.error -match 'wrong\.level' -and $failed.error -match 'Nothing') 'a level that does not read'
Remove-Item "$game\levels\wrong.level"
Expect ((Get-Item "$release\hunt.exe").LastWriteTimeUtc -eq $before -and -not (Test-Path "$release.new")) 'the release before is as it was'
$failed = Release '--folder', "$game\src"
Expect (-not $failed.ok -and $failed.error -match 'not a release' -and (Test-Path $source)) 'a folder that is no release is not taken'
$failed = Release '--folder', $Folder
Expect (-not $failed.ok -and $failed.error -match 'project itself') 'nor one that holds the project'

# A release that is being played stays whole.
$playing = Start-Process -FilePath "$release\hunt.exe" -ArgumentList '--headless', '--ticks', '100000000' -PassThru -WindowStyle Hidden -WorkingDirectory $release
try {
    $failed = Release '--no-test'
    Expect (-not $failed.ok -and $failed.error -match 'running' -and (Test-Path "$release\hunt.poligon")) 'a release that is being played is not replaced'
} finally {
    $playing.Kill()
    $playing.WaitForExit()
}
$ok = Release '--no-test'
Expect ($ok.ok -and @($ok.levels).Count -eq 0) "and can be once it ended: $($ok.error)"

if ($failures -gt 0) { Write-Host "$failures check(s) failed"; Get-Content $log, "$log.err" -Tail 30; exit 1 }
Write-Host 'a release is made, plays elsewhere, and fails without harm'
exit 0
