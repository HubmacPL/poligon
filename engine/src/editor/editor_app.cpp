// The editor's windows (Dear ImGui) and handles (ImGuizmo) over an EditorDocument.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

#include <imgui.h>
// After imgui.h, whose types it uses.
#include <ImGuizmo.h>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/core/command_line.h"
#include "poligon/core/crash_handler.h"
#include "poligon/core/platform.h"
#include "poligon/debug/debug_ui.h"
#include "poligon/debug/free_camera.h"
#include "poligon/editor/editor.h"
#include "poligon/editor/project_template.h"
#include "poligon/render/renderer.h"
#include "poligon/scene/project.h"
#include "poligon/scene/scene_level.h"
#include "editor_land.h"

namespace poligon {

namespace {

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

constexpr float kFarPlane = 12000.0f;

// Starts another program and goes on.
bool StartProgram(const std::string& program, const std::vector<std::string>& arguments) {
    std::string command = "start \"\" \"" + program + "\"";
    for (const std::string& argument : arguments) {
        command += " \"" + argument + "\"";
    }
    return std::system(command.c_str()) == 0;
}

// Cooks a project's asset list into its cooked folder; what there is to say about it.
std::string CookProject(const Project& project, Renderer& renderer) {
    const std::string list_path = project.GetPath(project.asset_list);
    const std::string cooked = project.GetPath(project.cooked);
    std::error_code ec;
    std::filesystem::create_directories(cooked, ec);
    if (!std::filesystem::exists(list_path, ec)) {
        return "no asset list " + list_path;
    }
    AssetList list;
    std::string error;
    if (!LoadAssetList(list_path.c_str(), list, error)) {
        return error;
    }
    const CookReport report =
        CookAssets(list, list_path.c_str(), project.GetPath(project.asset_sources).c_str(), cooked.c_str(), &renderer);
    std::string text = "assets: " + std::to_string(report.cooked) + " cooked, " + std::to_string(report.up_to_date) + " up to date";
    if (!report.errors.empty()) {
        text += ", " + std::to_string(report.errors.size()) + " failed: " + report.errors[0];
    }
    return text;
}

class EditorApp {
public:
    EditorApp(const EditorConfig& config, const Project& project, const std::string& program, Renderer& renderer, AssetLibrary* assets,
              bool headless)
        : config_(config),
          project_(project),
          program_(program),
          renderer_(renderer),
          assets_(assets),
          document_(SceneServices{&renderer, assets, nullptr, nullptr, false},
                    config.prefab_folder.empty() ? PrefabSource() : MakePrefabFolderSource(config.prefab_folder),
                    config.register_components, config.level_words),
          land_(document_, renderer, assets, config.land_folder, headless) {
        marker_mesh_ = renderer.CreateCubeMesh();
        settings_.sun.direction = {-0.5f, -0.8f, -0.3f};
        settings_.sun.color = {2.4f, 2.3f, 2.1f, 1.0f};
        settings_.post.auto_exposure = true;
        camera_.SetFromCamera(Camera{});
        ReadAssetNames();
    }

    EditorDocument& GetDocument() { return document_; }
    bool WantsToQuit() const { return quit_; }
    // The window was closed: with unsaved changes it asks first.
    void Close() { Ask([this] { quit_ = true; }); }
    std::string& GetMessage() { return message_; }

    EditorLand& GetEditorLand() { return land_; }
    RenderSettings& GetSettings() { return settings_; }

    // "X,Y,Z,TURN,TILT" (commas or spaces), degrees as FreeCamera's; a Y that begins with + is meters
    // above the ground there. For pictures of any place without a window.
    bool SetCamera(const std::string& text) {
        std::string spaced = text;
        std::replace(spaced.begin(), spaced.end(), ',', ' ');
        std::istringstream stream(spaced);
        std::vector<std::string> words;
        for (std::string word; stream >> word;) {
            words.push_back(word);
        }
        double values[5] = {};
        if (words.size() != 5) {
            return false;
        }
        for (size_t i = 0; i < 5; ++i) {
            char* end = nullptr;
            values[i] = std::strtod(words[i].c_str(), &end);
            if (*end != '\0' || !std::isfinite(values[i])) {
                return false;
            }
        }
        camera_.position = glm::dvec3(values[0], values[1], values[2]);
        if (words[1][0] == '+' && land_.GetLand() != nullptr) {
            camera_.position.y += land_.GetLand()->GetHeight(values[0], values[2]);
        }
        camera_.yaw_degrees = static_cast<float>(values[3]);
        camera_.pitch_degrees = glm::clamp(static_cast<float>(values[4]), -89.0f, 89.0f);
        return true;
    }

    // For tests: the first entity (its inspector and handle) and then the first thing put by hand
    // selected, every window's content shown.
    void ShowAll() {
        show_all_ = true;
        land_.ShowAll();
    }

    // After a level was opened or made: its look, its land, and the view at its start.
    void LevelChanged() {
        LoadLookOfLevel();
        land_.LevelChanged();
        GoToStart();
    }

    void GoToStart() {
        if (land_.GetLand() != nullptr) {
            const LevelStart start = land_.GetLand()->GetStart();
            camera_.position = start.position + glm::dvec3(0.0, 3.0, 0.0);
            camera_.yaw_degrees = start.turn_degrees;
            camera_.pitch_degrees = -5.0f;
        }
    }

    void LoadLookOfLevel() {
        const Level& level = document_.GetLevel();
        if (!level.render_settings.empty() && !document_.GetPath().empty()) {
            const std::string path =
                (std::filesystem::path(document_.GetPath()).parent_path() / level.render_settings).lexically_normal().string();
            std::string error;
            RenderSettings settings = settings_;
            if (LoadRenderSettings(path.c_str(), settings, error)) {
                settings_ = settings;
            }
        }
    }

