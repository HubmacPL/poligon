// Example: a game's material shader (docs/en/shaders.md). leaves.material.hlsl, built at build
// time by poligon_add_material_shader into example_leaves.pshader, is loaded, made into
// pipelines, and draws two crowns of leaf cards against a low sun: on the left the engine's
// standard leaves, on the right the game's, whose thin parts glow where the sun shines through.
// Its parameters and textures are set by name; the thickness texture is the normal map's alpha
// (made here in code; the asset list makes it with "material_texture thickness from normal
// channels a").
// Usage: example_material_shader OUTPUT.png PACKAGE.pshader
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"

namespace {

// A leaf: green inside an ellipse, transparent outside.
poligon::Image MakeLeafColor(int size) {
    poligon::Image image = poligon::MakeSolidImage(size, size, 70, 120, 40);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            image.pixels[static_cast<size_t>(y * size + x) * 4 + 3] = u * u * 2.2f + v * v < 0.9f ? 255 : 0;
        }
    }
    return image;
}

// One channel: thick along the leaf's middle (its vein), thin towards the edges.
poligon::Image MakeThickness(int size) {
    poligon::Image image = poligon::MakeSolidImage(size, size, 0, 0, 0);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float u = std::fabs((static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f);
            const std::uint8_t thick = static_cast<std::uint8_t>(255.0f * (u < 0.08f ? 1.0f : 0.15f + 0.3f * u));
            std::uint8_t* pixel = &image.pixels[static_cast<size_t>(y * size + x) * 4];
            pixel[0] = pixel[1] = pixel[2] = thick;
        }
    }
    return image;
}

// Crossed leaf cards around a crown's middle, each its own instance.
std::vector<glm::mat4> MakeCrown(glm::vec3 middle, int count) {
    std::vector<glm::mat4> cards;
    std::uint32_t seed = 7u;
    const auto random = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    for (int i = 0; i < count; ++i) {
        const glm::vec3 direction = glm::normalize(glm::vec3(random() - 0.5f, random() - 0.4f, random() - 0.5f));
        const glm::vec3 place = middle + direction * (0.6f + 0.6f * random());
        glm::mat4 card = glm::translate(glm::mat4(1.0f), place);
        card = glm::rotate(card, random() * 6.283f, glm::vec3(0.0f, 1.0f, 0.0f));
        card = glm::rotate(card, (random() - 0.5f) * 2.4f, glm::vec3(1.0f, 0.0f, 0.0f));
        card = glm::rotate(card, glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));  // stand the plane up
        cards.push_back(glm::scale(card, glm::vec3(0.35f)));
    }
    return cards;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: example_material_shader OUTPUT.png PACKAGE.pshader\n");
        return 2;
    }
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    poligon::RendererConfig config;
    config.width = 960;
    config.height = 540;
    config.headless = true;
    poligon::Renderer renderer(config);
    const poligon::MaterialShaderHandle leaves = renderer.CreateMaterialShader(package, error);
    if (leaves.id == 0) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const poligon::Renderer::MaterialShaderInfo info = renderer.GetMaterialShaderInfo(leaves);
    std::printf("material shader '%s': %zu parameters, %zu textures, %d pipelines made in %.1f ms\n", package.name.c_str(),
                package.parameters.parameters.size(), package.textures.size(), info.pipeline_count, info.create_milliseconds);

    poligon::TextureOptions data;
    data.is_color = false;
    poligon::TextureOptions cut_out;
    cut_out.coverage_cutoff = 0.5f;
    const poligon::TextureHandle color = renderer.CreateTexture(MakeLeafColor(64), cut_out);
    const poligon::TextureHandle flat_normal = renderer.CreateTexture(poligon::MakeSolidImage(4, 4, 128, 128, 255), data);
    const poligon::TextureHandle thickness = renderer.CreateTexture(MakeThickness(64), data);
    const poligon::TextureHandle no_occlusion = renderer.CreateTexture(poligon::MakeSolidImage(4, 4, 255, 255, 255), data);

    // The engine's standard leaves, and the game's: the same textures, set by name.
    poligon::Material standard;
    standard.texture = color;
    standard.alpha_cutoff = 0.5f;
    standard.double_sided = true;
    standard.roughness = 0.7f;
    standard.wind_flutter = 1.0f;
    poligon::Material game = standard;
    game.SetShader(leaves);
    game.SetTexture("base_color", color);
    game.SetTexture("normal", flat_normal);
    game.SetTexture("thickness", thickness);
    game.SetTexture("crown_occlusion", no_occlusion);
    game.SetParameter("translucency_color", glm::vec3(1.8f, 1.9f, 1.2f));
    std::string message;
    if (!game.SetParameter("sway", 0.03f, &message)) {
        std::fprintf(stderr, "%s\n", message.c_str());
        return 1;
    }

    const poligon::MeshHandle card = renderer.CreatePlaneMesh();
    const poligon::MeshHandle ground = renderer.CreatePlaneMesh();
    const std::vector<glm::mat4> left = MakeCrown({-1.6f, 2.0f, 0.0f}, 260);
    const std::vector<glm::mat4> right = MakeCrown({1.6f, 2.0f, 0.0f}, 260);

    // A low sun behind the crowns, towards the camera.
    poligon::DirectionalLight sun;
    sun.direction = glm::normalize(glm::vec3(0.1f, -0.35f, 1.0f));
    sun.color = {3.0f, 2.9f, 2.6f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_light = true;
    environment.wind_strength = 0.5f;
    poligon::Camera camera;
    camera.position = {0.0, 1.6, 6.0};
    camera.target = {0.0, 2.0, 0.0};
    poligon::Material soil;
    soil.color = {0.35f, 0.28f, 0.2f, 1.0f};
    soil.roughness = 1.0f;

    for (int frame = 0; frame < 4; ++frame) {
        environment.wind_time = static_cast<float>(frame) * 0.25f;
        renderer.BeginFrame(camera, sun, environment);
        renderer.DrawMesh(ground, glm::dvec3(0.0), glm::scale(glm::mat4(1.0f), {40.0f, 1.0f, 40.0f}), soil);
        renderer.DrawMeshInstances(card, standard, glm::dvec3(0.0), left.data(), static_cast<int>(left.size()));
        renderer.DrawMeshInstances(card, game, glm::dvec3(0.0), right.data(), static_cast<int>(right.size()));
        renderer.EndFrame();
    }
    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("frame saved to %s\n", argv[1]);
    return 0;
}
