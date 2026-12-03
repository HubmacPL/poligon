# Game projects

A game's project is one text file, `NAME.poligon`, that says where everything of the game lies. The editor opens it and the game reads it, so neither needs paths on its command line. `poligon new` (or File, New project in the editor) makes a whole game; the editor builds it.

Headers: `poligon/scene/project.h` (the file), `poligon/scene/game_module.h` (the game's code as a module), `poligon/editor/project_template.h` (new projects, tool side), `poligon/editor/release.h` (releases, tool side), `poligon/editor/engine_versions.h` and `poligon/editor/upgrade.h` (versions of the engine, tool side). Programs: `tools/project_tool` (`poligon.exe`), `tools/game_host` (`poligon_game_host.exe`). CMake: `poligon_add_game`, `poligon_add_game_tests` (`cmake/PoligonGame.cmake`). Examples: `examples/scene/game_module`, `examples/editor/project`. Tests: `project_test`, `new_project_builds`, `project_release`, `editor_build_headless`, `editor_build_window`, `build_output_test`, `engine_upgrade`.

**State (2026-12-02): built**: the game's code as a DLL the editor builds, loads and exchanges while it runs, scripts, Play that builds, releases, versions of the engine side by side and a game moved between them, a game's own tests.

## A new game

```
poligon new C:\games\hunt
editor C:\games\hunt\hunt.poligon
```

The editor builds the game's code at its first start (some ten seconds) and opens its level. It needs Visual Studio 2022 or its Build Tools, which it finds by itself.

```
hunt/
  hunt.poligon              the project file
  CMakeLists.txt, src/      the game: game.cpp, scripts.cpp, scripts/*, main.cpp
  levels/  prefabs/         text files
  ui/                       the game's user interface, when it has one (ui.md): documents, styles, fonts, texts
  assets/assets.txt         the asset list (sources relative to assets/)
  tests/recordings/         input the game's tests replay; tests/expected/: the states they come to (below)
  cooked/  land/            made by the editor, not for git (.gitignore has them)
  CLAUDE.md                 what an AI agent needs to know of the project
  README.md                 how to build by hand
  CMakeUserPresets.json     where Poligon is on this machine, not for git
  .vscode/                  how VS Code finds the engine's headers: in build/compile_commands.json, written by the build; the editor adds these two files to an older project and never changes ones that are there
```

- The game (`hunt.exe`) is an `Application` ([scene.md](scene.md)) with a walker on W, S, A, D and Space, and one script (`Spinner`).
- Where Poligon is: the project file names the engine's version (`engine 0.2.0`), and `poligon new` writes the version of the folder it runs from: an installed version, or a build folder of the repository (`build/dev`), which then is also named by `engine_folder` (Engine versions, below). `CMakeUserPresets.json` is made from that. A build folder is a package by itself: `find_package(poligon)` finds `build/dev/cmake/poligonConfig.cmake`, for that folder's one configuration.
- A project's name has letters, digits and `_`; it comes from the folder's name (what cannot stand in it becomes `_`). Nothing is written over: a file of the project that is there already stops it before anything is written.

## Scripts

A script is a component (plain values, saved in levels, shown in the editor) and the system that runs each tick on every entity that has it, in `src/scripts/NAME.h` and `.cpp`. `script.new name=BlackBear` (Build, New script; or "a new script..." in the inspector's list of components, which also gives it to the entity) makes one with a component of one member and a system that moves the entity, and adds its lines to `src/scripts.cpp`, which calls all scripts in that order. Made in the window, its code opens in the text editor at once; later by "open the code" in the inspector (`script.open`) or a double click on the file in Files, Project. A script that needs other components says so (`scene.RequireComponent`), and points at other entities by `poligon::EntityRef` members ([scene.md](scene.md)). C++ only (decision 1 of the roadmap); the rules of systems are in [ecs.md](ecs.md).

## The game's code as a module

`poligon_add_game(hunt MAIN src/main.cpp SOURCES ... INCLUDE src)` builds the same objects two ways:

| | What | For |
|---|---|---|
| `hunt.exe` | the game with the engine linked into it | what is released, and tests |
| `hunt_module.dll` | the game's code alone, on `poligon_dev.dll` | the editor and Play, in development |

- `poligon_dev.dll` is the whole engine as one DLL, made of the objects of its static libraries, so that the editor and a game's module use one engine, one Dear ImGui and one flecs. It is built with the repository (`POLIGON_BUILD_DEV_DLL`, not under static analysis) and is in the optimized part of poligon-dev. A released game has nothing of it. Both ways give the same state hash (`example_game_module_dll`, `new_project_builds`).
- A module has one function, `PoligonGetGameModule`, which gives its `GameModule`: how the game is configured, its components, and how its `Application` is made. The editor calls the components only; systems are created by the game.
- `LoadedGameModule::Load` copies the file (and its `.pdb`) first, so that the next build can write it, and refuses with a reason one that is missing, is older than the engine's DLL, or was built for another configuration: Debug code and optimized code do not mix, so a module's build type is that of the editor that loads it (Debug for `build/dev`, optimized for poligon-dev and `build/release`; the project's `dev` preset is made so).
- **Exchange.** After a build the editor takes the level as text with its history, destroys its scene and world, exchanges the DLL, and reads the text back (`EditorDocument::ExchangeComponents`). Members of the same name keep their values when these still read; a line the new code does not know (a component or member that is gone, a value of another type) is left out and named in the console and in `build.run`'s `left_out`; the component stays, with the member's default. Steps made with older code can still be undone, with the same leaving out. Twenty exchanges in a row are part of the test. The first exchange of a project, its first load, is the same.
- Not kept over an exchange: static variables of the game's code (put state into components). The engine itself is not exchanged: after a change to it the editor is started again.
- A crash in a module is reported with its function, file and line like any other ([crashes.md](crashes.md)).
- `poligon_game_host GAME_module.dll [options]` runs a module in a program of its own, with the game's command line.

## The project file

```
poligon-project 1
name hunt
engine 0.2.0                      # the version of Poligon the game is on
engine_folder ../poligon/build/dev  # in its place for a while (Engine versions)
start_level levels/start.level
levels levels
prefabs prefabs
materials materials
shaders shaders
asset_list assets/assets.txt
asset_sources assets              # may be a folder elsewhere
cooked cooked
land land
game build/bin/hunt.exe
module build/bin/hunt_module.dll
build build
title The Hunt                    # what players read; the name when left out
version 1.0.0                     # one to four numbers
company Example
icon icon.ico
release_files release_files       # put into the release as it is (credits, a README.txt of your own)
```

Paths are relative to the file (or absolute) and may hold spaces; a line left out keeps its default (those above; game, editor and module: none). An unknown word or a missing value is an error naming the line. `module`'s file name without its ending is the CMake target. Projects made before 2026-11-30 have `editor build/bin/hunt_editor.exe` instead: an editor of their own with their components linked in, which still works; their code is not built or exchanged by the editor.

- `ApplicationConfig::project` and `EditorConfig::project` name the file; it is looked for in the program's folder and up to seven folders above it (`FindProject`), so it is found from `build/bin` and beside a released game. `--project PATH` replaces it. It fills in only what the config leaves empty.
- The game takes the cooked folder, or `cooked.pak` beside it, whichever is there.

## Release

```
poligon release hunt.poligon [--folder FOLDER] [--preset NAME] [--ticks N] [--no-test] [--zip] [--json]
```

or `release.build` in the editor (Build, Make a release; the Release window), which runs that program in the background and needs the level saved. Into `release/hunt-1.0.0-windows-x64`:

1. the shaders that changed are built, the asset list is cooked;
2. the game's program is built in a folder of its own (`build/release_PRESET`) by the CMake preset `release`, or `dev` when there is none (with a poligon-dev package `dev` is optimized already);
3. the levels' lands are cooked into the project's `land` folder when missing or out of date (by the tool: a game only reads its land), then every level is played without a window where the program was built (120 ticks);
4. put together: the program and the DLLs it names, `cooked.pak` (what the asset list and the shaders folder name, nothing else), levels, prefabs and materials as plain text (the author's decision of 2026-11-30), the `ui` folder as it is, the bindings, what levels name beside themselves, the levels' cooked lands, `licenses/`, `README.txt`, the project file with the lines a game needs, and `release_files`;
5. every level is played in the release. A state hash that differs from step 3, a complaint of the game that was not there before, or a file the release made itself (a land it had to cook) is a failure.

The release of before is replaced only then: a failure leaves it as it was, also when somebody is playing it. A folder that is there and is not a release of the game is refused. `NAME-VERSION-windows-x64.pdb` beside it is for reading crash reports. `--json` prints a line `RELEASE {...}` with everything (`release.status` has it as `report`); errors of the compilers have their file and line, as in a build.

- **Version, title, company, icon** are what Windows shows of the program: `poligon_add_game` writes them into a resource file from the project file. Set by `project.set`, in the Release window or by hand. `project.icon picture=FILE` makes `icon.ico` (256, 64, 48, 32, 16 pixels) of a picture (one not square is put in the middle of a transparent square). The title is also the window's.
- The released program opens no console. Why it does not start (a level that does not read) it then says in a message box, never in a headless run or when its output is read.
- A project whose only Poligon is `build/dev` gets a Debug release, with a warning: such a program is slow and runs only where Visual Studio is. `cmake --build --preset release` in the repository first, and after every change to the engine (headers are read from the repository, so an older `build/release` does not match them).
- The Microsoft Visual C++ Redistributable is not in the release; `README.txt` says where it is.

## Engine versions

The game is written in another repository and lives long, and the engine changes under it: so the game stands on a known version of the engine and moves to a new one on purpose, in a way that can be checked (the author's plan of 2026-12-02).

**The version** is in one place: `project(poligon VERSION 0.2.0)` in Poligon's `CMakeLists.txt`. The code has it (`GetEngineVersion`, `poligon/core/version.h`), a build folder and the package hold it in `poligon-version.txt`, the package also in its folder's name (`poligon-dev-0.2.0-windows-x64`), and `poligon --version` and `editor --version` print it with the folder they lie in. 0.2.0 (2026-12-02) is the first version that is installed; 0.1.0 was the release of 2026-10-26.

**Versions side by side.** An installed version is a folder: `C:\Poligon\0.2.0`, the poligon-dev package unpacked (the variable `POLIGON_ENGINES` puts them elsewhere; tests do so). `tools\package_dev.ps1 -Install` puts the package it made there, `tools\poligon.exe install` of an unpacked package does the same. A folder that is there is never written over: an installed version is deleted by hand. No installer, launcher or updates over the network: versions are folders.

```
poligon engines [--json]               the installed versions
poligon engine [PROJECT] [--json]      what a project names, and the folder it is built against
```

**The project names its version** by the line `engine 0.2.0`. `poligon new` writes it. `CMakeUserPresets.json` stays and is made from the line (by `poligon new`, `upgrade`, `engine-folder`, and by the editor at its start when it differs), and a build folder configured against another Poligon is configured afresh at its next build. Why the presets stay and are not replaced by the line: CMake, VS Code and the editor's build read them as they are, a game built by hand needs nothing else, and the project file holds no path of this machine (the version, not `C:\Poligon`), while the presets, which are not for git, do.

**The editor of another version** than the project's starts the right one with the same command line and gives back its exit code (`editor: this editor is Poligon 0.3.0 (...); hunt is on Poligon 0.2.0: starting C:\Poligon\0.2.0\tools\editor.exe`). It does not refuse, as a project on a version that is installed is never meant for another editor, and starting the right one is what the author would do by hand. When that version is not installed it refuses, with exit code 2 and a message box when it has a window, saying which versions are and what to do: install it, or `poligon upgrade` to the editor's version. A project without the line `engine` opens in any editor, as before.

**A build of the repository instead**, while a gap of the engine is worked on with the game:

```
poligon engine-folder ..\poligon\build\dev [PROJECT]     the game is built against that folder
poligon engine-folder off [PROJECT]                     back on its version
```

The line `engine_folder` goes into the project file, relative to it when it can be, so a commit of the game says that it needs an engine that is not released; `engine` stays as it was. The editor of that build folder (`build\dev\bin\editor.exe`) is the one that opens it.

**Moving to another version:**

```
poligon upgrade 0.3.0 [PROJECT] [--no-test] [--json]
```

or the editor's `engine.upgrade version=0.3.0` (its state: `engine.status`; `engine.version` says the editor's, the project's and the installed versions). The `poligon.exe` of the version moved to does it (another one starts it): its cooker and its shader tool are the ones used.

1. The project file gets `engine 0.3.0` (an `engine_folder` goes), `CMakeUserPresets.json` is made for that folder, and the game's build folders that found another Poligon are configured afresh.
2. The game's shaders are built anew; its assets are cooked when the new cooker cooks otherwise (its version is in what it checks).
3. The game is configured and built; errors of the compiler, the linker and CMake are data with their file and line.
4. The game's tests run (`ctest`, below).

`--json` prints a line `UPGRADE {...}`: `ok`, `switched`, `from`, `to`, `built`, `errors` (file, line, column, code, text), `tests` (each with `passed`, `hash_before` as saved, `hash_after`, `hash_changed`), `failed_tests` and `to_do`, a line for each thing to fix. Exit code 0: on the new version and all is well; 1: on the new version with something to fix; 2: refused, nothing changed (the version is not installed, the project does not read).

An upgrade that fails leaves the project on the new version, whole: the project file, the presets and the build folder all for it, with the list of what to fix. Why not back on the old: the errors are those of the new version and are fixed against its headers (the author's decision: the agent fixes the game in one prompt from the compiler's errors and the tests), the old version may be gone, and going back is the same command with the old version. A test whose state changed on purpose is kept by `cmake --build build --target NAME_update_expected` and a commit. No deprecations and no upgrade notes (the author's decisions of 2026-12-02): what changed between two versions is in the engine's git log.

## A game's tests

`poligon new` makes a game with tests in CTest (`poligon_add_game_tests(NAME)` in its `CMakeLists.txt`):

| Test | What it does |
|---|---|
| `NAME_level_LEVEL` | every `levels/*.level` played without a window for 120 ticks |
| `NAME_replay_FILE` | every `tests/recordings/*.txt` (input as text, [input.md](input.md)) replayed on the start level, as long as it lasts; the template has `walk.txt`, a walk forward and a jump |

Each compares the state hash it comes to with `tests/expected/TEST.BUILD_TYPE.hash` (the Debug and the optimized builds of flecs make different entity numbers, [determinism.md](determinism.md)). A test without a saved value saves it and passes: a new game has nothing to compare with, so the first run is the reference, and `tests/expected` belongs in git. When a change of the state is meant: `cmake --build build --target NAME_update_expected` plays them all and saves what they come to. Each test also writes what it came to into `build/poligon_tests/TEST.txt`, which `upgrade` reads. `poligon_add_game_tests(NAME [TICKS n] [PROJECT file] [EXPECTED folder])` takes the defaults otherwise; older projects without the call have the one test they had.

## In the editor

- **Build** (Ctrl+B, `build.run`) builds in the background; the window goes on. A build that fails changes nothing: the old code stays. Errors and warnings of the compiler, the linker, CMake and the shader compiler are data (`file`, `line`, `column`, `code`, `text`) in `build.run`'s answer and `build.status`, and a list in the Problems window, where a click opens the file at the line (`files.open`: VS Code with the project's folder when it is on the PATH, or the command in the variable `POLIGON_CODE_EDITOR` with `{file}` and `{line}`, else Notepad). From another program `build.run` answers when the build has ended (`wait=0`: at once). `build.stop` stops it, `build.output` is all it wrote.
- **Play** (F5, `play.run`) builds first and then starts the module in a program of its own (`poligon_game_host`) with the level as it is in the editor.
- File, New project and Open project start another editor.
- The editor checks the project's version at its start (Engine versions). `engine.version`, `engine.upgrade` and `engine.status` are the commands of versions; after `engine.upgrade` moved the project to another version, this editor builds its code no more: the project is opened again, by that version's editor.
- The asset list is cooked at start, when it changes on disk (looked at about once a second) and by File, Cook assets. A model that was loaded already shows its change after the editor is started again. Cooking stops the window until it is done.
- The Files window shows the project's levels (a double click opens one), prefabs, models, sounds and its folder; level names given to `level.open` and `level.save_as` without a folder are taken from its levels folder and get `.level`. The window layout, the copies for recovery and the copies of the module are in `.poligon_editor` of the project, not for git.
- Land goes to the project's `land/`, under the level's name: **Add land** in the Land window makes one of 1 x 1 km at once ([editor.md](editor.md)).
- Opening another level, a new one, another project or closing the window asks first when something is not saved.

## Checked

- `project_test`: the file read, written back the same, wrong ones refused with their line; a new project loads and its files are where it says, in a folder with a space; a bad name or a file already there makes nothing; found from two folders down.
- `new_project_builds` (dev preset): `poligon new`, configured and built against `build/dev`, its own CTest passes, two runs of the game and one of its module give the same state hash, the editor opens the level (6 entities). 14 s.
- `editor_build_headless`, `editor_build_window` (dev preset, 36 and 26 s, the time of 30 and 13 builds): by commands alone, the code built at the editor's start, a script made and given to an entity, a member added with the others' values kept, code that does not compile, does not link and a CMake file that does not read (with file, line and code; nothing changes), the file opened at the line, a member retyped with its value left out and named, undo over the exchange, a build stopped, twenty exchanges in a row (three with the window), Play with the level as it is, no copy left.
- `project_release` (dev preset, about 55 s): by the editor's commands a title, a version, an icon, a shader, then the release with a level with land; what is in it and what is not; the version and icon Windows reads; played from its archive elsewhere with the project gone, to the same state; by the command line again; errors of the compiler, the shader compiler, the assets and a level, after which the release of before is there; a folder that is no release and a release being played are left alone.
- `build_output_test`: what the tools write, read as data.
- `engine_upgrade` (dev preset, about 45 s): two versions made of the build folder in a folder of installed versions of its own, the newer with a header that renames a function the game uses and makes it return another number. A project made on the older names it; moved to the newer it does not build (`spinner.cpp` and its line in the report) and stays there whole; back by the same command with the state it had; the editor of the newer starts that of the older, and refuses with the older gone; `engine-folder` and back; on the newer, fixed, it builds and both tests fail with the hashes before and after; after `_update_expected` all is well; `engine.version` and `engine.upgrade` in the editor; an installed version not written over, another installed beside, a build folder not installed; a project without the line `engine` as before.

## Simplifications (named)

- A release plays its levels without a window and without input: it proves that everything is there and the state is the same, not that the pictures are.
- No installer and no signed program. Levels and prefabs can be read and changed by players.
- The whole `levels`, `prefabs` and `materials` folders are shipped, also what no level uses.
- AddressSanitizer builds of a new project need the poligon-dev package, and have no module: the editor of the package is the optimized build.
- A value whose member has another name after a change is left out; renaming is not followed.
- Play waits for no earlier game: each starts another program.
- `build.run wait=1` in a script of commands (`commands.run_script`) stops the window until it has ended.
- `engine_upgrade` makes its two versions of one build folder: the same programs and libraries with a header of each version's own. Two packages really built by `package_dev.ps1` (several engine builds each) are not part of the check; one installed for real is tried by hand.
- An upgrade measures the state before by what `tests/expected` holds, not by building the game on the old version first: the old version may be gone, and the saved values are what the game came to when its tests last passed. A state that changed without the values being saved shows as a change of the upgrade.
- An upgrade does not look whether the editor has the project open; it is closed first.
- `engine_folder` written by `poligon new` from a build folder is an absolute path.
