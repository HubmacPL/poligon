// Example: a dark scene under a bright sky. The scene is lit by a weak, warm sun of the
// game's own and shown at a low fixed exposure; the sky, its clouds and their mirror image in
// a lake keep their own brightness (Environment::sky_brightness) and are lit by a sun of
// their own (Environment::sky_sun), so they stay blue and white. AgX keeps the water towards
// the sun from burning to flat white.
// Usage: example_sky_brightness OUTPUT.png
#include <cstdio>

#include "poligon/render/renderer.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_sky_brightness OUTPUT.png\n");
        return 2;
    }
    const glm::mat4 identity(1.0f);
    poligon::RendererConfig config;
    config.width = 640;
    config.height = 360;
    config.headless = true;
    config.post.tone_mapping = poligon::ToneMapping::AgX;
    config.post.exposure = 0.6f;  // a dark scene
    poligon::Renderer renderer(config);
    renderer.PrepareClouds();
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();

    poligon::Camera camera;
    camera.position = {0.0f, 3.0f, 0.0f};
    camera.target = {0.3f, 3.1f, -1.0f};
    camera.far_plane = 20000.0f;
    poligon::DirectionalLight sun;
    sun.color = {2.4f, 2.0f, 1.4f, 1.0f};  // the game's sun: weaker and warmer than the sky's
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_model = poligon::SkyModel::Atmosphere;
    environment.time_of_day = 9.0f;
    environment.sky_light = true;
    environment.clouds = true;
    environment.cloud_coverage = 0.4f;
    environment.wind_time = 300.0f;
    environment.sky_brightness = 1.2f;              // the sky's own brightness on screen
    environment.sky_sun = {3.6f, 3.6f, 3.6f, 1.0f}; // and its own sun, above the air

    poligon::Material ground;
    ground.color = {0.25f, 0.3f, 0.15f, 1.0f};
    ground.roughness = 1.0f;
    poligon::Material trunk;
    trunk.color = {0.3f, 0.22f, 0.15f, 1.0f};
    trunk.roughness = 1.0f;
    renderer.BeginFrame(camera, sun, environment);
    // A shore in front, a lake behind it, and a row of dark "trunks" on the shore.
    renderer.DrawMesh(plane, glm::dvec3(0.0), glm::translate(identity, {0.0f, 0.5f, 10.0f}) * glm::scale(identity, {400.0f, 1.0f, 40.0f}),
                      ground);
    renderer.DrawMesh(plane, glm::dvec3(0.0), glm::translate(identity, {0.0f, -3.0f, -500.0f}) * glm::scale(identity, {4000.0f, 1.0f, 1000.0f}),
                      ground);
    renderer.DrawWater(plane, glm::dvec3(0.0), glm::translate(identity, {0.0f, 0.0f, -500.0f}) * glm::scale(identity, {4000.0f, 1.0f, 1000.0f}),
                       poligon::WaterMaterial{});
    for (int i = -4; i <= 4; ++i) {
        renderer.DrawMesh(cube, glm::dvec3(0.0),
                          glm::translate(identity, {i * 6.0f, 5.0f, -12.0f}) * glm::scale(identity, {0.6f, 10.0f, 0.6f}), trunk);
    }
    renderer.EndFrame();
    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
