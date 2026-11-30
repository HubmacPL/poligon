// The project's settings and the game's release. A release is made by "poligon release", a program of its
// own: what a command line makes and what the editor makes is the same, and the window goes on meanwhile.
#include "editor_app.h"

#include <algorithm>
#include <cstdio>
#include <thread>

#include "json_writer.h"
#include "poligon/editor/release.h"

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

// The last line of `text` that begins with `start`, without it.
std::string FindLastLine(const std::string& text, const std::string& start) {
    size_t at = text.rfind("\n" + start);
    if (at != std::string::npos) {
        at += 1;
    } else if (text.compare(0, start.size(), start) == 0) {
        at = 0;
    } else {
        return std::string();
    }
    at += start.size();
    return text.substr(at, text.find('\n', at) - at);
}

} // namespace

std::string EditorApp::GetReleaseStep() const {
    return FindLastLine(releaser_.GetOutput(), "release: ");
}

void EditorApp::FinishRelease() {
    R result;
    FillReleaseResult(result);
    if (releaser_.GetState() == BuildRunner::State::Failed) {
        build_messages_ = releaser_.GetMessages();
        closed_windows_.erase("Problems");
        focus_window_ = "Problems";
    }
    const bool stopped = releaser_.GetState() == BuildRunner::State::Stopped;
    Say("release: " + (stopped ? std::string("stopped") : result.ok ? result.message : result.error.reason), !result.ok && !stopped);
}

void EditorApp::FillReleaseResult(CommandResult& result) const {
    const std::string output = releaser_.GetOutput();
    const std::string json = FindLastLine(output, "RELEASE ");
    const BuildRunner::State state = releaser_.GetState();
    const std::string step = FindLastLine(output, "release: ");
    const char* name = state == BuildRunner::State::Idle        ? "none"
                       : state == BuildRunner::State::Running   ? "running"
                       : state == BuildRunner::State::Succeeded ? "succeeded"
                       : state == BuildRunner::State::Failed    ? "failed"
                                                                : "stopped";
    JsonWriter writer;
    writer.BeginObject().Key("state").Text(name).Key("step").Text(step).Key("report").Raw(json.empty() ? "null" : json).EndObject();
    result.data = writer.GetText();
    if (state == BuildRunner::State::Running) {
        result.message = step.empty() ? "starting" : step;
    } else if (state == BuildRunner::State::Idle) {
        result.message = "no release was made yet";
    } else if (state == BuildRunner::State::Succeeded) {
        result.message = "made " + FindLastLine(output, "release folder: ");
    } else if (state == BuildRunner::State::Stopped) {
        result.Fail("the release was stopped");
    } else {
        const std::string reason = FindLastLine(output, "poligon: no release: ");
        result.Fail(reason.empty() ? "no release was made: " + output.substr(output.size() > 1500 ? output.size() - 1500 : 0) : reason);
        for (const BuildMessage& message : releaser_.GetMessages()) {
            if (message.is_error) {
                result.error.file = message.file;
                result.error.line = message.line;
                break;
            }
        }
    }
}

