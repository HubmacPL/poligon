// Example: shadows focused ahead of the camera (Environment::shadow_focus_ahead). A row of tall
// trunks stands behind the camera and one ahead of it, with a low sun at the camera's back. At
// 0 the trunks behind lay long shadows over the ground in front; at 0.6, as older games did
// by moving their shadow map ahead, they are left out of the shadows, and only the trunk ahead
// casts one. The picture is the two side by side: 0 on the left, 0.6 on the right.
// Usage: example_shadow_focus OUTPUT.png
#include <cmath>
#include <cstdio>
#include <vector>

#include "poligon/core/image.h"
#include "poligon/render/renderer.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_shadow_focus OUTPUT.png\n");
        return 2;
    }
    const glm::mat4 identity(1.0f);
    poligon::RendererConfig config;
    config.width = 320;
    config.height = 240;
    config.headless = true;
    poligon::Renderer renderer(config);
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();

    poligon::Camera camera;
    camera.position = {0.0, 1.7, 0.0};
    camera.target = {0.0, 0.7, -10.0};  // north, a little down
    poligon::DirectionalLight sun;
    sun.direction = glm::normalize(glm::vec3(-0.15f, -0.5f, -0.85f));  // from behind the camera
    sun.color = {2.0f, 1.9f, 1.7f, 1.0f};
    sun.ambient = {0.25f, 0.28f, 0.35f, 1.0f};
    poligon::Material ground;
    ground.color = {0.35f, 0.45f, 0.2f, 1.0f};
    ground.roughness = 1.0f;
    poligon::Material bark;
    bark.color = {0.35f, 0.25f, 0.18f, 1.0f};
    bark.roughness = 1.0f;
    // Trunks 15 m tall in a row 15 m behind the camera, drawn as instances like plants.
    std::vector<glm::mat4> behind;
    for (int i = -3; i <= 3; ++i) {
        behind.push_back(glm::translate(identity, {i * 3.0f + 4.0f, 7.5f, 15.0f}) * glm::scale(identity, {0.6f, 15.0f, 0.6f}));
    }

    poligon::Image halves[2];
    const float focus[2] = {0.0f, 0.6f};
    for (int half = 0; half < 2; ++half) {
        poligon::Environment environment;
        environment.draw_sky = true;
        environment.shadow_focus_ahead = focus[half];
        renderer.BeginFrame(camera, sun, environment);
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(identity, {200.0f, 1.0f, 200.0f}), ground);
        renderer.DrawMesh(cube, glm::dvec3(0.0), glm::translate(identity, {3.0f, 3.0f, -14.0f}) * glm::scale(identity, {0.8f, 6.0f, 0.8f}),
                          bark);
        renderer.DrawMeshInstances(cube, bark, glm::dvec3(0.0), behind.data(), static_cast<int>(behind.size()));
        renderer.EndFrame();
        renderer.CaptureFrame(halves[half]);
    }
    // Left half of the first picture, right half of the second.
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
