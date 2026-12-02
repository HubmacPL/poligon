#include "poligon/scene/project.h"

#include <algorithm>
#include <filesystem>
#include <sstream>
#include <utility>
#include <vector>

#include "poligon/core/binary_io.h"

namespace poligon {

namespace {

// The file's words and where their values go, in the order they are written.
std::vector<std::pair<const char*, std::string*>> ListWords(Project& project) {
    return {{"name", &project.name},
            {"engine", &project.engine},
            {"engine_folder", &project.engine_folder},
            {"start_level", &project.start_level},
            {"levels", &project.levels},
            {"prefabs", &project.prefabs},
            {"materials", &project.materials},
            {"shaders", &project.shaders},
            {"bindings", &project.bindings},
            {"asset_list", &project.asset_list},
            {"asset_sources", &project.asset_sources},
            {"cooked", &project.cooked},
            {"land", &project.land},
            {"game", &project.game},
            {"editor", &project.editor},
            {"module", &project.module},
            {"build", &project.build},
            {"title", &project.title},
            {"version", &project.version},
            {"company", &project.company},
            {"icon", &project.icon},
            {"release_files", &project.release_files}};
}

} // namespace

bool IsProjectName(const std::string& name) {
    if (name.empty() || (name[0] >= '0' && name[0] <= '9')) {
        return false;
    }
    for (const char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

bool IsProjectVersion(const std::string& version) {
    int numbers = 0;
    for (size_t start = 0; start <= version.size(); ++numbers) {
        const size_t end = std::min(version.find('.', start), version.size());
        if (end == start || end - start > 5 || version.find_first_not_of("0123456789", start) < end || std::stoi(version.substr(start, end - start)) > 65535) {
            return false;
        }
        start = end + 1;
    }
    return numbers <= 4;
}

bool IsEngineVersion(const std::string& version) {
    return IsProjectVersion(version) && std::count(version.begin(), version.end(), '.') == 2;
}

std::string Project::GetPath(const std::string& relative) const {
    if (relative.empty()) {
        return relative;
    }
    const std::filesystem::path given(relative);
    return given.is_absolute() ? relative : (std::filesystem::path(folder) / given).lexically_normal().string();
}

bool ParseProject(const std::string& text, Project& project, std::string& error) {
    Project parsed;
    std::istringstream stream(text);
    std::string line;
    int line_number = 0;
    bool header_seen = false;
    const auto fail = [&](const std::string& message) {
        error = "line " + std::to_string(line_number) + ": " + message;
        return false;
    };
    while (std::getline(stream, line)) {
        ++line_number;
        const size_t end = line.find_last_not_of(" \t\r");
        const size_t start = line.find_first_not_of(" \t");
        if (end == std::string::npos || line[start] == '#') {
            continue;
        }
        line = line.substr(start, end - start + 1);
        if (!header_seen) {
            if (line != "poligon-project 1") {
                return fail("the file must start with \"poligon-project 1\"");
            }
            header_seen = true;
            continue;
        }
        const size_t space = line.find_first_of(" \t");
        const std::string key = line.substr(0, space);
        if (space == std::string::npos) {
            return fail("\"" + key + "\" needs a value");
        }
        const std::string value = line.substr(line.find_first_not_of(" \t", space));
        bool known = false;
        for (const auto& [word, target] : ListWords(parsed)) {
            if (key == word) {
                *target = value;
                known = true;
            }
        }
        if (!known) {
            return fail("unknown word \"" + key + "\"");
        }
    }
    if (!header_seen) {
        error = "the file is empty";
        return false;
    }
    if (!IsProjectName(parsed.name)) {
        error = parsed.name.empty() ? "the project has no \"name\"" : "\"name\" takes letters, digits and _, not starting with a digit";
        return false;
    }
    if (!IsProjectVersion(parsed.version)) {
        error = "\"version\" takes one to four numbers up to 65535 with dots between them, not \"" + parsed.version + "\"";
        return false;
    }
    if (!parsed.engine.empty() && !IsEngineVersion(parsed.engine)) {
        error = "\"engine\" takes the engine's version, three numbers with dots between them, not \"" + parsed.engine + "\"";
        return false;
    }
    project = std::move(parsed);
    return true;
}

bool LoadProject(const std::string& path, Project& project, std::string& error) {
    std::string text;
    if (!ReadFileText(path, text)) {
        error = "cannot open " + path;
        return false;
    }
    if (!ParseProject(text, project, error)) {
        error = path + ": " + error;
        return false;
    }
    std::error_code ec;
    const std::filesystem::path absolute = std::filesystem::absolute(path, ec).lexically_normal();
    project.path = absolute.string();
    project.folder = absolute.parent_path().string();
    return true;
}

std::string WriteProject(const Project& project) {
    Project copy = project;
    std::string text = "poligon-project 1\n";
    for (const auto& [word, value] : ListWords(copy)) {
        if (!value->empty()) {
            text += std::string(word) + " " + *value + "\n";
        }
    }
    return text;
}

std::string FindProject(const std::string& folder, const std::string& file_name) {
    const std::filesystem::path name(file_name);
    if (name.is_absolute()) {
        return file_name;
    }
    std::error_code ec;
    std::filesystem::path current = std::filesystem::absolute(folder, ec).lexically_normal();
    for (int depth = 0; depth < 8; ++depth) {
        if (std::filesystem::is_regular_file(current / name, ec)) {
            return (current / name).string();
        }
        if (!current.has_parent_path() || current == current.parent_path()) {
            break;
        }
        current = current.parent_path();
    }
    return {};
}

} // namespace poligon
