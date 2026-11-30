# The export list of poligon_dev.dll: the functions and data of namespace poligon (and of Dear ImGui and
# ImGuizmo) in the given objects. Everything else (std, glm and flecs templates) stays out: each module
# has its own copies, and a DLL can export at most 65535 names.
param([string]$Cmake, [string]$Objects, [string]$ImGui, [string]$ImGuizmo, [string]$Work, [string]$Output)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Work | Out-Null
$list = New-Object System.Collections.ArrayList
Get-Content $Objects | Where-Object { $_ } | ForEach-Object { [void]$list.Add($_) }
foreach ($library in @($ImGui, $ImGuizmo)) {
    $name = [IO.Path]::GetFileNameWithoutExtension($library)
    # Taken out of the library once, and again when it changes.
    $stamp = Join-Path $Work "$name.stamp"
    $now = "$library $((Get-Item $library).LastWriteTimeUtc.Ticks)"
    if (-not (Test-Path $stamp) -or (Get-Content $stamp -Raw).Trim() -ne $now) {
        Get-ChildItem $Work -Filter "$name`_*.obj" | Remove-Item
        $i = 0
        # Not the parts with std containers (imgui_stdlib, ImGuizmo's extra editors): vcpkg builds them
        # without AddressSanitizer, and they do not link into a sanitized DLL.
        foreach ($member in ((& lib /nologo /list $library) -match '[\\/](imgui(_draw|_tables|_widgets|_demo)?|imgui_impl_[a-z0-9]+|ImGuizmo)\.cpp\.obj$')) {
            & lib /nologo "/extract:$member" "/out:$(Join-Path $Work "$name`_$i.obj")" $library | Out-Null
            if ($LASTEXITCODE -ne 0) { exit 1 }
            $i++
        }
        if ($i -eq 0) { Write-Host "make_def.ps1: nothing found in $library"; exit 1 }
        [IO.File]::WriteAllText($stamp, $now)
    }
    Get-ChildItem $Work -Filter "$name`_*.obj" | ForEach-Object { [void]$list.Add($_.FullName) }
}
$all = Join-Path $Work 'objects.txt'
[IO.File]::WriteAllLines($all, [string[]]$list)
$full = Join-Path $Work 'all.def'
& $Cmake -E __create_def $full $all
if ($LASTEXITCODE -ne 0) { exit 1 }
# A name whose scope is poligon (not a std template with a poligon argument), Dear ImGui's and ImGuizmo's.
# The code after ?? (a constructor, an operator, a vtable) is a digit or a letter, or _ and one more.
$pattern = New-Object Text.RegularExpressions.Regex ('^\s+(?:' +
    '(?:\?|\?\?_?[0-9A-Z])[A-Za-z_0-9]*@?(?:[A-Za-z_0-9]+@)*poligon@@' +
    '|\?[A-Za-z_0-9]+@(?:ImGui|ImGuizmo|IMGUIZMO_NAMESPACE)@@' +
    '|(?:\?|\?\?_?[0-9A-Z])(?:[A-Za-z_0-9]+@)?Im[A-Z][A-Za-z_0-9]*@@)')
$kept = New-Object System.Collections.Generic.List[string]
$kept.Add('EXPORTS')
foreach ($line in [IO.File]::ReadAllLines($full)) {
    if ($pattern.IsMatch($line)) { $kept.Add($line) }
}
if ($kept.Count -gt 60000) { Write-Host "make_def.ps1: $($kept.Count) exports, 65535 at most"; exit 1 }
[IO.File]::WriteAllLines($Output, $kept)
