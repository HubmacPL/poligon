// The editor program: a frame, files that change beside it, pictures, autosave, start and end.
#include "editor_app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>

#include <SDL3/SDL.h>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/core/command_line.h"
#include "poligon/core/crash_handler.h"
#include "poligon/core/image.h"
#include "poligon/core/platform.h"
#include "poligon/core/version.h"
#include "poligon/debug/debug_ui.h"
#include "poligon/editor/engine_versions.h"
#include "poligon/scene/scene_level.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef DrawText  // Renderer::DrawText is meant

namespace poligon {

namespace {

namespace fs = std::filesystem;

constexpr float kFarPlane = 12000.0f;
constexpr double kAutosaveSeconds = 30.0;

// Every file with this ending in a folder and below, as its path there without the ending.
std::vector<std::string> ListFiles(const std::string& folder, const std::string& ending) {
    std::vector<std::string> names;
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) {
        return names;
    }
    for (const auto& file : fs::recursive_directory_iterator(folder, ec)) {
        const std::string path = fs::relative(file.path(), folder, ec).generic_string();
        if (path.size() > ending.size() && path.compare(path.size() - ending.size(), ending.size(), ending) == 0) {
            names.push_back(path.substr(0, path.size() - ending.size()));
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::string ReadText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

bool IsRunning(unsigned process) {
    const HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, process);
    if (handle == nullptr) {
        return false;
    }
    const bool running = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
    CloseHandle(handle);
    return running;
}

std::string DataFolder(const EditorConfig& config, const Project& project, const std::string& program) {
    if (!config.data_folder.empty()) {
        return config.data_folder;
    }
    return (project.folder.empty() ? fs::path(program).parent_path() : fs::path(project.folder)).append(".poligon_editor").string();
}

} // namespace

bool StartProgram(const std::string& program, const std::vector<std::string>& arguments) {
    std::string command = "start \"\" \"" + program + "\"";
    for (const std::string& argument : arguments) {
        command += " \"" + argument + "\"";
    }
    return std::system(command.c_str()) == 0;
}

std::string CookProject(const Project& project, Renderer& renderer, bool& good) {
    const std::string list_path = project.GetPath(project.asset_list);
    const std::string cooked = project.GetPath(project.cooked);
    std::error_code ec;
    fs::create_directories(cooked, ec);
    good = false;
    if (!fs::exists(list_path, ec)) {
        return "no asset list " + list_path;
    }
    AssetList list;
    std::string error;
    if (!LoadAssetList(list_path.c_str(), list, error)) {
        return error;
    }
    const CookReport report = CookAssets(list, list_path.c_str(), project.GetPath(project.asset_sources).c_str(), cooked.c_str(), &renderer);
    std::string text = "assets: " + std::to_string(report.cooked) + " cooked, " + std::to_string(report.up_to_date) + " up to date";
    if (!report.errors.empty()) {
        text += ", " + std::to_string(report.errors.size()) + " failed: " + report.errors[0];
    }
    good = report.errors.empty();
    return text;
}

EditorApp::EditorApp(const EditorConfig& config, Project& project, const std::string& program, Renderer& renderer, AssetLibrary* assets,
                     bool headless)
    : config_(config),
      project_(project),
      program_(program),
      data_folder_(DataFolder(config, project, program)),
      shader_builder_(project, program, (fs::path(data_folder_) / "shaders").string()),
      renderer_(renderer),
      assets_(assets),
      headless_(headless),
      document_(SceneServices{&renderer, assets, nullptr, nullptr, false},
                config.prefab_folder.empty() ? PrefabSource() : MakePrefabFolderSource(config.prefab_folder), config.register_components,
                config.level_words),
      commands_(document_),
      ui_(commands_, [this](const CommandCall& call) { RunPerson(call); }),
      land_(ui_, renderer, assets, config.land_folder, headless),
      thumbnails_(renderer, assets, config.prefab_folder.empty() ? PrefabSource() : MakePrefabFolderSource(config.prefab_folder),
                  [this](const std::string& name, std::string& text) { return ReadMaterialText(name, text); },
                  config.register_components),
      outline_(renderer) {
    AddCommands();
    commands_.SetListener([this](const CommandCall& call, const CommandResult& result) {
        // What changes the level or files, what others ask, and what fails.
        const Command* command = commands_.Find(call.name);
        if (result.ok && (call.name.compare(0, 7, "prefab.") == 0 || call.name.compare(0, 10, "level.save") == 0) && command->kind != CommandKind::Query) {
            // Written here: nothing to read again.
            const std::string now = LookAtFiles(config_.prefab_folder, ".prefab");
            if (now != seen_prefabs_) {
                thumbnails_.Clear();
                ReadAssetNames();
            }
            seen_prefabs_ = new_prefabs_ = now;
        }
        if (call.name.compare(0, 10, "selection.") == 0) {
            land_selected_ = false;
        }
        const bool quiet = command != nullptr && (command->kind == CommandKind::View || command->kind == CommandKind::Query) && call.author == "person";
        if (quiet && result.ok && result.message.empty()) {
            return;
        }
        if (!result.ok || !quiet || !result.message.empty()) {
            std::string line = FormatCommand(call);
            if (line.size() > 200) {
                line = line.substr(0, 200) + "...";
            }
            Say((call.author == "person" ? "" : call.author + ": ") + line + "\n" + FormatCommandResult(result), !result.ok);
        }
    });
    marker_mesh_ = renderer.CreateCubeMesh();
    settings_.sun.direction = {-0.5f, -0.8f, -0.3f};
    settings_.sun.color = {2.4f, 2.3f, 2.1f, 1.0f};
    settings_.post.auto_exposure = true;
    camera_.SetFromCamera(Camera{});
    if (renderer.IsDebugUiActive()) {
        scene_target_ = renderer.CreateRenderTarget(640, 360);
        renderer.SetMainRenderTarget(scene_target_);
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        ImGui::GetStyle().Colors[ImGuiCol_PopupBg].w = 1.0f;
        io.ConfigWindowsMoveFromTitleBarOnly = true;  // a drag in the scene is the handle's, not the window's
        std::error_code ec;
        fs::create_directories(data_folder_, ec);
        layout_file_ = (fs::path(data_folder_) / "layout.ini").string();
        io.IniFilename = layout_file_.c_str();
    }
    document_.SetPrefabFolder(config.prefab_folder);
    seen_prefabs_ = new_prefabs_ = LookAtFiles(config_.prefab_folder, ".prefab");
    ReadAssetNames();
    document_.SetMaterialSource([this](const std::string& name, std::string& text) { return ReadMaterialText(name, text); });
    seen_materials_ = new_materials_ = LookAtFiles(config.material_folder, ".material");
    seen_shaders_ = new_shaders_ = project.path.empty() ? std::string() : LookAtFiles(project.GetPath(project.shaders), ".hlsl");
    // Like the assets: what changed while no editor was open.
    std::vector<ShaderFile> outdated;
    for (const ShaderFile& shader : shader_builder_.List()) {
        if (shader_builder_.IsOutdated(shader)) {
            outdated.push_back(shader);
        }
    }
    std::string shader_error;
    if (!outdated.empty() && !BuildShaders(outdated, true, shader_error)) {
        Say(shader_error, true);
    }
}

EditorApp::~EditorApp() {
    StopSession();
    audio_.reset();
    server_.Answer(false, "the editor ends");
    if (renderer_.IsDebugUiActive()) {
        ImGui::SaveIniSettingsToDisk(layout_file_.c_str());
        ImGui::GetIO().IniFilename = nullptr;
    }
}

void EditorApp::Close() {
    CommandCall call;
    call.name = "editor.quit";
    RunPerson(call);
}

void EditorApp::ShowAll() {
    show_all_ = true;
    land_.ShowAll();
}

// "X,Y,Z,TURN,TILT" (commas or spaces), degrees as FreeCamera's; a Y that begins with + is meters
// above the ground there. For pictures of any place without a window.
bool EditorApp::SetCamera(const std::string& text) {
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

void EditorApp::LevelChanged() {
    conflict_ = false;
    seen_text_.clear();
    refused_text_.clear();
    autosaved_text_.clear();
    LoadLookOfLevel();
    land_.LevelChanged();
    LoadNavMeshOfLevel();
    camera_.SetFromCamera(Camera{});  // not where another level had it, perhaps far from everything
    GoToStart();
    FindRecovered();
}

void EditorApp::GoToStart() {
    if (land_.GetLand() != nullptr) {
        const LevelStart start = land_.GetLand()->GetStart();
        camera_.position = start.position + glm::dvec3(0.0, 3.0, 0.0);
        camera_.yaw_degrees = start.turn_degrees;
        camera_.pitch_degrees = -5.0f;
    }
}

void EditorApp::LoadLookOfLevel() {
    const Level& level = document_.GetLevel();
    if (!level.render_settings.empty() && !document_.GetPath().empty()) {
        const std::string path = (fs::path(document_.GetPath()).parent_path() / level.render_settings).lexically_normal().string();
        std::string error;
        RenderSettings settings = settings_;
        if (LoadRenderSettings(path.c_str(), settings, error)) {
            settings_ = settings;
        } else {
            Say(error, true);
        }
    }
}

// --- A frame ---

Camera EditorApp::GetViewCamera() const {
    Camera camera = camera_.ToCamera(Camera{});
    camera.far_plane = kFarPlane;
    return camera;
}

void EditorApp::Tick() {
    WatchPrefabs();
    WatchMaterials();
    WatchAssetList();
    WatchUi();
    DrawInterfaceWindowPicture();
    FinishShaders();
    // What may not be done while a frame is drawn.
    std::vector<std::function<void()>> later;
    later.swap(later_);
    for (const std::function<void()>& what : later) {
        what();
    }
    AdvancePlay();
    if (builder_.TakeFinished()) {
        FinishBuild();
    }
    if (releaser_.TakeFinished()) {
        FinishRelease();
    }
    if (waiting_ && !(waiting_for_release_ ? releaser_ : builder_).IsRunning()) {
        CommandResult result;
        if (waiting_for_release_) {
            FillReleaseResult(result);
        } else {
            FillBuildResult(result);
        }
        waiting_ = false;
        server_.Answer(result.ok, waiting_json_ ? CommandResultToJson(waiting_call_, result) : FormatCommandResult(result));
    }
    while (serving_ && PollServer()) {
    }
    TakeFileDialogs();
    if (!script_waits_.empty()) {
        // Outside the command that asked for it, so that every line is a command of its own.
        const std::string text = std::move(script_waits_);
        script_waits_.clear();
        int failed_line = 0;
        const CommandResult result = commands_.RunScript(text, script_author_, failed_line);
        Say(script_path_ + (result.ok ? ": " : ":" + std::to_string(failed_line) + ": ") + FormatCommandResult(result), !result.ok);
    }
    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - autosave_time_).count() > kAutosaveSeconds) {
        autosave_time_ = now;
        std::string error;
        if (!headless_ || serving_) {
            if (!Autosave(error)) {
                Say("the copy for recovery could not be written: " + error, true);
            }
        }
    }
}

void EditorApp::Frame() {
    Tick();
    WatchLevelFile();
    if (land_.TakeAdded()) {
        // The entities on the land that has come: one undo with what added it.
        CommandCall settle;
        settle.name = "land.settle";
        settle.series = "land.add " + std::to_string(land_number_);
        if (document_.CountUndoSeries() > 0 && document_.GetHistory().back().series == settle.series) {
            settle.author = document_.GetHistory().back().author;
            commands_.Run(settle);
        }
        GoToStart();
    }
    document_.UpdateWorldTransforms();
    const Camera camera = GetViewCamera();
    land_.Update(camera.position, settings_.quality, commands_.IsLive());
    const std::string land_message = land_.TakeMessage();
    if (!land_message.empty()) {
        Say(land_message);
    }
    if (!renderer_.IsDebugUiActive()) {
        if (!DrawPlay(camera, RenderTargetHandle{})) {
            DrawScene(camera, RenderTargetHandle{}, false);
        }
        return;
    }
    thumbnails_.Update();
    UpdateAnimation();
    // The level's own particles live while it is edited.
    document_.GetScene().UpdateParticles(std::min(ImGui::GetIO().DeltaTime, 0.1f));
    if (audio_ != nullptr) {
        audio_->Update(ImGui::GetIO().DeltaTime);
    }
    const int width = std::clamp(static_cast<int>(scene_size_.x), 16, 8192);
    const int height = std::clamp(static_cast<int>(scene_size_.y), 16, 8192);
    renderer_.ResizeRenderTarget(scene_target_, width, height);
    if (!DrawPlay(camera, scene_target_)) {
        DrawScene(camera, scene_target_, true);
    }
    // The window holds nothing but the editor's windows.
    Environment nothing;
    nothing.shadows = false;
    PostSettings plain;
    plain.tone_mapping = ToneMapping::None;
    plain.auto_exposure = false;
    plain.bloom = false;
    plain.temporal_aa = false;
    renderer_.SetPostSettings(plain);
    renderer_.BeginFrame(Camera{}, DirectionalLight{}, nothing);
    ImGuizmo::BeginFrame();  // only inside the frame Renderer::BeginFrame began
    in_windows_ = true;
    Windows(camera);
    in_windows_ = false;
    editor_camera_.Update(camera_, scene_hovered_ && !ImGuizmo::IsUsing());  // inside the frame, or the wheel is lost; for the next picture
    renderer_.EndFrame();
    // What buttons asked for: textures, meshes and shaders are neither made nor destroyed inside a frame.
    std::vector<std::function<void()>> pressed;
    pressed.swap(pressed_);
    for (const std::function<void()>& run : pressed) {
        run();
    }
}

// Models of things put by hand, loaded when they are first needed.
void EditorApp::LoadObjectModels() {
    if (assets_ == nullptr) {
        return;
    }
    for (const LevelObject& object : document_.GetLevel().objects) {
        if (assets_->FindModel(object.asset) == nullptr && failed_.count(object.asset) == 0) {
            std::string error;
            if (assets_->LoadModel(renderer_, object.asset, error) == nullptr) {
                failed_.insert(object.asset);
            }
        }
    }
}

void EditorApp::DrawScene(const Camera& camera, RenderTargetHandle target, bool outline, const Marks* marks) {
    LoadObjectModels();
    document_.GetScene().LoadMaterials();
    if (outline) {
        outline_.Prepare(target);
    }
    renderer_.SetPostSettings(settings_.post);
    renderer_.BeginFrame(camera, settings_.sun, settings_.environment, target);
    land_.Draw(camera);
    document_.GetScene().Draw(renderer_);
    DrawObjectsAndMarkers();
    if (outline) {
        outline_.Draw(document_);
    }
    if (marks != nullptr) {
        for (const MarkText& text : marks->texts) {
            const glm::vec2 size = renderer_.MeasureText(renderer_.GetBuiltinFont(), text.text.c_str(), 12.0f);
            renderer_.DrawRect(Rect{text.position.x, text.position.y, size.x + 6.0f, 14.0f}, Color{0.0f, 0.0f, 0.0f, 0.7f});
            renderer_.DrawText(renderer_.GetBuiltinFont(), text.text.c_str(), text.position + glm::vec2(3.0f, 2.0f), 12.0f, Color{1.0f, 1.0f, 1.0f, 1.0f});
        }
    }
    renderer_.EndFrame();
}

void EditorApp::DrawObjectsAndMarkers() {
    for (size_t i = 0; i < document_.GetLevel().objects.size(); ++i) {
        const LevelObject& object = document_.GetLevel().objects[i];
        const LoadedModel* model = nullptr;
        if (assets_ != nullptr) {
            model = assets_->FindModel(object.asset);
        }
        if (model != nullptr) {
            DrawModel(renderer_, model->render, document_.GetObjectTransform(static_cast<int>(i)));
        } else {
            DrawMarker(document_.GetObjectTransform(static_cast<int>(i)).position, Color{0.9f, 0.2f, 0.9f, 1.0f});
        }
    }
    // Entities that draw nothing themselves (lights, cameras, sounds, empty ones) as small cubes.
    for (const flecs::entity entity : document_.GetScene().ListEntities(true)) {
        if (!entity.has<ModelRenderer>() && !entity.has<ShapeRenderer>()) {
            const bool selected = document_.IsSelected(entity);
            DrawMarker(entity.get<WorldTransform>().position, selected ? Color{1.0f, 0.8f, 0.1f, 1.0f} : Color{0.3f, 0.6f, 1.0f, 1.0f});
        }
    }
}

void EditorApp::DrawMarker(const glm::dvec3& position, Color color) {
    Material material;
    material.color = color;
    material.emissive = color;
    renderer_.DrawMesh(marker_mesh_, Transform(position, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.25f)), material);
}

