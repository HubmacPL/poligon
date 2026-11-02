// Example: a road over hills. MakeGroundStrip makes a band along a curve from the land's
// heights, and Renderer::DrawGroundStrip paints it onto the ground: soft edges from the
// texture's alpha, the ground's own shadows and light, trees standing on it not climbed.
// With the optional counts it also prints what a frame costs.
// Usage: example_ground_strip OUTPUT.png [PIECES FRAMES WIDTH HEIGHT [low]]
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "poligon/render/ground_strip.h"
#include "poligon/render/renderer.h"
#include "poligon/world/ground_strip.h"
#include "poligon/world/height_map.h"
#include "poligon/world/terrain.h"

int main(int argc, char** argv) {
    if (argc != 2 && argc != 6 && argc != 7) {
        std::fprintf(stderr, "usage: example_ground_strip OUTPUT.png [PIECES FRAMES WIDTH HEIGHT [low]]\n");
        return 2;
    }
    const int pieces = argc >= 6 ? std::atoi(argv[2]) : 8;
    const int frames = argc >= 6 ? std::atoi(argv[3]) : 1;

    poligon::RendererConfig config;
    config.width = argc >= 6 ? std::atoi(argv[4]) : 640;
    config.height = argc >= 6 ? std::atoi(argv[5]) : 360;
    config.headless = true;
    config.post.exposure = 0.5f;
    poligon::Renderer renderer(config);

    const poligon::HeightMap map = poligon::MakeNoiseHeightMap(257, 257, 4.0f, 11u, 120.0f, 10.0f);
    poligon::TerrainConfig terrain_config;
    terrain_config.origin = {-512.0f, 0.0f, -512.0f};
    terrain_config.material.tile_sizes[0] = 4.0f;
    poligon::Terrain terrain(renderer, map, terrain_config);
    const auto height = [&terrain](double x, double z) { return static_cast<float>(terrain.GetHeight(x, z)); };

    // A picture of a road: dark earth, with alpha falling off at both edges. u runs across it.
    poligon::Image road_image = poligon::MakeSolidImage(64, 64, 70, 58, 45);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const float edge = static_cast<float>(std::min(x, 63 - x)) / 10.0f;
            road_image.pixels[static_cast<size_t>(y * 64 + x) * 4 + 3] = static_cast<std::uint8_t>(std::min(edge, 1.0f) * 255.0f);
        }
    }
    poligon::GroundStripMaterial road;
    road.texture = renderer.CreateTexture(road_image);

    // The curve is cut into pieces, as a streamed world cuts it by patches. Each piece is its
    // own mesh, drawn when it is in view; start_distance carries the texture across the cuts.
    std::vector<poligon::MeshHandle> meshes;
    float walked = 0.0f;
    const double piece_length = 800.0 / pieces;
    for (int piece = 0; piece < pieces; ++piece) {
        std::vector<glm::dvec2> curve;
        for (int i = 0; i <= 8; ++i) {
            const double x = -400.0 + (piece + i / 8.0) * piece_length;
            curve.push_back({x, std::sin(x * 0.012) * 60.0});
        }
        poligon::GroundStripSettings settings;
        settings.width = 7.0f;
        settings.start_distance = walked;
        std::vector<poligon::MeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        walked += poligon::MakeGroundStrip(curve.data(), static_cast<int>(curve.size()), settings, height, glm::dvec3(0.0), vertices, indices);
        meshes.push_back(renderer.CreateMesh(vertices.data(), static_cast<int>(vertices.size()), indices.data(), static_cast<int>(indices.size())));
    }

    poligon::Camera camera;
    camera.position = {-40.0, height(-40.0, 90.0) + 28.0, 90.0};
    camera.target = {20.0, height(20.0, 0.0), 0.0};
    if (argc == 7) {
        // Standing on the road, looking along it.
        const auto on_road = [&height](double x, float above) {
            const double z = std::sin(x * 0.012) * 60.0;
            return glm::dvec3(x, static_cast<double>(height(x, z) + above), z);
        };
        camera.position = on_road(-200.0, 1.8f);
        camera.target = on_road(-140.0, 1.0f);
    }
    poligon::DirectionalLight sun;
    sun.color = {2.6f, 2.45f, 2.2f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_light = true;

    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < frames; ++frame) {
        renderer.BeginFrame(camera, sun, environment);
        terrain.Draw(camera);
        for (const poligon::MeshHandle mesh : meshes) {
            renderer.DrawGroundStrip(mesh, glm::dvec3(0.0), glm::mat4(1.0f), road);
        }
        renderer.EndFrame();
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("%d pieces, %d in view\n", pieces, renderer.GetFrameStats().ground_strips_drawn);
    if (argc >= 6) {
        std::printf("%d frames: %.2f ms per frame\n", frames, seconds * 1000.0 / frames);
    }
    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
