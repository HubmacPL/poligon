// A game's release. The work is done elsewhere: the shader builder, CookAssets, BuildRunner (CMake),
// PackAssets, the game itself; this puts it together and proves that what came out plays.
#include "poligon/editor/release.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <thread>

#include "build_runner.h"
#include "json_writer.h"
#include "poligon/assets/cooking.h"
#include "poligon/core/binary_io.h"
#include "poligon/editor/project_template.h"
#include "poligon/scene/project.h"
#include "poligon/world/level_land.h"
#include "run_program.h"
#include "shader_builder.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace poligon {

namespace {

namespace fs = std::filesystem;

constexpr double kPlaySeconds = 1200.0;  // a level's land may have to be made first

std::string Quoted(const std::string& text) {
    return "\"" + text + "\"";
}

// `path` from `folder`, or empty when it is not inside it.
std::string GetInside(const std::string& folder, const std::string& path) {
    const fs::path inside = fs::path(path).lexically_normal().lexically_relative(fs::path(folder).lexically_normal());
    const std::string text = inside.generic_string();
    return text.empty() || text == "." || text.compare(0, 2, "..") == 0 ? std::string() : text;
}

bool EndsWith(const std::string& text, const std::string& ending) {
    return text.size() >= ending.size() && text.compare(text.size() - ending.size(), ending.size(), ending) == 0;
}

std::string GetTail(const std::string& text) {
    return text.substr(text.size() > 1500 ? text.size() - 1500 : 0);
}

// What follows `word` in the lines of a level that begin with it.
std::vector<std::string> FindLines(const std::string& text, const std::string& word) {
    std::vector<std::string> values;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);) {
        if (line.compare(0, word.size() + 1, word + " ") == 0) {
            const size_t start = line.find_first_not_of(" \t", word.size());
            const size_t end = line.find_last_not_of(" \t\r");
            if (start != std::string::npos && end >= start) {
                values.push_back(line.substr(start, end - start + 1));
            }
        }
    }
    return values;
}

std::string FindCacheValue(const fs::path& build_folder, const std::string& name) {
    std::string text;
    if (!ReadFileText((build_folder / "CMakeCache.txt").string(), text)) {
        return std::string();
    }
    const size_t at = text.find("\n" + name + ":");
    const size_t equals = at == std::string::npos ? at : text.find('=', at);
    return equals == std::string::npos ? std::string() : text.substr(equals + 1, text.find_first_of("\r\n", equals) - equals - 1);
}

// The DLLs a program or DLL names, also those it loads late; nothing of it is run.
std::vector<std::string> ListImports(const fs::path& file) {
    std::vector<std::string> names;
    const HMODULE module = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (module == nullptr) {
        return names;
    }
    // Windows marks such a handle in its lowest bits.
    const char* base = reinterpret_cast<const char*>(reinterpret_cast<std::uintptr_t>(module) & ~static_cast<std::uintptr_t>(3));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& imports = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imports.VirtualAddress != 0) {
        for (const auto* entry = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress); entry->Name != 0; ++entry) {
            names.push_back(base + entry->Name);
        }
    }
    const IMAGE_DATA_DIRECTORY& late = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
    if (late.VirtualAddress != 0) {
        for (const auto* entry = reinterpret_cast<const IMAGE_DELAYLOAD_DESCRIPTOR*>(base + late.VirtualAddress); entry->DllNameRVA != 0; ++entry) {
            names.push_back(base + entry->DllNameRVA);
        }
    }
    FreeLibrary(module);
    return names;
}

// A program of a console made one of windows: a double click opens no console. (What the linker's
// /SUBSYSTEM:WINDOWS writes; how main() is started stays.)
bool MakeWindowsProgram(const fs::path& program) {
    std::fstream file(program, std::ios::binary | std::ios::in | std::ios::out);
    IMAGE_DOS_HEADER dos{};
    file.read(reinterpret_cast<char*>(&dos), sizeof(dos));
    if (!file || dos.e_magic != IMAGE_DOS_SIGNATURE) {
        return false;
    }
    file.seekp(static_cast<std::streamoff>(dos.e_lfanew) +
               static_cast<std::streamoff>(offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + offsetof(IMAGE_OPTIONAL_HEADER64, Subsystem)));
    const WORD subsystem = IMAGE_SUBSYSTEM_WINDOWS_GUI;
    file.write(reinterpret_cast<const char*>(&subsystem), sizeof(subsystem));
    return static_cast<bool>(file);
}

