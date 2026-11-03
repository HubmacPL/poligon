// Uses each thing a game takes from the package: the renderer on the card, flecs, Jolt through the
// physics world, the headers of GLM and Dear ImGui, and the game's own shaders built at build time
// by the package's shader tool (a material shader and a render pass).
// Usage: example_game PICTURE.png SHADER_FOLDER
#include <cstdio>
#include <string>

#include "poligon/core/image.h"
#include "poligon/debug/debug_ui.h"
#include "poligon/ecs/ecs.h"
#include "poligon/physics/physics.h"
#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"

namespace {

struct Height {
    float meters = 0.0f;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::printf("usage: example_game PICTURE.png SHADER_FOLDER\n");
        return 2;
    }
#if defined(__SANITIZE_ADDRESS__)
    std::printf("sanitized: yes\n");
#else
    std::printf("sanitized: no\n");
#endif

    flecs::world world;
    poligon::RegisterEngineTypes(world);
    const flecs::entity box = world.entity();
    box.set<Height>({2.0f});

    poligon::PhysicsWorld physics;
    poligon::BodySettings settings;
    settings.dynamic = true;
    settings.position = {0.0, box.get<Height>().meters, 0.0};
    const poligon::BodyHandle body = physics.AddBox({0.5f, 0.5f, 0.5f}, settings);
    for (int i = 0; i < 30; ++i) {
        physics.Step(1.0f / 60.0f);
    }
    if (physics.GetPosition(body).y >= 2.0) {
        std::printf("FAIL: the box did not fall\n");
        return 1;
    }

    poligon::RendererConfig config;
    config.width = 256;
    config.height = 256;
    config.headless = true;
    poligon::Renderer renderer(config);
    const std::string shaders = argv[2];
    poligon::ShaderPackage tint_package;
    poligon::ShaderPackage frame_package;
    std::string error;
    if (!poligon::LoadShaderPackage((shaders + "/tint.pshader").c_str(), tint_package, error) ||
        !poligon::LoadShaderPackage((shaders + "/frame.pshader").c_str(), frame_package, error)) {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    const poligon::MaterialShaderHandle tint = renderer.CreateMaterialShader(tint_package, error);
    poligon::RenderPassDesc frame_desc;
    frame_desc.point = poligon::RenderPassPoint::AfterToneMapping;
    frame_desc.shader = &frame_package;
    frame_desc.outputs = {{"scene", poligon::RenderPassBlend::Alpha}};
    const poligon::RenderPassHandle frame = tint.id != 0 ? renderer.CreateRenderPass(frame_desc, error) : poligon::RenderPassHandle{};
    if (tint.id == 0 || frame.id == 0) {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    poligon::Material red;
    red.SetShader(tint);
    red.SetParameter("tint", glm::vec3(1.0f, 0.0f, 0.0f));
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    poligon::Camera camera;
    camera.position = {2.0, 2.0, 3.0};
    camera.target = {0.0, 0.0, 0.0};
    renderer.BeginFrame(camera, poligon::DirectionalLight{}, poligon::Environment{});
    renderer.DrawMesh(cube, poligon::Transform{}, red);
    renderer.DrawRenderPass(poligon::RenderPassCall(frame));
    renderer.EndFrame();
    poligon::Image picture;
    renderer.CaptureFrame(picture);
    const std::uint8_t* middle = &picture.pixels[static_cast<size_t>(128 * picture.width + 128) * 4];
    const std::uint8_t* corner = &picture.pixels[static_cast<size_t>(4 * picture.width + 4) * 4];
    if (!(middle[0] > 2 * middle[1] + 20 && middle[0] > 2 * middle[2] + 20) || corner[0] + corner[1] + corner[2] != 0) {
        std::printf("FAIL: the game's shaders did not draw (middle %d %d %d, corner %d %d %d)\n", middle[0], middle[1], middle[2],
                    corner[0], corner[1], corner[2]);
        return 1;
    }
    if (!poligon::SaveImageToPng(argv[1], picture)) {
        std::printf("FAIL: cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("example_game: ImGui %s, picture %d x %d, a material shader and a render pass drawn\n", ImGui::GetVersion(),
                picture.width, picture.height);
    return 0;
}
