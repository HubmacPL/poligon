// Play in the editor: the game run inside it (GameSession), by the window and by commands; and what is
// exchanged while it runs: the game's code, models and textures.
#include "editor_app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "document_commands.h"
#include "json_writer.h"
#include "poligon/assets/assets.h"
#include "poligon/core/image.h"
#include "poligon/core/input.h"
#include "poligon/core/platform.h"
#include "poligon/ecs/state_dump.h"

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

// The game of a project without code of its own: the scene's systems and nothing else.
class PlainGame : public Application {
public:
    explicit PlainGame(std::function<void(Scene&)> register_components) : register_components_(std::move(register_components)) {}
    void OnCreateWorld() override {
        if (register_components_) {
            register_components_(GetScene());
        }
    }

private:
    std::function<void(Scene&)> register_components_;
};

// The components of a scene by their names.
flecs::entity_t FindComponent(const Scene& scene, const std::string& name) {
    for (const flecs::entity_t component : scene.GetComponents()) {
        const char* own = ecs_get_name(scene.GetWorld().c_ptr(), component);
        if (own != nullptr && name == own) {
            return component;
        }
    }
    return 0;
}

std::string ValueOf(const Scene& scene, flecs::entity entity, const std::string& member) {
    const flecs::entity_t component = FindComponent(scene, member.substr(0, member.find('.')));
    if (component != 0 && entity.has(component)) {
        for (const std::string& line : scene.GetComponentLines(entity, component, false)) {
            if (line.compare(0, member.size() + 1, member + " ") == 0) {
                return line.substr(member.size() + 1);
            }
        }
    }
    return std::string();
}

} // namespace

// --- Start, stop, time ---

// What may not be done while a frame is drawn is done before the next.
void EditorApp::Later(std::function<void()> what) {
    if (renderer_.IsInFrame()) {
        later_.push_back(std::move(what));
    } else {
        what();
    }
}

bool EditorApp::StartPlay(const PlayStart& start, std::string& error) {
    if (document_.IsPrefab()) {
        error = "a prefab is open: go back to a level (prefab.close)";
        return false;
    }
    if (NeedsBuild()) {
        error = "the game's code is not built (build.run)";
        return false;
    }
    const Level& level = document_.GetLevel();
    if (!level.world.empty() && !config_.land_folder.empty() && !IsLevelLandCooked(level, config_.land_folder)) {
        error = "the level's land is not built (land.build)";
        return false;
    }
    if (!land_.Suspend()) {
        error = "the land is being built";
        return false;
    }
    commands_.EndLive();
    StopSession();
    ApplicationConfig config;
    if (module_ != nullptr) {
        module_->Get().configure(config);
        game_ = module_->Get().make_application();
        destroy_game_ = module_->Get().destroy_application;
    } else {
        game_ = new PlainGame(config_.register_components);
        destroy_game_ = [](Application* game) { delete game; };
    }
    GameSessionSetup setup;
    setup.renderer = &renderer_;
    setup.assets = assets_;
    setup.project = project_.path;
    setup.program_folder = module_ != nullptr ? fs::path(GetModulePath()).parent_path().string() : fs::path(program_).parent_path().string();
    setup.prefab_folder = config_.prefab_folder;
    setup.material_folder = config_.material_folder;
    setup.land_folder = config_.land_folder;
    setup.level_text = start.text;
    setup.level_path = document_.GetPath().empty() ? LevelPath("untitled") : document_.GetPath();
    setup.render_settings = settings_;
    setup.strokes_given = true;
    setup.strokes = document_.GetStrokes();
    setup.headless = headless_;
    setup.first_tick = start.first_tick;
    setup.record_path = start.record_path;
    setup.replay_path = start.replay_path;
    session_ = std::make_unique<GameSession>();
    if (!session_->Start(*game_, config, setup, error)) {
        StopSession();
        land_.Resume();
        return false;
    }
    play_clock_ = std::make_unique<FixedStepClock>(session_->GetTicksPerSecond(), 5);
    play_time_ = std::chrono::steady_clock::now();
    // Without a window no time passes but by play.step.
    paused_ = start.paused || headless_;
    if (renderer_.IsDebugUiActive() && !start.paused) {
        focus_window_ = "Scene";
    }
    return true;
}

