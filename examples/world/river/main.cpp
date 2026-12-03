// Example: rivers with a fall, as a glider sees them. Land 1 x 1 km from a height file: a valley falling 1 m every
// 100 m to the south. A river runs down the valley from its source to a lake (12 m wide at the source, 22 m at the
// mouth), a stream of 6 m joins it from the west. Their levels come from their banks (nothing is given), never rise
// downstream, and where each ends in other water it takes that water's level. The land is cooked by the tool side
// (CookLevelLand) and drawn as a game draws it (LevelLand): the rivers' ribbons slope with their water.
// Usage: example_river OUTPUT_FOLDER
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "poligon/render/renderer.h"
#include "poligon/world/land_import.h"
#include "poligon/world/level.h"
#include "poligon/world/level_land.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_river OUTPUT_FOLDER\n");
        return 2;
    }
    const std::filesystem::path folder = std::filesystem::path(argv[1]) / "example_river";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);

    // Heights: 513 x 513 points 2 m apart, centimeters (scale 0.01): 100 m in the north, 1% down to the south, the
    // valley's floor along x = 512, its sides rising 1 in 20.
    std::ofstream heights(folder / "valley.r16", std::ios::binary);
    for (int z = 0; z < 513; ++z) {
        for (int x = 0; x < 513; ++x) {
            const double meters = 100.0 - 0.01 * (2.0 * z) + 0.05 * std::fabs(2.0 * x - 512.0) + 0.3 * std::sin(x * 0.21) * std::sin(z * 0.17);
            const std::uint16_t centimeters = static_cast<std::uint16_t>(std::lround(meters * 100.0));
            heights.put(static_cast<char>(centimeters & 0xFF)).put(static_cast<char>(centimeters >> 8));
        }
    }
    heights.close();
    // A lake in the south, the river down the valley into it, a stream from the west into the river.
    std::ofstream(folder / "water.txt", std::ios::binary) << "poligon-water 1\n"
                                                             "water\nbed natural\ndepth 4\n"
                                                             "point 440 930\npoint 590 925\npoint 610 990\npoint 430 1000\n"
                                                             "river\nbed natural\ndepth 2\n"
                                                             "point 512 40 12\npoint 520 300 14\npoint 505 600 18\npoint 515 950 22\n"
                                                             "river\nbed natural\ndepth 1\n"
                                                             "point 150 380 6\npoint 330 430 6\npoint 508 470 7\n";
    std::ofstream(folder / "valley.level", std::ios::binary) << "poligon-level 1\n"
                                                                "land heights\n"
                                                                "land.heights valley.r16\n"
                                                                "land.raw 513 513 u16\n"
                                                                "land.spacing 2\n"
                                                                "land.map_spacing 2\n"
                                                                "land.scale 0.01\n"
                                                                "land.water water.txt\n"
                                                                "world river\n"
                                                                "world.patch_size 256\n"
                                                                "world.background_spacing 16\n"
                                                                "player_start 512 512 0\n";
    poligon::Level level;
    poligon::TerrainMaps maps;
    std::string error;
    bool cooked = false;
    const std::string cooked_folder = (folder / "land").string();
    if (!poligon::LoadLevel((folder / "valley.level").string().c_str(), level, error, poligon::GetLevelLandWords()) ||
        !poligon::LoadLevelLandHeights(level, maps, error) || !poligon::CookLevelLand(level, cooked_folder, cooked, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    for (size_t r = 0; r < maps.rivers.size(); ++r) {
        const poligon::River& river = maps.rivers[r];
        bool falling = true;
        for (size_t i = 1; i < river.stations.size(); ++i) {
            falling = falling && river.stations[i].level <= river.stations[i - 1].level;
        }
        std::printf("river %d: %d stations over %.0f m, level %.2f at the source to %.2f at the mouth%s, %.0f m2 of water\n", static_cast<int>(r),
                    static_cast<int>(river.stations.size()), static_cast<double>(poligon::GetRiverLength(river)),
                    static_cast<double>(river.stations.front().level), static_cast<double>(river.stations.back().level), falling ? ", never rising" : ", RISING",
                    static_cast<double>(river.area));
    }
    std::printf("the lake's level %.2f; the stream ends at %.2f in the river\n", static_cast<double>(maps.lakes.empty() ? 0.0f : maps.lakes[0].level),
                static_cast<double>(maps.rivers.size() > 1 ? maps.rivers[1].stations.back().level : 0.0f));

    // As a glider sees it: 300 m above the valley, looking down it to the south.
    poligon::RendererConfig config;
    config.width = 960;
    config.height = 540;
    config.headless = true;
    config.post.exposure = 0.6f;
    poligon::Renderer renderer(config);
    poligon::LevelLandSettings settings;
    settings.folder = cooked_folder;
    poligon::LevelLand land;
    if (!land.Open({&renderer, nullptr, nullptr}, level, settings, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    poligon::Camera camera;
    camera.position = {700.0f, 390.0f, -150.0f};
    camera.target = {512.0f, 90.0f, 620.0f};
    camera.far_plane = 6000.0f;
    poligon::DirectionalLight sun;
    sun.direction = {-0.4f, -0.6f, 0.5f};
    sun.color = {2.6f, 2.45f, 2.2f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_light = true;
    environment.wind_strength = 0.5f;
    land.Update(glm::dvec3(camera.position), poligon::GraphicsQuality{});
    land.FinishLoading();
    land.Update(glm::dvec3(camera.position), poligon::GraphicsQuality{});
    renderer.BeginFrame(camera, sun, environment);
    land.Draw(camera);
    renderer.EndFrame();
    const std::string picture = (folder / "river.png").string();
    if (!renderer.SaveFrameToPng(picture.c_str())) {
        std::fprintf(stderr, "cannot write %s\n", picture.c_str());
        return 1;
    }
    std::printf("%d water surfaces drawn; saved %s\n", land.GetWaterSurfaceCount(), picture.c_str());
    return 0;
}
