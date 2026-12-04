#include "poligon/world/level_land.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <set>
#include <map>
#include <sstream>

#include "poligon/assets/assets.h"
#include "poligon/physics/physics.h"
#include "poligon/render/renderer.h"
#include "poligon/world/ground_cover.h"
#include "poligon/world/plants.h"
#include "poligon/world/procedural_plants.h"
#include "poligon/world/sky_occlusion.h"
#include "poligon/world/streaming.h"
#include "poligon/world/terrain_occlusion.h"
#include "poligon/world/vegetation.h"
#include "poligon/world/water.h"

namespace poligon {

namespace {

std::string FirstWord(const std::string& line) {
    std::istringstream words(line);
    std::string word;
    words >> word;
    return word;
}

bool IsLandLine(const std::string& line) {
    const std::vector<std::string>& words = GetLevelLandWords();
    return std::find(words.begin(), words.end(), FirstWord(line)) != words.end();
}

// Kinds made by the engine, with how they are drawn (small, one level, short shadows).
bool MakeProceduralModel(const std::string& name, Model& model, PlantSettings& settings) {
    settings = PlantSettings();
    settings.split_variants = true;
    settings.level_distances = {45.0f};
    settings.shadow_distance = 20.0f;
    const auto wind = [&settings](float bend, float flutter) {
        settings.wind_bend = bend;
        settings.wind_flutter = flutter;
    };
    if (name == "procedural/reed") {
        model = MakeReedModel(11u);
        wind(3.0f, 1.2f);
    } else if (name == "procedural/cattail") {
        model = MakeCattailModel(12u);
        wind(2.0f, 0.8f);
    } else if (name == "procedural/water_lily") {
        model = MakeWaterLilyModel(13u);
    } else if (name == "procedural/short_grass") {
        model = MakeGrassModel(21u, 6, 0.12f, 0.3f, 10, 16);
        wind(7.0f, 1.5f);
        settings.level_distances = {30.0f};
    } else if (name == "procedural/meadow_grass") {
        model = MakeGrassModel(22u, 6, 0.4f, 0.8f, 8, 14);
        wind(5.0f, 1.5f);
    } else if (name == "procedural/flowers") {
        model = MakeFlowerModel(23u);
        wind(5.0f, 1.0f);
    } else {
        return false;
    }
    return true;
}

// "plant" rules that share one grid, with their kinds. Shared with the planters, which run on
// loading threads: never changed once made.
struct PlantGroup {
    std::vector<PlantRule> rules;
    std::vector<const PlantKind*> kinds;
    std::vector<int> variant_counts;
};

// 0 to 1, of a place alone.
float PlaceNumber(glm::vec2 place) {
    std::uint32_t value = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(place.x * 100.0f))) * 73856093u;
    value ^= static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(place.y * 100.0f))) * 19349663u;
    value ^= value >> 15;
    value *= 2246822519u;
    value ^= value >> 13;
    return static_cast<float>(value & 0xFFFFFu) / 1048576.0f;
}

} // namespace

const std::vector<std::string>& GetLevelLandWords() {
    static const std::vector<std::string> words = [] {
        std::vector<std::string> all = GetPlantRuleWords();
        for (const std::string& word : GetGroundLayerWords()) {
            if (std::find(all.begin(), all.end(), word) == all.end()) {
                all.push_back(word);
            }
        }
        return all;
    }();
    return words;
}

bool ReadLevelLand(const Level& level, std::vector<GroundLayer>& layers, std::vector<PlantRule>& rules, std::string& error) {
    std::vector<std::pair<int, std::string>> lines;
    for (const std::pair<int, std::string>& line : level.other_lines) {
        if (IsLandLine(line.second)) {
            lines.push_back(line);
        }
    }
    return ParseGroundLayers(lines, layers, error) && ParsePlantRules(lines, rules, error);
}

void WriteLevelLand(Level& level, const std::vector<GroundLayer>& layers, const std::vector<PlantRule>& rules) {
    std::vector<std::pair<int, std::string>> lines;
    for (const std::pair<int, std::string>& line : level.other_lines) {
        if (!IsLandLine(line.second)) {
            lines.push_back(line);
        }
    }
    for (const std::string& line : WriteGroundLayers(layers)) {
        lines.emplace_back(0, line);
    }
    for (const std::string& line : WritePlantRules(rules)) {
        lines.emplace_back(0, line);
    }
    level.other_lines = std::move(lines);
}

