// The game's code in the editor: built in the background, loaded and exchanged, new scripts, Play.
#include "editor_app.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

#include "json_writer.h"
#include "poligon/core/version.h"
#include "poligon/editor/project_template.h"
#include "script_template.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace poligon {

namespace {

namespace fs = std::filesystem;
using R = CommandResult;

CommandParameter Argument(const std::string& name, const std::string& type, const std::string& description, bool required = false,
                          const std::string& initial = "") {
    CommandParameter parameter;
    parameter.name = name;
    parameter.type = type;
    parameter.description = description;
    parameter.required = required;
    parameter.initial = initial;
    return parameter;
}

const char* StateName(BuildRunner::State state) {
    switch (state) {
    case BuildRunner::State::Idle:
        return "none";
    case BuildRunner::State::Running:
        return "running";
    case BuildRunner::State::Succeeded:
        return "succeeded";
    case BuildRunner::State::Failed:
        return "failed";
    case BuildRunner::State::Stopped:
        return "stopped";
    }
    return "";
}

std::string FormatMessage(const BuildMessage& message) {
    std::string text = message.file;
    if (message.line > 0) {
        text += ":" + std::to_string(message.line) + (message.column > 0 ? ":" + std::to_string(message.column) : "");
    }
    return text + (text.empty() ? "" : ": ") + (message.is_error ? "error " : "warning ") + message.code + ": " + message.text;
}

// A program by name on the PATH; empty when there is none.
std::string FindOnPath(const char* name) {
    char path[MAX_PATH] = {};
    return SearchPathA(nullptr, name, nullptr, MAX_PATH, path, nullptr) > 0 ? path : "";
}

} // namespace

// --- The code in a text editor ---

