// Example: a game's shaders on the terrain and the water (docs/en/shaders.md, Terrain path, Water
// path). wet_ground.material.hlsl and muddy_water.material.hlsl, built at build time by
// poligon_add_material_shader, are loaded and set on the terrain's and the water's materials: a
// pond in a bowl of land, the ground dark and glossy where it is wet near the water, the water
// muddy with foam at the shore. Their parameters are set by name.
// Usage: example_ground_shader OUTPUT.png SHADER_FOLDER
#include <cmath>
#include <cstdio>
#include <string>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "poligon/world/terrain.h"

namespace {

poligon::MaterialShaderHandle LoadShader(poligon::Renderer& renderer, const std::string& path) {
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(path.c_str(), package, error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", path.c_str(), error.c_str());
        return poligon::MaterialShaderHandle{};
    }
    const poligon::MaterialShaderHandle shader = renderer.CreateMaterialShader(package, error);
    if (shader.id == 0) {
        std::fprintf(stderr, "cannot create %s: %s\n", path.c_str(), error.c_str());
    }
    return shader;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: example_ground_shader OUTPUT.png SHADER_FOLDER\n");
        return 2;
    }
    const std::string folder = argv[2];
    poligon::RendererConfig config;
    config.width = 640;
    config.height = 360;
    config.headless = true;
    config.post.exposure = 0.6f;
    poligon::Renderer renderer(config);
    const poligon::MaterialShaderHandle wet_ground = LoadShader(renderer, folder + "/example_wet_ground.pshader");
    const poligon::MaterialShaderHandle muddy_water = LoadShader(renderer, folder + "/example_muddy_water.pshader");
    if (wet_ground.id == 0 || muddy_water.id == 0) {
        return 1;
    }

    // A bowl of land 80 x 80 m: 1.5 m under the water in the middle, its shore 14 m out.
    poligon::HeightMap map;
    map.width = 81;
    map.depth = 81;
    map.spacing = 1.0f;
    for (int iz = 0; iz < map.depth; ++iz) {
        for (int ix = 0; ix < map.width; ++ix) {
            const float x = static_cast<float>(ix) - 40.0f;
            const float z = static_cast<float>(iz) - 40.0f;
            const float r = std::sqrt(x * x + z * z) / 20.0f;
            map.heights.push_back(std::fmin(-1.5f + 3.0f * r * r, 3.0f));
        }
    }
    poligon::TerrainConfig terrain_config;
    terrain_config.origin = {-40.0, 0.0, -40.0};
    poligon::TerrainMaterial& ground = terrain_config.material;
    ground.steep_color = {0.3f, 0.24f, 0.15f, 1.0f};
    ground.steep_start_degrees = 12.0f;
    ground.steep_end_degrees = 25.0f;
    ground.shader_material.SetShader(wet_ground);
    ground.shader_material.color = {0.24f, 0.28f, 0.13f, 1.0f};  // the plain ground's color (SurfaceInput::color)
    ground.shader_material.SetParameter("water_level", 0.0f);
    ground.shader_material.SetParameter("wet_band", 0.5f);
    poligon::Terrain terrain(renderer, map, terrain_config);

    poligon::WaterMaterial water;
    water.absorption = {1.2f, 1.4f, 1.8f};  // murky: the bottom fades within a meter
    water.scattering = 2.0f;
    water.shader_material.SetShader(muddy_water);
    water.shader_material.SetParameter("foam_depth", 0.2f);

    poligon::Camera camera;
    camera.position = {0.0f, 7.0f, 24.0f};
    camera.target = {0.0f, 0.0f, 0.0f};
    poligon::DirectionalLight sun;
    sun.direction = {-0.4f, -0.5f, -0.75f};
    sun.color = {2.6f, 2.45f, 2.2f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_light = true;
    environment.wind_strength = 0.6f;
    environment.wind_time = 3.0f;

    const glm::mat4 identity(1.0f);
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    renderer.BeginFrame(camera, sun, environment);
    terrain.Draw(camera);
    renderer.DrawWater(plane, glm::dvec3(0.0), glm::scale(identity, {40.0f, 1.0f, 40.0f}), water);
    renderer.EndFrame();

    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
