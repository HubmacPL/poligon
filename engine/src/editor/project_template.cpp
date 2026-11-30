// What a new game project is made of (poligon/editor/project_template.h). @NAME@ is the project's name.
#include "poligon/editor/project_template.h"

#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

#include "poligon/scene/project.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;

const char* const kCMakeLists = R"(# @NAME@: a game on Poligon. Configured with CMAKE_PREFIX_PATH = a poligon-dev package, or a build
# folder of Poligon's repository; see README.md.
cmake_minimum_required(VERSION 3.28)
project(@NAME@ LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
# Where @NAME@.poligon expects the programs.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

find_package(poligon 0.1 CONFIG REQUIRED)
add_compile_options(/utf-8 /W4 /permissive-)

# What the game and its editor share: the game's own components.
add_library(@NAME@_components STATIC src/components.cpp)
target_include_directories(@NAME@_components PUBLIC src)
target_link_libraries(@NAME@_components PUBLIC poligon_scene)

add_executable(@NAME@ src/main.cpp)
target_link_libraries(@NAME@ PRIVATE @NAME@_components)
poligon_copy_runtime(@NAME@)

# The level editor that knows the game's components. Tool side: not part of a released game.
add_executable(@NAME@_editor src/editor_main.cpp)
target_link_libraries(@NAME@_editor PRIVATE @NAME@_components poligon_engine)
poligon_copy_runtime(@NAME@_editor)

enable_testing()
add_test(NAME @NAME@_runs COMMAND @NAME@ --headless --ticks 120)
)";

const char* const kComponentsHeader = R"(#pragma once

#include "poligon/scene/scene.h"

// The game's own components: plain values, saved in levels, shown in the editor and in the state
// dump. Each is registered in RegisterComponents with all its members.

struct Spinner {
    float degrees_per_second = 45.0f;
};

// Called by the game and by its editor on every new scene.
void RegisterComponents(poligon::Scene& scene);
)";

const char* const kComponents = R"(#include "components.h"

void RegisterComponents(poligon::Scene& scene) {
    scene.GetWorld().component<Spinner>("Spinner").member<float>("degrees_per_second");
    scene.RegisterComponent<Spinner>();
}
)";

const char* const kMain = R"(// @NAME@: the game. Everything it needs to find is in @NAME@.poligon.
#include "poligon/core/input.h"
#include "poligon/scene/application.h"

#include "components.h"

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
    }

    void OnCreateWorld() override {
        RegisterComponents(GetScene());
        GetWorld()
            .system<poligon::Transform, const Spinner>("Spin")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, poligon::Transform& transform, const Spinner& spinner) {
                const float turn = glm::radians(spinner.degrees_per_second) * it.delta_time();
                transform.rotation = glm::normalize(glm::angleAxis(turn, glm::vec3(0.0f, 1.0f, 0.0f)) * transform.rotation);
            });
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

} // namespace

int main(int argc, char** argv) {
    poligon::ApplicationConfig config;
    config.name = "@NAME@";
    config.project = "@NAME@.poligon";
    config.render_settings.sun.direction = {-0.5f, -0.6f, -0.3f};
    config.render_settings.sun.color = {3.0f, 2.9f, 2.7f, 1.0f};
    config.render_settings.environment.draw_sky = true;
    config.render_settings.environment.sky_light = true;
    config.render_settings.post.auto_exposure = true;
    Game game;
    return poligon::RunApplication(game, config, argc, argv);
}
)";

const char* const kEditorMain = R"(// @NAME@'s level editor: Poligon's, with the game's components.
#include "poligon/editor/editor.h"

#include "components.h"

int main(int argc, char** argv) {
    poligon::EditorConfig config;
    config.project = "@NAME@.poligon";
    config.register_components = RegisterComponents;
    return poligon::RunEditor(config, argc, argv);
}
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
*.play.level
/.poligon_editor/
CMakeUserPresets.json
imgui.ini
*_crash.txt
)";

const char* const kReadme = R"(# @NAME@

A game on Poligon.

Build, from a Visual Studio 2022 x64 command line (Poligon's `tools\dev_env.ps1` sets one up), in this folder:

    cmake --preset dev
    cmake --build build
    ctest --test-dir build --output-on-failure

`CMakeUserPresets.json` says where Poligon is on this machine and is not for version control. Without it:

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=<poligon-dev package or Poligon's build\dev>

- `build\bin\@NAME@.exe`: the game. `--headless --ticks N --dump-state FILE --dump-frame FILE` runs it without a window.
- `build\bin\@NAME@_editor.exe`: the level editor, with the game's components.
- `@NAME@.poligon`: where everything is. `levels\`, `prefabs\`: text files. `assets\assets.txt`: the asset list; the editor
  cooks it into `cooked\`. `land\`: lands of levels, built by the editor. `src\`: the game.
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

std::string MakePresets(const std::string& package) {
    const auto preset = [](const std::string& name, const std::string& type, const std::string& build, const std::string& prefix) {
        return "    {\n      \"name\": \"" + name + "\",\n      \"generator\": \"Ninja\",\n      \"binaryDir\": \"${sourceDir}/" + build +
               "\",\n      \"cacheVariables\": {\n        \"CMAKE_BUILD_TYPE\": \"" + type + "\",\n        \"CMAKE_PREFIX_PATH\": \"" +
               JsonPath(prefix) + "\"\n      }\n    }";
    };
    std::string presets = preset("dev", "Debug", "build", package);
    // A poligon-dev package has every configuration; a build folder only its own, the optimized one
    // being its neighbor build/release.
    std::error_code ec;
    const fs::path neighbor = fs::path(package).parent_path() / "release";
    if (fs::exists(fs::path(package) / "lib" / "release", ec)) {
        presets += ",\n" + preset("release", "RelWithDebInfo", "build/release", package);
    } else if (fs::exists(neighbor / "cmake" / "poligonConfig.cmake", ec)) {
        presets += ",\n" + preset("release", "RelWithDebInfo", "build/release", neighbor.string());
    }
    return "{\n  \"version\": 6,\n  \"configurePresets\": [\n" + presets + "\n  ]\n}\n";
}

} // namespace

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
    project.editor = "build/bin/" + name + "_editor.exe";
    std::vector<std::pair<std::string, std::string>> files = {
        {name + ".poligon", WriteProject(project)},
        {"CMakeLists.txt", kCMakeLists},
        {"src/components.h", kComponentsHeader},
        {"src/components.cpp", kComponents},
        {"src/main.cpp", kMain},
        {"src/editor_main.cpp", kEditorMain},
        {"levels/start.level", kLevel},
        {"prefabs/crate.prefab", kPrefab},
        {"assets/assets.txt", kAssetList},
        {".gitignore", kGitIgnore},
        {"README.md", kReadme},
    };
    if (!package.empty()) {
        files.emplace_back("CMakeUserPresets.json", MakePresets(package));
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
    project_file = (fs::path(folder) / (name + ".poligon")).string();
    return true;
}

} // namespace poligon
