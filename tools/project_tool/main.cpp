// The command line of Poligon.
//   poligon new FOLDER [NAME]
//       makes a new game project (docs/en/project.md): its project file, a first level and prefab, the
//       game's and its editor's C++ sources and CMake files, ready to build. NAME is FOLDER's last part
//       when left out.
//   poligon release [PROJECT] [--folder FOLDER] [--preset NAME] [--ticks N] [--no-test] [--zip] [--json]
//       makes the game's release (docs/en/project.md, Release): cooks, builds, puts everything a player needs
//       into one folder and plays it. PROJECT is NAME.poligon or its folder; this folder when left out.
//   poligon editor-command [--pid N] [--project FILE] [--author NAME] [--series NAME] [--json] COMMAND [NAME=VALUE ...]
//       runs a command in an editor that is running on this machine (docs/en/editor.md, Commands) and
//       prints what it answers. --pid and --project choose among several. The author is "ai" when left
//       out. Exit code: 0 done, 1 the command failed, 2 no editor, or a wrong command line.
//   poligon editor-command --list
//       the editors running: process, project, level.
//   poligon --version
//       this program's version of Poligon and the folder of Poligon it lies in.
//   poligon engines [--json]
//       the installed versions (C:\Poligon, or the variable POLIGON_ENGINES): docs/en/project.md, Engine versions.
//   poligon install
//       puts the poligon-dev package this program lies in among the installed versions, never over one.
//   poligon engine [PROJECT] [--json]
//       the version a project is on and the folder of Poligon it is built against.
//   poligon engine-folder PATH|off [PROJECT]
//       builds the project against a folder of Poligon (a build folder of its repository) instead of its version,
//       or back on its installed version.
//   poligon upgrade VERSION [PROJECT] [--no-test] [--json]
//       moves the game to another installed version: builds it there, runs its tests, reports what is to be fixed.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "poligon/editor/commands.h"
#include "poligon/core/version.h"
#include "poligon/editor/connection.h"
#include "poligon/editor/engine_versions.h"
#include "poligon/editor/project_template.h"
#include "poligon/editor/release.h"
#include "poligon/editor/upgrade.h"
#include "poligon/scene/project.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {

namespace fs = std::filesystem;

// NAME.poligon, or the one project file in a folder (this one when empty); empty, said why, for none.
std::string FindProjectFile(const std::string& given) {
    std::error_code ec;
    fs::path path = fs::absolute(given.empty() ? "." : given, ec).lexically_normal();
    if (fs::is_directory(path, ec)) {
        std::vector<fs::path> found;
        for (const auto& file : fs::directory_iterator(path, ec)) {
            if (file.is_regular_file() && file.path().extension() == ".poligon") {
                found.push_back(file.path());
            }
        }
        if (found.size() != 1) {
            std::fprintf(stderr, "poligon: %d project files in %s\n", static_cast<int>(found.size()), path.string().c_str());
            return {};
        }
        path = found[0];
    }
    return path.string();
}

int PrintVersion() {
    const std::string folder = poligon::GetProgramEngineFolder(poligon::GetOwnProgramPath());
    std::printf("poligon %s%s%s\n", poligon::GetEngineVersionString(), folder.empty() ? "" : " in ", folder.c_str());
    return 0;
}

int ListEngines(bool json) {
    if (json) {
        std::printf("%s\n", poligon::InstalledEnginesToJson().c_str());
        return 0;
    }
    const std::vector<poligon::EngineFolder> engines = poligon::ListInstalledEngines();
    std::printf("installed in %s:%s\n", poligon::GetEnginesFolder().c_str(), engines.empty() ? " none" : "");
    for (const poligon::EngineFolder& engine : engines) {
        std::printf("  %s\n", engine.version.c_str());
    }
    return 0;
}

