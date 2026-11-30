#include "poligon/world/ground_cover.h"

#include <cmath>
#include <cstdint>
#include <map>
#include <utility>

#include "poligon/core/fatal_error.h"
#include "poligon/world/land.h"

namespace poligon {

namespace {

// A small, fast random number generator (PCG), seeded per cell and layer so that a cell's
// plants do not depend on the order in which cells were built.
class Random {
public:
    explicit Random(std::uint32_t seed) : state_(seed * 747796405u + 2891336453u) { Next(); }

    float Next() {
        state_ = state_ * 747796405u + 2891336453u;
        std::uint32_t word = ((state_ >> ((state_ >> 28u) + 4u)) ^ state_) * 277803737u;
        word = (word >> 22u) ^ word;
        return static_cast<float>(word >> 8) / 16777216.0f;
    }

    float Between(float low, float high) { return low + (high - low) * Next(); }

private:
    std::uint32_t state_;
};

std::uint32_t Hash(std::int32_t a, std::int32_t b, std::int32_t c) {
    std::uint32_t h = static_cast<std::uint32_t>(a) * 73856093u ^ static_cast<std::uint32_t>(b) * 19349663u ^
                      static_cast<std::uint32_t>(c) * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

// Smooth noise in 0..1 with features about one unit across: random values at whole
// coordinates, blended in between. The same function as in poligon/terrain.hlsli in spirit;
// it decides where a layer's patches lie.
float ValueNoise(float x, float y) {
    const float cell_x = std::floor(x);
    const float cell_y = std::floor(y);
    float fx = x - cell_x;
    float fy = y - cell_y;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    const auto value = [](float cx, float cy) {
        const std::uint32_t h = Hash(static_cast<std::int32_t>(cx), static_cast<std::int32_t>(cy), 7);
        return static_cast<float>(h >> 8) / 16777216.0f;
    };
    const float top = glm::mix(value(cell_x, cell_y), value(cell_x + 1.0f, cell_y), fx);
    const float bottom = glm::mix(value(cell_x, cell_y + 1.0f), value(cell_x + 1.0f, cell_y + 1.0f), fx);
    // Blending pulls values towards the middle; spreading them out again gives patches
    // with clear insides and clear gaps instead of a uniform haze.
    return glm::smoothstep(0.25f, 0.75f, glm::mix(top, bottom, fy));
}

struct Cell {
    glm::dvec3 corner{0.0};  // the cell's corner in the world (y = 0)
    // Transforms per layer, relative to the corner.
    std::vector<std::vector<glm::mat4>> layers;
    int instance_count = 0;
};

} // namespace

struct GroundCover::Impl {
    const Terrain* terrain = nullptr;
    float radius = 80.0f;
    float cell_size = 16.0f;
    float density_scale = 1.0f;
    const TerrainMaps* maps = nullptr;
    LandSource* land = nullptr;
    std::function<float(const glm::dvec2&)> mask;
    // Cells that could not be grown yet (their land was not held), tried again on Update.
    bool waiting = false;

    // The maps to read at a world place, and whether there are any: the whole maps, or the
    // held land patch there (`ready` false when a streamed world has not loaded it yet).
    const TerrainMaps* MapsAt(double x, double z, bool& ready) const {
        ready = true;
        if (land == nullptr) {
            return maps;
        }
        const LandInfo& info = land->GetInfo();
        const glm::dvec2 map_place(x - info.world_origin.x, z - info.world_origin.z);
        const PatchCoord patch{static_cast<int>(std::floor(map_place.x / info.grid.patch_size)),
                               static_cast<int>(std::floor(map_place.y / info.grid.patch_size))};
        if (patch.x < 0 || patch.z < 0 || patch.x >= info.grid.patch_count_x || patch.z >= info.grid.patch_count_z) {
            return nullptr;  // beyond the land: no conditions hold, nothing grows
        }
        if (last_patch != nullptr && last_patch->patch == patch) {
            return &last_patch->maps;
        }
        if (!terrain->HasPatch(patch)) {
            ready = false;  // the land there is still loading
            return nullptr;
        }
        // Read again if the land source let it go meanwhile (it keeps only the last few).
        std::shared_ptr<const LandPatch> held = land->GetPatch(patch);
        last_patch = std::move(held);  // kept alive (and looked up once) while plants near it are placed
        return &last_patch->maps;
    }
    mutable std::shared_ptr<const LandPatch> last_patch;
    glm::dvec2 world_to_map{0.0};
    std::vector<GroundCoverLayer> layers;
    std::vector<int> species_ids;
    Vegetation vegetation{32.0f};
    std::map<std::pair<int, int>, Cell> cells;
    GroundCoverStats stats;
    bool has_camera = false;
    std::pair<int, int> camera_cell{0, 0};

