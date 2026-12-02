#pragma once

#include <functional>
#include <string>
#include <vector>

#include "poligon/editor/release.h"

namespace poligon {

// A game moved to another installed version of Poligon (docs/en/project.md, Engine versions): what
// "poligon upgrade VERSION PROJECT" and the editor's engine.upgrade do.
//
// The project file is set to the version ("engine VERSION", without "engine_folder"), CMakeUserPresets.json is
// made for its folder, the game's shaders are built and its assets cooked by it when they must be, the game is
// configured afresh and built, and its tests run (poligon_add_game_tests). A game that does not build or whose
// tests fail stays on the new version, whole, with the list of what is to be fixed in the report: the errors are
// those of the new version, and going back is the same command with the old one.
//
// Run by the program of the version moved to (its cooker and shader tool are used): "poligon upgrade" of
// another version starts that version's poligon.exe.

struct UpgradeSettings {
    std::string project;  // the project's file
    std::string version;  // "0.3.0", installed
    std::string program;  // a program of that version's (argv[0]): its shader tool is found from it
    bool test = true;
};

// One test of the game: whether it passed, and the state hash saved before and the one it came to.
struct UpgradeTest {
    std::string name;
    bool passed = false;
    std::string hash_before;  // what tests/expected held; empty when nothing was saved
    std::string hash_after;   // empty when it did not play to the end
};

struct UpgradeReport {
    // The project is on the new version (else it was refused, and nothing changed).
    bool switched = false;
    // Switched, built and every test passed.
    bool ok = false;
    std::string error;  // why it was refused, or the first problem
    std::string from;   // the version before ("0.2.0"; "" for a project that named none)
    std::string from_folder;
    std::string to;
    std::string to_folder;
    int assets_cooked = 0;
    int shaders_built = 0;
    bool built = false;
    std::vector<ReleaseMessage> messages;  // errors and warnings with their file and line
    std::vector<UpgradeTest> tests;
    // What is to be done, one line each, in the order of the report.
    std::vector<std::string> to_do;
};

// Blocks until it is done. `say` is told what is being done, line by line.
bool UpgradeProject(const UpgradeSettings& settings, const std::function<void(const std::string&)>& say, UpgradeReport& report);
std::string UpgradeReportToJson(const UpgradeReport& report);

} // namespace poligon