    void Frame() {
        WatchAssetList();
        WatchLevelFile();
        if (land_.TakeAdded()) {
            GoToStart();
        }
        document_.UpdateWorldTransforms();
        Camera camera = camera_.ToCamera(Camera{});
        camera.far_plane = kFarPlane;
        if (renderer_.IsDebugUiActive()) {
            if (!ImGui::GetIO().WantCaptureKeyboard) {
                FlyFreeCamera(renderer_, camera_, ImGui::GetIO().KeyShift ? 30.0f : 8.0f);
            }
            camera = camera_.ToCamera(Camera{});
            camera.far_plane = kFarPlane;
        }
        Environment environment = settings_.environment;
        renderer_.SetPostSettings(settings_.post);
        land_.Update(camera.position, settings_.quality, editing_);
        const std::string land_message = land_.TakeMessage();
        if (!land_message.empty()) {
            message_ = land_message;
            std::printf("editor: %s\n", message_.c_str());
        }
        renderer_.BeginFrame(camera, settings_.sun, environment);
        land_.Draw(camera);
        document_.GetScene().Draw(renderer_);
        DrawObjectsAndMarkers();
        if (renderer_.IsDebugUiActive()) {
            ImGuizmo::BeginFrame();  // only inside the frame Renderer::BeginFrame began
            Windows(camera);
        }
        renderer_.EndFrame();
    }

private:
    // Every file with this ending in a folder and below, as its path there without the ending.
    static std::vector<std::string> ListFiles(const std::string& folder, const std::string& ending) {
        std::vector<std::string> names;
        std::error_code ec;
        if (folder.empty() || !std::filesystem::is_directory(folder, ec)) {
            return names;
        }
        for (const auto& file : std::filesystem::recursive_directory_iterator(folder, ec)) {
            const std::string path = std::filesystem::relative(file.path(), folder, ec).generic_string();
            if (path.size() > ending.size() && path.compare(path.size() - ending.size(), ending.size(), ending) == 0) {
                names.push_back(path.substr(0, path.size() - ending.size()));
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    std::filesystem::file_time_type AssetListTime() const {
        std::error_code ec;
        const auto time = std::filesystem::last_write_time(config_.asset_list, ec);
        return ec ? std::filesystem::file_time_type::min() : time;
    }

    void Cook() {
        message_ = CookProject(project_, renderer_);
        std::printf("editor: %s\n", message_.c_str());
        failed_.clear();
        ReadAssetNames();
    }

    // Twice a second: a level that another program (an agent, a text editor) wrote is read again, or
    // asked about when there are changes of one's own. Only once the file has been the same for two
    // looks: it may be in the middle of being written.
    void WatchLevelFile() {
        if (!renderer_.IsDebugUiActive() || editing_ || conflict_ || ++level_frames_ % 30 != 0) {
            return;
        }
        std::string text;
        if (!document_.IsChangedOnDisk(text)) {
            seen_text_.clear();
            return;
        }
        if (text != seen_text_) {
            seen_text_ = text;
            return;
        }
        if (text == refused_text_) {
            return;  // said already that it does not read
        }
        if (document_.IsDirty()) {
            conflict_ = true;
        } else {
            ReloadLevel();
        }
    }

    void ReloadLevel() {
        std::string error;
        if (document_.Reload(error)) {
            message_ = "read again: the level was changed on disk (Ctrl+Z takes it back)";
            LoadLookOfLevel();
            land_.LevelReloaded();
        } else {
            message_ = error;
            refused_text_ = seen_text_;
        }
        std::printf("editor: %s\n", message_.c_str());
        std::fflush(stdout);
    }

    void ConflictDialog() {
        if (!conflict_) {
            return;
        }
        ImGui::OpenPopup("Changed on disk");
        if (ImGui::BeginPopupModal("Changed on disk", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s was changed by another program,", document_.GetPath().c_str());
            ImGui::TextUnformatted("and there are changes here that are not saved.");
            if (ImGui::Button("Read the file (Ctrl+Z brings yours back)")) {
                ReloadLevel();
                conflict_ = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Keep mine (saving writes over it)")) {
                document_.KeepOverDisk();
                conflict_ = false;
            }
            if (!conflict_) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    // Once a second: an asset list that was changed beside is cooked.
    void WatchAssetList() {
        if (!project_.path.empty() && ++frames_ % 60 == 0 && AssetListTime() != list_time_) {
            Cook();
        }
    }

    void ReadAssetNames() {
        models_.clear();
        sounds_.clear();
        ground_textures_.clear();
        prefabs_ = ListFiles(config_.prefab_folder, ".prefab");
        levels_.clear();
        if (!project_.path.empty()) {
            for (const std::string& level : ListFiles(project_.GetPath(project_.levels), ".level")) {
                if (level.size() < 5 || level.compare(level.size() - 5, 5, ".play") != 0) {  // Play's own copy
                    levels_.push_back(level);
                }
            }
        }
        list_time_ = AssetListTime();
        AssetList list;
        std::string error;
        if (!config_.asset_list.empty() && !LoadAssetList(config_.asset_list.c_str(), list, error)) {
            message_ = error;
        }
        for (const AssetEntry& entry : list.entries) {
            if (entry.kind == AssetKind::Model) {
                models_.push_back(entry.name);
            } else if (entry.kind == AssetKind::Sound) {
                sounds_.push_back(entry.name);
            } else if (entry.kind == AssetKind::Texture && entry.name.size() > 6 &&
                       entry.name.compare(entry.name.size() - 6, 6, "_color") == 0) {
                ground_textures_.push_back(entry.name.substr(0, entry.name.size() - 6));
            }
        }
        land_.SetAssetNames(models_, ground_textures_);
    }

    void DrawObjectsAndMarkers() {
        EditorDocument& document = document_;
        for (size_t i = 0; i < document.GetLevel().objects.size(); ++i) {
            const LevelObject& object = document.GetLevel().objects[i];
            const LoadedModel* model = nullptr;
            if (assets_ != nullptr) {
                model = assets_->FindModel(object.asset);
                if (model == nullptr && failed_.count(object.asset) == 0) {
                    std::string error;
                    model = assets_->LoadModel(renderer_, object.asset, error);
                    if (model == nullptr) {
                        failed_.insert(object.asset);
                    }
                }
            }
            if (model != nullptr) {
                DrawModel(renderer_, model->render, document.GetObjectTransform(static_cast<int>(i)));
            } else {
                DrawMarker(document.GetObjectTransform(static_cast<int>(i)).position, Color{0.9f, 0.2f, 0.9f, 1.0f});
            }
        }
        // Entities that draw nothing themselves (lights, cameras, sounds, empty ones) as small cubes.
        for (const flecs::entity entity : document.GetScene().ListEntities()) {
            if (!entity.has<ModelRenderer>() && !entity.has<ShapeRenderer>()) {
                const bool selected = document.GetSelection().entity == entity;
                DrawMarker(entity.get<WorldTransform>().position, selected ? Color{1.0f, 0.8f, 0.1f, 1.0f} : Color{0.3f, 0.6f, 1.0f, 1.0f});
            }
        }
    }

    void DrawMarker(const glm::dvec3& position, Color color) {
        Material material;
        material.color = color;
        material.emissive = color;
        renderer_.DrawMesh(marker_mesh_, Transform(position, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.25f)), material);
    }

    // --- Windows ---

    void Windows(const Camera& camera) {
        if (show_all_) {
            const std::vector<flecs::entity> all = document_.GetScene().ListEntities();
            if (++shown_frames_ % 2 == 0 && !document_.GetLevel().objects.empty()) {
                document_.SelectObject(0);
            } else if (!all.empty()) {
                document_.Select(all[static_cast<size_t>(shown_frames_) % all.size()]);
            }
        }
        Shortcuts();
        MenuBar(camera);
        EntitiesWindow();
        InspectorWindow();
        AssetsWindow(camera);
        land_.Window([this] { StartEdit(); });
        Viewport(camera);
        StatusBar();
        FileDialog();
        UnsavedDialog();
        ConflictDialog();
        // A drag of a slider or a handle is one step to undo, from its start to its end.
        if (editing_ && !ImGui::IsAnyItemActive() && !ImGuizmo::IsUsing()) {
            document_.EndChange();
            editing_ = false;
        }
    }

    void StartEdit() {
        if (!editing_) {
            document_.BeginChange();
            editing_ = true;
        }
    }

    void Shortcuts() {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput) {
            return;
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            document_.Undo();
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            document_.Redo();
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            Save();
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
            document_.DuplicateSelection();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
            document_.DeleteSelection();
        }
        if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_W, false)) {
            operation_ = ImGuizmo::TRANSLATE;
        }
        if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_E, false)) {
            operation_ = ImGuizmo::ROTATE;
        }
        if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false)) {
            operation_ = ImGuizmo::SCALE;
        }
    }