EditorRay EditorApp::GetRay(const Camera& camera, float x, float y, float aspect) const {
    const glm::vec3 forward(glm::normalize(camera.target - camera.position));
    const glm::vec3 right = glm::normalize(glm::cross(forward, camera.up));
    const glm::vec3 up = glm::cross(right, forward);
    const float half = std::tan(glm::radians(camera.vertical_fov_degrees) * 0.5f);
    EditorRay ray;
    ray.origin = camera.position;
    ray.direction = glm::normalize(forward + right * ((2.0f * x - 1.0f) * half * aspect) + up * ((1.0f - 2.0f * y) * half));
    return ray;
}

glm::dvec3 EditorApp::FindPlace(const EditorRay& ray) {
    const glm::dvec3 direction(ray.direction);
    glm::dvec3 place = ray.origin + direction * 6.0;
    if (LevelLand* land = land_.GetLand()) {
        if (!land->FindGround(ray.origin, ray.direction, 300.0, place)) {
            place.y = land->GetHeight(place.x, place.z);
        }
    } else if (direction.y < -0.05 && ray.origin.y > 0.0) {
        place = ray.origin + direction * std::min(60.0, ray.origin.y / -direction.y);  // where the view meets height 0
    }
    return place;
}

bool EditorApp::TakePicture(const Camera& camera, int width, int height, int frames, const MarkSettings& marks, bool outline, const std::string& path,
                            Marks& drawn, std::string& error) {
    if (picture_target_.id == 0) {
        picture_target_ = renderer_.CreateRenderTarget(width, height);
    }
    renderer_.ResizeRenderTarget(picture_target_, width, height);
    document_.UpdateWorldTransforms();
    land_.Update(camera.position, settings_.quality, commands_.IsLive());
    if (LevelLand* land = land_.GetLand()) {
        land->FinishLoading();  // everything around the camera, as it would be a moment later
        land_.Update(camera.position, settings_.quality, commands_.IsLive());
    }
    for (int frame = 0; frame < frames; ++frame) {
        drawn = MakeMarks(document_, camera, width, height, marks);
        DrawScene(camera, picture_target_, outline, &drawn);
    }
    Image picture;
    renderer_.CaptureRenderTarget(picture_target_, picture);
    DrawMarkLines(drawn, picture);
    if (!SaveImageToPng(path.c_str(), picture)) {
        error = "cannot write " + path;
        return false;
    }
    return true;
}

