# Building and checking

## One command

```
powershell -ExecutionPolicy Bypass -File tools\check.ps1
```

Configures, builds and tests every preset, then prints the time of every step. Exit code 0 and a last line `CHECK PASSED` mean success. On the first failure the script prints the times, exits with code 1 and a line `FAILED: <step>`. This is the check that has to pass before every commit.

One preset: `tools\check.ps1 -Presets dev`.

## Quick check while working

```
powershell -ExecutionPolicy Bypass -File tools\check.ps1 -Quick
```

The dev preset only: the layer check, configure, build, and the tests of what `git diff` against `HEAD` (and new files) can touch. No `asan`, no `analyze`. It ends with `CHECK QUICK PASSED` and a reminder of the full check, never with `CHECK PASSED`.

| Changed | Tests run |
|---|---|
| `engine/src/<area>/` | that area, the areas that may use it (the table under Engine layout) and the toy game: `render` also runs `assets`, `world`, `debug`, `game`; `core` runs everything |
| a shader in `engine/src/render/shaders/<group>/` | as `render` |
| `engine/include/`, `engine/src/render/shaders/common/` | all dev tests |
| `tests/<area>/`, `examples/<area>/` | that area |
| `game/` | `game` |
| `docs/`, `*.md` | none |
| anything else (`cmake/`, `tools/`, `tests/test_support.h`, presets...) | all dev tests |

By hand: `-Area render,physics` runs what a change in those areas would (`-Area all` every dev test; areas are `core`, `ecs`, `render`, `animation`, `physics`, `audio`, `assets`, `world`, `debug`, `scene`, `editor`, `game`), `-Filter sky_` the tests whose names match (`ctest -R`). The area tables come from `tools/engine_areas.ps1`, which `check_layers.ps1` reads too. Tests carry their area as a CTest label: `ctest --preset dev -L render`. A test made with `poligon_add_render_test` also carries `render` wherever it lives.

## Tests in parallel

The `dev` and `asan` test presets run 6 tests at a time and stop a test after 900 s (`"execution": { "jobs": 6, "timeout": 900 }` in `CMakePresets.json`; a hung test is a failure, not a check that never ends: `model_loading_test_d3d12` under ASan once hung for 12 hours, cause unknown). Measured on the GTX 980 machine (6 cores, 12 logical processors, 16 GB), with the desktop on the same card, which holds about 1 GB of it:

| Jobs | dev | asan | Card's peak |
|---|---|---|---|
| 1 | 454 s | 743 s | |
| 4 | 99 s | 182 s | 2.2 GB |
| 6 | 84 s | 149 s | 2.3 GB |
| 8 | 77 s | not measured | 2.2 GB |

The limit is the card's memory, not the processor. When the 4 GB fill up, Windows moves the card's memory out and back, a test of 3 s takes 200 s, and at 12 jobs the computer stopped answering and had to be reset. A test takes 130 to 350 MB of the card, so 6 together leave a margin for the desktop. Do not raise the number without watching `nvidia-smi` during a run.

What keeps tests from getting in each other's way:

- `frame_memory_test_*`: `RUN_SERIAL`. A run takes 1.1 GB of the card.
- Files: every test writes its own. A render test puts the backend in its file names, as both of its runs may be at work at once (`sky_brightness_<name>_d3d12.png`, the folder `assets_test_vulkan`).
- Sequences that read another test's files are tied with `FIXTURES_SETUP` and `FIXTURES_REQUIRED`: the toy's replays and frames, `model_test` and `model_viewer_draws_*`, `far_from_origin_*`. CTest then also runs the setup when a filter selects only the reader.
- Timing: no test has an upper bound on time (`game_loop_test` checks only that real time cannot run faster than the clock), and `frame_memory_test` measures its own process.

A new test that must not overlap another: a shared file or folder gets `RESOURCE_LOCK <name>` on all the tests that use it, a test that needs a whole resource of the machine (most of the card, an exact measurement) `RUN_SERIAL`, and a test that reads what another wrote `FIXTURES_REQUIRED`. Do not fix a test that fails now and then by repeating it or widening its limit: find what it shares.

## Keeping tests cheap

