#include "poligon/scene/application.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>

#include "poligon/assets/assets.h"
#include "poligon/assets/material_asset.h"
#include "poligon/audio/audio.h"
#include "poligon/core/crash_handler.h"
#include "poligon/core/input.h"
#include "poligon/core/platform.h"
#include "poligon/core/version.h"
#include "poligon/debug/debug_ui.h"
#include "poligon/ecs/state_dump.h"
#include "poligon/physics/physics.h"
#include "poligon/render/graphics_quality.h"
#include "poligon/render/renderer.h"
#include "poligon/scene/project.h"
#include "poligon/scene/scene_level.h"
#include "poligon/world/level_land.h"

namespace poligon {

// Everything RunApplication makes, in the order it is made (and destroyed in reverse): the
// scene goes before the world, the world before the modules its systems use.
struct Application::Context {
    ApplicationConfig config;
    CommandLineOptions options;
    std::string program_folder;
    std::optional<Renderer> renderer;
    Input input;
    std::optional<PhysicsWorld> physics;
    std::optional<AudioSystem> audio;
    AssetLibrary assets;
    std::optional<flecs::world> world;
    std::optional<Scene> scene;
    RenderSettings settings;
    std::string settings_path;
    Level level;
    std::string level_path;
    StateHashLog hash_log;
    GameLoop* loop = nullptr;
    // Things put by hand in the level (Level::objects): static, not entities.
    struct PlacedObject {
        const LoadedModel* model = nullptr;
        Transform transform;
        std::uint32_t body = 0;
    };
    std::vector<PlacedObject> objects;
    std::string land_folder;
    std::unique_ptr<LevelLand> land;
    // Seconds of game time, for the wind.
    double time_seconds = 0.0;
    FreeCamera free_camera;
    bool free_camera_on = false;
    bool show_windows = true;
};

namespace {

std::string Resolve(const std::string& folder, const std::string& path) {
    if (path.empty()) {
        return path;
    }
    const std::filesystem::path given(path);
    return given.is_absolute() ? path : (std::filesystem::path(folder) / given).lexically_normal().string();
}

void RemovePlacedObjects(Application::Context& context) {
    for (const Application::Context::PlacedObject& object : context.objects) {
        if (object.body != 0 && context.physics) {
            context.physics->RemoveBody(BodyHandle{object.body});
        }
    }
    context.objects.clear();
}

// The ground under a thing put by hand: the lowest place under its footprint's middle and
// corners, so that none of them hangs in the air; 0 without a land.
double FindObjectHeight(const Application::Context& context, const LevelObject& object, const LoadedModel* model) {
    if (!context.land) {
        return 0.0;
    }
    return FindFootprintHeight(*context.land, object, model != nullptr ? model->model.bounds_min : glm::vec3(0.0f),
                               model != nullptr ? model->model.bounds_max : glm::vec3(0.0f));
}

// The level's land, when it names one.
bool OpenLand(Application::Context& context, std::string& error) {
    if (context.level.world.empty()) {
        return true;
    }
    LevelLandServices services;
    services.renderer = &*context.renderer;
    services.assets = &context.assets;
    services.physics = context.physics ? &*context.physics : nullptr;
    LevelLandSettings settings;
    settings.folder = context.land_folder;
    settings.synchronous = context.options.headless;
    context.land = std::make_unique<LevelLand>();
    if (!context.land->Open(services, context.level, settings, error)) {
        context.land.reset();
        return false;
    }
    for (const std::string& warning : context.land->GetWarnings()) {
        std::fprintf(stderr, "%s: %s\n", context.config.name.c_str(), warning.c_str());
    }
    return true;
}

// Loads the level's objects (models by name) and gives each a static body of its triangles.
void PlaceObjects(Application::Context& context) {
    RemovePlacedObjects(context);
    std::vector<std::string> names;
    for (const LevelObject& object : context.level.objects) {
        names.push_back(object.asset);
    }
    if (!names.empty()) {
        context.assets.RequestModels(names);
        if (!context.assets.FinishLoading(*context.renderer)) {
            for (const std::string& error : context.assets.GetLoadErrors()) {
                std::fprintf(stderr, "%s: %s\n", context.config.name.c_str(), error.c_str());
            }
        }
    }
    for (const LevelObject& object : context.level.objects) {
        Application::Context::PlacedObject placed;
        placed.model = context.assets.FindModel(object.asset);
        placed.transform = Transform(glm::dvec3(object.position.x, FindObjectHeight(context, object, placed.model), object.position.y),
                                     glm::angleAxis(glm::radians(object.turn_degrees), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(object.scale));
        if (placed.model != nullptr && context.physics) {
            std::vector<glm::vec3> points;
            std::vector<std::uint32_t> indices;
            for (const ModelInstance& instance : placed.model->model.instances) {
                const ModelMesh& mesh = placed.model->model.meshes[static_cast<size_t>(instance.mesh_index)];
                const std::uint32_t first = static_cast<std::uint32_t>(points.size());
                for (const MeshVertex& vertex : mesh.vertices) {
                    points.push_back(placed.transform.scale * glm::vec3(instance.transform * glm::vec4(vertex.position, 1.0f)));
                }
                for (const std::uint32_t index : mesh.indices) {
                    indices.push_back(first + index);
                }
            }
            if (!indices.empty()) {
                BodySettings settings;
                settings.position = placed.transform.position;
                settings.rotation = placed.transform.rotation;
                placed.body = context.physics
                                  ->AddMesh(points.data(), static_cast<int>(points.size()), indices.data(), static_cast<int>(indices.size()),
                                            settings)
                                  .id;
            }
        }
        context.objects.push_back(placed);
    }
}

bool LoadLevelInto(Application::Context& context, const std::string& path, std::string& error) {
    // Away with the old level's entities (deleting them also removes their bodies and players).
    std::vector<flecs::entity> old;
    context.world->each([&old](flecs::entity entity, const SceneEntity&) {
        if (!entity.parent() || !entity.parent().has<SceneEntity>()) {
            old.push_back(entity);
        }
    });
    for (flecs::entity entity : old) {
        entity.destruct();
    }
    RemovePlacedObjects(context);
    context.land.reset();
    context.level = Level();
    std::vector<std::string> words = context.config.level_words;
    words.insert(words.end(), GetLevelLandWords().begin(), GetLevelLandWords().end());
    if (!LoadSceneLevel(path.c_str(), *context.scene, context.level, error, words)) {
        return false;
    }
    context.level_path = path;
    if (!context.level.render_settings.empty()) {
        const std::string settings_path =
            (std::filesystem::path(path).parent_path() / context.level.render_settings).lexically_normal().string();
        if (context.options.render_settings_path.empty()) {
            RenderSettings settings = context.settings;
            if (!LoadRenderSettings(settings_path.c_str(), settings, error)) {
                return false;
            }
            const GraphicsQuality quality = context.settings.quality;
            context.settings = settings;
            if (!context.options.quality.empty()) {
                context.settings.quality = quality;
            }
            context.settings_path = settings_path;
        }
    }
    if (!OpenLand(context, error)) {
        error = path + ": " + error;
        return false;
    }
    PlaceObjects(context);
    return true;
}

class LoopGame : public Game {
public:
    LoopGame(Application& application, Application::Context& context) : application_(application), context_(context) {}

    void Start(GameLoop& loop) override { context_.loop = &loop; }

    void BeginFrame(GameLoop& loop) override {
        if (!ProcessPlatformEvents()) {
            loop.RequestQuit();
        }
    }

    void FixedUpdate(GameLoop& /*loop*/, const TickInfo& tick) override {
        application_.OnTick(tick);
        context_.time_seconds += tick.delta_seconds;
        RequireLand();
        context_.world->progress(static_cast<float>(tick.delta_seconds));
        context_.hash_log.AfterTick(*context_.world, tick.tick_index + 1);
    }

    void Render(GameLoop& /*loop*/, const FrameInfo& frame) override {
        Renderer& renderer = *context_.renderer;
        Camera camera;
        if (!context_.scene->GetCamera(camera) && context_.land) {
            const LevelStart start = context_.land->GetStart();
            const double turn = glm::radians(static_cast<double>(start.turn_degrees));
            camera.position = start.position + glm::dvec3(0.0, static_cast<double>(kLandViewpointEyeHeight), 0.0);
            camera.target = camera.position + glm::dvec3(-std::sin(turn), 0.0, -std::cos(turn));
            camera.far_plane = 12000.0f;
        }
        application_.OnCamera(camera);
        if (renderer.IsDebugUiActive()) {
            if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
                context_.show_windows = !context_.show_windows;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F, false) && !ImGui::GetIO().WantTextInput) {
                context_.free_camera_on = !context_.free_camera_on;
                if (context_.free_camera_on) {
                    context_.free_camera.SetFromCamera(camera);
                }
            }
            if (context_.free_camera_on) {
                FlyFreeCamera(renderer, context_.free_camera);
            }
        }
        if (context_.free_camera_on) {
            camera = context_.free_camera.ToCamera(camera);
        }
        Environment environment = context_.settings.environment;
        PostSettings post = context_.settings.post;
        ApplyGraphicsQuality(context_.settings.quality, environment, post);
        environment.frame_seconds = static_cast<float>(frame.delta_seconds);
        // Game time, so that a replay moves the plants and the water as the recording did.
        environment.wind_time = static_cast<float>(context_.time_seconds);
        if (context_.land) {
            context_.land->Update(camera.position, context_.settings.quality);
        }
        renderer.SetPostSettings(post);
        context_.scene->LoadMaterials();
        renderer.BeginFrame(camera, context_.settings.sun, environment);
        if (context_.land) {
            context_.land->Draw(camera);
        }
        context_.scene->Draw(renderer);
        for (const Application::Context::PlacedObject& object : context_.objects) {
            if (object.model != nullptr) {
                DrawModel(renderer, object.model->render, object.transform);
            }
        }
        application_.OnDraw();
        if (renderer.IsDebugUiActive() && context_.show_windows) {
            ShowRenderSettingsWindow(renderer, context_.settings, context_.settings_path.c_str());
            ShowFrameStatsWindow(renderer);
            ShowWorldWindow(renderer, *context_.world);
            application_.OnDebugWindows();
        }
        renderer.EndFrame();
    }

private:
    // The land's bodies around everything that moves by physics, before the tick: by the game's
    // state alone, never by what has been loaded for drawing.
    void RequireLand() {
        if (!context_.land || !context_.physics) {
            return;
        }
        std::vector<glm::dvec3> moving;
        // A child's place is its WorldTransform (of the last tick); a root's own Transform is right
        // even before its first tick.
        const auto add = [&moving](flecs::entity entity, const Transform& place) {
            const WorldTransform* world = entity.parent() ? entity.try_get<WorldTransform>() : nullptr;
            moving.push_back(world != nullptr ? world->position : place.position);
        };
        context_.world->each([&add](flecs::entity entity, const RigidBody& body, const Transform& place) {
            if (body.kind == RigidBodyKind::Dynamic) {
                add(entity, place);
            }
        });
        context_.world->each([&add](flecs::entity entity, const CharacterController&, const Transform& place) { add(entity, place); });
        context_.land->RequirePatches(moving);
    }

