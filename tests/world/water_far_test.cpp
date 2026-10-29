// Checks far water seen at a grazing angle: with WaterMaterial::far_waves_as_roughness its
// waves, smaller than a pixel there, become roughness, so the sea near the horizon reflects a higher, darker
// sky and comes out darker than the sky just above the horizon, while a still mirror shows
// that sky at Fresnel's share. With WaterMaterial::reflection 0 the water reflects nothing (a
// different sky leaves it as it is); far_color takes over far away.
// Usage: water_far_test d3d12|vulkan
#include <cmath>
#include <cstdio>
#include <cstring>

#include "poligon/render/renderer.h"
#include "test_support.h"

namespace {

constexpr int kSize = 128;

float ToLinear(std::uint8_t value) {
    const float v = static_cast<float>(value) / 255.0f;
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

// Mean linear luminance of the rows first..last (inclusive), across the middle half.
float BandLuminance(const poligon::Image& image, int first, int last) {
    float sum = 0.0f;
    int count = 0;
    for (int y = first; y <= last; ++y) {
        for (int x = kSize / 4; x < kSize * 3 / 4; ++x) {
            const std::uint8_t* pixel = &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
            sum += 0.2126f * ToLinear(pixel[0]) + 0.7152f * ToLinear(pixel[1]) + 0.0722f * ToLinear(pixel[2]);
            ++count;
        }
    }
    return sum / static_cast<float>(count);
}

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    return &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 2 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 2 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: water_far_test d3d12|vulkan\n");
        return 2;
    }

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    config.post.exposure = 1.0f;
    poligon::Renderer renderer(config);
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const glm::mat4 identity(1.0f);

    // A sky bright at the horizon and dark blue overhead, the sun off; the sky light map on,
    // as in a game, and no screen-space reflections (nothing stands on the water).
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {0.05f, 0.05f, 0.05f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    environment.draw_sky = true;
    environment.sky_light = true;
    environment.sky_model = poligon::SkyModel::Simple;
    environment.sky_zenith = {0.05f, 0.12f, 0.35f, 1.0f};
    environment.sky_horizon = {0.8f, 0.85f, 0.9f, 1.0f};
    environment.sky_ground = {0.1f, 0.1f, 0.1f, 1.0f};
    environment.water_reflection_steps = 0;
    // 2 m over a sea 40 km wide, looking at the horizon: it lies on the middle row; a row is
    // about 0.47 degrees, so the band 2 to 6 rows under it is water 30 to 120 m away, where a
    // pixel covers 4 to 60 m of it and no 2 m wave can show.
    poligon::Camera camera;
    camera.position = {0.0, 2.0, 0.0};
    camera.target = {0.0, 2.0, -100.0};
    camera.far_plane = 30000.0f;
    const int horizon = kSize / 2;

    poligon::WaterMaterial sea;
    sea.color = {0.01f, 0.03f, 0.05f, 1.0f};
    sea.wave_strength = 0.4f;
    sea.far_waves_as_roughness = true;
    const auto draw = [&](const poligon::WaterMaterial& water) {
        // Frames enough for the sky light map's cycle to finish.
        poligon::Image picture;
        for (int frame = 0; frame < 3; ++frame) {
            renderer.BeginFrame(camera, light, environment);
            renderer.DrawWater(plane, glm::dvec3(0.0), glm::scale(identity, {40000.0f, 1.0f, 40000.0f}), water);
            renderer.EndFrame();
        }
        renderer.CaptureFrame(picture);
        return picture;
    };

    const poligon::Image waves = draw(sea);
    poligon::WaterMaterial still = sea;
    still.wave_strength = 0.0f;
    const poligon::Image mirror = draw(still);
    poligon::WaterMaterial sharp = sea;
    sharp.far_waves_as_roughness = false;
    const poligon::Image aliased = draw(sharp);
    const float far_sharp = BandLuminance(aliased, horizon + 2, horizon + 6);
    const float sky = BandLuminance(waves, horizon - 6, horizon - 2);
    const float far_waves = BandLuminance(waves, horizon + 2, horizon + 6);
    const float far_mirror = BandLuminance(mirror, horizon + 2, horizon + 6);
    std::printf("  sky over the horizon %.4f; water under it with waves %.4f (%.2f of the sky), still %.4f (%.2f)\n", sky, far_waves,
                far_waves / sky, far_mirror, far_mirror / sky);
    std::printf("  without far_waves_as_roughness %.4f (%.2f)\n", far_sharp, far_sharp / sky);
    Expect(far_sharp > far_waves * 1.5f, "without far_waves_as_roughness far water stays a brighter mirror");
    Expect(far_mirror / sky > 0.75f, "still water at a grazing angle mirrors the sky over the horizon (Fresnel's share)");
    Expect(far_waves / sky < 0.7f && far_waves / sky > 0.2f,
           "far water with waves too small to see is darker than the sky over the horizon (0.2 to 0.7 of it)");

    // No reflection: a red sky leaves the water as it was. The water's own color is lit by
    // ambient light, which with the sky light map would follow the sky: the map is off here.
    environment.sky_light = false;
    poligon::WaterMaterial dull = sea;
    dull.reflection = 0.0f;
    const poligon::Image blue_sky = draw(dull);
    const poligon::Color zenith = environment.sky_zenith;
    const poligon::Color sky_horizon = environment.sky_horizon;
    environment.sky_zenith = {0.6f, 0.0f, 0.0f, 1.0f};
    environment.sky_horizon = {1.0f, 0.2f, 0.1f, 1.0f};
    const poligon::Image red_sky = draw(dull);
    environment.sky_zenith = zenith;
    environment.sky_horizon = sky_horizon;
    const std::uint8_t* under_blue = PixelAt(blue_sky, kSize / 2, horizon + 10);
    const std::uint8_t* under_red = PixelAt(red_sky, kSize / 2, horizon + 10);
    std::printf("  reflection 0: water %d %d %d under the blue sky, %d %d %d under the red one\n", under_blue[0], under_blue[1],
                under_blue[2], under_red[0], under_red[1], under_red[2]);
    Expect(std::abs(under_blue[0] - under_red[0]) <= 2 && std::abs(under_blue[1] - under_red[1]) <= 2 &&
               std::abs(under_blue[2] - under_red[2]) <= 2,
           "with reflection 0 the water mirrors nothing of the sky");

    // Far color: green far water from 20 m on, in full from 40 m, reflection off to see it.
    poligon::WaterMaterial green = dull;
    green.far_color = {0.0f, 1.0f, 0.0f, 1.0f};
    green.far_distance = 20.0f;
    const poligon::Image far_green = draw(green);
    const std::uint8_t* far_pixel = PixelAt(far_green, kSize / 2, horizon + 3);
    const std::uint8_t* plain_pixel = PixelAt(blue_sky, kSize / 2, horizon + 3);
    std::printf("  far color: water %d %d %d, without it %d %d %d\n", far_pixel[0], far_pixel[1], far_pixel[2], plain_pixel[0],
                plain_pixel[1], plain_pixel[2]);
    Expect(far_pixel[1] > far_pixel[0] + 10 && far_pixel[1] > plain_pixel[1] + 10, "far_color takes over far away");

    std::printf("water_far_test finished\n");
    return test::ExitCode();
}
