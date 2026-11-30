#pragma once

#include <memory>
#include <string>

#include "poligon/scene/application.h"

namespace poligon {

// A game as a module: what the engine's programs call in a game's code, whether the code is linked into
// the game's program (a released game) or is a DLL that the editor and game_host load, so that it can be
// built and exchanged while the editor runs (docs/en/project.md). The game has one function:
//
//     extern "C" __declspec(dllexport) const poligon::GameModule* PoligonGetGameModule() {
//         static const poligon::GameModule module = poligon::MakeGameModule(Configure, RegisterComponents, MakeGame, DestroyGame);
//         return &module;
//     }

// Changes when the engine and a game's module no longer fit each other.
constexpr int kGameModuleVersion = 1;

struct GameModule {
    // Filled in by MakeGameModule as the module is compiled: what it was built for.
    int version = 0;
    bool debug = false;
    bool sanitized = false;
    // The program's name, project, look and options.
    void (*configure)(ApplicationConfig& config) = nullptr;
    // The game's components, for the editor (which runs no systems) and for the game.
    void (*register_components)(Scene& scene) = nullptr;
    Application* (*make_application)() = nullptr;
    void (*destroy_application)(Application* application) = nullptr;
};

inline GameModule MakeGameModule(void (*configure)(ApplicationConfig&), void (*register_components)(Scene&), Application* (*make_application)(),
                                 void (*destroy_application)(Application*)) {
    GameModule module;
    module.version = kGameModuleVersion;
#ifdef _DEBUG
    module.debug = true;
#endif
#ifdef __SANITIZE_ADDRESS__
    module.sanitized = true;
#endif
    module.configure = configure;
    module.register_components = register_components;
    module.make_application = make_application;
    module.destroy_application = destroy_application;
    return module;
}

// Runs the game of a module (RunApplication). Returns the program's exit code.
int RunGameModule(const GameModule& module, int argc, char** argv);

// A module loaded from a DLL. The file is copied first (with its .pdb), so that the next build can write
// it while this one is loaded. Everything made by the module's code must be gone before it is
// destroyed: scenes, flecs worlds, applications, functions kept in std::function.
class LoadedGameModule {
public:
    // nullptr and `error` when there is no such file, or it was built for something else than this
    // program (another configuration, an older engine). Copies go into a folder of their own in
    // `copies_folder`; those of programs that have ended are deleted.
    static std::unique_ptr<LoadedGameModule> Load(const std::string& path, const std::string& copies_folder, std::string& error);
    ~LoadedGameModule();
    LoadedGameModule(const LoadedGameModule&) = delete;
    LoadedGameModule& operator=(const LoadedGameModule&) = delete;

    const GameModule& Get() const { return *module_; }

private:
    LoadedGameModule() = default;

    void* handle_ = nullptr;
    const GameModule* module_ = nullptr;
    std::string copy_folder_;
};

// Whether the DLL is missing or older than the engine's DLL it is loaded with: it must be built first.
bool IsGameModuleOutdated(const std::string& path);

} // namespace poligon