    Application& application_;
    Application::Context& context_;
};

} // namespace

Application::Application() = default;
Application::~Application() = default;

flecs::world& Application::GetWorld() {
    return *context_->world;
}
Scene& Application::GetScene() {
    return *context_->scene;
}
Renderer& Application::GetRenderer() {
    return *context_->renderer;
}
Input& Application::GetInput() {
    return context_->input;
}
PhysicsWorld& Application::GetPhysics() {
    return *context_->physics;
}
AudioSystem& Application::GetAudio() {
    return *context_->audio;
}
AssetLibrary& Application::GetAssets() {
    return context_->assets;
}
RenderSettings& Application::GetRenderSettings() {
    return context_->settings;
}
const CommandLineOptions& Application::GetOptions() const {
    return context_->options;
}
const ApplicationConfig& Application::GetConfig() const {
    return context_->config;
}
Level& Application::GetLevel() {
    return context_->level;
}
const std::string& Application::GetLevelPath() const {
    return context_->level_path;
}
LevelLand* Application::GetLand() {
    return context_->land.get();
}
const std::string& Application::GetProgramFolder() const {
    return context_->program_folder;
}
bool Application::IsHeadless() const {
    return context_->options.headless;
}
void Application::Quit() {
    if (context_->loop != nullptr) {
        context_->loop->RequestQuit();
    }
}