// --- Files that change beside the editor ---

fs::file_time_type EditorApp::AssetListTime() const {
    std::error_code ec;
    const auto time = fs::last_write_time(config_.asset_list, ec);
    return ec ? fs::file_time_type::min() : time;
}

bool EditorApp::Cook(std::string& text) {
    bool good = true;
    const auto before = LookAtCooked();
    text = CookProject(project_, renderer_, good);
    failed_.clear();
    ReadAssetNames();
    Later([this, before] { ReloadCooked(before); });
    return good;
}

// Every second or so: an asset list or a source that was changed beside is cooked, and what was loaded of it
// is loaded again. A large folder of sources is looked at less often.
void EditorApp::WatchAssetList() {
    const auto now = std::chrono::steady_clock::now();
    if (project_.path.empty() || commands_.IsLive() || now - source_time_ < source_wait_) {
        return;
    }
    const std::string look = std::to_string(AssetListTime().time_since_epoch().count()) + "\n" + LookAtFiles(project_.GetPath(project_.asset_sources), "");
    source_time_ = std::chrono::steady_clock::now();
    source_wait_ = std::max<std::chrono::steady_clock::duration>(std::chrono::milliseconds(500), (source_time_ - now) * 50);
    if (seen_sources_.empty()) {
        seen_sources_ = new_sources_ = look;
        return;
    }
    if (look != seen_sources_ && look == new_sources_) {
        seen_sources_ = look;
        list_time_ = AssetListTime();
        commands_.Run("project.cook", "editor");
    }
    new_sources_ = look;
}