void EditorApp::StopSession() {
    ReleasePlay();
    session_.reset();
    if (game_ != nullptr) {
        destroy_game_(game_);
        game_ = nullptr;
    }
}

void EditorApp::StopPlay() {
    if (session_ == nullptr) {
        return;
    }
    StopSession();
    land_.Resume();
}

// The game as it is, as text, to go on from after something was exchanged.
bool EditorApp::KeepPlay(PlayStart& kept) {
    if (session_ == nullptr) {
        return false;
    }
    kept = PlayStart();
    kept.text = session_->GetLevelText();
    kept.first_tick = session_->GetTickCount();
    kept.paused = paused_;
    return true;
}

void EditorApp::GoOnPlaying(const PlayStart& kept) {
    std::string error;
    if (StartPlay(kept, error)) {
        paused_ = kept.paused || headless_;
        Say("play: goes on with the new code at tick " + std::to_string(kept.first_tick));
    } else {
        Say("play: ended, " + error, true);
    }
}

// The mouse and the keyboard are the game's, or the editor's again.
void EditorApp::CapturePlay() {
    if (session_ == nullptr || headless_) {
        return;
    }
    play_captured_ = true;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard;
    ReadInputDevices();  // the way the mouse went until now is not the game's
    renderer_.SetMouseCaptured(true);
}

void EditorApp::ReleasePlay() {
    if (play_captured_) {
        play_captured_ = false;
        ImGui::GetIO().ConfigFlags &= ~(ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard);
        renderer_.SetMouseCaptured(false);
    }
    if (session_ != nullptr) {
        session_->GetInput().SetDeviceState(InputDeviceState{});
    }
}

// Ticks by the clock, before the picture is drawn.
void EditorApp::AdvancePlay() {
    if (session_ == nullptr) {
        return;
    }
    if (play_captured_ && (WasEscapePressed() || paused_)) {
        ReleasePlay();
    }
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - play_time_);
    play_time_ = now;
    play_frame_seconds_ = 0.0;
    if (paused_) {
        return;
    }
    const int ticks = play_clock_->Advance(elapsed.count());
    for (int i = 0; i < ticks && !session_->WantsToQuit(); ++i) {
        if (play_captured_) {
            session_->GetInput().SetDeviceState(ReadInputDevices());
        }
        session_->Tick();
        play_frame_seconds_ += 1.0 / session_->GetTicksPerSecond();
    }
    if (session_->WantsToQuit()) {
        Say("play: the game ended itself at tick " + std::to_string(session_->GetTickCount()));
        StopPlay();
    }
}

void EditorApp::StepPlay(int ticks) {
    for (int i = 0; i < ticks && session_ != nullptr && !session_->WantsToQuit(); ++i) {
        session_->Tick();
    }
    play_time_ = std::chrono::steady_clock::now();
    if (session_ != nullptr && session_->WantsToQuit()) {
        Say("play: the game ended itself at tick " + std::to_string(session_->GetTickCount()));
        StopPlay();
    }
}

// The game drawn in the scene window's place; false when none runs.
bool EditorApp::DrawPlay(const Camera& editor_camera, RenderTargetHandle target) {
    if (session_ == nullptr) {
        return false;
    }
    session_->Draw(target, play_own_camera_ ? &editor_camera : nullptr, play_frame_seconds_);
    return true;
}

// --- Models and textures cooked anew ---

std::map<std::string, fs::file_time_type> EditorApp::LookAtCooked() const {
    std::map<std::string, fs::file_time_type> files;
    const std::string folder = project_.path.empty() ? std::string() : project_.GetPath(project_.cooked);
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) {
        return files;
    }
    for (const auto& file : fs::recursive_directory_iterator(folder, ec)) {
        const std::string ending = file.path().extension().string();
        if (ending == ".pmodel" || ending == ".ptex") {
            files[fs::relative(file.path(), folder, ec).generic_string()] = fs::last_write_time(file.path(), ec);
        }
    }
    return files;
}