bool Application::LoadLevel(const std::string& path, std::string& error) {
    return LoadLevelInto(*context_, Resolve(context_->program_folder, path), error);
}

namespace {

// What the project says for everything the config leaves empty.
bool UseProject(ApplicationConfig& config, const std::string& program_folder, const std::string& given, std::string& error) {
    const std::string path = given.empty() ? FindProject(program_folder, config.project) : given;
    if (path.empty()) {
        error = "no " + config.project + " in " + program_folder + " or the folders above it";
        return false;
    }
    Project project;
    if (!LoadProject(path, project, error)) {
        return false;
    }
    std::error_code ec;
    if (config.asset_paths.empty()) {
        const std::string cooked = project.GetPath(project.cooked);
        for (const std::string& assets : {cooked, cooked + ".pak"}) {
            if (!assets.empty() && std::filesystem::exists(assets, ec)) {
                config.asset_paths.push_back(assets);
            }
        }
    }
    const auto fill = [&project](std::string& value, const std::string& relative) {
        if (value.empty()) {
            value = project.GetPath(relative);
        }
    };
    fill(config.level, project.start_level);
    fill(config.prefab_folder, project.prefabs);
    fill(config.material_folder, project.materials);
    fill(config.land_folder, project.land);
    return true;
}

} // namespace

