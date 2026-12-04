// Checks the land's color (poligon/world/land_color.h, land_color_build.h, TerrainColorMap): flat land of 512 m in
// patches of 128 m, its color from two pictures (a red one over x 0 to 256 m with a gradient in it, a blue one over
// 256 to 384 m; nothing over the last column of patches), cooked with the land and streamed with it.
// - the cooked color: which patches have it, its layers' size and levels;
// - far from the camera the ground is the picture's color; near, with no tint, it is the ground as it would be
//   without any picture, to the pixel;
// - no seam where two patches meet;
// - a patch's color comes and goes with the patch: a page used again by a patch without color does not show the
//   old one; the background shows the color where no patch is held;
// - land without a picture, and a picture switched off (Environment), draw the same pixels.
// Usage: land_color_test d3d12|vulkan OUTPUT_FOLDER
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include <stb_image_write.h>

#include "poligon/core/binary_io.h"
#include "poligon/render/renderer.h"
#include "poligon/world/land_color_build.h"
#include "poligon/world/level.h"
#include "poligon/world/level_land.h"
#include "poligon/world/terrain.h"
#include "test_support.h"

namespace {

poligon::Image Draw(poligon::Renderer& renderer, poligon::LevelLand& land, const glm::vec3& position, const glm::vec3& target,
                    const poligon::Environment& environment) {
    poligon::Camera camera;
    camera.position = position;
    camera.target = target;
    camera.far_plane = 6000.0f;
    land.Update(glm::dvec3(position), poligon::GraphicsQuality{});
    land.FinishLoading();
    land.Update(glm::dvec3(position), poligon::GraphicsQuality{});
    poligon::DirectionalLight sun;
    sun.direction = {-0.3f, -0.9f, -0.2f};
    sun.color = {1.0f, 1.0f, 1.0f, 1.0f};
    sun.ambient = {0.4f, 0.4f, 0.4f, 1.0f};
    renderer.BeginFrame(camera, sun, environment);
    land.Draw(camera);
    renderer.EndFrame();
    poligon::Image frame;
    renderer.CaptureFrame(frame);
    return frame;
}

const std::uint8_t* Pixel(const poligon::Image& image, int x, int y) {
    return image.pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(image.width) + static_cast<size_t>(x)) * 4;
}