int Install() {
    std::string installed;
    std::string error;
    if (!poligon::InstallEngine(poligon::GetProgramEngineFolder(poligon::GetOwnProgramPath()), installed, error)) {
        std::fprintf(stderr, "poligon: %s\n", error.c_str());
        return 1;
    }
    std::printf("installed %s\n", installed.c_str());
    return 0;
}

int ShowEngine(const std::string& given, bool json) {
    const std::string path = FindProjectFile(given);
    if (path.empty()) {
        return 2;
    }
    poligon::Project project;
    std::string error;
    if (!poligon::LoadProject(path, project, error)) {
        std::fprintf(stderr, "poligon: %s\n", error.c_str());
        return 1;
    }
    poligon::EngineFolder engine;
    bool pinned = false;
    const bool found = poligon::ResolveProjectEngine(project, engine, pinned, error);
    if (json) {
        std::printf("%s\n", poligon::ProjectEngineToJson(project).c_str());
    } else if (!pinned) {
        std::printf("%s names no version of Poligon (no line \"engine\"): it is built against what CMakeUserPresets.json says\n", project.path.c_str());
    } else if (found) {
        std::printf("Poligon %s%s: %s\n", engine.version.c_str(), project.engine_folder.empty() ? "" : " (engine_folder, in place of the version)",
                    engine.folder.c_str());
        if (!project.engine_folder.empty() && !project.engine.empty()) {
            std::printf("its version: %s (back to it: poligon engine-folder off)\n", project.engine.c_str());
        }
    }
    if (!found) {
        std::fprintf(stderr, "poligon: %s\n", error.c_str());
    }
    return found ? 0 : 1;
}

int EngineFolderCommand(const std::string& target, const std::string& given) {
    const std::string path = FindProjectFile(given);
    if (path.empty()) {
        return 2;
    }
    poligon::Project project;
    std::string error;
    if (!poligon::LoadProject(path, project, error)) {
        std::fprintf(stderr, "poligon: %s\n", error.c_str());
        return 1;
    }
    std::string value;
    if (target != "off") {
        poligon::EngineFolder engine;
        if (!poligon::ReadEngineFolder(target, engine)) {
            std::fprintf(stderr, "poligon: %s is no folder of Poligon (it has no cmake/poligonConfig.cmake): build Poligon there first\n", target.c_str());
            return 1;
        }
        // Relative to the project when it can be: the repository beside the game's, on every machine.
        std::error_code ec;
        const fs::path relative = fs::relative(engine.folder, project.folder, ec);
        value = ec || relative.empty() ? engine.folder : relative.generic_string();
    } else if (project.engine.empty()) {
        std::fprintf(stderr, "poligon: %s names no version to go back to: poligon upgrade VERSION\n", project.path.c_str());
        return 1;
    }
    poligon::Project changed = project;
    changed.engine_folder = value;
    poligon::EngineFolder engine;
    bool pinned = false;
    if (!poligon::ResolveProjectEngine(changed, engine, pinned, error)) {
        std::fprintf(stderr, "poligon: %s\n", error.c_str());
        return 1;
    }
    bool presets_changed = false;
    if (!poligon::SetProjectLine(project.path, "engine_folder", value, error) || !poligon::WriteProjectPresets(changed, engine.folder, presets_changed, error)) {
        std::fprintf(stderr, "poligon: %s\n", error.c_str());
        return 1;
    }
    std::printf("%s is built against %s (Poligon %s)%s\n", project.name.c_str(), engine.folder.c_str(), engine.version.c_str(),
                presets_changed ? "; its next build configures afresh" : "");
    return 0;
}