bool CheckLevelLand(const Level& level, std::string& error) {
    std::vector<GroundLayer> layers;
    std::vector<PlantRule> rules;
    if (level.world.empty()) {
        error = "the level names no streamed world";
        return false;
    }
    if (!ReadLevelLand(level, layers, rules, error)) {
        return false;
    }
    const TerrainGeneratorSettings& terrain = level.terrain;
    const auto is_multiple = [](double value, double step) {
        const double ratio = value / step;
        return ratio >= 1.0 - 1e-4 && std::fabs(ratio - std::round(ratio)) < 1e-4;
    };
    if (level.land_source == LevelLandSource::Heights) {
        // A file's size is known when it is read (LoadLevelLandHeights checks it then).
        const LevelLandHeights& land = level.land;
        const double spacing = static_cast<double>(land.spacing);
        const double points = level.world_patch_size / spacing;
        bool power = false;
        for (double size = 64.0; size <= 4096.0; size *= 2.0) {
            power = power || std::fabs(points - size) < 1e-6;
        }
        if (!(spacing > 0.0) || !is_multiple(static_cast<double>(land.map_spacing), spacing)) {
            error = "land.map_spacing must be a whole multiple of land.spacing";
        } else if (land.heights.empty() && (!is_multiple(static_cast<double>(land.size_x), static_cast<double>(land.map_spacing)) ||
                                            !is_multiple(static_cast<double>(land.size_z), static_cast<double>(land.map_spacing)) ||
                                            static_cast<double>(std::max(land.size_x, land.size_z)) / spacing > 16384.0)) {
            error = "land.size must be a whole number of land.map_spacing, at most 16384 height points";
        } else if (!power || !is_multiple(level.world_patch_size, 32.0) || !is_multiple(level.world_patch_size, static_cast<double>(land.map_spacing))) {
            error = "world.patch_size must be 64, 128, 256... height points, a whole number of 32 m and of map points";
        } else if (!is_multiple(static_cast<double>(level.world_background_spacing), spacing)) {
            error = "world.background_spacing must be a whole multiple of land.spacing";
        } else {
            return true;
        }
        return false;
    }
    const double spacing = static_cast<double>(terrain.spacing);
    if (!(spacing > 0.0)) {
        error = "terrain.spacing must be above zero";
    } else if (!is_multiple(static_cast<double>(terrain.coarse_spacing), spacing) ||
               !is_multiple(static_cast<double>(terrain.map_spacing), spacing)) {
        error = "terrain.coarse_spacing and terrain.map_spacing must be whole multiples of terrain.spacing";
    } else if (terrain.size < 64.0f * terrain.coarse_spacing || !is_multiple(static_cast<double>(terrain.size), spacing) ||
               !is_multiple(static_cast<double>(terrain.size), static_cast<double>(terrain.coarse_spacing)) ||
               !is_multiple(static_cast<double>(terrain.size), static_cast<double>(terrain.map_spacing))) {
        error = "terrain.size must be at least 64 coarse spacings and a whole number of every spacing";
    } else if (static_cast<double>(terrain.size) / spacing > 16384.0) {
        error = "terrain.size is more than 16384 height points: the generator holds the whole land in memory";
    } else if ((terrain.outlet_edges & 15) == 0) {
        error = "terrain.outlet_edges must name at least one edge (1, 2, 4, 8 or their sum)";
    } else if (terrain.erosion_steps < 0 || terrain.thermal_iterations < 0 || !(terrain.relief > 0.0f)) {
        error = "terrain step counts must not be negative and terrain.relief must be above zero";
    } else {
        // Terrain patches are 64, 128, 256... height points; plant cells 32 m, sky points 4 m.
        const double points = level.world_patch_size / spacing;
        bool power = false;
        for (double size = 64.0; size <= 4096.0; size *= 2.0) {
            power = power || std::fabs(points - size) < 1e-6;
        }
        if (!power || !is_multiple(level.world_patch_size, 32.0) ||
            !is_multiple(level.world_patch_size, static_cast<double>(terrain.map_spacing))) {
            error = "world.patch_size must be 64, 128, 256... height points, a whole number of 32 m and of map points";
        } else if (!is_multiple(static_cast<double>(level.world_background_spacing), spacing)) {
            error = "world.background_spacing must be a whole multiple of terrain.spacing";
        } else {
            return true;
        }
    }
    return false;
}

bool IsLevelLandCooked(const Level& level, const std::string& folder) {
    std::vector<GroundLayer> layers;
    std::vector<PlantRule> rules;
    std::string error;
    return !level.world.empty() && ReadLevelLand(level, layers, rules, error) && IsLevelWorldCooked(level, layers, folder.c_str());
}

struct LevelLand::Impl {
    LevelLandServices services;
    LevelLandSettings settings;
    Level level;
    std::vector<GroundLayer> layers;
    std::vector<std::string> warnings;
    bool open = false;
    LevelStart start;

    AssetLibrary land_files;  // of LevelLandSettings::folder
    std::unique_ptr<LandFromFiles> cooked;
    std::unique_ptr<LandWithStrokes> land;  // the cooked one with the strokes over it
    std::unique_ptr<StreamingGrid> grid;
    TextureHandle ground_colors;
    TextureHandle ground_normals;

    // What does not change with the plant rules, with a streamer of its own.
    TerrainOcclusion occlusion;
    std::unique_ptr<Terrain> terrain;
    std::unique_ptr<TerrainPatchSource> terrain_source;
    LandColorFiles color_files;  // the land's color, when it was cooked with one
    std::unique_ptr<TerrainPhysicsSource> terrain_bodies;
    std::unique_ptr<WaterPatchSource> water;
    std::unique_ptr<WorldStreamer> land_streamer;

    // What the plant rules make: made again by RebuildPlants.
    std::unique_ptr<Vegetation> vegetation;
    std::map<std::string, std::unique_ptr<PlantKind>> kinds;
    std::shared_ptr<const std::vector<PlantGroup>> groups;
    Planter planter;
    std::unique_ptr<PlantPatchSource> plants;
    std::unique_ptr<PlantColliderSource> plant_bodies;
    std::unique_ptr<SkyOcclusionPatchSource> sky;
    std::unique_ptr<GroundCover> ground_cover;
    std::unique_ptr<WorldStreamer> plant_streamer;

    // Models made by code, kept over RebuildPlants.
    std::map<std::string, std::unique_ptr<LoadedModel>> procedural;

    GraphicsQuality applied_quality;
    bool quality_applied = false;
    glm::dvec3 camera{0.0};
    bool updated = false;
    std::vector<glm::dvec3> required;
    int terrain_index = -1;
    int water_index = -1;
    int bodies_index = -1;
    int plants_index = -1;
    int sky_index = -1;
    int plant_bodies_index = -1;
    std::vector<PlantRule> made_rules;        // the plants were made with
    std::set<std::string> added_kinds;        // of plant strokes, whose kinds are made
    std::set<PatchCoord> waiting_for_plants;  // touched while a brush was drawn
    int touched = 0;
    // A stroke being drawn: the heights with it, and how long each point of it has been held in them.
    std::map<PatchCoord, HeightMap> live_heights;
    std::vector<float> live_amounts;
    std::set<PatchCoord> live_patches;
    void ShowLiveGround(const LandStroke& stroke);

    void Warn(const std::string& text) { warnings.push_back(text); }

