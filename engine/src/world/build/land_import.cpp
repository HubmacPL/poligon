// The general import of land (poligon/world/land_import.h). Tool side (poligon_world_build).
#include "poligon/world/land_import.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <sstream>

#include <stb_image.h>

#include "poligon/core/binary_io.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;

// The most points along a side: the whole land is held in memory while it is cooked.
constexpr int kMaxPoints = 16385;

std::string Lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

// A picture's first channel as numbers, and the largest value it can hold.
bool LoadPictureChannel(const std::string& path, int& width, int& depth, std::vector<float>& values, float& full, std::string& error) {
    int channels = 0;
    if (stbi_is_16_bit(path.c_str())) {
        stbi_us* pixels = stbi_load_16(path.c_str(), &width, &depth, &channels, 1);
        if (pixels == nullptr) {
            error = path + ": " + (stbi_failure_reason() != nullptr ? stbi_failure_reason() : "cannot read the picture");
            return false;
        }
        values.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(depth));
        stbi_image_free(pixels);
        full = 65535.0f;
        return true;
    }
    stbi_uc* pixels = stbi_load(path.c_str(), &width, &depth, &channels, 1);
    if (pixels == nullptr) {
        error = path + ": " + (stbi_failure_reason() != nullptr ? stbi_failure_reason() : "cannot read the picture");
        return false;
    }
    values.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(depth));
    stbi_image_free(pixels);
    full = 255.0f;
    return true;
}

// Two passes of a 3-4 chamfer: about the distance in points from each point to the nearest point
// where `is_source` holds (0 there). Points with no source anywhere get `far`.
std::vector<float> ChamferDistance(int width, int depth, const std::vector<std::uint8_t>& is_source, float far) {
    const float infinity = std::numeric_limits<float>::max();
    std::vector<float> distance(is_source.size());
    for (size_t i = 0; i < distance.size(); ++i) {
        distance[i] = is_source[i] != 0 ? 0.0f : infinity;
    }
    const auto at = [width](int x, int z) { return static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x); };
    const auto relax = [&](size_t i, int x, int z, float step) {
        if (x >= 0 && z >= 0 && x < width && z < depth && distance[at(x, z)] != infinity) {
            distance[i] = std::min(distance[i], distance[at(x, z)] + step);
        }
    };
    for (int z = 0; z < depth; ++z) {
        for (int x = 0; x < width; ++x) {
            const size_t i = at(x, z);
            relax(i, x - 1, z, 3.0f);
            relax(i, x - 1, z - 1, 4.0f);
            relax(i, x, z - 1, 3.0f);
            relax(i, x + 1, z - 1, 4.0f);
        }
    }
    for (int z = depth - 1; z >= 0; --z) {
        for (int x = width - 1; x >= 0; --x) {
            const size_t i = at(x, z);
            relax(i, x + 1, z, 3.0f);
            relax(i, x + 1, z + 1, 4.0f);
            relax(i, x, z + 1, 3.0f);
            relax(i, x - 1, z + 1, 4.0f);
        }
    }
    for (float& value : distance) {
        value = value == infinity ? far : value / 3.0f;
    }
    return distance;
}

bool IsWhole(double value) {
    return std::fabs(value - std::round(value)) < 1e-4;
}

} // namespace