int Upgrade(int argc, char** argv) {
    poligon::UpgradeSettings settings;
    bool json = false;
    std::string project;
    for (int i = 3; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--json") {
            json = true;
        } else if (option == "--no-test") {
            settings.test = false;
        } else if (option.compare(0, 2, "--") != 0 && project.empty()) {
            project = option;
        } else {
            std::fprintf(stderr, "poligon: unknown option: %s\n", option.c_str());
            return 2;
        }
    }
    settings.version = argv[2];
    settings.project = FindProjectFile(project);
    if (settings.project.empty()) {
        return 2;
    }
    // The version moved to does the work: its cooker, its shader tool, its rules.
    const bool forwarded = poligon::TakeForwarded();
    const std::string own = poligon::GetProgramEngineFolder(poligon::GetOwnProgramPath());
    poligon::EngineFolder target;
    if (poligon::IsEngineVersion(settings.version) && poligon::ReadEngineFolder((fs::path(poligon::GetEnginesFolder()) / settings.version).string(), target) &&
        !poligon::IsSameFolder(own, target.folder)) {
        const std::string tool = target.GetProgram("poligon");
        std::error_code ec;
        if (forwarded || !fs::exists(tool, ec)) {
            std::fprintf(stderr, "poligon: this is the poligon.exe of %s; the upgrade to %s is made by %s, which %s\n", own.c_str(), settings.version.c_str(),
                         tool.c_str(), forwarded ? "started this one again" : "is not there");
            return 2;
        }
        std::printf("upgrade: by %s\n", tool.c_str());
        return poligon::ForwardToProgram(tool);
    }
    settings.program = poligon::GetOwnProgramPath();
    poligon::UpgradeReport report;
    poligon::UpgradeProject(settings, [](const std::string& text) {
        std::printf("upgrade: %s\n", text.c_str());
        std::fflush(stdout);
    }, report);
    // In the words of those they come from, as a build's output is read.
    for (const poligon::ReleaseMessage& message : report.messages) {
        if (message.is_error && !message.file.empty()) {
            std::printf("%s(%d,%d): error %s: %s\n", message.file.c_str(), message.line, message.column, message.code.c_str(), message.text.c_str());
        }
    }
    for (const std::string& line : report.to_do) {
        std::printf("to fix: %s\n", line.c_str());
    }
    if (json) {
        std::printf("UPGRADE %s\n", poligon::UpgradeReportToJson(report).c_str());
    }
    std::fflush(stdout);
    if (!report.switched) {
        std::fprintf(stderr, "poligon: no upgrade: %s\n", report.error.c_str());
        return 2;
    }
    return report.ok ? 0 : 1;
}

int NewProject(int argc, char** argv) {
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::absolute(argv[2], ec).lexically_normal();
    const std::string name = argc == 4 ? std::string(argv[3]) : poligon::ProjectNameOfFolder(folder.string());
    std::string error;
    std::string project;
    if (!poligon::CreateProject(folder.string(), name, poligon::FindPoligonPackage(argv[0]), project, error)) {
        std::fprintf(stderr, "poligon: %s\n", error.c_str());
        return 1;
    }
    std::printf("made %s\nbuild it: see README.md there\n", project.c_str());
    return 0;
}

