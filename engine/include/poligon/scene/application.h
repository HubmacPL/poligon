#pragma once

#include <memory>
#include <string>
#include <vector>

#include "poligon/core/command_line.h"
#include "poligon/core/game_loop.h"
#include "poligon/render/render_settings.h"
#include "poligon/scene/scene.h"
#include "poligon/ui/ui.h"
#include "poligon/world/level.h"
#include "poligon/world/level_land.h"

namespace poligon {

class AssetLibrary;
class AudioSystem;
class Input;
class LevelLand;
class PhysicsWorld;
class Renderer;

// What a game built on Application starts with.
struct ApplicationConfig {
    // In the window's title and in messages ("hunt: cannot open ...").
    std::string name = "game";
    int ticks_per_second = 60;
    // The game's project file (poligon/scene/project.h), looked for in the program's folder and the
    // folders above it; --project PATH replaces it. It fills in what is left empty below: the
    // assets (the cooked folder, or the archive beside it: cooked.pak), the level, the prefabs, the land. Empty:
    // no project.
    std::string project;
    // Cooked asset folders or archives (AssetLibrary::Open), absolute or relative to the
    // program's folder. --assets PATH (repeatable as PATH;PATH) replaces them.
    std::vector<std::string> asset_paths;
    // The level loaded before OnStart (LoadSceneLevel), absolute or relative to the program's
    // folder; empty = none. --level PATH replaces it.
    std::string level;
    // The folder of the prefab files (NAME.prefab), likewise; empty = no prefabs.
    std::string prefab_folder;
    // The file of the input's bindings (Input::ReadBindings), likewise; when it is there its bindings take
    // the place of those OnSetUpInput made for the actions it names.
    std::string bindings;
    // The folder of the material files (NAME.material), likewise; empty = no materials.
    std::string material_folder;
    // The folder of the game's user interface (poligon/ui/ui.h: RML documents, RCSS styles, pictures,
    // fonts, translations), likewise; a project's "ui" folder. When it is there the game has a
    // UserInterface (GetUi): its actions are added before OnSetUpInput, it takes the input every tick before
    // OnTick and is drawn every frame after OnDraw. Empty or missing: none.
    std::string ui_folder;
    // Where the cooked land of a level that names one ("world NAME") is, likewise relative; --land PATH
    // replaces it. Empty: the cooked land is read from the asset paths as it is (a released game).
    std::string land_folder;
    // What cooks it there when it is missing or out of date: &CookLevelLand in a program with the tool
    // side (poligon_world_build: examples, tools). A game has none: its land is cooked by the editor,
    // poligon release or asset_cooker, and one that is missing is an error saying so.
    LevelLandCooker land_cooker = nullptr;
    // The look when the level names no render settings file; --render-settings replaces it.
    RenderSettings render_settings;
    // The program's own command line options, on top of the standard ones and --level, --assets, --land.
    std::vector<CommandLineOption> options;
    // Words a level line may start with that the game reads itself (Level::other_lines).
    std::vector<std::string> level_words;
    bool physics = true;
    bool audio = true;
    Color clear_color{0.53f, 0.73f, 0.90f, 1.0f};
};

// A game on the scene: RunApplication makes the window and the renderer, the flecs world with
// the scene, physics, sound, the assets, input with recording and replay, and the standard
// command line (headless runs, frame and state dumps, the hash log, graphics presets); loads the
// level; runs the loop; and writes what was asked for at the end. The game fills in the On...
// functions. Everything below stays reachable (GetRenderer, GetPhysics, ...), so a game draws or
// simulates things of its own beside the scene.
//
//     class Hunt : public poligon::Application {
//         void OnSetUpInput(poligon::Input& input) override { fire_ = input.AddAction("fire"); ... }
//         void OnStart() override { GetScene().RegisterComponent<Deer>(); ... }
//         void OnTick(const poligon::TickInfo& tick) override { ... }  // before the systems run
//     };
//     int main(int argc, char** argv) {
//         poligon::ApplicationConfig config;
//         config.name = "hunt";
//         config.asset_paths = {"data/cooked"};
//         config.level = "data/levels/reserve.level";
//         Hunt hunt;
//         return poligon::RunApplication(hunt, config, argc, argv);
//     }
//
// A level that names a streamed world has its land too (poligon/world/level_land.h): drawn around
// the camera, with its bodies around every moving body and character of the scene. World
// coordinates are then the map's. Without a camera entity the view starts at the level's start.
//
// Keys with a window: Escape quits (not in a game with a user interface, where it is the interface's
// "back"), Tab shows or hides the debug windows, F switches the free camera (docs/en/debug_tools.md).
class Application {
public:
    Application();
    virtual ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Called before anything else, to add the game's actions and bindings (a replay needs them).
    virtual void OnSetUpInput(Input& /*input*/) {}
    // Called once the world and the scene exist and before the level loads: register the game's
    // components here (Scene::RegisterComponent) and create its systems (each with a phase).
    virtual void OnCreateWorld() {}
    // Called once after the level is loaded, before the first tick.
    virtual void OnStart() {}
    // Called every tick before the world's systems run (world.progress), with Input at this tick.
    virtual void OnTick(const TickInfo& /*tick*/) {}
    // Called every frame with the scene's camera (or the default one), to change it.
    virtual void OnCamera(Camera& /*camera*/) {}
    // Called every frame after the scene is drawn, between Renderer::BeginFrame and EndFrame.
    virtual void OnDraw() {}
    // Called every frame the debug windows are shown (never in headless runs): ImGui windows.
    virtual void OnDebugWindows() {}
    // Called once after the last tick.
    virtual void OnShutdown() {}

