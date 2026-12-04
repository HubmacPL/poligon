#include "poligon/world/level.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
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

bool SetLevelLandSetting(LevelLandHeights& land, const std::string& name, const std::vector<std::string>& values, std::string& error) {
    float number = 0.0f;
    const auto one_number = [&](float& into, bool positive) {
        if (values.size() != 1 || !ParseNumber(values[0], number) || (positive && !(number > 0.0f))) {
            error = "\"land." + name + "\" takes one number" + (positive ? " above zero" : "");
            return false;
        }
        into = number;
        return true;
    };
    const auto one_file = [&](std::string& into) {
        if (values.size() != 1) {
            error = "\"land." + name + "\" takes one file name";
            return false;
        }
        into = values[0];
        return true;
    };
    if (name == "size") {
        float x = 0.0f;
        float z = 0.0f;
        if ((values.size() != 1 && values.size() != 2) || !ParseNumber(values[0], x) || !(x > 0.0f) ||
            (values.size() == 2 && (!ParseNumber(values[1], z) || !(z > 0.0f)))) {
            error = "\"land.size\" takes meters along x and z, or one number for a square, above zero";
            return false;
        }
        land.size_x = x;
        land.size_z = values.size() == 2 ? z : x;
        return true;
    }
    if (name == "height" || name == "offset" || name == "scale") {
        return one_number(name == "height" ? land.height : name == "offset" ? land.offset : land.scale, false);
    }
    if (name == "water_bank") {
        float bank = 0.0f;
        if (!one_number(bank, false) || bank < 0.0f) {
            error = "\"land.water_bank\" takes meters, 0 or more";
            return false;
        }
        land.water_bank = bank;
        return true;
    }
    if (name == "water_bank_slope") {
        return one_number(land.water_bank_slope, true);
    }
    if (name == "spacing" || name == "map_spacing" || name == "water_depth" || name == "water_shore") {
        return one_number(name == "spacing" ? land.spacing : name == "map_spacing" ? land.map_spacing : name == "water_depth" ? land.water_depth : land.water_shore,
                          true);
    }
    if (name == "water_bed") {
        if (values.size() != 1 || (values[0] != "dish" && values[0] != "natural" && values[0] != "channel")) {
            error = "\"land.water_bed\" is dish, natural or channel";
            return false;
        }
        land.water_bed = values[0];
        return true;
    }
    if (name == "heights" || name == "water_mask" || name == "water") {
        std::string& file = name == "heights" ? land.heights : name == "water_mask" ? land.water_mask : land.water;
        if (values.empty()) {
            file.clear();  // windows and commands take a file away so
            return true;
        }
        return one_file(file);
    }
    if (name == "color") {
        if (values.empty()) {
            land.color.clear();
            return true;
        }
        return one_file(land.color);
    }
    if (name == "color_spacing" || name == "color_background") {
        return one_number(name == "color_spacing" ? land.color_spacing : land.color_background, true);
    }
    if (name == "color_tile") {
        if (values.size() == 1) {
            // Windows and commands take a tile away so.
            const auto gone = std::remove_if(land.color_tiles.begin(), land.color_tiles.end(), [&](const LevelLandColorTile& tile) { return tile.file == values[0]; });
            if (gone == land.color_tiles.end()) {
                error = "there is no color tile \"" + values[0] + "\"";
                return false;
            }
            land.color_tiles.erase(gone, land.color_tiles.end());
            return true;
        }
        LevelLandColorTile tile;
        if (values.size() != 5 || !ParseNumber(values[1], tile.x0) || !ParseNumber(values[2], tile.z0) || !ParseNumber(values[3], tile.x1) ||
            !ParseNumber(values[4], tile.z1) || !(tile.x1 > tile.x0) || !(tile.z1 > tile.z0)) {
            error = "\"land.color_tile\" takes a picture and its rectangle on the land: x0 z0 x1 z1 in meters, x1 above x0 and z1 above z0";
            return false;
        }
        tile.file = values[0];
        for (LevelLandColorTile& there : land.color_tiles) {
            if (there.file == tile.file) {
                there = tile;
                return true;
            }
        }
        land.color_tiles.push_back(tile);
        return true;
    }
    if (name == "raw") {
        float width = 0.0f;
        float depth = 0.0f;
        if (values.size() != 3 || !ParseNumber(values[0], width) || !ParseNumber(values[1], depth) || width < 2.0f || depth < 2.0f ||
            width != std::floor(width) || depth != std::floor(depth) || (values[2] != "u16" && values[2] != "f32")) {
            error = "\"land.raw\" takes the points along x and z (2 or more) and the format, u16 or f32";
            return false;
        }
        land.raw_width = static_cast<int>(width);
        land.raw_depth = static_cast<int>(depth);
        land.raw_format = values[2];
        return true;
    }
    if (name == "map") {
        if (values.size() == 1) {
            // Windows and commands take a map away so.
            const auto gone = std::remove_if(land.maps.begin(), land.maps.end(), [&](const LevelLandMask& mask) { return mask.name == values[0]; });
            if (gone == land.maps.end()) {
                error = "there is no map \"" + values[0] + "\"";
                return false;
            }
            land.maps.erase(gone, land.maps.end());
            return true;
        }
        if (values.size() != 2) {
            error = "\"land.map\" takes a map's name and a picture";
            return false;
        }
        for (const char c : values[0]) {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
                error = "a map's name takes letters, digits, _, - and ., not \"" + values[0] + "\"";
                return false;
            }
        }
        for (LevelLandMask& mask : land.maps) {
            if (mask.name == values[0]) {
                mask.file = values[1];
                return true;
            }
        }
        land.maps.push_back({values[0], values[1]});
        return true;
    }
    error = "\"land." + name + "\" is not a land setting";
    return false;
}