class ReleaseMaker {
public:
    ReleaseMaker(const ReleaseSettings& settings, const std::function<void(const std::string&)>& say, ReleaseReport& report)
        : settings_(settings), say_(say), report_(report) {}

    bool Make() {
        report_.ok = LoadIt() && BuildShaders() && Cook() && Build() && ListLevels() && CookLands() && PlayWhereItWasBuilt() && PutTogether() && PlayRelease() &&
                     Finish();
        std::error_code ec;
        if (!report_.ok && ours_) {
            fs::remove_all(part_, ec);
        }
        if (!packing_.empty()) {
            fs::remove_all(packing_, ec);
        }
        return report_.ok;
    }

private:
    bool Fail(const std::string& error) {
        report_.error = error;
        return false;
    }

    void Warn(const std::string& warning) {
        report_.warnings.push_back(warning);
        say_("warning: " + warning);
    }

    // Takes a build's messages over; false when there is an error among them.
    bool Take(const std::vector<BuildMessage>& messages) {
        bool good = true;
        for (const BuildMessage& message : messages) {
            report_.messages.push_back({message.is_error, message.file, message.line, message.column, message.code, message.text});
            if (message.is_error && good) {
                good = Fail(message.code + (message.code.empty() ? "" : ": ") + message.text);
            }
        }
        return good;
    }

    bool LoadIt() {
        std::string error;
        if (!LoadProject(settings_.project, project_, error)) {
            return Fail(error);
        }
        if (project_.game.empty()) {
            return Fail("the project names no program (a line \"game\" in " + project_.path + ")");
        }
        for (const std::string* path : {&project_.levels, &project_.prefabs, &project_.materials, &project_.start_level}) {
            if (!path->empty() && GetInside(project_.folder, project_.GetPath(*path)).empty()) {
                return Fail(*path + " is outside the project's folder: it cannot be put beside the game");
            }
        }
        report_.version = project_.version;
        std::error_code ec;
        folder_ = settings_.folder.empty() ? fs::path(project_.folder) / "release" / (project_.name + "-" + project_.version + "-windows-x64")
                                           : fs::absolute(settings_.folder, ec).lexically_normal();
        if (!folder_.has_filename()) {
            folder_ = folder_.parent_path();
        }
        part_ = fs::path(folder_.string() + ".new");
        // Only an earlier release is ever deleted.
        if (folder_ == fs::path(project_.folder) || !GetInside(folder_.string(), project_.path).empty()) {
            return Fail(folder_.string() + " holds the project itself");
        }
        for (const fs::path& there : {folder_, part_}) {
            if (fs::exists(there, ec) && !(fs::is_directory(there, ec) && (fs::is_empty(there, ec) || fs::exists(there / (project_.name + ".poligon"), ec)))) {
                return Fail(there.string() + " is there and is not a release of " + project_.name);
            }
        }
        fs::remove_all(part_, ec);
        ours_ = true;
        return true;
    }

    bool BuildShaders() {
        ShaderBuilder builder(project_, settings_.program, (fs::path(project_.folder) / ".poligon_editor" / "shaders").string());
        std::vector<ShaderFile> outdated;
        for (const ShaderFile& shader : builder.List()) {
            shaders_.push_back(shader.name);
            if (builder.IsOutdated(shader)) {
                outdated.push_back(shader);
            }
        }
        if (outdated.empty()) {
            return true;
        }
        say_("building " + std::to_string(outdated.size()) + (outdated.size() == 1 ? " shader" : " shaders"));
        std::string error;
        if (!builder.Start(outdated, error)) {
            return Fail(error);
        }
        builder.Wait();
        std::vector<std::string> built;
        std::vector<BuildMessage> messages;
        builder.TakeFinished(built, messages);
        return Take(messages);
    }

