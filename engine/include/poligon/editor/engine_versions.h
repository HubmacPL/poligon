#pragma once

#include <string>
#include <vector>

#include "poligon/scene/project.h"

namespace poligon {

// Versions of Poligon side by side (docs/en/project.md, Engine versions). Tool side.
//
// A version is a folder: C:\Poligon\0.2.0 holds the poligon-dev package of 0.2.0, put there by "poligon install"
// and never written over. A game's project names its version by the line "engine 0.2.0"; the line
// "engine_folder PATH" puts another folder of Poligon in its place for a while (a build folder of the
// repository, while the engine and the game are worked on together).

// A folder of Poligon: a poligon-dev package (its programs in tools/) or a build folder of the repository (bin/).
struct EngineFolder {
    std::string folder;   // absolute
    std::string version;  // its poligon-version.txt (or, in a package older than that file, its CMake version file)
    bool is_package = false;

    // One of its programs ("editor", "poligon"), where that kind of folder holds it.
    std::string GetProgram(const std::string& name) const;
};

// Where versions are installed: the variable POLIGON_ENGINES, or C:\Poligon.
std::string GetEnginesFolder();

// False when `folder` is no folder of Poligon (it has no cmake/poligonConfig.cmake).
bool ReadEngineFolder(const std::string& folder, EngineFolder& engine);

// The installed versions, oldest first.
std::vector<EngineFolder> ListInstalledEngines();

// The installed versions as one line of text: "0.1.0, 0.2.0", or "none".
std::string ListInstalledEngineNames();

// {"folder": ..., "versions": [{"version": ..., "folder": ...}]}
std::string InstalledEnginesToJson();
// What a project names and what it is built against: {"project", "engine", "engine_folder", "folder", "version",
// "error", "installed": [...]}.
std::string ProjectEngineToJson(const Project& project);

// -1, 0 or 1 as `a` is older than, the same as or newer than `b` ("0.10.0" is newer than "0.9.0").
int CompareEngineVersions(const std::string& a, const std::string& b);

// Puts the package in `package_folder` into GetEnginesFolder()/VERSION. Refused when that folder is there
// already (an installed version is never written over) or `package_folder` is no package. `installed` gets
// the new folder.
bool InstallEngine(const std::string& package_folder, std::string& installed, std::string& error);

// The folder of Poligon a project is built on: its engine_folder while it has one, else its installed
// `engine`. `pinned` is false for a project that names neither (true is returned, `engine` left empty).
// False with the reason and what to do when the folder is not there.
bool ResolveProjectEngine(const Project& project, EngineFolder& engine, bool& pinned, std::string& error);

// The folder of Poligon the program `program_path` lies in (FindPoligonPackage); empty for none.
std::string GetProgramEngineFolder(const std::string& program_path);

// This process's own program file.
std::string GetOwnProgramPath();

// True when both name the same folder.
bool IsSameFolder(const std::string& a, const std::string& b);

// Writes the project's CMakeUserPresets.json for the folder of Poligon `engine_folder` (only when it
// changes), and makes every build folder of the project that was configured against another Poligon
// configure afresh at its next build. `changed` tells whether the file changed.
bool WriteProjectPresets(const Project& project, const std::string& engine_folder, bool& changed, std::string& error);

// Runs `program` with this process's arguments (all but the first), its output on ours, and waits for
// it: its exit code, or -1 when it did not start. The variable POLIGON_FORWARDED is set for it, so that a
// program forwarded to does not forward again (TakeForwarded).
int ForwardToProgram(const std::string& program);
// Whether this process was started by ForwardToProgram; the variable is taken away, so that what this
// process starts does not seem forwarded.
bool TakeForwarded();

} // namespace poligon