bool ImportHeightMap(const std::string& path, const HeightFileSettings& settings, HeightMap& map, std::string& error) {
    map = HeightMap{};
    if (!(settings.spacing > 0.0f)) {
        error = "the spacing of heights must be above zero";
        return false;
    }
    const std::string ending = Lower(fs::path(path).extension().string());
    int width = 0;
    int depth = 0;
    std::vector<float> values;
    if (ending == ".tif" || ending == ".tiff") {
        TiffSamples samples;
        if (!LoadTiffSamples(path.c_str(), samples, error)) {
            return false;
        }
        width = samples.width;
        depth = samples.depth;
        values = std::move(samples.values);
    } else if (ending == ".png") {
        float full = 0.0f;
        if (!LoadPictureChannel(path, width, depth, values, full, error)) {
            return false;
        }
    } else {
        std::vector<std::uint8_t> bytes;
        if (!ReadFileBytes(path, bytes)) {
            error = "cannot open " + path;
            return false;
        }
        const bool is_float = settings.raw_format == "f32";
        if (!is_float && settings.raw_format != "u16") {
            error = "a raw file's format is u16 or f32, not \"" + settings.raw_format + "\"";
            return false;
        }
        const size_t value_size = is_float ? 4u : 2u;
        const size_t count = bytes.size() / value_size;
        width = settings.raw_width;
        depth = settings.raw_depth;
        if (width <= 0 || depth <= 0) {
            width = depth = static_cast<int>(std::lround(std::sqrt(static_cast<double>(count))));
        }
        if (bytes.size() % value_size != 0 || static_cast<size_t>(width) * static_cast<size_t>(depth) != count) {
            error = path + ": " + std::to_string(bytes.size()) + " bytes are not " +
                    (settings.raw_width > 0 ? std::to_string(width) + " x " + std::to_string(depth) : std::string("a square")) + " points of " +
                    settings.raw_format + " (land.raw gives the size)";
            return false;
        }
        values.resize(count);
        for (size_t i = 0; i < count; ++i) {
            if (is_float) {
                std::memcpy(&values[i], &bytes[i * 4u], 4u);
            } else {
                values[i] = static_cast<float>(static_cast<std::uint16_t>(bytes[i * 2u] | (bytes[i * 2u + 1u] << 8)));
            }
        }
    }
    if (width < 2 || depth < 2 || width > kMaxPoints || depth > kMaxPoints) {
        error = path + ": " + std::to_string(width) + " x " + std::to_string(depth) + " points; a land takes 2 to " + std::to_string(kMaxPoints) +
                " along each side (a larger one: a wider spacing)";
        return false;
    }
    map.width = width;
    map.depth = depth;
    map.spacing = settings.spacing;
    map.heights.resize(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        map.heights[i] = values[i] * settings.scale + settings.offset;
    }
    return true;
}

bool ImportMaskPicture(const std::string& path, int width, int depth, std::vector<float>& values, std::string& error) {
    int picture_width = 0;
    int picture_depth = 0;
    std::vector<float> pixels;
    float full = 1.0f;
    if (!LoadPictureChannel(path, picture_width, picture_depth, pixels, full, error)) {
        return false;
    }
    values.resize(static_cast<size_t>(width) * static_cast<size_t>(depth));
    for (int z = 0; z < depth; ++z) {
        const float fz = depth > 1 ? static_cast<float>(z) / static_cast<float>(depth - 1) * static_cast<float>(picture_depth - 1) : 0.0f;
        const int z0 = std::min(static_cast<int>(fz), std::max(picture_depth - 2, 0));
        const int z1 = std::min(z0 + 1, picture_depth - 1);
        const float tz = fz - static_cast<float>(z0);
        for (int x = 0; x < width; ++x) {
            const float fx = width > 1 ? static_cast<float>(x) / static_cast<float>(width - 1) * static_cast<float>(picture_width - 1) : 0.0f;
            const int x0 = std::min(static_cast<int>(fx), std::max(picture_width - 2, 0));
            const int x1 = std::min(x0 + 1, picture_width - 1);
            const float tx = fx - static_cast<float>(x0);
            const auto pixel = [&](int px, int pz) { return pixels[static_cast<size_t>(pz) * static_cast<size_t>(picture_width) + static_cast<size_t>(px)]; };
            const float value = glm::mix(glm::mix(pixel(x0, z0), pixel(x1, z0), tx), glm::mix(pixel(x0, z1), pixel(x1, z1), tx), tz);
            values[static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x)] = value / full;
        }
    }
    return true;
}