    bool Cook() {
        const std::string list_path = project_.GetPath(project_.asset_list);
        std::error_code ec;
        if (!fs::exists(list_path, ec)) {
            return true;  // a game without assets
        }
        say_("cooking assets");
        std::string error;
        if (!LoadAssetList(list_path.c_str(), assets_, error)) {
            return Fail(list_path + ": " + error);
        }
        const std::string cooked_folder = project_.GetPath(project_.cooked);
        fs::create_directories(cooked_folder, ec);
        const CookReport cooked = CookAssets(assets_, list_path.c_str(), project_.GetPath(project_.asset_sources).c_str(), cooked_folder.c_str());
        return cooked.errors.empty() || Fail(list_path + ": " + cooked.errors[0]);
    }

    bool Build() {
        const std::string target = fs::path(project_.game).stem().string();
        if (!IsProjectName(target)) {
            return Fail("\"" + project_.game + "\" cannot be a program's name");
        }
        std::string presets;
        const std::string presets_file = project_.GetPath("CMakeUserPresets.json");
        if (!ReadFileText(presets_file, presets)) {
            return Fail("no " + presets_file + ", which says where Poligon is (poligon new writes it)");
        }
        const auto has = [&presets](const std::string& name) { return presets.find("\"name\": \"" + name + "\"") != std::string::npos; };
        const std::string preset = !settings_.preset.empty() ? settings_.preset : has("release") ? "release" : "dev";
        if (!IsProjectName(preset) || !has(preset)) {
            return Fail("no preset \"" + preset + "\" in " + presets_file);
        }
        // A build folder of its own: the editor's goes on being what it is.
        const std::string build_folder = (fs::path(project_.GetPath(project_.build)) / ("release_" + preset)).string();
        say_("building " + target + " (preset " + preset + ")");
        BuildRunner builder;
        builder.Start(project_.folder, build_folder, preset, target);
        while (builder.IsRunning()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        const bool built = builder.GetState() == BuildRunner::State::Succeeded;
        if (!Take(builder.GetMessages()) || !built) {
            return report_.error.empty() ? Fail("the build failed: " + GetTail(builder.GetOutput())) : false;
        }
        const std::string inside = GetInside(project_.GetPath(project_.build), project_.GetPath(project_.game));
        program_ = fs::path(build_folder) / inside;
        std::error_code ec;
        if (inside.empty() || !fs::exists(program_, ec)) {
            return Fail("the build made no " + (inside.empty() ? project_.game : program_.string()));
        }
        report_.configuration = FindCacheValue(build_folder, "CMAKE_BUILD_TYPE");
        if (report_.configuration == "Debug") {
            Warn("the program is a Debug build: it is slow and runs only where Visual Studio is (docs, project.md, Release)");
        }
        return true;
    }

    bool ListLevels() {
        const std::string levels = project_.GetPath(project_.levels);
        std::error_code ec;
        if (fs::is_directory(levels, ec)) {
            for (const auto& file : fs::recursive_directory_iterator(levels, ec)) {
                const std::string path = file.path().string();
                if (file.is_regular_file() && EndsWith(path, ".level") && !EndsWith(path, ".play.level")) {
                    levels_.push_back(GetInside(project_.folder, path));
                }
            }
        }
        const std::string start = GetInside(project_.folder, project_.GetPath(project_.start_level));
        if (!start.empty() && std::find(levels_.begin(), levels_.end(), start) == levels_.end()) {
            levels_.push_back(start);
        }
        std::sort(levels_.begin(), levels_.end());
        for (const std::string& level : levels_) {
            std::string text;
            if (!ReadFileText(project_.GetPath(level), text)) {
                return Fail("cannot read " + project_.GetPath(level));
            }
            for (const std::string& world : FindLines(text, "world")) {
                worlds_.insert(world);
            }
            // What a level names beside itself may lie outside the levels folder.
            for (const char* word : {"render_settings", "strokes", "nav_mesh"}) {
                for (const std::string& named : FindLines(text, word)) {
                    const std::string path = (fs::path(project_.GetPath(level)).parent_path() / named).lexically_normal().string();
                    const std::string inside = GetInside(project_.folder, path);
                    if (inside.empty() || !fs::exists(path, ec)) {
                        return Fail(level + ": " + word + " " + named + (inside.empty() ? " is outside the project's folder" : " is not there"));
                    }
                    beside_.insert(inside);
                }
            }
        }
        return true;
    }

    // Plays each level without a window: the states they come to, and what the game complains of.
    bool Play(const fs::path& program, const fs::path& project, std::vector<ReleaseLevel>& played, std::set<std::string>& said) {
        for (const std::string& level : levels_) {
            std::string output;
            const std::string line = Quoted(program.string()) + " --headless --ticks " + std::to_string(std::max(1, settings_.test_ticks)) + " --project " +
                                     Quoted(project.string()) + " --level " + Quoted((project.parent_path() / level).lexically_normal().string());
            const int code = RunProgram(line, program.parent_path().string(), output, kPlaySeconds);
            const size_t at = output.find("state_hash=");
            if (code != 0 || at == std::string::npos) {
                return Fail(level + " does not play in " + program.string() + (code == -2 ? " (stopped after 20 minutes)" : " (exit code " + std::to_string(code) + ")") + ": " +
                            GetTail(output));
            }
            played.push_back({level, output.substr(at + 11, 16)});
            std::istringstream stream(output);
            for (std::string text; std::getline(stream, text);) {
                while (!text.empty() && text.back() == '\r') {
                    text.pop_back();
                }
                if (text.compare(0, project_.name.size() + 2, project_.name + ": ") == 0) {
                    said.insert(level + ": " + text);
                }
            }
        }
        return true;
    }

    // The lands of the levels, cooked here when missing or out of date: a game only reads its land.
    bool CookLands() {
        const std::string folder = project_.GetPath(project_.land);
        for (const std::string& name : levels_) {
            std::string text;
            if (!ReadFileText(project_.GetPath(name), text) || FindLines(text, "world").empty()) {
                continue;
            }
            // The level's own lines: entity blocks (the scene's) are left out, as nested as they come.
            std::string own;
            int depth = 0;
            std::istringstream lines(text);
            for (std::string line; std::getline(lines, line);) {
                std::istringstream words(line);
                std::string word;
                words >> word;
                if (word == "entity") {
                    ++depth;
                } else if (word == "end" && depth > 0) {
                    --depth;
                } else if (depth == 0) {
                    own += line + "\n";
                }
            }
            Level level;
            std::string error;
            if (!ParseLevel(own, level, error, GetLevelLandWords())) {
                return Fail(name + ": " + error);
            }
            level.folder = fs::path(project_.GetPath(name)).parent_path().string();
            if (!IsLevelLandCooked(level, folder)) {
                say_("cooking the land of " + name);
            }
            bool cooked = false;
            if (!CookLevelLand(level, folder, cooked, error)) {
                return Fail(name + ": its land: " + error);
            }
        }
        return true;
    }

    bool PlayWhereItWasBuilt() {
        if (!settings_.test && worlds_.empty()) {
            return true;
        }
        say_("playing " + std::to_string(levels_.size()) + (levels_.size() == 1 ? " level" : " levels") + " where it was built");
        if (!Play(program_, project_.path, played_, said_)) {
            return false;
        }
        for (const std::string& line : said_) {
            Warn(line);
        }
        return true;
    }

    bool CopyOne(const fs::path& from, const fs::path& to) {
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
        return !ec || Fail("cannot copy " + from.string() + " to " + to.string() + ": " + ec.message());
    }

    bool CopyAll(const fs::path& from, const fs::path& to) {
        std::error_code ec;
        if (!fs::is_directory(from, ec)) {
            return true;
        }
        for (const auto& file : fs::recursive_directory_iterator(from, ec)) {
            if (file.is_regular_file() && file.path().filename().string().find(".play.") == std::string::npos && !CopyOne(file.path(), to / file.path().lexically_relative(from))) {
                return false;
            }
        }
        return true;
    }

    bool CopyDlls() {
        const fs::path from = program_.parent_path();
        std::vector<fs::path> look = {program_};
        std::set<std::string> seen;
        std::error_code ec;
        while (!look.empty()) {
            const fs::path file = look.back();
            look.pop_back();
            for (const std::string& name : ListImports(file)) {
                // Windows' own and the compiler's runtime are not beside the program.
                if (fs::exists(from / name, ec) && seen.insert(name).second) {
                    if (!CopyOne(from / name, part_ / name)) {
                        return false;
                    }
                    look.push_back(from / name);
                }
            }
        }
        return true;
    }

    // What the asset list and the shaders folder name, not what else lies in the cooked folder.
    bool Pack() {
        const fs::path cooked = project_.GetPath(project_.cooked);
        std::set<std::string> names(shaders_.begin(), shaders_.end());
        for (const AssetEntry& entry : assets_.entries) {
            names.insert(entry.name);
        }
        std::error_code ec;
        if (names.empty() || !fs::is_directory(cooked, ec)) {
            return true;
        }
        say_("packing assets");
        packing_ = fs::path(folder_.string() + ".cooked");
        fs::remove_all(packing_, ec);
        fs::create_directories(packing_, ec);
        int files = 0;
        for (const auto& file : fs::recursive_directory_iterator(cooked, ec)) {
            if (!file.is_regular_file()) {
                continue;
            }
            const std::string name = file.path().lexically_relative(cooked).generic_string();
            bool wanted = name.compare(0, 16, "shared_textures/") == 0;
            for (size_t dot = name.find('.'); !wanted && dot != std::string::npos; dot = name.find('.', dot + 1)) {
                wanted = names.count(name.substr(0, dot)) != 0;
            }
            if (!wanted) {
                continue;
            }
            std::error_code linked;
            fs::create_directories((packing_ / name).parent_path(), ec);
            fs::create_hard_link(file.path(), packing_ / name, linked);
            if (linked && !CopyOne(file.path(), packing_ / name)) {
                return false;
            }
            ++files;
        }
        std::string error;
        return files == 0 || PackAssets(packing_.string().c_str(), (part_ / "cooked.pak").string().c_str(), error) || Fail(error);
    }

    bool PutTogether() {
        say_("putting the release together");
        std::error_code ec;
        fs::create_directories(part_, ec);
        // The project's file first: it marks the folder as ours.
        Project shipped;
        shipped.name = project_.name;
        shipped.title = project_.title;
        shipped.version = project_.version;
        shipped.company = project_.company;
        shipped.start_level = GetInside(project_.folder, project_.GetPath(project_.start_level));
        shipped.levels = GetInside(project_.folder, project_.GetPath(project_.levels));
        shipped.prefabs = GetInside(project_.folder, project_.GetPath(project_.prefabs));
        shipped.materials = GetInside(project_.folder, project_.GetPath(project_.materials));
        for (std::string* not_shipped : {&shipped.icon, &shipped.release_files, &shipped.shaders, &shipped.asset_list, &shipped.asset_sources, &shipped.build}) {
            not_shipped->clear();
        }
        std::ofstream(part_ / (project_.name + ".poligon"), std::ios::binary) << WriteProject(shipped);
        const fs::path program = part_ / program_.filename();
        if (!CopyOne(program_, program) || !CopyDlls()) {
            return false;
        }
        if (!MakeWindowsProgram(program)) {
            return Fail("cannot write " + program.string());
        }
        for (const std::string& folder : {shipped.levels, shipped.prefabs, shipped.materials}) {
            if (!folder.empty() && !CopyAll(project_.GetPath(folder), part_ / folder)) {
                return false;
            }
        }
        // The game's user interface (documents, styles, pictures, fonts, texts) as it is, beside the program.
        if (fs::is_directory(project_.GetPath("ui"), ec) && !CopyAll(project_.GetPath("ui"), part_ / "ui")) {
            return false;
        }
        if (!shipped.start_level.empty()) {
            beside_.insert(shipped.start_level);
        }
        for (const std::string& file : beside_) {
            if (!CopyOne(project_.GetPath(file), part_ / file)) {
                return false;
            }
        }
        const std::string bindings = project_.GetPath(project_.bindings);
        if (!bindings.empty() && fs::exists(bindings, ec) && !CopyOne(bindings, part_ / shipped.bindings)) {
            return false;
        }
        // The levels' cooked lands, without what they were made from.
        const fs::path land = project_.GetPath(project_.land);
        for (const std::string& world : worlds_) {
            if (!CopyOne(land / (world + ".pworld"), part_ / shipped.land / (world + ".pworld")) || !CopyAll(land / world, part_ / shipped.land / world)) {
                return false;
            }
        }
        return Pack() && CopyTexts();
    }

    // Licenses, how to start it, what the project adds.
    bool CopyTexts() {
        std::error_code ec;
        const fs::path package = FindPoligonPackage(settings_.program);
        if (package.empty() || !fs::is_directory(package / "licenses", ec)) {
            Warn("no license texts of Poligon and its libraries were found: add them before the game is given away");
        } else if (!CopyAll(package / "licenses", part_ / "licenses")) {
            return false;
        }
        for (const char* name : {"LICENSE", "THIRD_PARTY_LICENSES.md"}) {
            const fs::path to = part_ / "licenses" / (std::strcmp(name, "LICENSE") == 0 ? "poligon.txt" : name);
            if (!package.empty() && fs::exists(package / name, ec) && !CopyOne(package / name, to)) {
                return false;
            }
        }
        std::ofstream(part_ / "README.txt", std::ios::binary)
            << project_.GetTitle() << " " << project_.version << "\r\n\r\nStart " << program_.filename().string()
            << ". Needs Windows 10 or 11 (x64), a graphics card with Direct3D 12 and the Microsoft Visual C++\r\n"
               "Redistributable for Visual Studio 2015-2022 (x64): https://aka.ms/vs/17/release/vc_redist.x64.exe\r\n\r\n"
               "Made with Poligon. The licenses of what is inside are in licenses\\.\r\n";
        return project_.release_files.empty() || CopyAll(project_.GetPath(project_.release_files), part_);
    }

    std::set<std::string> ListFiles(std::uint64_t& bytes) const {
        std::set<std::string> files;
        std::error_code ec;
        bytes = 0;
        for (const auto& file : fs::recursive_directory_iterator(part_, ec)) {
            if (file.is_regular_file()) {
                files.insert(file.path().lexically_relative(part_).generic_string());
                bytes += file.file_size(ec);
            }
        }
        return files;
    }

    bool PlayRelease() {
        std::uint64_t bytes = 0;
        const std::set<std::string> files = ListFiles(bytes);
        report_.files = static_cast<int>(files.size());
        report_.bytes = bytes;
        if (!settings_.test) {
            return true;
        }
        say_("playing the release");
        std::vector<ReleaseLevel> played;
        std::set<std::string> said;
        if (!Play(part_ / program_.filename(), part_ / (project_.name + ".poligon"), played, said)) {
            return false;
        }
        for (size_t i = 0; i < played.size(); ++i) {
            if (played[i].state_hash != played_[i].state_hash) {
                return Fail(played[i].name + " plays otherwise in the release: state " + played[i].state_hash + " instead of " + played_[i].state_hash);
            }
        }
        for (const std::string& line : said) {
            if (said_.count(line) == 0) {
                return Fail("only the release says: " + line);
            }
        }
        for (const std::string& file : ListFiles(bytes)) {
            if (files.count(file) == 0) {
                return Fail("the release made " + file + " when it was played: what it needed was missing or out of date");
            }
        }
        report_.levels = played;
        return true;
    }

    bool Finish() {
        std::error_code ec;
        const fs::path old(folder_.string() + ".old");
        fs::remove_all(old, ec);
        ec.clear();
        // Renamed, not deleted: a game that is running keeps its folder, whole.
        if (fs::exists(folder_, ec)) {
            fs::rename(folder_, old, ec);
        }
        if (!ec) {
            fs::rename(part_, folder_, ec);
        }
        if (ec) {
            return Fail("cannot replace " + folder_.string() + " (is the game running?): " + ec.message());
        }
        fs::remove_all(old, ec);
        // For reading crash reports; not for players.
        const fs::path symbols = fs::path(program_).replace_extension(".pdb");
        if (fs::exists(symbols, ec)) {
            fs::copy_file(symbols, folder_.string() + ".pdb", fs::copy_options::overwrite_existing, ec);
        }
        report_.folder = folder_.string();
        report_.program = (folder_ / program_.filename()).string();
        if (settings_.zip) {
            say_("packing the archive");
            // Windows 10's own tar writes zip archives.
            const std::string archive = folder_.string() + ".zip";
            fs::remove(archive, ec);
            char system[MAX_PATH] = {};
            GetSystemDirectoryA(system, MAX_PATH);
            std::string output;
            const std::string line = Quoted(std::string(system) + "\\tar.exe") + " -a -c -f " + Quoted(archive) + " -C " + Quoted(folder_.parent_path().string()) + " " +
                                     Quoted(folder_.filename().string());
            if (RunProgram(line, "", output) != 0) {
                return Fail("the archive was not made: " + output);
            }
            report_.archive = archive;
        }
        return true;
    }

    const ReleaseSettings& settings_;
    const std::function<void(const std::string&)>& say_;
    ReleaseReport& report_;
    Project project_;
    AssetList assets_;
    std::vector<std::string> shaders_;
    fs::path folder_;
    fs::path part_;
    fs::path packing_;
    bool ours_ = false;  // part_ may be deleted
    fs::path program_;
    std::vector<std::string> levels_;  // from the project's folder, as beside_
    std::set<std::string> worlds_;
    std::set<std::string> beside_;
    std::vector<ReleaseLevel> played_;
    std::set<std::string> said_;
};

} // namespace

