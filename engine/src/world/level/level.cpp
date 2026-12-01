#include "poligon/world/level.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "poligon/core/binary_io.h"
#include "poligon/world/water.h"

namespace poligon {

namespace {

bool ParseNumber(const std::string& text, float& value) {
    char* end = nullptr;
    value = std::strtof(text.c_str(), &end);
    return !text.empty() && *end == '\0' && std::isfinite(value);
}

// World positions are double (see poligon/core/math.h).
bool ParseNumber(const std::string& text, double& value) {
    char* end = nullptr;
    value = std::strtod(text.c_str(), &end);
    return !text.empty() && *end == '\0' && std::isfinite(value);
}

} // namespace

bool ParseLevel(const std::string& text, Level& level, std::string& error, const std::vector<std::string>& other_line_prefixes) {
    Level parsed;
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
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream words(line);
        std::string key;
        if (!(words >> key) || key[0] == '#') {
            continue;
        }
        std::vector<std::string> values;
        for (std::string word; words >> word;) {
            values.push_back(word);
        }
        if (!header_seen) {
            if (key != "poligon-level" || values.size() != 1 || values[0] != "1") {
                return fail("the file must start with \"poligon-level 1\"");
            }
            header_seen = true;
            continue;
        }
        if (key.rfind("terrain.", 0) == 0) {
            if (values.size() != 1 || !SetTerrainGeneratorSetting(parsed.terrain, key.substr(8), values[0])) {
                return fail("\"" + key + "\" is not a terrain setting with one number");
            }
        } else if (key.rfind("water.", 0) == 0) {
            if (!SetWaterMaterialSetting(parsed.water, key.substr(6), values)) {
                return fail("\"" + key + "\" is not a water setting with the right numbers");
            }
        } else if (key == "render_settings") {
            if (values.size() != 1) {
                return fail("\"render_settings\" takes one file name");
            }
            parsed.render_settings = values[0];
        } else if (key == "world") {
            if (values.size() != 1) {
                return fail("\"world\" takes the name of a cooked world");
            }
            parsed.world = values[0];
        } else if (key == "navmesh") {
            if (values.size() != 1) {
                return fail("\"navmesh\" takes one file name");
            }
            parsed.nav_mesh = values[0];
        } else if (key == "strokes") {
            if (values.size() != 1) {
                return fail("\"strokes\" takes one file name");
            }
            parsed.strokes = values[0];
        } else if (key == "world.patch_size" || key == "world.background_spacing") {
            double value = -1.0;
            if (values.size() != 1 || !ParseNumber(values[0], value) || !(value > 0.0)) {
                return fail("\"" + key + "\" takes one number above zero");
            }
            if (key == "world.patch_size") {
                parsed.world_patch_size = value;
            } else {
                parsed.world_background_spacing = static_cast<float>(value);
            }
        } else if (key == "world.origin") {
            if (values.size() != 3 || !ParseNumber(values[0], parsed.world_origin.x) || !ParseNumber(values[1], parsed.world_origin.y) ||
                !ParseNumber(values[2], parsed.world_origin.z)) {
                return fail("\"world.origin\" takes x, y and z in meters");
            }
        } else if (key == "player_start") {
            double x = 0.0;
            double z = 0.0;
            float turn = 0.0f;
            if (values.size() == 1 && values[0] == "lake") {
                parsed.start_at_lake = true;
            } else if (values.size() == 3 && ParseNumber(values[0], x) && ParseNumber(values[1], z) && ParseNumber(values[2], turn)) {
                parsed.start_at_lake = false;
                parsed.start_position = {x, z};
                parsed.start_turn_degrees = turn;
            } else {
                return fail("\"player_start\" takes \"lake\" or x, z and a turn in degrees");
            }
        } else if (key == "object") {
            LevelObject object;
            if (values.size() != 5 || !ParseNumber(values[1], object.position.x) || !ParseNumber(values[2], object.position.y) ||
                !ParseNumber(values[3], object.turn_degrees) || !ParseNumber(values[4], object.scale) || object.scale <= 0.0f) {
                return fail("\"object\" takes an asset name, x, z, a turn in degrees and a scale above 0");
            }
            object.asset = values[0];
            parsed.objects.push_back(object);
        } else if (std::find(other_line_prefixes.begin(), other_line_prefixes.end(), key) != other_line_prefixes.end()) {
            parsed.other_lines.emplace_back(line_number, line);
        } else {
            return fail("unknown word \"" + key + "\"");
        }
    }
    if (!header_seen) {
        error = "the file is empty";
        return false;
    }
    level = std::move(parsed);
    return true;
}