    // Does it now, or after the question whether to save what was changed.
    void Ask(const std::function<void()>& action) {
        if (document_.IsDirty() && renderer_.IsDebugUiActive()) {
            asked_action_ = action;
        } else {
            action();
        }
    }

    void UnsavedDialog() {
        if (!asked_action_) {
            return;
        }
        ImGui::OpenPopup("Unsaved changes");
        if (ImGui::BeginPopupModal("Unsaved changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s has changes that are not saved.", document_.GetPath().empty() ? "The new level" : document_.GetPath().c_str());
            bool go = false;
            bool close = false;
            if (!document_.GetPath().empty()) {
                if (ImGui::Button("Save")) {
                    Save();
                    go = !document_.IsDirty();
                    close = true;
                }
                ImGui::SameLine();
            }
            if (ImGui::Button("Do not save")) {
                go = true;
                close = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                close = true;
            }
            if (close) {
                const std::function<void()> action = asked_action_;
                asked_action_ = nullptr;
                ImGui::CloseCurrentPopup();
                if (go) {
                    action();
                }
            }
            ImGui::EndPopup();
        }
    }

    void OpenLevel(const std::string& path) {
        std::string error;
        if (document_.Open(path, error)) {
            message_ = "opened " + path;
            LevelChanged();
        } else {
            message_ = error;
        }
    }

    // A level's path as typed: in a project from its levels folder, with .level at the end.
    std::string LevelPath(const std::string& typed) const {
        std::filesystem::path path(typed);
        if (!project_.path.empty() && path.is_relative()) {
            path = std::filesystem::path(project_.GetPath(project_.levels)) / path;
        }
        if (!path.has_extension()) {
            path += ".level";
        }
        return path.lexically_normal().string();
    }

    // Another project is another editor: its own, when it is built (it knows the game's components),
    // else this program.
    void OpenProject(const std::string& path) {
        Project project;
        std::string error;
        if (!LoadProject(path, project, error)) {
            message_ = error;
            return;
        }
        const std::string own = project.GetPath(project.editor);
        std::error_code ec;
        const std::string program = !own.empty() && std::filesystem::exists(own, ec) ? own : program_;
        if (StartProgram(program, {project.path})) {
            quit_ = true;
        } else {
            message_ = "cannot start " + program;
        }
    }

    void Save() {
        std::string error;
        if (document_.GetPath().empty()) {
            dialog_ = Dialog::SaveAs;
        } else if (document_.IsChangedOnDisk()) {
            conflict_ = true;
        } else if (document_.Save(error)) {
            message_ = "saved " + document_.GetPath();
        } else {
            message_ = error;
        }
    }

