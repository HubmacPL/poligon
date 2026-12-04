#include "poligon/world/land.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <list>
#include <string>
#include <utility>

#include "poligon/core/binary_io.h"
#include "poligon/core/fatal_error.h"
#include "poligon/core/worker.h"
#include "poligon/world/land_strokes.h"
#include "poligon/world/water_shapes.h"
#include "land_internal.h"

namespace poligon {

using land_internal::KeptPatches;

HeightMap MakeCoarseHeightMap(const HeightMap& map, int step) {
    if (map.IsEmpty() || step < 1) {
        FatalError("MakeCoarseHeightMap: needs a map and a step of at least 1");
    }
    HeightMap coarse;
    coarse.spacing = map.spacing * static_cast<float>(step);
    // The last point lies at or beyond the map's far edge, where heights are those of the edge.
    coarse.width = (map.width - 2) / step + 2;
    coarse.depth = (map.depth - 2) / step + 2;
    coarse.heights.resize(static_cast<size_t>(coarse.width) * static_cast<size_t>(coarse.depth));
    for (int z = 0; z < coarse.depth; ++z) {
        for (int x = 0; x < coarse.width; ++x) {
            const int source_x = std::min(x * step, map.width - 1);
            const int source_z = std::min(z * step, map.depth - 1);
            coarse.heights[static_cast<size_t>(z) * static_cast<size_t>(coarse.width) + static_cast<size_t>(x)] =
                map.heights[static_cast<size_t>(source_z) * static_cast<size_t>(map.width) + static_cast<size_t>(source_x)];
        }
    }
    return coarse;
}

HeightMap MakeOcclusionFloor(const HeightMap& map, int step) {
    HeightMap floor = MakeCoarseHeightMap(map, step);
    // Lowest over each row's runs first, then over the columns of those: separable.
    std::vector<float> rows(static_cast<size_t>(map.depth) * static_cast<size_t>(floor.width));
    for (int z = 0; z < map.depth; ++z) {
        for (int x = 0; x < floor.width; ++x) {
            const int from = std::max(x * step - step, 0);
            const int to = std::min(x * step + step, map.width - 1);
            float lowest = map.heights[static_cast<size_t>(z) * static_cast<size_t>(map.width) + static_cast<size_t>(from)];
            for (int i = from + 1; i <= to; ++i) {
                lowest = std::min(lowest, map.heights[static_cast<size_t>(z) * static_cast<size_t>(map.width) + static_cast<size_t>(i)]);
            }
            rows[static_cast<size_t>(z) * static_cast<size_t>(floor.width) + static_cast<size_t>(x)] = lowest;
        }
    }
    for (int z = 0; z < floor.depth; ++z) {
        const int from = std::max(z * step - step, 0);
        const int to = std::min(z * step + step, map.depth - 1);
        for (int x = 0; x < floor.width; ++x) {
            float lowest = rows[static_cast<size_t>(from) * static_cast<size_t>(floor.width) + static_cast<size_t>(x)];
            for (int i = from + 1; i <= to; ++i) {
                lowest = std::min(lowest, rows[static_cast<size_t>(i) * static_cast<size_t>(floor.width) + static_cast<size_t>(x)]);
            }
            floor.heights[static_cast<size_t>(z) * static_cast<size_t>(floor.width) + static_cast<size_t>(x)] = lowest;
        }
    }
    return floor;
}

struct LandFromHeightMap::Impl {
    const HeightMap* map = nullptr;
    const PatchGroundSource* ground = nullptr;
    LandInfo info;
    KeptPatches kept;
};

LandFromHeightMap::LandFromHeightMap(const HeightMap& map, double patch_size, const glm::dvec3& world_origin,
                                     const PatchGroundSource* ground, float ground_spacing, float background_spacing, int kept_patches)
    : impl_(std::make_unique<Impl>()) {
    const double height_points = patch_size / static_cast<double>(map.spacing);
    const double ground_points = ground_spacing > 0.0f ? patch_size / static_cast<double>(ground_spacing) : 0.5;
    if (map.IsEmpty() || patch_size <= 0.0 || height_points != std::floor(height_points) || ground_points != std::floor(ground_points)) {
        FatalError("LandFromHeightMap: needs heights and a patch size that is a whole number of height and ground points");
    }
    const int step = static_cast<int>(std::lround(background_spacing / map.spacing));
    if (step < 1 || std::fabs(static_cast<float>(step) * map.spacing - background_spacing) > 1e-3f) {
        FatalError("LandFromHeightMap: the background spacing must be a whole multiple of the height spacing");
    }
    Impl& impl = *impl_;
    impl.map = &map;
    impl.ground = ground;
    impl.kept.capacity = std::max(kept_patches, 1);
    LandInfo& info = impl.info;
    info.grid.patch_size = patch_size;
    info.grid.origin = {0.0, 0.0};
    info.size_x = map.GetSizeX();
    info.size_z = map.GetSizeZ();
    info.grid.patch_count_x = static_cast<int>(std::ceil(static_cast<double>(info.size_x) / patch_size));
    info.grid.patch_count_z = static_cast<int>(std::ceil(static_cast<double>(info.size_z) / patch_size));
    info.world_origin = world_origin;
    info.spacing = map.spacing;
    info.map_spacing = ground_spacing;
    info.background = MakeCoarseHeightMap(map, step);
    info.occlusion_floor = MakeOcclusionFloor(map, step);
}

LandFromHeightMap::~LandFromHeightMap() = default;

const LandInfo& LandFromHeightMap::GetInfo() const {
    return impl_->info;
}

LandPatch LandFromHeightMap::CutPatch(PatchCoord patch) const {
    const Impl& impl = *impl_;
    const LandInfo& info = impl.info;
    const HeightMap& map = *impl.map;
    const float size = static_cast<float>(info.grid.patch_size);
    const glm::vec2 low(static_cast<float>(patch.x) * size, static_cast<float>(patch.z) * size);
    const glm::vec2 high(std::min(low.x + size, info.size_x), std::min(low.y + size, info.size_z));
    LandPatch land;
    land.patch = patch;
    // The heights over the patch and its margin, inside the map, as CutTerrainMaps cuts them;
    // the ground's grid over the same rectangle, with no maps on it.
    const auto first_point = [](float place, float spacing, int count) {
        return glm::clamp(static_cast<int>(std::floor((place - kLandPatchMargin) / spacing)), 0, count - 2);
    };
    const auto last_point = [](float place, float spacing, int count) {
        return glm::clamp(static_cast<int>(std::ceil((place + kLandPatchMargin) / spacing)), 1, count - 1);
    };
    const int hx0 = first_point(low.x, map.spacing, map.width);
    const int hz0 = first_point(low.y, map.spacing, map.depth);
    land.maps.height = CutHeightMap(map, hx0, hz0, last_point(high.x, map.spacing, map.width) - hx0 + 1,
                                    last_point(high.y, map.spacing, map.depth) - hz0 + 1);
    const int ground_width = static_cast<int>(std::lround(info.size_x / info.map_spacing)) + 1;
    const int ground_depth = static_cast<int>(std::lround(info.size_z / info.map_spacing)) + 1;
    land.maps.map_spacing = info.map_spacing;
    land.maps.map_first_x = first_point(low.x, info.map_spacing, ground_width);
    land.maps.map_first_z = first_point(low.y, info.map_spacing, ground_depth);
    land.maps.map_width = last_point(high.x, info.map_spacing, ground_width) - land.maps.map_first_x + 1;
    land.maps.map_depth = last_point(high.y, info.map_spacing, ground_depth) - land.maps.map_first_z + 1;
    if (impl.ground != nullptr) {
        LandPatchGround ground;
        impl.ground->GetGround(patch, ground);
        const int points = static_cast<int>(std::lround(size / info.map_spacing)) + 1;
        const auto fits = [points](const Image& image) {
            return image.width == points && image.height == points &&
                   image.pixels.size() == static_cast<size_t>(points) * static_cast<size_t>(points) * 4;
        };
        const bool weights = !ground.weights[0].pixels.empty() || !ground.weights[1].pixels.empty();
        const bool indices = !ground.layer_indices.pixels.empty() || !ground.layer_weights.pixels.empty();
        if ((weights && indices) || (weights && (!fits(ground.weights[0]) || !fits(ground.weights[1]))) ||
            (indices && (!fits(ground.layer_indices) || !fits(ground.layer_weights)))) {
            FatalError("LandFromHeightMap: a patch's ground must be two weight images or layer indices with their weights, "
                       "each of (patch size / ground spacing + 1) points on a side");
        }
        land.weights[0] = std::move(ground.weights[0]);
        land.weights[1] = std::move(ground.weights[1]);
        land.layer_indices = std::move(ground.layer_indices);
        land.layer_weights = std::move(ground.layer_weights);
    }
    return land;
}

std::shared_ptr<const LandPatch> LandFromHeightMap::FindPatch(PatchCoord patch) const {
    return impl_->kept.Find(patch);
}

std::shared_ptr<const LandPatch> LandFromHeightMap::GetPatch(PatchCoord patch) {
    if (std::shared_ptr<const LandPatch> found = impl_->kept.Find(patch)) {
        return found;
    }
    return impl_->kept.Keep(std::make_shared<const LandPatch>(CutPatch(patch)));
}

// --- Cooked land ---

namespace {

// 2: the occlusion floor; 3: the names of the land's maps; 4: rivers; 5: how far a river was lifted.
constexpr const char* kWorldFileHeader = "poligon-world 5\n";
constexpr const char* kWorldFileHeaderVersion4 = "poligon-world 4\n";
constexpr const char* kWorldFileHeaderVersion3 = "poligon-world 3\n";
constexpr const char* kWorldFileHeaderVersion2 = "poligon-world 2\n";
// 2: a flag byte and the layer indices with their weights after the weights; 3: named maps after
// the generator's maps.
constexpr const char* kPatchFileHeader = "poligon-patch 3\n";
constexpr const char* kPatchFileHeaderVersion2 = "poligon-patch 2\n";
constexpr const char* kPatchFileHeaderVersion1 = "poligon-patch 1\n";

bool StartsWith(const std::vector<std::uint8_t>& bytes, const char* header) {
    const size_t length = std::strlen(header);
    return bytes.size() >= length && std::memcmp(bytes.data(), header, length) == 0;
}

std::string PatchFileName(const std::string& name, PatchCoord patch) {
    return name + "/" + std::to_string(patch.x) + "_" + std::to_string(patch.z) + ".ppatch";
}

void WriteHeightMap(BinaryWriter& writer, const HeightMap& map) {
    writer.Raw(static_cast<std::int32_t>(map.width));
    writer.Raw(static_cast<std::int32_t>(map.depth));
    writer.Raw(map.spacing);
    writer.Raw(static_cast<std::int32_t>(map.first_x));
    writer.Raw(static_cast<std::int32_t>(map.first_z));
    writer.Array(map.heights);
}

bool ReadHeightMap(BinaryReader& reader, HeightMap& map) {
    std::int32_t values[4] = {};
    return reader.Raw(values[0]) && reader.Raw(values[1]) && reader.Raw(map.spacing) && reader.Raw(values[2]) && reader.Raw(values[3]) &&
           reader.Array(map.heights) && (map.width = values[0], map.depth = values[1], map.first_x = values[2], map.first_z = values[3],
                                         map.heights.size() == static_cast<size_t>(map.width) * static_cast<size_t>(map.depth));
}

void WriteImages(BinaryWriter& writer, const Image images[2]) {
    for (int i = 0; i < 2; ++i) {
        writer.Raw(static_cast<std::int32_t>(images[i].width));
        writer.Raw(static_cast<std::int32_t>(images[i].height));
        writer.Array(images[i].pixels);
    }
}

bool ReadImages(BinaryReader& reader, Image images[2]) {
    for (int i = 0; i < 2; ++i) {
        std::int32_t width = 0;
        std::int32_t height = 0;
        if (!reader.Raw(width) || !reader.Raw(height) || !reader.Array(images[i].pixels) ||
            images[i].pixels.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4) {
            return false;
        }
        images[i].width = width;
        images[i].height = height;
    }
    return true;
}

std::vector<std::uint8_t> WritePatch(const LandPatch& patch) {
    BinaryWriter writer;
    writer.data.assign(kPatchFileHeader, kPatchFileHeader + std::strlen(kPatchFileHeader));
    writer.Raw(static_cast<std::int32_t>(patch.patch.x));
    writer.Raw(static_cast<std::int32_t>(patch.patch.z));
    const TerrainMaps& maps = patch.maps;
    WriteHeightMap(writer, maps.height);
    writer.Raw(static_cast<std::int32_t>(maps.map_width));
    writer.Raw(static_cast<std::int32_t>(maps.map_depth));
    writer.Raw(maps.map_spacing);
    writer.Raw(static_cast<std::int32_t>(maps.map_first_x));
    writer.Raw(static_cast<std::int32_t>(maps.map_first_z));
    for (const std::vector<float>* map : {&maps.water_level, &maps.flow, &maps.moisture, &maps.sediment, &maps.rock, &maps.water_distance}) {
        writer.Array(*map);
    }
    writer.Raw(static_cast<std::int32_t>(maps.named_maps.size()));
    for (const TerrainNamedMap& map : maps.named_maps) {
        writer.String(map.name);
        writer.Array(map.values);
    }
    writer.Array(maps.lakes);
    WriteImages(writer, patch.weights);
    const bool indices = !patch.layer_indices.pixels.empty();
    writer.Raw(static_cast<std::uint8_t>(indices ? 1 : 0));
    if (indices) {
        const Image images[2] = {patch.layer_indices, patch.layer_weights};
        WriteImages(writer, images);
    }
    return writer.data;
}

bool ReadPatch(const std::vector<std::uint8_t>& bytes, LandPatch& patch) {
    BinaryReader reader(bytes.data(), bytes.size());
    const bool version1 = StartsWith(bytes, kPatchFileHeaderVersion1);
    const bool version2 = StartsWith(bytes, kPatchFileHeaderVersion2);
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t map_values[4] = {};
    TerrainMaps& maps = patch.maps;
    if (!reader.Header(version1 ? kPatchFileHeaderVersion1 : version2 ? kPatchFileHeaderVersion2 : kPatchFileHeader) || !reader.Raw(x) || !reader.Raw(z) ||
        !ReadHeightMap(reader, maps.height) ||
        !reader.Raw(map_values[0]) || !reader.Raw(map_values[1]) || !reader.Raw(maps.map_spacing) || !reader.Raw(map_values[2]) ||
        !reader.Raw(map_values[3])) {
        return false;
    }
    patch.patch = {x, z};
    maps.map_width = map_values[0];
    maps.map_depth = map_values[1];
    maps.map_first_x = map_values[2];
    maps.map_first_z = map_values[3];
    for (std::vector<float>* map : {&maps.water_level, &maps.flow, &maps.moisture, &maps.sediment, &maps.rock, &maps.water_distance}) {
        if (!reader.Array(*map)) {
            return false;
        }
    }
    if (!version1 && !version2) {
        std::int32_t count = 0;
        if (!reader.Raw(count) || count < 0 || count > 4096) {
            return false;
        }
        maps.named_maps.resize(static_cast<size_t>(count));
        for (TerrainNamedMap& map : maps.named_maps) {
            if (!reader.String(map.name) || !reader.Array(map.values)) {
                return false;
            }
        }
    }
    if (!reader.Array(maps.lakes) || !ReadImages(reader, patch.weights)) {
        return false;
    }
    if (version1) {
        return true;
    }
    std::uint8_t indices = 0;
    if (!reader.Raw(indices)) {
        return false;
    }
    if (indices != 0) {
        Image images[2];
        if (!ReadImages(reader, images)) {
            return false;
        }
        patch.layer_indices = std::move(images[0]);
        patch.layer_weights = std::move(images[1]);
    }
    return true;
}

std::vector<std::uint8_t> WriteInfo(const LandInfo& info, std::uint64_t settings_hash) {
    BinaryWriter writer;
    writer.data.assign(kWorldFileHeader, kWorldFileHeader + std::strlen(kWorldFileHeader));
    writer.Raw(settings_hash);
    writer.Raw(info.grid.patch_size);
    writer.Raw(static_cast<std::int32_t>(info.grid.patch_count_x));
    writer.Raw(static_cast<std::int32_t>(info.grid.patch_count_z));
    writer.Raw(info.spacing);
    writer.Raw(info.map_spacing);
    writer.Raw(info.size_x);
    writer.Raw(info.size_z);
    writer.Array(info.lakes);
    WriteHeightMap(writer, info.background);
    WriteHeightMap(writer, info.occlusion_floor);
    WriteImages(writer, info.background_weights);
    writer.Raw(static_cast<std::uint8_t>(info.has_lake_viewpoint ? 1 : 0));
    writer.Raw(info.lake_viewpoint);
    writer.Raw(static_cast<std::int32_t>(info.map_names.size()));
    for (const std::string& name : info.map_names) {
        writer.String(name);
    }
    writer.Raw(static_cast<std::int32_t>(info.rivers.size()));
    for (const River& river : info.rivers) {
        writer.Array(river.stations);
        const float cuts[6] = {river.start_left, river.start_right, river.end_left, river.end_right, river.area, river.raised};
        writer.Raw(cuts);
    }
    return writer.data;
}

bool ReadInfo(const std::vector<std::uint8_t>& bytes, LandInfo& info, std::uint64_t& settings_hash) {
    BinaryReader reader(bytes.data(), bytes.size());
    std::int32_t count_x = 0;
    std::int32_t count_z = 0;
    const bool version2 = StartsWith(bytes, kWorldFileHeaderVersion2);
    const bool version3 = StartsWith(bytes, kWorldFileHeaderVersion3);
    const bool version4 = StartsWith(bytes, kWorldFileHeaderVersion4);
    if (!reader.Header(version2 ? kWorldFileHeaderVersion2 : version3 ? kWorldFileHeaderVersion3 : version4 ? kWorldFileHeaderVersion4 : kWorldFileHeader) || !reader.Raw(settings_hash) || !reader.Raw(info.grid.patch_size) || !reader.Raw(count_x) ||
        !reader.Raw(count_z) || !reader.Raw(info.spacing) || !reader.Raw(info.map_spacing) || !reader.Raw(info.size_x) ||
        !reader.Raw(info.size_z) || !reader.Array(info.lakes) || !ReadHeightMap(reader, info.background) ||
        !ReadHeightMap(reader, info.occlusion_floor) || !ReadImages(reader, info.background_weights)) {
        return false;
    }
    std::uint8_t has_viewpoint = 0;
    if (!reader.Raw(has_viewpoint) || !reader.Raw(info.lake_viewpoint)) {
        return false;
    }
    if (!version2) {
        std::int32_t count = 0;
        if (!reader.Raw(count) || count < 0 || count > 4096) {
            return false;
        }
        info.map_names.resize(static_cast<size_t>(count));
        for (std::string& name : info.map_names) {
            if (!reader.String(name)) {
                return false;
            }
        }
    }
    if (!version2 && !version3) {
        std::int32_t count = 0;
        if (!reader.Raw(count) || count < 0 || count > 100000) {
            return false;
        }
        info.rivers.resize(static_cast<size_t>(count));
        for (River& river : info.rivers) {
            float cuts[6] = {};
            if (!reader.Array(river.stations)) {
                return false;
            }
            for (int i = 0; i < (version4 ? 5 : 6); ++i) {
                if (!reader.Raw(cuts[i])) {
                    return false;
                }
            }
            river.start_left = cuts[0];
            river.start_right = cuts[1];
            river.end_left = cuts[2];
            river.end_right = cuts[3];
            river.area = cuts[4];
            river.raised = cuts[5];
        }
    }
    info.has_lake_viewpoint = has_viewpoint != 0;
    info.grid.patch_count_x = count_x;
    info.grid.patch_count_z = count_z;
    info.grid.origin = {0.0, 0.0};
    return true;
}

bool WriteBytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(file);
}

// FNV-1a over raw bytes, continuing from `hash`.
std::uint64_t HashBytes(std::uint64_t hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    }
    return hash;
}

