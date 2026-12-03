// The editor's windows: menus, the scene with its handles, the level's tree, the inspector.
#include "editor_app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

// The layout of docked windows (DockBuilder) and the status bar are Dear ImGui's internal functions.
#include <imgui_internal.h>

#include "document_commands.h"
#include "poligon/assets/assets.h"
#include "poligon/core/fatal_error.h"

namespace poligon {

namespace {

const char* const kWindows[] = {"Scene", "Level", "Inspector", "Material", "Look", "Land", "Assets", "Animation", "Keys", "Profiler", "Release", "Interface", "Files", "Console", "History", "Problems"};

std::string FormatNumbers(const float* values, int count) {
    std::string text;
    char buffer[40];
    for (int i = 0; i < count; ++i) {
        std::snprintf(buffer, sizeof(buffer), "%s%.9g", i > 0 ? " " : "", static_cast<double>(values[i]));
        text += buffer;
    }
    return text;
}

std::string FormatNumbers(const double* values, int count) {
    std::string text;
    char buffer[40];
    for (int i = 0; i < count; ++i) {
        std::snprintf(buffer, sizeof(buffer), "%s%.17g", i > 0 ? " " : "", values[i]);
        text += buffer;
    }
    return text;
}

} // namespace

void EditorApp::Windows(const Camera& camera) {
    if (show_all_) {
        ++shown_frames_;
        const std::vector<flecs::entity> all = document_.GetScene().ListEntities(true);
        if (shown_frames_ % 2 == 0 && !document_.GetLevel().objects.empty()) {
            document_.SelectObject(0);
        } else if (!all.empty()) {
            document_.Select(all[static_cast<size_t>(shown_frames_) % all.size()]);
        }
        // Every window in front in turn, every folder of the files, the command list now and then.
        const int frame = shown_frames_ % 50;
        if (frame <= 40) {  // a window in front would close the command list
            focus_window_ = kWindows[static_cast<size_t>(shown_frames_ / 6) % std::size(kWindows)];
        }
        const char* const folders[] = {"Levels", "Prefabs", "Materials", "Models", "Sounds", "Project"};
        browse_ = folders[static_cast<size_t>(shown_frames_ / 42) % std::size(folders)];
        command_chosen_ = frame > 45 ? "entity.add" : "";
        if (frame == 41) {
            command_list_ = true;
        } else if (frame == 47) {
            if (!command_list_open_) {
                FatalError("the command list did not open");
            }
            // Closed by Escape, and in other rounds as by a click beside it.
            if (shown_frames_ % 100 < 50) {
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
            } else {
                ImGui::ClosePopupToLevel(0, false);
            }
        } else if (frame == 0 && (command_list_ || command_list_open_)) {
            FatalError("the command list did not close");
        }
    }
    for (const CommandCall& call : to_press_) {
        RunPerson(call);
    }
    to_press_.clear();
    if (!ImGui::GetIO().WantTextInput) {
        // Escape belongs to an open popup or a handle first; W, E and R fly while the right button is held.
        const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        ui_.Shortcuts(!popup && !editor_camera_.IsFlying() && !ImGuizmo::IsUsing());
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)) {  // command: level.save
        ui_.Run("level.save");
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_P)) {  // command: window.command_list
        ui_.Run("window.command_list");
    }
    MenuBar();
    StatusBar();
    Layout();
    if (BeginWindow("Scene")) {
        SceneWindow(camera);
    } else {
        scene_hovered_ = false;
    }
    ImGui::End();
    if (BeginWindow("Level")) {
        LevelWindow();
    }
    ImGui::End();
    if (BeginWindow("Inspector")) {
        InspectorWindow();
    }
    ImGui::End();
    if (BeginWindow("Land")) {
        land_.Window();
    }
    ImGui::End();
    if (BeginWindow("Files")) {
        FilesWindow();
    }
    ImGui::End();
    if (BeginWindow("Console")) {
        ConsoleWindow();
    }
    ImGui::End();
    if (BeginWindow("History")) {
        HistoryWindow();
    }
    ImGui::End();
    if (BeginWindow("Assets")) {
        AssetsWindow();
    }
    ImGui::End();
    if (BeginWindow("Animation")) {
        AnimationWindow();
    }
    ImGui::End();
    if (BeginWindow("Keys")) {
        KeysWindow();
    }
    ImGui::End();
    if (BeginWindow("Profiler")) {
        ProfilerWindow();
    }
    ImGui::End();
    if (BeginWindow("Interface")) {
        InterfaceWindow();
    }
    ImGui::End();
    if (BeginWindow("Release")) {
        ReleaseWindow();
    }
    ImGui::End();
    if (BeginWindow("Look")) {
        LookWindow();
    }
    ImGui::End();
    if (BeginWindow("Material")) {
        MaterialWindow();
    }
    ImGui::End();
    if (BeginWindow("Problems")) {
        ProblemsWindow();
    }
    ImGui::End();
    CommandList();
    Dialogs();
    focus_window_.clear();
    if (focus_files_ > 0 && --focus_files_ == 0) {
        focus_window_ = "Files";
    }
    // A drag of a slider or a handle is one step to undo, from its start to its end.
    if (commands_.IsLive() && !ImGui::IsAnyItemActive() && !ImGuizmo::IsUsing()) {
        commands_.EndLive();
    }
}

// A window that can be closed and shown again (window.show). ImGui::End follows either way.
bool EditorApp::BeginWindow(const char* name) {
    if (focus_window_ == name) {
        closed_windows_.erase(name);
        ImGui::SetNextWindowFocus();
    }
    if (closed_windows_.count(name) != 0) {
        // Dear ImGui wants its End all the same: an empty window out of the way.
        ImGui::SetNextWindowSize(ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowPos(ImVec2(-100.0f, -100.0f));
        ImGui::Begin("##closed", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing);
        return false;
    }
    // A window that a layout kept from before does not know goes beside the inspector.
    const ImGuiWindow* inspector = ImGui::FindWindowByName("Inspector");
    if (inspector != nullptr && inspector->DockId != 0 && std::strcmp(name, "Inspector") != 0) {
        ImGui::SetNextWindowDockID(inspector->DockId, ImGuiCond_FirstUseEver);
    }
    bool open = true;
    const bool is_scene = std::strcmp(name, "Scene") == 0;
    if (is_scene) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    }
    const bool visible = ImGui::Begin(name, &open, is_scene ? ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse : ImGuiWindowFlags_None);
    if (is_scene) {
        ImGui::PopStyleVar();
    }
    if (!open) {
        closed_windows_.insert(name);
    }
    return visible;
}

// Where the windows are docked the first time, and after window.reset_layout.
void EditorApp::Layout() {
    const ImGuiID root = ImGui::GetID("poligon_dock");
    ImGui::DockSpaceOverViewport(root, ImGui::GetMainViewport(), ImGuiDockNodeFlags_None);
    const ImGuiDockNode* node = ImGui::DockBuilderGetNode(root);
    const bool empty = node == nullptr || node->IsEmpty();
    const ImVec2 room = ImGui::GetMainViewport()->WorkSize;
    if ((layout_made_ && !reset_layout_) || room.x <= 0.0f || room.y <= 0.0f) {  // a minimized window has no room
        return;
    }
    if (empty || reset_layout_) {
        ImGui::DockBuilderRemoveNode(root);
        ImGui::DockBuilderAddNode(root, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(root, ImGui::GetMainViewport()->WorkSize);
        ImGuiID middle = root;
        const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.25f, nullptr, &middle);
        const ImGuiID bottom = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Down, 0.3f, nullptr, &middle);
        const ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.22f, nullptr, &middle);
        ImGui::DockBuilderDockWindow("Scene", middle);
        ImGui::DockBuilderDockWindow("Level", left);
        ImGui::DockBuilderDockWindow("Inspector", right);
        ImGui::DockBuilderDockWindow("Material", right);
        ImGui::DockBuilderDockWindow("Look", right);
        for (const char* name : {"Assets", "Animation", "Keys", "Release", "Interface"}) {
            ImGui::DockBuilderDockWindow(name, right);
        }
        ImGui::DockBuilderDockWindow("Profiler", bottom);
        ImGui::DockBuilderDockWindow("Land", right);
        ImGui::DockBuilderDockWindow("Files", bottom);
        ImGui::DockBuilderDockWindow("Console", bottom);
        ImGui::DockBuilderDockWindow("History", bottom);
        ImGui::DockBuilderDockWindow("Problems", bottom);
        ImGui::DockBuilderFinish(root);
        closed_windows_ = {"Assets", "Animation", "Keys", "Profiler", "Release", "Interface"};  // shown from the Windows menu
        focus_files_ = 3;  // once the windows are docked
    }
    layout_made_ = true;
    reset_layout_ = false;
}

void EditorApp::MenuBar() {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    if (ImGui::BeginMenu("File")) {
        ui_.MenuItem("project.new", {}, "New project...");
        ui_.MenuItem("project.open", {}, "Open project...");
        ui_.MenuItem("project.cook", {}, nullptr, false, !project_.path.empty());
        ImGui::Separator();
        ui_.MenuItem("level.new");
        ui_.MenuItem("level.open", {}, "Open level...");
        ui_.MenuItem("level.save");
        ui_.MenuItem("level.save_as", {}, "Save as...");
        ImGui::Separator();
        ui_.MenuItem("commands.run_script", {}, "Run commands from a file...");
        ui_.MenuItem("history.save_commands", {}, "Save commands to a file...");
        ImGui::Separator();
        ui_.MenuItem("editor.quit");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        ui_.MenuItem("history.undo", {}, nullptr, false, document_.CanUndo());
        ui_.MenuItem("history.redo", {}, nullptr, false, document_.CanRedo());
        ImGui::Separator();
        ui_.MenuItem("selection.cut");
        ui_.MenuItem("selection.copy");
        ui_.MenuItem("selection.paste");
        ui_.MenuItem("selection.duplicate");
        ui_.MenuItem("selection.delete");
        ui_.MenuItem("selection.all");
        ImGui::Separator();
        ui_.MenuItem("entity.drop");
        ui_.MenuItem("entity.snap");
        ui_.MenuItem("level.check");
        ui_.MenuItem("nav.build");
        ui_.MenuItem("entity.add");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ui_.MenuItem("view.move", {}, nullptr, operation_ == ImGuizmo::TRANSLATE);
        ui_.MenuItem("view.turn", {}, nullptr, operation_ == ImGuizmo::ROTATE);
        ui_.MenuItem("view.scale", {}, nullptr, operation_ == ImGuizmo::SCALE);
        ui_.MenuItem("view.handle_space", {{"space", mode_ == ImGuizmo::WORLD ? "entity" : "world"}}, "Handle in the world's axes", mode_ == ImGuizmo::WORLD);
        ImGui::Separator();
        ui_.MenuItem("view.snap", {{"on", snap_ ? "0" : "1"}}, "Move in steps", snap_);
        ui_.MenuItem("view.snap", {{"ground", snap_to_ground_ ? "0" : "1"}}, "Stay on the ground", snap_to_ground_);
        ImGui::Separator();
        ui_.MenuItem("view.show", {{"colliders", marks_.colliders ? "0" : "1"}}, "Colliders", marks_.colliders);
        ui_.MenuItem("view.show", {{"lights", marks_.lights ? "0" : "1"}}, "Lights", marks_.lights);
        ui_.MenuItem("view.show", {{"cameras", marks_.cameras ? "0" : "1"}}, "Cameras", marks_.cameras);
        ui_.MenuItem("view.show", {{"labels", marks_.labels ? "0" : "1"}}, "Names", marks_.labels);
        ui_.MenuItem("view.show", {{"paths", marks_.paths ? "0" : "1"}}, "Paths and triggers", marks_.paths);
        ui_.MenuItem("view.show", {{"navmesh", marks_.navmesh ? "0" : "1"}}, "Navigation mesh", marks_.navmesh);
        ui_.MenuItem("view.show", {{"selected_only", marks_.selected_only ? "0" : "1"}}, "Of the selected only", marks_.selected_only);
        ImGui::Separator();
        ui_.MenuItem("view.focus");
        ui_.MenuItem("view.go_to_start");
        ui_.MenuItem("view.picture", {}, "Save a picture...");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Windows")) {
        for (const char* name : kWindows) {
            ui_.MenuItem("window.show", {{"name", name}}, name, closed_windows_.count(name) == 0);
        }
        ImGui::Separator();
        ui_.MenuItem("window.command_list");
        ui_.MenuItem("window.reset_layout");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Build")) {
        ui_.MenuItem("build.run", {}, nullptr, false, !project_.module.empty() && !builder_.IsRunning());
        ui_.MenuItem("build.stop", {}, nullptr, false, builder_.IsRunning());
        ImGui::Separator();
        ui_.MenuItem("release.build", {}, nullptr, false, !project_.path.empty() && !releaser_.IsRunning());
        ui_.MenuItem("release.stop", {}, nullptr, false, releaser_.IsRunning());
        ImGui::Separator();
        ui_.MenuItem("script.new", {}, "New script...", false, !project_.module.empty());
        ui_.MenuItem("shader.new", {}, "New shader...", false, !project_.path.empty());
        ui_.MenuItem("shader.build", {}, nullptr, false, !project_.path.empty());
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(session_ != nullptr ? "Play (running)" : "Play")) {
        ui_.MenuItem("play.toggle", {}, session_ != nullptr ? "Stop" : builder_.IsRunning() ? "Play (building...)" : "Play here", false, !builder_.IsRunning());
        ui_.MenuItem("play.pause", {}, nullptr, session_ != nullptr && paused_, session_ != nullptr);
        ui_.MenuItem("play.step", {}, "Step of one tick", false, session_ != nullptr);
        ui_.MenuItem("play.camera", {}, "By the editor's camera", play_own_camera_);
        ImGui::Separator();
        ui_.MenuItem("play.run", {}, "Play in a window of its own", false, !builder_.IsRunning() && (!config_.game_program.empty() || !project_.module.empty()));
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

void EditorApp::StatusBar() {
    const float height = ImGui::GetFrameHeight() + 4.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 2.0f));
    if (ImGui::BeginViewportSideBar("##status", ImGui::GetMainViewport(), ImGuiDir_Down, height, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking)) {
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s%s   |", document_.GetPath().empty() ? "(new level)" : document_.GetPath().c_str(), document_.IsDirty() ? " *" : "");
        ImGui::SameLine();
        if (message_is_error_) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "%s", message_.c_str());
        } else {
            ImGui::TextUnformatted(message_.c_str());
        }
        ShowTooltip("Right mouse held over the scene: look around, W A S D fly, E and Q up and down, Shift faster. Wheel: forward and back. Ctrl+P: every command.");
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

