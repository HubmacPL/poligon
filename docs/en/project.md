# Game projects

A game's project is one text file, `NAME.poligon`, that says where everything of the game lies. The editor opens it and the game reads it, so neither needs paths on its command line. `poligon new` (or File, New project in the editor) makes a whole game ready to build.

Headers: `poligon/scene/project.h` (the file), `poligon/editor/project_template.h` (new projects, tool side). Program: `tools/project_tool` (`poligon.exe`). Tests: `tests/scene/project_test.cpp`, and `new_project_builds`, which makes a project, builds it and runs it on every check.

**State (2026-11-29): built**, step E of the author's plan together with the project file, before the brushes (step D), whose painted maps will lie in the project.

## A new game

```
poligon new C:\games\hunt
cd C:\games\hunt
cmake --preset dev          (from a Visual Studio 2022 x64 command line)
cmake --build build
build\bin\hunt_editor.exe
```

```
hunt/
  hunt.poligon              the project file
  CMakeLists.txt, src/      the game: main.cpp, components.h/.cpp (shared), editor_main.cpp
  levels/  prefabs/         text files
  assets/assets.txt         the asset list (sources relative to assets/)
  cooked/  land/            made by the editor, not for git (.gitignore has them)
  README.md                 how to build
  CMakeUserPresets.json     where Poligon is on this machine, not for git
```

- The game (`hunt.exe`) is an `Application` ([scene.md](scene.md)) with a walker on W, S, A, D and Space, and one component of its own (`Spinner`). Its editor (`hunt_editor.exe`) is Poligon's editor with the same components: a game's components are C++, so only an editor built with them can load its levels.
- Where Poligon is: `poligon new` writes the place it runs from, which is a poligon-dev package, or a build folder of the repository (`build/dev`, and `build/release` when it is built too). A build folder is a package by itself: `find_package(poligon)` finds `build/dev/cmake/poligonConfig.cmake`, for that folder's one configuration.
- A project's name has letters, digits and `_`; it comes from the folder's name (what cannot stand in it becomes `_`). Nothing is written over: a file of the project that is there already stops it before anything is written.

## The project file

```
poligon-project 1
name hunt
start_level levels/start.level
levels levels
prefabs prefabs
asset_list assets/assets.txt
asset_sources assets              # may be a folder elsewhere
cooked cooked
land land
game build/bin/hunt.exe
editor build/bin/hunt_editor.exe
```

Paths are relative to the file (or absolute) and may hold spaces; a line left out keeps its default (those above; game and editor: none). An unknown word or a missing value is an error naming the line.

- `ApplicationConfig::project` and `EditorConfig::project` name the file; it is looked for in the program's folder and up to seven folders above it (`FindProject`), so it is found from `build/bin` and beside a released game. `--project PATH` replaces it. It fills in only what the config leaves empty.
- The game takes the cooked folder, or `cooked.pak` beside it, whichever is there.

## In the editor

- `editor hunt.poligon`, or the game's own editor without arguments. File, New project and Open project start another editor: the project's own when it is built, else the same program (then levels with the game's own components do not open, and it says so).
- The asset list is cooked at start, when it changes on disk (looked at about once a second) and by File, Cook assets. A model that was loaded already shows its change after the editor is started again. Cooking stops the window until it is done.
- The Files window shows the project's levels (a double click opens one), prefabs, models, sounds and its folder; level names given to `level.open` and `level.save_as` without a folder are taken from its levels folder and get `.level`. The window layout and the copies for recovery are in `.poligon_editor` of the project, not for git.
- Land goes to the project's `land/`, under the level's name: **Add land** in the Land window makes one of 1 x 1 km at once ([editor.md](editor.md)).
- Play starts the project's game with the level; it says so when the game is not built yet. It does not build it.
- Opening another level, a new one, another project or closing the window asks first when something is not saved.

## Checked

- `project_test`: the file read, written back the same, wrong ones refused with their line; a new project loads and its files are where it says, in a folder with a space; a bad name or a file already there makes nothing; found from two folders down.
- `new_project_builds` (dev preset): `poligon new`, configured and built against `build/dev`, its own CTest passes, two runs of the game give the same state hash, its editor opens the level (6 entities). 16 s.

## Simplifications (named)

- The editor does not build the game's C++ code.
- A released game is not packed by the project yet (cooked assets and land are in its folders).
- AddressSanitizer builds of a new project need the poligon-dev package: build folders of the repository are packages in the plain presets only.