int Release(int argc, char** argv) {
    poligon::ReleaseSettings settings;
    char program[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, program, MAX_PATH);  // also when it was found on the PATH
    settings.program = program;
    bool json = false;
    std::string project;
    for (int i = 2; i < argc; ++i) {
        const std::string option = argv[i];
        const bool has_value = i + 1 < argc;
        if (option == "--folder" && has_value) {
            settings.folder = argv[++i];
        } else if (option == "--preset" && has_value) {
            settings.preset = argv[++i];
        } else if (option == "--ticks" && has_value) {
            settings.test_ticks = std::atoi(argv[++i]);
        } else if (option == "--no-test") {
            settings.test = false;
        } else if (option == "--zip") {
            settings.zip = true;
        } else if (option == "--json") {
            json = true;
        } else if (option.compare(0, 2, "--") != 0 && project.empty()) {
            project = option;
        } else {
            std::fprintf(stderr, "poligon: unknown option or missing value: %s\n", option.c_str());
            return 2;
        }
    }
    settings.project = FindProjectFile(project);
    if (settings.project.empty()) {
        return 2;
    }
    poligon::ReleaseReport report;
    poligon::MakeRelease(settings, [](const std::string& text) {
        std::printf("release: %s\n", text.c_str());
        std::fflush(stdout);
    }, report);
    // In the words of those they come from, as a build's output is read.
    for (const poligon::ReleaseMessage& message : report.messages) {
        const char* kind = message.is_error ? "error" : "warning";
        const char* file = message.file.c_str();
        if (message.code == "CMake" && message.file.empty()) {
            std::printf("CMake Error: %s\n", message.text.c_str());
        } else if (message.code == "CMake") {
            std::printf("CMake %s at %s:%d:\n  %s\n\n", message.is_error ? "Error" : "Warning", file, message.line, message.text.c_str());
        } else if (message.code == "shader") {
            std::printf("%s:%d:%d: %s: %s\n", file, message.line, message.column, kind, message.text.c_str());
        } else if (message.file.empty()) {
            std::printf("LINK : %s %s: %s\n", kind, message.code.c_str(), message.text.c_str());
        } else {
            std::printf("%s(%d,%d): %s %s: %s\n", file, message.line, message.column, kind, message.code.c_str(), message.text.c_str());
        }
    }
    if (json) {
        if (report.ok) {
            std::printf("release folder: %s\n", report.folder.c_str());
        }
        std::printf("RELEASE %s\n", poligon::ReleaseReportToJson(report).c_str());
    } else if (report.ok) {
        std::printf("release: %s, %d files, %.1f MB%s\n", report.folder.c_str(), report.files, static_cast<double>(report.bytes) / 1.0e6,
                    report.levels.empty() ? ", not played" : "");
    }
    std::fflush(stdout);
    if (!report.ok) {
        std::fprintf(stderr, "poligon: no release: %s\n", report.error.c_str());
    }
    return report.ok ? 0 : 1;
}

// The value of a text member of a JSON object's text, which is all that is read of it here.
std::string JsonMember(const std::string& json, const std::string& name) {
    const std::string key = "\"" + name + "\":\"";
    const size_t at = json.find(key);
    std::string value;
    for (size_t i = at == std::string::npos ? json.size() : at + key.size(); i < json.size() && json[i] != '"'; ++i) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            ++i;
        }
        value += json[i];
    }
    return value;
}