int RunApplication(Application& application, const ApplicationConfig& given_config, int argc, char** argv) {
    InstallCrashHandler();
    ApplicationConfig config = given_config;
    Application::Context context;
    const char* name = config.name.c_str();
    std::error_code path_error;
    context.program_folder = std::filesystem::absolute(argv[0], path_error).parent_path().string();

    std::vector<CommandLineOption> options = config.options;
    options.push_back({"level", true});
    options.push_back({"assets", true});
    options.push_back({"land", true});
    options.push_back({"project", true});
    std::string error;
    if (ParseCommandLine(argc, argv, context.options, error, options) && !context.options.positional.empty()) {
        error = "unexpected argument \"" + context.options.positional[0] + "\"";
    }
    if (!error.empty()) {
        std::fprintf(stderr,
                     "%s: %s\n"
                     "usage: %s [--headless --ticks N] [--project PATH] [--level PATH] [--assets PATH;PATH] [--land PATH] [--backend d3d12|vulkan]\n"
                     "       [--gpu-validation] [--record PATH] [--replay PATH] [--dump-frame PATH.png] [--dump-state PATH.json]\n"
                     "       [--hash-log PATH] [--hash-interval N] [--render-settings PATH] [--quality low|medium|high|ultra]\n"
                     "       [--resolution WxH]\n",
                     name, error.c_str(), name);
        return 2;
    }
    const CommandLineOptions& given = context.options;
    const auto project_option = given.extra.find("project");
    if (!config.project.empty() || project_option != given.extra.end()) {
        const std::string path =
            project_option != given.extra.end() ? std::filesystem::absolute(project_option->second, path_error).string() : std::string();
        if (!UseProject(config, context.program_folder, path, error)) {
            std::fprintf(stderr, "%s: %s\n", name, error.c_str());
            return 2;
        }
    }
    context.config = config;
    application.context_ = &context;

    // Input first: a replay needs the game's actions.
    application.OnSetUpInput(context.input);
    GameLoopConfig loop_config;
    loop_config.headless = given.headless;
    loop_config.ticks_per_second = config.ticks_per_second;
    loop_config.max_ticks = given.ticks;
    loop_config.render_every_iteration = !given.headless;
    if (!given.replay_path.empty()) {
        if (!context.input.StartReplay(given.replay_path.c_str(), config.ticks_per_second, error)) {
            std::fprintf(stderr, "%s: %s\n", name, error.c_str());
            return 2;
        }
        if (loop_config.max_ticks == 0) {
            loop_config.max_ticks = context.input.GetReplayTickCount();
        }
    } else if (!given.headless) {
        context.input.UseLiveDevices();
    }
    if (!given.record_path.empty() && !context.input.StartRecording(given.record_path.c_str(), config.ticks_per_second, error)) {
        std::fprintf(stderr, "%s: %s\n", name, error.c_str());
        return 2;
    }
    loop_config.input = &context.input;
    if (given.headless && loop_config.max_ticks == 0) {
        std::fprintf(stderr, "%s: --headless needs --ticks N or --replay PATH, because there is no window to close\n", name);
        return 2;
    }

    // The look: the config's, a file given on the command line, the preset.
    context.settings = config.render_settings;
    if (!given.render_settings_path.empty()) {
        context.settings_path = given.render_settings_path;
        if (!LoadRenderSettings(given.render_settings_path.c_str(), context.settings, error)) {
            std::fprintf(stderr, "%s: %s\n", name, error.c_str());
            return 2;
        }
    } else {
        context.settings_path = (std::filesystem::path(context.program_folder) / (config.name + "_render_settings.txt")).string();
    }
    if (!given.quality.empty()) {
        GraphicsPreset preset = GraphicsPreset::Medium;
        ParseGraphicsPreset(given.quality.c_str(), preset);
        context.settings.quality = GetGraphicsPreset(preset);
    }

    RendererConfig renderer_config;
    renderer_config.headless = given.headless;
    renderer_config.backend = given.backend;
    renderer_config.enable_validation = given.gpu_validation;
    renderer_config.window_title = context.config.name.c_str();
    renderer_config.clear_color = config.clear_color;
    if (given.width > 0) {
        renderer_config.width = given.width;
        renderer_config.height = given.height;
    }
    renderer_config.post = context.settings.post;
    renderer_config.debug_ui = true;
    ApplyGraphicsQuality(context.settings.quality, renderer_config);
    context.renderer.emplace(renderer_config);

    if (config.physics) {
        context.physics.emplace();
    }
    if (config.audio) {
        AudioConfig audio_config;
        audio_config.use_device = !given.headless;
        context.audio.emplace(audio_config);
    }
    std::vector<std::string> asset_paths = config.asset_paths;
    const auto assets_option = given.extra.find("assets");
    if (assets_option != given.extra.end()) {
        asset_paths.clear();
        std::string list = assets_option->second;
        for (size_t start = 0; start <= list.size();) {
            const size_t end = std::min(list.find(';', start), list.size());
            if (end > start) {
                // Given on the command line: from the current folder.
                asset_paths.push_back(std::filesystem::absolute(list.substr(start, end - start), path_error).string());
            }
            start = end + 1;
        }
    }
    for (std::string& path : asset_paths) {
        path = Resolve(context.program_folder, path);
    }
    if (!asset_paths.empty() && !context.assets.Open(asset_paths, error)) {
        std::fprintf(stderr, "%s: %s\n", name, error.c_str());
        return 2;
    }

    context.land_folder = Resolve(context.program_folder, config.land_folder);
    const auto land_option = given.extra.find("land");
    if (land_option != given.extra.end()) {
        context.land_folder = std::filesystem::absolute(land_option->second, path_error).string();
    }
    context.world.emplace();
    RegisterEngineTypes(*context.world);
    SceneServices services;
    services.renderer = &*context.renderer;
    services.assets = asset_paths.empty() ? nullptr : &context.assets;
    services.physics = context.physics ? &*context.physics : nullptr;
    services.audio = context.audio ? &*context.audio : nullptr;
    context.scene.emplace(*context.world, services);
    if (!config.prefab_folder.empty()) {
        context.scene->SetPrefabSource(MakePrefabFolderSource(Resolve(context.program_folder, config.prefab_folder)));
    }
    if (!config.material_folder.empty()) {
        context.scene->SetMaterialSource(MakeMaterialFolderSource(Resolve(context.program_folder, config.material_folder)));
    }
    application.OnCreateWorld();

    std::string level = config.level;
    const auto level_option = given.extra.find("level");
    if (level_option != given.extra.end()) {
        level = std::filesystem::absolute(level_option->second, path_error).string();
    }
    if (!level.empty() && !LoadLevelInto(context, Resolve(context.program_folder, level), error)) {
        std::fprintf(stderr, "%s: %s\n", name, error.c_str());
        return 2;
    }

    if (!given.hash_log_path.empty() && !context.hash_log.Open(given.hash_log_path.c_str(), given.hash_interval)) {
        std::fprintf(stderr, "%s: cannot create %s\n", name, given.hash_log_path.c_str());
        return 2;
    }

    application.OnStart();
    GameLoopResult result{};
    {
        LoopGame game(application, context);
        GameLoop loop(loop_config);
        result = loop.Run(game);
        context.loop = nullptr;
    }
    application.OnShutdown();

    int exit_code = 0;
    if (!context.hash_log.Close(*context.world, result.tick_count)) {
        std::fprintf(stderr, "%s: cannot write %s\n", name, given.hash_log_path.c_str());
        exit_code = 1;
    }
    std::printf("%s on Poligon %s, backend %s\n", name, GetEngineVersionString(), context.renderer->GetBackendName());
    if (given.headless) {
        std::printf("ticks=%lld frames=%lld\n", static_cast<long long>(result.tick_count), static_cast<long long>(result.frame_count));
    } else {
        std::printf("ticks=%lld\n", static_cast<long long>(result.tick_count));
    }
    std::printf("state_hash=%016llx\n", static_cast<unsigned long long>(HashWorldState(*context.world)));
    if (!given.record_path.empty()) {
        if (context.input.FinishRecording()) {
            std::printf("input recorded to %s\n", given.record_path.c_str());
        } else {
            std::fprintf(stderr, "%s: cannot write %s\n", name, given.record_path.c_str());
            exit_code = 1;
        }
    }
    if (!given.dump_state_path.empty()) {
        if (SaveWorldStateToJson(*context.world, given.dump_state_path.c_str())) {
            std::printf("state saved to %s\n", given.dump_state_path.c_str());
        } else {
            std::fprintf(stderr, "%s: cannot write %s\n", name, given.dump_state_path.c_str());
            exit_code = 1;
        }
    }
    if (!given.dump_frame_path.empty()) {
        if (result.frame_count > 0 && context.renderer->SaveFrameToPng(given.dump_frame_path.c_str())) {
            std::printf("frame saved to %s\n", given.dump_frame_path.c_str());
        } else {
            std::fprintf(stderr, "%s: cannot write %s\n", name, given.dump_frame_path.c_str());
            exit_code = 1;
        }
    }
    RemovePlacedObjects(context);
    context.land.reset();
    context.scene.reset();
    context.world.reset();
    application.context_ = nullptr;
    return exit_code;
}

} // namespace poligon
