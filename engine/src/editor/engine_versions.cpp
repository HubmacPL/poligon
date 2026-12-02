// Versions of Poligon side by side (poligon/editor/engine_versions.h).
#include "poligon/editor/engine_versions.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "poligon/core/binary_io.h"
#include "json_writer.h"
#include "poligon/editor/project_template.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace poligon {

namespace {

namespace fs = std::filesystem;

std::string Trim(const std::string& text) {
    const size_t start = text.find_first_not_of(" \t\r\n");
    const size_t end = text.find_last_not_of(" \t\r\n");
    return start == std::string::npos ? std::string() : text.substr(start, end - start + 1);
}

std::vector<int> SplitVersion(const std::string& version) {
    std::vector<int> numbers;
    for (size_t start = 0; start <= version.size();) {
        const size_t end = std::min(version.find('.', start), version.size());
        numbers.push_back(std::atoi(version.substr(start, end - start).c_str()));
        start = end + 1;
    }
    return numbers;
}

// The value of a cache entry ("poligon_DIR") of a build folder; empty without one.
std::string ReadCacheValue(const fs::path& build_folder, const std::string& name) {
    std::string text;
    if (!ReadFileText((build_folder / "CMakeCache.txt").string(), text)) {
        return {};
    }
    const std::string key = "\n" + name + ":";
    const size_t at = text.find(key);
    if (at == std::string::npos) {
        return {};
    }
    const size_t equals = text.find('=', at);
    return equals == std::string::npos ? std::string() : Trim(text.substr(equals + 1, text.find('\n', equals) - equals - 1));
}

std::string GetVariable(const char* name) {
    char value[4096] = {};
    const DWORD size = GetEnvironmentVariableA(name, value, sizeof(value));
    return size > 0 && size < sizeof(value) ? std::string(value, size) : std::string();
}

std::wstring Widen(const std::string& text) {
    const int size = MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, nullptr, 0);
    std::wstring wide(static_cast<size_t>(std::max(size, 1)), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, wide.data(), size);
    wide.resize(wide.size() - 1);
    return wide;
}

} // namespace

std::string EngineFolder::GetProgram(const std::string& name) const {
    return (fs::path(folder) / (is_package ? "tools" : "bin") / (name + ".exe")).string();
}

std::string GetEnginesFolder() {
    const std::string given = GetVariable("POLIGON_ENGINES");
    return !given.empty() ? fs::absolute(given).lexically_normal().string() : std::string("C:\\Poligon");
}

bool ReadEngineFolder(const std::string& folder, EngineFolder& engine) {
    std::error_code ec;
    const fs::path path = fs::absolute(folder, ec).lexically_normal();
    if (!fs::is_regular_file(path / "cmake" / "poligonConfig.cmake", ec)) {
        return false;
    }
    engine = EngineFolder();
    engine.folder = (path.has_filename() ? path : path.parent_path()).string();
    engine.is_package = fs::is_directory(path / "lib" / "release", ec) || fs::is_directory(path / "tools", ec);
    std::string text;
    if (ReadFileText((path / "poligon-version.txt").string(), text)) {
        engine.version = Trim(text);
    } else if (ReadFileText((path / "cmake" / "poligonConfigVersion.cmake").string(), text)) {
        const std::string key = "set(PACKAGE_VERSION \"";
        const size_t at = text.find(key);
        if (at != std::string::npos) {
            engine.version = text.substr(at + key.size(), text.find('"', at + key.size()) - at - key.size());
        }
    }
    return true;
}

std::vector<EngineFolder> ListInstalledEngines() {
    std::vector<EngineFolder> found;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(GetEnginesFolder(), ec)) {
        EngineFolder engine;
        // Only a folder named by the version it holds is an installed version.
        if (entry.is_directory(ec) && ReadEngineFolder(entry.path().string(), engine) && engine.version == entry.path().filename().string()) {
            found.push_back(engine);
        }
    }
    std::sort(found.begin(), found.end(), [](const EngineFolder& a, const EngineFolder& b) { return CompareEngineVersions(a.version, b.version) < 0; });
    return found;
}

std::string ListInstalledEngineNames() {
    std::string names;
    for (const EngineFolder& engine : ListInstalledEngines()) {
        names += (names.empty() ? "" : ", ") + engine.version;
    }
    return names.empty() ? std::string("none") : names;
}

std::string InstalledEnginesToJson() {
    JsonWriter json;
    json.BeginObject().Key("folder").Text(GetEnginesFolder()).Key("versions").BeginArray();
    for (const EngineFolder& engine : ListInstalledEngines()) {
        json.BeginObject().Key("version").Text(engine.version).Key("folder").Text(engine.folder).EndObject();
    }
    json.EndArray().EndObject();
    return json.GetText();
}

std::string ProjectEngineToJson(const Project& project) {
    EngineFolder engine;
    bool pinned = false;
    std::string error;
    ResolveProjectEngine(project, engine, pinned, error);
    JsonWriter json;
    json.BeginObject().Key("project").Text(project.path).Key("engine").Text(project.engine).Key("engine_folder").Text(project.engine_folder);
    json.Key("folder").Text(engine.folder).Key("version").Text(engine.version).Key("error").Text(error).Key("installed").BeginArray();
    for (const EngineFolder& installed : ListInstalledEngines()) {
        json.Text(installed.version);
    }
    json.EndArray().EndObject();
    return json.GetText();
}

int CompareEngineVersions(const std::string& a, const std::string& b) {
    std::vector<int> first = SplitVersion(a);
    std::vector<int> second = SplitVersion(b);
    const size_t size = std::max(first.size(), second.size());
    first.resize(size);
    second.resize(size);
    return first < second ? -1 : first == second ? 0 : 1;
}