// What was cooked since `before` and is loaded is loaded again; everything shown is made anew from its text.
void EditorApp::ReloadCooked(const std::map<std::string, fs::file_time_type>& before) {
    std::vector<std::string> models;
    std::vector<std::string> textures;
    for (const auto& [file, time] : LookAtCooked()) {
        const auto old = before.find(file);
        if (old == before.end() || old->second == time) {
            continue;  // new ones are loaded when they are asked for
        }
        const std::string name = fs::path(file).replace_extension().generic_string();
        (fs::path(file).extension() == ".pmodel" ? models : textures).push_back(name);
    }
    failed_.clear();
    if ((models.empty() && textures.empty()) || assets_ == nullptr) {
        return;
    }
    PlayStart kept;
    const bool playing = KeepPlay(kept);
    StopSession();
    const bool land_was_there = land_.Suspend();
    std::vector<std::string> left_out;
    const std::function<void(Scene&)> components = module_ != nullptr ? std::function<void(Scene&)>(module_->Get().register_components) : config_.register_components;
    commands_.EndLive();
    document_.ExchangeComponents(
        [&] {
            for (const std::string& model : models) {
                assets_->UnloadModel(renderer_, model);
            }
            for (const std::string& texture : textures) {
                assets_->UnloadTexture(renderer_, texture);
            }
        },
        components, left_out);
    thumbnails_.Clear();
    if (land_was_there && !playing) {
        land_.Resume();
    }
    if (playing) {
        GoOnPlaying(kept);
    }
    std::string text;
    for (const std::string& model : models) {
        text += " " + model;
    }
    for (const std::string& texture : textures) {
        text += " " + texture;
    }
    Say("loaded again:" + text);
}

// --- Commands ---