bool MakeRelease(const ReleaseSettings& settings, const std::function<void(const std::string&)>& say, ReleaseReport& report) {
    report = ReleaseReport();
    return ReleaseMaker(settings, say, report).Make();
}

std::string ReleaseReportToJson(const ReleaseReport& report) {
    JsonWriter json;
    json.BeginObject().Key("ok").Bool(report.ok).Key("error").Text(report.error).Key("folder").Text(report.folder).Key("program").Text(report.program);
    json.Key("archive").Text(report.archive).Key("version").Text(report.version).Key("configuration").Text(report.configuration);
    json.Key("files").Integer(report.files).Key("bytes").Integer(static_cast<long long>(report.bytes));
    json.Key("levels").BeginArray();
    for (const ReleaseLevel& level : report.levels) {
        json.BeginObject().Key("name").Text(level.name).Key("state_hash").Text(level.state_hash).EndObject();
    }
    json.EndArray().Key("warnings").Texts(report.warnings).Key("errors").BeginArray();
    for (const ReleaseMessage& message : report.messages) {
        if (message.is_error) {
            json.BeginObject().Key("file").Text(message.file).Key("line").Integer(message.line).Key("column").Integer(message.column);
            json.Key("code").Text(message.code).Key("text").Text(message.text).EndObject();
        }
    }
    json.EndArray().EndObject();
    return json.GetText();
}

bool SetProjectLine(const std::string& project_file, const std::string& word, const std::string& value, std::string& error) {
    std::string text;
    if (!ReadFileText(project_file, text)) {
        error = "cannot open " + project_file;
        return false;
    }
    if (value.find_first_of("\r\n") != std::string::npos) {
        error = "a value is one line";
        return false;
    }
    std::string out;
    bool written = value.empty();
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t start = line.find_first_not_of(" \t");
        const size_t after = start == std::string::npos ? start : start + word.size();
        const bool is_it = start != std::string::npos && after < line.size() && line.compare(start, word.size(), word) == 0 && (line[after] == ' ' || line[after] == '\t');
        if (!is_it) {
            out += line + "\n";
        } else if (!written) {
            out += word + " " + value + "\n";
            written = true;
        }
    }
    if (!written) {
        out += word + " " + value + "\n";
    }
    Project project;
    if (!ParseProject(out, project, error)) {
        return false;
    }
    std::ofstream file(project_file, std::ios::binary);
    file << out;
    if (!file) {
        error = "cannot write " + project_file;
        return false;
    }
    return true;
}

} // namespace poligon