    // The share of plants a layer's clumps keep at a place: 1 inside a clump, 0 between.
    static float PatchShare(const GroundCoverLayer& layer, double x, double z) {
        if (layer.patch_threshold <= 0.0f) {
            return 1.0f;
        }
        const double size = static_cast<double>(layer.patch_size);
        const float noise = ValueNoise(static_cast<float>(x / size + static_cast<double>(layer.seed) * 3.7),
                                       static_cast<float>(z / size - static_cast<double>(layer.seed) * 1.3));
        return glm::clamp((noise - layer.patch_threshold) / glm::max(layer.patch_softness, 0.001f) + 1.0f, 0.0f, 1.0f);
    }

    // A cell's plants; `ready` false (and no plants) when a streamed world's land is not
    // held yet for some of them.
    Cell Build(int column, int row, bool& ready) const {
        ready = true;
        Cell cell;
        cell.layers.resize(layers.size());
        // Plants are placed relative to the cell's corner (world positions in double).
        const double size = static_cast<double>(cell_size);
        const glm::dvec2 corner(static_cast<double>(column) * size, static_cast<double>(row) * size);
        cell.corner = glm::dvec3(corner.x, 0.0, corner.y);
        for (size_t layer_index = 0; layer_index < layers.size(); ++layer_index) {
            const GroundCoverLayer& layer = layers[layer_index];
            Random random(Hash(column, row, static_cast<int>(layer_index) * 977 + layer.seed));
            // The expected count, rounded at random so that fractions average out.
            const float expected = layer.density * density_scale * cell_size * cell_size;
            int count = static_cast<int>(expected);
            if (random.Next() < expected - static_cast<float>(count)) {
                ++count;
            }
            std::vector<glm::mat4>& placed = cell.layers[layer_index];
            for (int i = 0; i < count; ++i) {
                const float local_x = random.Between(0.0f, cell_size);
                const float local_z = random.Between(0.0f, cell_size);
                const double x = corner.x + static_cast<double>(local_x);
                const double z = corner.y + static_cast<double>(local_z);
                const float turn = random.Between(0.0f, 6.2831853f);
                const float scale = random.Between(layer.scale_min, layer.scale_max);
                const float patch_roll = random.Next();
                // Drawn only with maps, so that cover without them is placed as before.
                const float map_roll = maps != nullptr || land != nullptr ? random.Next() : 0.0f;
                // Every random number is drawn before any rule, so that a plant rejected by a
                // rule does not shift the plants after it.
                if (patch_roll >= PatchShare(layer, x, z)) {
                    continue;
                }
                if (terrain->GetSlopeDegrees(x, z) > layer.max_slope_degrees) {
                    continue;
                }
                bool land_ready = true;
                const TerrainMaps* here = MapsAt(x, z, land_ready);
                if (!land_ready) {
                    ready = false;
                    return Cell{};
                }
                if (land != nullptr && here == nullptr) {
                    continue;  // beyond the land
                }
                if (here != nullptr && map_roll >= layer.conditions.Weight(*here, glm::vec2(glm::dvec2(x, z) + world_to_map))) {
                    continue;
                }
                if (mask) {
                    const float share = mask(glm::dvec2(x, z));
                    const std::uint32_t roll = Hash(static_cast<std::int32_t>(std::floor(x * 1000.0)), static_cast<std::int32_t>(std::floor(z * 1000.0)), layer.seed + 104729);
                    if (share < 1.0f && static_cast<float>(roll & 0xFFFFu) / 65536.0f >= share) {
                        continue;
                    }
                }
                const float height = static_cast<float>(terrain->GetHeight(x, z));
                if (height < layer.min_height || height > layer.max_height) {
                    continue;
                }
                glm::mat4 transform = glm::translate(glm::mat4(1.0f), {local_x, height - layer.sink_meters, local_z});
                if (layer.align_to_ground) {
                    const glm::vec3 normal = terrain->GetNormal(x, z);
                    const glm::vec3 up(0.0f, 1.0f, 0.0f);
                    const float cosine = glm::clamp(glm::dot(up, normal), -1.0f, 1.0f);
                    if (cosine < 0.9999f) {
                        transform = transform * glm::rotate(glm::mat4(1.0f), std::acos(cosine), glm::normalize(glm::cross(up, normal)));
                    }
                }
                transform = transform * glm::rotate(glm::mat4(1.0f), turn, {0.0f, 1.0f, 0.0f}) *
                            glm::scale(glm::mat4(1.0f), glm::vec3(scale));
                // Millimeters of the world position: a cell rebuilt later gives the same value.
                const std::uint32_t shade = Hash(static_cast<std::int32_t>(std::floor(x * 1000.0)),
                                                 static_cast<std::int32_t>(std::floor(z * 1000.0)), layer.seed + 7919);
                SetInstanceBrightness(transform, layer.brightness_min + (layer.brightness_max - layer.brightness_min) *
                                                                            static_cast<float>(shade & 0xFFFFu) / 65535.0f);
                placed.push_back(transform);
            }
            cell.instance_count += static_cast<int>(placed.size());
        }
        return cell;
    }