// --- The scene ---

void EditorApp::SceneWindow(const Camera& camera) {
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImVec2 size = ImGui::GetContentRegionAvail();
    size.x = std::max(size.x, 16.0f);
    size.y = std::max(size.y, 16.0f);
    scene_size_ = size;
    scene_corner_ = corner;
    ImGui::SetNextItemAllowOverlap();
    ImGui::Image(static_cast<ImTextureID>(renderer_.GetDebugUiTexture(renderer_.GetRenderTargetTexture(scene_target_))), size);
    scene_hovered_ = ImGui::IsItemHovered();
    // Play, pause, step, the camera: as the bar over Unity's view.
    ImGui::SetCursorScreenPos(ImVec2(corner.x + 6.0f, corner.y + 6.0f));
    ImGui::BeginGroup();
    ui_.SmallButton("play.toggle", {}, session_ != nullptr ? "stop" : builder_.IsRunning() ? "building..." : "play");
    if (session_ != nullptr) {
        ImGui::SameLine();
        ui_.SmallButton("play.pause", {}, paused_ ? "go on" : "pause");
        ImGui::SameLine();
        ui_.SmallButton("play.step");
        ImGui::SameLine();
        ui_.SmallButton("play.camera", {}, play_own_camera_ ? "game's camera" : "own camera");
        ImGui::SameLine();
        const std::string text = (paused_ ? "paused, tick " : "tick ") + std::to_string(session_->GetTickCount()) +
                                 (play_captured_ ? "   Escape: the mouse back" : play_own_camera_ ? "   F8: the game's camera" : paused_ ? "   F6 goes on, F7 steps" : "   click: play   F5: stop");
        ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "%s", text.c_str());
    }
    ImGui::EndGroup();
    const bool over_bar = ImGui::IsItemHovered();
    if (session_ != nullptr) {
        // The game: a click gives it the mouse and the keyboard.
        ImGui::GetWindowDrawList()->AddRect(corner, ImVec2(corner.x + size.x, corner.y + size.y), IM_COL32(90, 200, 90, 255), 0.0f, 0, 2.0f);
        if (scene_hovered_ && !over_bar && !paused_ && !play_own_camera_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            CapturePlay();
        }
        if (!play_own_camera_) {
            scene_hovered_ = false;  // the editor's camera stays
        }
        return;
    }
    scene_hovered_ = scene_hovered_ && !over_bar;
    const float aspect = size.x / size.y;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const EditorRay ray = GetRay(camera, (mouse.x - corner.x) / size.x, (mouse.y - corner.y) / size.y, aspect);
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("poligon_item")) {
            const std::string text(static_cast<const char*>(payload->Data), static_cast<size_t>(payload->DataSize));
            Item item;
            item.kind = static_cast<ItemKind>(text[0] - 'a');
            item.name = text.substr(1);
            if (item.kind == ItemKind::Material) {
                const EditorSelection hit = document_.Pick(ray);
                if (hit.entity) {
                    ui_.Run("entity.set_material", {{"entity", document_.GetEntityPath(hit.entity)}, {"material", item.name}});
                }
            } else {
                DropItem(item, FindPlace(ray));
            }
        }
        ImGui::EndDragDropTarget();
    }
    // Colliders, lights, cameras and names, as in a picture for an agent.
    const Marks marks = MakeMarks(document_, camera, static_cast<int>(size.x), static_cast<int>(size.y), marks_);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(corner, ImVec2(corner.x + size.x, corner.y + size.y), true);
    const auto color = [](const Color& value) {
        const auto linear = [](float channel) { return std::pow(glm::clamp(channel, 0.0f, 1.0f), 2.2f); };  // as the window's other colors
        return ImGui::ColorConvertFloat4ToU32(ImVec4(linear(value.r), linear(value.g), linear(value.b), 0.9f));
    };
    for (const MarkLine& line : marks.lines) {
        draw->AddLine(ImVec2(corner.x + line.a.x, corner.y + line.a.y), ImVec2(corner.x + line.b.x, corner.y + line.b.y), color(line.color), 1.0f);
    }
    for (const MarkText& text : marks.texts) {
        const ImVec2 at(corner.x + text.position.x, corner.y + text.position.y);
        const ImVec2 room = ImGui::CalcTextSize(text.text.c_str());
        draw->AddRectFilled(at, ImVec2(at.x + room.x + 6.0f, at.y + room.y + 2.0f), IM_COL32(0, 0, 0, 180), 2.0f);
        draw->AddText(ImVec2(at.x + 3.0f, at.y + 1.0f), IM_COL32_WHITE, text.text.c_str());
    }
    draw->PopClipRect();
    // A brush takes the left mouse button.
    if (land_.IsBrushOn()) {
        glm::dvec3 place;
        bool over = (scene_hovered_ || ImGui::IsMouseDown(ImGuiMouseButton_Left)) && land_.GetLand()->FindGround(ray.origin, ray.direction, 2000.0, place);
        // Ground that rises under a mouse that stands still comes nearer: the brush would walk to the eye.
        const ImVec2 pointer = ImGui::GetMousePos();
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseClicked(ImGuiMouseButton_Left) && has_brush_place_ && pointer.x == brush_mouse_.x && pointer.y == brush_mouse_.y) {
            place = brush_place_;
            over = true;
        }
        has_brush_place_ = over;
        brush_place_ = place;
        brush_mouse_ = {pointer.x, pointer.y};
        land_.Paint(over ? &place : nullptr, scene_hovered_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left), ImGui::IsMouseDown(ImGuiMouseButton_Left), ImGui::GetIO().KeyShift, ImGui::GetIO().DeltaTime);
        if (over) {
            // A circle on the ground, and where it begins to fade.
            const glm::mat4 view = glm::lookAt(glm::vec3(0.0f), glm::vec3(camera.target - camera.position), camera.up);
            const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), aspect, 0.1f, 10000.0f);
            for (const float share : {1.0f, 1.0f - land_.GetBrush().falloff}) {
                ImVec2 before(0.0f, 0.0f);
                bool has_before = false;
                for (int i = 0; i <= 48 && share > 0.02f; ++i) {
                    const double angle = glm::two_pi<double>() * i / 48.0;
                    const double radius = static_cast<double>(land_.GetBrush().radius * share);
                    glm::dvec3 at = place + glm::dvec3(std::cos(angle) * radius, 0.0, std::sin(angle) * radius);
                    at.y = land_.GetLand()->GetHeight(at.x, at.z) + 0.1;
                    const glm::vec4 clip = projection * view * glm::vec4(glm::vec3(at - camera.position), 1.0f);
                    if (clip.w <= 0.1f) {
                        has_before = false;
                        continue;
                    }
                    const ImVec2 now(corner.x + (clip.x / clip.w * 0.5f + 0.5f) * size.x, corner.y + (0.5f - clip.y / clip.w * 0.5f) * size.y);
                    if (has_before) {
                        draw->AddLine(before, now, share == 1.0f ? IM_COL32(255, 220, 80, 255) : IM_COL32(255, 220, 80, 120), 2.0f);
                    }
                    before = now;
                    has_before = true;
                }
            }
        }
        return;
    }
    // Lakes' outlines: one being drawn, or the points of the one selected.
    if (WaterInScene(camera, corner, size, ray)) {
        return;
    }
    Handles(camera, corner, size);
    if (scene_hovered_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
        const EditorSelection picked = document_.Pick(ray);
        if (picked.entity) {
            const bool too = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
            ui_.Run(too ? "selection.toggle" : "selection.set", {{"entity", document_.GetEntityPath(picked.entity)}});
        } else if (picked.object >= 0) {
            ui_.Run("selection.set", {{"object", std::to_string(picked.object)}});
        } else {
            ui_.Run("selection.clear");
        }
    }
}

