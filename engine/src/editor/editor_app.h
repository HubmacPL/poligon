#pragma once

#include <chrono>
#include <filesystem>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <imgui.h>
// After imgui.h, whose types it uses.
#include <ImGuizmo.h>

#include "build_runner.h"
#include "command_ui.h"
#include "editor_camera.h"
#include "editor_land.h"
#include "level_check.h"
#include "outline.h"
#include "poligon/debug/free_camera.h"
#include "poligon/editor/connection.h"
#include "poligon/editor/editor.h"
#include "poligon/render/shader_package.h"
#include "poligon/render/render_settings.h"
#include "poligon/render/renderer.h"
#include "poligon/core/fixed_step_clock.h"
#include "poligon/scene/game_module.h"
#include "poligon/scene/game_session.h"
#include "poligon/scene/project.h"
#include "poligon/ui/ui.h"
#include "poligon/assets/material_asset.h"
#include "poligon/audio/audio.h"
#include "poligon/world/navigation.h"
#include "scene_marks.h"
#include "shader_builder.h"
#include "thumbnails.h"

namespace poligon {

// The editor program over an EditorDocument and its commands: editor_app.cpp (a frame, files, autosave,
// the program), app_commands.cpp (the commands that need the program), editor_windows.cpp (menus, the
// scene, the level, the inspector), editor_tools.cpp (files, console, history, the command list,
// dialogs), editor_build.cpp (the game's code: built, loaded, exchanged; Play).
class Input;

class EditorApp {
public:
    EditorApp(const EditorConfig& config, Project& project, const std::string& program, Renderer& renderer, AssetLibrary* assets, bool headless);
    ~EditorApp();

    EditorDocument& GetDocument() { return document_; }
    EditorCommands& GetCommands() { return commands_; }
    EditorLand& GetEditorLand() { return land_; }
    RenderSettings& GetSettings() { return settings_; }
    bool WantsToQuit() const { return quit_; }
    // The window was closed: with unsaved changes it asks first.
    void Close();
    void Say(const std::string& message, bool is_error = false);
    bool SetCamera(const std::string& text);
    // For tests: entities and things selected in turn, every window's content shown.
    void ShowAll();
    // After a level was opened or made: its look, its land, the view at its start, what was recovered.
    void LevelChanged();
    // Answers what other programs ask; false when the connection could not be made.
    bool StartServer(std::string& error);
    // Answers one request; true when there was one.
    bool PollServer();
    void Frame();
    // What also goes on without a picture: autosave.
    void Tick();
    // The project's game module, when it has one: loaded if it is built; otherwise it must be built before
    // a level of the project can be read.
    bool LoadModule(std::string& error);
    bool NeedsBuild() const;
    void OpenAfterBuild(const std::string& level);
    void WaitForBuild();
    // A clean end: the autosave is not needed any more.
    void Finish();

private:
    enum class ItemKind { Level, Prefab, Model, Sound, Image, Folder, File, Material };
    // One thing in the file browser, and what is dragged from it.
    struct Item {
        ItemKind kind = ItemKind::File;
        std::string name;  // as a command takes it: a prefab's, a model's name; a level's path
        std::string label;
        std::string path;  // the file, if it is one
    };
    struct ConsoleLine {
        std::string text;
        bool is_error = false;
    };

    // --- editor_app.cpp ---
    void GoToStart();
    void LoadLookOfLevel();
    // `marks`: their texts are drawn into the picture.
    void DrawScene(const Camera& camera, RenderTargetHandle target, bool outline, const Marks* marks = nullptr);
    void DrawObjectsAndMarkers();
    void LoadObjectModels();
    void DrawMarker(const glm::dvec3& position, Color color);
    Camera GetViewCamera() const;
    void WatchLevelFile();
    void WatchAssetList();
    void WatchPrefabs();
    // What the files with an ending in a folder are like: their names, times and sizes as one text.
    std::string LookAtFiles(const std::string& folder, const std::string& ending) const;
    void ReadAssetNames();
    std::filesystem::file_time_type AssetListTime() const;
    std::string LevelPath(const std::string& typed) const;
    bool OpenProject(const std::string& path, std::string& error);
    bool HandleRequest(const std::string& command, bool as_json, std::string& answer);
    // A person's command: asks about unsaved changes, or for a file, when the command needs it.
    // Inside the windows' frame: when the frame has ended.
    void RunPerson(const CommandCall& call);
    bool in_windows_ = false;
    std::vector<std::function<void()>> pressed_;
    std::vector<CommandCall> to_press_;  // window.press
    // A mouse and keys given by window.input, a step each frame (editor_input.cpp).
    void AddInputCommands();
    void GiveInput();
    std::deque<std::vector<std::string>> given_input_;
    bool has_given_mouse_ = false;
    glm::vec2 given_mouse_{0.0f};
    void AskForFile(const CommandCall& call, const std::string& argument);
    void TakeFileDialogs();
    EditorRay GetRay(const Camera& camera, float x, float y, float aspect) const;
    // Where the ray meets the land, or height 0, or 6 m ahead.
    glm::dvec3 FindPlace(const EditorRay& ray);
    bool TakePicture(const Camera& camera, int width, int height, int frames, const MarkSettings& marks, bool outline, const std::string& path,
                     Marks& drawn, std::string& error);
    std::vector<LevelProblem> CheckOpenLevel();

