// Checks a game's material shader (docs/en/shaders.md) on the world's draw paths: a Vegetation
// species with a mesh level and an impostor level whose impostor the shader baked and its Light
// lights, and ground cover on a terrain. The shader is tests/render/shaders/test_material.material.hlsl
// with `flat_light`, so every lit pixel is its base color times 0.5 under a sun from above.
// Usage: material_paths_test d3d12|vulkan PACKAGE.pshader
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "poligon/world/ground_cover.h"
#include "poligon/world/height_map.h"
#include "poligon/world/terrain.h"
#include "poligon/world/vegetation.h"
#include "test_support.h"

namespace {

constexpr int kSize = 256;

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    return &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: material_paths_test d3d12|vulkan PACKAGE.pshader\n");
        return 2;
    }
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    const poligon::MaterialShaderHandle shader = renderer.CreateMaterialShader(package, error);
    Expect(shader.id != 0, "the material shader is made");
    const glm::mat4 identity(1.0f);

    // Plain 0.5 gray, tinted blue; lit by the shader's own Light at half the base color.
    poligon::TextureOptions data_texture;
    data_texture.is_color = false;
    poligon::Material blue;
    blue.SetShader(shader);
    blue.SetTexture("pattern", renderer.CreateTexture(poligon::MakeSolidImage(4, 4, 128, 128, 128), data_texture));
    blue.SetParameter("tint", glm::vec3(0.0f, 0.0f, 1.0f));
    blue.SetParameter("flat_light", 0.5f);
    poligon::DirectionalLight sun;
    sun.direction = {0.0f, -1.0f, 0.0f};
    sun.ambient = {0.0f, 0.0f, 0.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    poligon::Image frame;
    // 0.502 x 0.5 = 0.251, stored as 137.
    const int expected_blue = 137;

    // --- Vegetation: a cube plant, its mesh up to 20 m, its impostor (baked by the shader) to 200 m ---
    {
        poligon::ImpostorPart part;
        part.mesh = cube;
        part.material = blue;
        part.transform = glm::translate(identity, {0.0f, 0.5f, 0.0f});
        poligon::Impostor pictures;
        renderer.BakeImpostor(&part, 1, 8, 32, pictures);
        poligon::VegetationSpecies species;
        species.fade_width = 0.0f;
        poligon::VegetationLevel near;
        near.parts.push_back({cube, blue, part.transform});
        near.max_distance = 20.0f;
        poligon::VegetationLevel far;
        far.impostor = renderer.CreateImpostor(pictures);
        far.impostor_material = blue;
        far.max_distance = 200.0f;
        species.levels = {near, far};
        poligon::Vegetation vegetation;
        const int kind = vegetation.AddSpecies(species);
        vegetation.AddInstance(kind, glm::dvec3(0.0), identity);
        // Distances count along the ground: from above at 6 m the mesh level, from 40 m to the
        // side the impostor.
        for (const double distance : {0.0, 40.0}) {
            poligon::Camera camera;
            camera.position = distance == 0.0 ? glm::dvec3(0.0, 6.0, 0.01) : glm::dvec3(distance, 3.0, 0.0);
            camera.target = {0.0, 0.5, 0.0};
            camera.up = distance == 0.0 ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
            camera.vertical_fov_degrees = distance == 0.0 ? 60.0f : 5.0f;
            renderer.BeginFrame(camera, sun, environment);
            vegetation.Draw(renderer, camera);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
            const std::uint8_t* pixel = PixelAt(frame, kSize / 2, kSize / 2);
            const poligon::VegetationStats stats = vegetation.GetStats();
            std::printf("  vegetation %.0f m away: %d %d %d (expected blue %d), plants per level %d %d\n", distance, pixel[0], pixel[1],
                        pixel[2], expected_blue, stats.instances_per_level[0], stats.instances_per_level[1]);
            Expect(stats.instances_per_level[distance == 0.0 ? 0 : 1] == 1, "the plant is drawn at the level its distance asks for");
            Expect(pixel[0] <= 2 && std::abs(pixel[2] - expected_blue) <= 6,
                   distance == 0.0 ? "Vegetation draws its mesh level with the material" : "Vegetation's impostor is lit by the material's Light");
        }
    }

    // --- Ground cover on a flat terrain: tufts of the material ---
    {
        const poligon::HeightMap map = poligon::MakeNoiseHeightMap(101, 101, 2.0f, 5u, 40.0f, 0.0f);
        poligon::TerrainConfig terrain_config;
        terrain_config.origin = {-100.0f, 0.0f, -100.0f};
        poligon::Terrain terrain(renderer, map, terrain_config);
        poligon::GroundCoverLayer tufts;
        tufts.species.levels.resize(1);
        tufts.species.levels[0].parts.push_back({cube, blue, glm::scale(identity, glm::vec3(0.8f))});
        tufts.species.levels[0].max_distance = 60.0f;
        tufts.density = 2.0f;
        tufts.max_slope_degrees = 90.0f;
        poligon::GroundCover cover(terrain, 40.0f, 16.0f);
        cover.AddLayer(tufts);
        cover.Update({0.0f, 20.0f, 0.0f});
        poligon::Camera camera;
        camera.position = {0.0, 20.0, 0.01};
        camera.target = {0.0, 0.0, 0.0};
        camera.up = {0.0f, 0.0f, -1.0f};
        renderer.BeginFrame(camera, sun, environment);
        terrain.Draw(camera);
        cover.Draw(renderer, camera);
        renderer.EndFrame();
        renderer.CaptureFrame(frame);
        int blue_pixels = 0;
        for (int y = 0; y < kSize; ++y) {
            for (int x = 0; x < kSize; ++x) {
                const std::uint8_t* pixel = PixelAt(frame, x, y);
                blue_pixels += pixel[0] <= 2 && std::abs(pixel[2] - expected_blue) <= 6 ? 1 : 0;
            }
        }
        std::printf("  ground cover: %d pixels of the material\n", blue_pixels);
        Expect(blue_pixels > 500, "ground cover draws its tufts with the material");
    }

    renderer.DestroyMaterialShader(shader);
    return test::ExitCode();
}
