// Example: the land's color from pictures, as a glider sees it. Land 2 x 2 km of gentle hills; its color comes from
// four pictures of 1 x 1 km each, half a meter a pixel (land.color_tile), made here by code: fields in strips of
// many colors, a forest, roads and a pond, as an aerial photograph shows them. The tool side cuts them into the
// patches with mipmaps and BC1 (CookLevelLand, which cooks the color with the land); the game side streams each
// patch's color with the patch (LevelLand). Seen from 1000 m and 300 m the land is the picture; on the ground the
// ground layers show (white here: none are given), tinted by it.
// Usage: example_land_color OUTPUT_FOLDER [low|medium|high|ultra]   (the graphics preset; its pictures then go to a
//        folder of their own, as land_color_PRESET)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <stb_image_write.h>

#include "poligon/render/graphics_quality.h"
#include "poligon/render/renderer.h"
#include "poligon/world/land_color_build.h"
#include "poligon/world/level.h"
#include "poligon/world/level_land.h"

namespace {

// A smooth random field: random values on a grid `cell` meters apart, blended.
float Noise(float x, float z, float cell, std::uint32_t seed) {
    const auto hash = [seed](int i, int j) {
        std::uint32_t h = static_cast<std::uint32_t>(i) * 374761393u + static_cast<std::uint32_t>(j) * 668265263u + seed * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
    };
    const float u = x / cell;
    const float v = z / cell;
    const int i = static_cast<int>(std::floor(u));
    const int j = static_cast<int>(std::floor(v));
    float fu = u - static_cast<float>(i);
    float fv = v - static_cast<float>(j);
    fu = fu * fu * (3.0f - 2.0f * fu);
    fv = fv * fv * (3.0f - 2.0f * fv);
    return (hash(i, j) * (1.0f - fu) + hash(i + 1, j) * fu) * (1.0f - fv) + (hash(i, j + 1) * (1.0f - fu) + hash(i + 1, j + 1) * fu) * fv;
}

// The land's color at a place, meters from its first point: what an aerial photograph of farmland shows.
void ColorAt(float x, float z, std::uint8_t rgb[3]) {
    // A pond, a forest, roads, then strips of fields of many colors.
    const float pond = std::hypot(x - 1350.0f, z - 700.0f);
    const float forest = Noise(x, z, 260.0f, 3) + 0.25f * Noise(x, z, 40.0f, 4);
    const float road = std::min(std::fabs(z - 1000.0f - 80.0f * std::sin(x * 0.004f)), std::fabs(x - 600.0f - 60.0f * std::sin(z * 0.005f)));
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    if (pond < 90.0f + 10.0f * Noise(x, z, 20.0f, 5)) {
        r = 40.0f;
        g = 62.0f;
        b = 58.0f;
    } else if (road < 3.5f) {
        r = 168.0f;
        g = 160.0f;
        b = 148.0f;
    } else if (forest > 0.62f) {
        const float crown = Noise(x, z, 4.0f, 6);
        r = 34.0f + 20.0f * crown;
        g = 58.0f + 26.0f * crown;
        b = 30.0f + 12.0f * crown;
    } else {
        // Fields: strips 25 to 60 m wide in blocks of 300 m, each strip its own crop.
        const int block_x = static_cast<int>(std::floor(x / 300.0f));
        const int block_z = static_cast<int>(std::floor(z / 300.0f));
        const bool across = ((block_x + block_z) & 1) == 0;
        const float along = across ? x : z;
        const int strip = static_cast<int>(std::floor(along / (25.0f + 35.0f * Noise(static_cast<float>(block_x) * 300.0f, static_cast<float>(block_z) * 300.0f, 300.0f, 7))));
        const float crop = Noise(static_cast<float>(strip) * 7.3f + static_cast<float>(block_x) * 31.0f, static_cast<float>(block_z) * 13.0f, 1.0f, 8);
        static const float kCrops[5][3] = {{150, 140, 80}, {92, 118, 52}, {120, 96, 70}, {178, 160, 98}, {70, 104, 48}};
        const float* tone = kCrops[std::min(static_cast<int>(crop * 5.0f), 4)];
        const float grain = 0.9f + 0.2f * Noise(x, z, 3.0f, 9);
        r = tone[0] * grain;
        g = tone[1] * grain;
        b = tone[2] * grain;
    }
    rgb[0] = static_cast<std::uint8_t>(std::clamp(r, 0.0f, 255.0f));
    rgb[1] = static_cast<std::uint8_t>(std::clamp(g, 0.0f, 255.0f));
    rgb[2] = static_cast<std::uint8_t>(std::clamp(b, 0.0f, 255.0f));
}

} // namespace

