# The engine's version, as project() in CMakeLists.txt holds it (the one place that does).
# Usage:  . tools\engine_version.ps1; Get-EngineVersion
function Get-EngineVersion {
    $text = [IO.File]::ReadAllText((Join-Path (Split-Path -Parent $PSScriptRoot) 'CMakeLists.txt'))
    if ($text -notmatch 'project\(poligon VERSION ([0-9]+\.[0-9]+\.[0-9]+)') { throw 'no version in project() of CMakeLists.txt' }
    return $Matches[1]
}