std::vector<std::pair<std::string, std::string>> GetLevelLandSettings(const LevelLandHeights& land) {
    const auto number = [](float value) {
        char text[40];
        std::snprintf(text, sizeof(text), "%.9g", static_cast<double>(value));
        return std::string(text);
    };
    std::vector<std::pair<std::string, std::string>> settings = {
        {"size", number(land.size_x) + " " + number(land.size_z)},
        {"height", number(land.height)},
        {"spacing", number(land.spacing)},
        {"map_spacing", number(land.map_spacing)},
        {"heights", land.heights},
        {"scale", number(land.scale)},
        {"offset", number(land.offset)},
        {"raw", land.raw_width > 0 ? std::to_string(land.raw_width) + " " + std::to_string(land.raw_depth) + " " + land.raw_format : std::string()},
        {"water_mask", land.water_mask},
        {"water", land.water},
        {"water_depth", number(land.water_depth)},
        {"water_shore", number(land.water_shore)},
        {"water_bed", land.water_bed},
        {"water_bank", number(land.water_bank)},
        {"water_bank_slope", number(land.water_bank_slope)},
        {"color", land.color},
        {"color_spacing", number(land.color_spacing)},
        {"color_background", number(land.color_background)}};
    for (const LevelLandMask& mask : land.maps) {
        settings.push_back({"map " + mask.name, mask.file});
    }
    for (const LevelLandColorTile& tile : land.color_tiles) {
        settings.push_back({"color_tile " + tile.file, number(tile.x0) + " " + number(tile.z0) + " " + number(tile.x1) + " " + number(tile.z1)});
    }
    return settings;
}

bool Level::ReadText(const std::string& name, std::string& text) const {
    const auto held = held_files.find(name);
    if (held != held_files.end()) {
        text = held->second;
        return true;
    }
    return !name.empty() && ReadFileText(GetPath(name), text);
}

