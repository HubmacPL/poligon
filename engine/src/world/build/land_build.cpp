// Land cut from whole maps and cooked (poligon/world/land.h): what every source of land gives (the terrain
// generator, an import, a height map) goes this way into patches. Tool side (poligon_world_build).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "../terrain/land_internal.h"
#include "poligon/core/fatal_error.h"
#include "poligon/assets/assets.h"
#include "poligon/world/land.h"
#include "poligon/world/land_color_build.h"
#include "poligon/world/land_import.h"

namespace poligon {

using land_internal::KeptPatches;

struct LandFromMaps::Impl {
    const TerrainMaps* maps = nullptr;
    std::vector<TerrainLayerRule> rules;
    std::uint32_t weight_seed = 0;
    LandInfo info;
    KeptPatches kept;
};

LandFromMaps::LandFromMaps(const TerrainMaps& maps, double patch_size, const glm::dvec3& world_origin, const TerrainLayerRule* rules,
                           int rule_count, std::uint32_t weight_seed, float background_spacing, int kept_patches)
    : impl_(std::make_unique<Impl>()) {
    const HeightMap& height = maps.height;
    const double map_points = patch_size / static_cast<double>(maps.map_spacing);
    if (height.IsEmpty() || patch_size <= 0.0 || map_points != std::floor(map_points) ||
        patch_size / static_cast<double>(height.spacing) != std::floor(patch_size / static_cast<double>(height.spacing)) ||
        rule_count < 0 || rule_count > kMaxTerrainWeightLayers || (rule_count > 0 && rules == nullptr)) {
        FatalError("LandFromMaps: needs maps, a patch size that is a whole number of height and map points, and 0 to 8 rules");
    }
    const int step = static_cast<int>(std::lround(background_spacing / height.spacing));
    if (step < 1 || std::fabs(static_cast<float>(step) * height.spacing - background_spacing) > 1e-3f) {
        FatalError("LandFromMaps: the background spacing must be a whole multiple of the height spacing");
    }
    Impl& impl = *impl_;
    impl.maps = &maps;
    impl.rules.assign(rules, rules + rule_count);
    impl.weight_seed = weight_seed;
    impl.kept.capacity = std::max(kept_patches, 1);
    LandInfo& info = impl.info;
    info.grid.patch_size = patch_size;
    info.grid.origin = {0.0, 0.0};
    info.size_x = height.GetSizeX();
    info.size_z = height.GetSizeZ();
    info.grid.patch_count_x = static_cast<int>(std::ceil(static_cast<double>(info.size_x) / patch_size));
    info.grid.patch_count_z = static_cast<int>(std::ceil(static_cast<double>(info.size_z) / patch_size));
    info.world_origin = world_origin;
    info.spacing = height.spacing;
    info.map_spacing = maps.map_spacing;
    info.lakes = maps.lakes;
    info.rivers = maps.rivers;
    info.map_names = maps.ListMaps();
    info.background = MakeCoarseHeightMap(height, step);
    info.occlusion_floor = MakeOcclusionFloor(height, step);
    info.has_lake_viewpoint = FindLakeViewpoint(maps, kLandViewpointEyeHeight, info.lake_viewpoint);
    if (rule_count > 0) {
        // The whole land's weights, at the background's points (the last ones repeat the edge).
        Image whole[2];
        MakeTerrainLayerWeights(maps, rules, rule_count, weight_seed, whole);
        const int map_step = static_cast<int>(std::lround(background_spacing / maps.map_spacing));
        for (int i = 0; i < 2; ++i) {
            Image& image = info.background_weights[i];
            image = MakeSolidImage(info.background.width, info.background.depth, 0, 0, 0, 0);
            for (int z = 0; z < image.height; ++z) {
                const int from_z = std::min(z * map_step, whole[i].height - 1);
                for (int x = 0; x < image.width; ++x) {
                    const int from_x = std::min(x * map_step, whole[i].width - 1);
                    const size_t from = (static_cast<size_t>(from_z) * static_cast<size_t>(whole[i].width) + static_cast<size_t>(from_x)) * 4;
                    const size_t to = (static_cast<size_t>(z) * static_cast<size_t>(image.width) + static_cast<size_t>(x)) * 4;
                    std::copy(whole[i].pixels.begin() + static_cast<std::ptrdiff_t>(from),
                              whole[i].pixels.begin() + static_cast<std::ptrdiff_t>(from + 4),
                              image.pixels.begin() + static_cast<std::ptrdiff_t>(to));
                }
            }
        }
    }
}

LandFromMaps::~LandFromMaps() = default;

const LandInfo& LandFromMaps::GetInfo() const {
    return impl_->info;
}

LandPatch LandFromMaps::CutPatch(PatchCoord patch) const {
    const Impl& impl = *impl_;
    const LandInfo& info = impl.info;
    const float size = static_cast<float>(info.grid.patch_size);
    const glm::vec2 low(static_cast<float>(patch.x) * size, static_cast<float>(patch.z) * size);
    const glm::vec2 high(std::min(low.x + size, info.size_x), std::min(low.y + size, info.size_z));
    LandPatch land;
    land.patch = patch;
    land.maps = CutTerrainMaps(*impl.maps, low, high, kLandPatchMargin);
    if (!impl.rules.empty()) {
        // Weights over the window give the whole land's weights; the patch's points are cut
        // out, and beyond the land's far edges the edge repeats (as the whole land's would).
        Image window[2];
        MakeTerrainLayerWeights(land.maps, impl.rules.data(), static_cast<int>(impl.rules.size()), impl.weight_seed, window);
        const int points = static_cast<int>(std::lround(size / info.map_spacing)) + 1;
        const int first_x = static_cast<int>(std::lround(low.x / info.map_spacing)) - land.maps.map_first_x;
        const int first_z = static_cast<int>(std::lround(low.y / info.map_spacing)) - land.maps.map_first_z;
        for (int i = 0; i < 2; ++i) {
            land.weights[i] = MakeSolidImage(points, points, 0, 0, 0, 0);
            for (int z = 0; z < points; ++z) {
                const int from_z = std::min(first_z + z, land.maps.map_depth - 1);
                for (int x = 0; x < points; ++x) {
                    const int from_x = std::min(first_x + x, land.maps.map_width - 1);
                    const size_t from = (static_cast<size_t>(from_z) * static_cast<size_t>(window[i].width) + static_cast<size_t>(from_x)) * 4;
                    const size_t to = (static_cast<size_t>(z) * static_cast<size_t>(points) + static_cast<size_t>(x)) * 4;
                    std::copy(window[i].pixels.begin() + static_cast<std::ptrdiff_t>(from),
                              window[i].pixels.begin() + static_cast<std::ptrdiff_t>(from + 4),
                              land.weights[i].pixels.begin() + static_cast<std::ptrdiff_t>(to));
                }
            }
        }
    }
    return land;
}

std::shared_ptr<const LandPatch> LandFromMaps::FindPatch(PatchCoord patch) const {
    return impl_->kept.Find(patch);
}

std::shared_ptr<const LandPatch> LandFromMaps::GetPatch(PatchCoord patch) {
    if (std::shared_ptr<const LandPatch> found = impl_->kept.Find(patch)) {
        return found;
    }
    return impl_->kept.Keep(std::make_shared<const LandPatch>(CutPatch(patch)));
}

bool CookLand(const LandFromMaps& land, const std::string& name, std::uint64_t settings_hash, const char* cooked_folder,
              std::string& error) {
    return land_internal::CookPatches(land.GetInfo(), [&land](PatchCoord patch) { return land.CutPatch(patch); }, name, settings_hash,
                                      cooked_folder, error);
}

namespace {

bool CookLevelPatches(const Level& level, const std::vector<GroundLayer>& layers, const char* cooked_folder, const char* terrain_cache,
                      bool& cooked, std::string& error) {
    cooked = false;
    if (level.world.empty()) {
        error = "the level names no streamed world";
        return false;
    }
    if (IsLevelWorldCooked(level, layers, cooked_folder)) {
        return true;
    }
    const std::uint64_t hash = HashLevelWorld(level, layers);
    // What the level's source gives; everything after is the same for every source.
    TerrainMaps maps;
    bool generated = false;
    if (level.land_source == LevelLandSource::Heights ? !LoadLevelLandHeights(level, maps, error)
                                                       : !LoadOrGenerateTerrain(level.terrain, terrain_cache, maps, generated, error)) {
        return false;
    }
    std::vector<TerrainLayerRule> rules;
    for (const GroundLayer& layer : layers) {
        rules.push_back(layer.rule);
    }
    const LandFromMaps land(maps, level.world_patch_size, glm::dvec3(0.0), rules.data(), static_cast<int>(rules.size()), 1u,
                            level.world_background_spacing);
    if (!CookLand(land, level.world, hash, cooked_folder, error)) {
        return false;
    }
    cooked = true;
    return true;
}

} // namespace

bool CookLevelWorld(const Level& level, const std::vector<GroundLayer>& layers, const char* cooked_folder, const char* terrain_cache,
                    bool& cooked, std::string& error) {
    if (!CookLevelPatches(level, layers, cooked_folder, terrain_cache, cooked, error)) {
        return false;
    }
    // The land's color (land_color_build.h), cut by the patches as they are cooked: cooked again only when it changed.
    if (!HasLevelColor(level)) {
        std::error_code ec;
        std::filesystem::remove(std::filesystem::path(cooked_folder) / GetLandColorInfoFile(level.world), ec);  // none is read
        return true;
    }
    AssetLibrary files;
    if (!files.Open(cooked_folder, error)) {
        return false;
    }
    const LandFromFiles land(files, level.world, level.world_origin);
    if (!land.IsOpen()) {
        error = land.GetError();
        return false;
    }
    bool colored = false;
    if (!CookLandColor(level, land.GetInfo(), cooked_folder, colored, error)) {
        return false;
    }
    cooked = cooked || colored;
    return true;
}

} // namespace poligon