// The handles on what is selected.
void EditorApp::Handles(const Camera& camera, const ImVec2& corner, const ImVec2& size) {
    const glm::vec3 forward(glm::normalize(camera.target - camera.position));
    const glm::vec3 right = glm::normalize(glm::cross(forward, camera.up));
    const glm::vec3 up = glm::cross(right, forward);
    const glm::mat4 view = glm::lookAt(glm::vec3(0.0f), forward, up);
    const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), size.x / size.y, camera.near_plane, camera.far_plane);
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect(corner.x, corner.y, size.x, size.y);

    const bool snapping = snap_ != ImGui::GetIO().KeyCtrl;
    const float step = operation_ == ImGuizmo::TRANSLATE ? grid_step_ : operation_ == ImGuizmo::ROTATE ? turn_step_ : 0.1f;
    const float snap[3] = {step, step, step};

    const EditorSelection selection = document_.GetSelection();
    land_selected_ = land_selected_ && selection.IsEmpty() && !document_.GetLevel().world.empty();
    if (land_selected_) {
        LandHandle(camera, corner, size);
    } else if (selection.entity && selection.entity.is_alive()) {
        const WorldTransform place = document_.GetWorldTransform(selection.entity);
        glm::mat4 matrix = glm::translate(glm::mat4(1.0f), glm::vec3(place.position - camera.position)) * glm::mat4_cast(place.rotation) *
                           glm::scale(glm::mat4(1.0f), place.scale);
        if (ImGuizmo::Manipulate(&view[0][0], &projection[0][0], operation_, mode_, &matrix[0][0], nullptr, snapping ? snap : nullptr)) {
            if (selection.entity.has<AttachToJoint>()) {
                return;  // placed by its joint: its Transform is changed in the inspector
            }
            glm::vec3 translation;
            glm::vec3 degrees;
            glm::vec3 scale;
            ImGuizmo::DecomposeMatrixToComponents(&matrix[0][0], &translation.x, &degrees.x, &scale.x);
            const glm::dvec3 moved = camera.position + glm::dvec3(translation) - place.position;
            const glm::quat turned = glm::normalize(glm::normalize(glm::quat_cast(glm::mat3(matrix) * glm::mat3(glm::scale(glm::mat4(1.0f), 1.0f / scale)))) *
                                                    glm::inverse(place.rotation));
            const glm::vec3 scaled = scale / place.scale;
            // All that is selected goes with the one the handle is on.
            std::vector<flecs::entity> entities;
            std::string paths;
            for (const flecs::entity entity : document_.GetSelectedEntities()) {
                bool under = false;
                for (flecs::entity above = entity.parent(); above && !under; above = above.parent()) {
                    under = document_.IsSelected(above);
                }
                if (!under && !entity.has<AttachToJoint>()) {
                    entities.push_back(entity);
                    paths += (paths.empty() ? "" : " ") + document_.GetEntityPath(entity);
                }
            }
            commands_.BeginLive(paths);
            for (const flecs::entity entity : entities) {
                const WorldTransform now = document_.GetWorldTransform(entity);
                Transform local(now.position + moved, glm::normalize(turned * now.rotation), now.scale * scaled);
                if (operation_ == ImGuizmo::ROTATE && entity != selection.entity) {
                    local.position = place.position + glm::dvec3(turned * glm::vec3(now.position - place.position));
                }
                if (operation_ == ImGuizmo::SCALE && entity != selection.entity) {
                    const glm::quat inverse = glm::inverse(place.rotation);
                    local.position = place.position + glm::dvec3(place.rotation * ((inverse * glm::vec3(now.position - place.position)) * scaled));
                }
                if (operation_ == ImGuizmo::TRANSLATE && snap_to_ground_) {
                    glm::dvec3 low;
                    glm::dvec3 high;
                    document_.GetWorldBounds(entity, low, high);
                    const double bottom = entity.has<CharacterController>() ? now.position.y : low.y;
                    const double ground = document_.GetGroundHeight(local.position.x, local.position.z);
                    const double surface = document_.FindSurface(glm::dvec3(local.position.x, std::max(high.y + moved.y, ground), local.position.z), entities);
                    local.position.y = now.position.y + surface - bottom;
                }
                const flecs::entity parent = entity.parent();
                if (parent && parent.has<Transform>()) {
                    const WorldTransform base = document_.GetWorldTransform(parent);
                    const glm::quat inverse = glm::inverse(base.rotation);
                    local.position = glm::dvec3((inverse * glm::vec3(local.position - base.position)) / base.scale);
                    local.rotation = glm::normalize(inverse * local.rotation);
                    local.scale = local.scale / base.scale;
                }
                CommandCall call;
                call.name = "entity.place";
                call.arguments["entity"] = document_.GetEntityPath(entity);
                // Only what the handle moves: the rest stays exactly as it is.
                const bool alone = entities.size() == 1;
                if (operation_ == ImGuizmo::TRANSLATE || !alone) {
                    call.arguments["position"] = FormatNumbers(&local.position.x, 3);
                }
                if (operation_ == ImGuizmo::ROTATE) {
                    const float rotation[4] = {local.rotation.x, local.rotation.y, local.rotation.z, local.rotation.w};
                    call.arguments["rotation"] = FormatNumbers(rotation, 4);
                } else if (operation_ == ImGuizmo::SCALE) {
                    call.arguments["scale"] = FormatNumbers(&local.scale.x, 3);
                }
                commands_.RunLive(call);
            }
        }
    } else if (selection.object >= 0) {
        const Transform place = document_.GetObjectTransform(selection.object);
        glm::mat4 matrix = glm::translate(glm::mat4(1.0f), glm::vec3(place.position - camera.position)) * glm::mat4_cast(place.rotation) *
                           glm::scale(glm::mat4(1.0f), place.scale);
        const ImGuizmo::OPERATION operation = operation_ == ImGuizmo::TRANSLATE ? ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Z
                                              : operation_ == ImGuizmo::ROTATE  ? ImGuizmo::ROTATE_Y
                                                                                : ImGuizmo::SCALE_XU;
        if (ImGuizmo::Manipulate(&view[0][0], &projection[0][0], operation, ImGuizmo::WORLD, &matrix[0][0], nullptr, snapping ? snap : nullptr)) {
            glm::vec3 translation;
            glm::vec3 degrees;
            glm::vec3 scale;
            ImGuizmo::DecomposeMatrixToComponents(&matrix[0][0], &translation.x, &degrees.x, &scale.x);
            const glm::dvec3 at = camera.position + glm::dvec3(translation);
            const glm::vec3 axis = glm::mat3(matrix) * glm::vec3(0.0f, 0.0f, 1.0f);
            const float turn = glm::degrees(std::atan2(axis.x, axis.z));
            commands_.BeginLive();
            CommandCall call;
            call.name = "object.set";
            call.arguments["object"] = std::to_string(selection.object);
            if (operation_ == ImGuizmo::TRANSLATE) {
                call.arguments["x"] = FormatNumbers(&at.x, 1);
                call.arguments["z"] = FormatNumbers(&at.z, 1);
            } else if (operation_ == ImGuizmo::ROTATE) {
                call.arguments["turn"] = FormatNumbers(&turn, 1);
            } else {
                call.arguments["scale"] = FormatNumbers(&scale.x, 1);
            }
            commands_.RunLive(call);
        }
    }
}

