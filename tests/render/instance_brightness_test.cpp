// Checks the brightness instances carry (SetInstanceBrightness): lit by ambient light alone,
// a cube drawn at brightness 0.5 is half as bright as one at 1, both when drawn with
// DrawMeshInstances and when planted in Vegetation with a part moved off the plant's foot
// (whose matrix product must keep the brightness out of the transform).
// Usage: instance_brightness_test d3d12|vulkan
#include <cmath>
#include <cstdio>
#include <cstring>

#include "poligon/render/renderer.h"
#include "poligon/world/vegetation.h"
#include "test_support.h"

namespace {

float ToLinear(std::uint8_t value) {
    const float v = static_cast<float>(value) / 255.0f;
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float LinearAt(const poligon::Image& image, int x, int y) {
    return ToLinear(image.pixels[static_cast<size_t>(y * image.width + x) * 4 + 1]);
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 2 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 2 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: instance_brightness_test d3d12|vulkan\n");
        return 2;
    }
    poligon::RendererConfig config;
    config.width = 256;
    config.height = 256;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();

    // Even light, sun off: a white surface comes out as its brightness. Grey 0.8 keeps the
    // brighter cube below the top of the range.
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {1.0f, 1.0f, 1.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    poligon::Material grey;
    grey.color = {0.8f, 0.8f, 0.8f, 1.0f};
    grey.roughness = 1.0f;

    // Four cubes in a row, 1.5 m apart: two drawn directly, two planted. Plants stand with
    // their foot half a meter below the cube's middle; the part moves the cube up to it.
    glm::mat4 direct[2] = {glm::translate(glm::mat4(1.0f), {-2.25f, 0.0f, 0.0f}),
                           glm::translate(glm::mat4(1.0f), {-0.75f, 0.0f, 0.0f})};
    poligon::SetInstanceBrightness(direct[0], 0.5f);
    Expect(poligon::GetInstanceBrightness(direct[0]) == 0.5f && poligon::GetInstanceBrightness(direct[1]) == 1.0f,
           "an ordinary transform has brightness 1, a set one keeps its value");

    poligon::Vegetation vegetation;
    poligon::VegetationSpecies species;
    species.levels.resize(1);
    species.levels[0].parts.push_back({cube, grey, glm::translate(glm::mat4(1.0f), {0.0f, 0.5f, 0.0f})});
    species.levels[0].max_distance = 100.0f;
    const int id = vegetation.AddSpecies(species);
    vegetation.AddInstance(id, poligon::Transform({0.75, -0.5, 0.0}), 0.5f);
    vegetation.AddInstance(id, poligon::Transform({2.25, -0.5, 0.0}));

    poligon::Camera camera;
    camera.position = {0.0, 0.0, 6.0};
    camera.target = {0.0, 0.0, 0.0};
    renderer.BeginFrame(camera, light, environment);
    renderer.DrawMeshInstances(cube, grey, glm::dvec3(0.0), direct, 2);
    vegetation.Draw(renderer, camera);
    renderer.EndFrame();
    poligon::Image picture;
    renderer.CaptureFrame(picture);

    // The front faces are 5.5 m away: 1 m is about 40 pixels, the cubes' middles lie at
    // pixels 38, 98, 158 and 218 of row 128.
    const float direct_dark = LinearAt(picture, 38, 128);
    const float direct_bright = LinearAt(picture, 98, 128);
    const float planted_dark = LinearAt(picture, 158, 128);
    const float planted_bright = LinearAt(picture, 218, 128);
    std::printf("  drawn: %.3f and %.3f, planted: %.3f and %.3f\n", direct_dark, direct_bright, planted_dark, planted_bright);
    Expect(std::fabs(direct_bright - 0.8f) < 0.04f, "brightness 1 leaves the material's color as it is");
    Expect(std::fabs(direct_dark / direct_bright - 0.5f) < 0.03f, "brightness 0.5 halves an instance's light");
    Expect(std::fabs(planted_bright - direct_bright) < 0.02f, "a planted part moved off the foot is drawn at brightness 1");
    Expect(std::fabs(planted_dark / planted_bright - 0.5f) < 0.03f, "a plant's brightness reaches its moved part");
    return test::ExitCode();
}
