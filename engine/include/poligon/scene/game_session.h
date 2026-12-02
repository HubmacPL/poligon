#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "poligon/render/renderer.h"
#include "poligon/scene/application.h"
#include "poligon/world/land_strokes.h"

namespace poligon {

// What a GameSession starts with.
struct GameSessionSetup {
    Renderer* renderer = nullptr;
    AssetLibrary* assets = nullptr;  // nullptr: none
    std::string project;             // the project's file; empty: none
    std::string program_folder;      // where the config's relative paths begin
    std::string prefab_folder;       // these two replace the config's and the project's
    std::string material_folder;
    std::string land_folder;
    std::string level_text;
    std::string level_path;  // the file it would be in, for what it names beside it
    // The land's strokes, instead of those in the level's file.
    bool strokes_given = false;
    LandStrokes strokes;
    RenderSettings render_settings;
    bool headless = false;        // sound into memory, the land loaded at once
    std::int64_t first_tick = 0;  // of a game that goes on after its code was exchanged
    std::string record_path;      // the input's recording, written as it goes
    std::string replay_path;      // or read
    // A state dump (--dump-state, play.state) put on the level once it is loaded: the game goes on from there
    // (LoadGameStateDump). Empty: none.
    std::string state_path;
};

// A game run inside another program, tick by tick: what the editor's Play does. It is the game
// RunApplication would run, with the same systems, physics and state from the same level (the same state
// hash after the same ticks), drawn with the host's renderer and assets.
//
//     poligon::GameSession session;
//     if (session.Start(*game, config, setup, error)) {
//         session.GetInput().HoldAction(forward, 1.0f);
//         session.Tick();
//         session.Draw(target, nullptr, 1.0 / 60.0);
//     }
//
// The application must outlive the session; it can be started in another one afterwards.
class GameSession {
public:
    GameSession();
    ~GameSession();
    GameSession(const GameSession&) = delete;
    GameSession& operator=(const GameSession&) = delete;

    // Once. The input takes the state given to Input::SetDeviceState and held actions, or a replay.
    bool Start(Application& application, const ApplicationConfig& config, const GameSessionSetup& setup, std::string& error);
    void Tick();
    // A picture as the game draws it, by its own camera or another; outside BeginFrame and EndFrame.
    void Draw(RenderTargetHandle target, const Camera* camera, double frame_seconds);
    // The same without its end, for the host to draw over it: Renderer::EndFrame follows.
    void BeginDraw(RenderTargetHandle target, const Camera* camera, double frame_seconds);
    // The game's own debug windows (Application::OnDebugWindows), in a frame with Dear ImGui.
    void DrawDebugWindows();

    std::int64_t GetTickCount() const;
    int GetTicksPerSecond() const;
    // The game called Application::Quit.
    bool WantsToQuit() const;
    Scene& GetScene();
    // The game's user interface, nullptr when it has none.
    UserInterface* GetUi();
    flecs::world& GetWorld();
    Input& GetInput();
    LevelLand* GetLand();
    Camera GetCamera();
    // Everything as a level: to go on from after the game's code was exchanged.
    std::string GetLevelText() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon
