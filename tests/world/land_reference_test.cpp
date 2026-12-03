// Checks that generated land is what it was before the land's sources were split out (2026-12-03), to the
// bit: a small land generated, cut into patches with ground layer weights from rules on every one of the
// generator's maps, and plants placed by rules on them, each hashed and compared with the numbers the code
// gave before the split (written down from a build of the commit before it). Uses only what existed then.
// Usage: land_reference_test
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "poligon/world/land.h"
#include "poligon/world/plant_rules.h"
#include "poligon/world/terrain.h"
#include "poligon/world/terrain_generator.h"
#include "test_support.h"

namespace {

const char* const kRules = R"(ground ground/forest_floor
tile 3

ground ground/litter
moisture 0 0.45 0.15
patch 45 0.45
strength 0.6

ground ground/grass
slope 0 12 4
flow 0 3 1
water_distance 20 400 10

ground ground/mud
water_distance 0 6 3
sediment 0.2 10 0.2

ground ground/rock
slope 28 90 6
rock 0.4 1 0.2

plant trees/pine
spacing 6
density 0.02
slope 0 25 4
moisture 0.2 0.9 0.1

plant bushes/hazel
spacing 3
density 0.05
water_distance 5 60 5
height -100 1000 1

plant procedural/reed
spacing 1.5
density 0.3
water_depth 0 0.5 0.15
)";

void Hash(std::uint64_t& hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    }
}

} // namespace

int main() {
    using test::Expect;
    poligon::TerrainGeneratorSettings settings;
    settings.seed = 3;
    settings.size = 512.0f;
    settings.erosion_steps = 30;
    settings.initial_hill_size = 250.0f;
    settings.initial_relief = 20.0f;
    settings.relief = 30.0f;
    settings.basin_count = 1;
    settings.basin_radius = 100.0f;
    settings.basin_sinking = 0.8f;
    settings.thermal_iterations = 4;
    settings.droplets_per_square_meter = 0.03f;
    settings.min_lake_area = 100.0f;
    settings.min_lake_depth = 0.2f;
    poligon::TerrainMaps maps;
    Expect(poligon::GenerateTerrain(settings, maps), "the land is generated");
    const std::uint64_t land_hash = poligon::HashTerrainMaps(maps);

    std::vector<std::pair<int, std::string>> lines;
    int number = 0;
    std::string text = kRules;
    for (size_t start = 0; start < text.size();) {
        const size_t end = text.find('\n', start);
        ++number;
        if (end != start && start < text.size()) {
            lines.emplace_back(number, text.substr(start, end - start));
        }
        start = end == std::string::npos ? text.size() : end + 1;
    }
    std::vector<poligon::GroundLayer> layers;
    std::vector<poligon::PlantRule> rules;
    std::string error;
    if (!poligon::ParseGroundLayers(lines, layers, error) || !poligon::ParsePlantRules(lines, rules, error)) {
        std::printf("%s\n", error.c_str());
    }
    Expect(layers.size() == 5, "five ground layers are read");
    Expect(rules.size() == 3, "three plant rules are read");
    std::vector<poligon::TerrainLayerRule> layer_rules;
    for (const poligon::GroundLayer& layer : layers) {
        layer_rules.push_back(layer.rule);
    }

    // Every patch: its window of maps and its weights.
    const poligon::LandFromMaps land(maps, 128.0, glm::dvec3(0.0), layer_rules.data(), static_cast<int>(layer_rules.size()), 1u, 16.0f);
    std::uint64_t patch_hash = 0xCBF29CE484222325ull;
    for (int z = 0; z < land.GetInfo().grid.patch_count_z; ++z) {
        for (int x = 0; x < land.GetInfo().grid.patch_count_x; ++x) {
            const poligon::LandPatch patch = land.CutPatch({x, z});
            const std::uint64_t window = poligon::HashTerrainMaps(patch.maps);
            Hash(patch_hash, &window, sizeof(window));
            for (const poligon::Image& image : patch.weights) {
                Hash(patch_hash, image.pixels.data(), image.pixels.size());
            }
        }
    }
    const poligon::LandInfo& info = land.GetInfo();
    Hash(patch_hash, info.background.heights.data(), info.background.heights.size() * sizeof(float));
    Hash(patch_hash, info.occlusion_floor.heights.data(), info.occlusion_floor.heights.size() * sizeof(float));
    for (const poligon::Image& image : info.background_weights) {
        Hash(patch_hash, image.pixels.data(), image.pixels.size());
    }

    // The plants of every rule over the whole land, patch by patch.
    std::uint64_t plant_hash = 0xCBF29CE484222325ull;
    int plant_count = 0;
    for (const poligon::PlantRule& rule : rules) {
        for (int z = 0; z < 4; ++z) {
            for (int x = 0; x < 4; ++x) {
                const glm::vec2 low(static_cast<float>(x) * 128.0f, static_cast<float>(z) * 128.0f);
                for (const poligon::PlantPlacement& plant :
                     poligon::PlacePlantsInRectangle(land.CutPatch({x, z}).maps, rule, glm::vec2(256.0f), 1000.0f, low, low + glm::vec2(128.0f), 3)) {
                    const float values[5] = {plant.position.x, plant.position.y, plant.height, plant.scale, plant.turn};
                    Hash(plant_hash, values, sizeof(values));
                    Hash(plant_hash, &plant.variant, sizeof(plant.variant));
                    ++plant_count;
                }
            }
        }
    }
    std::printf("land %016llx, patches %016llx, plants %016llx (%d)\n", static_cast<unsigned long long>(land_hash),
                static_cast<unsigned long long>(patch_hash), static_cast<unsigned long long>(plant_hash), plant_count);
    // Written down from the commit before the split (b328bb7), built and run on this machine.
    Expect(land_hash == 0x43ac82eae54f9488ull, "the generated land is the same to the bit");
    Expect(patch_hash == 0x142a15ed1d4a63afull, "its patches and ground weights are the same to the bit");
    Expect(plant_hash == 0x5638478b34e0f281ull && plant_count == 77530, "its plants are the same to the bit");
    return test::ExitCode();
}