// The land's border and a handle in its middle. It is opened again where it goes, so only when the handle is
// let go; until then its border shows where.
void EditorApp::LandHandle(const Camera& camera, const ImVec2& corner, const ImVec2& size) {
    LevelLand* land = land_.GetLand();
    if (land == nullptr || land->GetTerrain() == nullptr) {
        return;
    }
    const LandInfo& info = land->GetInfo();
    const glm::mat4 view = glm::lookAt(glm::vec3(0.0f), glm::vec3(glm::normalize(camera.target - camera.position)), camera.up);
    const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), size.x / size.y, 0.1f, 20000.0f);
    const auto on_land = [&](double share_x, double share_z) {
        glm::dvec3 at = info.world_origin + glm::dvec3(share_x * static_cast<double>(info.size_x), 0.0, share_z * static_cast<double>(info.size_z));
        at.y = land->GetTerrain()->GetHeight(at.x, at.z);
        return at + land_drag_;
    };
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(corner, ImVec2(corner.x + size.x, corner.y + size.y), true);
    const int kSteps = 48;  // on a side
    ImVec2 before(0.0f, 0.0f);
    bool has_before = false;
    for (int i = 0; i <= 4 * kSteps; ++i) {
        const double along = static_cast<double>(i % kSteps) / kSteps;
        const int side = (i / kSteps) % 4;
        const glm::dvec3 at = side == 0 ? on_land(along, 0.0) : side == 1 ? on_land(1.0, along) : side == 2 ? on_land(1.0 - along, 1.0) : on_land(0.0, 1.0 - along);
        const glm::vec4 clip = projection * view * glm::vec4(glm::vec3(at - camera.position), 1.0f);
        if (clip.w <= 0.1f) {
            has_before = false;
            continue;
        }
        const ImVec2 now(corner.x + (clip.x / clip.w * 0.5f + 0.5f) * size.x, corner.y + (0.5f - clip.y / clip.w * 0.5f) * size.y);
        if (has_before) {
            draw->AddLine(before, now, IM_COL32(255, 220, 80, 255), 2.0f);
        }
        before = now;
        has_before = true;
    }
    draw->PopClipRect();

    const glm::dvec3 middle = on_land(0.5, 0.5);
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), glm::vec3(middle - camera.position));
    const float snap[3] = {grid_step_, grid_step_, grid_step_};
    const bool snapping = snap_ != ImGui::GetIO().KeyCtrl;
    if (ImGuizmo::Manipulate(&view[0][0], &projection[0][0], ImGuizmo::TRANSLATE, ImGuizmo::WORLD, &matrix[0][0], nullptr, snapping ? snap : nullptr)) {
        land_drag_ += camera.position + glm::dvec3(glm::vec3(matrix[3])) - middle;
    }
    if (!ImGuizmo::IsUsing() && land_drag_ != glm::dvec3(0.0)) {
        // To the millimeter: the handle works in floats.
        const glm::dvec3 origin = glm::round((document_.GetLevel().world_origin + land_drag_) * 1000.0) / 1000.0;
        land_drag_ = glm::dvec3(0.0);
        char text[128];
        std::snprintf(text, sizeof(text), "%.10g %.10g %.10g", origin.x, origin.y, origin.z);
        ui_.Run("land.move", {{"position", text}});
    }
}

// --- The level's tree ---

void EditorApp::EntityNode(flecs::entity entity) {
    const std::vector<flecs::entity> children = document_.GetScene().GetChildren(entity, true);
    const bool of_prefab = entity.has<FromPrefab>();
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (children.empty()) {
        flags |= ImGuiTreeNodeFlags_Leaf;
    }
    if (document_.IsSelected(entity)) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    const std::string path = document_.GetEntityPath(entity);
    std::string label = entity.name().c_str();
    if (label.empty()) {
        label = "(entity)";
    }
    const std::string prefab = document_.GetScene().GetPrefab(entity);
    if (!prefab.empty()) {
        label += "  [" + prefab + "]";
    }
    // What a prefab made is dimmed, and folded until it is opened.
    if (of_prefab) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetColorU32(ImGuiCol_TextDisabled));
    }
    const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<std::uintptr_t>(entity.id())), flags, "%s", label.c_str());
    if (of_prefab) {
        ImGui::PopStyleColor();
    }
    if (ImGui::BeginPopupContextItem()) {
        ui_.MenuItem("entity.duplicate", {{"entity", path}});
        ui_.MenuItem("entity.delete", {{"entity", path}});
        ImGui::Separator();
        if (!config_.prefab_folder.empty()) {
            ui_.MenuItem("prefab.save", {{"entity", path}}, prefab.empty() ? "Save as prefab" : "Save as a variant");
        }
        if (!prefab.empty()) {
            ui_.MenuItem("prefab.open", {{"prefab", prefab}});
            if (!of_prefab) {
                ui_.MenuItem("prefab.unpack", {{"entity", path}});
            }
        }
        ImGui::EndPopup();
    }
    if (!entity.is_alive()) {
        if (open) {
            ImGui::TreePop();
        }
        return;
    }
    // Selected when the button goes up, or dragging an entity would put it into the inspector in place of
    // the one it is dragged onto.
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        pressed_entity_ = entity.id();
    }
    if (pressed_entity_ == entity.id() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        pressed_entity_ = 0;
        if (ImGui::IsItemHovered() && ImGui::GetDragDropPayload() == nullptr) {
            ui_.Run(ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift ? "selection.toggle" : "selection.set", {{"entity", path}});
        }
    }
    if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("poligon_entity", path.data(), path.size());
        ImGui::TextUnformatted(label.c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("poligon_entity")) {
            ui_.Run("entity.reparent", {{"entity", std::string(static_cast<const char*>(payload->Data), static_cast<size_t>(payload->DataSize))}, {"parent", path}});
        }
        ImGui::EndDragDropTarget();
    }
    if (open) {
        for (const flecs::entity child : children) {
            if (child.is_alive()) {
                EntityNode(child);
            }
        }
        ImGui::TreePop();
    }
}

// The running game's entities, as the level's tree; a click shows one in the inspector.
void EditorApp::GameNode(Scene& scene, flecs::entity entity) {
    const std::vector<flecs::entity> children = scene.GetChildren(entity, true);
    const std::string path = scene.GetEntityPath(entity);
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | (children.empty() ? ImGuiTreeNodeFlags_Leaf : 0) |
                               (path == play_selected_ ? ImGuiTreeNodeFlags_Selected : 0);
    const std::string name = entity.name().c_str();
    const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<std::uintptr_t>(entity.id())), flags, "%s", name.empty() ? "(entity)" : name.c_str());
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        ui_.Run("play.select", {{"entity", path}});
    }
    if (open) {
        for (const flecs::entity child : children) {
            GameNode(scene, child);
        }
        ImGui::TreePop();
    }
}

