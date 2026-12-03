// Example: land imported from plain files, the way a game's own script hands over real data. The files are
// made here: heights as a 16-bit raw file (a valley between two ridges), a forest mask as a picture (forest
// in the western half), a lake as a shape. The level asks for them ("land heights", poligon/world/level.h);
// the tool side reads and cooks them (CookLevelLand); a rule plants trees where forest > 0.5 ("map forest
// 0.5 1 0.05"), and the plants are placed patch by patch from the cooked land as a game's streamer does.
// Usage: example_land_import OUTPUT_FOLDER
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

#include <stb_image_write.h>

#include "poligon/assets/assets.h"
#include "poligon/world/land.h"
#include "poligon/world/level.h"
#include "poligon/world/level_land.h"
#include "poligon/world/plant_rules.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_land_import OUTPUT_FOLDER\n");
        return 2;
    }
    const std::filesystem::path folder = std::filesystem::path(argv[1]) / "example_land_import";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);

    // Heights: 257 x 257 points 2 m apart, centimeters as whole numbers (scale 0.01).
    std::ofstream heights(folder / "heights.r16", std::ios::binary);
    for (int z = 0; z < 257; ++z) {
        for (int x = 0; x < 257; ++x) {
            const double ridge = std::sin(static_cast<double>(x) / 256.0 * 6.283185307);
            const std::uint16_t centimeters = static_cast<std::uint16_t>(2000.0 + 1500.0 * ridge * ridge + 30.0 * std::sin(z * 0.1));
            heights.put(static_cast<char>(centimeters & 0xFF)).put(static_cast<char>(centimeters >> 8));
        }
    }
    heights.close();
    // The forest mask: any size, stretched over the land.
    std::vector<std::uint8_t> forest(128 * 128);
    for (int z = 0; z < 128; ++z) {
        for (int x = 0; x < 128; ++x) {
            forest[static_cast<size_t>(z) * 128 + static_cast<size_t>(x)] = x < 64 ? 255 : 0;
        }
    }
    stbi_write_png((folder / "forest.png").string().c_str(), 128, 128, 1, forest.data(), 128);
    // A lake in the valley, its level from its shore.
    std::ofstream(folder / "lakes.txt") << "poligon-water 1\nwater\npoint 230 300\npoint 290 300\npoint 290 380\npoint 230 380\n";

    std::ofstream(folder / "import.level") << "poligon-level 1\n"
                                              "land heights\n"
                                              "land.heights heights.r16\n"
                                              "land.raw 257 257 u16\n"
                                              "land.spacing 2\n"
                                              "land.map_spacing 4\n"
                                              "land.scale 0.01\n"
                                              "land.map forest forest.png\n"
                                              "land.water lakes.txt\n"
                                              "world land_import\n"
                                              "world.patch_size 128\n"
                                              "world.background_spacing 16\n"
                                              "player_start 256 256 0\n"
                                              "plant trees/pine\n"
                                              "spacing 6\n"
                                              "density 0.04\n"
                                              "map forest 0.5 1 0.05\n"
                                              "water_distance 4 1000 2\n";
    poligon::Level level;
    std::string error;
    std::vector<poligon::GroundLayer> layers;
    std::vector<poligon::PlantRule> rules;
    bool cooked = false;
    const std::string cooked_folder = (folder / "land").string();
    if (!poligon::LoadLevel((folder / "import.level").string().c_str(), level, error, poligon::GetLevelLandWords()) ||
        !poligon::ReadLevelLand(level, layers, rules, error) || !poligon::CookLevelLand(level, cooked_folder, cooked, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    // What a game reads: the cooked patches, with the named map in them.
    poligon::AssetLibrary library;
    if (!library.Open(cooked_folder.c_str(), error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    poligon::LandFromFiles land(library, level.world, glm::dvec3(0.0));
    const poligon::LandInfo& info = land.GetInfo();
    int west = 0;
    int east = 0;
    for (int z = 0; z < info.grid.patch_count_z; ++z) {
        for (int x = 0; x < info.grid.patch_count_x; ++x) {
            const glm::vec2 low(static_cast<float>(x) * 128.0f, static_cast<float>(z) * 128.0f);
            for (const poligon::PlantPlacement& tree :
                 poligon::PlacePlantsInRectangle(land.GetPatch({x, z})->maps, rules[0], glm::vec2(256.0f), 1000.0f, low, low + glm::vec2(128.0f), 1)) {
                // The mask's edge at 256 m blends over a map point or two.
                west += tree.position.x < 256.0f ? 1 : 0;
                east += tree.position.x > 264.0f ? 1 : 0;
            }
        }
    }
    std::printf("maps:");
    for (const std::string& name : info.map_names) {
        std::printf(" %s", name.c_str());
    }
    std::printf("; lakes %zu (level %.2f m); trees where forest > 0.5: %d in the west, %d east of its edge\n", info.lakes.size(),
                info.lakes.empty() ? 0.0 : static_cast<double>(info.lakes[0].level), west, east);
    return info.lakes.size() == 1 && west > 100 && east == 0 ? 0 : 1;
}
