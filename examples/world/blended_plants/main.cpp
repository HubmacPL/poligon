// Example: a plant with a see-through part. Each "hut" is a solid block and a blue pane in
// front of it. Vegetation draws all the blocks in one instanced call and the panes one by one,
// sorted with everything blended, only for the huts in view and in range; the far level has
// no pane. Without a command line count it writes one picture; with one it also prints what
// a frame costs, to measure blended parts.
// Usage: example_blended_plants OUTPUT.png [HUTS FRAMES WIDTH HEIGHT]
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "poligon/render/renderer.h"
#include "poligon/world/vegetation.h"

int main(int argc, char** argv) {
    if (argc != 2 && argc != 6) {
        std::fprintf(stderr, "usage: example_blended_plants OUTPUT.png [HUTS FRAMES WIDTH HEIGHT]\n");
        return 2;
    }
    const int huts = argc == 6 ? std::atoi(argv[2]) : 12;
    const int frames = argc == 6 ? std::atoi(argv[3]) : 1;

    poligon::RendererConfig config;
    config.width = argc == 6 ? std::atoi(argv[4]) : 640;
    config.height = argc == 6 ? std::atoi(argv[5]) : 360;
    config.headless = true;
    poligon::Renderer renderer(config);
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();

    // The solid part is instanced as any plant's. A part with BlendMode::Blend is not: it is
    // left out of shadows and drawn hut by hut.
    poligon::VegetationPart block;
    block.mesh = cube;
    block.material.color = {0.6f, 0.45f, 0.3f, 1.0f};
    block.local = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f));
    poligon::VegetationPart pane;
    pane.mesh = plane;
    pane.material.color = {0.3f, 0.5f, 1.0f, 0.4f};
    pane.material.roughness = 0.1f;
    pane.material.blend = poligon::BlendMode::Blend;
    pane.material.double_sided = true;
    pane.local = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.6f, 0.8f)) *
                 glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(1.2f));

    poligon::VegetationSpecies species;
    poligon::VegetationLevel near_level;
    near_level.parts = {block, pane};
    near_level.max_distance = 300.0f;
    poligon::VegetationLevel far_level;
    far_level.parts = {block};  // far away the pane is gone, faded out by its alpha
    far_level.max_distance = 600.0f;
    species.levels = {near_level, far_level};
    species.shadow_distance = 100.0f;

    poligon::Vegetation vegetation;
    const int hut = vegetation.AddSpecies(species);
    // A block of rows facing the camera, as many as fit the count.
    const int columns = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(huts))));
    for (int i = 0; i < huts; ++i) {
        const double x = (i % columns - (columns - 1) * 0.5) * 2.5;
        const double z = -static_cast<double>(i / columns) * 2.5;
        vegetation.AddInstance(hut, poligon::Transform({x, 0.0, z}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)));
    }

    poligon::Camera camera;
    camera.position = {0.0, 2.0 + columns * 0.6, 2.0 + columns * 1.2};
    camera.target = {0.0, 0.0, -columns * 1.0};
    poligon::DirectionalLight sun;
    sun.color = {2.6f, 2.45f, 2.2f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_light = true;

    const auto start = std::chrono::steady_clock::now();
    float processor_milliseconds = 0.0f;
    for (int frame = 0; frame < frames; ++frame) {
        renderer.BeginFrame(camera, sun, environment);
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(glm::mat4(1.0f), {400.0f, 1.0f, 400.0f}), poligon::Color{0.4f, 0.5f, 0.3f, 1.0f});
        vegetation.Draw(renderer, camera);
        renderer.EndFrame();
        processor_milliseconds += renderer.GetFrameStats().cpu_milliseconds;
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const poligon::VegetationStats& stats = vegetation.GetStats();
    std::printf("%d huts, %d panes drawn one by one, %d batches\n", huts, stats.blended_parts, stats.batches);
    if (argc == 6) {
        std::printf("%d frames: %.2f ms per frame, processor %.2f ms\n", frames, seconds * 1000.0 / frames,
                    static_cast<double>(processor_milliseconds) / frames);
    }
    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