// A file's size and time of its last change (nothing for no file).
std::uint64_t HashFileStamp(std::uint64_t hash, const std::string& path) {
    if (path.empty()) {
        return hash;
    }
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    const std::int64_t time = ec ? 0 : static_cast<std::int64_t>(std::filesystem::last_write_time(path, ec).time_since_epoch().count());
    const std::int64_t values[2] = {ec ? -1 : static_cast<std::int64_t>(size), time};
    return HashBytes(hash, values, sizeof(values));
}

} // namespace

namespace {

} // namespace

bool land_internal::CookPatches(const LandInfo& info, const std::function<LandPatch(PatchCoord)>& cut, const std::string& name,
                                std::uint64_t settings_hash, const char* cooked_folder, std::string& error) {
    const std::filesystem::path folder(cooked_folder);
    for (int z = 0; z < info.grid.patch_count_z; ++z) {
        for (int x = 0; x < info.grid.patch_count_x; ++x) {
            const PatchCoord patch{x, z};
            if (!WriteBytes(folder / PatchFileName(name, patch), WritePatch(cut(patch)))) {
                error = "cannot write " + (folder / PatchFileName(name, patch)).string();
                return false;
            }
        }
    }
    // The description last: a world whose description is there is whole.
    if (!WriteBytes(folder / (name + ".pworld"), WriteInfo(info, settings_hash))) {
        error = "cannot write " + (folder / (name + ".pworld")).string();
        return false;
    }
    return true;
}