void EditorApp::LevelWindow() {
    if (session_ != nullptr) {
        Scene& scene = session_->GetScene();
        ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "The game (tick %lld)", static_cast<long long>(session_->GetTickCount()));
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##find", "find", play_filter_, sizeof(play_filter_));
        ImGui::SeparatorText("Entities of the game");
        if (play_filter_[0] != '\0') {
            for (const flecs::entity entity : scene.ListEntities(true)) {
                const std::string path = scene.GetEntityPath(entity);
                if (path.find(play_filter_) != std::string::npos) {
                    ui_.Selectable("play.select", {{"entity", path}}, path.c_str(), path == play_selected_);
                }
            }
            return;
        }
        for (const flecs::entity root : scene.GetRoots()) {
            GameNode(scene, root);
        }
        return;
    }
    if (document_.IsPrefab()) {
        ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f), "prefab %s", document_.GetPrefabName(document_.GetPath()).c_str());
        ImGui::SameLine();
        ui_.SmallButton("level.save");
        ImGui::SameLine();
        ui_.SmallButton("prefab.close");
    }
    ui_.SmallButton("entity.add", {}, "+ entity");
    ImGui::SameLine();
    ImGui::TextDisabled("(drop here: top level)");
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("poligon_entity")) {
            ui_.Run("entity.reparent", {{"entity", std::string(static_cast<const char*>(payload->Data), static_cast<size_t>(payload->DataSize))}, {"parent", ""}});
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##find", "find: name, prefab, component, value", level_filter_, sizeof(level_filter_));
    if (level_filter_[0] != '\0') {
        // What is found, as a plain list.
        for (const flecs::entity entity : FindEntities(document_, level_filter_)) {
            const std::string path = document_.GetEntityPath(entity);
            const bool too = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
            ui_.Selectable(too ? "selection.toggle" : "selection.set", {{"entity", path}}, path.c_str(), document_.IsSelected(entity));
        }
        return;
    }
    if (!document_.GetLevel().world.empty()) {
        // No entity: it belongs to the level. Its settings are in the Land window.
        ui_.Selectable("land.select", {}, ("land  " + document_.GetLevel().world).c_str(), land_selected_);
    }
    ImGui::SeparatorText("Entities");
    for (const flecs::entity root : document_.GetScene().GetRoots()) {
        if (root.is_alive()) {
            EntityNode(root);
        }
    }
    ImGui::SeparatorText("Things put by hand (objects)");
    for (size_t i = 0; i < document_.GetLevel().objects.size(); ++i) {
        const std::string label = document_.GetLevel().objects[i].asset + "##object" + std::to_string(i);
        ui_.Selectable("selection.set", {{"object", std::to_string(i)}}, label.c_str(), document_.GetSelection().object == static_cast<int>(i));
    }
}

// --- The inspector ---

// One member of a component as a widget; changes are the command entity.set.
void EditorApp::MemberWidget(flecs::entity entity, const std::string& entity_path, flecs::entity_t component, const ecs_member_t& member) {
    // The running game's entity (GameInspector) or the level's.
    const bool game = in_game_inspector_ && session_ != nullptr;
    Scene& scene = game ? session_->GetScene() : document_.GetScene();
    flecs::world& world = scene.GetWorld();
    const std::string component_name = ecs_get_name(world.c_ptr(), component);
    const std::string path = component_name + "." + member.name;
    const char* data = static_cast<const char*>(entity.get(component)) + member.offset;
    const std::string label = std::string(member.name) + "##" + path;
    const auto call = [&](const std::string& value) {
        CommandCall set;
        set.name = game ? "play.set" : "entity.set";
        set.arguments = {{"entity", entity_path}, {"member", path}, {"value", value}};
        return set;
    };
    const auto set = [&](const std::string& value) {
        if (game) {
            ui_.Run(call(value));
            return;
        }
        commands_.BeginLive(entity_path);
        const CommandResult result = commands_.RunLive(call(value));
        if (!result.ok) {
            Say(FormatCommandResult(result), true);
        }
    };
    const auto activated = [&]() {
        if (!game && ImGui::IsItemActivated()) {
            commands_.BeginLive(entity_path);
        }
    };
    const MemberDescription* description = scene.FindDescription(path);
    float low = 0.0f;
    float high = 0.0f;
    if (description != nullptr && description->minimum < description->maximum) {
        low = static_cast<float>(description->minimum);
        high = static_cast<float>(description->maximum);
    }
    const ImGuiSliderFlags clamp = low < high ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
    const auto tooltip = [&]() {
        std::string text = description != nullptr ? description->text + "\n" : std::string();
        text += path;
        if (low < high) {
            char range[80];
            std::snprintf(range, sizeof(range), "   (%g to %g)", static_cast<double>(low), static_cast<double>(high));
            text += range;
        }
        ShowTooltip(text);
    };
    const flecs::entity_t type = member.type;
    if (member.count > 1) {
        ImGui::TextDisabled("%s: (array)", member.name);
    } else if (type == world.component<float>().id()) {
        float value;
        std::memcpy(&value, data, sizeof(value));
        if (ImGui::DragFloat(label.c_str(), &value, 0.01f, low, high, "%.3f", clamp)) {
            set(FormatNumbers(&value, 1));
        }
        activated();
    } else if (type == world.component<double>().id()) {
        double value;
        std::memcpy(&value, data, sizeof(value));
        if (ImGui::DragScalar(label.c_str(), ImGuiDataType_Double, &value, 0.01f)) {
            set(FormatNumbers(&value, 1));
        }
        activated();
    } else if (type == world.component<bool>().id()) {
        bool value;
        std::memcpy(&value, data, sizeof(value));
        if (ImGui::Checkbox(label.c_str(), &value)) {  // command: entity.set
            set(value ? "1" : "0");
        }
    } else if (type == world.component<glm::vec3>().id()) {
        glm::vec3 value;
        std::memcpy(&value, data, sizeof(value));
        if (ImGui::DragFloat3(label.c_str(), &value.x, 0.01f)) {
            set(FormatNumbers(&value.x, 3));
        }
        activated();
    } else if (type == world.component<glm::dvec3>().id()) {
        glm::dvec3 value;
        std::memcpy(&value, data, sizeof(value));
        if (ImGui::DragScalarN(label.c_str(), ImGuiDataType_Double, &value.x, 3, 0.01f)) {
            set(FormatNumbers(&value.x, 3));
        }
        activated();
    } else if (type == world.component<glm::quat>().id()) {
        glm::quat value;
        std::memcpy(&value, data, sizeof(value));
        glm::vec3 degrees = glm::degrees(glm::eulerAngles(value));
        if (ImGui::DragFloat3((std::string(member.name) + " (degrees)##" + path).c_str(), &degrees.x, 0.5f)) {
            const glm::quat turned = glm::normalize(glm::quat(glm::radians(degrees)));
            const float rotation[4] = {turned.x, turned.y, turned.z, turned.w};
            set(FormatNumbers(rotation, 4));
        }
        activated();
    } else if (type == world.component<Color>().id()) {
        Color value;
        std::memcpy(&value, data, sizeof(value));
        if (ImGui::ColorEdit4(label.c_str(), &value.r, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR)) {
            set(FormatNumbers(&value.r, 4));
        }
        activated();
    } else if (type == world.component<AssetRef>().id()) {
        AssetRef value;
        std::memcpy(&value, data, sizeof(value));
        const std::string name = scene.GetAssetName(value);
        const bool is_sound = component == world.component<SoundSource>().id();
        const bool is_override = component == world.component<MaterialOverride>().id();
        const bool is_part = is_override && std::strncmp(member.name, "part", 4) == 0;
        const std::vector<std::string> choices = is_sound ? sounds_ : is_part ? scene.GetMaterialParts(entity) : is_override ? materials_ : models_;
        const ItemKind dropped = is_sound ? ItemKind::Sound : is_override ? ItemKind::Material : ItemKind::Model;
        const bool open = ImGui::BeginCombo(label.c_str(), name.empty() ? "-" : name.c_str());
        // A model or a sound dropped here from the files.
        if (ImGui::BeginDragDropTarget()) {
            const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("poligon_item");
            if (payload != nullptr) {
                const std::string text(static_cast<const char*>(payload->Data), static_cast<size_t>(payload->DataSize));
                if (!is_part && static_cast<ItemKind>(text[0] - 'a') == dropped) {
                    ui_.Run(call(text.substr(1)));
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (open) {
            ui_.Selectable("entity.set", call("-").arguments, "-", name.empty());
            for (const std::string& choice : choices) {
                ui_.Selectable("entity.set", call(choice).arguments, choice.c_str(), choice == name);
            }
            ImGui::EndCombo();
        }
    } else if (type == world.component<EntityRef>().id()) {
        EntityRef value;
        std::memcpy(&value, data, sizeof(value));
        if (game) {
            ImGui::TextDisabled("%s: %s", member.name, scene.GetEntityRefText(entity, value).c_str());
        } else {
            EntityRefWidget(entity, call("").arguments, label, value);
        }
    } else {
        std::string now;
        for (const std::string& line : scene.GetComponentLines(entity, component, false)) {
            if (line.rfind(path + " ", 0) == 0) {
                now = line.substr(path.size() + 1);
            }
        }
        if (ecs_has(world.c_ptr(), type, EcsEnum)) {
            if (ImGui::BeginCombo(label.c_str(), now.c_str())) {
                std::vector<std::string> names;
                world.entity(type).children([&](flecs::entity constant) { names.push_back(constant.name().c_str()); });
                for (const std::string& name : names) {
                    ui_.Selectable("entity.set", call(name).arguments, name.c_str(), name == now);
                }
                ImGui::EndCombo();
            }
        } else {
            // Anything else (whole numbers, clips and joints by name, structs of the game): as text.
            char buffer[256];
            std::snprintf(buffer, sizeof(buffer), "%s", now.c_str());
            if (ImGui::InputText(label.c_str(), buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
                ui_.Run(call(buffer));
            }
        }
    }
    tooltip();
}

// Another entity: dragged here from the Level window, or chosen from the list.
void EditorApp::EntityRefWidget(flecs::entity holder, std::map<std::string, std::string> arguments, const std::string& label, EntityRef value) {
    const flecs::entity target = value.Get(document_.GetWorld());
    const std::string path = target ? document_.GetEntityPath(target) : std::string();
    const std::string text = target ? path : document_.GetScene().GetEntityRefText(holder, value);
    const bool lost = !target && value.id != 0;
    const auto give = [&arguments](const std::string& to) {
        arguments["value"] = to;
        return arguments;
    };
    if (lost) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.3f, 1.0f));
    }
    const bool open = ImGui::BeginCombo(label.c_str(), lost ? (text == "-" ? "(deleted)" : (text + " (not there)").c_str()) : path.empty() ? "- (drag an entity here)" : path.c_str());
    if (lost) {
        ImGui::PopStyleColor();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("poligon_entity")) {
            ui_.Run("entity.set", give(std::string(static_cast<const char*>(payload->Data), static_cast<size_t>(payload->DataSize))));
        }
        ImGui::EndDragDropTarget();
    }
    if (open) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##find", "find", entity_filter_, sizeof(entity_filter_));
        ui_.Selectable("entity.set", give("-"), "-", value.id == 0);
        if (target) {
            ui_.Selectable("selection.set", {{"entity", path}}, "(select it)", false);
        }
        for (const flecs::entity one : entity_filter_[0] != '\0' ? FindEntities(document_, entity_filter_) : document_.GetScene().ListEntities(true)) {
            const std::string one_path = document_.GetEntityPath(one);
            ui_.Selectable("entity.set", give(one_path), one_path.c_str(), one == target);
        }
        ImGui::EndCombo();
    } else if (ImGui::IsItemDeactivated()) {
        entity_filter_[0] = '\0';
    }
}