bool ParseWaterShapes(const std::string& text, std::vector<WaterShape>& shapes, std::string& error) {
    std::vector<WaterShape> parsed;
    std::istringstream stream(text);
    std::string line;
    int line_number = 0;
    bool header_seen = false;
    const auto fail = [&](const std::string& what) {
        error = "line " + std::to_string(line_number) + ": " + what;
        return false;
    };
    const auto finish = [&]() {
        if (!parsed.empty() && parsed.back().points.size() < 3) {
            return fail("a body of water needs at least three points");
        }
        return true;
    };
    while (std::getline(stream, line)) {
        ++line_number;
        const size_t hash = line.find('#');
        if (hash != std::string::npos) {
            line.resize(hash);
        }
        std::istringstream words(line);
        std::string key;
        if (!(words >> key)) {
            continue;
        }
        std::vector<std::string> values;
        for (std::string word; words >> word;) {
            values.push_back(word);
        }
        if (!header_seen) {
            if (key != "poligon-water" || values.size() != 1 || values[0] != "1") {
                return fail("the file must start with \"poligon-water 1\"");
            }
            header_seen = true;
            continue;
        }
        char* end = nullptr;
        if (key == "water") {
            if (!finish()) {
                return false;
            }
            WaterShape shape;
            if (values.size() == 1) {
                shape.level = std::strtof(values[0].c_str(), &end);
                if (*end != '\0' || !std::isfinite(shape.level)) {
                    return fail("\"water\" takes nothing or its level in meters");
                }
                shape.has_level = true;
            } else if (!values.empty()) {
                return fail("\"water\" takes nothing or its level in meters");
            }
            parsed.push_back(shape);
        } else if (key == "point") {
            if (parsed.empty()) {
                return fail("\"point\" before any \"water\"");
            }
            glm::vec2 point(0.0f);
            if (values.size() != 2 || (point.x = std::strtof(values[0].c_str(), &end), *end != '\0') ||
                (point.y = std::strtof(values[1].c_str(), &end), *end != '\0') || !std::isfinite(point.x + point.y)) {
                return fail("\"point\" takes x and z in meters");
            }
            parsed.back().points.push_back(point);
        } else {
            return fail("unknown word \"" + key + "\"");
        }
    }
    if (!header_seen) {
        error = "the file is empty";
        return false;
    }
    if (!finish()) {
        return false;
    }
    shapes = std::move(parsed);
    return true;
}

bool LoadWaterShapes(const std::string& path, std::vector<WaterShape>& shapes, std::string& error) {
    std::string text;
    if (!ReadFileText(path, text)) {
        error = "cannot open " + path;
        return false;
    }
    if (!ParseWaterShapes(text, shapes, error)) {
        error = path + ": " + error;
        return false;
    }
    return true;
}