bool CookLand(const LandFromHeightMap& land, const std::string& name, std::uint64_t settings_hash, const char* cooked_folder,
              std::string& error) {
    return land_internal::CookPatches(land.GetInfo(), [&land](PatchCoord patch) { return land.CutPatch(patch); }, name, settings_hash,
                                      cooked_folder, error);
}

std::uint64_t HashLevelWorld(const Level& level, const std::vector<GroundLayer>& layers) {
    std::uint64_t hash = 1469598103934665603ull;
    // 2: the lake viewpoint, 3: the occlusion floor, 4: named maps and the land's source, 5: lakes of their
    // own (the shapes' text, the bed) lying on the land with its height strokes, 6: banks cut back up slopes, dams,
    // rivers kept by their banks and coming down gently into the water they end in, 7: a lake backing up a river it
    // lifts, not running out along one leaving it (2026-12-04).
    const int format = 7;
    hash = HashBytes(hash, &format, sizeof(format));
    if (level.land_source == LevelLandSource::Generator) {
        const std::uint64_t generator = HashTerrainGeneratorSettings(level.terrain);
        hash = HashBytes(hash, &generator, sizeof(generator));
    } else {
        // The settings, and every file they name by its size and time (the files may be large).
        const LevelLandHeights& land = level.land;
        const float numbers[] = {land.size_x, land.size_z, land.height, land.spacing, land.map_spacing, land.scale, land.offset, land.water_depth,
                                 land.water_shore, land.water_bank, land.water_bank_slope};
        hash = HashBytes(hash, numbers, sizeof(numbers));
        const int raw[2] = {land.raw_width, land.raw_depth};
        hash = HashBytes(hash, raw, sizeof(raw));
        // The shapes' file by what it holds, not by its name (Play's copy of it says the same).
        std::vector<std::string> texts = {land.raw_format, land.heights, land.water_mask, land.water.empty() ? "" : "shapes", land.water_bed};
        for (const LevelLandMask& mask : land.maps) {
            texts.push_back(mask.name);
            texts.push_back(mask.file);
        }
        // The text files by what they say (an editor holds them before they are saved): the shapes, and the
        // strokes that change heights when there is water to lie on them.
        std::string shapes;
        if (!land.water.empty() && level.ReadText(land.water, shapes)) {
            texts.push_back(shapes);
        }
        std::string strokes;
        if ((!land.water.empty() || !land.water_mask.empty()) && !level.strokes.empty() && level.ReadText(level.strokes, strokes)) {
            LandStrokes all;
            std::vector<WaterShape> lakes;
            std::string error;
            if (ParseLandStrokes(strokes, all, error) && (shapes.empty() || ParseWaterShapes(shapes, lakes, error))) {
                // Only those that can reach the water: painting far from it leaves the land up to date.
                strokes = WriteLandStrokes(FindWaterStrokes(lakes, !land.water_mask.empty(), all));
            }
            texts.push_back(strokes);
        }
        for (const std::string& text : texts) {
            hash = HashBytes(hash, text.data(), text.size() + 1);
        }
        for (const std::string* file : {&land.heights, &land.water_mask}) {
            hash = HashFileStamp(hash, level.GetPath(*file));
        }
        for (const LevelLandMask& mask : land.maps) {
            hash = HashFileStamp(hash, level.GetPath(mask.file));
        }
    }
    hash = HashBytes(hash, &level.world_patch_size, sizeof(level.world_patch_size));
    hash = HashBytes(hash, &level.world_background_spacing, sizeof(level.world_background_spacing));
    for (const GroundLayer& layer : layers) {
        // Field by field: a rule holds names (named map conditions).
        MapConditions conditions = layer.rule.conditions;
        for (const std::string& word : GetMapConditionWords()) {
            const TerrainRange& range = *FindMapCondition(conditions, word);
            hash = HashBytes(hash, &range, sizeof(range));
        }
        for (const NamedMapCondition& condition : conditions.named) {
            hash = HashBytes(hash, condition.map.data(), condition.map.size() + 1);
            hash = HashBytes(hash, &condition.range, sizeof(condition.range));
        }
        const float rest[3] = {layer.rule.patch_size, layer.rule.patch_cover, layer.rule.strength};
        hash = HashBytes(hash, rest, sizeof(rest));
    }
    return hash;
}

