// Checks how an impostor hands a material's Light what the mesh's leaves would give it
// (docs/en/shaders.md, Impostors): a crown of leaves turned every way, lit only by a light through
// the leaves that is sharply non-linear in the normal, seen against the sun as a mesh and as an
// impostor at two distances. The impostor's normals are means of many leaves' normals, so such a
// Light lights it far more than the mesh; normal_variance gives the spread of the normals, and a
// Light that uses it (ImpostorNormalLength) comes close to the mesh. A part of another material
// (the trunk) is lit by the engine's light on the impostor as on the mesh, the impostor is
// translucent only where the mesh is, and the debug views LightSpread and LightCustom show it.
// Usage: impostor_light_test d3d12|vulkan PACKAGE.pshader
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "poligon/render/impostor.h"
#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "poligon/world/vegetation.h"
#include "test_support.h"

namespace {

constexpr int kSize = 256;

double SrgbToLinear(int value) {
    const double c = value / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

// The sum of the red channel over the frame, in linear values.
double LinearSum(const poligon::Image& image) {
    double sum = 0.0;
    for (size_t i = 0; i < image.pixels.size(); i += 4) {
        sum += SrgbToLinear(image.pixels[i]);
    }
    return sum;
}

// 600 square leaves of 0.4 m turned every way, in a ball of 2.5 m around (0, 3, 0).
void MakeCrown(std::vector<poligon::MeshVertex>& vertices, std::vector<std::uint32_t>& indices) {
    std::mt19937 random(1234);
    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    for (int leaf = 0; leaf < 600; ++leaf) {
        glm::vec3 center;
        do {
            center = {unit(random), unit(random), unit(random)};
        } while (glm::dot(center, center) > 1.0f);
        center = center * 2.5f + glm::vec3(0.0f, 3.0f, 0.0f);
        glm::vec3 normal;
        do {
            normal = {unit(random), unit(random), unit(random)};
        } while (glm::dot(normal, normal) > 1.0f || glm::dot(normal, normal) < 0.01f);
        normal = glm::normalize(normal);
        const glm::vec3 helper = std::abs(normal.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 side = glm::normalize(glm::cross(helper, normal)) * 0.2f;
        const glm::vec3 up = glm::cross(normal, side);
        const auto base = static_cast<std::uint32_t>(vertices.size());
        vertices.push_back({center - side - up, normal, {0.0f, 1.0f}, {0.0f, 1.0f}});
        vertices.push_back({center + side - up, normal, {1.0f, 1.0f}, {1.0f, 1.0f}});
        vertices.push_back({center + side + up, normal, {1.0f, 0.0f}, {1.0f, 0.0f}});
        vertices.push_back({center - side + up, normal, {0.0f, 0.0f}, {0.0f, 0.0f}});
        for (const std::uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) {
            indices.push_back(base + corner);
        }
    }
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
        std::printf("usage: impostor_light_test d3d12|vulkan PACKAGE.pshader\n");
        return 2;
    }

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    const poligon::MaterialShaderHandle shader = renderer.CreateMaterialShader(package, error);
    if (shader.id == 0) {
        std::printf("%s\n", error.c_str());
        return 1;
    }

    std::vector<poligon::MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    MakeCrown(vertices, indices);
    const poligon::MeshHandle crown = renderer.CreateMesh(vertices.data(), static_cast<int>(vertices.size()), indices.data(),
                                                          static_cast<int>(indices.size()));
    poligon::Material leaves;
    leaves.SetShader(shader);
    leaves.double_sided = true;

    // A black trunk of the standard material under the crown: on the impostor its pixels are lit by
    // the engine's light, not by the leaves' Light.
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    const glm::mat4 trunk_transform = glm::scale(glm::translate(glm::mat4(1.0f), {0.0f, -1.0f, 0.0f}), {0.6f, 3.0f, 0.6f});
    poligon::Material bark;
    bark.color = {0.0f, 0.0f, 0.0f, 1.0f};

    poligon::ImpostorPart parts[2];
    parts[0] = {crown, leaves, glm::mat4(1.0f)};
    parts[1] = {cube, bark, trunk_transform};
    poligon::Impostor pictures;
    renderer.BakeImpostor(parts, 2, 8, 128, pictures);
    const poligon::ImpostorHandle impostor = renderer.CreateImpostor(pictures);
    // The third picture's third value: the leaves' share (1) and the trunk's (0).
    int own_pixels = 0;
    int other_pixels = 0;
    for (size_t i = 0; i < pictures.custom.pixels.size(); i += 4) {
        if (pictures.color.pixels[i + 3] > 0) {
            ++(pictures.custom.pixels[i + 2] > 128 ? own_pixels : other_pixels);
        }
    }
    std::printf("  baked pixels of the leaves %d, of the trunk %d\n", own_pixels, other_pixels);
    Expect(own_pixels > 0 && other_pixels > 0, "the third picture says which pixels the leaves' shader made");

    // One plant drawn only as its mesh, one only as its impostor.
    const auto make_plant = [&](bool as_impostor) {
        poligon::VegetationSpecies species;
        species.fade_width = 0.0f;
        poligon::VegetationLevel level;
        if (as_impostor) {
            level.impostor = impostor;
            level.impostor_material = leaves;
        } else {
            level.parts.push_back({crown, leaves, glm::mat4(1.0f)});
            level.parts.push_back({cube, bark, trunk_transform});
        }
        level.max_distance = 5000.0f;
        species.levels = {level};
        auto vegetation = std::make_unique<poligon::Vegetation>();
        vegetation->AddInstance(vegetation->AddSpecies(species), glm::dvec3(0.0), glm::mat4(1.0f));
        return vegetation;
    };
    const auto mesh_plant = make_plant(false);
    const auto impostor_plant = make_plant(true);

    // The camera looks at the plant towards the sun, which stands behind it, a little above.
    poligon::DirectionalLight sun;
    sun.ambient = {0.0f, 0.0f, 0.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    poligon::Image frame;
    const auto measure = [&](poligon::Vegetation& plant, double distance, int mode) {
        renderer.SetMaterialShaderParameter(shader, "mode", mode);
        poligon::Camera camera;
        camera.position = {distance, 2.0 + distance * 0.35, 0.0};
        camera.target = {0.0, 2.0, 0.0};
        camera.vertical_fov_degrees = static_cast<float>(2.0 * std::atan(3.7 / 150.0) * 57.29578);
        renderer.BeginFrame(camera, sun, environment);
        plant.Draw(renderer, camera);
        renderer.EndFrame();
        renderer.CaptureFrame(frame);
        return LinearSum(frame);
    };
    // The mean of one channel in a window of the frame: at 150 m, one that shows only the trunk,
    // and one in the middle of the crown.
    const auto window_mean = [&](int x0, int x1, int y0, int y1, int channel) {
        double sum = 0.0;
        int count = 0;
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                sum += SrgbToLinear(frame.pixels[static_cast<size_t>(y * frame.width + x) * 4 + channel]);
                ++count;
            }
        }
        return sum / count;
    };
    const auto trunk_mean = [&](int channel) { return window_mean(123, 134, 205, 240, channel); };
    const auto crown_mean = [&](int channel) { return window_mean(110, 146, 80, 110, channel); };

    for (const float sun_side : {0.0f, 0.7f}) {
        for (const double distance : {150.0, 600.0}) {
            // Straight behind the crown, and about 35 degrees aside. The crown spans about 180
            // pixels at 150 m (the impostor's pictures about as fine as the screen) and 45 at
            // 600 m (their smaller copies, as far forests are seen).
            sun.direction = glm::normalize(glm::vec3(1.0f, -0.35f, sun_side));
            double covered[2] = {};
            double through[2][2] = {};
            double engine_light[2] = {};
            double trunk[2] = {};
            for (int drawn = 0; drawn < 2; ++drawn) {
                poligon::Vegetation& plant = drawn == 0 ? *mesh_plant : *impostor_plant;
                covered[drawn] = measure(plant, distance, 1);
                trunk[drawn] = trunk_mean(0);
                through[drawn][0] = measure(plant, distance, 0) / covered[drawn];
                through[drawn][1] = measure(plant, distance, 2) / covered[drawn];
                engine_light[drawn] = measure(plant, distance, 3) / covered[drawn];
            }
            std::printf("  sun aside %.1f, %.0f m: leaves' pixels mesh %.0f, impostor %.0f; trunk under Light's 1: mesh %.2f, "
                        "impostor %.2f\n",
                        sun_side, distance, covered[0], covered[1], trunk[0], trunk[1]);
            std::printf("    light through: mesh %.3f, impostor %.3f; with the spread: mesh %.3f, impostor %.3f; engine's light: "
                        "mesh %.3f, impostor %.3f\n",
                        through[0][0], through[1][0], through[0][1], through[1][1], engine_light[0], engine_light[1]);
            if (distance < 200.0) {
                Expect(trunk[0] < 0.05 && trunk[1] < 0.05, "the trunk's pixels are lit by the engine's light, not the leaves' Light");
            }
            Expect(std::abs(covered[1] / covered[0] - 1.0) < 0.15, "the leaves' Light runs on as many pixels of the impostor as of the mesh");
            const double plain_error = std::abs(through[1][0] - through[0][0]);
            const double spread_error = std::abs(through[1][1] - through[0][1]);
            Expect(through[1][0] > through[0][0], "averaged normals light the impostor more than the mesh");
            Expect(spread_error < plain_error * 0.6 && spread_error < through[0][1] * 0.2,
                   "with the spread of the normals the impostor comes close to the mesh");
            // Translucent, the engine's light through thin leaves would add about half the sun.
            Expect(engine_light[1] < engine_light[0] + 0.05, "the impostor is not translucent where the mesh's Surface is not");
        }
    }

    // The debug views of what Light gets, mesh against impostor, at 150 m with the sun behind.
    sun.direction = glm::normalize(glm::vec3(1.0f, -0.35f, 0.0f));
    poligon::PostSettings post = renderer.GetPostSettings();
    post.debug_view = poligon::DebugView::LightSpread;
    renderer.SetPostSettings(post);
    double spread[2] = {};
    for (int drawn = 0; drawn < 2; ++drawn) {
        measure(drawn == 0 ? *mesh_plant : *impostor_plant, 150.0, 0);
        spread[drawn] = crown_mean(0);
    }
    post.debug_view = poligon::DebugView::LightCustom;
    renderer.SetPostSettings(post);
    double share[2][2] = {};  // [mesh, impostor][trunk, crown], blue
    double value[2] = {};     // the crown's first custom value (thinness 1), red
    for (int drawn = 0; drawn < 2; ++drawn) {
        measure(drawn == 0 ? *mesh_plant : *impostor_plant, 150.0, 0);
        share[drawn][0] = trunk_mean(2);
        share[drawn][1] = crown_mean(2);
        value[drawn] = crown_mean(0);
    }
    post.debug_view = poligon::DebugView::None;
    renderer.SetPostSettings(post);
    std::printf("  debug views: normals agree mesh %.2f, impostor %.2f; own share trunk %.2f %.2f, crown %.2f %.2f; custom %.2f %.2f\n",
                spread[0], spread[1], share[0][0], share[1][0], share[0][1], share[1][1], value[0], value[1]);
    Expect(spread[0] > 0.97 && spread[1] < 0.9, "LightSpread: a mesh's normals agree, the impostor's spread");
    Expect(share[0][0] < 0.03 && share[1][0] < 0.03 && share[0][1] > 0.9 && share[1][1] > 0.9,
           "LightCustom: the leaves' share is 1 and the trunk's 0 on mesh and impostor");
    Expect(value[0] > 0.9 && value[1] > 0.9, "LightCustom: the leaves' custom value on mesh and impostor");
    renderer.DestroyImpostor(impostor);
    return test::ExitCode();
}
