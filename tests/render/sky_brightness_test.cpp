// Checks the sky's own brightness (Environment::sky_brightness) over a sea under the atmosphere
// model's sky with clouds:
// - at a scene exposure of x0.4 the sky, the clouds and their mirror image in the water come
//   out as at x1, and as with automatic exposure, while a lit box in the scene darkens; without
//   sky_brightness the sky darkens with the scene;
// - the sky the water mirrors matches the drawn sky (Fresnel's share of it, per row);
// - Environment::sky_sun changes the sky and clouds but not the lit box;
// - water towards a low sun shows no area of flat white under AgX, where with no tone curve at
//   the same exposure it does;
// - Environment::cloud_brightness darkens the clouds and their mirror image, not the clear
//   sky between them nor the lit box.
// Usage: sky_brightness_test d3d12|vulkan [OUTPUT_FOLDER]: the folder gets the pictures.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "poligon/render/renderer.h"
#include "poligon/render/sky.h"
#include "test_support.h"

namespace {

constexpr int kWidth = 160;
constexpr int kHeight = 120;
constexpr float kFov = 30.0f;

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    return &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
}

// Back to linear light from the stored sRGB value (the exact curve, not 2.2).
double Linear(std::uint8_t value) {
    const double v = value / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

double Brightness(const std::uint8_t* pixel) {
    return 0.2126 * Linear(pixel[0]) + 0.7152 * Linear(pixel[1]) + 0.0722 * Linear(pixel[2]);
}

// The largest difference of any channel over a rectangle.
int LargestDifference(const poligon::Image& a, const poligon::Image& b, int x0, int y0, int x1, int y1) {
    int largest = 0;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            for (int c = 0; c < 3; ++c) {
                largest = std::max(largest, std::abs(PixelAt(a, x, y)[c] - PixelAt(b, x, y)[c]));
            }
        }
    }
    return largest;
}

// Mean brightness of a rectangle.
double MeanBrightness(const poligon::Image& image, int x0, int y0, int x1, int y1) {
    double sum = 0.0;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            sum += Brightness(PixelAt(image, x, y));
        }
    }
    return sum / ((x1 - x0 + 1) * (y1 - y0 + 1));
}

struct Scene {
    poligon::DirectionalLight sun;
    poligon::Environment environment;
    poligon::WaterMaterial water;
    poligon::Camera camera;
    bool box = true;
};

// A sea to the horizon and a white box standing in it on the right; the camera level, 2 m up.
Scene MakeScene() {
    Scene scene;
    scene.sun.color = {3.6f, 3.6f, 3.6f, 1.0f};
    scene.environment.draw_sky = true;
    scene.environment.sky_model = poligon::SkyModel::Atmosphere;
    scene.environment.time_of_day = 10.0f;  // the sun in the south-east, behind the camera's right
    scene.environment.shadows = false;
    scene.environment.water_reflection_steps = 0;  // the water mirrors only the sky
    scene.water.wave_strength = 0.0f;              // a still mirror
    scene.water.refraction = 0.0f;
    scene.water.color = {0.0f, 0.0f, 0.0f, 1.0f};  // nothing scattered back: the water shows only what it mirrors
    scene.camera.position = {0.0, 2.0, 0.0};
    scene.camera.target = {0.0, 2.0, -1.0};  // north, level
    scene.camera.vertical_fov_degrees = kFov;
    scene.camera.far_plane = 30000.0f;
    return scene;
}

