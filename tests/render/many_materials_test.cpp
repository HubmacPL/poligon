// A frame of more material changes than a Direct3D 12 sampler heap holds, drawn through the
// renderer: 225 cubes, each with its own texture. Each material binds 11 samplers while the
// instance buffer and the trample map stay bound from the pipeline, which is how a real scene went
// wrong in SDL (descriptor_heap_test.cpp has the reason and the exact cases). Rebinding the
// pipeline writes one sampler more, so the frames meet the end of the heap at every position.
// Usage: many_materials_test d3d12|vulkan
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "poligon/render/renderer.h"
#include "test_support.h"

namespace {

constexpr int kAcross = 15;
constexpr int kMaterials = kAcross * kAcross;

float ToLinear(std::uint8_t value) {
    const float v = static_cast<float>(value) / 255.0f;
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

// Different for every cube: three separate walks, none of them near black.
void ColorOf(int index, std::uint8_t* color) {
    color[0] = static_cast<std::uint8_t>(60 + index * 67 % 191);
    color[1] = static_cast<std::uint8_t>(60 + index * 131 % 181);
    color[2] = static_cast<std::uint8_t>(60 + index * 29 % 163);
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
        std::printf("usage: many_materials_test d3d12|vulkan\n");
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

    poligon::TextureOptions plain;
    plain.generate_mipmaps = false;
    std::vector<poligon::Material> materials(kMaterials);
    for (int i = 0; i < kMaterials; ++i) {
        std::uint8_t color[3];
        ColorOf(i, color);
        materials[static_cast<size_t>(i)].texture = renderer.CreateTexture(poligon::MakeSolidImage(1, 1, color[0], color[1], color[2]), plain);
        materials[static_cast<size_t>(i)].roughness = 1.0f;
    }

    // Even light, sun off: a surface comes out as its texture.
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {1.0f, 1.0f, 1.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    poligon::Camera camera;
    camera.position = {0.0, 0.0, 14.25};
    camera.target = {0.0, 0.0, 0.0};

    // The front faces are 13.75 m away, where 1 m is 16 pixels.
    for (int rebinds = 0; rebinds <= 10; ++rebinds) {
        renderer.BeginFrame(camera, light, environment);
        for (int i = 0; i < kMaterials; ++i) {
            poligon::Material material = materials[static_cast<size_t>(i)];
            material.double_sided = i < rebinds && (i & 1) != 0;  // another pipeline
            const glm::mat4 transform = glm::scale(
                glm::translate(glm::mat4(1.0f), {static_cast<float>(i % kAcross - 7), static_cast<float>(7 - i / kAcross), 0.0f}),
                glm::vec3(0.8f));
            renderer.DrawMeshInstances(cube, material, glm::dvec3(0.0), &transform, 1);
        }
        renderer.EndFrame();
        poligon::Image picture;
        renderer.CaptureFrame(picture);

        int wrong = 0;
        for (int i = 0; i < kMaterials; ++i) {
            const int x = 128 + (i % kAcross - 7) * 16;
            const int y = 128 + (i / kAcross - 7) * 16;
            const std::uint8_t* pixel = &picture.pixels[static_cast<size_t>(y * picture.width + x) * 4];
            std::uint8_t color[3];
            ColorOf(i, color);
            for (int channel = 0; channel < 3; ++channel) {
                if (std::fabs(ToLinear(pixel[channel]) - ToLinear(color[channel])) > 0.05f) {
                    ++wrong;
                    break;
                }
            }
        }
        std::printf("  %d pipeline changes: %d of %d cubes wrong\n", rebinds, wrong, kMaterials);
        Expect(wrong == 0, "every cube shows its own texture");
    }
    return test::ExitCode();
}
