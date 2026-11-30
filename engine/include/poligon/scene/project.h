#pragma once

#include <string>

namespace poligon {

// A game's project: one text file that says where everything of the game lies, so that the editor
// and the game need no paths on their command lines.
//
//     poligon-project 1
//     name hunt
//     start_level levels/start.level
//     levels levels
//     prefabs prefabs
//     materials materials
//     bindings bindings.txt             # keys the editor (or a player) set, in place of the game's own
//     shaders shaders                   # the game's material shaders, built into `cooked` by the editor
//     asset_list assets/assets.txt      # what asset_sources is cooked into `cooked`
//     asset_sources assets
//     cooked cooked
//     land land                         # where levels' lands are cooked
//     game build/bin/hunt.exe           # started by the editor's Play
//     editor build/bin/hunt_editor.exe  # the game's own editor, which knows its components (older projects)
//     module build/bin/hunt_module.dll  # the game's code, built and loaded by the editor
//     build build                       # CMake's build folder
//
// The file is named NAME.poligon. Paths are relative to its folder (or absolute) and may hold
// spaces; a line left out keeps its default (as above; game and editor: none). docs/en/project.md.
struct Project {
    std::string name;
    std::string start_level = "levels/start.level";
    std::string levels = "levels";
    std::string prefabs = "prefabs";
    std::string materials = "materials";
    std::string shaders = "shaders";
    std::string bindings = "bindings.txt";
    std::string asset_list = "assets/assets.txt";
    std::string asset_sources = "assets";
    std::string cooked = "cooked";
    std::string land = "land";
    std::string game;
    std::string editor;
    // The game's module, a DLL the editor loads (poligon/scene/game_module.h), and the folder CMake
    // builds in; the module's target is its file's name.
    std::string module;
    std::string build = "build";

    // The file's own path and folder, absolute (set by LoadProject).
    std::string path;
    std::string folder;

    // One of the paths above as an absolute one; empty for an empty one.
    std::string GetPath(const std::string& relative) const;
};

// An unknown word, a missing name or a missing value is an error that names the line.
bool ParseProject(const std::string& text, Project& project, std::string& error);
bool LoadProject(const std::string& path, Project& project, std::string& error);
std::string WriteProject(const Project& project);

// The project file `file_name` in `folder` or the nearest folder above it that has one (a program
// in build/bin finds its project two folders up; a released game has it beside itself); empty when
// there is none. An absolute name is given back as it is.
std::string FindProject(const std::string& folder, const std::string& file_name);

// Whether a name can be a project's, a program's and a C++ name: letters, digits and _, not
// starting with a digit.
bool IsProjectName(const std::string& name);

} // namespace poligon
