// What a new game project is made of (poligon/editor/project_template.h). @NAME@ is the project's name.
#include "poligon/editor/project_template.h"

#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

#include "poligon/editor/engine_versions.h"
#include "poligon/scene/project.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;

const char* const kCMakeLists = R"(# @NAME@: a game on Poligon. Configured with CMAKE_PREFIX_PATH = the folder of Poligon that @NAME@.poligon
# names (its line "engine", or "engine_folder"), which CMakeUserPresets.json holds; see README.md.
cmake_minimum_required(VERSION 3.28)
project(@NAME@ LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
# Where @NAME@.poligon expects the programs.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

find_package(poligon CONFIG REQUIRED)
add_compile_options(/utf-8 /W4 /permissive-)

# Every script in src/scripts is built; src/scripts.cpp calls them.
file(GLOB scripts CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/scripts/*.cpp)
# @NAME@.exe, the game; and @NAME@_module.dll, the same code for the editor.
poligon_add_game(@NAME@
  MAIN src/main.cpp
  SOURCES src/game.cpp src/scripts.cpp ${scripts}
  INCLUDE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# Every level played without a window, and every recording in tests/recordings replayed, each to the state
# saved in tests/expected; "cmake --build build --target @NAME@_update_expected" saves what they come to now,
# when a change of it is meant. "poligon upgrade" runs them.
enable_testing()
poligon_add_game_tests(@NAME@)
)";

// Input for a test: walks forward and jumps (docs/en/input.md of Poligon, Recording format).
const char* const kRecording = R"(poligon-input 1
ticks_per_second 60
action forward
action jump
tick 10 forward=1
tick 60 jump=1
tick 62 jump=0
tick 150 forward=0
end 180
)";

const char* const kScriptsHeader = R"(#pragma once

#include "poligon/scene/scene.h"

// Every script of the game (src/scripts): its components, for the editor and the game, and its
// systems, for the game. Systems run in the order they are created in.
void RegisterScripts(poligon::Scene& scene);
void CreateScriptSystems(poligon::Scene& scene);
)";

const char* const kScripts = R"(#include "scripts.h"

#include "scripts/spinner.h"
// New scripts' headers are added above this line.

void RegisterScripts(poligon::Scene& scene) {
    RegisterSpinner(scene);
    // New scripts' components are added above this line.
}

void CreateScriptSystems(poligon::Scene& scene) {
    CreateSpinnerSystems(scene);
    // New scripts' systems are added above this line.
}
)";

const char* const kSpinnerHeader = R"(#pragma once

#include "poligon/scene/scene.h"

// Turns the entity about the vertical.
struct Spinner {
    float degrees_per_second = 45.0f;
};

void RegisterSpinner(poligon::Scene& scene);
void CreateSpinnerSystems(poligon::Scene& scene);
)";

const char* const kSpinner = R"(#include "scripts/spinner.h"

void RegisterSpinner(poligon::Scene& scene) {
    // Every member, or levels and the state dump do not have it.
    scene.GetWorld().component<Spinner>("Spinner").member("degrees_per_second", &Spinner::degrees_per_second);
    scene.RegisterComponent<Spinner>();
    scene.Describe("Spinner", "Turns the entity about the vertical.");
    scene.Describe("Spinner.degrees_per_second", "How fast; negative the other way.", -3600.0, 3600.0);
}

void CreateSpinnerSystems(poligon::Scene& scene) {
    scene.GetWorld()
        .system<poligon::Transform, const Spinner>("Spinner")
        .kind(flecs::OnUpdate)
        .each([](flecs::iter& it, size_t, poligon::Transform& transform, const Spinner& spinner) {
            const float turn = glm::radians(spinner.degrees_per_second) * it.delta_time();
            transform.rotation = glm::normalize(glm::angleAxis(turn, glm::vec3(0.0f, 1.0f, 0.0f)) * transform.rotation);
        });
}
)";

const char* const kGame = R"(// @NAME@: the game. Everything it needs to find is in @NAME@.poligon.
#include "poligon/core/input.h"
#include "poligon/scene/game_module.h"

#include "scripts.h"

namespace {

class Game : public poligon::Application {
public:
    void OnSetUpInput(poligon::Input& input) override {
        forward_ = input.AddAction("forward");
        right_ = input.AddAction("right");
        jump_ = input.AddAction("jump");
        input.BindKey(forward_, poligon::Key::W, 1.0f);
        input.BindKey(forward_, poligon::Key::S, -1.0f);
        input.BindKey(right_, poligon::Key::D, 1.0f);
        input.BindKey(right_, poligon::Key::A, -1.0f);
        input.BindKey(jump_, poligon::Key::Space);
        input.BindGamepadAxis(forward_, poligon::GamepadAxis::LeftY, -1.0f);  // y is down
        input.BindGamepadAxis(right_, poligon::GamepadAxis::LeftX, 1.0f);
        input.BindGamepadButton(jump_, poligon::GamepadButton::South);
    }

    void OnCreateWorld() override {
        RegisterScripts(GetScene());
        CreateScriptSystems(GetScene());
    }

    // The level's entity named "player" walks by the keys.
    void OnTick(const poligon::TickInfo&) override {
        const flecs::entity player = GetScene().FindEntity("player");
        if (!player || !player.has<poligon::CharacterController>()) {
            return;
        }
        const glm::quat turn = player.get<poligon::Transform>().rotation;
        poligon::CharacterController& controller = player.ensure<poligon::CharacterController>();
        controller.walk_velocity =
            turn * glm::vec3(GetInput().GetValue(right_) * 3.0f, 0.0f, GetInput().GetValue(forward_) * -3.0f);
        controller.jump = GetInput().WasPressed(jump_);
    }

private:
    poligon::InputAction forward_;
    poligon::InputAction right_;
    poligon::InputAction jump_;
};

void Configure(poligon::ApplicationConfig& config) {
    config.name = "@NAME@";
    config.project = "@NAME@.poligon";
    config.render_settings.sun.direction = {-0.5f, -0.6f, -0.3f};
    config.render_settings.sun.color = {3.0f, 2.9f, 2.7f, 1.0f};
    config.render_settings.environment.draw_sky = true;
    config.render_settings.environment.sky_light = true;
    config.render_settings.post.auto_exposure = true;
}

poligon::Application* MakeGame() {
    return new Game();
}

void DestroyGame(poligon::Application* game) {
    delete game;
}

} // namespace

// How the engine's programs (the editor, the game's own main) reach the game.
extern "C" __declspec(dllexport) const poligon::GameModule* PoligonGetGameModule() {
    static const poligon::GameModule module = poligon::MakeGameModule(Configure, RegisterScripts, MakeGame, DestroyGame);
    return &module;
}
)";

const char* const kMain = R"(// @NAME@'s own program: the game with the engine linked into it.
#include "poligon/scene/game_module.h"

extern "C" const poligon::GameModule* PoligonGetGameModule();

int main(int argc, char** argv) {
    return poligon::RunGameModule(*PoligonGetGameModule(), argc, argv);
}
)";

const char* const kAgentNotes = R"(# @NAME@

A game on the Poligon engine. C++20, MSVC x64, CMake. The engine's documentation is in `docs/en` of its repository (start with `scene.md`, `project.md`, `editor.md`); its headers are the reference: `poligon/scene/scene.h`, `poligon/scene/application.h`.

- `src/scripts/NAME.h/.cpp`: one script each, a component (plain values, every member registered by its pointer, `.member("speed", &Mine::speed)`: by type alone, `.member<float>("speed")`, members out of the struct's order take each other's memory; another entity is a member `poligon::EntityRef`, `ref.Get(world)`; what else the entity must have is `scene.RequireComponent("Mine", "CharacterController")`) and the systems that use it. `src/scripts.cpp` calls them, in that order. `src/game.cpp`: the game's class (keys, what happens every tick).
- `levels/*.level`, `prefabs/*.prefab`: text. `assets/assets.txt`: the asset list. `@NAME@.poligon`: where everything is.
- Rules of systems (`docs/en/ecs.md`): created once at the start, each with a phase (`flecs::OnUpdate`); time only from `it.delta_time()`; state only in components; random numbers from a generator kept in a component; no static state (a reload of the code loses it).

## The editor does it all from the command line

Start it: `poligon_editor_path\editor.exe @NAME@.poligon` (or with `--headless --serve`). Then `poligon editor-command`, from another command line:

```
poligon editor-command describe                                   every command, component, member and range
poligon editor-command script.new name=BlackBear                  a new script; then change its files
poligon editor-command --json build.run                           builds; errors as data (file, line, code, text); reloads the code
poligon editor-command entity.add_prefab prefab=crate position="1 0.5 2"
poligon editor-command component.add entity=crate component=BlackBear
poligon editor-command view.picture path=shot.png                 what it looks like
poligon editor-command play.run                                   builds and starts the game
poligon editor-command level.save
```

A result says what changed; an error says what would have been right. Everything the agent does in a row is one step to undo.

## A release

```
poligon editor-command project.set setting=version value=1.0.0    also title, company, icon (project.icon makes one of a picture)
poligon editor-command release.build zip=1                        or, without the editor: poligon release @NAME@.poligon --zip
```

It goes into `release/`, and has played every level before it is called made.

## Without the editor

```
cmake --preset dev                (from a Visual Studio 2022 x64 command line)
cmake --build build
ctest --test-dir build --output-on-failure
build\bin\@NAME@.exe --headless --ticks 120 --dump-state state.json --dump-frame frame.png
```

Two runs of the same build give the same `state_hash`. That is how a change is checked without looking at it.

## Tests and the engine's version

`ctest` plays every level without a window and replays every recording in `tests/recordings` (text, `docs/en/input.md`), each to
the state hash saved in `tests/expected`. A test that fails with another hash: either the change broke the game, or it is meant,
and then `cmake --build build --target @NAME@_update_expected` saves the new values (commit them).

`@NAME@.poligon` names the engine's version (`engine 0.2.0`). To move the game to another version:

```
poligon upgrade 0.3.0 @NAME@.poligon --json
```

It builds the game and runs its tests there; the report has the compiler's errors with file and line, the tests that failed and
the state hashes before and after. A game that fails stays on the new version: fix what the report lists (the engine's git log
between the versions says what changed), or go back by the same command with the old version.
)";

const char* const kLevel = R"(poligon-level 1

entity ground
    Transform.position 0 -0.5 0
    Transform.scale 60 1 60
    ShapeRenderer.color 0.35 0.45 0.3 1
    RigidBody
    Collider
end
entity crate_1
    prefab crate
    Transform.position 0 0.5 -6
end
entity crate_2
    prefab crate
    Transform.position 0.1 1.6 -6
end
entity sign
    Transform.position -3 1.5 -8
    Transform.scale 1.5 1 0.1
    ShapeRenderer.color 0.8 0.15 0.1 1
    Spinner.degrees_per_second 90
end
entity player
    Transform.position 0 0.05 3
    CharacterController
    entity eyes
        Transform.position 0 1.65 0
        CameraComponent
    end
end
)";

const char* const kPrefab = R"(poligon-prefab 1
entity crate
    ShapeRenderer.color 0.6 0.4 0.2 1
    RigidBody.kind Dynamic
    RigidBody.mass 20
    Collider
end
)";

const char* const kAssetList = R"(poligon-assets 1

# Models, textures, sounds and shaders of the game, cooked by the editor (docs/en/assets.md of
# Poligon). Sources are relative to this folder. For example:
#
# model props/barrel
# source barrel/barrel.gltf
)";

const char* const kGitIgnore = R"(/build/
/cooked/
/cooked.pak
/land/
/land_cache/
/release/
*.play.level
*.play.strokes
*.play.water
/.poligon_editor/
CMakeUserPresets.json
imgui.ini
*_crash.txt
)";

// VS Code: what the engine is, as the build knows it. CMake Tools would set the build folder up anew, its own way.
const char* const kCodeProperties = R"({
    "version": 4,
    "configurations": [
        {
            "name": "Poligon",
            "compileCommands": "@COMMANDS@",
            "intelliSenseMode": "windows-msvc-x64",
            "cppStandard": "c++20"
        }
    ]
}
)";

const char* const kCodeSettings = R"({
    "cmake.configureOnOpen": false,
    "cmake.configureOnEdit": false,
    "cmake.automaticReconfigure": false
}
)";

const char* const kReadme = R"(# @NAME@

A game on Poligon.

Build, from a Visual Studio 2022 x64 command line (Poligon's `tools\dev_env.ps1` sets one up), in this folder:

    cmake --preset dev
    cmake --build build
    ctest --test-dir build --output-on-failure

`@NAME@.poligon` says which version of Poligon the game is on (`engine 0.2.0`: `C:\Poligon\0.2.0`, installed);
`CMakeUserPresets.json` is made from it, says where that is on this machine and is not for version control. Without it:

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=<that folder of Poligon>

To another version: `poligon upgrade 0.3.0 @NAME@.poligon --json` (the game built and tested on it; back by the same command).
On a build of Poligon's repository for a while: `poligon engine-folder PATH`, and back: `poligon engine-folder off`.

Tests (`ctest`): every level played without a window and every recording in `tests\recordings` replayed, each
to the state saved in `tests\expected` (one file per test and build type, made at their first run; keep it in
version control). When a change of the state is meant: `cmake --build build --target @NAME@_update_expected`.

A release for players: `poligon release @NAME@.poligon --zip` makes `release\@NAME@-VERSION-windows-x64` and its archive.

- `build\bin\@NAME@.exe`: the game. `--headless --ticks N --dump-state FILE --dump-frame FILE` runs it without a window.
- `build\bin\@NAME@_module.dll`: the game's code for Poligon's editor: `editor @NAME@.poligon` builds, loads and reloads it.
- `@NAME@.poligon`: where everything is. `levels\`, `prefabs\`: text files. `assets\assets.txt`: the asset list; the editor
  cooks it into `cooked\`. `land\`: lands of levels, built by the editor. `src\`: the game; `src\scripts\`: its scripts.
)";

std::string Fill(std::string text, const std::string& name) {
    const std::string mark = "@NAME@";
    for (size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at + name.size())) {
        text.replace(at, mark.size(), name);
    }
    return text;
}

std::string JsonPath(const std::string& path) {
    std::string out;
    for (const char c : fs::path(path).generic_string()) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    return out;
}

} // namespace

std::string MakeProjectPresets(const std::string& package) {
    const auto preset = [](const std::string& name, const std::string& type, const std::string& build, const std::string& prefix) {
        return "    {\n      \"name\": \"" + name + "\",\n      \"generator\": \"Ninja\",\n      \"binaryDir\": \"${sourceDir}/" + build +
               "\",\n      \"cacheVariables\": {\n        \"CMAKE_BUILD_TYPE\": \"" + type + "\",\n        \"CMAKE_PREFIX_PATH\": \"" +
               JsonPath(prefix) + "\"\n      }\n    }";
    };
    // A build folder of Poligon has its own configuration only, the optimized one being its neighbor
    // build/release. A poligon-dev package has every one, but its editor, which loads the game's code,
    // is optimized: so is the game's dev build then.
    std::error_code ec;
    const bool is_package = fs::exists(fs::path(package) / "lib" / "release", ec);
    const fs::path neighbor = fs::path(package).parent_path() / "release";
    // build/release itself given as the package.
    const bool is_optimized = is_package || fs::path(package).filename() == "release";
    std::string presets = preset("dev", is_optimized ? "RelWithDebInfo" : "Debug", "build", package);
    if (is_package) {
        presets += ",\n" + preset("debug", "Debug", "build/debug", package);
    } else if (!is_optimized && fs::exists(neighbor / "cmake" / "poligonConfig.cmake", ec)) {
        presets += ",\n" + preset("release", "RelWithDebInfo", "build/release", neighbor.string());
    }
    return "{\n  \"version\": 6,\n  \"configurePresets\": [\n" + presets + "\n  ]\n}\n";
}

std::string ProjectNameOfFolder(const std::string& folder) {
    fs::path path(folder);
    if (!path.has_filename()) {
        path = path.parent_path();
    }
    std::string name = path.filename().string();
    for (char& c : name) {
        if (!IsProjectName(std::string("a") + c)) {
            c = '_';
        }
    }
    if (!name.empty() && !IsProjectName(name)) {
        name = "game_" + name;  // it began with a digit
    }
    return name;
}

std::string FindPoligonPackage(const std::string& program_path) {
    std::error_code ec;
    const fs::path folder = fs::absolute(program_path, ec).parent_path().parent_path();
    return fs::exists(folder / "cmake" / "poligonConfig.cmake", ec) ? folder.string() : std::string();
}

bool CreateProject(const std::string& folder, const std::string& name, const std::string& package, std::string& project_file,
                   std::string& error) {
    if (!IsProjectName(name)) {
        error = "\"" + name + "\" cannot be a project's name: letters, digits and _, not starting with a digit";
        return false;
    }
    for (const char* taken : {"all", "clean", "help", "install", "package", "poligon", "test"}) {
        if (name == taken) {
            error = "\"" + name + "\" cannot be a project's name: CMake or Poligon uses it";
            return false;
        }
    }
    Project project;
    project.name = name;
    project.game = "build/bin/" + name + ".exe";
    project.module = "build/bin/" + name + "_module.dll";
    EngineFolder engine;
    if (!package.empty() && ReadEngineFolder(package, engine) && IsEngineVersion(engine.version)) {
        project.engine = engine.version;
        if (!IsSameFolder(engine.folder, (fs::path(GetEnginesFolder()) / engine.version).string())) {
            project.engine_folder = engine.folder;
        }
    }
    std::vector<std::pair<std::string, std::string>> files = {
        {name + ".poligon", WriteProject(project)},
        {"CMakeLists.txt", kCMakeLists},
        {"src/main.cpp", kMain},
        {"src/game.cpp", kGame},
        {"src/scripts.h", kScriptsHeader},
        {"src/scripts.cpp", kScripts},
        {"src/scripts/spinner.h", kSpinnerHeader},
        {"src/scripts/spinner.cpp", kSpinner},
        {"CLAUDE.md", kAgentNotes},
        {"levels/start.level", kLevel},
        {"prefabs/crate.prefab", kPrefab},
        {"assets/assets.txt", kAssetList},
        {".gitignore", kGitIgnore},
        {"README.md", kReadme},
        {"tests/recordings/walk.txt", kRecording},
    };
    if (!package.empty()) {
        files.emplace_back("CMakeUserPresets.json", MakeProjectPresets(package));
    }
    std::error_code ec;
    for (const auto& [path, text] : files) {
        if (fs::exists(fs::path(folder) / path, ec)) {
            error = (fs::path(folder) / path).string() + " is there already";
            return false;
        }
    }
    for (const auto& [path, text] : files) {
        const fs::path full = fs::path(folder) / path;
        fs::create_directories(full.parent_path(), ec);
        std::ofstream file(full, std::ios::binary);
        file << Fill(text, name);
        if (!file) {
            error = "cannot write " + full.string();
            return false;
        }
    }
    WriteCodeEditorFiles(folder, "build");
    project_file = (fs::path(folder) / (name + ".poligon")).string();
    return true;
}

void WriteCodeEditorFiles(const std::string& folder, const std::string& build_folder) {
    const fs::path build = fs::path(build_folder).lexically_normal();
    std::string commands = kCodeProperties;
    const std::string mark = "@COMMANDS@";
    commands.replace(commands.find(mark), mark.size(), (build.is_absolute() ? "" : "${workspaceFolder}/") + (build / "compile_commands.json").generic_string());
    const std::pair<const char*, std::string> files[] = {{"c_cpp_properties.json", commands}, {"settings.json", kCodeSettings}};
    std::error_code ec;
    const fs::path place = fs::path(folder) / ".vscode";
    for (const auto& [name, text] : files) {
        if (!fs::exists(place / name, ec)) {
            fs::create_directories(place, ec);
            std::ofstream(place / name, std::ios::binary) << text;
        }
    }
}

} // namespace poligon