int main(int argc, char** argv) {
    std::error_code ec;
    poligon::GraphicsPreset preset = poligon::GraphicsPreset::Medium;
    const bool measure = argc == 4 && std::string(argv[3]) == "measure";
    if ((argc < 2 || argc > 4) || (argc >= 3 && !poligon::ParseGraphicsPreset(argv[2], preset)) || (argc == 4 && !measure)) {
        std::fprintf(stderr, "usage: example_land_color OUTPUT_FOLDER [low|medium|high|ultra [measure]]\n");
        return 2;
    }
    const poligon::GraphicsQuality quality = poligon::GetGraphicsPreset(preset);
    const std::filesystem::path folder = std::filesystem::path(argv[1]) / "example_land_color";
    const std::filesystem::path pictures = argc == 3 ? folder / (std::string("land_color_") + argv[2]) : folder;
    std::filesystem::create_directories(pictures, ec);

    // Heights: 1025 x 1025 points 2 m apart, centimeters: soft hills between 20 and 60 m.
    {
        std::ofstream heights(folder / "hills.r16", std::ios::binary);
        for (int z = 0; z < 1025; ++z) {
            for (int x = 0; x < 1025; ++x) {
                const double meters = 40.0 + 12.0 * std::sin(x * 0.006) * std::cos(z * 0.005) + 6.0 * std::sin(x * 0.013 + z * 0.009);
                const auto centimeters = static_cast<std::uint16_t>(std::lround(meters * 100.0));
                heights.put(static_cast<char>(centimeters & 0xFF)).put(static_cast<char>(centimeters >> 8));
            }
        }
    }
    // The color: four pictures of 2000 x 2000 pixels, each over 1 x 1 km.
    for (int tile = 0; tile < 4; ++tile) {
        const int tx = tile % 2;
        const int tz = tile / 2;
        std::vector<std::uint8_t> pixels(static_cast<size_t>(2000) * 2000 * 3);
        for (int y = 0; y < 2000; ++y) {
            for (int x = 0; x < 2000; ++x) {
                ColorAt(static_cast<float>(tx) * 1000.0f + (static_cast<float>(x) + 0.5f) * 0.5f, static_cast<float>(tz) * 1000.0f + (static_cast<float>(y) + 0.5f) * 0.5f,
                        pixels.data() + (static_cast<size_t>(y) * 2000 + static_cast<size_t>(x)) * 3);
            }
        }
        const std::string name = (folder / ("photo_" + std::to_string(tx) + "_" + std::to_string(tz) + ".png")).string();
        if (stbi_write_png(name.c_str(), 2000, 2000, 3, pixels.data(), 2000 * 3) == 0) {
            std::fprintf(stderr, "cannot write %s\n", name.c_str());
            return 1;
        }
    }
    std::ofstream(folder / "farmland.level", std::ios::binary) << "poligon-level 1\n"
                                                                  "land heights\n"
                                                                  "land.heights hills.r16\n"
                                                                  "land.raw 1025 1025 u16\n"
                                                                  "land.spacing 2\n"
                                                                  "land.map_spacing 2\n"
                                                                  "land.scale 0.01\n"
                                                                  "land.color_tile photo_0_0.png 0 0 1000 1000\n"
                                                                  "land.color_tile photo_1_0.png 1000 0 2000 1000\n"
                                                                  "land.color_tile photo_0_1.png 0 1000 1000 2000\n"
                                                                  "land.color_tile photo_1_1.png 1000 1000 2000 2000\n"
                                                                  "land.color_spacing 0.5\n"
                                                                  "land.color_background 16\n"
                                                                  "world farmland\n"
                                                                  "world.patch_size 512\n"
                                                                  "world.background_spacing 16\n"
                                                                  "player_start 1000 1000 0\n";
    poligon::Level level;
    std::string error;
    bool cooked = false;
    const std::string cooked_folder = (folder / "land").string();
    std::filesystem::remove_all(cooked_folder, ec);
    if (!poligon::LoadLevel((folder / "farmland.level").string().c_str(), level, error, poligon::GetLevelLandWords()) ||
        !poligon::CookLevelLand(level, cooked_folder, cooked, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    poligon::RendererConfig config;
    config.width = measure ? 1920 : 960;
    config.height = measure ? 1080 : 540;
    config.headless = true;
    config.post.exposure = 0.6f;
    poligon::ApplyGraphicsQuality(quality, config);
    poligon::Renderer renderer(config);
    poligon::LevelLandSettings settings;
    settings.folder = cooked_folder;
    settings.synchronous = true;
    poligon::LevelLand land;
    if (!land.Open({&renderer, nullptr, nullptr}, level, settings, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::printf("the land's color takes %.1f MB on the graphics card\n", static_cast<double>(land.GetTerrain()->GetColorBytes()) / 1048576.0);
    poligon::DirectionalLight sun;
    sun.direction = {-0.4f, -0.6f, 0.5f};
    sun.color = {2.6f, 2.45f, 2.2f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_light = true;
    poligon::PostSettings post = config.post;
    poligon::ApplyGraphicsQuality(quality, environment, post);
    renderer.SetPostSettings(post);
    struct View {
        const char* name;
        glm::vec3 position;
        glm::vec3 target;
    };
    const View views[] = {{"from_1000_m", {-600.0f, 1000.0f, -500.0f}, {1100.0f, 0.0f, 1100.0f}},
                          {"from_300_m", {300.0f, 340.0f, 200.0f}, {1000.0f, 0.0f, 900.0f}},
                          {"on_the_ground", {1180.0f, 0.0f, 980.0f}, {1300.0f, 0.0f, 1020.0f}}};
    for (const View& view : views) {
        poligon::Camera camera;
        camera.position = view.position;
        camera.target = view.target;
        if (std::string(view.name) == "on_the_ground") {
            camera.position.y = static_cast<float>(land.GetHeight(camera.position.x, camera.position.z)) + 1.8f;
            camera.target.y = static_cast<float>(land.GetHeight(camera.target.x, camera.target.z)) + 1.0f;
        }
        camera.far_plane = 8000.0f;
        land.Update(glm::dvec3(camera.position), quality);
        land.FinishLoading();
        land.Update(glm::dvec3(camera.position), quality);
        if (measure) {
            // What the picture costs: 300 frames of the view with it and without it, the first 30 left out.
            for (const bool shown : {true, false, true, false}) {
                poligon::Environment look = environment;
                look.terrain_color_map = shown;
                double seconds = 0.0;
                for (int frame = 0; frame < 330; ++frame) {
                    const auto start = std::chrono::steady_clock::now();
                    renderer.BeginFrame(camera, sun, look);
                    land.Draw(camera);
                    renderer.EndFrame();
                    if (frame >= 30) {
                        seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                    }
                }
                std::printf("%s, %s: %.2f ms a frame\n", view.name, shown ? "with the picture" : "without", seconds / 300.0 * 1000.0);
            }
            continue;
        }
        renderer.BeginFrame(camera, sun, environment);
        land.Draw(camera);
        renderer.EndFrame();
        const std::string picture = (pictures / (std::string(view.name) + ".png")).string();
        if (!renderer.SaveFrameToPng(picture.c_str())) {
            std::fprintf(stderr, "cannot write %s\n", picture.c_str());
            return 1;
        }
        std::printf("saved %s\n", picture.c_str());
    }
    return 0;
}