void AddWater(TerrainMaps& maps, const std::vector<std::uint8_t>& water, const std::vector<float>& levels, const WaterSettings& settings) {
    HeightMap& height = maps.height;
    const int width = height.width;
    const int depth = height.depth;
    const auto at = [width](int x, int z) { return static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x); };
    // Joined pieces of water, numbered in the order they are met (row by row): the same input gives the same lakes.
    std::vector<int> piece(water.size(), -1);
    std::vector<float> piece_level;
    std::vector<size_t> stack;
    for (int z = 0; z < depth; ++z) {
        for (int x = 0; x < width; ++x) {
            if (water[at(x, z)] == 0 || piece[at(x, z)] >= 0) {
                continue;
            }
            const int number = static_cast<int>(piece_level.size());
            float given = std::numeric_limits<float>::infinity();
            float shore = std::numeric_limits<float>::infinity();
            float lowest = std::numeric_limits<float>::infinity();
            piece[at(x, z)] = number;
            stack.assign(1, at(x, z));
            while (!stack.empty()) {
                const size_t i = stack.back();
                stack.pop_back();
                const int px = static_cast<int>(i % static_cast<size_t>(width));
                const int pz = static_cast<int>(i / static_cast<size_t>(width));
                lowest = std::min(lowest, height.heights[i]);
                if (!levels.empty() && !std::isnan(levels[i])) {
                    given = std::min(given, levels[i]);
                }
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = px + dx;
                        const int nz = pz + dz;
                        if ((dx == 0 && dz == 0) || nx < 0 || nz < 0 || nx >= width || nz >= depth) {
                            continue;
                        }
                        const size_t n = at(nx, nz);
                        if (water[n] == 0) {
                            shore = std::min(shore, height.heights[n]);  // the ground around it
                        } else if (dx == 0 || dz == 0) {
                            if (piece[n] < 0) {
                                piece[n] = number;
                                stack.push_back(n);
                            }
                        }
                    }
                }
            }
            piece_level.push_back(std::isfinite(given) ? given : std::isfinite(shore) ? shore : lowest);
        }
    }
    if (piece_level.empty()) {
        return;
    }
    // The ground under the water dug down, deepening from the edge.
    const std::vector<float> to_shore = ChamferDistance(width, depth, [&]() {
        std::vector<std::uint8_t> land(water.size());
        for (size_t i = 0; i < water.size(); ++i) {
            land[i] = water[i] == 0 ? 1 : 0;
        }
        return land;
    }(), 1.0e9f);
    struct Sum {
        double x = 0.0;
        double z = 0.0;
        double count = 0.0;
        float bottom = std::numeric_limits<float>::infinity();
    };
    std::vector<Sum> sums(piece_level.size());
    for (int z = 0; z < depth; ++z) {
        for (int x = 0; x < width; ++x) {
            const size_t i = at(x, z);
            if (piece[i] < 0) {
                continue;
            }
            const float level = piece_level[static_cast<size_t>(piece[i])];
            const float t = std::clamp(to_shore[i] * height.spacing / std::max(settings.shore, 1e-3f), 0.0f, 1.0f);
            const float dig = std::max(settings.depth * t * t * (3.0f - 2.0f * t), 0.02f);
            height.heights[i] = std::min(height.heights[i], level - dig);
            Sum& sum = sums[static_cast<size_t>(piece[i])];
            sum.x += static_cast<double>(x) * static_cast<double>(height.spacing);
            sum.z += static_cast<double>(z) * static_cast<double>(height.spacing);
            sum.count += 1.0;
            sum.bottom = std::min(sum.bottom, height.heights[i]);
        }
    }
    maps.lakes.clear();
    for (size_t p = 0; p < sums.size(); ++p) {
        Lake lake;
        lake.center = glm::vec2(static_cast<float>(sums[p].x / sums[p].count), static_cast<float>(sums[p].z / sums[p].count));
        lake.level = piece_level[p];
        lake.area = static_cast<float>(sums[p].count) * height.spacing * height.spacing;
        lake.max_depth = piece_level[p] - sums[p].bottom;
        maps.lakes.push_back(lake);
    }
    // On the map grid: water where the nearest height point is water, then one point past the shore.
    const int map_width = maps.map_width;
    const int map_depth = maps.map_depth;
    const size_t map_count = static_cast<size_t>(map_width) * static_cast<size_t>(map_depth);
    std::vector<float> level(map_count, TerrainMaps::kNoWater);
    std::vector<std::uint8_t> wet(map_count, 0);
    for (int z = 0; z < map_depth; ++z) {
        for (int x = 0; x < map_width; ++x) {
            const int hx = std::clamp(static_cast<int>(std::lround(static_cast<float>(x) * maps.map_spacing / height.spacing)), 0, width - 1);
            const int hz = std::clamp(static_cast<int>(std::lround(static_cast<float>(z) * maps.map_spacing / height.spacing)), 0, depth - 1);
            const int number = piece[at(hx, hz)];
            if (number >= 0) {
                const size_t m = static_cast<size_t>(z) * static_cast<size_t>(map_width) + static_cast<size_t>(x);
                level[m] = piece_level[static_cast<size_t>(number)];
                wet[m] = 1;
            }
        }
    }
    maps.water_level = level;
    for (int z = 0; z < map_depth; ++z) {
        for (int x = 0; x < map_width; ++x) {
            const size_t m = static_cast<size_t>(z) * static_cast<size_t>(map_width) + static_cast<size_t>(x);
            if (wet[m] != 0) {
                continue;
            }
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    const int nz = z + dz;
                    if (nx >= 0 && nz >= 0 && nx < map_width && nz < map_depth) {
                        const size_t n = static_cast<size_t>(nz) * static_cast<size_t>(map_width) + static_cast<size_t>(nx);
                        if (wet[n] != 0 && (maps.water_level[m] == TerrainMaps::kNoWater || level[n] < maps.water_level[m])) {
                            maps.water_level[m] = level[n];
                        }
                    }
                }
            }
        }
    }
    maps.water_distance = ChamferDistance(map_width, map_depth, wet, TerrainMaps::kFarFromWater);
    for (float& meters : maps.water_distance) {
        meters = std::min(meters < TerrainMaps::kFarFromWater ? meters * maps.map_spacing : meters, TerrainMaps::kFarFromWater);
    }
}

