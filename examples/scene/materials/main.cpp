// Example: materials as files of text, put over what entities draw. Three spheres: plain, with a material,
// and with a second one over it that changes only what it names.
// Usage: example_materials OUTPUT.png
#include <cstdio>
#include <map>

#include "poligon/assets/material_asset.h"
#include "poligon/core/image.h"
#include "poligon/render/renderer.h"
#include "poligon/scene/scene.h"

int main(int argc, char** argv) {
    // A game reads them from a folder: MakeMaterialFolderSource("data/materials").
    std::map<std::string, std::string> files;
    files["gold"] = "poligon-material 1\ncolor 1 0.77 0.34 1\nroughness 0.25\nmetallic 1\n";
    files["worn"] = "poligon-material 1\nroughness 0.8\n";

    poligon::RendererConfig config;
    config.headless = true;
    config.width = 480;
    config.height = 160;
    poligon::Renderer renderer(config);
    flecs::world world;
    poligon::RegisterEngineTypes(world);
    poligon::SceneServices services;
    services.renderer = &renderer;
    {
        poligon::Scene scene(world, services);
        scene.SetMaterialSource([&files](const std::string& name, std::string& text) {
            text = files[name];
            return !text.empty();
        });
        std::string error;
        const bool read = scene.LoadEntitiesFromText(
            "entity plain\n    Transform.position -1.3 0 0\n    ShapeRenderer.shape Sphere\nend\n"
            "entity gold\n    ShapeRenderer.shape Sphere\n    MaterialOverride.material gold\nend\n"
            "entity worn\n    Transform.position 1.3 0 0\n    ShapeRenderer.shape Sphere\n    MaterialOverride.material gold\n    MaterialOverride.material_2 worn\nend\n",
            error);
        if (!read) {
            std::fprintf(stderr, "example_materials: %s\n", error.c_str());
            return 1;
        }
        // Loaded outside the frame; Application does this itself.
        scene.LoadMaterials();
        world.progress(1.0f / 60.0f);
        poligon::Camera camera;
        camera.position = {0.0, 0.6, 4.0};
        camera.target = {0.0, 0.0, 0.0};
        camera.vertical_fov_degrees = 26.0f;
        poligon::DirectionalLight sun;
        sun.direction = {-0.4f, -0.7f, -0.6f};
        renderer.BeginFrame(camera, sun, poligon::Environment{});
        scene.Draw(renderer);
        renderer.EndFrame();
        for (const auto& [name, wrong] : scene.GetMaterialErrors()) {
            std::fprintf(stderr, "example_materials: %s: %s\n", name.c_str(), wrong.c_str());
        }
        if (!scene.GetMaterialErrors().empty()) {
            return 1;
        }
    }
    if (argc > 1 && !renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "example_materials: cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("three spheres drawn\n");
    return 0;
}
