// Example: a first-person weapon as a view model (Renderer::BeginViewModel). The player stands
// with a tree trunk 0.35 m in front of the eyes; the "rifle" (a stock, a barrel and a scope made
// of boxes) reaches 0.8 m forward. Drawn as a view model it stays whole in front of the trunk,
// lit by the same sun, and keeps its place on screen when the camera's angle narrows to a scope's
// 20 degrees. The picture is taken at 20; the steel parts cover the same pixels as at 65.
// Usage: example_view_model OUTPUT.png
#include <cstdio>

#include "poligon/core/image.h"
#include "poligon/render/renderer.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_view_model OUTPUT.png\n");
        return 2;
    }
    const glm::mat4 identity(1.0f);
    poligon::RendererConfig config;
    config.width = 480;
    config.height = 270;
    config.headless = true;
    poligon::Renderer renderer(config);
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    poligon::Material bark;
    bark.color = {0.35f, 0.25f, 0.18f, 1.0f};
    bark.roughness = 1.0f;
    poligon::Material ground;
    ground.color = {0.3f, 0.4f, 0.15f, 1.0f};
    ground.roughness = 1.0f;
    poligon::Material wood;
    wood.color = {0.45f, 0.28f, 0.12f, 1.0f};
    wood.roughness = 0.6f;
    poligon::Material steel;
    steel.color = {0.2f, 0.2f, 0.22f, 1.0f};
    steel.metallic = 1.0f;
    steel.roughness = 0.35f;
    poligon::DirectionalLight sun;
    sun.direction = glm::normalize(glm::vec3(-0.5f, -0.7f, -0.4f));
    sun.color = {2.2f, 2.1f, 1.9f, 1.0f};
    sun.ambient = {0.35f, 0.38f, 0.45f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    poligon::ViewModel view_model;
    view_model.vertical_fov_degrees = 60.0f;

    poligon::Image halves[2];
    const float fov[2] = {65.0f, 20.0f};
    for (int half = 0; half < 2; ++half) {
        poligon::Camera camera;
        camera.position = {0.0, 1.6, 0.0};
        camera.target = {0.0, 1.6, -1.0};
        camera.vertical_fov_degrees = fov[half];
        renderer.BeginFrame(camera, sun, environment);
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(identity, {100.0f, 1.0f, 100.0f}), ground);
        renderer.DrawMesh(cube, glm::dvec3(0.0), glm::translate(identity, {0.12f, 3.0f, -0.6f}) * glm::scale(identity, {0.5f, 6.0f, 0.5f}), bark);
        // The rifle in the camera's frame (the camera looks along -z from 1.6 m): placed in the
        // world like anything else, drawn as a view model.
        const glm::mat4 held = glm::translate(identity, {0.02f, 1.47f, 0.0f});
        renderer.BeginViewModel(view_model);
        renderer.DrawMesh(cube, glm::dvec3(0.0), held * glm::translate(identity, {0.0f, 0.0f, -0.25f}) * glm::scale(identity, {0.05f, 0.08f, 0.4f}), wood);
        renderer.DrawMesh(cube, glm::dvec3(0.0), held * glm::translate(identity, {0.0f, 0.04f, -0.6f}) * glm::scale(identity, {0.025f, 0.025f, 0.45f}), steel);
        renderer.DrawMesh(cube, glm::dvec3(0.0), held * glm::translate(identity, {0.0f, 0.1f, -0.35f}) * glm::scale(identity, {0.04f, 0.04f, 0.3f}), steel);
        renderer.EndViewModel();
        renderer.EndFrame();
        renderer.CaptureFrame(halves[half]);
    }
    // The picture is the one at the scope's angle; the weapon's pixels are where they were at 65.
    const poligon::Image& picture = halves[1];
    int moved = 0;
    for (size_t i = 0; i < picture.pixels.size(); i += 4) {
        const bool weapon_wide = halves[0].pixels[i] < 40 && halves[0].pixels[i + 1] < 40;
        const bool weapon_scope = halves[1].pixels[i] < 40 && halves[1].pixels[i + 1] < 40;
        moved += weapon_wide != weapon_scope ? 1 : 0;
    }
    std::printf("dark weapon pixels that differ between 65 and 20 degrees: %d\n", moved);
    if (!poligon::SaveImageToPng(argv[1], picture)) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