    // Hands every living cell's plants to the vegetation system again.
    void Refill() {
        vegetation.ClearInstances();
        stats.instances_alive = 0;
        for (const auto& [key, cell] : cells) {
            for (size_t layer_index = 0; layer_index < cell.layers.size(); ++layer_index) {
                for (const glm::mat4& transform : cell.layers[layer_index]) {
                    vegetation.AddInstance(species_ids[layer_index], cell.corner, transform, GetInstanceBrightness(transform));
                }
            }
            stats.instances_alive += cell.instance_count;
        }
        stats.cells_alive = static_cast<int>(cells.size());
    }
};

GroundCover::GroundCover(const Terrain& terrain, float radius, float cell_size) : impl_(std::make_unique<Impl>()) {
    if (radius <= 0.0f || cell_size <= 0.0f) {
        FatalError("GroundCover: radius and cell size must be above zero");
    }
    impl_->terrain = &terrain;
    impl_->radius = radius;
    impl_->cell_size = cell_size;
}

GroundCover::~GroundCover() = default;

int GroundCover::AddLayer(const GroundCoverLayer& layer) {
    if (!impl_->cells.empty()) {
        FatalError("GroundCover::AddLayer: add layers before the first Update");
    }
    if (layer.density < 0.0f || layer.scale_min <= 0.0f || layer.scale_max < layer.scale_min || layer.brightness_min < 0.0f ||
        layer.brightness_max < layer.brightness_min) {
        FatalError("GroundCover::AddLayer: density must not be negative and scales must be above zero, min at most max");
    }
    for (const VegetationLevel& level : layer.species.levels) {
        for (const VegetationPart& part : level.parts) {
            if (part.material.blend == BlendMode::Blend) {
                FatalError("GroundCover::AddLayer: a blended material cannot grow as ground cover: it would be drawn tuft by "
                           "tuft, sorted (use a cut-out material; for a model, blend_as_cutout in the asset list)");
            }
        }
    }
    impl_->layers.push_back(layer);
    impl_->species_ids.push_back(impl_->vegetation.AddSpecies(layer.species));
    return static_cast<int>(impl_->layers.size()) - 1;
}

void GroundCover::Update(const glm::dvec3& camera_position) {
    Impl& impl = *impl_;
    impl.stats.cells_built = 0;
    const double cell_size = static_cast<double>(impl.cell_size);
    const std::pair<int, int> camera_cell{static_cast<int>(std::floor(camera_position.x / cell_size)),
                                          static_cast<int>(std::floor(camera_position.z / cell_size))};
    if (impl.has_camera && camera_cell == impl.camera_cell && !impl.waiting) {
        return;
    }
    impl.has_camera = true;
    impl.camera_cell = camera_cell;
    impl.waiting = false;

    // The cells whose nearest point lies within the radius of the camera.
    const glm::dvec2 eye(camera_position.x, camera_position.z);
    const int reach = static_cast<int>(std::ceil(impl.radius / impl.cell_size));
    bool changed = false;
    std::map<std::pair<int, int>, Cell> kept;
    for (int row = camera_cell.second - reach; row <= camera_cell.second + reach; ++row) {
        for (int column = camera_cell.first - reach; column <= camera_cell.first + reach; ++column) {
            const glm::dvec2 low(static_cast<double>(column) * cell_size, static_cast<double>(row) * cell_size);
            const glm::dvec2 nearest = glm::clamp(eye, low, low + cell_size);
            if (glm::distance(eye, nearest) > impl.radius) {
                continue;
            }
            const std::pair<int, int> key{column, row};
            auto found = impl.cells.find(key);
            if (found != impl.cells.end()) {
                kept.insert(impl.cells.extract(found));
            } else {
                bool ready = true;
                Cell cell = impl.Build(column, row, ready);
                if (!ready) {
                    impl.waiting = true;  // its land is still loading: try again next time
                    continue;
                }
                kept.emplace(key, std::move(cell));
                ++impl.stats.cells_built;
                changed = true;
            }
        }
    }
    changed = changed || !impl.cells.empty();  // anything left behind was dropped
    impl.cells = std::move(kept);
    if (changed) {
        impl.Refill();
    }
}

void GroundCover::Draw(Renderer& renderer, const Camera& camera) {
    impl_->vegetation.Draw(renderer, camera);
}

void GroundCover::SetRadius(float radius) {
    if (radius <= 0.0f) {
        FatalError("GroundCover::SetRadius: the radius must be above zero");
    }
    impl_->radius = radius;
    impl_->has_camera = false;  // the next Update rebuilds the set of cells
}

void GroundCover::SetDensityScale(float scale) {
    if (scale < 0.0f) {
        FatalError("GroundCover::SetDensityScale: the scale must not be negative");
    }
    impl_->density_scale = scale;
    impl_->cells.clear();
    impl_->has_camera = false;  // the next Update builds every cell again
}

void GroundCover::SetMask(std::function<float(const glm::dvec2& place)> mask) {
    impl_->mask = std::move(mask);
    impl_->cells.clear();
    impl_->has_camera = false;  // the next Update builds every cell again
}

void GroundCover::SetMaps(const TerrainMaps* maps, const glm::dvec2& world_to_map) {
    impl_->maps = maps;
    impl_->land = nullptr;
    impl_->world_to_map = world_to_map;
    impl_->cells.clear();
    impl_->has_camera = false;
}

void GroundCover::SetLand(LandSource* land) {
    impl_->land = land;
    impl_->maps = nullptr;
    impl_->last_patch.reset();
    impl_->world_to_map = land != nullptr ? -glm::dvec2(land->GetInfo().world_origin.x, land->GetInfo().world_origin.z) : glm::dvec2(0.0);
    impl_->cells.clear();
    impl_->has_camera = false;
}

float GroundCover::GetRadius() const {
    return impl_->radius;
}

float GroundCover::GetDensity(int layer_index, double x, double z) const {
    if (layer_index < 0 || static_cast<size_t>(layer_index) >= impl_->layers.size()) {
        return 0.0f;
    }
    const GroundCoverLayer& layer = impl_->layers[static_cast<size_t>(layer_index)];
    if (impl_->terrain->GetSlopeDegrees(x, z) > layer.max_slope_degrees) {
        return 0.0f;
    }
    const float height = static_cast<float>(impl_->terrain->GetHeight(x, z));
    if (height < layer.min_height || height > layer.max_height) {
        return 0.0f;
    }
    float share = Impl::PatchShare(layer, x, z);
    bool ready = true;
    const TerrainMaps* maps = impl_->MapsAt(x, z, ready);
    if (impl_->land != nullptr && maps == nullptr) {
        return 0.0f;  // beyond the land, or its patch is not held
    }
    if (maps != nullptr) {
        share *= layer.conditions.Weight(*maps, glm::vec2(glm::dvec2(x, z) + impl_->world_to_map));
    }
    if (impl_->mask) {
        share *= impl_->mask(glm::dvec2(x, z));
    }
    return layer.density * share;
}

void GroundCover::CollectInstances(int layer, std::vector<glm::mat4>& out, const glm::dvec3& origin) const {
    if (layer < 0 || layer >= static_cast<int>(impl_->layers.size())) {
        FatalError("GroundCover::CollectInstances: no such layer");
    }
    for (const auto& [key, cell] : impl_->cells) {
        for (const glm::mat4& placed : cell.layers[static_cast<size_t>(layer)]) {
            out.push_back(RelativeTo(cell.corner, placed, origin));
        }
    }
}

const GroundCoverStats& GroundCover::GetStats() const {
    return impl_->stats;
}

const Vegetation& GroundCover::GetVegetation() const {
    return impl_->vegetation;
}

Vegetation& GroundCover::GetVegetation() {
    return impl_->vegetation;
}

} // namespace poligon