    // Autosave: the level as text in the data folder while it has unsaved changes, for the next start
    // after a crash.
    std::string AutosaveFile() const;
    bool Autosave(std::string& error);
    void RemoveAutosave();
    void FindRecovered();

    // --- app_commands.cpp ---
    void AddCommands();
    void AddFileCommands();
    void AddViewCommands();
    void AddProgramCommands();
    void AddSceneCommands();

    // --- editor_build.cpp ---
    std::string GetModulePath() const;
    bool StartBuild(std::string& error);
    void FinishBuild();
    void FillBuildResult(CommandResult& result) const;
    bool StartGame(std::string& error);
    // Files of the project deleted (editor_files.cpp).
    bool CanDelete(const std::string& path, std::string& error) const;
    std::vector<std::string> FindUsers(const std::string& path);
    static bool MoveToRecycleBin(const std::string& path);
    CommandCall replace_asked_;  // what would write over something
    std::string replace_reason_;
    std::string delete_asked_;                // the file asked about
    std::vector<std::string> delete_users_;  // and what uses it
    bool OpenFile(const std::string& file, int line_number, std::string& error) const;
    std::string FindScript(const std::string& component) const;  // its .cpp, empty when there is none
    void AddBuildCommands();

    // --- editor_release.cpp ---
    std::string GetReleaseStep() const;
    void FinishRelease();
    void FillReleaseResult(CommandResult& result) const;
    void AddReleaseCommands();
    void FillUpgradeResult(CommandResult& result) const;
    void ReleaseWindow();

    void ProblemsWindow();

    // --- editor_play.cpp ---
    // What a game in the editor starts from: a level's text, and where it goes on.
    struct PlayStart {
        std::string text;
        std::int64_t first_tick = 0;
        bool paused = false;
        std::string record_path;
        std::string replay_path;
        std::string state_path;  // a state dump to go on from
    };
    void Later(std::function<void()> what);
    bool StartPlay(const PlayStart& start, std::string& error);
    void StopSession();
    void StopPlay();
    bool KeepPlay(PlayStart& kept);
    void GoOnPlaying(const PlayStart& kept);
    void CapturePlay();
    void ReleasePlay();
    void AdvancePlay();
    void StepPlay(int ticks);
    bool DrawPlay(const Camera& editor_camera, RenderTargetHandle target);
    std::map<std::string, std::filesystem::file_time_type> LookAtCooked() const;
    void ReloadCooked(const std::map<std::string, std::filesystem::file_time_type>& before);
    bool Cook(std::string& text);
    void AddPlayCommands();
    void GameInspector();
    void GameNode(Scene& scene, flecs::entity entity);
    bool in_game_inspector_ = false;

    // --- editor_brush.cpp ---
    void AddBrushCommands();

    // --- editor_water.cpp ---
    void AddWaterCommands();
    void AddRiverCommands();
    // Lakes' outlines over the scene: one being drawn, the points of the one selected moved; true when it took the mouse.
    bool WaterInScene(const Camera& camera, const ImVec2& corner, const ImVec2& size, const EditorRay& ray);
    int water_drag_point_ = -1;  // of the selected lake, while it is dragged
    glm::vec2 water_drag_place_{0.0f};  // a river's width in x while its width is dragged
    bool water_drag_width_ = false;

