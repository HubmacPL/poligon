// The command line of Poligon.
//   poligon new FOLDER [NAME]
//       makes a new game project (docs/en/project.md): its project file, a first level and prefab, the
//       game's and its editor's C++ sources and CMake files, ready to build. NAME is FOLDER's last part
//       when left out.
//   poligon editor-command [--pid N] [--project FILE] [--author NAME] [--series NAME] [--json] COMMAND [NAME=VALUE ...]
//       runs a command in an editor that is running on this machine (docs/en/editor.md, Commands) and
//       prints what it answers. --pid and --project choose among several. The author is "ai" when left
//       out. Exit code: 0 done, 1 the command failed, 2 no editor, or a wrong command line.
//   poligon editor-command --list
//       the editors running: process, project, level.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "poligon/editor/commands.h"
#include "poligon/editor/connection.h"
#include "poligon/editor/project_template.h"
#include "poligon/scene/project.h"

namespace {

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
    if (argc >= 2 && std::strcmp(argv[1], "editor-command") == 0) {
        return EditorCommand(argc, argv);
    }
    std::fprintf(stderr,
                 "usage: poligon new FOLDER [NAME]\n"
                 "       poligon editor-command [--pid N] [--project FILE] [--author NAME] [--series NAME] [--json] COMMAND [NAME=VALUE ...]\n"
                 "       poligon editor-command --list\n");
    return 2;
}