// An entity of the running game: its values change at once and go with the game; "keep" (a right click on a
// value, or "keep all") puts them into the level.
void EditorApp::GameInspector() {
    Scene& scene = session_->GetScene();
    const flecs::entity entity = play_selected_.empty() ? flecs::entity() : scene.FindEntityByPath(play_selected_);
    if (!entity) {
        ImGui::TextDisabled("The game runs. Choose one of its entities in the Level window.");
        return;
    }
    const std::string path = play_selected_;
    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "%s  (in the game)", path.c_str());
    ImGui::SameLine();
    ui_.SmallButton("play.keep", {{"entity", path}, {"add", "1"}}, "keep all");
    ImGui::TextDisabled("Changes go when the game ends; a right click on one keeps it.");
    in_game_inspector_ = true;
    for (const flecs::entity_t component : scene.GetComponents()) {
        if (!entity.is_alive() || !entity.has(component)) {
            continue;
        }
        const std::string component_name = ecs_get_name(scene.GetWorld().c_ptr(), component);
        const bool open = ImGui::CollapsingHeader(component_name.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        if (ImGui::BeginPopupContextItem(("keep " + component_name).c_str())) {
            ui_.MenuItem("play.keep", {{"entity", path}, {"member", component_name}}, "Keep all of it");
            ImGui::EndPopup();
        }
        const EcsStruct* structure = ecs_get(scene.GetWorld().c_ptr(), component, EcsStruct);
        if (!open || structure == nullptr) {
            continue;
        }
        const int count = ecs_vec_count(&structure->members);
        const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
        for (int i = 0; i < count; ++i) {
            const std::string member_path = component_name + "." + members[i].name;
            MemberWidget(entity, path, component, members[i]);
            if (ImGui::BeginPopupContextItem(("keep " + member_path).c_str())) {
                ui_.MenuItem("play.keep", {{"entity", path}, {"member", member_path}}, "Keep in the level");
                ImGui::EndPopup();
            }
        }
    }
    in_game_inspector_ = false;
}

void EditorApp::InspectorWindow() {
    if (session_ != nullptr) {
        GameInspector();
        return;
    }
    const EditorSelection selection = document_.GetSelection();
    if (selection.entity && selection.entity.is_alive()) {
        EntityInspector(selection.entity);
    } else if (selection.object >= 0) {
        ObjectInspector(selection.object);
    } else {
        ImGui::TextDisabled(land_selected_ ? "The land: see the Land window." : "Nothing selected. Click in the scene or in the Level window.");
    }
}

