#include "poligon/scene/game_module.h"

#include <cstdlib>
#include <filesystem>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace poligon {

namespace fs = std::filesystem;

int RunGameModule(const GameModule& module, int argc, char** argv) {
    ApplicationConfig config;
    module.configure(config);
    Application* application = module.make_application();
    const int exit_code = RunApplication(*application, config, argc, argv);
    module.destroy_application(application);
    return exit_code;
}

namespace {

// The file of the program or DLL this code is in: poligon_dev.dll, or the program itself when the
// engine is linked into it.
fs::path EngineFile() {
    HMODULE handle = nullptr;
    static const int kHere = 0;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&kHere), &handle);
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(handle, path, MAX_PATH);
    return path;
}

bool IsRunning(unsigned long process) {
    const HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, process);
    if (handle == nullptr) {
        return false;
    }
    const bool running = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
    CloseHandle(handle);
    return running;
}

// Copies left by programs that ended without deleting them. Folders are named PROCESS_NUMBER.
void RemoveOldCopies(const fs::path& folder) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        const std::string name = entry.path().filename().string();
        const unsigned long process = std::strtoul(name.c_str(), nullptr, 10);
        if (process != 0 && name.find('_') != std::string::npos && process != GetCurrentProcessId() && !IsRunning(process)) {
            std::error_code ignored;
            fs::remove_all(entry.path(), ignored);
        }
    }
}

} // namespace

std::unique_ptr<LoadedGameModule> LoadedGameModule::Load(const std::string& path, const std::string& copies_folder, std::string& error) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        error = path + " is not there: build the game first";
        return nullptr;
    }
    if (IsGameModuleOutdated(path)) {
        error = path + " is older than the engine: build the game first";
        return nullptr;
    }
    const fs::path file(path);
    RemoveOldCopies(copies_folder);
    static int number = 0;
    std::unique_ptr<LoadedGameModule> loaded(new LoadedGameModule());
    const fs::path folder = fs::path(copies_folder) / (std::to_string(GetCurrentProcessId()) + "_" + std::to_string(++number));
    fs::create_directories(folder, ec);
    const fs::path copy = folder / file.filename();
    if (!fs::copy_file(file, copy, fs::copy_options::overwrite_existing, ec)) {
        error = "cannot copy " + path + " to " + copy.string() + ": " + ec.message();
        return nullptr;
    }
    loaded->copy_folder_ = folder.string();
    fs::path symbols = file;
    symbols.replace_extension(".pdb");
    fs::copy_file(symbols, folder / symbols.filename(), fs::copy_options::overwrite_existing, ec);  // for crash reports; may be missing
    const HMODULE handle = LoadLibraryW(copy.wstring().c_str());
    if (handle == nullptr) {
        error = "cannot load " + path + " (error " + std::to_string(GetLastError()) + "): a DLL it needs is missing or is another one";
        return nullptr;
    }
    loaded->handle_ = handle;
    using GetModule = const GameModule* (*)();
    const GetModule get = reinterpret_cast<GetModule>(reinterpret_cast<void*>(GetProcAddress(handle, "PoligonGetGameModule")));
    loaded->module_ = get != nullptr ? get() : nullptr;
    const GameModule mine = MakeGameModule(nullptr, nullptr, nullptr, nullptr);
    if (loaded->module_ == nullptr) {
        error = path + " is no game module: it has no function PoligonGetGameModule";
    } else if (loaded->module_->version != mine.version) {
        error = path + " was built for game modules of version " + std::to_string(loaded->module_->version) + ", this is version " + std::to_string(mine.version);
    } else if (loaded->module_->debug != mine.debug || loaded->module_->sanitized != mine.sanitized) {
        const auto kind = [](const GameModule& module) { return module.sanitized ? "AddressSanitizer" : module.debug ? "Debug" : "optimized"; };
        error = path + " is " + kind(*loaded->module_) + ", this program is " + kind(mine) + ": they do not mix (configure the game with the same build type)";
    } else if (loaded->module_->configure == nullptr || loaded->module_->register_components == nullptr || loaded->module_->make_application == nullptr ||
               loaded->module_->destroy_application == nullptr) {
        error = path + ": a function of its GameModule is missing";
    } else {
        return loaded;
    }
    return nullptr;
}

LoadedGameModule::~LoadedGameModule() {
    if (handle_ != nullptr) {
        FreeLibrary(static_cast<HMODULE>(handle_));
    }
    if (!copy_folder_.empty()) {
        std::error_code ec;
        fs::remove_all(copy_folder_, ec);
    }
}

bool IsGameModuleOutdated(const std::string& path) {
    std::error_code ec;
    const fs::file_time_type game = fs::last_write_time(path, ec);
    if (ec) {
        return true;
    }
    const fs::file_time_type engine = fs::last_write_time(EngineFile(), ec);
    return !ec && game < engine;
}

} // namespace poligon