- Look at the time of a new test (`Test time` in ctest's output). More than about 5 s in the Debug build needs a reason.
- Reuse one `Renderer` where the test does not need a fresh one: creating it costs 0.2 s in Debug.
- What is made once per process costs its seconds only once: the cloud noise (3.7 s in Debug) and each set of atmosphere tables (3.7 s), so a new air setting in a test is worth counting.
- Pictures as small as the check allows: 256 x 256 is enough for nearly every pixel test, and it keeps the test under 350 MB of the card.
- Find where the time goes before cutting anything: measure, do not guess.

## Presets (CMakePresets.json)

| Preset | What it is | Tests |
|---|---|---|
| `dev` | Debug, for everyday work | yes |
| `asan` | RelWithDebInfo with AddressSanitizer | yes, plus the canary |
| `analyze` | Debug with MSVC static analysis (`/analyze`) | no, compile only |
| `release` | RelWithDebInfo, nothing added | no; not part of `check.ps1` |
| `package-debug`, `package-release`, `package-asan` | what `tools\package_dev.ps1` builds: the engine's libraries with debug information inside them, and in `package-release` the tools | no; not part of `check.ps1` |

Use `release` to measure speed and to look at heavy scenes: `cmake --preset release`, then `cmake --build --preset release`. The Debug build draws the forest scene about three times slower and loads it four times slower.

Output goes to `build/<preset>/`; all programs and DLLs to `build/<preset>/bin/`, files produced by tests (frame dumps) to `build/<preset>/test_output/`.

## Common rules

- Every target of ours (engine, game, examples, tests) links `poligon_build_options`: `/W4 /WX /permissive- /utf-8`. A warning stops the build. Third-party dependencies do not link it.
- AddressSanitizer is enabled globally for everything our CMake builds. Libraries from vcpkg are built separately and are not instrumented. The sanitizer's runtime DLL is copied next to the programs.
- The test `asan_canary_detects_overflow` writes past a buffer on purpose and passes only when the sanitizer reports it. If it starts failing, the `asan` build no longer protects anything.

## Build options

| Option | Builds |
|---|---|
| `POLIGON_BUILD_TESTS` | `tests/` (and registers them with CTest) |
| `POLIGON_BUILD_EXAMPLES` | `examples/` (each one is also a CTest test) |
| `POLIGON_BUILD_TOOLS` | `model_viewer`, `forest_scene`, `asset_cooker`, `terrain_tool`, `impostor_baker`, `image_tool`, `editor`, `poligon` (`project_tool`), `game_host` |
| `POLIGON_BUILD_TOY` | the toy game and its checks |

All four are on when Poligon is the project being built (`PROJECT_IS_TOP_LEVEL`) and off when a game adds the repository with `add_subdirectory`: then only the engine's libraries are built and nothing of Poligon's lands in the game's CTest. `image_compare` and `state_compare` are built whenever the tests, the tools or the toy are. The engine finds its own `cmake/` folder from `engine/CMakeLists.txt` (`POLIGON_CMAKE_DIR`), so it does not depend on which project is the top one.

## Environment

`tools\dev_env.ps1` finds Visual Studio 2022 (or Build Tools) through `vswhere` and loads the x64 environment into the current process. That is where `cl`, `cmake` and `ninja` come from; nothing is added to the system PATH. For manual work in a terminal: `. tools\dev_env.ps1`, then the usual `cmake --preset dev` and so on.

## Dependencies (vcpkg)

- We use the vcpkg copy bundled with Visual Studio; `dev_env.ps1` points `VCPKG_ROOT` at it for the process.
- The dependency list is in `vcpkg.json`. The `builtin-baseline` field pins the package catalog to one commit, so versions are repeatable.
- Installed libraries land in `vcpkg_installed/` in the project (shared by all presets). vcpkg keeps downloaded sources and built packages in its cache in the user profile.
- Before adding a dependency: look for it (library-first rule), check its license at the source and get the author's approval.
- `imgui` 1.92.9 with the features `docking-experimental`, `sdl3-binding` and `sdlgpu3-binding` (MIT; pulls in nothing but SDL3): the debug windows and the editor's. The docking branch (tag `v1.92.9b-docking`, the same release, MIT, approved on 2026-11-30) adds docked windows; only the editor turns them on.
- `imguizmo` 1.10 (MIT, Cedric Guillemet; depends on Dear ImGui only, a static library): the level editor's handles ([editor.md](editor.md)), approved on 2026-11-17. Linked by `poligon_editor` only, which is tool side.
- `recastnavigation` 1.6.0 (zlib, Mikko Mononen; depends on nothing but the C++ standard library; a static library): navigation meshes (`poligon/world/navigation.h`), approved on 2026-11-30, license read at the source the same day. Only Recast and Detour are linked, by `poligon_world`; their types stay in `navigation.cpp`.
- `rmlui` 6.3 (MIT; brings itlib 1.12.2 and robin-hood-hashing 3.11.5, both MIT) with `freetype` 2.14.3 without features (the FreeType License, chosen over its GPLv2, which asks for credit in the documentation; built without brotli, bzip2, libpng and zlib; inside it a gzip module under zlib and BDF and PCF drivers under an X11-style license): a game's user interface ([ui.md](ui.md)), approved on 2026-12-02, licenses read in the installed packages. `poligon_ui` links `RmlUi::RmlUi`; `RmlUi::Debugger`, with its font Courier Prime under the SIL Open Font License (allowed for fonts on 2026-12-02), is linked by the editor alone.
- `ozz-animation` 0.17.0 (MIT; depends on nothing but the C++ standard library): skeletal animation. It is not in the vcpkg catalog, so the repository carries its own small port in `ports/ozz-animation` (registered in `vcpkg-configuration.json`), pinned to the release by version and checksum. Only the libraries are built, as DLLs (as static libraries they cannot be linked into the AddressSanitizer build): no tools, importers or samples.
- `joltphysics` 5.6.0 (MIT; depends on nothing but the C++ standard library): physics. Built from our own overlay port in `ports/joltphysics`, as ozz is from `ports/ozz-animation`: a copy of the vcpkg catalog's port of the same release with `DOUBLE_PRECISION=ON` (world positions in double, see physics.md); Jolt's code is not changed.
- `assimp` (BSD-3; brings kubazip, pugixml and rapidjson under MIT, poly2tri under BSD-3, minizip and zlib under zlib, polyclipping and utfcpp under Boost; vcpkg also lists ISC for a bundled part).
- `glm` (MIT or "Happy Bunny"; we use it under MIT).
- `flecs` (MIT; contains pieces under BSD-2, MIT and one in the public domain).
- `sdl3` 3.4.18 (zlib, with parts under MIT, Apache 2.0 and BSD-3) with the `vulkan` feature: an altered version, not the original SDL, built from our overlay port in `ports/sdl3`: a copy of the vcpkg catalog's port of the same release plus `d3d12-descriptor-heaps.patch` (a fix to the Direct3D 12 backend, issue https://github.com/libsdl-org/SDL/issues/16369) and `d3d12-sampler-tables.patch` (fewer samplers written); each patch's header says what it changes, and [rendering.md](rendering.md) why. The zlib license asks that an altered version be plainly marked: the patch's header, `THIRD_PARTY_LICENSES.md`, this line, and `SDL_GetRevision()`, which returns `vcpkg-poligon-N`. A game that lists `../poligon/ports` in its `vcpkg-configuration.json` gets the same library, and `tools\package.ps1` packs it, as it copies the DLLs from `build\release\bin`.
- `stb` (MIT or public domain), `directx-dxc` as a build tool (NCSA; nothing from it is linked or shipped with a game).

## A game outside the repository

A game in its own repository adds Poligon with `add_subdirectory`; then only the engine's libraries are built (see Build options) and the game links `poligon_runtime`.

```
my_game/
  CMakeLists.txt
  vcpkg.json
  vcpkg-configuration.json
  main.cpp
poligon/            (this repository, next to it: a clone or a git submodule)
```

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.28)
project(my_game LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Programs and the engine's DLLs in one folder, so that the game starts from there.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

set(POLIGON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../poligon" CACHE PATH "Poligon's repository")
add_subdirectory(${POLIGON_DIR} poligon)

enable_testing()
add_executable(my_game main.cpp)
target_link_libraries(my_game PRIVATE poligon_runtime)  # poligon_engine for tools that cook
add_test(NAME my_game_runs COMMAND my_game --headless --ticks 60)
```

`vcpkg-configuration.json` (Poligon's own ports: Jolt in double precision, ozz-animation):

```json
{
  "overlay-ports": [
    "../poligon/ports"
  ]
}
```

`vcpkg.json`: Poligon's `vcpkg.json` with another name, the same `builtin-baseline` and the same dependencies, and the game's own added below them:

```json
{
  "name": "my-game",
  "version": "1.0.0",
  "builtin-baseline": "e456309491fd875487bf02b8a0dca76c1b1b00cc",
  "dependencies": [
    {
      "name": "sdl3",
      "features": [
        "vulkan"
      ]
    },
    "stb",
    "flecs",
    "glm",
    "assimp",
    "ozz-animation",
    "joltphysics",
    "recastnavigation",
    {
      "name": "imgui",
      "features": [
        "docking-experimental",
        "sdl3-binding",
        "sdlgpu3-binding"
      ]
    },
    {
      "name": "directx-dxc",
      "host": true
    }
  ]
}
```

Configure with vcpkg's toolchain, as Poligon's presets do (`CMAKE_TOOLCHAIN_FILE` = `%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake`, `VCPKG_TARGET_TRIPLET=x64-windows`), from the environment of `tools\dev_env.ps1`. A `CMakePresets.json` like Poligon's saves typing.

- When Poligon's `vcpkg.json` changes (a new library, another baseline), the game's must change the same way. The game builds the engine from source, under a minute in Debug on the GTX 980 machine (12 logical processors). The development package below needs neither.
- The engine's shaders are compiled with DXC as part of its build, so the game needs `directx-dxc` like Poligon (a build tool only).
- The game's own command line options: `ParseCommandLine` with a list of them ([game_loop.md](game_loop.md)).

- Easiest: `poligon new FOLDER` makes such a game with everything in it, built against this repository's `build/dev` (a package by itself) or a poligon-dev package: [project.md](project.md).

## Development package (poligon-dev)

`tools\package_dev.ps1 [-Install]` makes `build\release_package\poligon-dev-VERSION-windows-x64.zip` (300 MB, 1.4 GB unpacked; measured for 0.2.0), VERSION being `project()`'s in `CMakeLists.txt`, the one place that holds the engine's version (also in `poligon-version.txt` of the package and of every build folder). `-Install` then puts it into `C:\Poligon\VERSION` (`poligon install`; never over a folder that is there): versions side by side and a game moved between them are in [project.md](project.md), Engine versions. With it a game is built without Poligon's source and without vcpkg, on Visual Studio 2022 alone:

```cmake
find_package(poligon CONFIG REQUIRED)
add_executable(my_game main.cpp)
target_link_libraries(my_game PRIVATE poligon_runtime)   # poligon_engine for tools that cook
poligon_copy_runtime(my_game)                            # the DLLs, next to the program
```

configured with `-DCMAKE_PREFIX_PATH=<the unpacked folder>`, and no toolchain file. `find_package` takes any version from the one asked for up (`AnyNewerVersion`): which version a game is on is said by its project file's line `engine`, not here. The targets have the same names as with `add_subdirectory`, so a game switches by replacing that one line and adding `poligon_copy_runtime`. `example_game\` in the package is a complete one (`tools\package_dev\example_game`).

| The game's build | Libraries |
|---|---|
| `Debug` | `lib\debug` |
| `RelWithDebInfo`, `Release`, `MinSizeRel` | `lib\release` |
| `RelWithDebInfo` with `-DPOLIGON_ASAN=ON` | `lib\asan`; `find_package` turns on `/fsanitize=address` for the game's folder, as sanitized and plain code must not be mixed; Debug is refused |

- `deps\` holds every library the engine links, with our altered SDL, without `.pdb` files and without the shader compiler. `find_package` uses only these, whatever else the game has, as the engine was built against them. A game that also uses vcpkg for libraries of its own keeps its manifest for those.
- `tools\`: `asset_cooker`, `impostor_baker`, `model_viewer`, `image_tool`, `terrain_tool`, `image_compare`, `state_compare`, `editor`, `poligon` (new game projects; the CMake program is `poligon_tool`), release builds with their DLLs. In CMake they are programs of those names, so `$<TARGET_FILE:asset_cooker>` works as with `add_subdirectory`.
- The libraries carry their debug information inside (`/Z7`, the `package-*` presets): `poligon_build_options` links with `/WX`, and a static library with a separate `.pdb` would stop a game's link with a missing-file warning.
- AddressSanitizer's runtime DLL is not in the package: `poligon_copy_runtime` takes it from the compiler in use, from the Visual Studio environment.
- A game's own shaders ([shaders.md](shaders.md)): the package has `tools\poligon_shader_tool.exe`, the HLSL library (`include\poligon\shaders`), the engine's entry files (`shaders\internal`) and `poligon_add_material_shader` and `poligon_add_render_pass_shader`, and DXC's `dxcompiler.dll` next to the tool, which signs shaders itself (no `dxil.dll`; decision 8 of shaders.md). `-DPOLIGON_DXC_DIR=<a folder with dxcompiler.dll>` uses another DXC.
- Limits: MSVC x64 only, of the version that built the package or newer. The tools are not in Debug or AddressSanitizer builds.
- Checked by the script: `example_game` is built from the package's folder with no vcpkg, in `Debug`, `RelWithDebInfo`, `Release` and with `POLIGON_ASAN`, and run (renderer, flecs, physics, a material shader and a render pass built by the package's shader tool, a tool on `poligon_engine`, the package's `image_compare`). `check.ps1` does not build the package: run the script after changing the targets, `cmake/PoligonInstall.cmake` or a dependency.

## Release packages

`tools\package.ps1` builds the `release` preset and packs
`build\release_package\poligon-VERSION-windows-x64.zip`: `forest_scene`, `toy`, `model_viewer`,
`asset_cooker`, every example, the DLLs from `build\release\bin`, `forest_scene`'s `assets.txt`
and `forest.level`, `LICENSE`, `THIRD_PARTY_LICENSES.md`, the license texts of the libraries
(`licenses\`, from vcpkg's `copyright` files and from the headers of the shaders with code of
others) and a `README.txt`. No tests and no `.pdb` files (crash reports from a released copy
then show addresses without function names).

- `dxcompiler.dll` is not needed: the shaders are compiled at build time and embedded
  (`dumpbin /dependents` over every program and DLL of 0.1.0 lists no DXC).
- The C++ runtime is linked dynamically (`/MD`, as vcpkg's `x64-windows` triplet builds every
  library): the programs need `msvcp140.dll`, `vcruntime140.dll` and `vcruntime140_1.dll` from
  the Microsoft Visual C++ Redistributable, which `README.txt` names with its download link.
  Linking it statically would need every library rebuilt with a static triplet and our DLL ports
  (Jolt, ozz-animation) changed, and each DLL would carry its own copy of the runtime; the
  redistributable is on most Windows computers already.

`tools\package_assets.ps1 [-Version X.Y.Z] [-Exclude NAMES] [-Zip]` (the engine's version when left out) makes the asset archive
(see [assets.md](assets.md)).

## Engine layout

The engine is a set of static libraries, one per area. Each area has its public headers in `engine/include/poligon/<area>/` (included as `poligon/<area>/<name>.h`), its sources in `engine/src/<area>/`, with one folder per module where the area has several, and its own `CMakeLists.txt` there.

| Library | Area | Modules (folders under `engine/src/<area>/`) | May use |
|---|---|---|---|
| `poligon_core` | `core` | `app` (game loop, clock, command line, version), `platform` (events, errors, crash reports), `input`, `image` (pictures, block compression) | nothing of ours |
| `poligon_ecs` | `ecs` | flecs setup, state dump and hash | core |
| `poligon_render` | `render` | `renderer` (public API and frame, render targets, pipelines, drawing; state in `renderer_internal.h`), `resources` (meshes, textures, terrain, impostors, uploads, cloud noise; per feature a private state header and its file: `overlay_state.h` with `overlay.cpp` and `fonts.cpp`, `decal_state.h` with `decals.cpp`, `particle_state.h` with `particles.cpp`; `dynamic_buffer.cpp` for buffers refilled every frame), `passes` (one file per pass of a frame, among them `decal_pass.cpp`, `particle_pass.cpp`, `overlay_pass.cpp`), `settings` (presets, render settings file), `shaders/<group>` | core |
| `poligon_animation` | `animation` | `runtime`: skeletons, players, archives | core |
| `poligon_animation_build` | `animation` | `build`: building sets from clips (tool side) | core, animation |
| `poligon_physics` | `physics` | bodies, characters, rays, bone shapes | core |
| `poligon_audio` | `audio` | sounds in the world on SDL3_mixer ([audio.md](audio.md)) | core |
| `poligon_assets` | `assets` | `runtime`: loading cooked assets by name, models on the card | core, render, animation |
| `poligon_assets_cook` | `assets` | `cook`: model files (Assimp), asset list, cooking, packing (tool side) | core, render, animation, assets |
| `poligon_world` | `world` | `terrain` (with sky occlusion, the land's maps and the rules on them in `terrain_maps.cpp`), `vegetation` (with plant rules, plants made by code, trampling), `water`, `level` (levels and `LevelLand`), `streaming`, `navigation`, `particles` (the emitter), `footprints` | core, render, animation, assets, physics |
| `poligon_world_build` | `world` | `build`: the sources of land (the general import in `land_import.cpp`, the terrain generator in `build/generator`: one file per stage, large scale, fine scale and maps), land cut from whole maps and cooking a level's world (tool side) | core, render, animation, assets, physics, world |
| `poligon_debug` | `debug` | debug windows, free camera | core, render, ecs |
| `poligon_ui` | `ui` | a game's HUD and menus on RmlUi ([ui.md](ui.md)) | core, render |
| `poligon_editor` | `editor` | the level editor: `EditorDocument` and its windows ([editor.md](editor.md)); tool side | every area above and scene |
| `poligon_scene` | `scene` | entities drawn and simulated by the scene's systems, levels and prefabs as text, `Application` ([scene.md](scene.md)); not in `poligon_runtime` | every area above |
| `poligon_dev` | `engine/dev` | all of the above as one DLL, for the editor and games' modules in development ([project.md](project.md)); a released game does not use it | every area |

- The tool side (`poligon_animation_build`, `poligon_assets_cook`, `poligon_world_build`, headers `animation_build.h`, `model_import.h`, `cooking.h`, `land_import.h`) is what a released game can leave out: it loads cooked assets only. `poligon_runtime` links the game-side libraries and the toy game uses it, so every check proves they link without Assimp or ozz's offline part. `poligon_engine` links everything, for tools, tests and examples.
- `tools/check_layers.ps1` also fails when a game-side library includes a tool-side header.
- The "may use" column is kept in `tools/engine_areas.ps1` and checked on every run of `tools/check.ps1` by `tools/check_layers.ps1`, which reads every include (all headers share one include folder, so a wrong include would still compile). The renderer, for example, knows nothing of the world: trampled ground and sky occlusion reach it as a `GroundMap` through the `GroundMapSource` interface.
- Shaders are grouped by what they draw: `mesh`, `terrain`, `vegetation` (impostors), `sky` (sky and clouds), `water`, `post` (full-screen passes); `shaders/common` holds the files several shaders include.

## Adding things

- Engine code: a file in the area's folder (`engine/src/<area>/<module>/`), listed in that area's `CMakeLists.txt`; a public header in `engine/include/poligon/<area>/`. A new area needs a line in `engine/CMakeLists.txt` and in `tools/engine_areas.ps1`.

- Test: read Tests in parallel and Keeping tests cheap above first. A file `tests/<area>/<name>.cpp` (the engine area it tests) using `test::Expect(condition, "description")` from `tests/test_support.h` and ending `main` with `return test::ExitCode();`, plus an entry in `tests/<area>/CMakeLists.txt`: `poligon_add_test(<name>)`, or `poligon_add_render_test(<name>)` for a test that renders (it then runs once per backend with the debug layer on, and gets the backend as its first argument).
- Example: `examples/<area>/<name>/main.cpp` and an entry `poligon_add_example(<name>)` in `examples/<area>/CMakeLists.txt`. Every example is also a test; arguments after the name are passed when it runs.