std::string EditorApp::LookAtFiles(const std::string& folder, const std::string& ending) const {
    std::string text;
    std::error_code ec;
    for (const std::string& name : ListFiles(folder, ending)) {
        const fs::path file = fs::path(folder) / (name + ending);
        text += name + " " + std::to_string(fs::last_write_time(file, ec).time_since_epoch().count()) + " " + std::to_string(fs::file_size(file, ec)) + "\n";
    }
    return text;
}

// Once a second: prefabs that another program wrote are read again, once they have been the same for two
// looks.
void EditorApp::WatchPrefabs() {
    const auto now = std::chrono::steady_clock::now();
    if (commands_.IsLive() || now - prefab_time_ < std::chrono::milliseconds(500)) {
        return;
    }
    prefab_time_ = now;
    const std::string look = LookAtFiles(config_.prefab_folder, ".prefab");
    if (look == seen_prefabs_) {
        return;
    }
    if (look != new_prefabs_) {
        new_prefabs_ = look;
        return;
    }
    seen_prefabs_ = look;  // also when it does not read: said once
    commands_.Run("prefab.refresh", "editor");
    thumbnails_.Clear();
    ReadAssetNames();
}

// Twice a second: a level that another program (an agent, a text editor) wrote is read again, or
// asked about when there are changes of one's own. Only once the file has been the same for two
// looks: it may be in the middle of being written.
void EditorApp::WatchLevelFile() {
    if (!renderer_.IsDebugUiActive() || commands_.IsLive() || conflict_ || ++level_frames_ % 30 != 0) {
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
        commands_.Run("level.reload", "editor");
    }
}

