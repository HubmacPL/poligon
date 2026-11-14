// Example: a game's own final grade of the picture (docs/en/shaders.md, Level 3). grade.pass.hlsl,
// built at build time into example_grade.pshader, runs at RenderPassPoint::BeforeToneMapping over
// a sunny scene with automatic exposure: blur towards the edges, local contrast against the
// engine's "bloom" image, saturation by the brightness "exposure" will show, a tint. The engine
// makes the bloom image for the pass (bloom_strength 0: none of it is added), then applies the
// exposure and the tone curve. The left half is the picture without the pass, the right with it.
// Usage: example_final_pass OUTPUT.png PACKAGE.pshader
#include <cstdio>
#include <string>

#include "poligon/core/image.h"
#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: example_final_pass OUTPUT.png PACKAGE.pshader\n");
        return 2;
    }
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const glm::mat4 identity(1.0f);
    poligon::RendererConfig config;
    config.width = 480;
    config.height = 270;
    config.headless = true;
    config.post.auto_exposure = true;
    config.post.bloom = true;
    config.post.bloom_strength = 0.0f;  // made for the pass, not added
    poligon::Renderer renderer(config);
    poligon::RenderPassDesc desc;
    desc.point = poligon::RenderPassPoint::BeforeToneMapping;
    desc.shader = &package;
    desc.outputs = {{"scene", poligon::RenderPassBlend::Replace}};
    const poligon::RenderPassHandle grade = renderer.CreateRenderPass(desc, error);
    if (grade.id == 0) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();

    poligon::Camera camera;
    camera.position = {0.0, 1.7, 6.0};
    camera.target = {0.0, 1.2, 0.0};
    camera.far_plane = 20000.0f;
    poligon::DirectionalLight sun;
    sun.color = {3.0f, 3.0f, 3.0f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_model = poligon::SkyModel::Atmosphere;
    environment.time_of_day = 15.0f;
    environment.sky_light = true;
    poligon::Material ground;
    ground.color = {0.3f, 0.4f, 0.15f, 1.0f};
    ground.roughness = 1.0f;
    poligon::Material bark;
    bark.color = {0.35f, 0.25f, 0.18f, 1.0f};
    bark.roughness = 1.0f;
    poligon::Material flower;
    flower.color = {0.8f, 0.25f, 0.2f, 1.0f};

    poligon::Image halves[2];
    for (int half = 0; half < 2; ++half) {
        for (int frame = 0; frame < 12; ++frame) {  // the exposure settles
            renderer.BeginFrame(camera, sun, environment);
            renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(identity, {200.0f, 1.0f, 200.0f}), ground);
            for (int i = -3; i <= 3; ++i) {
                renderer.DrawMesh(cube, glm::dvec3(0.0),
                                  glm::translate(identity, {i * 2.5f, 3.0f, -4.0f - (i & 1) * 3.0f}) * glm::scale(identity, {0.4f, 6.0f, 0.4f}), bark);
            }
            renderer.DrawMesh(cube, glm::dvec3(0.0), glm::translate(identity, {0.8f, 0.4f, 1.0f}) * glm::scale(identity, glm::vec3(0.8f)), flower);
            if (half == 1) {
                renderer.DrawRenderPass(poligon::RenderPassCall(grade));
            }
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
