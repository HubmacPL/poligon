// Example: contrast adaptive sharpening after tone mapping (PostSettings::adaptive_sharpening,
// AMD's FidelityFX CAS). A field of tall grass blades and a textured floor under TAA, which
// softens the finest detail; the left half as TAA leaves it, the right half sharpened at 0.5.
// Usage: example_adaptive_sharpen OUTPUT.png
#include <cstdio>
#include <vector>

#include "poligon/core/image.h"
#include "poligon/render/renderer.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_adaptive_sharpen OUTPUT.png\n");
        return 2;
    }
    const glm::mat4 identity(1.0f);
    poligon::Image halves[2];
    for (int half = 0; half < 2; ++half) {
        poligon::RendererConfig config;
        config.width = 480;
        config.height = 270;
        config.headless = true;
        config.post.temporal_aa = true;
        config.post.adaptive_sharpening = half == 1;
        config.post.adaptive_sharpness = 0.5f;
        poligon::Renderer renderer(config);
        // A floor of small stones: a noise of browns.
        poligon::Image stones = poligon::MakeSolidImage(256, 256, 0, 0, 0);
        std::uint32_t seed = 7u;
        for (size_t i = 0; i < stones.pixels.size(); i += 4) {
            seed = seed * 1664525u + 1013904223u;
            const int value = 70 + static_cast<int>(seed >> 25);
            stones.pixels[i] = static_cast<std::uint8_t>(value);
            stones.pixels[i + 1] = static_cast<std::uint8_t>(value * 0.85);
            stones.pixels[i + 2] = static_cast<std::uint8_t>(value * 0.6);
        }
        poligon::Material floor;
        floor.texture = renderer.CreateTexture(stones);
        floor.uv_scale = {20.0f, 20.0f};
        floor.roughness = 1.0f;
        poligon::Material blade;
        blade.color = {0.3f, 0.5f, 0.15f, 1.0f};
        blade.roughness = 1.0f;
        const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
        const poligon::MeshHandle cube = renderer.CreateCubeMesh();
        std::vector<glm::mat4> blades;
        for (int i = 0; i < 400; ++i) {
            seed = seed * 1664525u + 1013904223u;
            const float x = static_cast<float>(seed >> 8) / 16777216.0f * 12.0f - 6.0f;
            seed = seed * 1664525u + 1013904223u;
            const float z = static_cast<float>(seed >> 8) / 16777216.0f * -10.0f;
            blades.push_back(glm::translate(identity, {x, 0.3f, z}) * glm::scale(identity, {0.02f, 0.6f, 0.02f}));
        }
        poligon::Camera camera;
        camera.position = {0.0, 1.2, 3.0};
        camera.target = {0.0, 0.3, -2.0};
        poligon::DirectionalLight sun;
        sun.color = {2.0f, 1.9f, 1.7f, 1.0f};
        sun.ambient = {0.35f, 0.38f, 0.45f, 1.0f};
        poligon::Environment environment;
        environment.draw_sky = true;
        for (int frame = 0; frame < 16; ++frame) {
            renderer.BeginFrame(camera, sun, environment);
            renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(identity, {40.0f, 1.0f, 40.0f}), floor);
            renderer.DrawMeshInstances(cube, blade, glm::dvec3(0.0), blades.data(), static_cast<int>(blades.size()));
            renderer.EndFrame();
        }
        renderer.CaptureFrame(halves[half]);
    }
    poligon::Image picture = halves[0];
    for (int y = 0; y < picture.height; ++y) {
        for (int x = picture.width / 2; x < picture.width; ++x) {
            for (int c = 0; c < 4; ++c) {
                const size_t index = static_cast<size_t>(y * picture.width + x) * 4 + c;
                picture.pixels[index] = halves[1].pixels[index];
            }
        }
    }
    if (!poligon::SaveImageToPng(argv[1], picture)) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