    // --- editor_assets.cpp ---
    bool WriteAssetList(const std::string& text, std::string& error);
    void CookNow(CommandResult& result);
    const LoadedModel* FindLoadedModel(const std::string& name, CommandResult& result);
    bool DrawPose(const std::string& name, int clip, float time, float turn_degrees, RenderTargetHandle target);
    void UpdateAnimation();
    void AddAssetCommands();
    void AssetsWindow();
    void AnimationWindow();

    // --- editor_game_tools.cpp ---
    void LoadNavMeshOfLevel();
    bool BuildLevelNavMesh(const NavMeshSettings& settings, const glm::dvec3* area_low, const glm::dvec3* area_high, NavMesh& mesh, std::string& error);
    bool ReadGameInput(Input& input, CommandResult& result);
    std::vector<std::pair<std::string, double>> TakeSystemTimes(int ticks);
    void AddGameToolCommands();
    void KeysWindow();
    void ProfilerWindow();

    // --- editor_ui.cpp ---
    std::string UiFolder() const;
    bool OpenUiPreview(const std::string& path, std::string& error);
    std::map<std::string, std::filesystem::file_time_type> ListUiFiles() const;
    void WatchUi();
    bool DrawUiPreview(RenderTargetHandle target, int width, int height);
    void DrawInterfaceWindowPicture();
    void AddUiCommands();
    void InterfaceWindow();

    // --- editor_look.cpp ---
    bool SetLook(const std::string& name, const std::string& value, CommandResult& result);
    void AddLookCommands();
    void LookWindow();

    // --- editor_materials.cpp ---
    std::string MaterialPath(const std::string& name) const;
    bool ReadMaterialText(const std::string& name, std::string& text) const;
    bool ReadMaterial(const std::string& name, MaterialAsset& material, CommandResult& result);
    bool WriteMaterialFile(const std::string& name, const std::string& text, bool remember, std::string& error);
    // One material changed, or with "" any: what is drawn with it is made again.
    void MaterialsChanged(const std::string& name);
    void WatchMaterials();
    bool BuildShaders(const std::vector<ShaderFile>& shaders, bool wait, std::string& error);
    void FinishShaders();
    const ShaderPackage* GetShaderPackage(const std::string& name);
    // What a material can set: with a shader its own parameters and textures.
    std::vector<MaterialMember> ListMembers(const MaterialAsset& material);
    std::vector<std::string> ListShaderNames() const;
    void FillShaderResult(CommandResult& result) const;
    static std::string KeepComments(const std::string& old_text, const std::string& new_text);
    void AddMaterialCommands();
    void ShowMaterial(const std::string& name);
    void MaterialWindow();
    void MaterialWidget(const std::string& material_name, MaterialAsset& material, const MaterialMember& member);

    // --- editor_windows.cpp ---
    void Windows(const Camera& camera);
    void MenuBar();
    void Layout();
    void SceneWindow(const Camera& camera);
    void Handles(const Camera& camera, const ImVec2& corner, const ImVec2& size);
    void LevelWindow();
    void EntityNode(flecs::entity entity);
    void EntityRefWidget(flecs::entity holder, std::map<std::string, std::string> arguments, const std::string& label, EntityRef value);
    void InspectorWindow();
    void EntityInspector(flecs::entity entity);
    void MemberWidget(flecs::entity entity, const std::string& entity_path, flecs::entity_t component, const ecs_member_t& member);
    void ObjectInspector(int index);
    void StatusBar();
    bool BeginWindow(const char* name);

    // --- editor_tools.cpp ---
    void FilesWindow();
    std::vector<Item> ListItems() const;
    void ItemTile(const Item& item, float size);
    void DropItem(const Item& item, const glm::dvec3& place);
    void ConsoleWindow();
    void HistoryWindow();
    void CommandList();
    void Dialogs();