    // At a place of the map.
    std::shared_ptr<const LandPatch> PatchAt(double x, double z) const {
        const StreamingGridSettings& info = land->GetInfo().grid;
        const PatchCoord patch{std::clamp(static_cast<int>(std::floor(x / info.patch_size)), 0, info.patch_count_x - 1),
                               std::clamp(static_cast<int>(std::floor(z / info.patch_size)), 0, info.patch_count_z - 1)};
        return land->GetPatch(patch);
    }

    // At a place of the world.
    double HeightAt(double x, double z) const {
        const glm::dvec3& origin = level.world_origin;
        return origin.y + static_cast<double>(PatchAt(x - origin.x, z - origin.z)->maps.height.GetHeight(static_cast<float>(x - origin.x), static_cast<float>(z - origin.z)));
    }

    void ChooseStart() {
        start = LevelStart();
        const LandInfo& info = land->GetInfo();
        const glm::dvec2 corner(level.world_origin.x, level.world_origin.z);
        glm::dvec2 place = corner + glm::dvec2(static_cast<double>(info.size_x) * 0.5, static_cast<double>(info.size_z) * 0.5);
        if (!level.start_at_lake) {
            place = level.start_position;
            start.turn_degrees = level.start_turn_degrees;
        } else if (info.has_lake_viewpoint) {
            place = corner + glm::dvec2(info.lake_viewpoint.position);
            start.turn_degrees = info.lake_viewpoint.yaw_degrees;
        } else {
            Warn("the land has no place above a lake; the player starts in its middle");
        }
        start.position = glm::dvec3(place.x, HeightAt(place.x, place.y), place.y);
    }

    void MakeGroundMaterial(TerrainMaterial& material) {
        if (LoadGroundTextures(material)) {
            return;
        }
        // No textures: plain earth everywhere, so that the land does not look like snow.
        const Image earth = MakeSolidImage(4, 4, 118, 108, 76);
        const Image flat = MakeSolidImage(4, 4, 128, 128, 255);
        TextureOptions data;
        data.is_color = false;
        ground_colors = services.renderer->CreateTextureArray(&earth, 1);
        ground_normals = services.renderer->CreateTextureArray(&flat, 1, data);
        material.colors = ground_colors;
        material.normals = ground_normals;
        material.layer_count = 1;
        material.steep_start_degrees = 90.0f;
    }

    bool LoadGroundTextures(TerrainMaterial& material) {
        std::vector<CompressedImage> colors;
        std::vector<CompressedImage> normals;
        for (size_t i = 0; i < layers.size(); ++i) {
            std::string error = "no assets";
            const CompressedImage* color =
                services.assets != nullptr ? services.assets->LoadImage(layers[i].texture + "_color", error) : nullptr;
            const CompressedImage* normal = color != nullptr ? services.assets->LoadImage(layers[i].texture + "_normal", error) : nullptr;
            if (normal == nullptr) {
                Warn("ground layer \"" + layers[i].texture + "\": " + error + "; the ground is drawn without textures");
                return false;
            }
            colors.push_back(*color);
            normals.push_back(*normal);
            material.tile_sizes[i] = layers[i].tile_size;
        }
        if (colors.empty()) {
            return false;
        }
        ground_colors = services.renderer->CreateTextureArray(colors.data(), static_cast<int>(colors.size()));
        ground_normals = services.renderer->CreateTextureArray(normals.data(), static_cast<int>(normals.size()));
        material.colors = ground_colors;
        material.normals = ground_normals;
        material.layer_count = static_cast<int>(colors.size());
        material.steep_start_degrees = 90.0f;  // the layers' own slope conditions decide
        return true;
    }

    // The kind of a name, made when first asked for; nullptr when its model cannot be had.
    const PlantKind* FindKind(const std::string& name) {
        const auto found = kinds.find(name);
        if (found != kinds.end()) {
            return found->second.get();
        }
        std::unique_ptr<PlantKind>& kind = kinds[name];
        PlantSettings plant;
        const LoadedModel* model = nullptr;
        Model made;
        if (MakeProceduralModel(name, made, plant)) {
            std::unique_ptr<LoadedModel>& kept = procedural[name];
            if (!kept) {
                kept = std::make_unique<LoadedModel>(UploadLoadedModel(*services.renderer, made));
            }
            model = kept.get();
        } else {
            std::string error = "no assets";
            if (services.assets != nullptr) {
                model = services.assets->LoadModel(*services.renderer, name, error);
                if (model != nullptr && !LoadPlantSettings(*services.assets, name, plant, error)) {
                    model = nullptr;
                }
            }
            if (model == nullptr) {
                Warn("plants \"" + name + "\" are left out: " + error);
                return nullptr;
            }
        }
        kind = std::make_unique<PlantKind>(MakePlantKind(*model, plant, *vegetation));
        return kind.get();
    }

    void RemovePlants() {
        if (plant_streamer) {
            plant_streamer->DetachAll();
        }
        plant_streamer.reset();
        plants.reset();
        plant_bodies.reset();
        if (sky && services.renderer != nullptr) {
            services.renderer->SetSkyOcclusion(nullptr);
        }
        sky.reset();
        ground_cover.reset();
        planter = nullptr;
        groups.reset();
        kinds.clear();
        vegetation.reset();
        quality_applied = false;
    }