// Renders `frames` frames of the scene with a fresh renderer and returns the last.
poligon::Image Render(poligon::GraphicsBackend backend, const Scene& scene, const poligon::PostSettings& post, int frames) {
    poligon::RendererConfig config;
    config.width = kWidth;
    config.height = kHeight;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post = post;
    poligon::Renderer renderer(config);
    renderer.PrepareClouds();
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    poligon::Material white;
    white.roughness = 1.0f;
    const glm::mat4 identity(1.0f);
    for (int i = 0; i < frames; ++i) {
        renderer.BeginFrame(scene.camera, scene.sun, scene.environment);
        renderer.DrawWater(plane, glm::dvec3(0.0), glm::scale(identity, {40000.0f, 1.0f, 40000.0f}), scene.water);
        if (scene.box) {
            renderer.DrawMesh(cube, glm::dvec3(0.0), glm::translate(identity, {5.0f, 2.0f, -20.0f}) * glm::scale(identity, {2.0f, 4.0f, 2.0f}),
                              white);
        }
        renderer.EndFrame();
    }
    poligon::Image picture;
    renderer.CaptureFrame(picture);
    return picture;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc >= 2 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc >= 2 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: sky_brightness_test d3d12|vulkan [OUTPUT_FOLDER]\n");
        return 2;
    }
    const auto save = [&](const char* name, const poligon::Image& image) {
        if (argc >= 3) {
            const std::string path = std::string(argv[2]) + "/sky_brightness_" + name + "_" + argv[1] + ".png";
            poligon::SaveImageToPng(path.c_str(), image);
        }
    };

    poligon::PostSettings post;
    post.tone_mapping = poligon::ToneMapping::None;
    // The horizon is in the middle row. The box stands from column 125 to 147 and row 38 to
    // 82: a patch of its face, and the sky and water left of it.
    const int horizon = kHeight / 2;
    const int box_x0 = 130;
    const int box_x1 = 142;
    const int box_y0 = horizon - 10;
    const int box_y1 = horizon - 4;
    const int open_x1 = 115;

    // 1. The sky's brightness does not follow the scene's exposure.
    Scene scene = MakeScene();
    scene.environment.clouds = true;
    scene.environment.cloud_coverage = 0.6f;
    scene.environment.sky_brightness = 0.8f;
    constexpr int kFrames = 6;  // the clouds build up over frames; the same count in every run
    post.exposure = 1.0f;
    const poligon::Image full = Render(backend, scene, post, kFrames);
    post.exposure = 0.4f;
    const poligon::Image dim = Render(backend, scene, post, kFrames);
    poligon::PostSettings automatic = post;
    automatic.auto_exposure = true;
    automatic.auto_exposure_target = 0.1f;
    const poligon::Image adapted = Render(backend, scene, automatic, kFrames);
    save("exposure_1", full);
    save("exposure_04", dim);
    save("automatic", adapted);
    // Left of the box: the sky above the horizon and the water below it.
    const int sky_difference = LargestDifference(full, dim, 0, 0, open_x1, horizon - 6);
    const int water_difference = LargestDifference(full, dim, 0, horizon + 3, open_x1, kHeight - 1);
    const int automatic_difference = LargestDifference(full, adapted, 0, 0, open_x1, horizon - 6);
    const double box_full = MeanBrightness(full, box_x0, box_y0, box_x1, box_y1);
    const double box_dim = MeanBrightness(dim, box_x0, box_y0, box_x1, box_y1);
    const double box_adapted = MeanBrightness(adapted, box_x0, box_y0, box_x1, box_y1);
    std::printf("  exposure x1 against x0.4: sky differs by up to %d, water by up to %d of 255; box %.4f and %.4f (ratio %.3f)\n",
                sky_difference, water_difference, box_full, box_dim, box_dim / box_full);
    std::printf("  against automatic exposure: sky differs by up to %d; box %.4f\n", automatic_difference, box_adapted);
    Expect(sky_difference <= 3, "with sky_brightness the sky and clouds are as bright at exposure x0.4 as at x1");
    Expect(water_difference <= 3, "and so is their mirror image in the water");
    Expect(std::abs(box_dim / box_full - 0.4) < 0.08, "while the lit box darkens with the exposure");
    Expect(automatic_difference <= 3, "with automatic exposure the sky is as bright too");
    Expect(std::abs(box_adapted - box_full) > 0.02, "while automatic exposure changes the box");

    // Without sky_brightness the sky darkens with the scene, as before.
    scene.environment.sky_brightness = 0.0f;
    post.exposure = 1.0f;
    const poligon::Image plain_full = Render(backend, scene, post, kFrames);
    post.exposure = 0.4f;
    const poligon::Image plain_dim = Render(backend, scene, post, kFrames);
    const double plain_ratio =
        MeanBrightness(plain_dim, 0, 0, open_x1, horizon - 6) / MeanBrightness(plain_full, 0, 0, open_x1, horizon - 6);
    std::printf("  without sky_brightness the sky at x0.4 has %.3f of its brightness at x1\n", plain_ratio);
    Expect(std::abs(plain_ratio - 0.4) < 0.08, "without sky_brightness the sky follows the exposure");

    // sky_sun: a dimmer, warmer sun for the sky darkens the sky and clouds only.
    scene.environment.sky_brightness = 0.8f;
    scene.environment.sky_sun = {1.8f, 1.5f, 1.2f, 1.0f};
    post.exposure = 1.0f;
    const poligon::Image own_sun = Render(backend, scene, post, kFrames);
    save("sky_sun", own_sun);
    const double sky_ratio = MeanBrightness(own_sun, 0, 0, open_x1, horizon - 6) / MeanBrightness(full, 0, 0, open_x1, horizon - 6);
    const double box_ratio = MeanBrightness(own_sun, box_x0, box_y0, box_x1, box_y1) / box_full;
    std::printf("  sky_sun at about half: sky %.3f of before, box %.3f\n", sky_ratio, box_ratio);
    Expect(sky_ratio > 0.3 && sky_ratio < 0.65, "sky_sun lights the drawn sky and clouds");
    Expect(std::abs(box_ratio - 1.0) < 0.02, "and not the scene");
    scene.environment.sky_sun = {0.0f, 0.0f, 0.0f, 1.0f};

    // 2. The mirrored sky matches the drawn sky: without clouds, each water row below the
    // horizon is Fresnel's share of the sky row as far above it.
    scene.environment.clouds = false;
    scene.box = false;
    post.exposure = 0.5f;
    const poligon::Image mirror = Render(backend, scene, post, 2);
    save("mirror", mirror);
    double worst = 0.0;
    const double pixels_per_radian = (kHeight * 0.5) / std::tan(glm::radians(kFov * 0.5));
    for (int row = 6; row <= 30; ++row) {
        const int water_row = horizon + row;
        const int sky_row = horizon - 1 - row;
        // The angle below the horizon of the water row's middle (the camera is level).
        const double below = std::atan((row + 0.5) / pixels_per_radian);
        const double fresnel = 0.02 + 0.98 * std::pow(1.0 - std::sin(below), 5.0);
        for (int x = 8; x < kWidth - 8; x += 8) {
            const double water = Brightness(PixelAt(mirror, x, water_row));
            const double sky = Brightness(PixelAt(mirror, x, sky_row));
            worst = std::max(worst, std::abs(water / (fresnel * sky) - 1.0));
        }
    }
    std::printf("  water against the sky it mirrors: largest relative difference %.3f\n", worst);
    Expect(worst < 0.06, "the water mirrors the sky as it is drawn, within 6%");

    // 3. Towards a low sun over rippling water: no flat white under AgX.
    Scene glare = MakeScene();
    glare.box = false;
    glare.environment.time_of_day = 5.0f;  // in the north-east, a few degrees up
    const glm::vec3 to_sun = -poligon::ComputeSunDirection(5.0f, glare.environment.day_of_year, glare.environment.latitude);
    // Facing the sun, tilted down so that the sun is just above the picture.
    const double tilt = std::asin(static_cast<double>(to_sun.y)) - glm::radians(kFov * 0.5 + 2.0);
    const glm::dvec2 bearing = glm::normalize(glm::dvec2(to_sun.x, to_sun.z));
    glare.camera.target = glare.camera.position + glm::dvec3(bearing.x, std::tan(tilt), bearing.y);
    glare.water = poligon::WaterMaterial{};
    glare.environment.water_reflection_steps = 0;
    glare.environment.sky_brightness = 1.0f;
    const auto flat_white = [](const poligon::Image& image) {
        // 4 x 4 blocks wholly white in every channel.
        int blocks = 0;
        for (int by = 0; by + 4 <= image.height; by += 4) {
            for (int bx = 0; bx + 4 <= image.width; bx += 4) {
                bool white = true;
                for (int y = by; y < by + 4 && white; ++y) {
                    for (int x = bx; x < bx + 4 && white; ++x) {
                        const std::uint8_t* p = PixelAt(image, x, y);
                        white = p[0] >= 252 && p[1] >= 252 && p[2] >= 252;
                    }
                }
                blocks += white ? 1 : 0;
            }
        }
        return blocks;
    };
    post.exposure = 1.4f;
    post.tone_mapping = poligon::ToneMapping::None;
    const poligon::Image no_curve = Render(backend, glare, post, 2);
    const int white_without_curve = flat_white(no_curve);
    post.tone_mapping = poligon::ToneMapping::AgX;
    const poligon::Image agx = Render(backend, glare, post, 2);
    save("glare_none", no_curve);
    save("glare_agx", agx);
    const int white_agx = flat_white(agx);
    std::printf("  water towards the sun at exposure 1.4: %d flat white 4 x 4 blocks with no curve, %d with AgX\n",
                white_without_curve, white_agx);
    Expect(white_without_curve > 0, "with no tone curve the glare burns to flat white (the frame shows the problem)");
    Expect(white_agx == 0, "under AgX no area of the water burns to flat white");

    // 5. The clouds' own brightness: at 0.5 cloud pixels darken, clear sky between them and the
    // lit box stay as they were. Pixels are compared one by one in linear light.
    Scene clouded = MakeScene();
    clouded.environment.clouds = true;
    clouded.environment.cloud_coverage = 0.6f;
    clouded.environment.sky_brightness = 0.8f;
    post.exposure = 1.0f;
    post.tone_mapping = poligon::ToneMapping::None;
    const poligon::Image clouds_full = Render(backend, clouded, post, kFrames);
    clouded.environment.cloud_brightness = 0.5f;
    const poligon::Image clouds_half = Render(backend, clouded, post, kFrames);
    save("cloud_brightness_1", clouds_full);
    save("cloud_brightness_05", clouds_half);
    const auto shares = [&](int y0, int y1, double& unchanged, double& darker) {
        int count = 0;
        int same = 0;
        int dark = 0;
        for (int y = y0; y <= y1; ++y) {
            for (int x = 0; x <= open_x1; ++x) {
                const double before = Brightness(PixelAt(clouds_full, x, y));
                const double after = Brightness(PixelAt(clouds_half, x, y));
                ++count;
                same += std::abs(after - before) <= 0.01 * before + 0.002 ? 1 : 0;
                dark += after < 0.8 * before ? 1 : 0;
            }
        }
        unchanged = static_cast<double>(same) / count;
        darker = static_cast<double>(dark) / count;
    };
    double sky_same = 0.0;
    double sky_darker = 0.0;
    double water_same = 0.0;
    double water_darker = 0.0;
    shares(0, horizon - 6, sky_same, sky_darker);
    shares(horizon + 3, kHeight - 1, water_same, water_darker);
    const int cloud_box_difference = LargestDifference(clouds_full, clouds_half, box_x0, box_y0, box_x1, box_y1);
    std::printf("  cloud brightness 0.5: sky pixels unchanged %.2f, darker by a fifth or more %.2f; water %.2f and %.2f; box differs by %d\n",
                sky_same, sky_darker, water_same, water_darker, cloud_box_difference);
    Expect(sky_darker > 0.1 && sky_same > 0.05, "cloud_brightness darkens the clouds and leaves the clear sky between them");
    Expect(water_darker > 0.05, "and darkens the clouds' mirror image in the water");
    Expect(cloud_box_difference <= 1, "while the lit box stays as it was");

    std::printf("sky_brightness_test finished\n");
    return test::ExitCode();
}