void EditorApp::EntityInspector(flecs::entity entity) {
    flecs::world& world = document_.GetWorld();
    const std::string entity_path = document_.GetEntityPath(entity);
    char name[128];
    std::snprintf(name, sizeof(name), "%s", entity.name().c_str());
    if (ImGui::InputText("name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue)) {
        ui_.Run("entity.rename", {{"entity", entity_path}, {"name", name}});
        return;
    }
    Scene& scene = document_.GetScene();
    const flecs::entity whole = scene.GetPrefabRoot(entity);
    if (whole) {
        const std::string prefab = scene.GetPrefab(whole);
        ImGui::TextDisabled("%s prefab %s", whole == entity ? "from" : "part of", prefab.c_str());
        ImGui::SameLine();
        ui_.SmallButton("prefab.open", {{"prefab", prefab}}, "open");
        const std::vector<PrefabChange> changes = scene.GetPrefabChanges(entity);
        if (!changes.empty() && ImGui::TreeNode("changes", "changed: %d", static_cast<int>(changes.size()))) {
            for (size_t i = 0; i < changes.size(); ++i) {
                const std::string at = document_.GetEntityPath(changes[i].entity);
                const std::string& text = changes[i].text;
                const std::string key = text.substr(0, text.find(' '));
                const std::string change = key.find('.') != std::string::npos ? key : text;
                ImGui::PushID(static_cast<int>(i));
                if (ui_.SmallButton("prefab.apply", {{"entity", at}, {"change", change}}, "apply")) {
                    ImGui::PopID();
                    ImGui::TreePop();
                    return;
                }
                ImGui::SameLine();
                if (ui_.SmallButton("prefab.revert", {{"entity", at}, {"change", change}}, "revert")) {
                    ImGui::PopID();
                    ImGui::TreePop();
                    return;
                }
                ImGui::PopID();
                ImGui::SameLine();
                ImGui::TextUnformatted(((changes[i].entity == entity ? std::string() : at.substr(std::min(at.size(), entity_path.size() + 1)) + ": ") + text).c_str());
            }
            if (ui_.SmallButton("prefab.apply", {{"entity", entity_path}}, "apply all")) {
                ImGui::TreePop();
                return;
            }
            ImGui::SameLine();
            if (ui_.SmallButton("prefab.revert", {{"entity", entity_path}}, "revert all")) {
                ImGui::TreePop();
                return;
            }
            ImGui::TreePop();
        }
    }
    const std::vector<flecs::entity> selected = document_.GetSelectedEntities();
    if (selected.size() > 1) {
        ImGui::TextDisabled("and %d more: a change goes to all that have the component", static_cast<int>(selected.size()) - 1);
    }
    for (const MissingComponent& missing : document_.GetScene().FindMissingComponents(entity)) {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "%s does nothing without a %s", missing.component.c_str(), missing.needed.c_str());
        ImGui::SameLine();
        ui_.SmallButton("component.add", {{"entity", entity_path}, {"component", missing.needed}}, ("add it##" + missing.component + missing.needed).c_str());
    }
    for (const flecs::entity_t component : document_.GetScene().GetComponents()) {
        if (!entity.is_alive() || !entity.has(component)) {
            continue;
        }
        const std::string component_name = ecs_get_name(world.c_ptr(), component);
        // Every selected entity that has it, the one shown among them.
        std::string all_with;
        for (const flecs::entity one : selected) {
            if (one.has(component)) {
                all_with += (all_with.empty() ? "" : " ") + document_.GetEntityPath(one);
            }
        }
        bool keep = true;
        const std::vector<std::string> needing = document_.GetScene().FindComponentsNeeding(entity, component_name);
        const bool can_remove = component != world.component<Transform>().id() && needing.empty();
        const bool open = ImGui::CollapsingHeader(component_name.c_str(), can_remove ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen);
        if (const MemberDescription* description = document_.GetScene().FindDescription(component_name)) {
            ShowTooltip(needing.empty() ? description->text : description->text + "\nneeded by " + needing[0]);
        }
        if (open && !FindScript(component_name).empty()) {
            ImGui::PushID(component_name.c_str());
            ui_.SmallButton("script.open", {{"name", component_name}}, "open the code");
            ImGui::PopID();
        }
        if (open) {
            if (const EcsStruct* structure = ecs_get(world.c_ptr(), component, EcsStruct)) {
                const int count = ecs_vec_count(&structure->members);
                const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
                // Values that differ from the prefab's, marked; a right click applies or reverts one.
                std::set<std::string> changed;
                if (whole) {
                    for (const std::string& line : scene.GetComponentLines(entity, component, true)) {
                        changed.insert(line.substr(0, line.find(' ')));
                    }
                }
                for (int i = 0; i < count; ++i) {
                    const std::string member_path = component_name + "." + members[i].name;
                    const bool is_changed = changed.count(member_path) != 0;
                    if (is_changed) {
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.75f, 1.0f, 1.0f));
                    }
                    MemberWidget(entity, all_with, component, members[i]);
                    if (is_changed) {
                        ImGui::PopStyleColor();
                        bool done = false;
                        if (ImGui::BeginPopupContextItem(member_path.c_str())) {
                            done = ui_.MenuItem("prefab.apply", {{"entity", entity_path}, {"change", member_path}});
                            done = ui_.MenuItem("prefab.revert", {{"entity", entity_path}, {"change", member_path}}) || done;
                            ImGui::EndPopup();
                        }
                        if (done || !entity.is_alive()) {
                            return;
                        }
                    }
                }
            }
        }
        if (!keep) {
            ui_.Run("component.remove", {{"entity", all_with}, {"component", component_name}});
            return;
        }
    }
    if (ImGui::BeginCombo("##add", "add a component")) {
        for (const flecs::entity_t component : document_.GetScene().GetComponents()) {
            const std::string component_name = ecs_get_name(world.c_ptr(), component);
            if (!entity.has(component)) {
                ui_.Selectable("component.add", {{"component", component_name}}, component_name.c_str(), false);
                if (const MemberDescription* description = document_.GetScene().FindDescription(component_name)) {
                    ShowTooltip(description->text);
                }
            }
        }
        if (!project_.module.empty()) {
            ImGui::Separator();
            ui_.Selectable("script.new", {{"entity", entity_path}}, "a new script...", false);
        }
        ImGui::EndCombo();
    }
}

void EditorApp::ObjectInspector(int index) {
    const LevelObject object = document_.GetLevel().objects[static_cast<size_t>(index)];
    ImGui::Text("object %s", object.asset.c_str());
    const auto set = [&](const std::map<std::string, std::string>& values) {
        commands_.BeginLive();
        CommandCall call;
        call.name = "object.set";
        call.arguments = values;
        call.arguments["object"] = std::to_string(index);
        commands_.RunLive(call);
    };
    const auto activated = [&]() {
        if (ImGui::IsItemActivated()) {
            commands_.BeginLive();
        }
    };
    glm::dvec2 position = object.position;
    if (ImGui::DragScalarN("x, z", ImGuiDataType_Double, &position.x, 2, 0.05f)) {
        set({{"x", FormatNumbers(&position.x, 1)}, {"z", FormatNumbers(&position.y, 1)}});
    }
    activated();
    float turn = object.turn_degrees;
    if (ImGui::DragFloat("turn (degrees)", &turn, 0.5f)) {
        set({{"turn", FormatNumbers(&turn, 1)}});
    }
    activated();
    float scale = object.scale;
    if (ImGui::DragFloat("scale", &scale, 0.01f, 0.01f, 100.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp)) {
        set({{"scale", FormatNumbers(&scale, 1)}});
    }
    activated();
}

} // namespace poligon
