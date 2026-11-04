// Checks a material shader's values over a game's run (docs/en/shaders.md): the shader's own
// values set while the game runs (Renderer::SetMaterialShaderParameter) reach every material that
// did not set the parameter itself, and only those; a kind of plant gives its materials
// parameters of its own (PlantSettings::shader_parameters); impostors keep the material's
// MaterialCustom in a third picture, which the impostor file keeps too, so the shader's Light
// sees the same values on the impostor as on the mesh.
// Usage: material_values_test d3d12|vulkan PACKAGE.pshader OUTPUT_FOLDER
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "poligon/assets/assets.h"
#include "poligon/assets/model.h"
#include "poligon/render/impostor.h"
#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "poligon/world/plants.h"
#include "poligon/world/vegetation.h"
#include "test_support.h"

namespace {

constexpr int kSize = 64;

const std::uint8_t* Middle(const poligon::Image& image) {
    return &image.pixels[static_cast<size_t>((kSize / 2) * image.width + kSize / 2) * 4];
}

// A 2 x 2 m square facing up.
poligon::Model MakeSquareModel() {
    poligon::Model model;
    poligon::ModelMesh mesh;
    mesh.name = "Square";
    mesh.vertices = {{{-1, 0, -1}, {0, 1, 0}, {0, 0}, {0, 0}},
                     {{-1, 0, 1}, {0, 1, 0}, {0, 1}, {0, 1}},
                     {{1, 0, 1}, {0, 1, 0}, {1, 1}, {1, 1}},
                     {{1, 0, -1}, {0, 1, 0}, {1, 0}, {1, 0}}};
    mesh.indices = {0, 1, 2, 0, 2, 3};
    model.meshes.push_back(mesh);
    poligon::ModelMaterial material;
    material.name = "Square";
    model.materials.push_back(material);
    poligon::ModelInstance instance;
    instance.node_name = "Square";
    instance.mesh_index = 0;
    instance.transform = glm::mat4(1.0f);
    model.instances.push_back(instance);
    model.bounds_min = {-1.0f, 0.0f, -1.0f};
    model.bounds_max = {1.0f, 0.0f, 1.0f};
    return model;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 4 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 4 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: material_values_test d3d12|vulkan PACKAGE.pshader OUTPUT_FOLDER\n");
        return 2;
    }
    const std::string output_folder = argv[3];

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    const poligon::MaterialShaderHandle shader = renderer.CreateMaterialShader(package, error);
    if (shader.id == 0) {
        std::printf("%s\n", error.c_str());
        return 1;
    }