    void MakePlants(const std::vector<PlantRule>& rules) {
        made_rules = rules;
        RemovePlants();
        vegetation = std::make_unique<Vegetation>();
        vegetation->SetCellOrigin(glm::dvec2(level.world_origin.x, level.world_origin.z));
        vegetation->SetOcclusion(&occlusion);
        // Every model the rules name, read on loading threads at once.
        if (services.assets != nullptr) {
            std::vector<std::string> names;
            for (const PlantRule& rule : rules) {
                if (rule.kind.rfind("procedural/", 0) != 0 && services.assets->Exists(rule.kind)) {
                    names.push_back(rule.kind);
                }
            }
            services.assets->RequestModels(names);
            services.assets->FinishLoading(*services.renderer);
        }

        // Kinds that strokes plant, beside the rules: one rule each, kept where the strokes say.
        added_kinds.clear();
        for (const std::shared_ptr<const LandStroke>& stroke : land->GetStrokes()) {
            if (stroke->kind == LandStroke::Kind::Plant) {
                added_kinds.insert(stroke->what);
            }
        }
        auto added = std::make_shared<std::vector<PlantGroup>>();
        for (const std::string& name : added_kinds) {
            const PlantKind* kind = FindKind(name);
            if (kind == nullptr || kind->variants.empty()) {
                continue;
            }
            PlantRule rule;
            rule.kind = name;
            for (const PlantRule& own : rules) {
                if (own.kind == name && !own.is_cover) {
                    rule = own;
                    break;
                }
            }
            rule.conditions = MapConditions();
            if (!rule.on_water) {
                rule.conditions.water_depth = {0.0f, 0.0f, 0.01f};
            }
            rule.patch_size = 0.0f;
            rule.area = 0.0f;
            rule.group.clear();
            rule.seed += 7001;
            PlantGroup group;
            group.rules.push_back(rule);
            group.kinds.push_back(kind);
            group.variant_counts.push_back(static_cast<int>(kind->variants.size()));
            added->push_back(std::move(group));
        }

        auto made = std::make_shared<std::vector<PlantGroup>>();
        std::vector<std::string> group_names;
        for (size_t i = 0; i < rules.size(); ++i) {
            const PlantRule& rule = rules[i];
            const PlantKind* kind = rule.is_cover ? nullptr : FindKind(rule.kind);
            if (kind == nullptr || kind->variants.empty()) {
                continue;
            }
            const std::string name = rule.group.empty() ? "#" + std::to_string(i) : rule.group;
            const size_t index = static_cast<size_t>(std::find(group_names.begin(), group_names.end(), name) - group_names.begin());
            if (index == group_names.size()) {
                group_names.push_back(name);
                made->emplace_back();
            }
            PlantGroup& group = (*made)[index];
            group.rules.push_back(rule);
            group.kinds.push_back(kind);
            group.variant_counts.push_back(static_cast<int>(kind->variants.size()));
        }
        groups = made;
        const LandInfo& info = land->GetInfo();
        const float everywhere = info.size_x + info.size_z;
        const glm::dvec3 origin = level.world_origin;
        const glm::vec2 center(static_cast<float>(start.position.x - origin.x), static_cast<float>(start.position.z - origin.z));
        planter = [shared = groups, added, everywhere, center, origin, strokes = land.get()](const LandPatch& patch, glm::vec2 low, glm::vec2 high,
                                                                                     std::vector<PlacedPlant>& out) {
            const size_t own = shared->size();
            for (size_t index = 0; index < own + added->size(); ++index) {
                const PlantGroup& group = index < own ? (*shared)[index] : (*added)[index - own];
                std::vector<const PlantRule*> group_rules;
                for (const PlantRule& rule : group.rules) {
                    group_rules.push_back(&rule);
                }
                // A place's own number against the share the strokes leave or add there.
                const auto keep = [&](int rule, glm::vec2 place) {
                    const std::string& kind = group.rules[static_cast<size_t>(rule)].kind;
                    const float share = index < own ? strokes->GetKeptShare(place, kind) : strokes->GetAddedShare(place, kind);
                    return share >= 1.0f || (share > 0.0f && PlaceNumber(place) < share);
                };
                for (const auto& [rule, placement] :
                     PlacePlantGroupInRectangle(patch.maps, group_rules, center, everywhere, low, high, group.variant_counts, keep)) {
                    const PlantKind& kind = *group.kinds[static_cast<size_t>(rule)];
                    const PlantVariant& variant = kind.variants[static_cast<size_t>(placement.variant)];
                    const float sink = group.rules[static_cast<size_t>(rule)].sink;
                    PlacedPlant plant;
                    plant.kind = &kind;
                    plant.variant = placement.variant;
                    plant.foot = origin + glm::dvec3(static_cast<double>(placement.position.x),
                                                     static_cast<double>(placement.height - variant.height * placement.scale * sink),
                                                     static_cast<double>(placement.position.y));
                    plant.turn = placement.turn;
                    plant.scale = placement.scale;
                    out.push_back(plant);
                }
            }
        };

        plant_streamer = std::make_unique<WorldStreamer>(*grid);
        plant_streamer->SetSynchronous(settings.synchronous);
        plants = std::make_unique<PlantPatchSource>(*vegetation, *land, planter);
        plants_index = plant_streamer->AddSource(*plants, settings.plant_window, StreamingMode::Background);
        sky = std::make_unique<SkyOcclusionPatchSource>(*land, settings.sky_window, 4.0f,
                                                        static_cast<float>(std::min(160.0, info.grid.patch_size)));
        sky->SetCanopy(planter);
        sky_index = plant_streamer->AddSource(*sky, settings.sky_window, StreamingMode::Background);
        services.renderer->SetSkyOcclusion(sky.get());
        if (services.physics != nullptr) {
            plant_bodies = std::make_unique<PlantColliderSource>(*services.physics, *land, planter);
            plant_bodies_index = plant_streamer->AddSource(*plant_bodies, settings.collision_window, StreamingMode::Immediate);
        }
        MakeGroundCover(rules);
    }

    // Clearings in the ground cover; without any the mask is left out.
    void SetCoverMask() {
        bool clears = false;
        for (const std::shared_ptr<const LandStroke>& stroke : land->GetStrokes()) {
            clears = clears || (stroke->kind == LandStroke::Kind::Clear && stroke->what.empty());
        }
        if (clears) {
            const glm::dvec2 corner(level.world_origin.x, level.world_origin.z);
            ground_cover->SetMask([strokes = land.get(), corner](const glm::dvec2& place) { return strokes->GetKeptShare(glm::vec2(place - corner), std::string()); });
            masked = true;
        } else if (masked) {
            ground_cover->SetMask(nullptr);
            masked = false;
        }
    }
    bool masked = false;

