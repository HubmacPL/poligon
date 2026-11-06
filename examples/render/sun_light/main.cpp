// Example: the sun's light as older games gave it, under the atmosphere model's sky. The sun's
// highlights take a color of their own (DirectionalLight::specular_color: brighter and warmer
// than its light on matte surfaces), and a game's material shader (hemisphere.material.hlsl,
// built at build time into example_hemisphere.pshader) lights the ground and a ball with
// ambient light from two given colors (HemisphereAmbient), changed between frames as a game
// would blend them from the zone the player stands in. A glossy ball shows the highlight.
// Usage: example_sun_light OUTPUT.png PACKAGE.pshader
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"

namespace {

// A ball of radius 1 around the origin.
poligon::MeshHandle CreateBall(poligon::Renderer& renderer) {
    constexpr int kAround = 48;
    constexpr int kUp = 24;
    std::vector<poligon::MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    for (int j = 0; j <= kUp; ++j) {
        const float polar = glm::pi<float>() * static_cast<float>(j) / kUp;
        for (int i = 0; i <= kAround; ++i) {
            const float azimuth = glm::two_pi<float>() * static_cast<float>(i) / kAround;
            poligon::MeshVertex vertex{};
            vertex.normal = glm::vec3(std::sin(polar) * std::cos(azimuth), std::cos(polar), -std::sin(polar) * std::sin(azimuth));
            vertex.position = vertex.normal;
            vertex.uv = {static_cast<float>(i) / kAround, static_cast<float>(j) / kUp};
            vertex.uv1 = vertex.uv;
            vertices.push_back(vertex);
        }
    }
    for (int j = 0; j < kUp; ++j) {
        for (int i = 0; i < kAround; ++i) {
            const std::uint32_t a = static_cast<std::uint32_t>(j * (kAround + 1) + i);
            const std::uint32_t b = a + kAround + 1;
            indices.insert(indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    }
    return renderer.CreateMesh(vertices.data(), static_cast<int>(vertices.size()), indices.data(), static_cast<int>(indices.size()));
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: example_sun_light OUTPUT.png PACKAGE.pshader\n");
        return 2;
    }
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const glm::mat4 identity(1.0f);
    poligon::RendererConfig config;
    config.width = 480;
    config.height = 270;
    config.headless = true;
    poligon::Renderer renderer(config);
    const poligon::MaterialShaderHandle hemisphere = renderer.CreateMaterialShader(package, error);
    if (hemisphere.id == 0) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle ball = CreateBall(renderer);

    poligon::Camera camera;
    camera.position = {0.0, 1.6, 4.0};
    camera.target = {0.0, 1.0, 0.0};
    camera.far_plane = 20000.0f;
    poligon::DirectionalLight sun;
    sun.color = {2.6f, 2.6f, 2.5f, 1.0f};               // the sun on matte surfaces, above the air
    sun.use_specular_color = true;
    sun.specular_color = {3.7f, 3.6f, 3.2f, 1.0f};      // its highlights: brighter and warmer
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_model = poligon::SkyModel::Atmosphere;
    environment.time_of_day = 16.0f;  // the sun in the south-west, behind the camera on its left
    environment.sky_light = true;

    poligon::Material ground;
    ground.color = {0.35f, 0.42f, 0.2f, 1.0f};
    ground.roughness = 1.0f;
    ground.SetShader(hemisphere);
    poligon::Material matte = ground;
    matte.color = {0.6f, 0.6f, 0.6f, 1.0f};
    poligon::Material glossy;
    glossy.color = {0.08f, 0.1f, 0.2f, 1.0f};
    glossy.roughness = 0.25f;

    // The game blends the hemisphere's colors over the frames, here from a morning's to a noon's.
    const int frames = 16;
    for (int frame = 0; frame < frames; ++frame) {
        const float t = static_cast<float>(frame) / (frames - 1);
        renderer.SetMaterialShaderParameter(hemisphere, "sky_color", glm::mix(glm::vec3(0.16f, 0.2f, 0.3f), glm::vec3(0.22f, 0.3f, 0.32f), t));
        renderer.SetMaterialShaderParameter(hemisphere, "ground_color",
                                            glm::mix(glm::vec3(0.2f, 0.18f, 0.12f), glm::vec3(0.37f, 0.36f, 0.19f), t));
        renderer.BeginFrame(camera, sun, environment);
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(identity, {200.0f, 1.0f, 200.0f}), ground);
        renderer.DrawMesh(ball, glm::dvec3(0.0), glm::translate(identity, {-1.2f, 1.0f, 0.0f}), matte);
        renderer.DrawMesh(ball, glm::dvec3(0.0), glm::translate(identity, {1.2f, 1.0f, 0.0f}), glossy);
        renderer.EndFrame();
    }
    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