    const EditorConfig& config_;
    Project& project_;
    std::string program_;
    std::string data_folder_;
    std::string layout_file_;
    ShaderBuilder shader_builder_;
    Renderer& renderer_;
    AssetLibrary* assets_;
    bool headless_;
    // Before everything that may use its code.
    std::unique_ptr<LoadedGameModule> module_;
    std::filesystem::file_time_type module_time_ = std::filesystem::file_time_type::min();
    // A game running in the editor; after the module, whose code it is.
    Application* game_ = nullptr;
    void (*destroy_game_)(Application*) = nullptr;
    std::unique_ptr<GameSession> session_;
    std::unique_ptr<FixedStepClock> play_clock_;
    std::chrono::steady_clock::time_point play_time_ = std::chrono::steady_clock::now();
    double play_frame_seconds_ = 0.0;
    bool paused_ = false;
    bool play_captured_ = false;
    bool play_own_camera_ = false;
    std::string play_selected_;
    char play_filter_[64] = {};
    std::vector<std::function<void()>> later_;
    EditorDocument document_;
    EditorCommands commands_;
    CommandUi ui_;
    EditorLand land_;
    EditorServer server_;
    bool serving_ = false;
    bool answering_ = false;           // a command of another program is being run
    bool answer_after_build_ = false;  // whose answer waits for the build
    bool waiting_ = false;
    bool waiting_json_ = false;
    CommandCall waiting_call_;
    BuildRunner builder_;
    BuildRunner releaser_;  // "poligon release", or "poligon upgrade" (tool_job_)
    std::string tool_job_ = "release";
    // The version the project was moved to by engine.upgrade: this editor builds its code no more.
    std::string engine_moved_to_;
    bool answer_after_release_ = false;
    bool waiting_for_release_ = false;
    std::string release_edit_;  // the field being written in
    std::string release_text_;
    std::vector<BuildMessage> build_messages_;
    std::string build_error_;
    std::vector<std::string> left_out_;
    std::function<void()> after_build_;
    std::string pending_level_;  // opened once the code is built
    Thumbnails thumbnails_;

    RenderSettings settings_;
    FreeCamera camera_;
    EditorCamera editor_camera_;
    MeshHandle marker_mesh_;
    Outline outline_;
    MarkSettings marks_;
    // Steps the handle moves in, when `snap_` is on or Ctrl is held.
    bool snap_ = false;
    bool snap_to_ground_ = false;
    float grid_step_ = 0.5f;
    float turn_step_ = 15.0f;
    int land_number_ = 0;
    std::vector<LevelProblem> level_problems_;
    bool level_checked_ = false;
    char level_filter_[64] = {};
    std::string clipboard_;
    RenderTargetHandle scene_target_;
    RenderTargetHandle picture_target_;
    ImVec2 scene_corner_{0.0f, 0.0f};  // of the scene window's inside in the window, at the last frame
    ImVec2 scene_size_{640.0f, 360.0f};  // of the scene window's inside, at the last frame
    bool scene_hovered_ = false;

    std::vector<std::string> levels_;
    std::vector<std::string> models_;
    std::vector<std::string> sounds_;
    std::vector<std::string> prefabs_;
    std::vector<std::string> materials_;
    std::vector<std::string> textures_;
    std::vector<std::string> shader_assets_;  // of the asset list
    std::vector<std::string> ground_textures_;
    std::set<std::string> failed_;
    std::filesystem::file_time_type list_time_ = std::filesystem::file_time_type::min();
    int frames_ = 0;
    int level_frames_ = 0;
    // Materials: the one shown, the one whose slider is dragged with its text, changes to take back.
    struct MaterialStep {
        std::string name;
        std::string before;  // empty: there was no file
        std::string after;
    };
    std::string shown_material_;
    std::string live_material_;
    std::string live_material_text_;
    std::string live_value_;
    std::vector<MaterialStep> material_undo_;
    std::vector<MaterialStep> material_redo_;
    std::string seen_materials_;
    std::string new_materials_;
    std::string shown_asset_;
    std::string animation_model_;
    int animation_clip_ = -1;
    float animation_time_ = 0.0f;
    float animation_turn_ = 30.0f;
    bool animation_playing_ = true;
    bool animation_visible_ = false;
    RenderTargetHandle animation_target_;
    std::unique_ptr<AudioSystem> audio_;
    VoiceHandle playing_sound_;
    std::vector<float> profile_frames_;
    std::vector<std::pair<std::string, double>> profile_systems_;
    std::int64_t profile_tick_ = 0;
    std::map<std::uint64_t, double> system_times_;
    std::vector<RenderSettings> look_undo_;
    std::vector<RenderSettings> look_redo_;
    RenderSettings look_before_;  // when a slider was taken hold of
    std::string look_value_;
    bool look_live_ = false;
    bool look_changed_ = false;
    char look_filter_[64] = {};
    std::string seen_sources_;
    std::string new_sources_;
    std::chrono::steady_clock::time_point source_time_ = std::chrono::steady_clock::now();
    std::chrono::steady_clock::duration source_wait_ = std::chrono::seconds(1);
    std::string seen_shaders_;
    std::string new_shaders_;
    std::chrono::steady_clock::time_point material_time_ = std::chrono::steady_clock::now();
    std::vector<BuildMessage> shader_messages_;
    std::map<std::string, std::unique_ptr<ShaderPackage>> shader_packages_;  // null: not built
    std::string seen_prefabs_;  // as they are shown
    std::string new_prefabs_;   // as they were at the last look
    std::chrono::steady_clock::time_point prefab_time_ = std::chrono::steady_clock::now();
    std::string level_below_;  // the level a prefab was opened from
    FreeCamera camera_below_;
    std::string seen_text_;     // the changed file at the last look
    std::string refused_text_;  // a changed file that does not read