bool EditorApp::OpenFile(const std::string& file, int line_number, std::string& error) const {
    const std::string path = fs::path(file).is_absolute() || project_.folder.empty() ? file : (fs::path(project_.folder) / file).string();
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || path.find('"') != std::string::npos) {
        error = "there is no file " + path;
        return false;
    }
    const std::string line = std::to_string(std::max(1, line_number));
    char* given = nullptr;
    size_t size = 0;
    _dupenv_s(&given, &size, "POLIGON_CODE_EDITOR");
    std::string command = given != nullptr ? given : "";
    std::free(given);
    if (command.empty()) {
        const std::string code = FindOnPath("code.cmd");
        // With the project's folder, or VS Code finds neither the headers nor the other scripts.
        std::string folder = project_.folder.empty() ? "" : fs::absolute(project_.folder, ec).lexically_normal().generic_string();
        if (folder.size() > 1 && folder.back() == '/') {
            folder.pop_back();
        }
        command = code.empty() ? "notepad.exe \"{file}\"" : "cmd.exe /d /s /c \"\"" + code + "\" " + (folder.empty() ? "" : "\"" + folder + "\" ") + "-g \"{file}:{line}\"\"";
    }
    for (const auto& [mark, value] : {std::make_pair(std::string("{file}"), path), std::make_pair(std::string("{line}"), line)}) {
        for (size_t at = command.find(mark); at != std::string::npos; at = command.find(mark, at + value.size())) {
            command.replace(at, mark.size(), value);
        }
    }
    STARTUPINFOA start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION process{};
    if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process)) {
        error = "cannot start " + command;
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

std::string EditorApp::FindScript(const std::string& component) const {
    const std::string path = project_.folder.empty() ? "" : (fs::path(project_.folder) / "src" / "scripts" / (ScriptFileName(component) + ".cpp")).string();
    std::error_code ec;
    return fs::is_regular_file(path, ec) ? path : "";
}

// --- The module ---

std::string EditorApp::GetModulePath() const {
    return project_.GetPath(project_.module);
}

bool EditorApp::LoadModule(std::string& error) {
    const std::string path = GetModulePath();
    const std::string copies = (fs::path(data_folder_) / "modules").string();
    // The new one first: when it cannot be loaded, the old one goes on.
    std::unique_ptr<LoadedGameModule> loaded = LoadedGameModule::Load(path, copies, error);
    if (loaded == nullptr) {
        return false;
    }
    commands_.EndLive();
    // A running game is of the old code: it goes on from its text with the new one.
    PlayStart kept;
    const bool playing = KeepPlay(kept);
    StopSession();
    thumbnails_.SetComponents(nullptr);
    left_out_.clear();
    const auto register_components = loaded->Get().register_components;
    document_.ExchangeComponents(
        [&] {
            module_.reset();
            module_ = std::move(loaded);
        },
        register_components, left_out_);
    thumbnails_.SetComponents(register_components);
    thumbnails_.Clear();
    for (const std::string& line : left_out_) {
        Say("left out of the level, the code does not know it: " + line, true);
    }
    if (playing) {
        GoOnPlaying(kept);
    }
    return true;
}

// Whether the project has a module that must be built before its levels can be read.
bool EditorApp::NeedsBuild() const {
    return !project_.module.empty() && module_ == nullptr;
}

bool EditorApp::StartBuild(std::string& error) {
    if (!engine_moved_to_.empty()) {
        error = "the project is on Poligon " + engine_moved_to_ + " now, and this editor is " + GetEngineVersionString() +
                ": open the project again (its version's editor takes over)";
        return false;
    }
    if (project_.module.empty()) {
        error = project_.path.empty() ? "no project is open" : "the project has no module (a line \"module\" in " + project_.path + ")";
        return false;
    }
    const std::string target = fs::path(project_.module).stem().string();
    if (!IsProjectName(target)) {
        error = "\"" + project_.module + "\" cannot be a module's name";
        return false;
    }
    WriteCodeEditorFiles(project_.folder, project_.build);
    if (!builder_.Start(project_.folder, project_.GetPath(project_.build), "dev", target)) {
        error = "a build is running";
        return false;
    }
    return true;
}

// After a build ended: the new code is loaded, and what waited for it goes on.
void EditorApp::FinishBuild() {
    build_error_.clear();
    const std::function<void()> then = std::move(after_build_);
    after_build_ = nullptr;
    int errors = 0;
    int warnings = 0;
    build_messages_ = builder_.GetMessages();
    for (const BuildMessage& message : build_messages_) {
        ++(message.is_error ? errors : warnings);
    }
    char seconds[32];
    std::snprintf(seconds, sizeof(seconds), "%.1f s", builder_.GetSeconds());
    if (builder_.GetState() == BuildRunner::State::Stopped) {
        Say("build: stopped");
        return;
    }
    if (builder_.GetState() == BuildRunner::State::Failed) {
        std::string text = "build: failed after " + std::string(seconds) + ", " + std::to_string(errors) + (errors == 1 ? " error" : " errors");
        for (const BuildMessage& message : build_messages_) {
            text += "\n" + FormatMessage(message);
        }
        if (errors == 0) {
            const std::string output = builder_.GetOutput();
            text += "\n" + output.substr(output.size() > 1500 ? output.size() - 1500 : 0);
        }
        Say(text, true);
        closed_windows_.erase("Problems");
        focus_window_ = "Problems";
        return;
    }
    // Loaded again only when the file is another one.
    std::error_code ec;
    const fs::file_time_type time = fs::last_write_time(GetModulePath(), ec);
    const bool changed = module_ == nullptr || time != module_time_;
    if (changed && !LoadModule(build_error_)) {
        Say("build: " + build_error_, true);
        return;
    }
    module_time_ = time;
    Say("build: done in " + std::string(seconds) + (warnings > 0 ? ", " + std::to_string(warnings) + " warnings" : "") + (changed ? ", the code is loaded" : ", nothing changed"));
    if (!pending_level_.empty()) {
        const std::string path = std::move(pending_level_);
        pending_level_.clear();
        std::string error;
        if (document_.Open(path, error)) {
            LevelChanged();
        } else {
            Say(error, true);
            document_.New();
        }
    }
    if (then) {
        then();
    }
}

void EditorApp::FillBuildResult(CommandResult& result) const {
    JsonWriter json;
    json.BeginObject().Key("state").Text(StateName(builder_.GetState())).Key("seconds").Number(builder_.GetSeconds());
    json.Key("module_loaded").Bool(module_ != nullptr).Key("left_out").Texts(left_out_);
    for (const bool is_error : {true, false}) {
        json.Key(is_error ? "errors" : "warnings").BeginArray();
        for (const BuildMessage& message : build_messages_) {
            if (message.is_error == is_error) {
                json.BeginObject().Key("file").Text(message.file).Key("line").Integer(message.line).Key("column").Integer(message.column);
                json.Key("code").Text(message.code).Key("text").Text(message.text).EndObject();
            }
        }
        json.EndArray();
    }
    json.EndObject();
    result.data = json.GetText();
    if (builder_.IsRunning()) {
        result.message = "building";
        return;
    }
    if (builder_.GetState() == BuildRunner::State::Succeeded && build_error_.empty()) {
        char text[64];
        std::snprintf(text, sizeof(text), "built in %.1f s", builder_.GetSeconds());
        result.message = text;
        return;
    }
    if (builder_.GetState() == BuildRunner::State::Idle) {
        result.message = "nothing was built yet";
        return;
    }
    result.Fail(build_error_.empty() ? std::string("the build ") + StateName(builder_.GetState()) : build_error_);
    for (const BuildMessage& message : build_messages_) {
        if (message.is_error) {
            result.error.reason = message.code + ": " + message.text;
            result.error.file = message.file;
            result.error.line = message.line;
            break;
        }
    }
    if (builder_.GetState() == BuildRunner::State::Failed && result.error.file.empty() && build_messages_.empty()) {
        const std::string output = builder_.GetOutput();
        result.error.reason += ": " + output.substr(output.size() > 1500 ? output.size() - 1500 : 0);
    }
}

// Blocks until the build has ended: without a window, and in scripts.
void EditorApp::WaitForBuild() {
    while (builder_.IsRunning()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (builder_.TakeFinished()) {
        FinishBuild();
    }
}

// The level of the project, once its components are known.
void EditorApp::OpenAfterBuild(const std::string& level) {
    pending_level_ = level;
    std::string error;
    Say("building the game's code first");
    if (!StartBuild(error)) {
        Say(error, true);
    }
}

bool EditorApp::StartGame(std::string& error) {
    std::error_code ec;
    if (document_.IsPrefab()) {
        error = "a prefab is open: go back to a level (prefab.close)";
        return false;
    }
    // The game reads what is cooked: shaders too.
    std::vector<ShaderFile> outdated;
    for (const ShaderFile& shader : shader_builder_.List()) {
        if (shader_builder_.IsOutdated(shader)) {
            outdated.push_back(shader);
        }
    }
    shader_builder_.Wait();
    std::string shader_error;
    if (!outdated.empty() && shader_builder_.Start(outdated, shader_error)) {
        shader_builder_.Wait();
    }
    const std::string base = document_.GetPath().empty() ? LevelPath("untitled") : document_.GetPath();
    const std::string play_path = base.substr(0, base.rfind('.')) + ".play.level";
    std::string play_text = document_.GetText();
    // What the level names that is not saved yet (its strokes, its lakes) goes beside the copy too, as NAME.play.EXT.
    for (const auto& [name, held] : document_.GetLevel().held_files) {
        const fs::path original(name);
        const std::string copy = (original.parent_path() / (original.stem().string() + ".play" + original.extension().string())).generic_string();
        std::ofstream(fs::path(play_path).parent_path() / copy, std::ios::binary) << held;
        for (const std::string word : {"strokes ", "land.water "}) {
            const size_t at = play_text.find("\n" + word + name + "\n");
            if (at != std::string::npos) {
                play_text.replace(at, word.size() + name.size() + 2, "\n" + word + copy + "\n");
            }
        }
    }
    std::ofstream(play_path, std::ios::binary) << play_text;
    std::vector<std::string> arguments;
    std::string program = config_.game_program;
    if (!project_.module.empty()) {
        // The module in a program of its own, beside this one.
        program = (fs::path(program_).parent_path() / "poligon_game_host.exe").string();
        arguments.push_back(GetModulePath());
    }
    if (program.empty()) {
        error = "no game is named (the project's game or module, or --game)";
        return false;
    }
    if (!fs::exists(program, ec)) {
        error = program + " is not there: build the game first";
        return false;
    }
    arguments.insert(arguments.end(), config_.game_arguments.begin(), config_.game_arguments.end());
    arguments.insert(arguments.end(), {"--level", play_path});
    if (!config_.land_folder.empty() && !document_.GetLevel().world.empty()) {
        arguments.insert(arguments.end(), {"--land", config_.land_folder});
    }
    if (!StartProgram(program, arguments)) {
        error = "cannot start " + program;
        return false;
    }
    return true;
}

// --- Commands ---

void EditorApp::AddBuildCommands() {
    const CommandParameter wait = Argument("wait", "bool", "1: answers when it has ended", false, "1 from another program, 0 in the window");
    // Waits here (without a window, in a script), or has the answer wait (from another program).
    const auto finish = [this](const CommandCall& call, R& result) {
        const bool from_outside = answering_;
        if (!call.GetBool("wait", from_outside || headless_ || call.author == "script")) {
            result.message = "building";
            return;
        }
        if (from_outside) {
            answer_after_build_ = true;
            return;
        }
        WaitForBuild();
        FillBuildResult(result);
    };
    commands_.Add({"build.run", "Build", "Builds the game's code and loads it; the level stays. Errors are data, and in the Problems window.", CommandKind::File, {wait}, "Ctrl+B",
                   [this, finish](CommandCall& call, R& result) {
                       std::string error;
                       if (!StartBuild(error)) {
                           result.Fail(error);
                           return;
                       }
                       finish(call, result);
                   }});
    commands_.Add({"build.stop", "Stop build", "Stops the build that is running.", CommandKind::File, {}, "", [this](CommandCall&, R& result) {
                       if (!builder_.IsRunning()) {
                           result.Fail("no build is running");
                           return;
                       }
                       builder_.Stop();
                   }});
    commands_.Add({"build.status", "Build's state", "Whether a build is running, and the errors and warnings of the last one.", CommandKind::Query, {}, "",
                   [this](CommandCall&, R& result) {
                       R status;
                       FillBuildResult(status);
                       result.data = status.data;
                       result.message = status.ok ? status.message : StateName(builder_.GetState());
                       for (const BuildMessage& message : build_messages_) {
                           result.message += "\n" + FormatMessage(message);
                       }
                   }});
    commands_.Add({"build.output", "Build's output", "All the last build wrote.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       result.message = builder_.GetOutput();
                       result.data = JsonText(result.message);
                   }});
    commands_.Add({"script.new", "New script", "Makes a script: a component and a system in src/scripts, called from src/scripts.cpp.", CommandKind::File,
                   {Argument("name", "text", "the component's name: letters and digits, beginning with a capital", true),
                    Argument("entity", "entity", "gets the component once it is built", false, "none"),
                    Argument("build", "bool", "0: only makes the files", false, "1"), wait},
                   "", [this, finish](CommandCall& call, R& result) {
                       if (project_.folder.empty()) {
                           result.Fail("no project is open");
                           return;
                       }
                       const std::string entity = call.Get("entity");
                       if (!entity.empty() && !document_.FindEntity(entity)) {
                           result.Fail("no entity \"" + entity + "\"");
                           result.error.argument = "entity";
                           return;
                       }
                       const bool build = call.GetBool("build", true);
                       std::string error;
                       if (build && builder_.IsRunning()) {
                           result.Fail("a build is running");
                           return;
                       }
                       std::string header;
                       std::string source;
                       const std::string name = call.Get("name");
                       if (!CreateScript(project_.folder, name, header, source, error)) {
                           result.Fail(error);
                           result.error.argument = "name";
                           return;
                       }
                       result.message = "made " + source;
                       result.data = JsonWriter().BeginObject().Key("header").Text(header).Key("source").Text(source).EndObject().GetText();
                       // Who sits at the editor goes on in the code.
                       if (call.author == "person" && !OpenFile(source, 1, error)) {
                           Say(error, true);
                       }
                       if (!build) {
                           return;
                       }
                       if (!StartBuild(error)) {
                           result.Fail(error);
                           return;
                       }
                       if (!entity.empty()) {
                           const std::string author = call.author;
                           after_build_ = [this, entity, name, author] {
                               CommandCall add;
                               add.name = "component.add";
                               add.arguments = {{"entity", entity}, {"component", name}};
                               add.author = author;
                               commands_.Run(add);
                           };
                       }
                       finish(call, result);
                   }});
    commands_.Add({"script.open", "Open the script", "Opens a script's code in a text editor, as files.open does.", CommandKind::View,
                   {Argument("name", "text", "the component's name", true)}, "", [this](CommandCall& call, R& result) {
                       const std::string path = FindScript(call.Get("name"));
                       std::string error;
                       if (path.empty()) {
                           result.Fail("no script of the project is named \"" + call.Get("name") + "\"");
                           result.error.argument = "name";
                       } else if (!OpenFile(path, 1, error)) {
                           result.Fail(error);
                       }
                   }});
    commands_.Add({"files.open", "Open file", "Opens a file in a text editor, at a line. VS Code when it is installed, or the command in POLIGON_CODE_EDITOR ({file} and {line} in it); else Notepad.",
                   CommandKind::View, {Argument("path", "path", "the file", true), Argument("line", "integer", "the line", false, "1")}, "", [this](CommandCall& call, R& result) {
                       std::string error;
                       if (!OpenFile(call.Get("path"), static_cast<int>(call.GetNumber("line", 1)), error)) {
                           result.Fail(error);
                           result.error.argument = "path";
                       }
                   }});
    commands_.Add({"play.run", "Play in a window of its own", "Builds the game's code and starts the game as a program of its own with the level as it is here (saved beside it as NAME.play.level).", CommandKind::File, {wait}, "Ctrl+F5",
                   [this, finish](CommandCall& call, R& result) {
                       std::string error;
                       if (project_.module.empty()) {
                           if (!StartGame(error)) {
                               result.Fail(error);
                           } else {
                               result.message = "started";
                           }
                           return;
                       }
                       if (!StartBuild(error)) {
                           result.Fail(error);
                           return;
                       }
                       after_build_ = [this] {
                           std::string failed;
                           if (StartGame(failed)) {
                               Say("play: started");
                           } else {
                               build_error_ = failed;
                               Say("play: " + failed, true);
                           }
                       };
                       finish(call, result);
                   }});
}

// --- The Problems window ---

void EditorApp::ProblemsWindow() {
    ui_.SmallButton("build.run");
    ImGui::SameLine();
    if (builder_.IsRunning()) {
        ui_.SmallButton("build.stop");
        ImGui::SameLine();
        ImGui::TextDisabled("building...");
    } else if (project_.module.empty()) {
        ImGui::TextDisabled("the project has no module to build");
    } else {
        ImGui::TextDisabled("%s", builder_.GetState() == BuildRunner::State::Idle ? "" : StateName(builder_.GetState()));
    }
    for (size_t i = 0; i < build_messages_.size(); ++i) {
        const BuildMessage& message = build_messages_[i];
        const std::string file = message.file.empty() ? std::string() : fs::path(message.file).filename().string() + ":" + std::to_string(message.line) + "  ";
        const std::string label = file + message.code + "  " + message.text + "##problem" + std::to_string(i);
        ImGui::PushStyleColor(ImGuiCol_Text, message.is_error ? ImVec4(1.0f, 0.35f, 0.3f, 1.0f) : ImVec4(1.0f, 0.8f, 0.3f, 1.0f));
        if (message.file.empty()) {
            ImGui::TextWrapped("%s  %s", message.code.c_str(), message.text.c_str());
        } else {
            ui_.Selectable("files.open", {{"path", message.file}, {"line", std::to_string(message.line)}}, label.c_str(), false);
        }
        ImGui::PopStyleColor();
    }
    if (shader_builder_.IsRunning() || !shader_messages_.empty()) {
        ImGui::SeparatorText(shader_builder_.IsRunning() ? "Shaders (building...)" : "Shaders");
    }
    for (size_t i = 0; i < shader_messages_.size(); ++i) {
        const BuildMessage& message = shader_messages_[i];
        ImGui::PushStyleColor(ImGuiCol_Text, message.is_error ? ImVec4(1.0f, 0.35f, 0.3f, 1.0f) : ImVec4(1.0f, 0.8f, 0.3f, 1.0f));
        if (message.file.empty()) {
            ImGui::TextWrapped("%s", message.text.c_str());
        } else {
            const std::string label = fs::path(message.file).filename().string() + ":" + std::to_string(message.line) + "  " + message.text + "##shader" + std::to_string(i);
            ui_.Selectable("files.open", {{"path", message.file}, {"line", std::to_string(message.line)}}, label.c_str(), false);
        }
        ImGui::PopStyleColor();
    }
    ImGui::SeparatorText("Level");
    ui_.SmallButton("level.check");
    if (level_checked_ && level_problems_.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("nothing wrong was found");
    }
    for (size_t i = 0; i < level_problems_.size(); ++i) {
        const LevelProblem& problem = level_problems_[i];
        const std::string label = problem.where + "  " + problem.text + "##level" + std::to_string(i);
        ImGui::PushStyleColor(ImGuiCol_Text, problem.is_error ? ImVec4(1.0f, 0.35f, 0.3f, 1.0f) : ImVec4(1.0f, 0.8f, 0.3f, 1.0f));
        if (document_.FindEntity(problem.where)) {
            ui_.Selectable("selection.set", {{"entity", problem.where}}, label.c_str(), false);
        } else {
            ImGui::TextWrapped("%s  %s", problem.where.c_str(), problem.text.c_str());
        }
        ImGui::PopStyleColor();
    }
}

} // namespace poligon