bool LoadLevelLandHeights(const Level& level, TerrainMaps& maps, std::string& error) {
    maps = TerrainMaps{};
    const LevelLandHeights& land = level.land;
    if (!(land.spacing > 0.0f) || !(land.map_spacing > 0.0f) || !IsWhole(static_cast<double>(land.map_spacing / land.spacing))) {
        error = "land.map_spacing must be a whole multiple of land.spacing";
        return false;
    }
    HeightMap& height = maps.height;
    if (!land.heights.empty()) {
        HeightFileSettings file;
        file.spacing = land.spacing;
        file.scale = land.scale;
        file.offset = land.offset;
        file.raw_width = land.raw_width;
        file.raw_depth = land.raw_depth;
        file.raw_format = land.raw_format;
        if (!ImportHeightMap(level.GetPath(land.heights), file, height, error)) {
            return false;
        }
    } else {
        const double points_x = static_cast<double>(land.size_x / land.spacing);
        const double points_z = static_cast<double>(land.size_z / land.spacing);
        if (!IsWhole(points_x) || !IsWhole(points_z) || points_x + 1.0 > kMaxPoints || points_z + 1.0 > kMaxPoints) {
            error = "land.size must be a whole number of land.spacing, at most " + std::to_string(kMaxPoints - 1) + " of them";
            return false;
        }
        height.width = static_cast<int>(std::lround(points_x)) + 1;
        height.depth = static_cast<int>(std::lround(points_z)) + 1;
        height.spacing = land.spacing;
        height.heights.assign(static_cast<size_t>(height.width) * static_cast<size_t>(height.depth), land.height);
    }
    // The map grid over the whole land, also when there are no maps: rules read slope and height on it.
    const double map_x = static_cast<double>(height.GetSizeX() / land.map_spacing);
    const double map_z = static_cast<double>(height.GetSizeZ() / land.map_spacing);
    if (!IsWhole(map_x) || !IsWhole(map_z)) {
        error = "the land (" + std::to_string(height.GetSizeX()) + " x " + std::to_string(height.GetSizeZ()) +
                " m) is not a whole number of land.map_spacing";
        return false;
    }
    maps.map_spacing = land.map_spacing;
    maps.map_width = static_cast<int>(std::lround(map_x)) + 1;
    maps.map_depth = static_cast<int>(std::lround(map_z)) + 1;
    for (const LevelLandMask& mask : land.maps) {
        TerrainNamedMap map;
        map.name = mask.name;
        if (maps.FindMap(mask.name) != nullptr || !ImportMaskPicture(level.GetPath(mask.file), maps.map_width, maps.map_depth, map.values, error)) {
            if (error.empty()) {
                error = "land.map " + mask.name + " is there twice, or names a map of the generator";
            }
            return false;
        }
        maps.named_maps.push_back(std::move(map));
    }
    if (!land.water_mask.empty() || !land.water.empty()) {
        const size_t count = height.heights.size();
        std::vector<std::uint8_t> water(count, 0);
        std::vector<float> levels;
        if (!land.water_mask.empty()) {
            std::vector<float> mask;
            if (!ImportMaskPicture(level.GetPath(land.water_mask), height.width, height.depth, mask, error)) {
                return false;
            }
            for (size_t i = 0; i < count; ++i) {
                water[i] = mask[i] > 0.5f ? 1 : 0;
            }
        }
        if (!land.water.empty()) {
            std::vector<WaterShape> shapes;
            if (!LoadWaterShapes(level.GetPath(land.water), shapes, error)) {
                return false;
            }
            levels.assign(count, std::numeric_limits<float>::quiet_NaN());
            for (const WaterShape& shape : shapes) {
                glm::vec2 low = shape.points[0];
                glm::vec2 high = shape.points[0];
                for (const glm::vec2& point : shape.points) {
                    low = glm::min(low, point);
                    high = glm::max(high, point);
                }
                const int x0 = std::max(static_cast<int>(std::floor(low.x / height.spacing)), 0);
                const int z0 = std::max(static_cast<int>(std::floor(low.y / height.spacing)), 0);
                const int x1 = std::min(static_cast<int>(std::ceil(high.x / height.spacing)), height.width - 1);
                const int z1 = std::min(static_cast<int>(std::ceil(high.y / height.spacing)), height.depth - 1);
                for (int z = z0; z <= z1; ++z) {
                    const float pz = static_cast<float>(z) * height.spacing;
                    for (int x = x0; x <= x1; ++x) {
                        const float px = static_cast<float>(x) * height.spacing;
                        bool inside = false;
                        for (size_t a = 0, b = shape.points.size() - 1; a < shape.points.size(); b = a++) {
                            const glm::vec2& p = shape.points[a];
                            const glm::vec2& q = shape.points[b];
                            if ((p.y > pz) != (q.y > pz) && px < (q.x - p.x) * (pz - p.y) / (q.y - p.y) + p.x) {
                                inside = !inside;
                            }
                        }
                        if (inside) {
                            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(height.width) + static_cast<size_t>(x);
                            water[i] = 1;
                            if (shape.has_level) {
                                levels[i] = std::isnan(levels[i]) ? shape.level : std::min(levels[i], shape.level);
                            }
                        }
                    }
                }
            }
        }
        WaterSettings settings;
        settings.depth = land.water_depth;
        settings.shore = land.water_shore;
        AddWater(maps, water, levels, settings);
    }
    return true;
}

} // namespace poligon
