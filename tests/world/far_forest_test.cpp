// Checks the far forest (poligon/world/far_forest.h): strips stand only where the density map
// has forest and only on patches without plants within the radius, in one mesh made again only
// when the patches change; seen from the middle they show towards the forest and not towards the
// bare half; they fade in beyond the patches with plants (a wide fade leaves almost nothing).
// Usage: far_forest_test d3d12|vulkan OUTPUT_FOLDER
#include <cstdio>
#include <cstring>
#include <string>

#include "poligon/render/renderer.h"
#include "poligon/world/far_forest.h"
#include "test_support.h"

namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 160;

// Pixels that differ from `empty` (the same view without strips) by more than a little.
int CountChanged(const poligon::Image& frame, const poligon::Image& empty) {
    int changed = 0;
    for (size_t i = 0; i < frame.pixels.size(); i += 4) {
        int difference = 0;
        for (int c = 0; c < 3; ++c) {
            difference = std::max(difference, std::abs(frame.pixels[i + c] - empty.pixels[i + c]));
        }
        changed += difference > 8 ? 1 : 0;
    }
    return changed;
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
        std::printf("usage: far_forest_test d3d12|vulkan OUTPUT_FOLDER\n");
        return 2;
    }

    // A land of 8 x 8 patches of 512 m, gently rolling, its background a point every 64 m.
    poligon::LandInfo land;
    land.grid.patch_size = 512.0;
    land.grid.patch_count_x = 8;
    land.grid.patch_count_z = 8;
    land.size_x = 4096.0f;
    land.size_z = 4096.0f;
    land.world_origin = {-2048.0, 0.0, -2048.0};
    land.background = poligon::MakeNoiseHeightMap(65, 65, 64.0f, 7, 1500.0f, 60.0f);
    // Forest on the half with smaller x (map x below 2048 m), none on the other.
    poligon::FarForestSettings settings;
    settings.density.width = 65;
    settings.density.depth = 65;
    settings.density.spacing = 64.0f;
    settings.density.heights.resize(65 * 65);
    for (int z = 0; z < 65; ++z) {
        for (int x = 0; x < 65; ++x) {
            settings.density.heights[static_cast<size_t>(z * 65 + x)] = x <= 31 ? 1.0f : 0.0f;
        }
    }

    poligon::RendererConfig config;
    config.width = kWidth;
    config.height = kHeight;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    poligon::Renderer renderer(config);
    // The strip's picture: dark green trees with a jagged top, transparent above.
    poligon::Image picture = poligon::MakeSolidImage(128, 32, 0, 0, 0, 0);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 128; ++x) {
            const int top = 6 + (x * 7 % 13);
            if (y >= top) {
                std::uint8_t* pixel = &picture.pixels[static_cast<size_t>(y * 128 + x) * 4];
                pixel[0] = 30;
                pixel[1] = 70;
                pixel[2] = 25;
                pixel[3] = 255;
            }
        }
    }
    poligon::TextureOptions options;
    options.is_color = true;
    options.coverage_cutoff = 0.5f;
    settings.strip_texture = renderer.CreateTexture(picture, options);
    settings.radius = 3;
    settings.fade_width = 200.0f;
    poligon::FarForest far_forest(renderer, land, settings);

    // The camera stands in the land's middle (patch 4, 4); plants hold the 3 x 3 around it.
    const glm::dvec3 middle(0.0, 80.0, 0.0);
    std::vector<poligon::PatchCoord> plants;
    for (int z = 3; z <= 5; ++z) {
        for (int x = 3; x <= 5; ++x) {
            plants.push_back({x, z});
        }
    }
    far_forest.Update(middle, plants);
    poligon::FarForestStats stats = far_forest.GetStats();
    std::printf("  patches with strips %d, strip pieces %d, meshes made %d\n", stats.patches, stats.strips, stats.rebuilds);
    // Within 3 patches: columns 1 to 7 and rows 1 to 7; forest in columns 1 to 3 (map x below
    // 2048 m); column 3 has plants in rows 3 to 5.
    Expect(stats.patches == 7 * 3 - 3 && stats.strips == stats.patches * 128,
           "strips on the forest's patches without plants within the radius, 2 x 8 x 8 pieces each");
    far_forest.Update(middle + glm::dvec3(10.0, 0.0, 0.0), plants);
    Expect(far_forest.GetStats().rebuilds == 1, "moving within the patch with the same plants makes nothing again");

    poligon::DirectionalLight sun;
    sun.direction = glm::normalize(glm::vec3(0.3f, -1.0f, 0.2f));
    poligon::Environment environment;
    environment.shadows = false;
    poligon::Image frame;
    poligon::Image empty;
    const auto look = [&](const glm::dvec3& toward, bool with_strips, poligon::Image& out) {
        poligon::Camera camera;
        camera.position = middle;
        camera.target = middle + toward;
        camera.vertical_fov_degrees = 40.0f;
        renderer.BeginFrame(camera, sun, environment);
        if (with_strips) {
            far_forest.Draw(renderer);
        }
        renderer.EndFrame();
        renderer.CaptureFrame(out);
    };
    const glm::dvec3 west(-1.0, -0.06, 0.0);
    const glm::dvec3 east(1.0, -0.06, 0.0);
    look(west, false, empty);
    look(west, true, frame);
    const int towards_forest = CountChanged(frame, empty);
    renderer.SaveFrameToPng((std::string(argv[2]) + "/far_forest_" + argv[1] + ".png").c_str());
    look(east, false, empty);
    look(east, true, frame);
    const int towards_bare = CountChanged(frame, empty);
    std::printf("  pixels with strips: towards the forest %d, towards the bare half %d\n", towards_forest, towards_bare);
    Expect(towards_forest > kWidth * kHeight / 20, "the forest shows on the horizon towards it");
    Expect(towards_bare == 0, "no strips where the density map has no forest");

    // A fade far wider than the land leaves almost every pixel out.
    far_forest.GetMaterial().SetParameter("fade_width", 1e6f);
    look(west, false, empty);
    look(west, true, frame);
    const int faded = CountChanged(frame, empty);
    std::printf("  with a fade of 1000 km: %d\n", faded);
    Expect(faded < towards_forest / 20, "strips fade in with the distance from the patches with plants");

    // Plants on fewer patches: the mesh is made again with more patches.
    far_forest.Update(middle, {{4, 4}});
    stats = far_forest.GetStats();
    Expect(stats.rebuilds == 2 && stats.patches == 7 * 3, "other patches with plants make the mesh again");
    return test::ExitCode();
}
