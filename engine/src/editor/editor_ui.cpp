// The editor's view of a game's user interface (poligon/ui/ui.h): a document of the project's ui folder
// previewed and read again when its files are saved, its elements as text, a picture of it, RmlUi's own
// debugger over it; and the running game's interface (play.ui, play.ui_click). Laying it out with the mouse
// is not planned (docs/en/editor.md).

#include "editor_app.h"

#include <algorithm>
#include <cstdio>

#include <RmlUi/Core.h>
#include <RmlUi/Debugger.h>
#include <imgui.h>

#include "poligon/core/image.h"
#include "poligon/scene/game_session.h"

namespace poligon {

namespace fs = std::filesystem;

namespace {

constexpr const char* kFallbackFont = "C:/Windows/Fonts/arial.ttf";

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

} // namespace

std::string EditorApp::UiFolder() const {
    return project_.path.empty() ? std::string() : project_.GetPath("ui");
}

bool EditorApp::OpenUiPreview(const std::string& path, std::string& error) {
    const std::string folder = UiFolder();
    if (ui_preview_ == nullptr) {
        UiConfig config;
        config.name = "editor_preview";
        config.folder = folder;
        ui_preview_ = std::make_unique<UserInterface>(renderer_, config);
        std::string ignored;
        if (fs::exists(kFallbackFont)) {
            ui_preview_->LoadFont(kFallbackFont, true, ignored);  // documents name their own fonts (@font-face); this one stands in
        }
    }
    ui_preview_->CloseDocuments();
    Rml::ElementDocument* document = ui_preview_->LoadDocument(path, error);
    if (document == nullptr) {
        return false;
    }
    document->Show();
    ui_preview_path_ = path;
    ui_preview_files_ = ListUiFiles();
    ui_preview_->SetPictureSize(ui_preview_size_.x, ui_preview_size_.y);
    ui_preview_->Update(0.0);
    return true;
}

std::map<std::string, fs::file_time_type> EditorApp::ListUiFiles() const {
    std::map<std::string, fs::file_time_type> files;
    std::error_code ec;
    const std::string folder = UiFolder();
    if (folder.empty() || !fs::is_directory(folder, ec)) {
        return files;
    }
    for (const fs::directory_entry& file : fs::recursive_directory_iterator(folder, ec)) {
        if (file.is_regular_file(ec)) {
            files[file.path().string()] = fs::last_write_time(file.path(), ec);
        }
    }
    return files;
}

void EditorApp::WatchUi() {
    if (ui_preview_ == nullptr) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - ui_watch_time_).count() >= 1.0) {
        ui_watch_time_ = now;
        std::map<std::string, fs::file_time_type> files = ListUiFiles();
        if (files != ui_preview_files_) {
            ui_preview_files_ = std::move(files);
            std::string error;
            if (ui_preview_->ReloadDocuments(error)) {
                Say("ui: " + ui_preview_path_ + " read again");
            } else {
                Say("ui: " + error, true);
            }
        }
    }
    ui_preview_->Update(1.0 / 60.0);
}

bool EditorApp::DrawUiPreview(RenderTargetHandle target, int width, int height) {
    if (ui_preview_ == nullptr || renderer_.IsInFrame()) {
        return false;
    }
    ui_preview_->SetPictureSize(width, height);
    ui_preview_->Update(0.0);
    Camera camera;
    Environment environment;
    renderer_.BeginFrame(camera, DirectionalLight{}, environment, target);
    ui_preview_->Draw();
    renderer_.EndFrame();
    return true;
}

