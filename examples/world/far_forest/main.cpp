// Example: the far forest. Beyond the patches where plants stand, forests are drawn as upright
// strips of painted trees (FarForest), placed by a density map over the whole land: here a
// forest on a ring of land around the camera, with a gap to the north-east.
// Usage: example_far_forest OUTPUT.png
#include <cmath>
#include <cstdio>
#include <vector>

#include "poligon/render/renderer.h"
#include "poligon/world/far_forest.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_far_forest OUTPUT.png\n");
        return 2;
    }
    // --- The land: 8 x 8 patches of 512 m, flat, its far heights a point every 64 m. A game
    // gets this from its land (LandSource::GetInfo). ---
    poligon::LandInfo land;
    land.grid.patch_size = 512.0;
    land.grid.patch_count_x = 8;
    land.grid.patch_count_z = 8;
    land.size_x = 4096.0f;
    land.size_z = 4096.0f;
    land.world_origin = {-2048.0, 0.0, -2048.0};
    land.background.width = 65;
    land.background.depth = 65;
    land.background.spacing = 64.0f;
    land.background.heights.assign(65 * 65, 0.0f);

    // --- Where forest grows: 1 between 900 and 1900 m from the middle, except north-east. ---
    poligon::FarForestSettings settings;
    settings.density = land.background;
    for (int z = 0; z < 65; ++z) {
        for (int x = 0; x < 65; ++x) {
            const float dx = x * 64.0f - 2048.0f;
            const float dz = z * 64.0f - 2048.0f;
            const float distance = std::sqrt(dx * dx + dz * dz);
            const bool gap = dx > 0.0f && dz < 0.0f;
            settings.density.heights[static_cast<size_t>(z * 65 + x)] = distance > 900.0f && distance < 1900.0f && !gap ? 1.0f : 0.0f;
        }
    }

    poligon::RendererConfig config;
    config.width = 640;
    config.height = 360;
    config.headless = true;
    config.post.exposure = 0.45f;
    poligon::Renderer renderer(config);

    // --- The strip's picture: trees of varied height on its bottom edge, transparent above. A
    // game paints this (or renders it from its tree models). ---
    poligon::Image picture = poligon::MakeSolidImage(256, 64, 0, 0, 0, 0);
    for (int x = 0; x < 256; ++x) {
        const float crown = 0.5f + 0.5f * std::abs(std::sin(static_cast<float>(x) * 0.21f)) * std::abs(std::cos(static_cast<float>(x) * 0.047f));
        const int top = static_cast<int>(64.0f * (1.0f - crown));
        for (int y = top; y < 64; ++y) {
            std::uint8_t* pixel = &picture.pixels[static_cast<size_t>(y * 256 + x) * 4];
            const float shade = 0.6f + 0.4f * static_cast<float>(y - top) / 64.0f;
            pixel[0] = static_cast<std::uint8_t>(28 * shade);
            pixel[1] = static_cast<std::uint8_t>(62 * shade);
            pixel[2] = static_cast<std::uint8_t>(26 * shade);
            pixel[3] = 255;
        }
    }
    poligon::TextureOptions options;
    options.is_color = true;
    options.coverage_cutoff = 0.5f;
    settings.strip_texture = renderer.CreateTexture(picture, options);
    settings.radius = 4;

    // --- The far forest. Plants (a Vegetation) would hold the 3 x 3 patches around the camera:
    // the strips stay off those and fade in beyond them. ---
    poligon::FarForest far_forest(renderer, land, settings);
    poligon::Camera camera;
    camera.position = {0.0, 12.0, 0.0};
    camera.target = {-1000.0, 30.0, 600.0};
    camera.vertical_fov_degrees = 30.0f;
    std::vector<poligon::PatchCoord> with_plants;
    for (int z = 3; z <= 5; ++z) {
        for (int x = 3; x <= 5; ++x) {
            with_plants.push_back({x, z});
        }
    }
    far_forest.Update(camera.position, with_plants);  // every frame, before BeginFrame
    const poligon::FarForestStats stats = far_forest.GetStats();
    std::printf("%d patches with %d strip pieces\n", stats.patches, stats.strips);

    poligon::DirectionalLight sun;
    sun.direction = glm::normalize(glm::vec3(-0.4f, -0.5f, 0.3f));
    sun.color = {2.6f, 2.45f, 2.2f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_light = true;
    environment.fog_density = 0.00006f;
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    renderer.BeginFrame(camera, sun, environment);
    renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(glm::mat4(1.0f), {8000.0f, 1.0f, 8000.0f}),
                      poligon::Color{0.35f, 0.42f, 0.24f, 1.0f});
    far_forest.Draw(renderer);
    renderer.EndFrame();
    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
