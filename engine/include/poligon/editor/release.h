#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace poligon {

// A game's release made from its project (docs/en/project.md): what "poligon release" and the editor's
// release.build do. Shaders and assets are cooked, the game's own program is built with its version and
// icon, lands are cooked, and everything a player needs goes into one folder:
//
//     release/hunt-1.0.0-windows-x64/
//         hunt.exe, its DLLs, hunt.poligon, cooked.pak, land/, licenses/, README.txt
//         levels/, prefabs/, materials/, bindings.txt    text, as in the project
//
// Nothing of the old release is touched until the new one is whole and, unless `test` is off, has
// played every level without a window to the same state as the game where it was built.

struct ReleaseSettings {
    // The project's file.
    std::string project;
    // A program of Poligon's: the shader tool and the license texts are found from it (argv[0]).
    std::string program;
    // Where the release goes; empty: release/NAME-VERSION-windows-x64 of the project.
    std::string folder;
    // Which of the project's CMake presets builds it; empty: "release", or "dev" when there is no such one.
    std::string preset;
    bool zip = false;  // FOLDER.zip too
    bool test = true;
    int test_ticks = 120;
};

// An error or warning of the shader compiler, the compiler or the linker.
struct ReleaseMessage {
    bool is_error = true;
    std::string file;
    int line = 0;
    int column = 0;
    std::string code;
    std::string text;
};

struct ReleaseLevel {
    std::string name;
    std::string state_hash;
};

struct ReleaseReport {
    bool ok = false;
    std::string error;  // why not
    std::string folder;
    std::string program;
    std::string archive;  // empty without one
    std::string version;
    std::string configuration;  // "RelWithDebInfo"
    int files = 0;
    std::uint64_t bytes = 0;
    // The levels that were played, each with the state both programs came to.
    std::vector<ReleaseLevel> levels;
    std::vector<std::string> warnings;
    std::vector<ReleaseMessage> messages;
};

// Blocks until it is done. `say` is told what is being done, line by line.
bool MakeRelease(const ReleaseSettings& settings, const std::function<void(const std::string&)>& say, ReleaseReport& report);
std::string ReleaseReportToJson(const ReleaseReport& report);

// Windows' icon file (256, 64, 48, 32 and 16 pixels) made of a picture (PNG or JPEG), which must be square.
bool MakeIconFile(const std::string& picture, const std::string& icon, std::string& error);

// Sets one line of a project file ("version 1.0.0"), the rest of the file as it is; an empty value takes the
// line away. The file is written only when it reads as a project afterwards.
bool SetProjectLine(const std::string& project_file, const std::string& word, const std::string& value, std::string& error);

} // namespace poligon