    // One layer per variant of a rule's kind, sharing the rule's density between them. A kind's
    // levels are cut at the radius, so that plants fade out before their cell goes. Dense cover
    // (more than a plant per square meter: grass) casts shadows only at the camera's feet.
    void MakeGroundCover(const std::vector<PlantRule>& rules) {
        ground_cover = std::make_unique<GroundCover>(*terrain, settings.ground_cover_radius);
        ground_cover->GetVegetation().SetOcclusion(&occlusion);
        ground_cover->SetLand(land.get());
        SetCoverMask();
        for (const PlantRule& rule : rules) {
            const PlantKind* kind = rule.is_cover ? FindKind(rule.kind) : nullptr;
            if (kind == nullptr) {
                continue;
            }
            const std::vector<PlantVariant>& variants = kind->variants;
            const size_t every_nth = static_cast<size_t>(std::max(rule.every_nth, 1));
            const float shadow_limit = rule.density > 1.0f ? 8.0f : 20.0f;
            for (size_t i = 0; i < variants.size(); i += every_nth) {
                GroundCoverLayer layer;
                layer.species = variants[i].species;
                layer.species.shadow_distance = std::min(layer.species.shadow_distance, shadow_limit);
                std::vector<VegetationLevel>& levels = layer.species.levels;
                const float limit = settings.ground_cover_radius * 0.9f;
                for (size_t level_index = 0; level_index < levels.size(); ++level_index) {
                    if (levels[level_index].max_distance >= limit || level_index + 1 == levels.size()) {
                        levels[level_index].max_distance = std::min(levels[level_index].max_distance, limit);
                        levels.resize(level_index + 1);
                        break;
                    }
                }
                layer.density = rule.density / static_cast<float>((variants.size() + every_nth - 1) / every_nth);
                layer.scale_min = rule.scale_min;
                layer.scale_max = rule.scale_max;
                if (rule.patch_size > 0.0f) {
                    layer.patch_size = rule.patch_size;
                    layer.patch_threshold = 1.0f - rule.patch_cover;
                    layer.patch_softness = 0.25f;
                }
                layer.max_slope_degrees = 90.0f;  // the rule's conditions decide
                layer.align_to_ground = rule.align_to_ground;
                layer.sink_meters = rule.sink * variants[i].height * (rule.scale_min + rule.scale_max) * 0.5f;
                layer.seed = rule.seed * 100 + static_cast<int>(i);
                layer.conditions = rule.conditions;
                ground_cover->AddLayer(layer);
            }
        }
    }

    void ApplyQuality(const GraphicsQuality& quality) {
        if (quality_applied && quality.vegetation_detail == applied_quality.vegetation_detail &&
            quality.vegetation_shadow == applied_quality.vegetation_shadow &&
            quality.ground_cover_density == applied_quality.ground_cover_density &&
            quality.ground_cover_radius == applied_quality.ground_cover_radius && quality.terrain_detail == applied_quality.terrain_detail) {
            return;
        }
        vegetation->SetDistanceScale(quality.vegetation_detail, quality.vegetation_shadow);
        // The cover plants' distances shrink with its radius, so that they still fade out before
        // their cells are dropped.
        ground_cover->SetRadius(settings.ground_cover_radius * quality.ground_cover_radius);
        ground_cover->GetVegetation().SetDistanceScale(quality.ground_cover_radius, quality.vegetation_shadow);
        if (!quality_applied || quality.ground_cover_density != applied_quality.ground_cover_density) {
            ground_cover->SetDensityScale(quality.ground_cover_density);
        }
        terrain->SetDetail(settings.terrain_detail * quality.terrain_detail);
        applied_quality = quality;
        quality_applied = true;
    }

    void Close() {
        RemovePlants();
        if (land_streamer) {
            land_streamer->DetachAll();
        }
        land_streamer.reset();
        terrain_source.reset();
        terrain_bodies.reset();
        water.reset();
        terrain.reset();
        if (services.renderer != nullptr) {
            for (auto& [name, model] : procedural) {
                if (model) {
                    DestroyRenderModel(*services.renderer, model->render);
                }
            }
            if (ground_colors.id != 0) {
                services.renderer->DestroyTexture(ground_colors);
                services.renderer->DestroyTexture(ground_normals);
            }
        }
        procedural.clear();
        grid.reset();
        land.reset();
        cooked.reset();
        open = false;
    }
};

LevelLand::LevelLand() : impl_(std::make_unique<Impl>()) {}

LevelLand::~LevelLand() {
    impl_->Close();
}

