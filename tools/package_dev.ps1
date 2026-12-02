# Builds the poligon-dev package, with which a game is built without Poligon's source or vcpkg:
#   build\release_package\poligon-dev-VERSION-windows-x64.zip
# holding the headers, the engine's libraries in Debug, RelWithDebInfo and with AddressSanitizer,
# find_package(poligon), the tools (the shader tool with DXC's dxcompiler.dll, which signs shaders
# itself; Microsoft's dxil.dll is not used) and every library the engine links (deps\). Then the
# example game, with a material shader and a render pass of its own, is built from the
# package's folder in all three configurations, without vcpkg, and run.
# The version is project()'s in CMakeLists.txt. -Install puts the package into the folder of its version
# among the installed ones (poligon install: C:\Poligon\VERSION, or POLIGON_ENGINES\VERSION), never over
# another; docs/en/project.md, Engine versions.
# Usage:  powershell -ExecutionPolicy Bypass -File tools\package_dev.ps1 [-Install]
param(
    [switch]$Install
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

. (Join-Path $PSScriptRoot 'dev_env.ps1')
. (Join-Path $PSScriptRoot 'package_licenses.ps1')
. (Join-Path $PSScriptRoot 'engine_version.ps1')
$Version = Get-EngineVersion

function Invoke-Step([string]$title, [scriptblock]$command) {
    Write-Host "== $title"
    & $command
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAILED: $title (exit code $LASTEXITCODE)"
        exit 1
    }
}

# The installed libraries of vcpkg, less the shader compiler (its dxcompiler.dll is in tools\,
# next to the shader tool) and the .pdb files.
function Copy-Dependencies([string]$to) {
    $from = Join-Path $root 'vcpkg_installed\x64-windows'
    New-Item -ItemType Directory -Force $to | Out-Null
    foreach ($folder in 'include', 'lib', 'bin', 'share', 'debug\lib', 'debug\bin') {
        $target = Join-Path $to $folder
        New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
        Copy-Item (Join-Path $from $folder) $target -Recurse
    }
    Get-ChildItem $to -Recurse -File -Include '*.pdb', 'dxcompiler.*', 'dxil.*' | Remove-Item
    foreach ($folder in 'include\dxc', 'share\directx-dxc', 'share\vcpkg-cmake', 'share\vcpkg-cmake-config', 'share\vcpkg-cmake-get-vars') {
        $path = Join-Path $to $folder
        if (Test-Path $path) { Remove-Item -Recurse -Force $path }
    }
}

