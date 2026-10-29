// Example: a sea at the horizon, as a game wants it: a blue band of sky over the horizon
// (less Rayleigh scattering and fewer aerosols in the atmosphere model: Environment::
// rayleigh_scale, aerosol_density), clouds a little brighter than the sky around them
// (Environment::cloud_brightness), and far water darker than that sky (WaterMaterial::
// far_waves_as_roughness: waves too small to see become roughness; a deep blue far_color;
// a little less reflection). All are off or neutral by default.
// Usage: example_sea_horizon OUTPUT.png
#include <cstdio>

#include "poligon/render/renderer.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_sea_horizon OUTPUT.png\n");
        return 2;
    }
    const glm::mat4 identity(1.0f);
    poligon::RendererConfig config;
    config.width = 640;
    config.height = 360;
    config.headless = true;
    config.post.tone_mapping = poligon::ToneMapping::AgX;
    poligon::Renderer renderer(config);
    renderer.PrepareClouds();
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();

    poligon::Camera camera;
    camera.position = {0.0f, 4.0f, 0.0f};
    camera.target = {0.0f, 4.0f, -1.0f};
    camera.far_plane = 30000.0f;
    poligon::DirectionalLight sun;
    sun.color = {3.6f, 3.6f, 3.6f, 1.0f};  // above the air
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_model = poligon::SkyModel::Atmosphere;
    environment.time_of_day = 15.0f;
    environment.sky_light = true;
    environment.clouds = true;
    environment.cloud_coverage = 0.35f;
    environment.wind_time = 300.0f;
    environment.sky_brightness = 1.0f;
    environment.rayleigh_scale = 0.5f;   // the long path along the horizon turns less white
    environment.aerosol_density = 0.3f;  // clean air over the sea
    environment.cloud_brightness = 1.2f;
    poligon::WaterMaterial sea;
    sea.wave_size = 6.0f;
    sea.wave_strength = 0.4f;
    sea.far_waves_as_roughness = true;
    sea.reflection = 0.85f;
    sea.far_color = {0.01f, 0.03f, 0.08f, 1.0f};
    sea.far_distance = 300.0f;

    // A few frames: the clouds and the sky light map build up over frames.
    for (int frame = 0; frame < 8; ++frame) {
        renderer.BeginFrame(camera, sun, environment);
        renderer.DrawWater(plane, glm::dvec3(0.0), glm::scale(identity, {40000.0f, 1.0f, 40000.0f}), sea);
        renderer.EndFrame();
    }
    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