bool LevelLand::Open(const LevelLandServices& services, const Level& level, const LevelLandSettings& settings, std::string& error) {
    Impl& impl = *impl_;
    if (impl.open) {
        error = "the land is open already";
        return false;
    }
    impl.services = services;
    impl.settings = settings;
    impl.level = level;
    std::vector<PlantRule> rules;
    if (!CheckLevelLand(level, error) || !ReadLevelLand(level, impl.layers, rules, error)) {
        return false;
    }
    const AssetLibrary* files = services.assets;
    if (!settings.folder.empty()) {
        bool cooked = false;
        if (settings.cook && settings.cooker != nullptr) {
            // Only a program that cooks makes the folder: a game without its land leaves nothing behind.
            std::error_code ec;
            std::filesystem::create_directories(settings.folder, ec);
            if (!settings.cooker(level, settings.folder, cooked, error)) {
                return false;
            }
        } else if (!IsLevelWorldCooked(level, impl.layers, settings.folder.c_str())) {
            // Only the tool side cooks land (CookLevelLand): a game reads what was cooked for it.
            error = "the land \"" + level.world + "\" is not cooked in " + settings.folder + ", or with other settings" +
                    (settings.cook ? std::string(": cook it with the editor, poligon release or asset_cooker --level") : std::string());
            return false;
        }
        if (!impl.land_files.Open(settings.folder.c_str(), error)) {
            return false;
        }
        files = &impl.land_files;
    }
    if (files == nullptr) {
        error = "no folder and no assets to read the land \"" + level.world + "\" from";
        return false;
    }
    impl.cooked = std::make_unique<LandFromFiles>(*files, level.world, level.world_origin);
    if (!impl.cooked->IsOpen()) {
        error = impl.cooked->GetError();
        impl.cooked.reset();
        return false;
    }
    impl.land = std::make_unique<LandWithStrokes>(*impl.cooked, impl.layers, settings.strokes);
    const LandInfo& info = impl.land->GetInfo();
    StreamingGridSettings grid = info.grid;
    grid.origin = glm::dvec2(level.world_origin.x, level.world_origin.z);
    impl.grid = std::make_unique<StreamingGrid>(grid);
    impl.ChooseStart();
    impl.land_streamer = std::make_unique<WorldStreamer>(*impl.grid);
    impl.land_streamer->SetSynchronous(settings.synchronous);
    if (services.renderer != nullptr) {
        TerrainConfig config;
        config.detail = settings.terrain_detail;
        impl.MakeGroundMaterial(config.material);
        const int side = 2 * settings.terrain_window + 2;
        impl.terrain = std::make_unique<Terrain>(*services.renderer, info, config, side * side);
        impl.occlusion.SetFloor(&info.occlusion_floor, info.world_origin);
        impl.terrain->SetOcclusion(&impl.occlusion);
        // The land's color (land_color.h): its background now, each patch's with the patch.
        if (impl.color_files.Open(*files, level.world, error)) {
            std::vector<CompressedImage> background;
            if (!impl.color_files.ReadBackground(background, error)) {
                return false;
            }
            impl.terrain->SetColor(impl.color_files.GetInfo(), background);
        } else if (!error.empty()) {
            return false;
        }
        impl.terrain_source = std::make_unique<TerrainPatchSource>(*impl.terrain, *impl.land, impl.color_files.IsOpen() ? &impl.color_files : nullptr);
        impl.water = std::make_unique<WaterPatchSource>(*services.renderer, *impl.land);
        impl.terrain_index = impl.land_streamer->AddSource(*impl.terrain_source, settings.terrain_window, StreamingMode::Background);
        impl.water_index = impl.land_streamer->AddSource(*impl.water, settings.terrain_window, StreamingMode::Background);
    }
    if (services.physics != nullptr) {
        impl.terrain_bodies = std::make_unique<TerrainPhysicsSource>(*services.physics, *impl.land);
        impl.bodies_index = impl.land_streamer->AddSource(*impl.terrain_bodies, settings.collision_window, StreamingMode::Immediate);
    }
    if (services.renderer != nullptr) {
        impl.MakePlants(rules);
    }
    impl.open = true;
    return true;
}

bool LevelLand::IsOpen() const {
    return impl_->open;
}

const std::vector<std::string>& LevelLand::GetWarnings() const {
    return impl_->warnings;
}

bool LevelLand::RebuildPlants(const Level& level, std::string& error) {
    Impl& impl = *impl_;
    std::vector<GroundLayer> layers;
    std::vector<PlantRule> rules;
    if (!ReadLevelLand(level, layers, rules, error)) {
        return false;
    }
    if (impl.services.renderer == nullptr) {
        return true;
    }
    impl.warnings.clear();
    impl.level.start_at_lake = level.start_at_lake;
    impl.level.start_position = level.start_position;
    impl.level.start_turn_degrees = level.start_turn_degrees;
    impl.ChooseStart();
    impl.MakePlants(rules);
    if (impl.plant_bodies) {
        impl.plant_streamer->RequirePatches(impl.required);
    }
    return true;
}

void LevelLand::SetWater(const WaterMaterial& water) {
    impl_->level.water = water;
}

void LevelLand::SetStrokes(const LandStrokes& strokes, bool plants) {
    Impl& impl = *impl_;
    std::set<PatchCoord> changed = impl.land->SetStrokes(strokes);
    changed.insert(impl.live_patches.begin(), impl.live_patches.end());
    impl.live_patches.clear();
    impl.live_heights.clear();
    impl.live_amounts.clear();
    impl.touched = static_cast<int>(changed.size());
    const std::vector<PatchCoord> patches(changed.begin(), changed.end());
    if (impl.terrain_index >= 0) {
        impl.land_streamer->Reload(impl.terrain_index, patches, true);
        impl.land_streamer->Reload(impl.water_index, patches, false);
    }
    if (impl.bodies_index >= 0) {
        impl.land_streamer->Reload(impl.bodies_index, patches, true);
    }
    impl.waiting_for_plants.insert(changed.begin(), changed.end());
    if (!plants || !impl.plant_streamer || impl.waiting_for_plants.empty()) {
        return;
    }
    std::set<std::string> added;
    for (const std::shared_ptr<const LandStroke>& stroke : strokes) {
        if (stroke->kind == LandStroke::Kind::Plant) {
            added.insert(stroke->what);
        }
    }
    const std::vector<PatchCoord> waiting(impl.waiting_for_plants.begin(), impl.waiting_for_plants.end());
    impl.waiting_for_plants.clear();
    if (added != impl.added_kinds) {
        impl.MakePlants(std::vector<PlantRule>(impl.made_rules));  // a kind that was not there
        if (impl.plant_bodies) {
            impl.plant_streamer->RequirePatches(impl.required);
        }
        return;
    }
    impl.plant_streamer->Reload(impl.plants_index, waiting, false);
    impl.plant_streamer->Reload(impl.sky_index, waiting, false);
    if (impl.plant_bodies_index >= 0) {
        impl.plant_streamer->Reload(impl.plant_bodies_index, waiting, true);
    }
    impl.SetCoverMask();
    if (impl.ground_cover) {
        impl.ground_cover->SetMaps(nullptr, glm::dvec2(0.0));  // every cell is grown again
        impl.ground_cover->SetLand(impl.land.get());
    }
}

