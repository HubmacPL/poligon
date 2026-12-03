// The terrain generator (poligon/world/terrain_generator.h): the whole simulation, the lake viewpoint
// and the cache of generated land. Tool side (poligon_world_build): a released game reads cooked land.
#include "poligon/world/terrain_generator.h"

#include <cstdlib>

#include "generator_internal.h"

namespace poligon {

namespace terrain_generator_internal {

namespace {
thread_local const std::atomic<bool>* t_stop = nullptr;
} // namespace

bool IsStopped() {
    return t_stop != nullptr && t_stop->load();
}

// The flag of one GenerateTerrain.
struct StopScope {
    explicit StopScope(const std::atomic<bool>* stop) { t_stop = stop; }
    ~StopScope() { t_stop = nullptr; }
};

void ValidateSettings(const TerrainGeneratorSettings& s) {
    const auto multiple = [&](float value) {
        const double ratio = value / s.spacing;
        return value >= s.spacing && std::fabs(ratio - std::round(ratio)) < 1e-4;
    };
    if (s.spacing <= 0.0f || s.size < 64.0f * s.coarse_spacing || !multiple(s.coarse_spacing) || !multiple(s.map_spacing)) {
        FatalError("GenerateTerrain: needs spacing > 0, coarse and map spacing as whole multiples of it, and a size of at least 64 coarse steps");
    }
    const auto divides = [&](float value) {
        const double steps = s.size / value;
        return std::fabs(steps - std::round(steps)) < 1e-4;
    };
    if (!divides(s.spacing) || !divides(s.coarse_spacing) || !divides(s.map_spacing)) {
        FatalError("GenerateTerrain: the size must be a whole number of every spacing");
    }
    if ((s.outlet_edges & 15) == 0) {
        FatalError("GenerateTerrain: at least one outlet edge is needed, or rivers would have nowhere to go");
    }
    if (s.erosion_steps < 0 || s.thermal_iterations < 0 || s.relief <= 0.0f) {
        FatalError("GenerateTerrain: step counts must not be negative and the relief must be above zero");
    }
}

} // namespace terrain_generator_internal

using namespace terrain_generator_internal;


bool GenerateTerrain(const TerrainGeneratorSettings& settings, TerrainMaps& maps, const std::atomic<bool>* stop) {
    ValidateSettings(settings);
    const StopScope scope(stop);
    CoarseResult coarse;
    SimulateLargeScale(settings, coarse);
    if (IsStopped()) {
        return false;
    }

    maps = TerrainMaps{};
    maps.map_spacing = settings.map_spacing;
    maps.map_width = static_cast<int>(std::lround(settings.size / settings.map_spacing)) + 1;
    maps.map_depth = maps.map_width;
    FineState fine;
    fine.deposited.assign(static_cast<size_t>(maps.map_width) * static_cast<size_t>(maps.map_depth), 0.0f);
    fine.eroded.assign(fine.deposited.size(), 0.0f);
    BuildFineLand(settings, coarse, fine);
    ThermalErosion(settings, maps.map_width, settings.thermal_iterations, fine);
    DropletErosion(settings, maps.map_width, fine);
    // A few more slides settle the sharp edges raindrops leave.
    ThermalErosion(settings, maps.map_width, std::min(settings.thermal_iterations, 4), fine);
    if (IsStopped()) {
        return false;
    }
    BuildMaps(settings, coarse, fine, maps);

    maps.height.width = fine.width;
    maps.height.depth = fine.width;
    maps.height.spacing = settings.spacing;
    maps.height.heights = std::move(fine.heights);
    return true;
}

bool FindLakeViewpoint(const TerrainMaps& maps, float eye_height, LakeViewpoint& viewpoint) {
    const HeightMap& map = maps.height;
    viewpoint = LakeViewpoint{};
    viewpoint.position = glm::vec2(map.GetSizeX() * 0.5f, map.GetSizeZ() * 0.5f);
    for (size_t i = 0; i < maps.lakes.size(); ++i) {
        if (viewpoint.lake < 0 || maps.lakes[i].area > maps.lakes[static_cast<size_t>(viewpoint.lake)].area) {
            viewpoint.lake = static_cast<int>(i);
        }
    }
    if (viewpoint.lake < 0) {
        return false;
    }
    const Lake& lake = maps.lakes[static_cast<size_t>(viewpoint.lake)];
    float best_score = -1.0e30f;
    bool found = false;
    const float margin = 300.0f;
    for (float radius = 150.0f; radius <= 500.0f; radius += 50.0f) {
        for (int step = 0; step < 72; ++step) {
            const float angle = static_cast<float>(step) * 0.0872665f;
            const glm::vec2 place = lake.center + radius * glm::vec2(std::cos(angle), std::sin(angle));
            if (place.x < margin || place.y < margin || place.x > map.GetSizeX() - margin || place.y > map.GetSizeZ() - margin) {
                continue;
            }
            if (maps.Sample(maps.water_distance, place.x, place.y) < 30.0f || map.GetSlopeDegrees(place.x, place.y) > 12.0f) {
                continue;
            }
            const float above = map.GetHeight(place.x, place.y) - lake.level;
            if (above < 6.0f) {
                continue;
            }
            // The line from the eye to the lake's middle must stay above the ground.
            const glm::vec3 eye(place.x, map.GetHeight(place.x, place.y) + eye_height, place.y);
            const glm::vec3 target(lake.center.x, lake.level, lake.center.y);
            bool seen = true;
            for (int sample = 1; sample < 64 && seen; ++sample) {
                const glm::vec3 point = glm::mix(eye, target, static_cast<float>(sample) / 64.0f);
                seen = map.GetHeight(point.x, point.z) < point.y - 0.3f;
            }
            if (!seen) {
                continue;
            }
            const float score = std::min(above, 40.0f) - radius * 0.02f;
            if (score > best_score) {
                best_score = score;
                viewpoint.position = place;
                found = true;
            }
        }
    }
    if (!found) {
        return false;
    }
    viewpoint.direction = glm::normalize(lake.center - viewpoint.position);
    viewpoint.distance = glm::length(lake.center - viewpoint.position);
    viewpoint.yaw_degrees = glm::degrees(std::atan2(-viewpoint.direction.x, -viewpoint.direction.y));
    return true;
}

bool SaveTerrainMaps(const char* path, const TerrainMaps& maps) {
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    char header[256];
    std::snprintf(header, sizeof(header), "poligon-terrain-maps 1 %d %d %.9g %d %d %.9g %d\n", maps.height.width,
                  maps.height.depth, static_cast<double>(maps.height.spacing), maps.map_width, maps.map_depth,
                  static_cast<double>(maps.map_spacing), static_cast<int>(maps.lakes.size()));
    file << header;
    const auto write = [&file](const std::vector<float>& values) {
        file.write(reinterpret_cast<const char*>(values.data()), static_cast<std::streamsize>(values.size() * sizeof(float)));
    };
    write(maps.height.heights);
    for (const std::vector<float>* map :
         {&maps.water_level, &maps.flow, &maps.moisture, &maps.sediment, &maps.rock, &maps.water_distance}) {
        write(*map);
    }
    for (const Lake& lake : maps.lakes) {
        const float values[5] = {lake.center.x, lake.center.y, lake.level, lake.area, lake.max_depth};
        file.write(reinterpret_cast<const char*>(values), sizeof(values));
    }
    return static_cast<bool>(file);
}

bool LoadTerrainMaps(const char* path, TerrainMaps& maps, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = std::string("cannot open ") + path;
        return false;
    }
    std::string line;
    std::getline(file, line);
    TerrainMaps loaded;
    int version = 0;
    int lake_count = 0;
    double spacing = 0.0;
    double map_spacing = 0.0;
    std::istringstream header(line);
    std::string magic;
    header >> magic >> version >> loaded.height.width >> loaded.height.depth >> spacing >> loaded.map_width >>
        loaded.map_depth >> map_spacing >> lake_count;
    if (!header || magic != "poligon-terrain-maps" || version != 1 || loaded.height.width < 2 || loaded.height.depth < 2 || loaded.map_width < 2 ||
        loaded.map_depth < 2 || lake_count < 0) {
        error = std::string(path) + ": not a poligon terrain maps file";
        return false;
    }
    loaded.height.spacing = static_cast<float>(spacing);
    loaded.map_spacing = static_cast<float>(map_spacing);
    const auto read = [&file](std::vector<float>& values, size_t count) {
        values.resize(count);
        file.read(reinterpret_cast<char*>(values.data()), static_cast<std::streamsize>(count * sizeof(float)));
    };
    read(loaded.height.heights, static_cast<size_t>(loaded.height.width) * static_cast<size_t>(loaded.height.depth));
    const size_t map_count = static_cast<size_t>(loaded.map_width) * static_cast<size_t>(loaded.map_depth);
    for (std::vector<float>* map : {&loaded.water_level, &loaded.flow, &loaded.moisture, &loaded.sediment, &loaded.rock,
                                    &loaded.water_distance}) {
        read(*map, map_count);
    }
    for (int i = 0; i < lake_count; ++i) {
        float values[5] = {};
        file.read(reinterpret_cast<char*>(values), sizeof(values));
        Lake lake;
        lake.center = glm::vec2(values[0], values[1]);
        lake.level = values[2];
        lake.area = values[3];
        lake.max_depth = values[4];
        loaded.lakes.push_back(lake);
    }
    if (!file) {
        error = std::string(path) + ": the file is shorter than its header says";
        return false;
    }
    maps = std::move(loaded);
    return true;
}

std::string GetTerrainCacheFile(const TerrainGeneratorSettings& settings, const char* cache_directory) {
    char name[64];
    std::snprintf(name, sizeof(name), "terrain_%016llx.bin", static_cast<unsigned long long>(HashTerrainGeneratorSettings(settings)));
    return (std::filesystem::path(cache_directory) / name).string();
}

bool LoadOrGenerateTerrain(const TerrainGeneratorSettings& settings, const char* cache_directory, TerrainMaps& maps,
                           bool& generated, std::string& error, const std::atomic<bool>* stop) {
    const std::filesystem::path path = GetTerrainCacheFile(settings, cache_directory);
    std::string load_error;
    if (std::filesystem::exists(path) && LoadTerrainMaps(path.string().c_str(), maps, load_error)) {
        generated = false;
        return true;
    }
    if (!GenerateTerrain(settings, maps, stop)) {
        error = "stopped";
        return false;
    }
    generated = true;
    std::error_code ignored;
    std::filesystem::create_directories(cache_directory, ignored);
    if (!SaveTerrainMaps(path.string().c_str(), maps)) {
        error = "cannot write " + path.string();
        return false;
    }
    return true;
}

} // namespace poligon