    void MenuBar(const Camera& /*camera*/) {
        if (!ImGui::BeginMainMenuBar()) {
            return;
        }
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New project...")) {
                Ask([this] { dialog_ = Dialog::NewProject; });
            }
            if (ImGui::MenuItem("Open project...")) {
                Ask([this] { dialog_ = Dialog::OpenProject; });
            }
            if (!project_.path.empty() && ImGui::MenuItem("Cook assets")) {
                Cook();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("New level")) {
                Ask([this] {
                    document_.New();
                    land_.LevelChanged();
                });
            }
            if (ImGui::MenuItem("Open level...")) {
                Ask([this] { dialog_ = Dialog::Open; });
            }
            if (ImGui::MenuItem("Save", "Ctrl+S")) {
                Save();
            }
            if (ImGui::MenuItem("Save as...")) {
                dialog_ = Dialog::SaveAs;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            if (ImGui::MenuItem("Undo", "Ctrl+Z", false, document_.CanUndo())) {
                document_.Undo();
            }
            if (ImGui::MenuItem("Redo", "Ctrl+Y", false, document_.CanRedo())) {
                document_.Redo();
            }
            if (ImGui::MenuItem("Duplicate", "Ctrl+D")) {
                document_.DuplicateSelection();
            }
            if (ImGui::MenuItem("Delete", "Del")) {
                document_.DeleteSelection();
            }
            if (ImGui::MenuItem("New entity")) {
                document_.AddEntity("entity");
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Handle")) {
            if (ImGui::MenuItem("Move", "W", operation_ == ImGuizmo::TRANSLATE)) {
                operation_ = ImGuizmo::TRANSLATE;
            }
            if (ImGui::MenuItem("Turn", "E", operation_ == ImGuizmo::ROTATE)) {
                operation_ = ImGuizmo::ROTATE;
            }
            if (ImGui::MenuItem("Scale", "R", operation_ == ImGuizmo::SCALE)) {
                operation_ = ImGuizmo::SCALE;
            }
            if (ImGui::MenuItem("In the world", nullptr, mode_ == ImGuizmo::WORLD)) {
                mode_ = mode_ == ImGuizmo::WORLD ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
            }
            ImGui::EndMenu();
        }
        if (!config_.game_program.empty() && ImGui::MenuItem("Play")) {
            Play();
        }
        ImGui::EndMainMenuBar();
    }

    void Play() {
        std::error_code ec;
        if (!std::filesystem::exists(config_.game_program, ec)) {
            message_ = config_.game_program + " is not there: build the game first";
            return;
        }
        const std::string base = document_.GetPath().empty() ? LevelPath("untitled") : document_.GetPath();
        const std::string play_path = base.substr(0, base.rfind('.')) + ".play.level";
        std::ofstream(play_path, std::ios::binary) << document_.GetText();
        std::vector<std::string> arguments = config_.game_arguments;
        arguments.insert(arguments.end(), {"--level", play_path});
        if (!config_.land_folder.empty() && !document_.GetLevel().world.empty()) {
            arguments.insert(arguments.end(), {"--land", config_.land_folder});
        }
        message_ = StartProgram(config_.game_program, arguments) ? "started " + config_.game_program : "cannot start " + config_.game_program;
    }