void EditorApp::ReadAssetNames() {
    models_.clear();
    sounds_.clear();
    ground_textures_.clear();
    textures_.clear();
    shader_assets_.clear();
    materials_ = ListFiles(config_.material_folder, ".material");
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
        Say(error, true);
    }
    for (const AssetEntry& entry : list.entries) {
        if (entry.kind == AssetKind::Model) {
            models_.push_back(entry.name);
        } else if (entry.kind == AssetKind::Sound) {
            sounds_.push_back(entry.name);
        } else if (entry.kind == AssetKind::Shader) {
            shader_assets_.push_back(entry.name);
        } else if (entry.kind == AssetKind::Texture) {
            textures_.push_back(entry.name);
        }
        if (entry.kind == AssetKind::Texture && entry.name.size() > 6 && entry.name.compare(entry.name.size() - 6, 6, "_color") == 0) {
            ground_textures_.push_back(entry.name.substr(0, entry.name.size() - 6));
        }
    }
    land_.SetAssetNames(models_, ground_textures_);
}

// A level's path as typed: in a project from its levels folder, with .level at the end.
std::string EditorApp::LevelPath(const std::string& typed) const {
    fs::path path(typed);
    if (!project_.path.empty() && path.is_relative()) {
        path = fs::path(project_.GetPath(project_.levels)) / path;
    }
    if (path.extension() != ".level") {
        path += ".level";
    }
    return path.lexically_normal().string();
}

// Another project is another editor: its own, when it is built (it knows the game's components),
// else this program.
bool EditorApp::OpenProject(const std::string& path, std::string& error) {
    Project project;
    if (!LoadProject(path, project, error)) {
        return false;
    }
    const std::string own = project.GetPath(project.editor);
    std::error_code ec;
    const std::string program = !own.empty() && fs::exists(own, ec) ? own : program_;
    if (!StartProgram(program, {project.path})) {
        error = "cannot start " + program;
        return false;
    }
    quit_ = true;
    return true;
}

// --- Commands from people and programs ---

bool EditorApp::StartServer(std::string& error) {
    serving_ = server_.Start(error);
    return serving_;
}

bool EditorApp::PollServer() {
    std::string command;
    bool as_json = false;
    if (waiting_ || !server_.Take(command, as_json)) {
        return false;
    }
    std::string answer;
    answering_ = true;
    answer_after_build_ = false;
    answer_after_release_ = false;
    const bool ok = HandleRequest(command, as_json, answer);
    answering_ = false;
    if (ok && answer_after_release_) {
        waiting_ = true;
        waiting_for_release_ = true;
        return false;
    }
    waiting_for_release_ = false;
    if (ok && answer_after_build_ && builder_.IsRunning()) {
        waiting_ = true;  // Tick answers when the build has ended
        return false;
    }
    if (ok && answer_after_build_) {
        // So quick that it has ended already.
        if (builder_.TakeFinished()) {
            FinishBuild();
        }
        CommandResult result;
        FillBuildResult(result);
        server_.Answer(result.ok, as_json ? CommandResultToJson(waiting_call_, result) : FormatCommandResult(result));
        return true;
    }
    server_.Answer(ok, answer);
    return true;
}

bool EditorApp::HandleRequest(const std::string& command, bool as_json, std::string& answer) {
    CommandCall call;
    call.author = "ai";
    std::string error;
    CommandResult result;
    if (!ParseCommand(command, call, error)) {
        result.Fail(error);
    } else if (call.author == "person") {
        result.Fail("the author \"person\" is who sits at the editor");
    } else {
        waiting_call_ = call;
        waiting_json_ = as_json;
        result = commands_.Run(call);
        if (!script_waits_.empty() && result.ok) {
            const std::string text = std::move(script_waits_);
            script_waits_.clear();
            int failed_line = 0;
            result = commands_.RunScript(text, script_author_, failed_line);
            if (!result.ok) {
                result.error.file = script_path_;
                result.error.line = failed_line;
            }
        }
    }
    answer = as_json ? CommandResultToJson(call, result) : FormatCommandResult(result);
    return result.ok;
}