    std::string message_;
    bool message_is_error_ = false;  // shown red in the status bar
    std::vector<ConsoleLine> console_;
    bool console_moved_ = false;
    char console_text_[1024] = {};
    std::vector<std::string> typed_;
    int typed_at_ = -1;

    bool quit_ = false;
    bool conflict_ = false;
    bool show_all_ = false;
    int shown_frames_ = 0;
    ImGuizmo::OPERATION operation_ = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE mode_ = ImGuizmo::WORLD;

    // A command that waits for an answer: about unsaved changes, or for its arguments in the list.
    bool ask_unsaved_ = false;
    CommandCall asked_;
    bool land_selected_ = false;
    bool has_brush_place_ = false;  // where the brush was in the last frame, and the mouse
    glm::dvec3 brush_place_{0.0};
    glm::vec2 brush_mouse_{0.0f};
    glm::dvec3 land_drag_{0.0};  // how far the handle has taken it; moved when it is let go
    void LandHandle(const Camera& camera, const ImVec2& corner, const ImVec2& size);
    char entity_filter_[128] = {};         // of the list of entities of a reference
    flecs::entity_t pressed_entity_ = 0;  // in the level's tree, until the button goes up
    bool command_list_ = false;
    bool command_list_open_ = false;  // its popup was open in the last frame
    char command_filter_[128] = {};
    std::string command_chosen_;
    std::map<std::string, std::string> command_values_;
    CommandCall command_asked_;  // the list opens with this command's form

    // File dialogs of the system, which answer on any thread.
    struct DialogAnswers {
        std::mutex mutex;
        std::vector<std::pair<CommandCall, std::string>> chosen;
        std::vector<std::string> errors;
    };
    std::shared_ptr<DialogAnswers> dialogs_ = std::make_shared<DialogAnswers>();

    std::string browse_ = "Prefabs";
    std::string browse_folder_;
    std::string browse_asked_;  // a folder files.show asks for
    char browse_filter_[64] = {};
    float tile_size_ = 84.0f;

    std::set<std::string> closed_windows_;
    // The previewed document of the game's user interface (editor_ui.cpp).
    std::unique_ptr<UserInterface> ui_preview_;
    std::string ui_preview_path_;
    std::map<std::string, std::filesystem::file_time_type> ui_preview_files_;
    std::chrono::steady_clock::time_point ui_watch_time_{};
    glm::ivec2 ui_preview_size_{1280, 720};
    glm::ivec2 ui_target_size_{0, 0};
    RenderTargetHandle ui_target_;
    RenderTargetHandle ui_picture_target_;
    bool ui_debugger_ = false;
    std::string focus_window_;
    bool reset_layout_ = false;
    bool layout_made_ = false;
    int focus_files_ = 0;

    std::chrono::steady_clock::time_point autosave_time_ = std::chrono::steady_clock::now();
    std::string autosaved_text_;
    std::string crash_text_;      // why it ended, if it said so
    std::string recovered_file_;  // what an editor that did not end cleanly left of this level

    // A script of commands that commands.run_script read, to be run after it.
    std::string script_waits_;
    std::string script_path_;
    std::string script_author_;
};

// Starts another program and goes on.
bool StartProgram(const std::string& program, const std::vector<std::string>& arguments);
// Cooks a project's asset list into its cooked folder; what there is to say about it.
std::string CookProject(const Project& project, Renderer& renderer, bool& good);

} // namespace poligon
