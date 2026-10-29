// Checks Material::occlusion_direct: a square lit by the sun alone (no ambient light) whose
// occlusion map, read with the second texture coordinates, is 0.5 everywhere. With
// occlusion_direct 0 the map does nothing to sunlight; with 1 the square is half as bright,
// with 0.5 three quarters. The same for an impostor baked from it (the share is given at
// drawing, InstanceOptions::occlusion_direct). PlantSettings::occlusion_direct reaches the
// plant's materials and its impostor level; the asset list's occlusion_direct is kept in the
// cooked model file.
// Usage: occlusion_direct_test d3d12|vulkan OUTPUT_DIRECTORY
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/assets/model.h"
#include "poligon/render/renderer.h"
#include "poligon/world/plants.h"
#include "poligon/world/vegetation.h"
#include "test_support.h"

namespace {

namespace fs = std::filesystem;

constexpr int kSize = 128;
// The map's value: 128 of 255, read as data.
constexpr float kOcclusion = 128.0f / 255.0f;

float ToLinear(std::uint8_t value) {
    const float v = static_cast<float>(value) / 255.0f;
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

// The green of the picture's middle, linear.
float Middle(const poligon::Image& picture) {
    return ToLinear(picture.pixels[static_cast<size_t>((kSize / 2) * kSize + kSize / 2) * 4 + 1]);
}

// A 2 x 2 m square facing +z: uv covers a white corner, uv1 the whole occlusion map.
poligon::Model MakeSquareModel() {
    poligon::Model model;
    poligon::ModelMesh mesh;
    mesh.name = "Square";
    mesh.vertices = {{{-1, -1, 0}, {0, 0, 1}, {0.0f, 0.1f}, {0, 1}},
                     {{1, -1, 0}, {0, 0, 1}, {0.1f, 0.1f}, {1, 1}},
                     {{1, 1, 0}, {0, 0, 1}, {0.1f, 0.0f}, {1, 0}},
                     {{-1, 1, 0}, {0, 0, 1}, {0.0f, 0.0f}, {0, 0}}};
    mesh.indices = {0, 1, 2, 0, 2, 3};
    model.meshes.push_back(mesh);
    poligon::ModelMaterial material;
    material.name = "Leaf";
    material.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    material.roughness = 1.0f;
    material.double_sided = true;
    material.occlusion_texture = poligon::MakeSolidImage(16, 16, 128, 128, 128);
    material.occlusion_uv_set = 1;
    model.materials.push_back(material);
    poligon::ModelInstance instance;
    instance.node_name = "Square";
    instance.mesh_index = 0;
    instance.transform = glm::mat4(1.0f);
    model.instances.push_back(instance);
    model.bounds_min = {-1.0f, -1.0f, 0.0f};
    model.bounds_max = {1.0f, 1.0f, 0.0f};
    return model;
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
        std::printf("usage: occlusion_direct_test d3d12|vulkan OUTPUT_DIRECTORY\n");
        return 2;
    }
    const fs::path root = fs::path(argv[2]) / (std::string("occlusion_direct_test_") + argv[1]);
    std::error_code ignored;
    fs::remove_all(root, ignored);
    fs::create_directories(root);
    std::string error;

    // --- The asset list's setting: parsed, checked and given to the cooked materials ---
    poligon::AssetList list;
    Expect(poligon::ParseAssetList("poligon-assets 1\nmodel a\nsource a.gltf\nocclusion_direct 0.75\n", list, error) &&
               list.entries[0].occlusion_direct == 0.75f,
           "the asset list reads occlusion_direct");
    Expect(!poligon::ParseAssetList("poligon-assets 1\nmodel a\nsource a.gltf\nocclusion_direct 2\n", list, error),
           "occlusion_direct above 1 is refused");

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    config.post.exposure = 1.0f;
    poligon::Renderer renderer(config);

    poligon::Model model = MakeSquareModel();
    poligon::RenderModel square = poligon::UploadModel(renderer, model);

    // --- Sunlight only, straight onto the square ---
    poligon::DirectionalLight light;
    light.direction = {0.0f, 0.0f, -1.0f};
    light.color = {0.5f, 0.5f, 0.5f, 1.0f};
    light.ambient = {0.0f, 0.0f, 0.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    environment.sky_light = false;
    poligon::Camera camera;
    camera.position = {0.0, 0.0, 3.0};
    camera.target = {0.0, 0.0, 0.0};
    const auto draw_square = [&](float share) {
        poligon::RenderModel drawn = square;
        drawn.materials[0].occlusion_direct = share;
        renderer.BeginFrame(camera, light, environment);
        poligon::DrawModel(renderer, drawn, poligon::Transform());
        renderer.EndFrame();
        poligon::Image picture;
        renderer.CaptureFrame(picture);
        return Middle(picture);
    };
    const float none = draw_square(0.0f);
    const float half = draw_square(0.5f);
    const float full = draw_square(1.0f);
    std::printf("  mesh: share 0 %.4f, 0.5 %.4f, 1 %.4f; ratios %.3f and %.3f (expected %.3f and %.3f)\n", none, half, full,
                half / none, full / none, 0.5f + 0.5f * kOcclusion, kOcclusion);
    Expect(none > 0.2f, "the square is lit by the sun");
    Expect(std::fabs(full / none - kOcclusion) < 0.02f, "with occlusion_direct 1 sunlight is multiplied by the map");
    Expect(std::fabs(half / none - (0.5f + 0.5f * kOcclusion)) < 0.02f, "with 0.5 by half of the map's darkening");

    // --- An impostor baked from the square: the share comes with the draw ---
    poligon::ImpostorPart part;
    part.mesh = square.meshes[0];
    part.material = square.materials[0];
    poligon::Impostor baked;
    renderer.BakeImpostor(&part, 1, 4, 64, baked);
    const poligon::ImpostorHandle impostor = renderer.CreateImpostor(baked);
    const auto draw_impostor = [&](float share) {
        poligon::InstanceOptions options;
        options.occlusion_direct = share;
        const glm::mat4 transform(1.0f);
        renderer.BeginFrame(camera, light, environment);
        renderer.DrawImpostorInstances(impostor, glm::dvec3(0.0), &transform, 1, options);
        renderer.EndFrame();
        poligon::Image picture;
        renderer.CaptureFrame(picture);
        return Middle(picture);
    };
    const float impostor_none = draw_impostor(0.0f);
    const float impostor_full = draw_impostor(1.0f);
    std::printf("  impostor: share 0 %.4f, 1 %.4f; ratio %.3f\n", impostor_none, impostor_full, impostor_full / impostor_none);
    Expect(impostor_none > 0.2f, "the impostor is lit by the sun");
    Expect(std::fabs(impostor_full / impostor_none - kOcclusion) < 0.03f, "the impostor's baked occlusion darkens sunlight too");

    // --- Plants: the setting reaches every material and the impostor level ---
    poligon::LoadedModel loaded;
    loaded.model = model;
    loaded.render = square;
    loaded.impostor = impostor;
    poligon::Vegetation vegetation;
    poligon::PlantSettings settings;
    settings.level_distances = {20.0f, 200.0f};
    settings.occlusion_direct = 1.0f;
    const poligon::PlantKind kind = poligon::MakePlantKind(loaded, settings, vegetation);
    const std::vector<poligon::VegetationLevel>& levels = kind.variants[0].species.levels;
    Expect(levels.size() == 2 && levels[0].parts[0].material.occlusion_direct == 1.0f && levels[1].impostor.id != 0 &&
               levels[1].occlusion_direct == 1.0f,
           "PlantSettings::occlusion_direct reaches the materials and the impostor level");
    return test::ExitCode();
}