int EditorCommand(int argc, char** argv) {
    unsigned process = 0;
    std::string project;
    std::string prefix;
    std::string author = "ai";
    bool json = false;
    bool list = false;
    int at = 2;
    for (; at < argc && std::strncmp(argv[at], "--", 2) == 0; ++at) {
        const std::string option = argv[at];
        const bool has_value = at + 1 < argc;
        if (option == "--json") {
            json = true;
        } else if (option == "--list") {
            list = true;
        } else if (option == "--pid" && has_value) {
            process = static_cast<unsigned>(std::strtoul(argv[++at], nullptr, 10));
        } else if (option == "--project" && has_value) {
            std::error_code ec;
            project = std::filesystem::absolute(argv[++at], ec).lexically_normal().string();
        } else if (option == "--author" && has_value) {
            author = argv[++at];
        } else if (option == "--series" && has_value) {
            prefix = std::string("@series=") + argv[++at] + " ";
        } else {
            std::fprintf(stderr, "poligon: unknown option or missing value: %s\n", option.c_str());
            return 2;
        }
    }
    const std::vector<unsigned> editors = poligon::FindEditors();
    bool ok = false;
    std::string answer;
    if (list || !project.empty()) {
        std::vector<unsigned> of_project;
        for (const unsigned editor : editors) {
            if (!poligon::SendToEditor(editor, "@author=" + author + " editor.info", true, ok, answer) || !ok) {
                continue;
            }
            const std::string its = JsonMember(answer, "project");
            if (list) {
                std::printf("%u  %s  %s\n", editor, its.empty() ? "(no project)" : its.c_str(), JsonMember(answer, "level").c_str());
            }
            std::error_code ec;
            if (!project.empty() && std::filesystem::equivalent(its, project, ec)) {
                of_project.push_back(editor);
            }
        }
        if (list) {
            return 0;
        }
        if (of_project.size() == 1) {
            process = of_project[0];
        } else if (process == 0) {
            std::fprintf(stderr, "poligon: %d editors have %s open\n", static_cast<int>(of_project.size()), project.c_str());
            return 2;
        }
    }
    if (at == argc) {
        std::fprintf(stderr, "poligon: no command (\"describe\" lists them)\n");
        return 2;
    }
    if (process == 0) {
        if (editors.size() != 1) {
            std::fprintf(stderr, editors.empty() ? "poligon: no editor is running\n" : "poligon: several editors are running: choose by --pid or --project (editor-command --list)\n");
            return 2;
        }
        process = editors[0];
    }
    // The arguments back into a command's text: a value of the command line is taken as it is.
    poligon::CommandCall call;
    call.name = argv[at++];
    for (; at < argc; ++at) {
        const std::string argument = argv[at];
        const size_t equals = argument.find('=');
        if (equals == std::string::npos || equals == 0) {
            std::fprintf(stderr, "poligon: \"%s\" is not NAME=VALUE\n", argument.c_str());
            return 2;
        }
        call.arguments[argument.substr(0, equals)] = argument.substr(equals + 1);
    }
    if (!poligon::SendToEditor(process, "@author=" + author + " " + prefix + poligon::FormatCommand(call), json, ok, answer)) {
        std::fprintf(stderr, "poligon: %s\n", answer.c_str());
        return 2;
    }
    std::fprintf(ok || json ? stdout : stderr, "%s\n", answer.c_str());
    return ok ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && argc <= 4 && std::strcmp(argv[1], "new") == 0) {
        return NewProject(argc, argv);
    }
    if (argc >= 2 && std::strcmp(argv[1], "release") == 0) {
        return Release(argc, argv);
    }
    if (argc >= 2 && std::strcmp(argv[1], "editor-command") == 0) {
        return EditorCommand(argc, argv);
    }
    if (argc == 2 && std::strcmp(argv[1], "--version") == 0) {
        return PrintVersion();
    }
    if (argc >= 2 && argc <= 3 && std::strcmp(argv[1], "engines") == 0 && (argc == 2 || std::strcmp(argv[2], "--json") == 0)) {
        return ListEngines(argc == 3);
    }
    if (argc == 2 && std::strcmp(argv[1], "install") == 0) {
        return Install();
    }
    if (argc >= 2 && argc <= 4 && std::strcmp(argv[1], "engine") == 0) {
        bool json = false;
        std::string project;
        for (int i = 2; i < argc; ++i) {
            if (std::strcmp(argv[i], "--json") == 0) {
                json = true;
            } else {
                project = argv[i];
            }
        }
        return ShowEngine(project, json);
    }
    if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "engine-folder") == 0) {
        return EngineFolderCommand(argv[2], argc == 4 ? argv[3] : "");
    }
    if (argc >= 3 && std::strcmp(argv[1], "upgrade") == 0) {
        return Upgrade(argc, argv);
    }
    std::fprintf(stderr,
                 "usage: poligon new FOLDER [NAME]\n"
                 "       poligon release [PROJECT] [--folder FOLDER] [--preset NAME] [--ticks N] [--no-test] [--zip] [--json]\n"
                 "       poligon editor-command [--pid N] [--project FILE] [--author NAME] [--series NAME] [--json] COMMAND [NAME=VALUE ...]\n"
                 "       poligon editor-command --list\n"
                 "       poligon --version\n"
                 "       poligon engines [--json]\n"
                 "       poligon install\n"
                 "       poligon engine [PROJECT] [--json]\n"
                 "       poligon engine-folder PATH|off [PROJECT]\n"
                 "       poligon upgrade VERSION [PROJECT] [--no-test] [--json]\n");
    return 2;
}