void LevelLand::Impl::ShowLiveGround(const LandStroke& stroke) {
    // What came to it since.
    glm::vec2 low(std::numeric_limits<float>::max());
    glm::vec2 high(std::numeric_limits<float>::lowest());
    live_amounts.resize(stroke.amounts.size(), 0.0f);
    for (size_t i = 0; i < stroke.amounts.size(); ++i) {
        if (stroke.amounts[i] > live_amounts[i]) {
            live_amounts[i] = stroke.amounts[i];
            low = glm::min(low, stroke.points[i] - glm::vec2(stroke.radius));
            high = glm::max(high, stroke.points[i] + glm::vec2(stroke.radius));
        }
    }
    const float size = static_cast<float>(land->GetInfo().grid.patch_size);
    for (const PatchCoord patch : land->FindTouched(stroke)) {
        const glm::vec2 corner(static_cast<float>(patch.x) * size, static_cast<float>(patch.z) * size);
        if (!terrain->HasPatch(patch) || low.x >= corner.x + size || low.y >= corner.y + size || high.x <= corner.x || high.y <= corner.y) {
            continue;
        }
        Image weights[2];
        land->MakeGround(stroke, patch, weights);
        if (weights[0].pixels.empty() || weights[1].pixels.empty() || weights[0].width < 2) {
            continue;
        }
        TerrainPatchGround ground;
        ground.low_weights = &weights[0];
        ground.high_weights = &weights[1];
        const int last = weights[0].width - 1;
        const float step = size / static_cast<float>(last);
        const glm::ivec2 from = glm::clamp(glm::ivec2(glm::floor((low - corner) / step)), glm::ivec2(0), glm::ivec2(last));
        const glm::ivec2 to = glm::clamp(glm::ivec2(glm::ceil((high - corner) / step)), glm::ivec2(0), glm::ivec2(last));
        terrain->SetPatchGround(patch, ground, from.x, from.y, to.x - from.x + 1, to.y - from.y + 1);
        live_patches.insert(patch);
    }
}

void LevelLand::ShowLive(const LandStroke& stroke) {
    Impl& impl = *impl_;
    if (!impl.terrain || !stroke.IsHeld()) {
        return;
    }
    if (stroke.kind == LandStroke::Kind::Ground) {
        impl.ShowLiveGround(stroke);
        return;
    }
    if (!stroke.IsHeight()) {
        return;
    }
    const LandInfo& info = impl.land->GetInfo();
    const int last_x = static_cast<int>(std::lround(info.size_x / info.spacing));
    const int last_z = static_cast<int>(std::lround(info.size_z / info.spacing));
    const int points = std::max(1, static_cast<int>(std::lround(info.grid.patch_size / static_cast<double>(info.spacing))));
    // What changed: between which points, and in which patches.
    glm::ivec2 low(std::numeric_limits<int>::max());
    glm::ivec2 high(std::numeric_limits<int>::min());
    impl.live_amounts.resize(stroke.amounts.size(), 0.0f);
    for (size_t i = 0; i < stroke.amounts.size(); ++i) {
        const float seconds = stroke.amounts[i] - impl.live_amounts[i];
        if (seconds <= 0.0f) {
            continue;
        }
        impl.live_amounts[i] = stroke.amounts[i];
        LandStroke dab = stroke;
        dab.points = {stroke.points[i]};
        dab.amounts = {seconds};
        std::vector<HeightMap*> maps;
        for (const PatchCoord patch : impl.land->FindTouched(dab)) {
            auto found = impl.live_heights.find(patch);
            if (found == impl.live_heights.end()) {
                found = impl.live_heights.emplace(patch, impl.land->GetPatch(patch)->maps.height).first;
            }
            maps.push_back(&found->second);
        }
        const glm::vec2 reach(stroke.radius);
        low = glm::min(low, glm::ivec2(glm::floor((dab.points[0] - reach) / info.spacing)));
        high = glm::max(high, glm::ivec2(glm::ceil((dab.points[0] + reach) / info.spacing)));
        const HeightMap* last = nullptr;
        PatchCoord last_coord{-1, -1};
        const auto get = [&](int px, int pz) {
            const int x = std::clamp(px, 0, last_x);
            const int z = std::clamp(pz, 0, last_z);
            const PatchCoord coord{std::min(x / points, info.grid.patch_count_x - 1), std::min(z / points, info.grid.patch_count_z - 1)};
            if (last == nullptr || !(coord == last_coord)) {
                const auto found = impl.live_heights.find(coord);
                if (found != impl.live_heights.end()) {
                    last = &found->second;
                    last_coord = coord;
                } else if (last == nullptr) {
                    last = &impl.live_heights.begin()->second;
                }
            }
            const int ix = std::clamp(x - last->first_x, 0, last->width - 1);
            const int iz = std::clamp(z - last->first_z, 0, last->depth - 1);
            return last->heights[static_cast<size_t>(iz) * static_cast<size_t>(last->width) + static_cast<size_t>(ix)];
        };
        const auto set = [&maps](int x, int z, float height) {
            for (HeightMap* map : maps) {
                const int ix = x - map->first_x;
                const int iz = z - map->first_z;
                if (ix >= 0 && iz >= 0 && ix < map->width && iz < map->depth) {
                    map->heights[static_cast<size_t>(iz) * static_cast<size_t>(map->width) + static_cast<size_t>(ix)] = height;
                }
            }
        };
        PutLandDab(dab, dab.points[0], seconds, info.spacing, 0, 0, last_x, last_z, get, set);
    }
    for (const auto& [patch, heights] : impl.live_heights) {
        const bool overlaps = low.x < heights.first_x + heights.width && low.y < heights.first_z + heights.depth && high.x >= heights.first_x && high.y >= heights.first_z;
        if (overlaps) {
            impl.terrain->SetPatchHeights(patch, heights, low.x, low.y, high.x, high.y);
            impl.live_patches.insert(patch);
        }
    }
}

