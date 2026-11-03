// Example: a game's render pass (docs/en/shaders.md, Level 3). pulse.pass.hlsl, built at build
// time by poligon_add_render_pass_shader into example_pulse.pshader, is made into a pass at
// RenderPassPoint::AfterWater: it reads the scene's depth and adds a ring of light that runs
// across a field of blocks from a point, smoothed by TAA with the rest of the scene. Its
// parameters are set by name on each call.
// Usage: example_custom_pass OUTPUT.png PACKAGE.pshader
#include <cstdio>
#include <string>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: example_custom_pass OUTPUT.png PACKAGE.pshader\n");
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
    config.post.temporal_aa = true;
    config.post.exposure = 0.6f;
    poligon::Renderer renderer(config);

    poligon::RenderPassDesc desc;
    desc.point = poligon::RenderPassPoint::AfterWater;
    desc.shader = &package;
    desc.outputs = {{"scene", poligon::RenderPassBlend::Add}};  // its light is added to the scene's
    const poligon::RenderPassHandle pulse = renderer.CreateRenderPass(desc, error);
    if (pulse.id == 0) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::printf("render pass '%s': %d pipeline made in %.1f ms\n", package.name.c_str(), renderer.GetRenderPassInfo(pulse).pipeline_count,
                renderer.GetRenderPassInfo(pulse).create_milliseconds);

    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    poligon::Camera camera;
    camera.position = {0.0, 14.0, 26.0};
    camera.target = {0.0, 0.0, -4.0};
    poligon::DirectionalLight sun;
    sun.direction = {-0.4f, -1.0f, -0.5f};
    sun.color = {1.2f, 1.1f, 1.0f, 1.0f};
    sun.ambient = {0.25f, 0.27f, 0.32f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_light = true;
    poligon::Material ground;
    ground.color = {0.3f, 0.3f, 0.32f, 1.0f};
    poligon::Material block;
    block.color = {0.7f, 0.66f, 0.6f, 1.0f};

    const glm::dvec3 start(0.0, 0.0, -2.0);  // where the pulse starts, in the world
    for (int frame = 0; frame < 12; ++frame) {
        renderer.BeginFrame(camera, sun, environment);
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(glm::mat4(1.0f), {80.0f, 1.0f, 80.0f}), ground);
        for (int x = -4; x <= 4; ++x) {
            for (int z = -4; z <= 2; ++z) {
                const float height = 0.5f + static_cast<float>((x * 7 + z * 13 + 40) % 5) * 0.4f;
                renderer.DrawMesh(cube, glm::dvec3(x * 3.0, height * 0.5, z * 3.0), glm::scale(glm::mat4(1.0f), {1.2f, height, 1.2f}), block);
            }
        }
        // The pass's parameters by name; its center relative to the camera, as it draws.
        poligon::RenderPassCall call(pulse);
        call.SetParameter("center", glm::vec3(start - camera.position));
        call.SetParameter("radius", 6.0f + static_cast<float>(frame) * 0.5f);
        renderer.DrawRenderPass(call);
        renderer.EndFrame();
    }
    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("frame saved to %s\n", argv[1]);
    return 0;
}