bool LoadLevel(const char* path, Level& level, std::string& error, const std::vector<std::string>& other_line_prefixes) {
    std::string text;
    if (!ReadFileText(path, text)) {
        error = std::string("cannot open ") + path;
        return false;
    }
    if (!ParseLevel(text, level, error, other_line_prefixes)) {
        error = std::string(path) + ": " + error;
        return false;
    }
    return true;
}

bool SaveLevel(const char* path, const Level& level) {
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    file << WriteLevel(level);
    return static_cast<bool>(file);
}

std::string WriteLevel(const Level& level) {
    std::ostringstream file;
    file << "poligon-level 1\n\n# The land\n";
    for (const auto& [name, value] : GetTerrainGeneratorSettings(level.terrain)) {
        file << "terrain." << name << ' ' << value << '\n';
    }
    if (!level.render_settings.empty()) {
        file << "\nrender_settings " << level.render_settings << '\n';
    }
    if (!level.world.empty()) {
        char text[128];
        std::snprintf(text, sizeof(text), "world.patch_size %.17g\nworld.background_spacing %.9g\n", level.world_patch_size,
                      static_cast<double>(level.world_background_spacing));
        file << "\n# The streamed world\nworld " << level.world << '\n' << text;
        if (level.world_origin != glm::dvec3(0.0)) {
            std::snprintf(text, sizeof(text), "world.origin %.17g %.17g %.17g\n", level.world_origin.x, level.world_origin.y, level.world_origin.z);
            file << text;
        }
    }
    if (!level.nav_mesh.empty()) {
        file << "\nnavmesh " << level.nav_mesh << '\n';
    }
    if (!level.strokes.empty()) {
        file << "strokes " << level.strokes << '\n';
    }
    const std::vector<std::pair<std::string, std::string>> plain = GetWaterMaterialSettings(WaterMaterial{});
    const std::vector<std::pair<std::string, std::string>> water = GetWaterMaterialSettings(level.water);
    bool water_begun = false;
    for (size_t i = 0; i < water.size(); ++i) {
        if (water[i].second != plain[i].second) {
            file << (water_begun ? "" : "\n# The water's look\n") << "water." << water[i].first << ' ' << water[i].second << '\n';
            water_begun = true;
        }
    }
    file << "\n# Where the player starts\n";
    if (level.start_at_lake) {
        file << "player_start lake\n";
    } else {
        char text[128];
        std::snprintf(text, sizeof(text), "player_start %.17g %.17g %.9g\n", level.start_position.x, level.start_position.y,
                      static_cast<double>(level.start_turn_degrees));
        file << text;
    }
    if (!level.objects.empty()) {
        file << "\n# Things put by hand\n";
        for (const LevelObject& object : level.objects) {
            char text[256];
            std::snprintf(text, sizeof(text), "object %s %.9g %.9g %.9g %.9g\n", object.asset.c_str(),
                          static_cast<double>(object.position.x), static_cast<double>(object.position.y),
                          static_cast<double>(object.turn_degrees), static_cast<double>(object.scale));
            file << text;
        }
    }
    if (!level.other_lines.empty()) {
        file << '\n';
        for (const auto& [line_number, text] : level.other_lines) {
            file << text << '\n';
        }
    }
    return file.str();
}

} // namespace poligon