void EditorApp::RunPerson(const CommandCall& call) {
    if (in_windows_) {
        pressed_.push_back([this, call] { RunPerson(call); });
        return;
    }
    const Command* command = commands_.Find(call.name);
    if (command != nullptr && !headless_) {
        for (const CommandParameter& parameter : command->parameters) {
            if (parameter.name == "discard" && document_.IsDirty() && !call.Has("discard")) {
                asked_ = call;
                ask_unsaved_ = true;
                return;
            }
        }
        for (const CommandParameter& parameter : command->parameters) {
            if (parameter.type == "path" && parameter.required && !call.Has(parameter.name)) {
                AskForFile(call, parameter.name);
                return;
            }
            if (parameter.required && !call.Has(parameter.name)) {
                command_list_ = true;
                command_asked_ = call;
                return;
            }
        }
    }
    if (call.name == "level.save" && !headless_) {
        if (document_.GetPath().empty()) {
            CommandCall save_as;
            save_as.name = "level.save_as";
            RunPerson(save_as);
            return;
        }
        if (document_.IsChangedOnDisk() && !call.Has("overwrite")) {
            conflict_ = true;
            return;
        }
    }
    if (commands_.IsLive()) {
        commands_.EndLive();  // a button pressed while a field still has its value
    }
    const CommandResult result = commands_.Run(call);
    if (!result.ok && std::find(result.error.allowed.begin(), result.error.allowed.end(), "overwrite=1") != result.error.allowed.end() && !headless_) {
        replace_asked_ = call;
        replace_reason_ = result.error.reason;
    }
}

// --- The system's file dialogs ---

void EditorApp::AskForFile(const CommandCall& call, const std::string& argument) {
    struct Asked {
        std::shared_ptr<DialogAnswers> answers;
        CommandCall call;
        std::string argument;
    };
    Asked* asked = new Asked{dialogs_, call, argument};
    const auto answered = [](void* data, const char* const* files, int) {
        const std::unique_ptr<Asked> given(static_cast<Asked*>(data));
        std::lock_guard<std::mutex> lock(given->answers->mutex);
        if (files == nullptr) {
            given->answers->errors.push_back(SDL_GetError());
        } else if (files[0] != nullptr) {  // none: the person changed their mind
            given->call.arguments[given->argument] = files[0];
            given->answers->chosen.emplace_back(given->call, files[0]);
        }
    };
    static const SDL_DialogFileFilter kLevels[] = {{"Levels", "level"}, {"All files", "*"}};
    static const SDL_DialogFileFilter kProjects[] = {{"Projects", "poligon"}};
    static const SDL_DialogFileFilter kPictures[] = {{"PNG pictures", "png"}};
    static const SDL_DialogFileFilter kAll[] = {{"All files", "*"}};
    SDL_Window* window = SDL_GetKeyboardFocus();
    const std::string levels = project_.path.empty() ? std::string() : project_.GetPath(project_.levels);
    const char* start = levels.empty() ? nullptr : levels.c_str();
    if (call.name == "level.open") {
        SDL_ShowOpenFileDialog(answered, asked, window, kLevels, 2, start, false);
    } else if (call.name == "level.save_as") {
        SDL_ShowSaveFileDialog(answered, asked, window, kLevels, 2, start);
    } else if (call.name == "project.open") {
        SDL_ShowOpenFileDialog(answered, asked, window, kProjects, 1, nullptr, false);
    } else if (call.name == "project.new") {
        SDL_ShowOpenFolderDialog(answered, asked, window, nullptr, false);
    } else if (call.name == "view.picture" || call.name == "window.picture") {
        SDL_ShowSaveFileDialog(answered, asked, window, kPictures, 1, nullptr);
    } else if (call.name == "history.save_commands") {
        SDL_ShowSaveFileDialog(answered, asked, window, kAll, 1, nullptr);
    } else {
        SDL_ShowOpenFileDialog(answered, asked, window, kAll, 1, nullptr, false);
    }
}

void EditorApp::TakeFileDialogs() {
    std::vector<std::pair<CommandCall, std::string>> chosen;
    std::vector<std::string> errors;
    {
        std::lock_guard<std::mutex> lock(dialogs_->mutex);
        chosen.swap(dialogs_->chosen);
        errors.swap(dialogs_->errors);
    }
    for (const std::string& error : errors) {
        Say("the file dialog: " + error, true);
    }
    for (const auto& [call, file] : chosen) {
        RunPerson(call);
    }
}

// --- Autosave and recovery ---

std::string EditorApp::AutosaveFile() const {
    const std::string stem = document_.GetPath().empty() ? "untitled" : fs::path(document_.GetPath()).stem().string();
    return (fs::path(data_folder_) / "autosave" / (stem + "." + std::to_string(GetCurrentProcessId()) + ".level")).string();
}

// Nothing to do is no error.
bool EditorApp::Autosave(std::string& error) {
    if (!document_.IsDirty() || document_.IsChanging()) {
        return true;
    }
    const std::string text = document_.GetText();
    const std::string strokes = document_.GetStrokes().empty() ? std::string() : WriteLandStrokes(document_.GetStrokes());
    const std::string& water = document_.GetWaterText();
    if (text + strokes + water == autosaved_text_) {
        return true;
    }
    const fs::path path = AutosaveFile();
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    // Under another name first, so that a crash while writing leaves the last good copy.
    const fs::path writing = path.string() + ".writing";
    std::ofstream(path.string() + ".path", std::ios::binary) << document_.GetPath();
    std::ofstream file(writing, std::ios::binary);
    file << text;
    file.close();
    if (!file) {
        error = "cannot write " + writing.string();
        return false;
    }
    fs::rename(writing, path, ec);
    if (ec) {
        error = "cannot write " + path.string() + ": " + ec.message();
        return false;
    }
    if (!strokes.empty()) {
        std::ofstream(path.string() + ".strokes", std::ios::binary) << strokes;
    } else {
        fs::remove(path.string() + ".strokes", ec);
    }
    if (!water.empty()) {
        std::ofstream(path.string() + ".water", std::ios::binary) << water;
    } else {
        fs::remove(path.string() + ".water", ec);
    }
    autosaved_text_ = text + strokes + water;
    return true;
}