    flecs::world& GetWorld();
    Scene& GetScene();
    Renderer& GetRenderer();
    Input& GetInput();
    PhysicsWorld& GetPhysics();
    AudioSystem& GetAudio();
    AssetLibrary& GetAssets();
    RenderSettings& GetRenderSettings();
    const CommandLineOptions& GetOptions() const;
    const ApplicationConfig& GetConfig() const;
    // The game's user interface, nullptr without a ui folder (ApplicationConfig::ui_folder), and its actions.
    UserInterface* GetUi();
    const UiActions& GetUiActions() const;
    // The level loaded (its land, start, objects and the lines the game reads itself).
    Level& GetLevel();
    const std::string& GetLevelPath() const;
    // The level's land; nullptr when the level has none. Another object after LoadLevel.
    LevelLand* GetLand();
    // The program's folder; relative paths of the config are taken from it.
    const std::string& GetProgramFolder() const;
    bool IsHeadless() const;
    // Ends the run after this tick.
    void Quit();

    // Replaces the scene's entities and the level by those of another level file.
    bool LoadLevel(const std::string& path, std::string& error);
    // Makes the next tick's index `tick` (GameLoop::SetNextTick): a game that loads a save while it runs goes on
    // with the save's game time. Between ticks, not while recording or replaying input.
    void SetNextTick(std::int64_t tick);

    struct Context;

private:
    friend int RunApplication(Application& application, const ApplicationConfig& config, int argc, char** argv);
    friend class GameSession;
    Context* context_ = nullptr;
};

// Puts a state dump (DumpWorldStateToJson, --dump-state) onto a scene whose level is loaded: the world's game
// entities are replaced by the dump's (LoadWorldStateFromJson), and what the scene keeps beside them for
// physics is made again from the components at the next tick (their bodies and characters start where the
// components say, at their velocities; contacts and sleeping start anew). --load-state and the editor's
// play.start state= do this.
bool LoadGameStateDump(flecs::world& world, Scene& scene, const std::string& path, std::string& error);

// Runs the game; returns the program's exit code (0, 1 when writing a result failed, 2 for a
// bad command line or a missing file). Command line: the standard options (docs/en/game_loop.md)
// plus --project PATH, --level PATH, --assets PATH, --land PATH, --load-state PATH.json (go on from a state
// dump), --first-tick N (the first tick's index: with --load-state of a dump made after N ticks and --replay of
// the whole recording, the run goes on where that one was) and the config's own.
int RunApplication(Application& application, const ApplicationConfig& config, int argc, char** argv);

} // namespace poligon
