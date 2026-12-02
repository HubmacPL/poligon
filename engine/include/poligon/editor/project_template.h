#pragma once

#include <string>

namespace poligon {

// New game projects (poligon/scene/project.h, docs/en/project.md): what "poligon new" and the
// editor's File, New project write.

// Writes a whole project into `folder` (made when missing): NAME.poligon, a first level with a
// walker, a prefab, an empty asset list, the game in C++ with CMake, its tests (tests/recordings, a state
// saved in tests/expected at their first run), README.md and .gitignore. Nothing is written when the name
// is not IsProjectName or a file of the project is there already. `package` is where find_package(poligon)
// finds Poligon (FindPoligonPackage), kept in CMakeUserPresets.json, which is this machine's alone; empty: no
// presets. The project file names its version ("engine"), and the folder itself ("engine_folder") when it
// is not that version installed (poligon/editor/engine_versions.h). `project_file` gets the path of the
// project file.
bool CreateProject(const std::string& folder, const std::string& name, const std::string& package, std::string& project_file,
                   std::string& error);

// CMakeUserPresets.json of a project built against the folder of Poligon `package`: "dev" (and "debug" with a
// package, "release" with a build folder that has build/release beside it).
std::string MakeProjectPresets(const std::string& package);

// The folder find_package(poligon) takes for a program of Poligon's: a poligon-dev package (the
// program lies in its tools/) or a build folder of the repository (in its bin/); empty for neither.
std::string FindPoligonPackage(const std::string& program_path);

// A project's name made from a folder's last part: what cannot stand in a name becomes _.
std::string ProjectNameOfFolder(const std::string& folder);

// VS Code's files of a project (.vscode): where the build says how the code is compiled, so that it knows
// the engine. Files that are there already stay as they are.
void WriteCodeEditorFiles(const std::string& folder, const std::string& build_folder);

} // namespace poligon
