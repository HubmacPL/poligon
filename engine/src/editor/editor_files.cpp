// Files of the project deleted: to the recycle bin, and never one that something would miss unnoticed.
#include "editor_app.h"

#include <fstream>
#include <sstream>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <shellapi.h>

namespace poligon {

namespace {

namespace fs = std::filesystem;

// The path from a folder on, with /; empty when it is not in it.
std::string GetInside(const std::string& folder, const std::string& path) {
    if (folder.empty()) {
        return std::string();
    }
    std::error_code ec;
    const std::string relative = fs::weakly_canonical(path, ec).lexically_relative(fs::weakly_canonical(folder, ec)).generic_string();
    return relative.empty() || relative == "." || relative.rfind("..", 0) == 0 ? std::string() : relative;
}

bool IsSame(const std::string& a, const std::string& b) {
    std::error_code ec;
    return !a.empty() && !b.empty() && fs::weakly_canonical(a, ec) == fs::weakly_canonical(b, ec);
}

} // namespace

bool EditorApp::CanDelete(const std::string& path, std::string& error) const {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
        error = "there is no file " + path;
    } else if (GetInside(project_.folder, path).empty()) {
        error = "it is not in the project's folder";
    } else if (IsSame(path, project_.path)) {
        error = "it is the project's file";
    } else if (IsSame(path, document_.GetPath())) {
        error = "it is open: open another one first";
    } else if (!project_.start_level.empty() && IsSame(path, project_.GetPath(project_.start_level))) {
        error = "the game starts with it (the line \"start_level\" of " + project_.path + ")";
    } else {
        return true;
    }
    return false;
}

// Levels and prefabs (the one that is open as it is here), and the code that calls a script.
std::vector<std::string> EditorApp::FindUsers(const std::string& path) {
    std::vector<std::string> users;
    const std::string ending = fs::path(path).extension().string();
    const bool is_prefab = ending == ".prefab";
    const bool is_material = ending == ".material";
    std::error_code ec;
    if (ending == ".h" || ending == ".cpp") {
        const std::string include = "\"scripts/" + fs::path(path).stem().string() + ".h\"";
        const fs::path list = fs::path(project_.folder) / "src" / "scripts.cpp";
        std::ifstream file(list, std::ios::binary);
        std::ostringstream text;
        text << file.rdbuf();
        if (!GetInside((fs::path(project_.folder) / "src" / "scripts").string(), path).empty() && text.str().find(include) != std::string::npos) {
            users.push_back("src/scripts.cpp");
        }
        return users;
    }
    if (!is_prefab && !is_material) {
        return users;
    }
    std::string name = GetInside(is_prefab ? config_.prefab_folder : config_.material_folder, path);
    if (name.empty()) {
        return users;
    }
    name = name.substr(0, name.size() - ending.size());
    const auto uses = [&](const std::string& text) {
        std::istringstream lines(text);
        for (std::string line; std::getline(lines, line);) {
            std::istringstream words(line);
            std::string key;
            std::string value;
            words >> key >> value;
            if (value == name && (is_prefab ? key == "prefab" : key.rfind("MaterialOverride.material", 0) == 0)) {
                return true;
            }
        }
        return false;
    };
    // The open one entity by entity: what is written there is what would be missed.
    for (const flecs::entity entity : document_.GetScene().ListEntities()) {
        const std::string prefab = document_.GetScene().GetPrefab(entity);
        std::string text = is_prefab ? "prefab " + prefab : std::string();
        if (is_material && entity.has<MaterialOverride>()) {
            for (const std::string& line : document_.GetScene().GetComponentLines(entity, document_.GetWorld().component<MaterialOverride>().id(), true)) {
                text += line + "\n";
            }
        }
        if (uses(text)) {
            users.push_back(document_.GetEntityPath(entity) + " (here)");
        }
    }
    const auto look_in = [&](const std::string& file_path) {
        if (IsSame(file_path, document_.GetPath()) || IsSame(file_path, path)) {
            return;
        }
        std::ifstream file(file_path, std::ios::binary);
        std::ostringstream text;
        text << file.rdbuf();
        if (uses(text.str())) {
            const std::string inside = GetInside(project_.folder, file_path);
            users.push_back(inside.empty() ? file_path : inside);
        }
    };
    for (const std::string& level : levels_) {
        look_in(LevelPath(level + ".level"));
    }
    for (const std::string& prefab : prefabs_) {
        look_in((fs::path(config_.prefab_folder) / (prefab + ".prefab")).string());
    }
    return users;
}

bool EditorApp::MoveToRecycleBin(const std::string& path) {
    std::error_code ec;
    std::wstring from = fs::absolute(path, ec).lexically_normal().wstring();
    from.push_back(L'\0');  // a list of files, which ends with an empty one
    SHFILEOPSTRUCTW operation{};
    operation.wFunc = FO_DELETE;
    operation.pFrom = from.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    return SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted && !fs::exists(path, ec);
}

} // namespace poligon
