// Cooking a level's land (poligon/world/level_land.h): the slow part, the cache of generated lands and
// the cooked world. Tool side (poligon_world_build): a game only reads what was cooked.
#include <filesystem>

#include "poligon/world/land.h"
#include "poligon/world/level_land.h"
#include "poligon/world/terrain_generator.h"

namespace poligon {

namespace {

std::string CacheFolder(const std::string& folder) {
    std::filesystem::path path(folder);
    if (!path.has_filename()) {
        path = path.parent_path();  // "land/" is "land"
    }
    return path.string() + "_cache";
}

} // namespace

bool GenerateLevelTerrain(const Level& level, const std::string& folder, std::string& error, const std::atomic<bool>* stop) {
    TerrainMaps maps;
    bool generated = false;
    if (!CheckLevelLand(level, error)) {
        return false;
    }
    // Land from heights is read when it is cooked, in seconds: nothing to make beforehand.
    return level.land_source == LevelLandSource::Heights || LoadOrGenerateTerrain(level.terrain, CacheFolder(folder).c_str(), maps, generated, error, stop);
}

std::uint64_t GetLevelLandCacheSize(const std::string& folder) {
    std::uint64_t bytes = 0;
    std::error_code ec;
    for (const auto& file : std::filesystem::directory_iterator(CacheFolder(folder), ec)) {
        bytes += file.is_regular_file(ec) ? static_cast<std::uint64_t>(file.file_size(ec)) : 0;
    }
    return bytes;
}

std::uint64_t ClearLevelLandCache(const Level& level, const std::string& folder) {
    std::uint64_t bytes = 0;
    std::error_code ec;
    const std::filesystem::path own = std::filesystem::path(GetTerrainCacheFile(level.terrain, CacheFolder(folder).c_str())).filename();
    std::vector<std::filesystem::path> others;
    for (const auto& file : std::filesystem::directory_iterator(CacheFolder(folder), ec)) {
        if (file.is_regular_file(ec) && file.path().filename() != own && file.path().extension() == own.extension()) {
            others.push_back(file.path());
        }
    }
    for (const std::filesystem::path& file : others) {
        const std::uintmax_t size = std::filesystem::file_size(file, ec);
        if (std::filesystem::remove(file, ec)) {
            bytes += static_cast<std::uint64_t>(size);
        }
    }
    return bytes;
}

bool CookLevelLand(const Level& level, const std::string& folder, bool& cooked, std::string& error) {
    std::vector<GroundLayer> layers;
    std::vector<PlantRule> rules;
    cooked = false;
    return CheckLevelLand(level, error) && ReadLevelLand(level, layers, rules, error) &&
           CookLevelWorld(level, layers, folder.c_str(), CacheFolder(folder).c_str(), cooked, error);
}

} // namespace poligon
