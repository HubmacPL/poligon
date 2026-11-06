// Checks the sun's highlight color (DirectionalLight::specular_color) and ambient light from two
// given colors in a game's material shader (HemisphereAmbient), under the atmosphere model's sky
// with the sky light map on:
// - a specular_color equal to `color` gives the picture without one, to the last pixel;
// - on a dark, glossy plane the sun's highlight takes specular_color's color: what it adds over
//   a black specular_color is, per channel, specular_color / color times what `color` adds;
// - the sun's glint on water goes with specular_color too;
// - a change of specular_color shows in the next frame;
// - a sphere seen from below with shaders/hemisphere_ambient.material.hlsl shows the ground's
//   color at its bottom, and the new color in the frame after SetMaterialShaderParameter.
// Usage: sun_light_test d3d12|vulkan PACKAGE.pshader
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "test_support.h"

namespace {

constexpr int kSize = 128;
const glm::mat4 kIdentity(1.0f);

// Back to linear light from the stored sRGB value.
double Linear(std::uint8_t value) {
    const double v = value / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

// Mean linear color of the 9 x 9 pixels around the middle of the picture.
glm::dvec3 MiddleColor(const poligon::Image& image) {
    glm::dvec3 sum(0.0);
    for (int y = kSize / 2 - 4; y <= kSize / 2 + 4; ++y) {
        for (int x = kSize / 2 - 4; x <= kSize / 2 + 4; ++x) {
            const std::uint8_t* pixel = &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
            sum += glm::dvec3(Linear(pixel[0]), Linear(pixel[1]), Linear(pixel[2]));
        }
    }
    return sum / 81.0;
}

int LargestDifference(const poligon::Image& a, const poligon::Image& b) {
    int largest = 0;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        largest = std::max(largest, std::abs(a.pixels[i] - b.pixels[i]));
    }
    return largest;
}

// A sphere of radius 1 around the origin, 32 x 16 segments.
poligon::MeshHandle CreateSphere(poligon::Renderer& renderer) {
    constexpr int kAround = 32;
    constexpr int kUp = 16;
    std::vector<poligon::MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    for (int j = 0; j <= kUp; ++j) {
        const float polar = glm::pi<float>() * static_cast<float>(j) / kUp;  // 0 at the top
        for (int i = 0; i <= kAround; ++i) {
            const float azimuth = glm::two_pi<float>() * static_cast<float>(i) / kAround;
            const glm::vec3 normal(std::sin(polar) * std::cos(azimuth), std::cos(polar), -std::sin(polar) * std::sin(azimuth));
            poligon::MeshVertex vertex{};
            vertex.position = normal;
            vertex.normal = normal;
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
    using test::Expect;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: sun_light_test d3d12|vulkan PACKAGE.pshader\n");
        return 2;
    }
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    const poligon::MaterialShaderHandle hemisphere = renderer.CreateMaterialShader(package, error);
    Expect(hemisphere.id != 0, "the hemisphere shader is made");
    if (hemisphere.id == 0) {
        std::printf("  %s\n", error.c_str());
        return test::ExitCode();
    }
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle sphere = CreateSphere(renderer);

    // The sun in the north, 26.6 degrees up; the atmosphere model's sky lights the scene.
    poligon::DirectionalLight sun;
    sun.direction = glm::normalize(glm::vec3(0.0f, -0.5f, 1.0f));
    sun.color = {1.0f, 1.0f, 1.0f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_model = poligon::SkyModel::Atmosphere;
    environment.sky_light = true;
    environment.shadows = false;
    environment.water_reflection_steps = 0;

    // The camera looks north and down at the sun's mirror image on the ground, in the middle of
    // the picture.
    poligon::Camera ground_camera;
    ground_camera.position = {0.0, 2.0, 0.0};
    ground_camera.target = {0.0, -3.0, -10.0};
    poligon::Material glossy;
    glossy.color = {0.0f, 0.0f, 0.0f, 1.0f};
    glossy.roughness = 0.6f;
    poligon::WaterMaterial water;
    water.wave_strength = 0.0f;
    water.roughness = 0.3f;

    enum class Floor { Glossy, Water };
    // Two frames of the scene, the last one captured.
    const auto render = [&](const poligon::DirectionalLight& light, Floor floor, int frames) {
        for (int i = 0; i < frames; ++i) {
            renderer.BeginFrame(ground_camera, light, environment);
            if (floor == Floor::Glossy) {
                renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(kIdentity, {400.0f, 1.0f, 400.0f}), glossy);
            } else {
                renderer.DrawWater(plane, glm::dvec3(0.0), glm::scale(kIdentity, {400.0f, 1.0f, 400.0f}), water);
            }
            renderer.EndFrame();
        }
        poligon::Image picture;
        renderer.CaptureFrame(picture);
        return picture;
    };

    // The sky light map is renewed over 8 frames; enough frames for it to settle.
    const poligon::Image plain = render(sun, Floor::Glossy, 24);
    poligon::DirectionalLight same = sun;
    same.use_specular_color = true;
    same.specular_color = sun.color;
    const poligon::Image with_same = render(same, Floor::Glossy, 2);
    const int same_difference = LargestDifference(plain, with_same);
    std::printf("  specular_color = color against none: largest difference %d\n", same_difference);
    Expect(same_difference == 0, "a specular_color equal to color changes nothing");

    poligon::DirectionalLight dark = sun;
    dark.use_specular_color = true;
    dark.specular_color = {0.0f, 0.0f, 0.0f, 1.0f};
    poligon::DirectionalLight warm = sun;
    warm.use_specular_color = true;
    warm.specular_color = {1.5f, 0.5f, 0.25f, 1.0f};
    const glm::dvec3 with_color = MiddleColor(plain);
    const glm::dvec3 without = MiddleColor(render(dark, Floor::Glossy, 1));
    // The next frame after the change already shows the new color.
    const glm::dvec3 with_warm = MiddleColor(render(warm, Floor::Glossy, 1));
    const glm::dvec3 added = with_color - without;
    const glm::dvec3 added_warm = with_warm - without;
    std::printf("  highlight added: color (%.4f %.4f %.4f), specular_color (%.4f %.4f %.4f), over (%.4f %.4f %.4f)\n", added.x, added.y,
                added.z, added_warm.x, added_warm.y, added_warm.z, without.x, without.y, without.z);
    Expect(added.x > 0.03 && added.y > 0.03 && added.z > 0.03, "the sun's highlight shows on the glossy plane");
    const glm::dvec3 ratio = added_warm / glm::max(added, glm::dvec3(1e-6));
    std::printf("  ratio (%.3f %.3f %.3f), expected (1.5 0.5 0.25)\n", ratio.x, ratio.y, ratio.z);
    Expect(std::fabs(ratio.x - 1.5) < 0.1 && std::fabs(ratio.y - 0.5) < 0.06 && std::fabs(ratio.z - 0.25) < 0.06,
           "the highlight takes specular_color's color");

    const poligon::Image water_plain = render(sun, Floor::Water, 2);
    const poligon::Image water_same = render(same, Floor::Water, 2);
    Expect(LargestDifference(water_plain, water_same) == 0, "on water a specular_color equal to color changes nothing");
    const glm::dvec3 glint = MiddleColor(water_plain);
    const glm::dvec3 no_glint = MiddleColor(render(dark, Floor::Water, 2));
    std::printf("  water: (%.4f %.4f %.4f), black specular_color (%.4f %.4f %.4f)\n", glint.x, glint.y, glint.z, no_glint.x, no_glint.y,
                no_glint.z);
    Expect(glint.y > no_glint.y + 0.05, "the sun's glint on water goes with specular_color");

    // A sphere 4 m above the camera, which looks straight up at its bottom.
    poligon::Camera up_camera;
    up_camera.position = {0.0, 1.0, 0.0};
    up_camera.target = {0.0, 10.0, 0.0};
    up_camera.up = {0.0f, 0.0f, -1.0f};
    poligon::Material ball;
    ball.roughness = 1.0f;
    ball.SetShader(hemisphere);
    const auto render_ball = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            renderer.BeginFrame(up_camera, sun, environment);
            renderer.DrawMesh(sphere, glm::dvec3(0.0), glm::translate(kIdentity, {0.0f, 5.0f, 0.0f}), ball);
            renderer.EndFrame();
        }
        poligon::Image picture;
        renderer.CaptureFrame(picture);
        return MiddleColor(picture);
    };
    const glm::dvec3 ground_color(0.3, 0.25, 0.1);  // the shader's default
    const glm::dvec3 bottom = render_ball(2);
    std::printf("  bottom of the sphere (%.4f %.4f %.4f), ground color (0.3 0.25 0.1)\n", bottom.x, bottom.y, bottom.z);
    Expect(glm::all(glm::lessThan(glm::abs(bottom - ground_color), glm::dvec3(0.02))),
           "the sphere's bottom has the lower hemisphere's color under the atmosphere's sky");
    Expect(renderer.SetMaterialShaderParameter(hemisphere, "ground_color", glm::vec3(0.05f, 0.4f, 0.2f), &error),
           "the ground color is set on the shader");
    const glm::dvec3 changed = render_ball(1);
    std::printf("  after the change (%.4f %.4f %.4f), new ground color (0.05 0.4 0.2)\n", changed.x, changed.y, changed.z);
    Expect(glm::all(glm::lessThan(glm::abs(changed - glm::dvec3(0.05, 0.4, 0.2)), glm::dvec3(0.02))),
           "the new ground color shows in the next frame");
    return test::ExitCode();
}
