// A game moved to another version of Poligon (poligon/editor/upgrade.h). The work is done elsewhere: the
// shader builder, CookAssets, BuildRunner (CMake, ctest); this switches the project and reads what came out.
#include "poligon/editor/upgrade.h"

#include <chrono>
#include <filesystem>
#include <sstream>
#include <thread>

#include "build_runner.h"
#include "json_writer.h"
#include "poligon/assets/cooking.h"
#include "poligon/core/binary_io.h"
#include "poligon/editor/engine_versions.h"
#include "poligon/scene/project.h"
#include "shader_builder.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;

void Wait(const BuildRunner& runner) {
    while (runner.IsRunning()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

std::string Tail(const std::string& text) {
    return text.size() > 1500 ? text.substr(text.size() - 1500) : text;
}

class Upgrader {
public:
    Upgrader(const UpgradeSettings& settings, const std::function<void(const std::string&)>& say, UpgradeReport& report)
        : settings_(settings), say_(say), report_(report) {}

    bool Run() {
        if (!Check() || !Switch()) {
            return false;
        }
        BuildShaders();
        Cook();
        if (Build() && settings_.test) {
            Test();
        }
        report_.ok = report_.built && report_.to_do.empty();
        if (report_.ok) {
            say_("the game is on Poligon " + report_.to + ": built" + (settings_.test ? ", every test passed" : ""));
        } else {
            say_("the game is on Poligon " + report_.to + ", with " + std::to_string(report_.to_do.size()) + " to fix (back: poligon upgrade " +
                 (report_.from.empty() ? std::string("VERSION") : report_.from) + ")");
        }
        return report_.ok;
    }

private:
    bool Refuse(const std::string& error) {
        report_.error = error;
        return false;
    }

    void Problem(const std::string& what) {
        if (report_.error.empty()) {
            report_.error = what;
        }
        report_.to_do.push_back(what);
    }

    // Nothing is changed before everything needed is there.
    bool Check() {
        std::string error;
        if (!LoadProject(settings_.project, project_, error)) {
            return Refuse(error);
        }
        if (!IsEngineVersion(settings_.version)) {
            return Refuse("\"" + settings_.version + "\" is no version of Poligon (three numbers: 0.3.0)");
        }
        report_.to = settings_.version;
        EngineFolder from;
        bool pinned = false;
        std::string from_error;
        if (ResolveProjectEngine(project_, from, pinned, from_error) && pinned) {
            report_.from = from.version;
            report_.from_folder = from.folder;
        } else {
            report_.from = project_.engine;  // named, but not there any more
        }
        const fs::path folder = fs::path(GetEnginesFolder()) / settings_.version;
        if (!ReadEngineFolder(folder.string(), target_) || target_.version != settings_.version) {
            return Refuse("Poligon " + settings_.version + " is not installed in " + GetEnginesFolder() + " (installed: " + ListInstalledEngineNames() + ")");
        }
        report_.to_folder = target_.folder;
        return true;
    }

    bool Switch() {
        say_("moving " + project_.name + " from Poligon " + (report_.from.empty() ? std::string("(not named)") : report_.from) + " to " + report_.to);
        std::string error;
        const std::string path = project_.path;  // LoadProject writes over project_
        if (!SetProjectLine(path, "engine", settings_.version, error) || !SetProjectLine(path, "engine_folder", "", error) || !LoadProject(path, project_, error)) {
            return Refuse(error);
        }
        report_.switched = true;
        bool changed = false;
        if (!WriteProjectPresets(project_, target_.folder, changed, error)) {
            Problem(error);
        }
        return true;
    }

    void Take(const std::vector<BuildMessage>& messages) {
        for (const BuildMessage& message : messages) {
            report_.messages.push_back({message.is_error, message.file, message.line, message.column, message.code, message.text});
            if (message.is_error) {
                Problem((message.file.empty() ? std::string() : message.file + "(" + std::to_string(message.line) + "): ") + message.code +
                        (message.code.empty() ? "" : ": ") + message.text);
            }
        }
    }

    // Every shader of the game anew: they include the engine's files.
    void BuildShaders() {
        ShaderBuilder builder(project_, settings_.program, (fs::path(project_.folder) / ".poligon_editor" / "shaders").string());
        const std::vector<ShaderFile> shaders = builder.List();
        if (shaders.empty()) {
            return;
        }
        say_("building " + std::to_string(shaders.size()) + (shaders.size() == 1 ? " shader" : " shaders"));
        std::string error;
        if (!builder.Start(shaders, error)) {
            Problem(error);
            return;
        }
        builder.Wait();
        std::vector<std::string> built;
        std::vector<BuildMessage> messages;
        builder.TakeFinished(built, messages);
        report_.shaders_built = static_cast<int>(built.size());
        Take(messages);
    }

    // What the new cooker makes otherwise (its version, kCookVersion, is in what it checks).
    void Cook() {
        const std::string list_path = project_.GetPath(project_.asset_list);
        std::error_code ec;
        if (list_path.empty() || !fs::exists(list_path, ec)) {
            return;
        }
        say_("cooking assets");
        AssetList assets;
        std::string error;
        if (!LoadAssetList(list_path.c_str(), assets, error)) {
            Problem(list_path + ": " + error);
            return;
        }
        const std::string cooked_folder = project_.GetPath(project_.cooked);
        fs::create_directories(cooked_folder, ec);
        const CookReport cooked = CookAssets(assets, list_path.c_str(), project_.GetPath(project_.asset_sources).c_str(), cooked_folder.c_str());
        report_.assets_cooked = cooked.cooked;
        for (const std::string& problem : cooked.errors) {
            report_.messages.push_back({true, list_path, 0, 0, "asset", problem});
            Problem(list_path + ": " + problem);
        }
    }

    bool Build() {
        say_("building the game");
        BuildRunner builder;
        builder.Start(project_.folder, project_.GetPath(project_.build), "dev", "all");
        Wait(builder);
        Take(builder.GetMessages());
        report_.built = builder.GetState() == BuildRunner::State::Succeeded;
        if (!report_.built && report_.to_do.empty()) {
            Problem("the build failed: " + Tail(builder.GetOutput()));
        }
        return report_.built;
    }

    void Test() {
        say_("running the game's tests");
        const fs::path build = project_.GetPath(project_.build);
        const fs::path hashes = build / "poligon_tests";
        std::error_code ec;
        fs::remove_all(hashes, ec);
        BuildRunner tests;
        // Through cmd, which finds ctest on the compiler environment's PATH.
        tests.StartProgram(project_.folder, "cmd.exe /d /s /c \"ctest --test-dir \"" + build.string() + "\" --output-on-failure\"");
        Wait(tests);
        const std::string output = tests.GetOutput();
        std::istringstream lines(output);
        for (std::string line; std::getline(lines, line);) {
            const size_t at = line.find(" Test ");
            const size_t colon = line.find(": ", at == std::string::npos ? line.size() : at);
            if (at == std::string::npos || colon == std::string::npos || line.find('#', at) > colon) {
                continue;
            }
            UpgradeTest test;
            test.name = line.substr(colon + 2, line.find(' ', colon + 2) - colon - 2);
            test.passed = line.find("Passed", colon) != std::string::npos;
            std::string text;
            if (ReadFileText((hashes / (test.name + ".txt")).string(), text)) {
                std::istringstream values(text);
                for (std::string value; std::getline(values, value);) {
                    while (!value.empty() && value.back() == '\r') {
                        value.pop_back();
                    }
                    if (value.compare(0, 6, "saved ") == 0) {
                        test.hash_before = value.substr(6);
                    } else if (value.compare(0, 9, "measured ") == 0) {
                        test.hash_after = value.substr(9);
                    }
                }
            }
            report_.tests.push_back(test);
            if (!test.passed) {
                if (!test.hash_before.empty() && !test.hash_after.empty() && test.hash_before != test.hash_after) {
                    Problem("test " + test.name + ": the state hash is " + test.hash_after + ", " + test.hash_before +
                            " was saved; if the change is meant: cmake --build build --target " + project_.name + "_update_expected");
                } else {
                    Problem("test " + test.name + " failed: ctest --test-dir build -R " + test.name + " --output-on-failure");
                }
            }
        }
        if (tests.GetState() != BuildRunner::State::Succeeded && report_.to_do.empty()) {
            Problem("the tests did not run: " + Tail(output));
        }
    }

    const UpgradeSettings& settings_;
    const std::function<void(const std::string&)>& say_;
    UpgradeReport& report_;
    Project project_;
    EngineFolder target_;
};

} // namespace

bool UpgradeProject(const UpgradeSettings& settings, const std::function<void(const std::string&)>& say, UpgradeReport& report) {
    report = UpgradeReport();
    return Upgrader(settings, say, report).Run();
}

std::string UpgradeReportToJson(const UpgradeReport& report) {
    JsonWriter json;
    json.BeginObject().Key("ok").Bool(report.ok).Key("switched").Bool(report.switched).Key("error").Text(report.error);
    json.Key("from").Text(report.from).Key("from_folder").Text(report.from_folder).Key("to").Text(report.to).Key("to_folder").Text(report.to_folder);
    json.Key("built").Bool(report.built).Key("assets_cooked").Integer(report.assets_cooked).Key("shaders_built").Integer(report.shaders_built);
    json.Key("errors").BeginArray();
    for (const ReleaseMessage& message : report.messages) {
        if (message.is_error) {
            json.BeginObject().Key("file").Text(message.file).Key("line").Integer(message.line).Key("column").Integer(message.column);
            json.Key("code").Text(message.code).Key("text").Text(message.text).EndObject();
        }
    }
    json.EndArray().Key("tests").BeginArray();
    for (const UpgradeTest& test : report.tests) {
        json.BeginObject().Key("name").Text(test.name).Key("passed").Bool(test.passed).Key("hash_before").Text(test.hash_before);
        json.Key("hash_after").Text(test.hash_after).Key("hash_changed").Bool(!test.hash_before.empty() && test.hash_before != test.hash_after).EndObject();
    }
    json.EndArray().Key("failed_tests").BeginArray();
    for (const UpgradeTest& test : report.tests) {
        if (!test.passed) {
            json.Text(test.name);
        }
    }
    json.EndArray().Key("to_do").Texts(report.to_do).EndObject();
    return json.GetText();
}

} // namespace poligon