    void EntityNode(flecs::entity entity) {
        const std::vector<flecs::entity> children = document_.GetScene().GetChildren(entity);
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (children.empty()) {
            flags |= ImGuiTreeNodeFlags_Leaf;
        }
        if (document_.GetSelection().entity == entity) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }
        std::string label = entity.name().c_str();
        if (label.empty()) {
            label = "(entity)";
        }
        const std::string prefab = document_.GetScene().GetPrefab(entity);
        if (!prefab.empty()) {
            label += "  [" + prefab + "]";
        }
        const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<std::uintptr_t>(entity.id())), flags, "%s", label.c_str());
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            document_.Select(entity);
        }
        if (ImGui::BeginDragDropSource()) {
            const flecs::entity_t id = entity.id();
            ImGui::SetDragDropPayload("poligon_entity", &id, sizeof(id));
            ImGui::TextUnformatted(label.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("poligon_entity")) {
                const flecs::entity dragged = document_.GetWorld().entity(*static_cast<const flecs::entity_t*>(payload->Data));
                if (!document_.Reparent(dragged, entity)) {
                    message_ = "cannot put an entity under itself";
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (open) {
            for (const flecs::entity child : children) {
                EntityNode(child);
            }
            ImGui::TreePop();
        }
    }

    void EntitiesWindow() {
        ImGui::SetNextWindowPos(ImVec2(0.0f, 20.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(280.0f, 420.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Level")) {
            if (ImGui::Button("+ entity")) {
                document_.AddEntity("entity");
            }
            ImGui::SameLine();
            ImGui::Button("drop here: top level");
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("poligon_entity")) {
                    document_.Reparent(document_.GetWorld().entity(*static_cast<const flecs::entity_t*>(payload->Data)), flecs::entity());
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::SeparatorText("Entities");
            for (const flecs::entity root : document_.GetScene().GetRoots()) {
                EntityNode(root);
            }
            ImGui::SeparatorText("Things put by hand (objects)");
            for (size_t i = 0; i < document_.GetLevel().objects.size(); ++i) {
                const std::string label = document_.GetLevel().objects[i].asset + "##object" + std::to_string(i);
                if (ImGui::Selectable(label.c_str(), document_.GetSelection().object == static_cast<int>(i))) {
                    document_.SelectObject(static_cast<int>(i));
                }
            }
        }
        ImGui::End();
    }

    // One member of a component as a widget; changes go through the document.
    void MemberWidget(flecs::entity entity, flecs::entity_t component, const ecs_member_t& member) {
        flecs::world& world = document_.GetWorld();
        const std::string component_name = ecs_get_name(world.c_ptr(), component);
        const std::string path = component_name + "." + member.name;
        const char* data = static_cast<const char*>(entity.get(component)) + member.offset;
        const std::string label = std::string(member.name) + "##" + path;
        std::string error;
        const auto set = [&](const std::string& value) {
            StartEdit();
            if (!document_.GetScene().SetMemberFromText(entity, path, value, error)) {
                message_ = path + ": " + error;
            }
        };
        const auto activated = [&]() {
            if (ImGui::IsItemActivated()) {
                StartEdit();
            }
        };
        const flecs::entity_t type = member.type;
        if (member.count > 1) {
            ImGui::TextDisabled("%s: (array)", member.name);
        } else if (type == world.component<float>().id()) {
            float value;
            std::memcpy(&value, data, sizeof(value));
            if (ImGui::DragFloat(label.c_str(), &value, 0.01f)) {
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
            if (ImGui::Checkbox(label.c_str(), &value)) {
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
                set(FormatNumbers(&turned.x, 4));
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
            const std::string name = document_.GetScene().GetAssetName(value);
            const std::vector<std::string>& choices = component == world.component<SoundSource>().id() ? sounds_ : models_;
            if (ImGui::BeginCombo(label.c_str(), name.empty() ? "-" : name.c_str())) {
                if (ImGui::Selectable("-", name.empty())) {
                    document_.SetMember(entity, path, "-", error);
                }
                for (const std::string& choice : choices) {
                    if (ImGui::Selectable(choice.c_str(), choice == name)) {
                        document_.SetMember(entity, path, choice, error);
                    }
                }
                ImGui::EndCombo();
            }
        } else if (ecs_has(world.c_ptr(), type, EcsEnum)) {
            const std::vector<std::string> lines = document_.GetScene().GetComponentLines(entity, component, false);
            std::string now;
            for (const std::string& line : lines) {
                if (line.rfind(path + " ", 0) == 0) {
                    now = line.substr(path.size() + 1);
                }
            }
            if (ImGui::BeginCombo(label.c_str(), now.c_str())) {
                world.entity(type).children([&](flecs::entity constant) {
                    const std::string name = constant.name().c_str();
                    if (ImGui::Selectable(name.c_str(), name == now)) {
                        document_.SetMember(entity, path, name, error);
                    }
                });
                ImGui::EndCombo();
            }
        } else {
            // Anything else (whole numbers, clips and joints by name, structs of the game): as text.
            const std::vector<std::string> lines = document_.GetScene().GetComponentLines(entity, component, false);
            std::string now;
            for (const std::string& line : lines) {
                if (line.rfind(path + " ", 0) == 0) {
                    now = line.substr(path.size() + 1);
                }
            }
            char buffer[256];
            std::snprintf(buffer, sizeof(buffer), "%s", now.c_str());
            if (ImGui::InputText(label.c_str(), buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
                if (!document_.SetMember(entity, path, buffer, error)) {
                    message_ = path + ": " + error;
                }
            }
        }
    }

    void InspectorWindow() {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 380.0f, 20.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(380.0f, 560.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Inspector")) {
            const EditorSelection& selection = document_.GetSelection();
            if (selection.entity && selection.entity.is_alive()) {
                EntityInspector(selection.entity);
            } else if (selection.object >= 0) {
                ObjectInspector(selection.object);
            } else {
                ImGui::TextDisabled("Nothing selected. Click in the picture or in the Level window.");
            }
        }
        ImGui::End();
    }

    void EntityInspector(flecs::entity entity) {
        flecs::world& world = document_.GetWorld();
        char name[128];
        std::snprintf(name, sizeof(name), "%s", entity.name().c_str());
        if (ImGui::InputText("name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue) && !document_.Rename(entity, name)) {
            message_ = "the name is taken by a sibling, or has a space, a dot or a colon";
        }
        const std::string prefab = document_.GetScene().GetPrefab(entity);
        if (!prefab.empty()) {
            ImGui::TextDisabled("from prefab %s", prefab.c_str());
        }
        for (const flecs::entity_t component : document_.GetScene().GetComponents()) {
            if (!entity.has(component)) {
                continue;
            }
            const std::string component_name = ecs_get_name(world.c_ptr(), component);
            bool keep = true;
            const bool can_remove = component != world.component<Transform>().id();
            if (ImGui::CollapsingHeader(component_name.c_str(), can_remove ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen)) {
                if (const EcsStruct* structure = ecs_get(world.c_ptr(), component, EcsStruct)) {
                    const int count = ecs_vec_count(&structure->members);
                    const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
                    for (int i = 0; i < count; ++i) {
                        MemberWidget(entity, component, members[i]);
                    }
                }
            }
            if (!keep) {
                document_.RemoveComponent(entity, component);
                return;
            }
        }
        if (ImGui::BeginCombo("##add", "add a component")) {
            for (const flecs::entity_t component : document_.GetScene().GetComponents()) {
                if (!entity.has(component) && ImGui::Selectable(ecs_get_name(world.c_ptr(), component))) {
                    document_.AddComponent(entity, component);
                }
            }
            ImGui::EndCombo();
        }
    }

    void ObjectInspector(int index) {
        LevelObject object = document_.GetLevel().objects[static_cast<size_t>(index)];
        ImGui::Text("object %s", object.asset.c_str());
        bool changed = false;
        changed |= ImGui::DragScalarN("x, z", ImGuiDataType_Double, &object.position.x, 2, 0.05f);
        if (ImGui::IsItemActivated()) {
            StartEdit();
        }
        changed |= ImGui::DragFloat("turn (degrees)", &object.turn_degrees, 0.5f);
        if (ImGui::IsItemActivated()) {
            StartEdit();
        }
        changed |= ImGui::DragFloat("scale", &object.scale, 0.01f, 0.01f, 100.0f);
        if (ImGui::IsItemActivated()) {
            StartEdit();
        }
        if (changed) {
            StartEdit();
            document_.SetObject(index, object);
        }
    }

    glm::dvec3 PlaceAhead(const Camera& camera) {
        const glm::dvec3 forward = glm::normalize(camera.target - camera.position);
        glm::dvec3 place = camera.position + forward * 6.0;
        if (LevelLand* land = land_.GetLand()) {
            if (!land->FindGround(camera.position, glm::vec3(forward), 300.0, place)) {
                place.y = land->GetHeight(place.x, place.z);
            }
            return place;
        }
        if (forward.y < -0.05) {
            place = camera.position + forward * std::min(60.0, camera.position.y / -forward.y);  // where the view meets height 0
        }
        return place;
    }

    void AssetsWindow(const Camera& camera) {
        ImGui::SetNextWindowPos(ImVec2(0.0f, 450.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(280.0f, 300.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Assets")) {
            std::string error;
            if (!project_.path.empty()) {
                ImGui::Text("project %s", project_.name.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("read folders again")) {
                    ReadAssetNames();
                }
                if (ImGui::CollapsingHeader("Levels", ImGuiTreeNodeFlags_DefaultOpen)) {
                    for (const std::string& level : levels_) {
                        const std::string path = LevelPath(level + ".level");
                        const bool current = std::filesystem::path(document_.GetPath()).lexically_normal() == std::filesystem::path(path);
                        if (ImGui::Selectable((level + "##level").c_str(), current) && !current) {
                            Ask([this, path] { OpenLevel(path); });
                        }
                    }
                }
            }
            if (ImGui::CollapsingHeader("Prefabs", ImGuiTreeNodeFlags_DefaultOpen)) {
                for (const std::string& prefab : prefabs_) {
                    if (ImGui::Selectable(("+ " + prefab).c_str())) {
                        if (!document_.AddPrefab(prefab, Transform(PlaceAhead(camera)), error)) {
                            message_ = error;
                        }
                    }
                }
            }
            if (ImGui::CollapsingHeader("Models", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextDisabled("click: an entity; Shift+click: a thing put by hand");
                for (const std::string& model : models_) {
                    if (ImGui::Selectable(model.c_str())) {
                        const glm::dvec3 place = PlaceAhead(camera);
                        if (ImGui::GetIO().KeyShift) {
                            LevelObject object;
                            object.asset = model;
                            object.position = glm::dvec2(place.x, place.z);
                            document_.AddObject(object);
                        } else {
                            document_.BeginChange();
                            const flecs::entity entity = document_.AddEntity(model.substr(model.find_last_of('/') + 1));
                            document_.SetTransform(entity, Transform(place));
                            document_.SetMember(entity, "ModelRenderer.model", model, error);
                            document_.EndChange();
                        }
                    }
                }
            }
        }
        ImGui::End();
    }

    // Picking by clicking in the picture, and the handles on what is selected.
    void Viewport(const Camera& camera) {
        const ImGuiIO& io = ImGui::GetIO();
        const glm::dvec3 forward_d = glm::normalize(camera.target - camera.position);
        const glm::vec3 forward(forward_d);
        const glm::vec3 right = glm::normalize(glm::cross(forward, camera.up));
        const glm::vec3 up = glm::cross(right, forward);
        const float aspect = io.DisplaySize.x / std::max(1.0f, io.DisplaySize.y);
        const glm::mat4 view = glm::lookAt(glm::vec3(0.0f), forward, up);
        const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), aspect, camera.near_plane, camera.far_plane);

        ImGuizmo::SetOrthographic(false);
        ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
        ImGuizmo::SetRect(0.0f, 0.0f, io.DisplaySize.x, io.DisplaySize.y);

        const EditorSelection selection = document_.GetSelection();
        if (selection.entity && selection.entity.is_alive()) {
            const WorldTransform place = document_.GetWorldTransform(selection.entity);
            glm::mat4 matrix = glm::translate(glm::mat4(1.0f), glm::vec3(place.position - camera.position)) * glm::mat4_cast(place.rotation) *
                               glm::scale(glm::mat4(1.0f), place.scale);
            if (ImGuizmo::Manipulate(&view[0][0], &projection[0][0], operation_, mode_, &matrix[0][0])) {
                StartEdit();
                glm::vec3 translation;
                glm::vec3 degrees;
                glm::vec3 scale;
                ImGuizmo::DecomposeMatrixToComponents(&matrix[0][0], &translation.x, &degrees.x, &scale.x);
                WorldTransform moved;
                moved.position = camera.position + glm::dvec3(translation);
                moved.rotation = glm::normalize(glm::quat_cast(glm::mat3(matrix) * glm::mat3(glm::scale(glm::mat4(1.0f), 1.0f / scale))));
                moved.scale = scale;
                SetWorldPlace(selection.entity, moved);
            }
        } else if (selection.object >= 0) {
            const Transform place = document_.GetObjectTransform(selection.object);
            glm::mat4 matrix = glm::translate(glm::mat4(1.0f), glm::vec3(place.position - camera.position)) * glm::mat4_cast(place.rotation) *
                               glm::scale(glm::mat4(1.0f), place.scale);
            const ImGuizmo::OPERATION operation = operation_ == ImGuizmo::TRANSLATE ? ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Z
                                                  : operation_ == ImGuizmo::ROTATE  ? ImGuizmo::ROTATE_Y
                                                                                    : ImGuizmo::SCALE_XU;
            if (ImGuizmo::Manipulate(&view[0][0], &projection[0][0], operation, ImGuizmo::WORLD, &matrix[0][0])) {
                StartEdit();
                glm::vec3 translation;
                glm::vec3 degrees;
                glm::vec3 scale;
                ImGuizmo::DecomposeMatrixToComponents(&matrix[0][0], &translation.x, &degrees.x, &scale.x);
                LevelObject object = document_.GetLevel().objects[static_cast<size_t>(selection.object)];
                const glm::dvec3 at = camera.position + glm::dvec3(translation);
                object.position = glm::dvec2(at.x, at.z);
                const glm::vec3 axis = glm::mat3(matrix) * glm::vec3(0.0f, 0.0f, 1.0f);
                object.turn_degrees = glm::degrees(std::atan2(axis.x, axis.z));
                object.scale = scale.x;
                document_.SetObject(selection.object, object);
            }
        }

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.WantCaptureMouse && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
            const float x = 2.0f * io.MousePos.x / io.DisplaySize.x - 1.0f;
            const float y = 1.0f - 2.0f * io.MousePos.y / io.DisplaySize.y;
            const float half = std::tan(glm::radians(camera.vertical_fov_degrees) * 0.5f);
            EditorRay ray;
            ray.origin = camera.position;
            ray.direction = glm::normalize(forward + right * (x * half * aspect) + up * (y * half));
            const EditorSelection picked = document_.Pick(ray);
            if (picked.entity) {
                document_.Select(picked.entity);
            } else if (picked.object >= 0) {
                document_.SelectObject(picked.object);
            } else {
                document_.ClearSelection();
            }
        }
    }

    // Sets an entity's Transform so that it ends at `place` in the world (under its parent).
    void SetWorldPlace(flecs::entity entity, const WorldTransform& place) {
        Transform local(place.position, place.rotation, place.scale);
        const flecs::entity parent = entity.parent();
        if (parent && parent.has<Transform>() && !entity.has<AttachToJoint>()) {
            const WorldTransform base = document_.GetWorldTransform(parent);
            const glm::quat inverse = glm::inverse(base.rotation);
            local.position = glm::dvec3((inverse * glm::vec3(place.position - base.position)) / base.scale);
            local.rotation = glm::normalize(inverse * place.rotation);
            local.scale = place.scale / base.scale;
        } else if (entity.has<AttachToJoint>()) {
            return;  // placed by its joint: change its Transform in the inspector
        }
        document_.SetTransform(entity, local);
    }

    void StatusBar() {
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(0.0f, io.DisplaySize.y - 26.0f));
        ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, 26.0f));
        if (ImGui::Begin("##status", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs)) {
            ImGui::Text("%s%s   |   I/J/K/L U/O move, middle mouse look, Shift faster; W/E/R move/turn/scale; Ctrl+Z/Y/S/D, Del   |   %s",
                        document_.GetPath().empty() ? "(new level)" : document_.GetPath().c_str(), document_.IsDirty() ? " *" : "",
                        message_.c_str());
        }
        ImGui::End();
    }

    enum class Dialog { None, Open, SaveAs, NewProject, OpenProject };

    void FileDialog() {
        if (dialog_ == Dialog::None) {
            return;
        }
        const char* title = dialog_ == Dialog::Open         ? "Open level"
                            : dialog_ == Dialog::SaveAs     ? "Save level as"
                            : dialog_ == Dialog::NewProject ? "New project"
                                                            : "Open project";
        ImGui::OpenPopup(title);
        if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (dialog_ == Dialog::NewProject) {
                ImGui::TextUnformatted("Folder of the new game, named as the game (a path, absolute or from the current folder):");
            } else if (dialog_ == Dialog::OpenProject) {
                ImGui::TextUnformatted("Project file, NAME.poligon (a path, absolute or from the current folder):");
            } else {
                ImGui::TextUnformatted(project_.path.empty() ? "File (a path, absolute or from the current folder):"
                                                             : "Level (a name, or a path from the project's levels):");
            }
            ImGui::SetNextItemWidth(520.0f);
            const bool entered = ImGui::InputText("##path", path_buffer_, sizeof(path_buffer_), ImGuiInputTextFlags_EnterReturnsTrue);
            if (entered || ImGui::Button("OK")) {
                const Dialog asked = dialog_;
                dialog_ = Dialog::None;
                ImGui::CloseCurrentPopup();
                EnterPath(asked, path_buffer_);
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                dialog_ = Dialog::None;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void EnterPath(Dialog dialog, const std::string& typed) {
        std::string error;
        if (typed.empty()) {
            return;
        }
        if (dialog == Dialog::Open) {
            OpenLevel(LevelPath(typed));
        } else if (dialog == Dialog::SaveAs) {
            const std::string path = LevelPath(typed);
            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
            message_ = document_.SaveAs(path, error) ? "saved " + path : error;
            ReadAssetNames();
        } else if (dialog == Dialog::OpenProject) {
            OpenProject(typed);
        } else {
            std::string file;
            std::error_code ec;
            const std::string folder = std::filesystem::absolute(typed, ec).lexically_normal().string();
            if (CreateProject(folder, ProjectNameOfFolder(folder), FindPoligonPackage(program_), file, error)) {
                OpenProject(file);
            } else {
                message_ = error;
            }
        }
    }

    const EditorConfig& config_;
    const Project& project_;
    std::string program_;
    std::vector<std::string> levels_;
    std::filesystem::file_time_type list_time_ = std::filesystem::file_time_type::min();
    int frames_ = 0;
    int level_frames_ = 0;
    bool conflict_ = false;
    std::string seen_text_;     // the changed file at the last look
    std::string refused_text_;  // a changed file that does not read
    bool quit_ = false;
    std::function<void()> asked_action_;
    Renderer& renderer_;
    AssetLibrary* assets_;
    EditorDocument document_;
    EditorLand land_;
    std::vector<std::string> ground_textures_;
    RenderSettings settings_;
    FreeCamera camera_;
    MeshHandle marker_mesh_;
    std::vector<std::string> models_;
    std::vector<std::string> sounds_;
    std::vector<std::string> prefabs_;
    std::set<std::string> failed_;
    std::string message_;
    bool editing_ = false;
    bool show_all_ = false;
    int shown_frames_ = 0;
    ImGuizmo::OPERATION operation_ = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE mode_ = ImGuizmo::WORLD;
    Dialog dialog_ = Dialog::None;
    char path_buffer_[512] = {};
};

} // namespace

int RunEditor(const EditorConfig& given_config, int argc, char** argv) {
    InstallCrashHandler();
    EditorConfig config = given_config;
    CommandLineOptions options;
    std::string error;
    const std::vector<CommandLineOption> own = {{"level", true}, {"assets", true}, {"asset-list", true}, {"prefabs", true}, {"land", true}, {"game", true}, {"show-all", false}, {"project", true}, {"camera", true}};
    if (ParseCommandLine(argc, argv, options, error, own) && options.positional.size() > 1) {
        error = "unexpected argument \"" + options.positional[1] + "\"";
    }
    if (!error.empty()) {
        std::fprintf(stderr,
                     "editor: %s\n"
                     "usage: editor [PROJECT.poligon] [--level PATH] [--assets PATH;PATH] [--asset-list PATH] [--prefabs FOLDER] [--land FOLDER]\n"
                     "              [--game PROGRAM] [--render-settings PATH] [--camera X,Y,Z,TURN,TILT]\n"
                     "              [--headless --ticks N] [--dump-frame PATH.png] [--backend d3d12|vulkan] [--resolution WxH]\n",
                     error.c_str());
        return 2;
    }
    std::error_code path_error;
    const auto absolute = [&path_error](const std::string& path) { return std::filesystem::absolute(path, path_error).string(); };
    if (options.extra.count("level") != 0) {
        config.level = absolute(options.extra["level"]);
    }
    if (options.extra.count("assets") != 0) {
        config.asset_paths.clear();
        const std::string list = options.extra["assets"];
        for (size_t start = 0; start <= list.size();) {
            const size_t end = std::min(list.find(';', start), list.size());
            if (end > start) {
                config.asset_paths.push_back(absolute(list.substr(start, end - start)));
            }
            start = end + 1;
        }
    }
    if (options.extra.count("asset-list") != 0) {
        config.asset_list = absolute(options.extra["asset-list"]);
    }
    if (options.extra.count("prefabs") != 0) {
        config.prefab_folder = absolute(options.extra["prefabs"]);
    }
    if (options.extra.count("land") != 0) {
        config.land_folder = absolute(options.extra["land"]);
    }
    if (options.extra.count("game") != 0) {
        config.game_program = absolute(options.extra["game"]);
    }
    const std::string program = absolute(argv[0]);
    std::string project_path;
    if (options.extra.count("project") != 0) {
        project_path = absolute(options.extra["project"]);
    } else if (!options.positional.empty()) {
        project_path = absolute(options.positional[0]);
    } else if (!config.project.empty()) {
        project_path = FindProject(std::filesystem::path(program).parent_path().string(), config.project);
        if (project_path.empty()) {
            std::fprintf(stderr, "editor: no %s beside the program or in the folders above it\n", config.project.c_str());
            return 2;
        }
    }
    Project project;
    if (!project_path.empty()) {
        if (!LoadProject(project_path, project, error)) {
            std::fprintf(stderr, "editor: %s\n", error.c_str());
            return 2;
        }
        // A game's own editor knows its components, so it takes over when it is built.
        const std::string own_editor = project.GetPath(project.editor);
        if (!config.register_components && !options.headless && !own_editor.empty() && std::filesystem::exists(own_editor, path_error) &&
            !std::filesystem::equivalent(own_editor, program, path_error)) {
            std::printf("editor: starting %s\n", own_editor.c_str());
            return StartProgram(own_editor, {project.path}) ? 0 : 1;
        }
        const auto fill = [&project](std::string& value, const std::string& relative) {
            if (value.empty()) {
                value = project.GetPath(relative);
            }
        };
        fill(config.asset_list, project.asset_list);
        fill(config.prefab_folder, project.prefabs);
        fill(config.land_folder, project.land);
        fill(config.game_program, project.game);
        if (config.asset_paths.empty()) {
            config.asset_paths = {project.GetPath(project.cooked)};
        }
        const std::string level = project.GetPath(project.start_level);
        if (config.level.empty() && std::filesystem::exists(level, path_error)) {
            config.level = level;
        }
        config.game_arguments.insert(config.game_arguments.end(), {"--project", project.path});
        config.title = project.name + " - " + config.title;
    }
    if (options.headless && options.ticks == 0) {
        options.ticks = 1;
    }

    RendererConfig renderer_config;
    renderer_config.headless = options.headless;
    renderer_config.backend = options.backend;
    renderer_config.enable_validation = options.gpu_validation;
    renderer_config.window_title = config.title.c_str();
    renderer_config.debug_ui = true;
    renderer_config.width = options.width > 0 ? options.width : 1600;
    renderer_config.height = options.height > 0 ? options.height : 900;
    renderer_config.clear_color = {0.45f, 0.55f, 0.65f, 1.0f};
    Renderer renderer(renderer_config);
    AssetLibrary assets;
    if (!project.path.empty()) {
        std::printf("editor: %s\n", CookProject(project, renderer).c_str());
    }
    if (!config.asset_paths.empty() && !assets.Open(config.asset_paths, error)) {
        std::fprintf(stderr, "editor: %s\n", error.c_str());
        return 2;
    }
    int exit_code = 0;
    {
        EditorApp app(config, project, program, renderer, config.asset_paths.empty() ? nullptr : &assets, options.headless);
        if (options.extra.count("show-all") != 0) {
            app.ShowAll();
        }
        if (!options.render_settings_path.empty() &&
            !LoadRenderSettings(options.render_settings_path.c_str(), app.GetSettings(), error)) {
            std::fprintf(stderr, "editor: %s\n", error.c_str());
            return 2;
        }
        if (!config.level.empty()) {
            if (app.GetDocument().Open(config.level, error)) {
                app.LevelChanged();
            } else {
                std::fprintf(stderr, "editor: %s\n", error.c_str());
                if (options.headless) {
                    return 2;
                }
                app.GetMessage() = error;  // with a window: an empty level, and the reason in the status line
            }
        }
        if (options.extra.count("camera") != 0 && !app.SetCamera(options.extra["camera"])) {
            std::fprintf(stderr, "editor: --camera takes X,Y,Z,TURN,TILT\n");
            return 2;
        }
        for (std::int64_t frame = 0; options.ticks == 0 || frame < options.ticks; ++frame) {
            if (!ProcessPlatformEvents()) {  // Escape stays with the editor's windows
                app.Close();
            }
            if (app.WantsToQuit()) {
                break;
            }
            app.Frame();
        }
        std::printf("editor: %d entities, %d objects in %s\n", static_cast<int>(app.GetDocument().GetScene().ListEntities().size()),
                    static_cast<int>(app.GetDocument().GetLevel().objects.size()),
                    app.GetDocument().GetPath().empty() ? "a new level" : app.GetDocument().GetPath().c_str());
        if (LevelLand* land = app.GetEditorLand().GetLand()) {
            std::printf("land: %d patches, %d plants, %d water surfaces\n", land->GetPatchCount(), land->GetPlantCount(),
                        land->GetWaterSurfaceCount());
        }
        if (!options.dump_frame_path.empty()) {
            if (renderer.SaveFrameToPng(options.dump_frame_path.c_str())) {
                std::printf("frame saved to %s\n", options.dump_frame_path.c_str());
            } else {
                std::fprintf(stderr, "editor: cannot write %s\n", options.dump_frame_path.c_str());
                exit_code = 1;
            }
        }
    }
    return exit_code;
}

} // namespace poligon