Push-Location $root
try {
    $out = Join-Path $root 'build\release_package'
    $name = "poligon-dev-$Version-windows-x64"
    $stage = Join-Path $out $name
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force $stage | Out-Null

    foreach ($preset in 'package-debug', 'package-release', 'package-asan') {
        Invoke-Step "$preset configure" { cmake --preset $preset }
        Invoke-Step "$preset build" { cmake --build --preset $preset }
        Invoke-Step "$preset install" { cmake --install "build\$preset" --prefix $stage }
    }

    Copy-Dependencies (Join-Path $stage 'deps')
    # The tools run from their own folder, on the release libraries.
    Copy-Item (Join-Path $stage 'deps\bin\*.dll') (Join-Path $stage 'tools')
    Copy-Item 'LICENSE', 'THIRD_PARTY_LICENSES.md' $stage
    Copy-LicenseTexts (Join-Path $stage 'licenses')
    Copy-Item 'vcpkg_installed\x64-windows\share\directx-dxc\copyright' (Join-Path $stage 'licenses\directx-dxc.txt')
    if (Test-Path (Join-Path $stage 'tools\dxil.dll')) { throw 'dxil.dll must not be in the package' }
    Copy-Item 'tools\package_dev\example_game' (Join-Path $stage 'example_game') -Recurse

    @"
Poligon $Version development package for Windows x64
====================================================

Builds a game on Poligon without its source and without vcpkg. Needs Visual Studio 2022 (or its
Build Tools) with the C++ x64 toolset, of this version or newer: run CMake from its environment.

In a game's CMakeLists.txt:

    find_package(poligon CONFIG REQUIRED)
    add_executable(my_game main.cpp)
    target_link_libraries(my_game PRIVATE poligon_runtime)   # poligon_engine for tools that cook
    poligon_copy_runtime(my_game)                            # the DLLs, next to the program

and configure with -DCMAKE_PREFIX_PATH=<this folder>:

    CMAKE_BUILD_TYPE=Debug           lib\debug
    CMAKE_BUILD_TYPE=RelWithDebInfo  lib\release (Release and MinSizeRel too)
    the latter + POLIGON_ASAN=ON     lib\asan, AddressSanitizer; the whole game is built with it

Installed (tools\poligon.exe install) it is C:\Poligon\$Version, where a game's project names it by
its line "engine $Version"; tools\poligon.exe new FOLDER makes such a game.

example_game\ is a complete game of this kind. The targets are those of add_subdirectory, so a
game switches by replacing that line with find_package.

- include\       the engine's headers; those of the libraries are in deps\include
- tools\         asset_cooker, impostor_baker, model_viewer, image_tool, terrain_tool,
                 image_compare, state_compare, poligon_shader_tool, editor, poligon (poligon new
                 FOLDER makes a game project; in CMake poligon_tool); in CMake they are programs
                 of those names
- deps\          every library the engine links, with SDL 3.4.18 as altered by us (not the
                 original: ports\sdl3 in the repository), used whatever else the game has
- licenses\      the license texts; LICENSE and THIRD_PARTY_LICENSES.md list what is what

A game's own shaders: tools\poligon_shader_tool.exe with poligon_add_material_shader and
poligon_add_render_pass_shader (cmake\PoligonShaders.cmake), the HLSL library in
include\poligon\shaders and the engine's entry files in shaders\internal. The shader tool has
DXC's dxcompiler.dll next to it (LLVM's license, licenses\directx-dxc.txt), which signs shaders
itself; -DPOLIGON_DXC_DIR=<a folder with dxcompiler.dll> uses another DXC (1.8.2505 or newer, or an
older one with its dxil.dll). Shaders are built with the game: a released game has no DXC.
Documentation: docs\en\building.md in the repository.
"@ | Out-File -Encoding utf8 (Join-Path $stage 'README.txt')

    # Built as a game would be: no toolchain file and no vcpkg in the environment; its shaders use
    # the package's DXC.
    $vcpkgRoot = $env:VCPKG_ROOT
    $env:VCPKG_ROOT = $null
    $checks = @(
        @{ Name = 'debug'; Type = 'Debug'; Asan = 'OFF'; Sanitized = 'no' },
        @{ Name = 'release'; Type = 'RelWithDebInfo'; Asan = 'OFF'; Sanitized = 'no' },
        @{ Name = 'release-type'; Type = 'Release'; Asan = 'OFF'; Sanitized = 'no' },
        @{ Name = 'asan'; Type = 'RelWithDebInfo'; Asan = 'ON'; Sanitized = 'yes' }
    )
    foreach ($check in $checks) {
        $build = Join-Path $root "build\package_dev_check\$($check.Name)"
        if (Test-Path $build) { Remove-Item -Recurse -Force $build }
        Invoke-Step "example game configure ($($check.Name))" {
            cmake -S (Join-Path $stage 'example_game') -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$($check.Type)" `
                "-DPOLIGON_ASAN=$($check.Asan)" "-DCMAKE_PREFIX_PATH=$stage"
        }
        Invoke-Step "example game build ($($check.Name))" { cmake --build $build }
        Invoke-Step "example game run ($($check.Name))" {
            $output = & (Join-Path $build 'bin\example_game.exe') (Join-Path $build 'again.png') (Join-Path $build 'bin\shaders')
            $code = $LASTEXITCODE
            $output
            if ($code -eq 0 -and $output -notcontains "sanitized: $($check.Sanitized)") {
                Write-Host "expected sanitized: $($check.Sanitized)"
                $code = 1
            }
            $global:LASTEXITCODE = $code
        }
        Invoke-Step "example tool run ($($check.Name))" { & (Join-Path $build 'bin\example_tool.exe') }
    }
    $env:VCPKG_ROOT = $vcpkgRoot

    Invoke-Step 'version' {
        $said = & (Join-Path $stage 'tools\poligon.exe') --version
        if ("$said" -notmatch [regex]::Escape($Version)) { Write-Host "poligon --version says: $said"; $global:LASTEXITCODE = 1 }
    }
    $zip = Join-Path $out "$name.zip"
    if (Test-Path $zip) { Remove-Item -Force $zip }
    Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal
    '{0}: {1:N1} MB' -f $zip, ((Get-Item $zip).Length / 1MB)
    if ($Install) {
        Invoke-Step 'install' { & (Join-Path $stage 'tools\poligon.exe') install }
    }
}
finally {
    Pop-Location
}