void EditorApp::RemoveAutosave() {
    std::error_code ec;
    fs::remove(AutosaveFile(), ec);
    fs::remove(AutosaveFile() + ".path", ec);
    fs::remove(AutosaveFile() + ".strokes", ec);
    fs::remove(AutosaveFile() + ".water", ec);
    autosaved_text_.clear();
}

void EditorApp::Finish() {
    RemoveAutosave();
}

// A copy of this level left by an editor that is not running any more: the newest, when it says
// something else than the file.
void EditorApp::FindRecovered() {
    recovered_file_.clear();
    std::error_code ec;
    fs::file_time_type newest = fs::file_time_type::min();
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(fs::path(data_folder_) / "autosave", ec)) {
        files.push_back(entry.path());
    }
    for (const fs::path& file : files) {
        if (file.extension() != ".level") {
            continue;
        }
        const std::string stem = file.stem().string();
        const unsigned process = static_cast<unsigned>(std::strtoul(stem.c_str() + stem.rfind('.') + 1, nullptr, 10));
        if (process == GetCurrentProcessId() || IsRunning(process)) {
            continue;
        }
        const std::string of = ReadText(file.string() + ".path");
        const bool mine = of.empty() ? document_.GetPath().empty() : !document_.GetPath().empty() && fs::equivalent(of, document_.GetPath(), ec);
        if (!mine) {
            continue;
        }
        const bool same_strokes = !fs::exists(file.string() + ".strokes", ec) || ReadText(file.string() + ".strokes") == WriteLandStrokes(document_.GetStrokes());
        const bool same_water = !fs::exists(file.string() + ".water", ec) || ReadText(file.string() + ".water") == document_.GetWaterText();
        if (ReadText(file) == document_.GetText() && same_strokes && same_water) {
            fs::remove(file, ec);  // the file holds all of it
            fs::remove(file.string() + ".path", ec);
            fs::remove(file.string() + ".strokes", ec);
            fs::remove(file.string() + ".water", ec);
            continue;
        }
        const fs::file_time_type time = fs::last_write_time(file, ec);
        if (time >= newest) {
            newest = time;
            recovered_file_ = file.string();
        }
    }
    crash_text_.clear();
    if (!recovered_file_.empty()) {
        // Why it ended, when it left a report after the copy (poligon/core/crash_handler.h).
        char program[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, program, MAX_PATH);
        const fs::path report = fs::path(program).replace_extension().string() + "_crash.txt";
        if (fs::exists(report, ec) && fs::last_write_time(report, ec) >= newest) {
            std::ifstream file(report);
            std::string first;
            std::getline(file, first);
            crash_text_ = first + "\n(the whole report: " + report.string() + ")";
            Say(crash_text_, true);
        }
        Say("an editor ended before it saved this level: recovery.restore takes its copy, recovery.discard throws it away");
    }
}

// --- The program ---

