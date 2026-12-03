// Example: lakes drawn as outlines with depths and beds of their own, as the editor's Water tab draws them
// (water.add_lake). Flat land 512 m across; a natural lake 6 m deep with a shallow shelf 12 m wide, and a
// dish 2 m deep from the land's settings. The shapes are written with WriteWaterShapes into the file the
// level names (land.water); a stroke digs a bay through the natural lake's shore, which its water fills.
// The land is cooked by the tool side (CookLevelLand); the example prints the bed across the lake, the lakes
// and where reeds grow by the new depth.
// Usage: example_lake_bed OUTPUT_FOLDER
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/world/land_import.h"
#include "poligon/world/level.h"
#include "poligon/world/level_land.h"
#include "poligon/world/plant_rules.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_lake_bed OUTPUT_FOLDER\n");
        return 2;
    }
    const std::filesystem::path folder = std::filesystem::path(argv[1]) / "example_lake_bed";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);

    // Two lakes: an outline of 24 points around (200, 256), 70 m across, natural, 6 m deep, its shelf 12 m wide;
    // and a square dish that takes the land's depth and shore.
    std::vector<poligon::WaterShape> lakes(2);
    lakes[0].has_depth = true;
    lakes[0].depth = 6.0f;
    lakes[0].has_shore = true;
    lakes[0].shore = 12.0f;
    lakes[0].bed = poligon::WaterBed::Natural;
    for (int i = 0; i < 24; ++i) {
        const float angle = 6.2831853f * static_cast<float>(i) / 24.0f;
        lakes[0].points.emplace_back(200.0f + 70.0f * std::cos(angle), 256.0f + 55.0f * std::sin(angle));
    }
    lakes[1].points = {{380.0f, 220.0f}, {440.0f, 220.0f}, {440.0f, 290.0f}, {380.0f, 290.0f}};
    std::ofstream(folder / "lakes.water", std::ios::binary) << poligon::WriteWaterShapes(lakes);
    // A bay dug through the natural lake's eastern shore (x = 270): ground lower than the lake's level, joined to it.
    std::ofstream(folder / "lakes.strokes", std::ios::binary) << "poligon-strokes 1\nstroke raise\nradius 10\nstrength -2\npoints 268 256 285 256\nend\n";

    std::ofstream(folder / "lakes.level", std::ios::binary) << "poligon-level 1\n"
                                                               "land heights\n"
                                                               "land.size 512\n"
                                                               "land.height 20\n"
                                                               "land.water lakes.water\n"
                                                               "land.water_depth 2\n"
                                                               "land.water_shore 5\n"
                                                               "world lake_bed\n"
                                                               "world.patch_size 128\n"
                                                               "world.background_spacing 16\n"
                                                               "strokes lakes.strokes\n"
                                                               "player_start 256 256 0\n"
                                                               "plant procedural/reed\n"
                                                               "spacing 1.5\n"
                                                               "density 0.3\n"
                                                               "water_depth 0.05 0.5 0.05\n";
    poligon::Level level;
    std::string error;
    std::vector<poligon::GroundLayer> layers;
    std::vector<poligon::PlantRule> rules;
    poligon::TerrainMaps maps;
    bool cooked = false;
    if (!poligon::LoadLevel((folder / "lakes.level").string().c_str(), level, error, poligon::GetLevelLandWords()) ||
        !poligon::ReadLevelLand(level, layers, rules, error) || !poligon::LoadLevelLandHeights(level, maps, error) ||
        !poligon::CookLevelLand(level, (folder / "land").string(), cooked, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    // The bed across the natural lake, west to east through its middle: a shelf, then down to 6 m.
    std::printf("the natural lake's bed, meters under its level, from its western shore (x = 130) to its middle:\n ");
    for (int x = 130; x <= 200; x += 5) {
        std::printf(" %.2f", static_cast<double>(maps.GetWaterDepth(static_cast<float>(x), 256.0f)));
    }
    std::printf("\nthe dish from its western shore (x = 380) inwards: ");
    for (int x = 380; x <= 410; x += 3) {
        std::printf(" %.2f", static_cast<double>(maps.GetWaterDepth(static_cast<float>(x), 255.0f)));
    }
    std::printf("\n");
    for (const poligon::Lake& lake : maps.lakes) {
        std::printf("lake at %.0f %.0f: level %.2f m, %.0f m2, %.2f m deep\n", static_cast<double>(lake.center.x), static_cast<double>(lake.center.y),
                    static_cast<double>(lake.level), static_cast<double>(lake.area), static_cast<double>(lake.max_depth));
    }
    std::printf("the drawn outline holds %.0f m2: the bay dug through its shore is its water too\n", static_cast<double>(poligon::GetWaterShapeArea(lakes[0])));
    // Reeds grow where the bed is 5 to 50 cm under the water: on the natural lake's shelf.
    const std::vector<poligon::PlantPlacement> reeds = poligon::PlacePlantsInRectangle(maps, rules[0], glm::vec2(256.0f), 1000.0f, glm::vec2(0.0f), glm::vec2(512.0f), 1);
    int dish = 0;
    float nearest = 1000.0f;
    float farthest = 0.0f;
    for (const poligon::PlantPlacement& reed : reeds) {
        if (reed.position.x > 330.0f) {
            ++dish;  // around the dish's shore
            continue;
        }
        const float away = std::sqrt((reed.position.x - 200.0f) * (reed.position.x - 200.0f) / (70.0f * 70.0f) +
                                     (reed.position.y - 256.0f) * (reed.position.y - 256.0f) / (55.0f * 55.0f));
        nearest = std::min(nearest, away);
        farthest = std::max(farthest, away);
    }
    std::printf("%d reeds on the natural lake, between %.0f%% and %.0f%% of the way from its middle to its outline (the bay too); %d on the dish's narrow edge\n",
                static_cast<int>(reeds.size()) - dish, static_cast<double>(nearest * 100.0f), static_cast<double>(farthest * 100.0f), dish);
    std::printf("cooked into %s\n", (folder / "land").string().c_str());
    return 0;
}