void EditorApp::AddPlayCommands() {
    const auto playing = [this](R& result) {
        if (session_ == nullptr) {
            result.Fail("no game is running in the editor", {"play.start"});
            return false;
        }
        return true;
    };
    // An entity of the running game.
    const auto find = [this, playing](const CommandCall& call, R& result, flecs::entity& entity) {
        if (!playing(result)) {
            return false;
        }
        Scene& scene = session_->GetScene();
        entity = scene.FindEntityByPath(call.Get("entity"));
        if (!entity) {
            std::vector<std::string> paths;
            for (const flecs::entity one : scene.ListEntities(true)) {
                paths.push_back(scene.GetEntityPath(one));
            }
            result.Fail("the game has no entity \"" + call.Get("entity") + "\"", paths);
            result.error.argument = "entity";
            return false;
        }
        return true;
    };
    const auto fill = [this](R& result) {
        JsonWriter json;
        json.BeginObject().Key("playing").Bool(session_ != nullptr);
        if (session_ != nullptr) {
            json.Key("paused").Bool(paused_).Key("tick").Integer(session_->GetTickCount()).Key("ticks_per_second").Integer(session_->GetTicksPerSecond());
            char hash[32];
            std::snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(HashWorldState(session_->GetWorld())));
            json.Key("state_hash").Text(hash).Key("entities").Integer(static_cast<long long>(session_->GetScene().ListEntities(true).size()));
            result.message = std::string(paused_ ? "paused" : "playing") + " at tick " + std::to_string(session_->GetTickCount()) + ", state " + hash;
        } else {
            result.message = "not playing";
        }
        result.data = json.EndObject().GetText();
    };
    const auto start = [this, fill](const CommandCall& call, R& result) {
        PlayStart setup;
        setup.text = document_.GetText();
        setup.paused = call.GetBool("paused");
        setup.record_path = call.Get("record");
        setup.replay_path = call.Get("replay");
        if (renderer_.IsInFrame()) {
            Later([this, setup] {
                std::string error;
                if (!StartPlay(setup, error)) {
                    Say("play: " + error, true);
                }
            });
            return;
        }
        std::string error;
        if (!StartPlay(setup, error)) {
            result.Fail(error);
            return;
        }
        fill(result);
    };
    const std::vector<CommandParameter> start_arguments = {
        Argument("paused", "bool", "1: at tick 0, for play.step (always so without a window)", false, "0"),
        Argument("build", "bool", "0: with the code as it is loaded", false, "1 in a project with code"), Argument("record", "path", "records the input into this file", false, "none"),
        Argument("replay", "path", "takes the input from a recording", false, "none")};
    const auto build_and_start = [this, start](CommandCall& call, R& result) {
        if (project_.module.empty() || !call.GetBool("build", true)) {
            start(call, result);
            return;
        }
        std::string error;
        if (!StartBuild(error)) {
            result.Fail(error);
            return;
        }
        const CommandCall asked = call;
        after_build_ = [this, start, asked] {
            R started;
            start(asked, started);
            if (!started.ok) {
                build_error_ = started.error.reason;
                Say("play: " + started.error.reason, true);
            }
        };
        if (answering_) {
            answer_after_build_ = true;
        } else if (headless_ || call.author == "script") {
            WaitForBuild();
            FillBuildResult(result);
        } else {
            result.message = "building";
        }
    };
    commands_.Add({"play.start", "Play", "Builds the game's code and runs the game in the editor with the level as it is here. Play again starts anew. A click in the scene gives the game the mouse and the keyboard, Escape takes them back.",
                   CommandKind::File, start_arguments, "", build_and_start});
    commands_.Add({"play.toggle", "Play or stop", "Starts the game in the editor, or stops it.", CommandKind::File, {}, "F5", [this, build_and_start](CommandCall& call, R& result) {
                       if (session_ != nullptr) {
                           Later([this] { StopPlay(); });
                       } else {
                           build_and_start(call, result);
                       }
                   }});
    commands_.Add({"play.stop", "Stop", "Ends the game in the editor; the level is as it was (play.keep takes values over first).", CommandKind::File, {}, "Shift+F5", [this, playing](CommandCall&, R& result) {
                       if (playing(result)) {
                           Later([this] { StopPlay(); });
                       }
                   }});
    commands_.Add({"play.pause", "Pause", "Stops the game's time, or lets it go on.", CommandKind::View, {Argument("on", "bool", "1 pauses, 0 goes on", false, "the other of the two")}, "F6",
                   [this, playing](CommandCall& call, R& result) {
                       if (!playing(result)) {
                           return;
                       }
                       if (headless_) {
                           result.Fail("without a window time passes by play.step only", {"play.step"});
                           return;
                       }
                       paused_ = call.GetBool("on", !paused_);
                       play_time_ = std::chrono::steady_clock::now();
                       result.message = paused_ ? "paused" : "playing";
                   }});
    commands_.Add({"play.step", "Step", "Runs a number of ticks of the paused game, as fast as they go.", CommandKind::View, {Argument("ticks", "integer", "how many", false, "1")}, "F7",
                   [this, playing, fill](CommandCall& call, R& result) {
                       if (!playing(result)) {
                           return;
                       }
                       const int ticks = static_cast<int>(call.GetNumber("ticks", 1));
                       if (ticks < 1 || ticks > 1000000) {
                           result.Fail("1 to 1000000 ticks");
                           result.error.argument = "ticks";
                           return;
                       }
                       paused_ = true;
                       if (renderer_.IsInFrame()) {
                           Later([this, ticks] { StepPlay(ticks); });
                           return;
                       }
                       StepPlay(ticks);
                       fill(result);
                   }});
    commands_.Add({"play.status", "Game's state", "Whether a game runs in the editor, at which tick, and the hash of its state.", CommandKind::Query, {}, "", [fill](CommandCall&, R& result) { fill(result); }});
    commands_.Add({"play.actions", "Game's actions", "The actions the game reads (play.input holds one), with their values at the last tick.", CommandKind::Query, {}, "", [this, playing](CommandCall&, R& result) {
                       if (!playing(result)) {
                           return;
                       }
                       JsonWriter json;
                       json.BeginArray();
                       const Input& input = session_->GetInput();
                       for (int i = 0; i < input.GetActionCount(); ++i) {
                           json.BeginObject().Key("name").Text(input.GetActionName({i})).Key("value").Number(static_cast<double>(input.GetValue({i}))).EndObject();
                           result.message += (result.message.empty() ? "" : "\n") + std::string(input.GetActionName({i}));
                       }
                       result.data = json.EndArray().GetText();
                   }});
    commands_.Add({"play.input", "Give input", "Holds an action of the game at a value from the next tick on, until it is given another (0 lets it go) or all are let go.", CommandKind::View,
                   {Argument("action", "text", "the action's name; left out: lets all go", false, "none"), Argument("value", "number", "1 for a button that is down", false, "1")}, "",
                   [this, playing](CommandCall& call, R& result) {
                       if (!playing(result)) {
                           return;
                       }
                       Input& input = session_->GetInput();
                       if (!call.Has("action")) {
                           input.ReleaseActions();
                           return;
                       }
                       std::vector<std::string> names;
                       for (int i = 0; i < input.GetActionCount(); ++i) {
                           names.push_back(input.GetActionName({i}));
                           if (names.back() == call.Get("action")) {
                               input.HoldAction({i}, static_cast<float>(call.GetNumber("value", 1.0)));
                               return;
                           }
                       }
                       result.Fail("the game has no action \"" + call.Get("action") + "\"", names);
                       result.error.argument = "action";
                   }});
    commands_.Add({"play.state", "Dump the game's state", "The whole state of the game as JSON, into a file.", CommandKind::Query, {Argument("path", "path", "the file", true)}, "",
                   [this, playing](CommandCall& call, R& result) {
                       if (!playing(result)) {
                           return;
                       }
                       if (!SaveWorldStateToJson(session_->GetWorld(), call.Get("path").c_str())) {
                           result.Fail("cannot write " + call.Get("path"));
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "saved " + call.Get("path");
                   }});
    commands_.Add({"play.picture", "Picture of the game", "Draws the game as its camera sees it, or from elsewhere, into a PNG file. No time passes.", CommandKind::File,
                   {Argument("path", "path", "the PNG file", true), Argument("width", "integer", "pixels", false, "1280"), Argument("height", "integer", "pixels", false, "720"),
                    Argument("frames", "integer", "frames drawn first, so that the exposure settles", false, "8"), Argument("position", "position", "seen from here", false, "the game's camera"),
                    Argument("turn", "number", "degrees, with position; 0 looks along -z", false, "0"), Argument("tilt", "number", "degrees up, with position", false, "0")},
                   "", [this, playing](CommandCall& call, R& result) {
                       if (!playing(result)) {
                           return;
                       }
                       if (renderer_.IsInFrame()) {
                           result.Fail("a frame is being drawn: from the window's own list there is window.picture");
                           return;
                       }
                       Camera camera = session_->GetCamera();
                       if (call.Has("position")) {
                           std::istringstream stream(call.Get("position"));
                           stream >> camera.position.x >> camera.position.y >> camera.position.z;
                           const double turn = glm::radians(call.GetNumber("turn", 0.0));
                           const double tilt = glm::radians(call.GetNumber("tilt", 0.0));
                           camera.target = camera.position + glm::dvec3(-std::sin(turn) * std::cos(tilt), std::sin(tilt), -std::cos(turn) * std::cos(tilt));
                           camera.up = {0.0f, 1.0f, 0.0f};
                       }
                       const int width = std::clamp(static_cast<int>(call.GetNumber("width", 1280)), 16, 8192);
                       const int height = std::clamp(static_cast<int>(call.GetNumber("height", 720)), 16, 8192);
                       if (picture_target_.id == 0) {
                           picture_target_ = renderer_.CreateRenderTarget(width, height);
                       }
                       renderer_.ResizeRenderTarget(picture_target_, width, height);
                       const int frames = std::clamp(static_cast<int>(call.GetNumber("frames", 8)), 1, 1000);
                       for (int i = 0; i < frames; ++i) {
                           session_->Draw(picture_target_, &camera, 1.0 / 60.0);
                       }
                       Image picture;
                       renderer_.CaptureRenderTarget(picture_target_, picture);
                       if (!SaveImageToPng(call.Get("path").c_str(), picture)) {
                           result.Fail("cannot write " + call.Get("path"));
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "saved " + call.Get("path");
                   }});
    commands_.Add({"play.camera", "Game's or own view", "Whether the scene window shows the game by its own camera or by the editor's, which flies on.", CommandKind::View,
                   {Argument("own", "bool", "1: the editor's camera", false, "the other of the two")}, "F8", [this](CommandCall& call, R&) {
                       play_own_camera_ = call.GetBool("own", !play_own_camera_);
                       ReleasePlay();
                   }});
    commands_.Add({"play.list", "Entities of the game", "Every entity of the running game with its place and components.", CommandKind::Query, {}, "", [this, playing](CommandCall&, R& result) {
                       if (!playing(result)) {
                           return;
                       }
                       Scene& scene = session_->GetScene();
                       JsonWriter json;
                       json.BeginArray();
                       for (const flecs::entity entity : scene.ListEntities(true)) {
                           const std::string path = scene.GetEntityPath(entity);
                           json.BeginObject().Key("path").Text(path).Key("in_level").Bool(static_cast<bool>(document_.FindEntity(path)));
                           const WorldTransform& place = entity.get<WorldTransform>();
                           json.Key("world_position").BeginArray().Number(place.position.x).Number(place.position.y).Number(place.position.z).EndArray();
                           json.Key("components").BeginArray();
                           for (const flecs::entity_t component : scene.GetComponents()) {
                               if (entity.has(component)) {
                                   json.Text(ecs_get_name(scene.GetWorld().c_ptr(), component));
                               }
                           }
                           json.EndArray().EndObject();
                           result.message += (result.message.empty() ? "" : "\n") + path;
                       }
                       result.data = json.EndArray().GetText();
                   }});
    commands_.Add({"play.get", "Entity of the game", "Every value of an entity of the running game.", CommandKind::Query, {Argument("entity", "text", "its path in the game", true)}, "",
                   [this, find](CommandCall& call, R& result) {
                       flecs::entity entity;
                       if (!find(call, result, entity)) {
                           return;
                       }
                       Scene& scene = session_->GetScene();
                       JsonWriter json;
                       json.BeginObject();
                       for (const flecs::entity_t component : scene.GetComponents()) {
                           if (!entity.has(component)) {
                               continue;
                           }
                           for (const std::string& line : scene.GetComponentLines(entity, component, false)) {
                               const size_t space = line.find(' ');
                               json.Key(line.substr(0, space)).Text(space == std::string::npos ? "" : line.substr(space + 1));
                               result.message += (result.message.empty() ? "" : "\n") + line;
                           }
                       }
                       result.data = json.EndObject().GetText();
                   }});
    commands_.Add({"play.set", "Set in the game", "Sets a value of an entity of the running game; the level stays as it is.", CommandKind::View,
                   {Argument("entity", "text", "its path in the game", true), Argument("member", "text", "Component.member", true), Argument("value", "text", "as in a level file", true)}, "",
                   [this, find](CommandCall& call, R& result) {
                       flecs::entity entity;
                       std::string error;
                       if (!find(call, result, entity)) {
                           return;
                       }
                       if (!session_->GetScene().SetMemberFromText(entity, call.Get("member"), call.Get("value"), error)) {
                           result.Fail(error);
                           result.error.argument = "value";
                           return;
                       }
                       if (call.Get("member").compare(0, 10, "Transform.") == 0 && entity.has<RigidBody>()) {
                           const Transform& place = entity.get<Transform>();
                           session_->GetScene().SetBodyPosition(entity, place.position, place.rotation);
                       }
                   }});
    commands_.Add({"play.keep", "Keep in the level", "Takes values of an entity of the running game over into the level, as one step.", CommandKind::Change,
                   {Argument("entity", "text", "its path in the game", true), Argument("member", "text", "Component.member, or a component for all of it", false, "all its components"),
                    Argument("add", "bool", "1: also an entity the level does not have (at the top)", false, "0")},
                   "", [this, find](CommandCall& call, R& result) {
                       flecs::entity entity;
                       if (!find(call, result, entity)) {
                           return;
                       }
                       Scene& scene = session_->GetScene();
                       const flecs::entity mine = document_.FindEntity(call.Get("entity"));
                       std::string error;
                       if (!mine) {
                           if (!call.GetBool("add")) {
                               result.Fail("the level has no entity \"" + call.Get("entity") + "\"", {"add=1"});
                               result.error.argument = "entity";
                               return;
                           }
                           if (document_.Paste(scene.SaveEntity(entity), error).empty()) {
                               result.Fail(error);
                           }
                           return;
                       }
                       const std::string member = call.Get("member");
                       const std::string only = member.substr(0, member.find('.'));
                       if (!member.empty() && FindComponent(scene, only) == 0) {
                           result.Fail("no component \"" + only + "\"");
                           result.error.argument = "member";
                           return;
                       }
                       int kept = 0;
                       for (const flecs::entity_t component : scene.GetComponents()) {
                           const std::string name = ecs_get_name(scene.GetWorld().c_ptr(), component);
                           if (!entity.has(component) || (!member.empty() && name != only)) {
                               continue;
                           }
                           for (const std::string& line : scene.GetComponentLines(entity, component, false)) {
                               const size_t space = line.find(' ');
                               const std::string path = line.substr(0, space);
                               if (space == std::string::npos || (member.find('.') != std::string::npos && path != member) || ValueOf(document_.GetScene(), mine, path) == line.substr(space + 1)) {
                                   continue;
                               }
                               if (!document_.SetMember(mine, path, line.substr(space + 1), error)) {
                                   result.Fail(path + ": " + error);
                                   return;
                               }
                               ++kept;
                           }
                       }
                       result.message = kept == 0 ? "nothing of it differs" : std::to_string(kept) + " values kept";
                   }});
}

// --- The window ---

void EditorApp::GameWindow() {
    ui_.SmallButton("play.toggle", {}, session_ != nullptr ? "stop" : builder_.IsRunning() ? "building..." : "play");
    ImGui::SameLine();
    if (session_ == nullptr) {
        ImGui::TextDisabled("F5: play here. Values of the running game are shown here and can be kept.");
        return;
    }
    ui_.SmallButton("play.pause", {}, paused_ ? "go on" : "pause");
    ImGui::SameLine();
    ui_.SmallButton("play.step");
    ImGui::SameLine();
    ui_.SmallButton("play.camera", {}, play_own_camera_ ? "game's camera" : "own camera");
    ImGui::SameLine();
    ImGui::Text("tick %lld", static_cast<long long>(session_->GetTickCount()));
    Scene& scene = session_->GetScene();
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##filter", "find", play_filter_, sizeof(play_filter_));
    flecs::entity chosen;
    if (ImGui::BeginChild("entities", ImVec2(0.0f, ImGui::GetContentRegionAvail().y * 0.35f), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY)) {
        for (const flecs::entity entity : scene.ListEntities(true)) {
            const std::string path = scene.GetEntityPath(entity);
            if (play_filter_[0] != '\0' && path.find(play_filter_) == std::string::npos) {
                continue;
            }
            if (ImGui::Selectable(path.c_str(), path == play_selected_)) {  // view: which entity of the game is shown
                play_selected_ = path;
            }
            if (path == play_selected_) {
                chosen = entity;
            }
        }
    }
    ImGui::EndChild();
    if (!chosen) {
        return;
    }
    const std::string path = play_selected_;
    ui_.SmallButton("play.keep", {{"entity", path}, {"add", "1"}}, "keep all");
    for (const flecs::entity_t component : scene.GetComponents()) {
        if (!chosen.has(component)) {
            continue;
        }
        ImGui::SeparatorText(ecs_get_name(scene.GetWorld().c_ptr(), component));
        for (const std::string& line : scene.GetComponentLines(chosen, component, false)) {
            const size_t space = line.find(' ');
            if (space == std::string::npos) {
                continue;
            }
            const std::string member = line.substr(0, space);
            const std::string value = line.substr(space + 1);
            char buffer[256];
            std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
            ImGui::PushID(member.c_str());
            ui_.SmallButton("play.keep", {{"entity", path}, {"member", member}}, "keep");
            ImGui::SameLine();
            if (ImGui::InputText(member.substr(member.find('.') + 1).c_str(), buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
                ui_.Run("play.set", {{"entity", path}, {"member", member}, {"value", buffer}});
            }
            ImGui::PopID();
        }
    }
}

} // namespace poligon
