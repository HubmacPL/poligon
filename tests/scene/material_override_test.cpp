// Materials as files: read and written, errors that name the line; put over a shape and over the picture a
// sphere gives, a shader of one's own with its parameters, a shader exchanged while it is in use.
// Usage: material_override_test BACKEND SHADER_FOLDER
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>

#include "poligon/assets/assets.h"
#include "poligon/assets/material_asset.h"
#include "poligon/core/image.h"
#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "poligon/scene/scene.h"
#include "test_support.h"

namespace {

using test::Expect;
namespace fs = std::filesystem;

void TestText() {
    poligon::MaterialAsset material;
    std::string error;
    const std::string text = "poligon-material 1\nshader leaves\ncolor 1 0.5 0 1\nroughness 0.25\nblend Cutout\ntexture base_color bark/oak\nparameter sway 0.5\n";
    Expect(poligon::ParseMaterial(text, material, error) && material.shader == "leaves" && *material.Find("roughness") == "0.25" && *material.Find("texture.base_color") == "bark/oak",
           "a material is read");
    Expect(poligon::WriteMaterial(material) == text, "and written the same");
    Expect(material.Set("metallic", "1", error) && poligon::WriteMaterial(material).find("roughness 0.25\nmetallic 1\nblend") != std::string::npos, "a value is set at its place");
    Expect(material.Set("roughness", "", error) && material.Find("roughness") == nullptr && !material.Set("roughness", "", error), "and taken away");
    Expect(!material.Set("roughness", "2", error) && !material.Set("color", "1 1", error) && !material.Set("blend", "Glass", error) && !material.Set("double_sided", "yes", error) &&
               !material.Set("softness", "1", error) && !material.Set("parameter.sway", "fast", error),
           "wrong values and names are refused");
    for (const auto& [wrong, line] : std::map<std::string, std::string>{{"poligon-material 1\n\nroughnes 1\n", "line 3"},
                                                                         {"poligon-material 1\nroughness 1\nroughness 1\n", "line 3"},
                                                                         {"poligon-material 1\nroughness\n", "line 2"},
                                                                         {"roughness 1\n", "line 1"}}) {
        Expect(!poligon::ParseMaterial(wrong, material, error) && error.find(line) == 0, "an error names its line");
        std::printf("  %s\n", error.c_str());
    }
    Expect(!poligon::ParseMaterial("", material, error), "an empty file is none");
}

struct Pixel {
    int red;
    int green;
    int blue;
};

// The middle of what a camera 3 m before the thing sees.
Pixel Look(poligon::Renderer& renderer, poligon::Scene& scene, flecs::world& world, poligon::RenderTargetHandle target) {
    world.progress(1.0e-6f);
    scene.LoadMaterials();
    poligon::Camera camera;
    camera.position = {0.0, 0.0, 3.0};
    camera.target = {0.0, 0.0, 0.0};
    poligon::DirectionalLight light;
    light.direction = {0.0f, 0.0f, -1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    renderer.BeginFrame(camera, light, environment, target);
    scene.Draw(renderer);
    renderer.EndFrame();
    poligon::Image image;
    renderer.CaptureRenderTarget(target, image);
    const std::uint8_t* pixel = &image.pixels[(32u * 64u + 32u) * 4u];
    return {pixel[0], pixel[1], pixel[2]};
}

} // namespace

int main(int argc, char** argv) {
    TestText();
    if (argc < 4) {
        return test::ExitCode();
    }
    const std::string backend = argv[1];
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const fs::path folder = fs::path(argv[3]) / ("material_override_" + backend);
    fs::create_directories(folder);
    // Two builds of one shader, as the editor makes one after another.
    fs::copy_file(fs::path(argv[2]) / "override_a.pshader", folder / "paint.pshader", fs::copy_options::overwrite_existing);

    poligon::RendererConfig config;
    config.headless = true;
    config.backend = backend == "vulkan" ? poligon::GraphicsBackend::Vulkan : poligon::GraphicsBackend::Direct3D12;
    config.enable_validation = true;
    config.width = 64;
    config.height = 64;
    poligon::Renderer renderer(config);
    poligon::AssetLibrary assets;
    std::string error;
    Expect(assets.Open(folder.string().c_str(), error), "the folder opens");
    poligon::PostSettings post;
    post.auto_exposure = false;
    post.temporal_aa = false;
    post.bloom = false;
    renderer.SetPostSettings(post);
    const poligon::RenderTargetHandle target = renderer.CreateRenderTarget(64, 64);

    {
        flecs::world world;
        poligon::RegisterEngineTypes(world);
        poligon::SceneServices services;
        services.renderer = &renderer;
        services.assets = &assets;
        poligon::Scene scene(world, services);
        std::map<std::string, std::string> files;
        files["red"] = "poligon-material 1\ncolor 1 0 0 1\n";
        files["rough"] = "poligon-material 1\nroughness 1\n";
        files["glow"] = "poligon-material 1\nemissive 0 1 0 1\nemissive_strength 2\n";
        files["paint"] = "poligon-material 1\nshader paint\n";
        files["blue_paint"] = "poligon-material 1\nshader paint\nparameter tint 0 0 1\n";
        files["glass"] = "poligon-material 1\nshader paint\nblend Blend\n";
        files["clear"] = "poligon-material 1\ncolor 1 0 0 0.25\nblend Blend\n";
        files["wrong"] = "poligon-material 1\nshader nothing\ncolor 1 0 0 1\n";
        scene.SetMaterialSource([&files](const std::string& name, std::string& text) {
            text = files[name];
            return !text.empty();
        });
        Expect(scene.LoadEntitiesFromText("entity ball\n    ShapeRenderer.shape Sphere\n    ShapeRenderer.color 0 0 1 1\nend\n", error), "a sphere");
        const flecs::entity ball = scene.FindEntity("ball");
        const auto give = [&](const char* material) {
            scene.SetMemberFromText(ball, "MaterialOverride.material", material, error);
            return Look(renderer, scene, world, target);
        };
        Pixel pixel = Look(renderer, scene, world, target);
        Expect(pixel.blue > 100 && pixel.red < pixel.blue / 2, "without a material it has its own color");
        pixel = give("red");
        Expect(pixel.red > 100 && pixel.blue < pixel.red / 2, "a material gives it another");
        pixel = give("rough");
        Expect(pixel.blue > 100 && pixel.red < pixel.blue / 2, "one without a color leaves it");
        pixel = give("glow");
        Expect(pixel.green > 100, "one that gives off light");
        Expect(scene.SaveEntities() == "entity ball\n    ShapeRenderer.shape Sphere\n    ShapeRenderer.color 0 0 1 1\n    MaterialOverride.material glow\nend\n", "saved by its name");
        // A second one over the first.
        scene.SetMemberFromText(ball, "MaterialOverride.material_2", "red", error);
        pixel = Look(renderer, scene, world, target);
        Expect(pixel.red > 100 && pixel.green > 100, "two, one over the other");
        ball.remove<poligon::MaterialOverride>();
        scene.SetMemberFromText(ball, "ShapeRenderer.color", "1 1 1 1", error);

        // A shader of one's own: A shows its tint (green by default).
        pixel = give("paint");
        Expect(pixel.green > 100 && pixel.red < 60 && pixel.blue < 60, "a shader's default value");
        pixel = give("blue_paint");
        Expect(pixel.blue > 100 && pixel.green < 60, "a value the material sets");
        Expect(scene.GetMaterialErrors().empty(), "nothing is wrong so far");
        // Blended, by a shader that was not built for it: told, and drawn solid.
        pixel = give("glass");
        Expect(scene.GetMaterialErrors().count("glass") == 1 && scene.GetMaterialErrors().at("glass").find("MATERIAL_BLEND_OPTIONAL") != std::string::npos, "a shader that cannot blend is told");
        Expect(pixel.green > 100 && pixel.red < 60, "and its material drawn solid");
        pixel = give("clear");
        Expect(scene.GetMaterialErrors().count("clear") == 0 && pixel.red < 200, "the engine's own blends");
        give("wrong");
        Expect(scene.GetMaterialErrors().count("wrong") == 1, "a shader that is not there is told");
        give("nowhere");
        Expect(scene.GetMaterialErrors().count("nowhere") == 1, "and a material that is not");

        // Built anew, B: the tint is named otherwise and red; what was set by name falls away.
        pixel = give("blue_paint");
        fs::copy_file(fs::path(argv[2]) / "override_b.pshader", folder / "paint.pshader", fs::copy_options::overwrite_existing);
        Expect(assets.ReloadMaterialShader(renderer, "paint", error), "a shader in use is exchanged");
        scene.ForgetMaterials();
        pixel = give("paint");
        Expect(pixel.red > 100 && pixel.green < 60, "and everything is drawn by the new one");
        give("blue_paint");
        Expect(scene.GetMaterialErrors().count("blue_paint") == 1, "a parameter that is gone is told");
        // A changed file.
        files["red"] = "poligon-material 1\ncolor 0 1 0 1\n";
        scene.ForgetMaterials();
        pixel = give("red");
        Expect(pixel.green > 100 && pixel.red < pixel.green / 2, "a changed material is read again");
    }
    return test::ExitCode();
}
