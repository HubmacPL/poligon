// Checks impostors the asset cooker bakes ("impostor bake" in the asset list): the cooker bakes
// the impostor with the material shader, parameters and textures the list gives the model, so
// the shader's custom values reach the impostor's third picture and the impostor is lit as the
// mesh is; a second cook finds everything up to date and bakes nothing.
// Usage: impostor_cook_test d3d12|vulkan PACKAGE.pshader OUTPUT_FOLDER
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/render/renderer.h"
#include "poligon/world/vegetation.h"
#include "test_support.h"

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    using test::Expect;

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 4 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 4 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: impostor_cook_test d3d12|vulkan PACKAGE.pshader OUTPUT_FOLDER\n");
        return 2;
    }
    // A folder per backend: the two tests may run at once.
    const fs::path folder = fs::path(argv[3]) / (std::string("impostor_cook_") + argv[1]);
    const fs::path source = folder / "source";
    const fs::path cooked = folder / "cooked";
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    fs::create_directories(source, ignored);

    // A box 1 m wide and 1 m high standing on the ground.
    {
        std::ofstream obj(source / "box.obj");
        obj << "v -0.5 0 -0.5\nv 0.5 0 -0.5\nv 0.5 0 0.5\nv -0.5 0 0.5\n"
               "v -0.5 1 -0.5\nv 0.5 1 -0.5\nv 0.5 1 0.5\nv -0.5 1 0.5\n"
               "f 1 2 3 4\nf 8 7 6 5\nf 1 5 6 2\nf 2 6 7 3\nf 3 7 8 4\nf 4 8 5 1\n";
    }
    const std::string list_text = "poligon-assets 1\n"
                                  "shader shade\n"
                                  "source " + fs::absolute(argv[2]).generic_string() + "\n"
                                  "model plant\n"
                                  "source box.obj\n"
                                  "material *\n"
                                  "material_shader shade\n"
                                  "parameter shade 0.25\n"
                                  "impostor bake\n"
                                  "impostor_frames 4\n"
                                  "impostor_size 32\n";
    poligon::AssetList list;
    std::string error;
    Expect(poligon::ParseAssetList(list_text, list, error), "the list with \"impostor bake\" reads");
    const poligon::AssetEntry* plant = list.Find("plant");
    Expect(plant != nullptr && plant->bake_impostor && plant->impostor_frames == 4 && plant->impostor_size == 32,
           "the bake's settings are read");
    poligon::AssetList wrong;
    Expect(!poligon::ParseAssetList("poligon-assets 1\nmodel m\nsource m.obj\nimpostor_frames 64\n", wrong, error) &&
               error.find("impostor_frames") != std::string::npos,
           "a bad impostor setting names itself");

    // One renderer for the whole program: the cooker bakes on it too.
    poligon::RendererConfig config;
    config.width = 64;
    config.height = 64;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    const std::string source_text = source.string();
    const std::string cooked_text = cooked.string();
    poligon::CookReport report = poligon::CookAssets(list, nullptr, source_text.c_str(), cooked_text.c_str(), &renderer);
    for (const std::string& failure : report.errors) {
        std::printf("  %s\n", failure.c_str());
    }
    Expect(report.errors.empty() && report.cooked == 2 && report.impostors_baked == 1, "the cooker cooks the model and bakes its impostor");
    report = poligon::CookAssets(list, nullptr, source_text.c_str(), cooked_text.c_str(), &renderer);
    Expect(report.errors.empty() && report.up_to_date == 2 && report.impostors_baked == 0, "a second cook bakes nothing");

    poligon::AssetLibrary library;
    Expect(library.Open(cooked_text.c_str(), error), "the cooked folder opens");
    const poligon::LoadedModel* loaded = library.LoadModel(renderer, "plant", error);
    Expect(loaded != nullptr && loaded->impostor.id != 0, "the cooked model has the baked impostor");
    if (loaded == nullptr || loaded->impostor.id == 0) {
        return test::ExitCode();
    }

    // The shader's Light gives the base color times its custom value: 0.25, 137 in the
    // sRGB-encoded picture, up close (the mesh) and far away (the impostor, from its third picture).
    const poligon::Material& material = loaded->render.materials[0];
    poligon::VegetationSpecies species;
    species.fade_width = 0.0f;
    poligon::VegetationLevel near;
    near.parts.push_back({loaded->render.meshes[0], material, glm::mat4(1.0f)});
    near.max_distance = 20.0f;
    poligon::VegetationLevel far;
    far.impostor = loaded->impostor;
    far.impostor_material = material;
    far.max_distance = 200.0f;
    species.levels = {near, far};
    poligon::Vegetation vegetation;
    vegetation.AddInstance(vegetation.AddSpecies(species), glm::dvec3(0.0), glm::mat4(1.0f));
    poligon::DirectionalLight sun;
    sun.direction = {0.0f, -1.0f, 0.0f};
    sun.ambient = {0.0f, 0.0f, 0.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    poligon::Image frame;
    int seen[2] = {0, 0};
    for (const int level : {0, 1}) {
        poligon::Camera camera;
        camera.position = level == 0 ? glm::dvec3(0.0, 6.0, 0.01) : glm::dvec3(40.0, 3.0, 0.0);
        camera.target = {0.0, 0.5, 0.0};
        camera.up = level == 0 ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        camera.vertical_fov_degrees = level == 0 ? 60.0f : 5.0f;
        renderer.BeginFrame(camera, sun, environment);
        vegetation.Draw(renderer, camera);
        renderer.EndFrame();
        renderer.CaptureFrame(frame);
        seen[level] = frame.pixels[static_cast<size_t>((32 * frame.width + 32) * 4)];
    }
    std::printf("  shade 0.25 from the list: mesh %d, cooked impostor %d\n", seen[0], seen[1]);
    Expect(std::abs(seen[0] - 137) <= 2, "the mesh has the list's shader and parameter");
    Expect(std::abs(seen[1] - seen[0]) <= 3, "the cooker's impostor was baked with them: its Light gets the same custom value");
    return test::ExitCode();
}