int LevelLand::GetTouchedPatchCount() const {
    return impl_->touched;
}

void LevelLand::RequirePatches(const std::vector<glm::dvec3>& positions) {
    Impl& impl = *impl_;
    impl.required = positions;
    impl.land_streamer->RequirePatches(positions);
    if (impl.plant_streamer) {
        impl.plant_streamer->RequirePatches(positions);
    }
}

void LevelLand::Update(const glm::dvec3& camera_position, const GraphicsQuality& quality) {
    Impl& impl = *impl_;
    impl.camera = camera_position;
    impl.updated = true;
    impl.land_streamer->Update(camera_position);
    if (impl.plant_streamer) {
        impl.plant_streamer->Update(camera_position);
        impl.ApplyQuality(quality);
    }
}

void LevelLand::FinishLoading() {
    impl_->land_streamer->FinishLoading();
    if (impl_->plant_streamer) {
        impl_->plant_streamer->FinishLoading();
    }
}

bool LevelLand::IsLoading() const {
    const Impl& impl = *impl_;
    if (!impl.updated || !impl.land_streamer) {
        return true;
    }
    return impl.land_streamer->GetStats().pending > 0 || (impl.plant_streamer && impl.plant_streamer->GetStats().pending > 0);
}

void LevelLand::Draw(const Camera& camera) {
    Impl& impl = *impl_;
    if (!impl.terrain || !impl.updated) {
        return;
    }
    Renderer& renderer = *impl.services.renderer;
    impl.occlusion.Update(camera.position);
    impl.terrain->Draw(camera);
    impl.water->Draw(renderer, impl.level.water);
    impl.vegetation->Draw(renderer, camera);
    impl.ground_cover->Update(camera.position);
    impl.ground_cover->Draw(renderer, camera);
}

const LandInfo& LevelLand::GetInfo() const {
    return impl_->land->GetInfo();
}

double LevelLand::GetHeight(double x, double z) const {
    return impl_->HeightAt(x, z);
}

float LevelLand::GetWaterDepth(double x, double z) const {
    const glm::dvec3& origin = impl_->level.world_origin;
    return impl_->PatchAt(x - origin.x, z - origin.z)->maps.GetWaterDepth(static_cast<float>(x - origin.x), static_cast<float>(z - origin.z));
}

LevelStart LevelLand::GetStart() const {
    return impl_->start;
}

bool LevelLand::FindGround(const glm::dvec3& origin, const glm::vec3& direction, double reach, glm::dvec3& place) const {
    const Impl& impl = *impl_;
    const LandInfo& info = impl.land->GetInfo();
    const glm::dvec3 forward = glm::normalize(glm::dvec3(direction));
    const auto above = [&](double distance, bool& inside) {
        const glm::dvec3 at = origin + forward * distance;
        const glm::dvec3 on_map = at - impl.level.world_origin;
        inside = on_map.x >= 0.0 && on_map.z >= 0.0 && on_map.x <= static_cast<double>(info.size_x) && on_map.z <= static_cast<double>(info.size_z);
        if (!inside) {
            return 1.0;
        }
        return at.y - (impl.terrain ? impl.terrain->GetHeight(at.x, at.z) : impl.HeightAt(at.x, at.z));
    };
    double before = 0.0;
    bool inside = false;
    if (above(0.0, inside) < 0.0) {
        return false;  // from under the ground
    }
    // Steps that grow with the distance, then the crossing halved down to a centimeter.
    for (double distance = 0.5; distance <= reach; distance += std::max(0.5, distance * 0.01)) {
        if (above(distance, inside) < 0.0) {
            double after = distance;
            while (after - before > 0.01) {
                const double middle = (before + after) * 0.5;
                (above(middle, inside) < 0.0 ? after : before) = middle;
            }
            place = origin + forward * after;
            return true;
        }
        before = distance;
    }
    return false;
}

int LevelLand::GetPlantCount() const {
    return impl_->vegetation ? impl_->vegetation->GetInstanceCount() : 0;
}

int LevelLand::GetPatchCount() const {
    return impl_->terrain ? impl_->terrain->GetPatchCount() : 0;
}

int LevelLand::GetWaterSurfaceCount() const {
    return impl_->water ? impl_->water->GetSurfaceCount() : 0;
}

Terrain* LevelLand::GetTerrain() {
    return impl_->terrain.get();
}

Vegetation* LevelLand::GetPlants() {
    return impl_->vegetation.get();
}

GroundCover* LevelLand::GetGroundCover() {
    return impl_->ground_cover.get();
}

LandSource* LevelLand::GetLandSource() {
    return impl_->land.get();
}

double FindFootprintHeight(const LevelLand& land, const LevelObject& object, const glm::vec3& bounds_min, const glm::vec3& bounds_max) {
    const glm::quat turn = glm::angleAxis(glm::radians(object.turn_degrees), glm::vec3(0.0f, 1.0f, 0.0f));
    double lowest = land.GetHeight(object.position.x, object.position.y);
    for (int corner = 0; corner < 4; ++corner) {
        const glm::vec3 local((corner & 1) != 0 ? bounds_max.x : bounds_min.x, 0.0f, (corner & 2) != 0 ? bounds_max.z : bounds_min.z);
        const glm::vec3 place = turn * (local * object.scale);
        lowest = std::min(lowest, land.GetHeight(object.position.x + static_cast<double>(place.x),
                                                 object.position.y + static_cast<double>(place.z)));
    }
    return lowest;
}

} // namespace poligon