bool Same(const poligon::Image& a, const poligon::Image& b) {
    return a.width == b.width && a.height == b.height && a.pixels == b.pixels;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;
    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: land_color_test d3d12|vulkan OUTPUT_FOLDER\n");
        return 2;
    }
    const std::filesystem::path folder = std::filesystem::path(argv[2]) / (std::string("land_color_test_") + argv[1]);
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    std::filesystem::create_directories(folder, ec);

    // Red over x 0 to 256 m (green rising along x, so a seam would show as a step), blue over 256 to 352 m (so that the last column's patches, with their rims of 16 m, see none of it).
    {
        std::vector<std::uint8_t> red(static_cast<size_t>(512) * 1024 * 3);
        for (int y = 0; y < 1024; ++y) {
            for (int x = 0; x < 512; ++x) {
                std::uint8_t* p = red.data() + (static_cast<size_t>(y) * 512 + static_cast<size_t>(x)) * 3;
                p[0] = 200;
                p[1] = static_cast<std::uint8_t>(30 + x / 4);
                p[2] = 40;
            }
        }
        stbi_write_png((folder / "red.png").string().c_str(), 512, 1024, 3, red.data(), 512 * 3);
        std::vector<std::uint8_t> blue(static_cast<size_t>(64) * 128 * 3);
        for (size_t i = 0; i < blue.size(); i += 3) {
            blue[i] = 40;
            blue[i + 1] = 60;
            blue[i + 2] = 210;
        }
        stbi_write_png((folder / "blue.png").string().c_str(), 64, 128, 3, blue.data(), 64 * 3);
    }
    const std::string plain_text = "poligon-level 1\nland heights\nland.size 512\nland.height 10\nland.spacing 1\nland.map_spacing 2\n"
                                   "world.patch_size 128\nworld.background_spacing 16\nplayer_start 10 10 0\n";
    std::ofstream(folder / "colored.level", std::ios::binary) << plain_text << "world colored\n"
                                                              << "land.color_tile red.png 0 0 256 512\nland.color_tile blue.png 256 0 352 512\n"
                                                                 "land.color_spacing 0.5\nland.color_background 4\n";
    std::ofstream(folder / "plain.level", std::ios::binary) << plain_text << "world plain\n";
    poligon::Level colored;
    poligon::Level plain;
    std::string error;
    bool cooked = false;
    const std::string cooked_folder = (folder / "land").string();
    Expect(poligon::LoadLevel((folder / "colored.level").string().c_str(), colored, error, poligon::GetLevelLandWords()) &&
               poligon::LoadLevel((folder / "plain.level").string().c_str(), plain, error, poligon::GetLevelLandWords()),
           ("the levels are read " + error).c_str());
    Expect(poligon::CookLevelLand(colored, cooked_folder, cooked, error) && cooked && poligon::CookLevelLand(plain, cooked_folder, cooked, error),
           ("both are cooked " + error).c_str());

    // The cooked color.
    std::vector<std::uint8_t> bytes;
    poligon::LandColorInfo info;
    Expect(poligon::ReadFileBytes(std::filesystem::path(cooked_folder) / poligon::GetLandColorInfoFile("colored"), bytes) &&
               poligon::ReadLandColorInfo(bytes, info, error),
           ("its color is described " + error).c_str());
    int with_color = 0;
    for (int z = 0; z < 4; ++z) {
        for (int x = 0; x < 4; ++x) {
            with_color += info.HasPatch({x, z}) ? 1 : 0;
        }
    }
    std::printf("color: %d patches of 16, layers of %d pixels (rim %d), %d levels, background %d x %d tiles\n", with_color, info.layer_pixels, info.margin, info.levels,
                info.background_tiles_x, info.background_tiles_z);
    Expect(with_color == 12 && !info.HasPatch({3, 0}) && info.HasPatch({2, 3}) && info.layer_pixels == 320 && info.margin == 32 && info.levels == 5 &&
               info.background_tiles_x == 1 && info.background_tiles_z == 1,
           "three columns of patches have color, the last none; layers of 256 pixels in a rim of 32 (a multiple of 64), 5 levels, one tile of background");
    Expect(!std::filesystem::exists(std::filesystem::path(cooked_folder) / poligon::GetLandColorInfoFile("plain")), "land without a picture has no color");
    Expect(poligon::CookLevelLand(colored, cooked_folder, cooked, error) && !cooked, "cooked once: the same settings cook nothing again");

    poligon::RendererConfig config;
    config.width = 320;
    config.height = 240;
    config.headless = true;
    config.backend = backend;
    config.post.exposure = 1.0f;
    poligon::Renderer renderer(config);
    poligon::LevelLandSettings settings;
    settings.folder = cooked_folder;
    settings.cook = false;
    settings.synchronous = true;
    settings.terrain_window = 1;
    poligon::LevelLand land;
    poligon::LevelLand plain_land;
    Expect(land.Open({&renderer, nullptr, nullptr}, colored, settings, error) && plain_land.Open({&renderer, nullptr, nullptr}, plain, settings, error),
           ("both lands open " + error).c_str());
    if (!land.IsOpen() || !plain_land.IsOpen()) {
        return test::ExitCode();
    }
    std::printf("the color on the card: %.2f MB\n", static_cast<double>(land.GetTerrain()->GetColorBytes()) / 1048576.0);
    poligon::Environment environment;
    environment.shadows = false;

    // Far: straight down from 2 km over the land's middle; the pictures' colors show.
    const poligon::Image far = Draw(renderer, land, {256.0f, 2000.0f, 257.0f}, {256.0f, 0.0f, 256.0f}, environment);
    const poligon::Image far_plain = Draw(renderer, plain_land, {256.0f, 2000.0f, 257.0f}, {256.0f, 0.0f, 256.0f}, environment);
    // The land spans about 33 pixels of 320 from 2 km up (60 degrees of view): sample left, middle and right of it.
    const auto column_of = [&](float x) { return static_cast<int>(std::lround(160.0 + (static_cast<double>(x) - 256.0) / 2000.0 / std::tan(glm::radians(30.0)) * 120.0)); };
    const std::uint8_t* red = Pixel(far, column_of(64.0f), 120);
    const std::uint8_t* blue = Pixel(far, column_of(320.0f), 120);
    const std::uint8_t* none = Pixel(far, column_of(450.0f), 120);
    const std::uint8_t* none_plain = Pixel(far_plain, column_of(450.0f), 120);
    std::printf("from far: red area %d %d %d, blue area %d %d %d, no picture %d %d %d (without any %d %d %d)\n", red[0], red[1], red[2], blue[0], blue[1], blue[2],
                none[0], none[1], none[2], none_plain[0], none_plain[1], none_plain[2]);
    Expect(red[0] > red[2] + 60 && blue[2] > blue[0] + 60, "far, the ground is the picture's color: red where the red one lies, blue where the blue one");
    Expect(std::abs(none[0] - none_plain[0]) <= 1 && std::abs(none[2] - none_plain[2]) <= 1, "where no picture lies, the ground as without one");

    // A picture switched off draws what land without one draws, to the pixel.
    poligon::Environment off = environment;
    off.terrain_color_map = false;
    Expect(Same(Draw(renderer, land, {256.0f, 2000.0f, 257.0f}, {256.0f, 0.0f, 256.0f}, off), far_plain),
           "a picture switched off (Environment::terrain_color_map) draws the same pixels as land without one");

    // Near, with no tint: the ground as it would be without the picture, to the pixel.
    poligon::TerrainMaterial look = land.GetTerrain()->GetMaterial();
    look.color_map.tint = 0.0f;
    land.GetTerrain()->SetMaterial(look);
    const glm::vec3 low(100.0f, 30.0f, 100.0f);
    const glm::vec3 below(102.0f, 10.0f, 101.0f);  // all the ground in view within 40 m
    const poligon::Image near = Draw(renderer, land, low, below, environment);
    Expect(Same(near, Draw(renderer, plain_land, low, below, environment)), "near, with no tint, the ground layers alone: the same pixels as without a picture");
    look.color_map.tint = 1.0f;
    land.GetTerrain()->SetMaterial(look);
    const poligon::Image tinted = Draw(renderer, land, low, below, environment);
    const std::uint8_t* t = Pixel(tinted, 160, 200);
    std::printf("near, fully tinted: %d %d %d\n", t[0], t[1], t[2]);
    Expect(t[0] > t[2] + 40, "near, fully tinted, the layers take the picture's color");

    // No seam: straight down over the border of patches (128, z) at 60 m, the green of the gradient rises evenly.
    look.color_map.tint = 0.8f;
    land.GetTerrain()->SetMaterial(look);
    const poligon::Image border = Draw(renderer, land, {128.0f, 60.0f, 64.1f}, {128.0f, 0.0f, 64.0f}, environment);
    int largest = 0;
    int smallest = 255;
    for (int x = 40; x < 280; ++x) {
        const int step = static_cast<int>(Pixel(border, x + 1, 120)[1]) - static_cast<int>(Pixel(border, x, 120)[1]);
        largest = std::max(largest, step);
        smallest = std::min(smallest, step);
    }
    std::printf("across the patches' border the green steps by %d to %d a pixel\n", smallest, largest);
    Expect(largest <= 3 && smallest >= -1, "no seam where two patches meet: the gradient goes on evenly");
    poligon::Image saved = border;
    stbi_write_png((folder / "border.png").string().c_str(), saved.width, saved.height, 4, saved.pixels.data(), saved.width * 4);

    // Its color comes and goes with the patch: over the last column (no picture) after the red patches were held,
    // their pages are used again and show no red; the background gives the far patches their color.
    Draw(renderer, land, {64.0f, 40.0f, 64.1f}, {64.0f, 0.0f, 64.0f}, environment);
    Expect(land.GetTerrain()->HasPatch({0, 0}), "the red patch is held");
    const poligon::Image last = Draw(renderer, land, {448.0f, 40.0f, 448.1f}, {448.0f, 0.0f, 448.0f}, environment);
    const poligon::Image last_plain = Draw(renderer, plain_land, {448.0f, 40.0f, 448.1f}, {448.0f, 0.0f, 448.0f}, environment);
    Expect(!land.GetTerrain()->HasPatch({0, 0}) && land.GetTerrain()->HasPatch({3, 3}), "the window moved: the red patch is let go, the corner's held");
    Expect(Same(last, last_plain), "a page used again by a patch without a picture shows none of the old one's color");
    const poligon::Image distant = Draw(renderer, land, {448.0f, 1500.0f, 449.0f}, {448.0f, 0.0f, 448.0f}, environment);
    const auto column_from = [&](float x, float camera_x, float height) {
        return static_cast<int>(std::lround(160.0 + (static_cast<double>(x) - camera_x) / height / std::tan(glm::radians(30.0)) * 120.0));
    };
    const std::uint8_t* background = Pixel(distant, column_from(40.0f, 448.0f, 1500.0f), 120 - (448 - 448));
    std::printf("the red area from the corner, 1.5 km up (not held): %d %d %d\n", background[0], background[1], background[2]);
    Expect(!land.GetTerrain()->HasPatch({0, 1}) && background[0] > background[2] + 40, "where no patch is held the background's color shows");
    return test::ExitCode();
}