bool InstallEngine(const std::string& package_folder, std::string& installed, std::string& error) {
    EngineFolder package;
    if (!ReadEngineFolder(package_folder, package) || !package.is_package) {
        error = package_folder + " is no poligon-dev package (a build folder of the repository is not installed: a project names it by engine_folder)";
        return false;
    }
    if (!IsEngineVersion(package.version)) {
        error = package_folder + " does not say its version (poligon-version.txt)";
        return false;
    }
    const fs::path target = fs::path(GetEnginesFolder()) / package.version;
    std::error_code ec;
    if (IsSameFolder(package.folder, target.string())) {
        error = "Poligon " + package.version + " is installed already: " + target.string();
        return false;
    }
    if (fs::exists(target, ec)) {
        error = target.string() + " is there already: an installed version is never written over (delete that folder by hand first)";
        return false;
    }
    // Copied beside it first, so that half a copy is never taken for a version.
    const fs::path part = fs::path(target.string() + ".part");
    fs::remove_all(part, ec);
    fs::create_directories(part.parent_path(), ec);
    ec.clear();
    fs::copy(package.folder, part, fs::copy_options::recursive, ec);
    if (!ec) {
        fs::rename(part, target, ec);
    }
    if (ec) {
        error = "cannot copy " + package.folder + " to " + target.string() + ": " + ec.message();
        fs::remove_all(part, ec);
        return false;
    }
    installed = target.string();
    return true;
}

bool ResolveProjectEngine(const Project& project, EngineFolder& engine, bool& pinned, std::string& error) {
    engine = EngineFolder();
    pinned = !project.engine_folder.empty() || !project.engine.empty();
    if (!project.engine_folder.empty()) {
        const std::string folder = project.GetPath(project.engine_folder);
        if (!ReadEngineFolder(folder, engine)) {
            error = project.path + ": engine_folder " + folder +
                    " is no folder of Poligon (it has no cmake/poligonConfig.cmake): build Poligon there, or go back to the installed version: poligon engine-folder off";
            return false;
        }
        return true;
    }
    if (project.engine.empty()) {
        return true;
    }
    const fs::path folder = fs::path(GetEnginesFolder()) / project.engine;
    if (!ReadEngineFolder(folder.string(), engine) || engine.version != project.engine) {
        error = project.path + " is on Poligon " + project.engine + ", which is not installed in " + GetEnginesFolder() + " (installed: " + ListInstalledEngineNames() +
                "). Install it (tools\\poligon.exe install from its poligon-dev package, or tools\\package_dev.ps1 -Install in Poligon's repository at that version), "
                "or move the game to an installed one: poligon upgrade VERSION";
        engine = EngineFolder();
        return false;
    }
    return true;
}

std::string GetProgramEngineFolder(const std::string& program_path) {
    return FindPoligonPackage(program_path);
}

std::string GetOwnProgramPath() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (size < path.size()) {
            path.resize(size);
            break;
        }
        path.resize(path.size() * 2);
    }
    return fs::path(path).string();
}

bool IsSameFolder(const std::string& a, const std::string& b) {
    std::error_code ec;
    return !a.empty() && !b.empty() && fs::equivalent(a, b, ec);
}

bool WriteProjectPresets(const Project& project, const std::string& engine_folder, bool& changed, std::string& error) {
    const std::string text = MakeProjectPresets(engine_folder);
    const fs::path file = fs::path(project.folder) / "CMakeUserPresets.json";
    std::string old;
    changed = !ReadFileText(file.string(), old) || old != text;
    if (changed) {
        std::ofstream out(file, std::ios::binary);
        out << text;
        if (!out) {
            error = "cannot write " + file.string();
            return false;
        }
    }
    // A build folder that found another Poligon keeps it in its cache: it is configured afresh instead.
    const fs::path build = project.GetPath(project.build);
    std::error_code ec;
    std::vector<fs::path> folders = {build};
    for (const auto& entry : fs::directory_iterator(build, ec)) {
        if (entry.is_directory(ec)) {
            folders.push_back(entry.path());
        }
    }
    for (const fs::path& folder : folders) {
        const std::string found = ReadCacheValue(folder, "poligon_DIR");
        if (!found.empty() && !IsSameFolder(fs::path(found).parent_path().string(), engine_folder)) {
            fs::remove(folder / "CMakeCache.txt", ec);
            fs::remove(folder / "build.ninja", ec);
        }
    }
    return true;
}

int ForwardToProgram(const std::string& program) {
    // This process's arguments as they were given, less its own program.
    const std::wstring given = GetCommandLineW();
    size_t at = 0;
    if (!given.empty() && given[0] == L'"') {
        at = given.find(L'"', 1);
        at = at == std::wstring::npos ? given.size() : at + 1;
    } else {
        at = std::min(given.find_first_of(L" \t"), given.size());
    }
    std::wstring line = L"\"" + Widen(program) + L"\"" + given.substr(at);
    SetEnvironmentVariableW(L"POLIGON_FORWARDED", L"1");
    std::fflush(stdout);
    std::fflush(stderr);
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    HANDLE handles[3] = {GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE), GetStdHandle(STD_ERROR_HANDLE)};
    for (HANDLE handle : handles) {
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
            SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        }
    }
    start.hStdInput = handles[0];
    start.hStdOutput = handles[1];
    start.hStdError = handles[2];
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &process)) {
        return -1;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
}

bool TakeForwarded() {
    const bool forwarded = !GetVariable("POLIGON_FORWARDED").empty();
    SetEnvironmentVariableW(L"POLIGON_FORWARDED", nullptr);
    return forwarded;
}

} // namespace poligon