void EditorApp::AddReleaseCommands() {
    const auto has_project = [this](R& result) {
        if (project_.path.empty()) {
            result.Fail("no project is open");
        }
        return result.ok;
    };
    commands_.Add({"release.build", "Make a release", "Makes the game's release: cooks, builds the game's program, puts everything a player needs into one folder and plays every level there. As \"poligon release\".",
                   CommandKind::File,
                   {Argument("folder", "path", "where it goes", false, "release/NAME-VERSION-windows-x64 of the project"),
                    Argument("zip", "bool", "an archive of it too", false, "0"), Argument("test", "bool", "0: without playing it", false, "1"),
                    Argument("preset", "text", "the CMake preset that builds it", false, "release, or dev when there is none"),
                    Argument("wait", "bool", "1: answers when it has ended", false, "1 from another program, 0 in the window")},
                   "", [this, has_project](CommandCall& call, R& result) {
                       if (!has_project(result)) {
                           return;
                       }
                       if (document_.IsDirty()) {
                           result.Fail("the level is not saved: a release is made of the files (level.save)");
                           return;
                       }
                       if (releaser_.IsRunning()) {
                           result.Fail("a release is being made");
                           return;
                       }
                       std::error_code ec;
                       const fs::path tool = fs::path(program_).parent_path() / "poligon.exe";
                       if (!fs::exists(tool, ec)) {
                           result.Fail("there is no " + tool.string());
                           return;
                       }
                       std::string line = "\"" + tool.string() + "\" release \"" + project_.path + "\" --json";
                       for (const char* name : {"folder", "preset"}) {
                           if (!call.Get(name).empty()) {
                               if (call.Get(name).find('"') != std::string::npos) {
                                   result.Fail("a \" cannot stand in it");
                                   result.error.argument = name;
                                   return;
                               }
                               line += std::string(" --") + name + " \"" + call.Get(name) + "\"";
                           }
                       }
                       line += call.GetBool("zip") ? " --zip" : "";
                       line += call.GetBool("test", true) ? "" : " --no-test";
                       releaser_.StartProgram(project_.folder, line);
                       const bool from_outside = answering_;
                       if (!call.GetBool("wait", from_outside || headless_ || call.author == "script")) {
                           result.message = "making the release";
                       } else if (from_outside) {
                           answer_after_release_ = true;
                       } else {
                           while (releaser_.IsRunning()) {
                               std::this_thread::sleep_for(std::chrono::milliseconds(20));
                           }
                           FillReleaseResult(result);
                       }
                   }});
    commands_.Add({"release.stop", "Stop release", "Stops the release that is being made; the one before stays.", CommandKind::File, {}, "", [this](CommandCall&, R& result) {
                       if (!releaser_.IsRunning()) {
                           result.Fail("no release is being made");
                           return;
                       }
                       releaser_.Stop();
                   }});
    commands_.Add({"release.status", "Release's state", "What the release is doing, or what came out of the last one.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       R status;
                       FillReleaseResult(status);
                       result.data = status.data;
                       result.message = status.ok ? status.message : status.error.reason;
                   }});

    CommandParameter setting = Argument("setting", "text", "which line", true);
    setting.choices = {"title", "version", "company", "icon", "start_level", "release_files"};
    commands_.Add({"project.set", "Set project", "Sets a line of the project's file; not part of the level's history.", CommandKind::File,
                   {setting, Argument("value", "text", "the value; empty takes the line away", true)}, "", [this, has_project](CommandCall& call, R& result) {
                       if (!has_project(result)) {
                           return;
                       }
                       const std::string word = call.Get("setting");
                       const std::string value = call.Get("value");
                       std::error_code ec;
                       std::string error;
                       if (!value.empty() && (word == "icon" || word == "start_level") && !fs::is_regular_file(project_.GetPath(value), ec)) {
                           error = "there is no file " + project_.GetPath(value);
                       } else if (!value.empty() && word == "icon" && fs::path(value).extension() != ".ico") {
                           error = "an icon is an .ico file (project.icon makes one of a picture)";
                       }
                       Project changed;
                       if (!error.empty() || !SetProjectLine(project_.path, word, value, error) || !LoadProject(project_.path, changed, error)) {
                           result.Fail(error);
                           result.error.argument = "value";
                           return;
                       }
                       project_ = changed;
                   }});
    commands_.Add({"project.get", "Project's settings", "What the project's file says.", CommandKind::Query, {}, "", [this, has_project](CommandCall&, R& result) {
                       if (!has_project(result)) {
                           return;
                       }
                       result.message = WriteProject(project_);
                       JsonWriter json;
                       json.BeginObject().Key("path").Text(project_.path).Key("name").Text(project_.name).Key("title").Text(project_.title);
                       json.Key("version").Text(project_.version).Key("company").Text(project_.company).Key("icon").Text(project_.icon);
                       json.Key("start_level").Text(project_.start_level).Key("release_files").Text(project_.release_files).EndObject();
                       result.data = json.GetText();
                   }});
    commands_.Add({"project.icon", "Icon from a picture", "Makes icon.ico of a square picture and gives it to the game's program.", CommandKind::File,
                   {Argument("picture", "path", "a square PNG or JPEG file", true)}, "", [this, has_project](CommandCall& call, R& result) {
                       if (!has_project(result)) {
                           return;
                       }
                       std::string error;
                       Project changed;
                       const std::string icon = project_.icon.empty() ? "icon.ico" : project_.icon;
                       if (!MakeIconFile(call.Get("picture"), project_.GetPath(icon), error)) {
                           result.Fail(error);
                           result.error.argument = "picture";
                           return;
                       }
                       if (!SetProjectLine(project_.path, "icon", icon, error) || !LoadProject(project_.path, changed, error)) {
                           result.Fail(error);
                           return;
                       }
                       project_ = changed;
                       result.message = "made " + project_.GetPath(icon);
                   }});
}

void EditorApp::ReleaseWindow() {
    if (project_.path.empty()) {
        ImGui::TextDisabled("no project is open");
        return;
    }
    // The project's lines, each written when its field is left.
    const std::pair<const char*, const std::string*> lines[] = {{"title", &project_.title},
                                                                {"version", &project_.version},
                                                                {"company", &project_.company},
                                                                {"start_level", &project_.start_level},
                                                                {"icon", &project_.icon}};
    for (const auto& [word, value] : lines) {
        char text[260] = {};
        std::snprintf(text, sizeof(text), "%s", (release_edit_ == word ? release_text_ : *value).c_str());
        ImGui::SetNextItemWidth(-110.0f);
        // command: project.set
        ImGui::InputText(word, text, sizeof(text));
        if (ImGui::IsItemActive()) {
            release_edit_ = word;
            release_text_ = text;
        } else if (release_edit_ == word) {
            release_edit_.clear();
            if (release_text_ != *value) {
                CommandCall call;
                call.name = "project.set";
                call.arguments = {{"setting", word}, {"value", release_text_}};
                RunPerson(call);
                break;  // the lines are of the new project
            }
        }
    }
    ui_.SmallButton("project.icon", {}, "icon from a picture...");
    ImGui::Separator();
    if (releaser_.IsRunning()) {
        ui_.SmallButton("release.stop");
        ImGui::TextWrapped("%s", GetReleaseStep().c_str());
        return;
    }
    ui_.SmallButton("release.build", {}, "make the release");
    ImGui::SameLine();
    ui_.SmallButton("release.build", {{"zip", "1"}}, "and an archive");
    if (releaser_.GetState() != BuildRunner::State::Idle) {
        R result;
        FillReleaseResult(result);
        ImGui::TextWrapped("%s", (result.ok ? result.message : result.error.reason).c_str());
        const std::string output = releaser_.GetOutput();
        const std::string mark = "release: warning: ";
        for (size_t at = output.find(mark); at != std::string::npos; at = output.find(mark, at + 1)) {
            const size_t start = at + mark.size();
            ImGui::TextWrapped("warning: %s", output.substr(start, output.find('\n', start) - start).c_str());
        }
    }
}

} // namespace poligon