int RunEditor(const EditorConfig& given_config, int argc, char** argv) {
    InstallCrashHandler();
    if (argc == 2 && std::strcmp(argv[1], "--version") == 0) {
        const std::string folder = GetProgramEngineFolder(GetOwnProgramPath());
        std::printf("editor %s%s%s\n", GetEngineVersionString(), folder.empty() ? "" : " in ", folder.c_str());
        return 0;
    }
    const bool forwarded = TakeForwarded();
    EditorConfig config = given_config;
    CommandLineOptions options;
    std::string error;
    const std::vector<CommandLineOption> own = {{"level", true},  {"assets", true},   {"asset-list", true}, {"prefabs", true}, {"materials", true}, {"land", true},     {"game", true},
                                                {"show-all", false}, {"project", true}, {"camera", true},     {"data", true},    {"commands", true}, {"serve", false}};
    if (ParseCommandLine(argc, argv, options, error, own) && options.positional.size() > 1) {
        error = "unexpected argument \"" + options.positional[1] + "\"";
    }
    const bool serve = options.extra.count("serve") != 0;
    if (error.empty() && serve && !options.headless) {
        error = "--serve is for --headless: an editor with a window always answers";
    }
    if (!error.empty()) {
        std::fprintf(stderr,
                     "editor: %s\n"
                     "usage: editor [PROJECT.poligon] [--level PATH] [--assets PATH;PATH] [--asset-list PATH] [--prefabs FOLDER] [--materials FOLDER] [--land FOLDER]\n"
                     "              [--game PROGRAM] [--render-settings PATH] [--camera X,Y,Z,TURN,TILT] [--data FOLDER] [--commands FILE]\n"
                     "              [--headless --ticks N | --headless --serve] [--dump-frame PATH.png] [--backend d3d12|vulkan] [--resolution WxH]\n",
                     error.c_str());
        return 2;
    }
    std::error_code path_error;
    const auto absolute = [&path_error](const std::string& path) { return fs::absolute(path, path_error).string(); };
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
    if (options.extra.count("materials") != 0) {
        config.material_folder = absolute(options.extra["materials"]);
    }
    if (options.extra.count("land") != 0) {
        config.land_folder = absolute(options.extra["land"]);
    }
    if (options.extra.count("game") != 0) {
        config.game_program = absolute(options.extra["game"]);
    }
    if (options.extra.count("data") != 0) {
        config.data_folder = absolute(options.extra["data"]);
    }
    const std::string program = absolute(argv[0]);
    std::string project_path;
    if (options.extra.count("project") != 0) {
        project_path = absolute(options.extra["project"]);
    } else if (!options.positional.empty()) {
        project_path = absolute(options.positional[0]);
    } else if (!config.project.empty()) {
        project_path = FindProject(fs::path(program).parent_path().string(), config.project);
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
        // The version of Poligon the project is on: this editor's, or that version's editor takes over.
        EngineFolder engine;
        bool pinned = false;
        const std::string own_folder = GetProgramEngineFolder(GetOwnProgramPath());
        std::string refusal;
        if (!ResolveProjectEngine(project, engine, pinned, refusal)) {
            refusal = "this editor is Poligon " + std::string(GetEngineVersionString()) + ". " + refusal;
        } else if (pinned && !IsSameFolder(own_folder, engine.folder)) {
            const std::string other = engine.GetProgram("editor");
            if (!forwarded && fs::exists(other, path_error)) {
                std::printf("editor: this editor is Poligon %s (%s); %s is on Poligon %s: starting %s\n", GetEngineVersionString(), own_folder.c_str(),
                            project.name.c_str(), engine.version.c_str(), other.c_str());
                return ForwardToProgram(other);
            }
            refusal = "this editor is Poligon " + std::string(GetEngineVersionString()) + " (" + own_folder + "); " + project.path + " is on Poligon " + engine.version + " (" +
                      engine.folder + "), whose editor " + (forwarded ? "started this one" : other + " is not there") +
                      ". Open the project with that version's editor, or move the game to this version: poligon upgrade " + GetEngineVersionString() + " \"" +
                      project.path + "\"";
        } else if (pinned) {
            bool changed = false;
            if (!WriteProjectPresets(project, engine.folder, changed, refusal)) {
                refusal = "cannot make CMakeUserPresets.json: " + refusal;
            } else if (changed) {
                std::printf("editor: CMakeUserPresets.json made for %s\n", engine.folder.c_str());
            }
        }
        if (!refusal.empty()) {
            std::fprintf(stderr, "editor: %s\n", refusal.c_str());
            if (!options.headless) {
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Poligon editor", refusal.c_str(), nullptr);
            }
            return 2;
        }
        // A game's own editor knows its components, so it takes over when it is built.
        const std::string own_editor = project.GetPath(project.editor);
        if (!config.register_components && !options.headless && !own_editor.empty() && fs::exists(own_editor, path_error) &&
            !fs::equivalent(own_editor, program, path_error)) {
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
        fill(config.material_folder, project.materials);
        fill(config.land_folder, project.land);
        if (project.module.empty()) {
            fill(config.game_program, project.game);
        }
        if (config.asset_paths.empty()) {
            config.asset_paths = {project.GetPath(project.cooked)};
        }
        const std::string level = project.GetPath(project.start_level);
        if (config.level.empty() && fs::exists(level, path_error)) {
            config.level = level;
        }
        config.game_arguments.insert(config.game_arguments.end(), {"--project", project.path});
        config.title = project.name + " - " + config.title;
    }
    if (options.headless && options.ticks == 0 && !serve) {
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
        bool good = true;
        std::printf("editor: %s\n", CookProject(project, renderer, good).c_str());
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
        if (!options.render_settings_path.empty() && !LoadRenderSettings(options.render_settings_path.c_str(), app.GetSettings(), error)) {
            std::fprintf(stderr, "editor: %s\n", error.c_str());
            return 2;
        }
        if (!project.module.empty() && !app.LoadModule(error)) {
            app.Say(error);
        }
        if (app.NeedsBuild()) {
            app.OpenAfterBuild(config.level);
            if (options.headless) {
                app.WaitForBuild();
                if (app.NeedsBuild()) {
                    return 2;  // said why
                }
            }
        } else if (!config.level.empty()) {
            if (app.GetDocument().Open(config.level, error)) {
                app.LevelChanged();
            } else {
                app.Say(error, true);
                if (options.headless) {
                    return 2;
                }
                app.GetDocument().New();  // with a window: an empty level, and the reason in the console
            }
        } else {
            app.LevelChanged();
        }
        if (options.extra.count("camera") != 0 && !app.SetCamera(options.extra["camera"])) {
            std::fprintf(stderr, "editor: --camera takes X,Y,Z,TURN,TILT\n");
            return 2;
        }
        if ((!options.headless || serve) && !app.StartServer(error)) {
            app.Say("other programs cannot reach this editor: " + error, true);
            exit_code = serve ? 1 : exit_code;
        }
        if (options.extra.count("commands") != 0) {
            const std::string path = options.extra["commands"];
            int failed_line = 0;
            std::error_code there;
            if (!fs::exists(path, there)) {
                std::fprintf(stderr, "editor: no %s\n", path.c_str());
                return 2;
            }
            const CommandResult result = app.GetCommands().RunScript(ReadText(path), "script", failed_line);
            if (!result.ok) {
                app.Say(path + ":" + std::to_string(failed_line) + ": " + FormatCommandResult(result), true);
                exit_code = 1;
            }
        }
        if (serve) {
            if (exit_code == 0) {
                std::printf("editor: answering as process %lu\n", GetCurrentProcessId());
                std::fflush(stdout);
                while (!app.WantsToQuit()) {
                    ProcessPlatformEvents();
                    app.Tick();
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            }
            app.Finish();
            return exit_code;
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
        app.Finish();
        std::printf("editor: %d entities, %d objects in %s\n", static_cast<int>(app.GetDocument().GetScene().ListEntities(true).size()),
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