void EditorApp::AddUiCommands() {
    using R = CommandResult;
    const auto preview = [this](R& result) {
        if (ui_preview_ == nullptr) {
            result.Fail("no document is previewed", {"ui.preview"});
            return false;
        }
        return true;
    };
    commands_.Add({"ui.preview", "Preview a document", "Shows a document of the project's ui folder in the Interface window; it is read again when its files are saved.",
                   CommandKind::View, {Argument("path", "path", "the document, relative to the ui folder", true)}, "", [this](CommandCall& call, R& result) {
                       std::string error;
                       if (!OpenUiPreview(call.Get("path"), error)) {
                           result.Fail(error);
                           result.error.argument = "path";
                           return;
                       }
                       closed_windows_.erase("Interface");
                       result.message = "previewing " + call.Get("path");
                   }});
    commands_.Add({"ui.reload", "Read the document again", "Reads the previewed document and its styles again.", CommandKind::View, {}, "",
                   [this, preview](CommandCall&, R& result) {
                       std::string error;
                       if (preview(result) && !ui_preview_->ReloadDocuments(error)) {
                           result.Fail(error);
                       }
                   }});
    commands_.Add({"ui.elements", "Elements of the document", "The previewed document's elements as text: tag, id, classes, box in pixels, text.", CommandKind::Query,
                   {Argument("width", "integer", "pixels across", false, "1280"), Argument("height", "integer", "pixels down", false, "720")},
                   "", [this, preview](CommandCall& call, R& result) {
                       if (!preview(result)) {
                           return;
                       }
                       ui_preview_->SetPictureSize(static_cast<int>(call.GetNumber("width", 1280)), static_cast<int>(call.GetNumber("height", 720)));
                       ui_preview_->Update(0.0);
                       result.message = ui_preview_->DumpElements();
                   }});
    commands_.Add({"ui.picture", "Picture of the document", "Draws the previewed document into a PNG file.", CommandKind::File,
                   {Argument("path", "path", "the PNG file", true), Argument("width", "integer", "pixels across", false, "1280"),
                    Argument("height", "integer", "pixels down", false, "720")},
                   "", [this, preview](CommandCall& call, R& result) {
                       if (!preview(result)) {
                           return;
                       }
                       if (renderer_.IsInFrame()) {
                           result.Fail("a frame is being drawn: from the window the Interface window shows it");
                           return;
                       }
                       const int width = std::clamp(static_cast<int>(call.GetNumber("width", 1280)), 16, 4096);
                       const int height = std::clamp(static_cast<int>(call.GetNumber("height", 720)), 16, 4096);
                       if (ui_picture_target_.id == 0) {
                           ui_picture_target_ = renderer_.CreateRenderTarget(width, height);
                       } else {
                           renderer_.ResizeRenderTarget(ui_picture_target_, width, height);
                       }
                       Image picture;
                       DrawUiPreview(ui_picture_target_, width, height);
                       renderer_.CaptureRenderTarget(ui_picture_target_, picture);
                       ui_preview_->SetPictureSize(ui_preview_size_.x, ui_preview_size_.y);
                       if (!SaveImageToPng(call.Get("path").c_str(), picture)) {
                           result.Fail("cannot write " + call.Get("path"));
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "saved " + call.Get("path");
                   }});
    commands_.Add({"ui.debugger", "RmlUi's debugger", "Shows RmlUi's own debugger over the previewed document: its elements, their styles and events (development builds only).",
                   CommandKind::View, {Argument("on", "bool", "1 shows it, 0 hides it", false, "1")}, "", [this, preview](CommandCall& call, R& result) {
                       if (!preview(result)) {
                           return;
                       }
                       if (!ui_debugger_) {
                           ui_debugger_ = Rml::Debugger::Initialise(ui_preview_->GetContext());
                       }
                       Rml::Debugger::SetVisible(ui_debugger_ && call.GetBool("on", true));
                       result.message = ui_debugger_ && call.GetBool("on", true) ? "the debugger is shown" : "the debugger is hidden";
                   }});
    commands_.Add({"play.ui", "The game's interface", "The running game's interface as text: every shown element with its tag, id, classes, box and text.", CommandKind::Query,
                   {}, "", [this](CommandCall&, R& result) {
                       if (session_ == nullptr || session_->GetUi() == nullptr) {
                           result.Fail(session_ == nullptr ? "no game is running in the editor" : "the game has no user interface (no ui folder)",
                                       {"play.start"});
                           return;
                       }
                       result.message = session_->GetUi()->DumpElements();
                   }});
    commands_.Add({"play.ui_click", "Click in the game's interface", "Clicks the element of the running game's interface with this id, as the pointer would.",
                   CommandKind::View, {Argument("id", "text", "the element's id", true)}, "", [this](CommandCall& call, R& result) {
                       if (session_ == nullptr || session_->GetUi() == nullptr) {
                           result.Fail(session_ == nullptr ? "no game is running in the editor" : "the game has no user interface (no ui folder)",
                                       {"play.start"});
                           return;
                       }
                       std::string error;
                       if (!session_->GetUi()->ClickElement(call.Get("id"), error)) {
                           result.Fail(error);
                           result.error.argument = "id";
                           return;
                       }
                       result.message = "clicked " + call.Get("id");
                   }});
}

void EditorApp::InterfaceWindow() {
    if (ui_preview_ == nullptr) {
        ImGui::TextWrapped("A document of the project's ui folder:");
        std::error_code ec;
        const std::string folder = UiFolder();
        if (!folder.empty() && fs::is_directory(folder, ec)) {
            for (const fs::directory_entry& file : fs::recursive_directory_iterator(folder, ec)) {
                if (file.path().extension() == ".rml") {
                    const std::string name = fs::relative(file.path(), folder, ec).generic_string();
                    ui_.Selectable("ui.preview", {{"path", name}}, name.c_str(), false);
                }
            }
        } else {
            ImGui::TextDisabled("the project has no ui folder");
        }
        return;
    }
    ImGui::TextUnformatted(ui_preview_path_.c_str());
    ImGui::SameLine();
    ui_.SmallButton("ui.reload", {}, "read again");
    ImGui::SameLine();
    ui_.SmallButton("ui.debugger", {{"on", ui_debugger_ && Rml::Debugger::IsVisible() ? "0" : "1"}}, "debugger");
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const int width = std::max(16, static_cast<int>(available.x));
    const int height = std::max(16, static_cast<int>(available.y));
    ui_preview_size_ = glm::ivec2(width, height);
    if (ui_target_.id == 0) {
        return;  // made at the start of the next frame (DrawInterfaceWindowPicture), not in this one
    }
    // Drawn into its picture at the start of the next frame (DrawUiPreview in Tick); shown here.
    ImGui::Image(static_cast<ImTextureID>(renderer_.GetDebugUiTexture(renderer_.GetRenderTargetTexture(ui_target_))),
                 ImVec2(static_cast<float>(ui_target_size_.x), static_cast<float>(ui_target_size_.y)));
}

void EditorApp::DrawInterfaceWindowPicture() {
    if (ui_preview_ == nullptr || closed_windows_.count("Interface") != 0 || renderer_.IsInFrame()) {
        return;
    }
    if (ui_target_.id == 0) {
        ui_target_ = renderer_.CreateRenderTarget(ui_preview_size_.x, ui_preview_size_.y);
        ui_target_size_ = ui_preview_size_;
    } else if (ui_target_size_ != ui_preview_size_) {
        renderer_.ResizeRenderTarget(ui_target_, ui_preview_size_.x, ui_preview_size_.y);
        ui_target_size_ = ui_preview_size_;
    }
    DrawUiPreview(ui_target_, ui_target_size_.x, ui_target_size_.y);
}

} // namespace poligon