std::string Level::GetPath(const std::string& relative) const {
    if (relative.empty() || folder.empty() || std::filesystem::path(relative).is_absolute()) {
        return relative;
    }
    return (std::filesystem::path(folder) / relative).lexically_normal().string();
}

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
        if (key == "land") {
            if (values.size() != 1 || (values[0] != "heights" && values[0] != "generator")) {
                return fail("\"land\" takes \"heights\" or \"generator\"");
            }
            parsed.land_source = values[0] == "heights" ? LevelLandSource::Heights : LevelLandSource::Generator;
        } else if (key.rfind("land.", 0) == 0) {
            std::string land_error;
            if (!SetLevelLandSetting(parsed.land, key.substr(5), values, land_error)) {
                return fail(land_error);
            }
        } else if (key.rfind("terrain.", 0) == 0) {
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
    std::error_code ec;
    level.folder = std::filesystem::absolute(path, ec).lexically_normal().parent_path().string();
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
    if (level.land_source == LevelLandSource::Heights) {
        // Only what differs from a plain flat land, but the size always.
        const LevelLandHeights& land = level.land;
        const LevelLandHeights plain;
        char text[160];
        file << "land heights\n";
        if (land.heights.empty()) {
            std::snprintf(text, sizeof(text), "land.size %.9g %.9g\n", static_cast<double>(land.size_x), static_cast<double>(land.size_z));
            file << text;
        }
        const auto number = [&](const char* name, float value, float plain_value) {
            if (value != plain_value) {
                std::snprintf(text, sizeof(text), "land.%s %.9g\n", name, static_cast<double>(value));
                file << text;
            }
        };
        number("height", land.height, plain.height);
        number("spacing", land.spacing, plain.spacing);
        number("map_spacing", land.map_spacing, plain.map_spacing);
        if (!land.heights.empty()) {
            file << "land.heights " << land.heights << '\n';
        }
        number("scale", land.scale, plain.scale);
        number("offset", land.offset, plain.offset);
        if (land.raw_width > 0) {
            file << "land.raw " << land.raw_width << ' ' << land.raw_depth << ' ' << land.raw_format << '\n';
        }
        for (const LevelLandMask& mask : land.maps) {
            file << "land.map " << mask.name << ' ' << mask.file << '\n';
        }
        if (!land.water_mask.empty()) {
            file << "land.water_mask " << land.water_mask << '\n';
        }
        if (!land.water.empty()) {
            file << "land.water " << land.water << '\n';
        }
        number("water_depth", land.water_depth, plain.water_depth);
        number("water_shore", land.water_shore, plain.water_shore);
        number("water_bank", land.water_bank, plain.water_bank);
        number("water_bank_slope", land.water_bank_slope, plain.water_bank_slope);
        if (land.water_bed != plain.water_bed) {
            file << "land.water_bed " << land.water_bed << '\n';
        }
    } else {
        for (const auto& [name, value] : GetTerrainGeneratorSettings(level.terrain)) {
            file << "terrain." << name << ' ' << value << '\n';
        }
    }
    // The land's color, whatever the land's source.
    {
        const LevelLandHeights& land = level.land;
        const LevelLandHeights plain;
        if (!land.color.empty()) {
            file << "land.color " << land.color << '\n';
        }
        for (const LevelLandColorTile& tile : land.color_tiles) {
            char text[256];
            std::snprintf(text, sizeof(text), " %.9g %.9g %.9g %.9g\n", static_cast<double>(tile.x0), static_cast<double>(tile.z0), static_cast<double>(tile.x1),
                          static_cast<double>(tile.z1));
            file << "land.color_tile " << tile.file << text;
        }
        if (!land.color.empty() || !land.color_tiles.empty()) {
            char text[160];
            if (land.color_spacing != plain.color_spacing) {
                std::snprintf(text, sizeof(text), "land.color_spacing %.9g\n", static_cast<double>(land.color_spacing));
                file << text;
            }
            if (land.color_background != plain.color_background) {
                std::snprintf(text, sizeof(text), "land.color_background %.9g\n", static_cast<double>(land.color_background));
                file << text;
            }
        }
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
