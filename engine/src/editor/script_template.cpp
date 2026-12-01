// What a new script is made of. @NAME@ is its component's name, @FILE@ its files'.
#include "script_template.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace poligon {

namespace {

namespace fs = std::filesystem;

const char* const kHeader = R"(#pragma once

#include "poligon/scene/scene.h"

// @NAME@: a component (its values are saved in levels and shown in the editor) and the system that
// runs every tick on each entity that has it.
struct @NAME@ {
    float speed = 1.0f;
};

// Called by scripts.cpp: what the editor and levels know of it.
void Register@NAME@(poligon::Scene& scene);
// Called by scripts.cpp when the game starts: what it does.
void Create@NAME@Systems(poligon::Scene& scene);
)";

const char* const kSource = R"(#include "scripts/@FILE@.h"

void Register@NAME@(poligon::Scene& scene) {
    // Every member, or levels and the state dump do not have it.
    scene.GetWorld().component<@NAME@>("@NAME@").member("speed", &@NAME@::speed);
    scene.RegisterComponent<@NAME@>();
    // What else the entity must have, if it does: scene.RequireComponent("@NAME@", "CharacterController");
    scene.Describe("@NAME@", "What @NAME@ is for.");
    scene.Describe("@NAME@.speed", "Meters per second.", 0.0, 100.0);
}

void Create@NAME@Systems(poligon::Scene& scene) {
    scene.GetWorld()
        .system<poligon::Transform, const @NAME@>("@NAME@")
        .kind(flecs::OnUpdate)
        .each([](flecs::iter& it, size_t, poligon::Transform& transform, const @NAME@& script) {
            // Moves the entity along its own -Z, the way it faces.
            const glm::vec3 forward = transform.rotation * glm::vec3(0.0f, 0.0f, -1.0f);
            transform.position += glm::dvec3(forward * script.speed * it.delta_time());
        });
}
)";

const char* const kIncludeMark = "// New scripts' headers are added above this line.";
const char* const kRegisterMark = "// New scripts' components are added above this line.";
const char* const kSystemsMark = "// New scripts' systems are added above this line.";

std::string Fill(std::string text, const std::string& mark, const std::string& value) {
    for (size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at + value.size())) {
        text.replace(at, mark.size(), value);
    }
    return text;
}

// Puts a line before the line that holds the mark, indented as it.
bool InsertBefore(std::string& text, const std::string& mark, const std::string& line) {
    const size_t at = text.find(mark);
    if (at == std::string::npos) {
        return false;
    }
    const size_t start = text.rfind('\n', at) + 1;
    text.insert(start, text.substr(start, at - start) + line + "\n");
    return true;
}

} // namespace

std::string ScriptFileName(const std::string& name) {
    std::string file;
    for (size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        const bool begins_word = std::isupper(c) && i > 0 && (!std::isupper(static_cast<unsigned char>(name[i - 1])) ||
                                                               (i + 1 < name.size() && std::islower(static_cast<unsigned char>(name[i + 1]))));
        if (begins_word && file.back() != '_') {
            file += '_';
        }
        file += static_cast<char>(std::tolower(c));
    }
    return file;
}

bool CreateScript(const std::string& project_folder, const std::string& name, std::string& header, std::string& source, std::string& error) {
    bool good = !name.empty() && name[0] >= 'A' && name[0] <= 'Z';
    for (const char c : name) {
        good = good && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'));
    }
    if (!good) {
        error = "\"" + name + "\" cannot be a script's name: letters and digits, beginning with a capital (BlackBear)";
        return false;
    }
    const fs::path list_path = fs::path(project_folder) / "src" / "scripts.cpp";
    std::ifstream list_file(list_path, std::ios::binary);
    if (!list_file) {
        error = "there is no " + list_path.string() + ": the project was not made by this \"poligon new\"";
        return false;
    }
    std::ostringstream stream;
    stream << list_file.rdbuf();
    list_file.close();
    std::string list = stream.str();
    const std::string file = ScriptFileName(name);
    const fs::path folder = fs::path(project_folder) / "src" / "scripts";
    header = (folder / (file + ".h")).string();
    source = (folder / (file + ".cpp")).string();
    std::error_code ec;
    for (const std::string& path : {header, source}) {
        if (fs::exists(path, ec)) {
            error = path + " is there already";
            return false;
        }
    }
    if (list.find("Register" + name + "(") != std::string::npos) {
        error = list_path.string() + " has a " + name + " already";
        return false;
    }
    if (!InsertBefore(list, kIncludeMark, "#include \"scripts/" + file + ".h\"") || !InsertBefore(list, kRegisterMark, "Register" + name + "(scene);") ||
        !InsertBefore(list, kSystemsMark, "Create" + name + "Systems(scene);")) {
        error = list_path.string() + " has lost one of its lines \"... are added above this line.\"";
        return false;
    }
    fs::create_directories(folder, ec);
    const std::pair<std::string, std::string> files[] = {{header, Fill(Fill(kHeader, "@NAME@", name), "@FILE@", file)},
                                                         {source, Fill(Fill(kSource, "@NAME@", name), "@FILE@", file)},
                                                         {list_path.string(), list}};
    for (const auto& [path, text] : files) {
        std::ofstream out(path, std::ios::binary);
        out << text;
        out.flush();
        if (!out) {
            error = "cannot write " + path;
            return false;
        }
    }
    return true;
}

} // namespace poligon
