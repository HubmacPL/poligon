// Uses each thing a game takes from the package: the renderer on the card, flecs, Jolt through the
// physics world, the headers of GLM and Dear ImGui.
// Usage: example_game PICTURE.png
#include <cstdio>

#include "poligon/core/image.h"
#include "poligon/debug/debug_ui.h"
#include "poligon/ecs/ecs.h"
#include "poligon/physics/physics.h"
#include "poligon/render/renderer.h"

namespace {

struct Height {
    float meters = 0.0f;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::printf("usage: example_game PICTURE.png\n");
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
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    poligon::Camera camera;
    camera.position = {2.0, 2.0, 3.0};
    camera.target = {0.0, 0.0, 0.0};
    renderer.BeginFrame(camera, poligon::DirectionalLight{}, poligon::Environment{});
    renderer.DrawMesh(cube, poligon::Transform{}, poligon::Material{});
    renderer.EndFrame();
    poligon::Image picture;
    renderer.CaptureFrame(picture);
    if (!poligon::SaveImageToPng(argv[1], picture)) {
        std::printf("FAIL: cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("example_game: ImGui %s, picture %d x %d\n", ImGui::GetVersion(), picture.width, picture.height);
    return 0;
}
