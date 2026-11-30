// Runs a game's module (a DLL of the game's code alone, poligon/scene/game_module.h) in a program of its
// own: what the editor's Play starts in development. A released game is a program of its own.
// Usage: poligon_game_host GAME_module.dll [the game's options, as --project, --level, --headless --ticks N]
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "poligon/core/crash_handler.h"
#include "poligon/scene/game_module.h"

int main(int argc, char** argv) {
    poligon::InstallCrashHandler();
    if (argc < 2) {
        std::fprintf(stderr, "usage: poligon_game_host GAME_module.dll [the game's options]\n");
        return 2;
    }
    std::error_code ec;
    const std::filesystem::path copies = std::filesystem::temp_directory_path(ec) / "poligon_modules";
    std::string error;
    const std::unique_ptr<poligon::LoadedGameModule> module = poligon::LoadedGameModule::Load(argv[1], copies.string(), error);
    if (module == nullptr) {
        std::fprintf(stderr, "poligon_game_host: %s\n", error.c_str());
        return 2;
    }
    // The game sees its own options, and its module's place as the program's.
    std::vector<char*> arguments = {argv[1]};
    arguments.insert(arguments.end(), argv + 2, argv + argc);
    return poligon::RunGameModule(module->Get(), static_cast<int>(arguments.size()), arguments.data());
}