bool IsLevelWorldCooked(const Level& level, const std::vector<GroundLayer>& layers, const char* cooked_folder) {
    const std::filesystem::path description = std::filesystem::path(cooked_folder) / (level.world + ".pworld");
    std::vector<std::uint8_t> bytes;
    ReadFileBytes(description, bytes);
    LandInfo existing;
    std::uint64_t existing_hash = 0;
    return !bytes.empty() && ReadInfo(bytes, existing, existing_hash) && existing_hash == HashLevelWorld(level, layers);
}

struct LandFromFiles::Impl {
    const AssetLibrary* library = nullptr;
    std::string name;
    LandInfo info;
    bool open = false;
    std::string error;
    KeptPatches kept;
};

LandFromFiles::LandFromFiles(const AssetLibrary& library, const std::string& name, const glm::dvec3& world_origin, int kept_patches)
    : impl_(std::make_unique<Impl>()) {
    Impl& impl = *impl_;
    impl.library = &library;
    impl.name = name;
    impl.kept.capacity = std::max(kept_patches, 1);
    std::vector<std::uint8_t> bytes;
    std::uint64_t hash = 0;
    if (!library.ReadFile(name + ".pworld", bytes)) {
        impl.error = "no cooked world \"" + name + "\"";
    } else if (!ReadInfo(bytes, impl.info, hash)) {
        impl.error = name + ".pworld: not a cooked world, or cut short";
    } else {
        impl.info.world_origin = world_origin;
        impl.open = true;
    }
}

LandFromFiles::~LandFromFiles() = default;

bool LandFromFiles::IsOpen() const {
    return impl_->open;
}

const std::string& LandFromFiles::GetError() const {
    return impl_->error;
}

const LandInfo& LandFromFiles::GetInfo() const {
    return impl_->info;
}

std::shared_ptr<const LandPatch> LandFromFiles::FindPatch(PatchCoord patch) const {
    return impl_->kept.Find(patch);
}

std::shared_ptr<const LandPatch> LandFromFiles::GetPatch(PatchCoord patch) {
    if (std::shared_ptr<const LandPatch> found = impl_->kept.Find(patch)) {
        return found;
    }
    std::vector<std::uint8_t> bytes;
    auto read = std::make_shared<LandPatch>();
    if (!impl_->library->ReadFile(PatchFileName(impl_->name, patch), bytes) || !ReadPatch(bytes, *read)) {
        FatalError(("LandFromFiles: cannot read " + PatchFileName(impl_->name, patch)).c_str());
    }
    return impl_->kept.Keep(read);
}

} // namespace poligon