    const glm::mat4 identity(1.0f);
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    poligon::DirectionalLight sun;
    sun.direction = {0.0f, -1.0f, 0.0f};
    sun.ambient = {0.0f, 0.0f, 0.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    poligon::Image frame;
    poligon::Camera above;
    above.position = {0.0, 6.0, 0.01};
    above.target = {0.0, 0.0, 0.0};
    above.up = {0.0f, 0.0f, -1.0f};
    const auto draw_cube = [&](const poligon::Material& material) {
        renderer.BeginFrame(above, sun, environment);
        renderer.DrawMesh(cube, glm::dvec3(0.0), glm::scale(identity, {3.0f, 1.0f, 3.0f}), material);
        renderer.EndFrame();
        renderer.CaptureFrame(frame);
        return glm::ivec3(Middle(frame)[0], Middle(frame)[1], Middle(frame)[2]);
    };

    // --- The shader's own values: for materials that did not set the parameter ---
    poligon::Material follows;
    follows.SetShader(shader);
    poligon::Material own = follows;
    Expect(own.SetParameter("tint", glm::vec3(1.0f, 0.0f, 0.0f), &error), "a material sets its own tint");
    Expect(own.shader_values->parameters_set != 0 && follows.shader_values->parameters_set == 0,
           "the material knows which parameters it set itself");
    Expect(draw_cube(follows) == glm::ivec3(255, 255, 255), "without changes a material has the shader's defaults");
    Expect(renderer.SetMaterialShaderParameter(shader, "tint", glm::vec3(0.0f, 1.0f, 0.0f), &error), "the shader's tint is set");
    const glm::ivec3 followed = draw_cube(follows);
    const glm::ivec3 kept = draw_cube(own);
    std::printf("  shader's tint green: following %d %d %d, own red %d %d %d\n", followed.x, followed.y, followed.z, kept.x, kept.y,
                kept.z);
    Expect(followed == glm::ivec3(0, 255, 0), "a material without its own tint takes the shader's");
    Expect(kept == glm::ivec3(255, 0, 0), "a material with its own tint keeps it");
    Expect(!renderer.SetMaterialShaderParameter(shader, "no_such", 1.0f, &error) && error.find("no_such") != std::string::npos,
           "an unknown name is refused");
    Expect(!renderer.SetMaterialShaderParameter(shader, "tint", 1.0f, &error) && error.find("float3") != std::string::npos,
           "a value of the wrong type is refused");
    Expect(!renderer.SetMaterialShaderParameter(poligon::MaterialShaderHandle{}, "tint", 1.0f, &error),
           "the standard material has no values to set");
    renderer.SetMaterialShaderParameter(shader, "tint", glm::vec3(1.0f, 1.0f, 1.0f));

    // --- Impostors: the material's MaterialCustom in a third picture ---
    poligon::Material quarter = follows;
    quarter.SetParameter("shade", 0.25f);
    poligon::ImpostorPart part;
    part.mesh = cube;
    part.material = quarter;
    part.transform = glm::translate(identity, {0.0f, 0.5f, 0.0f});
    poligon::Impostor pictures;
    renderer.BakeImpostor(&part, 1, 8, 32, pictures);
    Expect(pictures.custom.width == pictures.color.width, "the shader's custom values are baked into a third picture");
    const std::uint8_t* baked = &pictures.custom.pixels[static_cast<size_t>((16 + 32 * 4) * pictures.custom.width + 16 + 32 * 4) * 4];
    Expect(std::abs(baked[0] - 64) <= 1, "the picture holds the material's value (0.25)");
    const std::string impostor_path = output_folder + "/material_values_impostor.impostor";
    poligon::Impostor reloaded;
    Expect(poligon::SaveImpostor(impostor_path.c_str(), pictures) && poligon::LoadImpostor(impostor_path.c_str(), reloaded, error) &&
               reloaded.custom.pixels == pictures.custom.pixels,
           "the impostor file keeps the third picture");
    poligon::ImpostorPart standard_part = part;
    standard_part.material = poligon::Material{};
    poligon::Impostor standard_pictures;
    renderer.BakeImpostor(&standard_part, 1, 8, 32, standard_pictures);
    Expect(standard_pictures.custom.width == 0, "a material without custom values makes no third picture");

    // The same plant up close (mesh) and far (impostor): Light gets shade 0.25 in both.
    {
        poligon::VegetationSpecies species;
        species.fade_width = 0.0f;
        poligon::VegetationLevel near;
        near.parts.push_back({cube, quarter, part.transform});
        near.max_distance = 20.0f;
        poligon::VegetationLevel far;
        far.impostor = renderer.CreateImpostor(pictures);
        far.impostor_material = quarter;
        far.max_distance = 200.0f;
        species.levels = {near, far};
        poligon::Vegetation vegetation;
        const int kind = vegetation.AddSpecies(species);
        vegetation.AddInstance(kind, glm::dvec3(0.0), identity);
        int seen[2] = {0, 0};
        for (const int level : {0, 1}) {
            const double distance = level == 0 ? 0.0 : 40.0;
            poligon::Camera camera;
            camera.position = level == 0 ? glm::dvec3(0.0, 6.0, 0.01) : glm::dvec3(distance, 3.0, 0.0);
            camera.target = {0.0, 0.5, 0.0};
            camera.up = level == 0 ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
            camera.vertical_fov_degrees = level == 0 ? 60.0f : 5.0f;
            renderer.BeginFrame(camera, sun, environment);
            vegetation.Draw(renderer, camera);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
            seen[level] = Middle(frame)[0];
        }
        std::printf("  shade 0.25: mesh %d, impostor %d\n", seen[0], seen[1]);
        // 0.25 linear is 137 in the sRGB-encoded picture.
        Expect(std::abs(seen[0] - 137) <= 2, "the mesh is lit by the shader's Light with its custom value");
        Expect(std::abs(seen[1] - seen[0]) <= 3, "the impostor's Light gets the same custom value from the third picture");
        renderer.DestroyImpostor(far.impostor);
    }

    // --- A kind of plant gives its materials parameters of its own ---
    {
        poligon::Model model = MakeSquareModel();
        poligon::LoadedModel loaded;
        loaded.model = model;
        loaded.render = poligon::UploadModel(renderer, model);
        loaded.render.materials[0].SetShader(shader);
        poligon::PlantSettings settings;
        settings.level_distances = {50.0f};
        settings.shader_parameters = {{"shade", {0.5f}}, {"tint", {0.0f, 0.0f, 1.0f}}, {"steps", {2.4f}}};
        poligon::Vegetation vegetation;
        const poligon::PlantKind kind = poligon::MakePlantKind(loaded, settings, vegetation);
        const poligon::Material& given = kind.variants[0].species.levels[0].parts[0].material;
        renderer.SetMaterialShaderParameter(shader, "shade", 0.1f);
        renderer.SetMaterialShaderParameter(shader, "tint", glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::ivec3 kind_color = draw_cube(given);
        std::printf("  kind's shade 0.5, blue, steps 2 over the shader's 0.1 red: %d %d %d\n", kind_color.x, kind_color.y, kind_color.z);
        // Blue 1, halved by steps > 0, times shade 0.5: 0.25 linear, 137 encoded.
        Expect(kind_color.x == 0 && std::abs(kind_color.z - 137) <= 2, "the kind's parameters reach its material and win over the shader's");
        renderer.SetMaterialShaderParameter(shader, "shade", 1.0f);
        renderer.SetMaterialShaderParameter(shader, "tint", glm::vec3(1.0f, 1.0f, 1.0f));
        poligon::DestroyRenderModel(renderer, loaded.render);
    }

    renderer.DestroyMaterialShader(shader);
    return test::ExitCode();
}
