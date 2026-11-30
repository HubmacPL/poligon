# Refuses a button of the editor without a command (docs/en/editor.md, Commands). Buttons, menu and list
# entries and key presses go through command_ui.cpp, which stops the program at a name without a
# command. A plain one of Dear ImGui says on its line which command it runs ("// command: NAME, NAME ...",
# which must exist, or "// command: the one ...") or that it only changes what is shown ("// view: ...").
# Usage: buttons_have_commands.ps1 -Sources engine\src\editor
param([string]$Sources)
$failures = 0
$files = Get-ChildItem -Path $Sources -Filter *.cpp
$registered = @()
foreach ($file in $files) {
    foreach ($match in [regex]::Matches([IO.File]::ReadAllText($file.FullName), '\.Add\(\s*\{\s*"([a-z_]+\.?[a-z_]*)"')) { $registered += $match.Groups[1].Value }
}
if ($registered.Count -lt 60) { Write-Host "FAIL: only $($registered.Count) commands found in the sources"; $failures++ }
$plain = 'ImGui::(Button|SmallButton|MenuItem|Selectable|ArrowButton|ImageButton|InvisibleButton|Checkbox|RadioButton|IsKeyPressed|IsKeyChordPressed)\('
foreach ($file in $files | Where-Object { $_.Name -ne 'command_ui.cpp' -and $_.Name -ne 'editor_camera.cpp' }) {
    $number = 0
    foreach ($line in [IO.File]::ReadAllLines($file.FullName)) {
        $number++
        if ($line -notmatch $plain) { continue }
        if ($line -match '// view: \S') { continue }
        if ($line -match '// command: the one') { continue }
        if ($line -match '// command: ([a-z_., ]+)') {
            $names = @($Matches[1].Split(',') | ForEach-Object { $_.Trim() } | Where-Object { $_ })
            foreach ($name in $names) {
                if ($registered -notcontains $name) { Write-Host "FAIL: $($file.Name):$number names a command that is not there: $name"; $failures++ }
            }
            continue
        }
        Write-Host "FAIL: $($file.Name):$number has a button or key without a command: $($line.Trim())"
        $failures++
    }
    # And what goes through CommandUi must be there too, also where no test clicks.
    foreach ($match in [regex]::Matches([IO.File]::ReadAllText($file.FullName), 'ui_\.(?:Run|Button|SmallButton|MenuItem|Selectable)\(\s*"([a-z_]+\.?[a-z_]*)"')) {
        if ($registered -notcontains $match.Groups[1].Value) { Write-Host "FAIL: $($file.Name) runs a command that is not there: $($match.Groups[1].Value)"; $failures++ }
    }
}
if ($failures -gt 0) { exit 1 }
Write-Host "every button has a command ($($registered.Count) commands)"
exit 0
