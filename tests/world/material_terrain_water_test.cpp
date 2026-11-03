// Checks a game's material shaders on the terrain and water paths (docs/en/shaders.md): a ground
// shader tints the engine's terrain by a parameter, darkens it by a texture of its own laid over
// the height map and lifts it by Vertex (it then hides a box it covered before), on the terrain
// path with and without multisampling and on the mesh path of the same shader; a water shader's
// Water replaces the engine's light and its Surface's alpha lets the ground under it show.
// Usage: material_terrain_water_test d3d12|vulkan SHADER_FOLDER
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "poligon/world/terrain.h"
#include "test_support.h"

namespace {

constexpr int kSize = 128;
constexpr float kCameraHeight = 60.0f;

poligon::RendererConfig MakeConfig(poligon::GraphicsBackend backend, int msaa) {
    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.msaa_samples = msaa;
    config.post.tone_mapping = poligon::ToneMapping::None;
    return config;
}

// The pixel at which the top-down camera (over the world's origin) draws a point at height 0.
const std::uint8_t* PixelAt(const poligon::Image& image, float x, float z) {
    const float visible_half_extent = kCameraHeight * 0.57735027f;  // height * tan(30 degrees)
    const int px = static_cast<int>(kSize * 0.5f + x / visible_half_extent * kSize * 0.5f);
    const int py = static_cast<int>(kSize * 0.5f + z / visible_half_extent * kSize * 0.5f);
    return &image.pixels[static_cast<size_t>(py * image.width + px) * 4];
}

poligon::MaterialShaderHandle LoadShader(poligon::Renderer& renderer, const std::string& path) {
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(path.c_str(), package, error)) {
        std::printf("cannot load %s: %s\n", path.c_str(), error.c_str());
        std::exit(1);
    }
    const poligon::MaterialShaderHandle shader = renderer.CreateMaterialShader(package, error);
    if (shader.id == 0) {
        std::printf("cannot create %s: %s\n", path.c_str(), error.c_str());
        std::exit(1);
    }
    return shader;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: material_terrain_water_test d3d12|vulkan SHADER_FOLDER\n");
        return 2;
    }
    const std::string folder = argv[2];

    // Level land of 64 x 64 m at height 0, its middle at the world's origin.
    poligon::HeightMap map;
    map.width = 65;
    map.depth = 65;
    map.spacing = 1.0f;
    map.heights.assign(static_cast<size_t>(map.width * map.depth), 0.0f);

    poligon::Camera camera;
    camera.position = {0.0f, kCameraHeight, 0.0f};
    camera.target = {0.0f, 0.0f, 0.0f};
    camera.up = {0.0f, 0.0f, -1.0f};
    // Even light, sun off: level land without a texture is plain white.
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {1.0f, 1.0f, 1.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    const glm::mat4 identity(1.0f);

    for (const int msaa : {1, 4}) {
        poligon::Renderer renderer(MakeConfig(backend, msaa));
        const poligon::MaterialShaderHandle ground = LoadShader(renderer, folder + "/test_ground.pshader");
        const poligon::MaterialShaderHandle painted = LoadShader(renderer, folder + "/test_water.pshader");
        const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
        const poligon::MeshHandle cube = renderer.CreateCubeMesh();
        poligon::Material blue;
        blue.color = {0.0f, 0.0f, 1.0f, 1.0f};
        blue.roughness = 1.0f;
        poligon::Material white;
        white.roughness = 1.0f;

        // Marks over the height map: its west half black, its east half white.
        poligon::Image marks_image;
        marks_image.width = 64;
        marks_image.height = 1;
        marks_image.pixels.resize(64 * 4);
        for (int x = 0; x < 64; ++x) {
            const std::uint8_t value = x < 32 ? 0 : 255;
            marks_image.pixels[static_cast<size_t>(x) * 4 + 0] = value;
            marks_image.pixels[static_cast<size_t>(x) * 4 + 1] = value;
            marks_image.pixels[static_cast<size_t>(x) * 4 + 2] = value;
            marks_image.pixels[static_cast<size_t>(x) * 4 + 3] = 255;
        }
        const poligon::TextureHandle marks = renderer.CreateTexture(marks_image);

        poligon::TerrainConfig plain_config;
        plain_config.origin = {-32.0, 0.0, -32.0};
        poligon::TerrainConfig red_config = plain_config;
        red_config.material.shader_material.SetShader(ground);
        std::string error;
        Expect(red_config.material.shader_material.SetParameter("tint", glm::vec3(1.0f, 0.0f, 0.0f), &error), "the ground's tint is set");
        Expect(red_config.material.shader_material.SetParameter("map_points", 65.0f, &error), "the ground's map size is set");
        poligon::TerrainConfig marked_config = red_config;
        Expect(marked_config.material.shader_material.SetTexture("marks", marks, &error), "the ground's own texture is set");
        poligon::TerrainConfig lifted_config = red_config;
        Expect(lifted_config.material.shader_material.SetParameter("lift", 3.0f, &error), "the ground's lift is set");
        poligon::Terrain plain_terrain(renderer, map, plain_config);
        poligon::Terrain red_terrain(renderer, map, red_config);
        poligon::Terrain marked_terrain(renderer, map, marked_config);
        poligon::Terrain lifted_terrain(renderer, map, lifted_config);

        // A box 1.5 m high standing on the land, 8 m east of the middle.
        const glm::mat4 box = glm::translate(identity, {8.0f, 0.75f, 0.0f}) * glm::scale(identity, {2.0f, 1.5f, 2.0f});
        poligon::Image frame;
        const auto draw = [&](poligon::Terrain& terrain) {
            renderer.BeginFrame(camera, light, environment);
            terrain.Draw(camera);
            renderer.DrawMesh(cube, glm::dvec3(0.0), box, blue);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
        };

        draw(plain_terrain);
        const std::uint8_t* land = PixelAt(frame, -8.0f, -8.0f);
        Expect(land[0] == 255 && land[1] == 255 && land[2] == 255, "the engine's terrain is plain white");
        Expect(PixelAt(frame, 8.0f, 0.0f)[2] > 200 && PixelAt(frame, 8.0f, 0.0f)[0] < 30, "the box stands on the land");

        draw(red_terrain);
        land = PixelAt(frame, -8.0f, -8.0f);
        if (land[0] < 250 || land[1] > 5) {
            std::printf("  tinted land %d %d %d (msaa %d)\n", land[0], land[1], land[2], msaa);
        }
        Expect(land[0] >= 250 && land[1] <= 5 && land[2] <= 5, "the game's ground shader tints the terrain red");

        draw(marked_terrain);
        const std::uint8_t* west = PixelAt(frame, -16.0f, -8.0f);
        const std::uint8_t* east = PixelAt(frame, 16.0f, -8.0f);
        Expect(west[0] <= 5 && east[0] >= 250 && east[1] <= 5, "the ground's own texture lies over the height map");

        draw(lifted_terrain);
        const std::uint8_t* over_box = PixelAt(frame, 8.0f, 0.0f);
        Expect(over_box[0] >= 200 && over_box[2] < 60, "Vertex lifts the ground over the box");

        // The same shader on the mesh path: TerrainSurface is white there, the tint applies.
        poligon::Material on_mesh;
        on_mesh.SetShader(ground);
        on_mesh.SetParameter("tint", glm::vec3(0.0f, 1.0f, 0.0f));
        renderer.BeginFrame(camera, light, environment);
        plain_terrain.Draw(camera);
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::translate(identity, {0.0f, 1.0f, 0.0f}) * glm::scale(identity, {6.0f, 1.0f, 6.0f}), on_mesh);
        renderer.EndFrame();
        renderer.CaptureFrame(frame);
        const std::uint8_t* mesh_pixel = PixelAt(frame, 0.0f, 0.0f);
        Expect(mesh_pixel[1] >= 240 && mesh_pixel[0] <= 10, "the ground shader draws on the mesh path too");

        // Water 1 m deep over a white floor.
        poligon::WaterMaterial engine_water;
        engine_water.wave_strength = 0.0f;  // a still surface, so pixels can be predicted
        engine_water.refraction = 0.0f;
        poligon::WaterMaterial game_water = engine_water;
        game_water.shader_material.SetShader(painted);
        poligon::WaterMaterial painted_water = game_water;
        painted_water.shader_material.SetParameter("amount", 1.0f);
        poligon::WaterMaterial clear_water = painted_water;
        clear_water.shader_material.SetParameter("coverage", 0.0f);
        const auto draw_water = [&](const poligon::WaterMaterial& water) {
            renderer.BeginFrame(camera, light, environment);
            renderer.DrawMesh(plane, glm::dvec3(0.0), glm::translate(identity, {0.0f, -1.0f, 0.0f}) * glm::scale(identity, {100.0f, 1.0f, 100.0f}),
                              white);
            renderer.DrawWater(plane, glm::dvec3(0.0), glm::scale(identity, {100.0f, 1.0f, 100.0f}), water);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
        };
        draw_water(engine_water);
        const std::uint8_t engine_pixel[3] = {PixelAt(frame, -8.0f, -8.0f)[0], PixelAt(frame, -8.0f, -8.0f)[1], PixelAt(frame, -8.0f, -8.0f)[2]};
        Expect(engine_pixel[0] < 250, "the engine's water tints the floor under it");
        draw_water(game_water);
        const std::uint8_t* same = PixelAt(frame, -8.0f, -8.0f);
        Expect(std::abs(same[0] - engine_pixel[0]) <= 1 && std::abs(same[1] - engine_pixel[1]) <= 1 &&
                   std::abs(same[2] - engine_pixel[2]) <= 1,
               "a game's water calling DefaultWater looks as the engine's");
        draw_water(painted_water);
        const std::uint8_t* paint = PixelAt(frame, -8.0f, -8.0f);
        if (paint[2] < 250 || paint[0] > 5) {
            std::printf("  painted water %d %d %d (msaa %d)\n", paint[0], paint[1], paint[2], msaa);
        }
        Expect(paint[0] <= 5 && paint[1] <= 5 && paint[2] >= 250, "the game's Water replaces the engine's light");
        draw_water(clear_water);
        const std::uint8_t* floor = PixelAt(frame, -8.0f, -8.0f);
        Expect(floor[0] >= 250 && floor[1] >= 250 && floor[2] >= 250, "a surface of alpha 0 lets the floor show");

        renderer.DestroyTexture(marks);
    }
    return test::ExitCode();
}
