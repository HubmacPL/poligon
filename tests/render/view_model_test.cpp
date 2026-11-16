// Checks view models (Renderer::BeginViewModel, EndViewModel): a camera 0.3 m in front of a wall
// and a "rifle", a red bar reaching from 5 cm to 0.8 m in front of the camera, a little right and down.
// - drawn normally, the bar's far part sinks into the wall and its near end is cut by the near
//   plane (0.1 m); as a view model all of it is seen, in front of the wall;
// - the camera's angle of view at 20 degrees (a scope) and at 65 gives the same picture: the bar
//   in the same place on screen, the even wall around it;
// - the bar casts no shadow on the wall (the sun at the camera's back);
// - under TAA, with the camera turning and the bar carried along in front of it, the bar comes out
//   as a still camera shows it (its motion vectors take it as fixed to the camera).
// Usage: view_model_test d3d12|vulkan
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "poligon/render/renderer.h"
#include "test_support.h"

namespace {

constexpr int kWidth = 192;
constexpr int kHeight = 108;
const glm::mat4 kIdentity(1.0f);

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    x = std::clamp(x, 0, image.width - 1);
    y = std::clamp(y, 0, image.height - 1);
    return &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
}

bool IsRed(const std::uint8_t* pixel) {
    return pixel[0] > 150 && pixel[1] < 80 && pixel[2] < 80;
}

int LargestDifference(const poligon::Image& a, const poligon::Image& b) {
    int largest = 0;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        largest = std::max(largest, std::abs(a.pixels[i] - b.pixels[i]));
    }
    return largest;
}

// Where a point in front of the camera (camera space: x right, y up, -z ahead) shows with this
// angle of view, in pixels.
glm::ivec2 OnScreen(glm::vec3 point, float fov_degrees) {
    const glm::mat4 projection = glm::perspective(glm::radians(fov_degrees), static_cast<float>(kWidth) / kHeight, 0.01f, 10.0f);
    const glm::vec4 clip = projection * glm::vec4(point, 1.0f);
    return {static_cast<int>((clip.x / clip.w * 0.5f + 0.5f) * kWidth), static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * kHeight)};
}

struct Scene {
    float camera_fov = 65.0f;
    bool view_model = true;
    bool bar = true;
    bool taa = false;
    float turn_per_frame = 0.0f;  // degrees the camera turns each frame (the bar follows)
    int frames = 1;
};

poligon::Image Render(poligon::GraphicsBackend backend, const Scene& scene) {
    poligon::RendererConfig config;
    config.width = kWidth;
    config.height = kHeight;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    config.post.temporal_aa = scene.taa;
    poligon::Renderer renderer(config);
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    poligon::Material wall;
    wall.color = {0.5f, 0.5f, 0.5f, 1.0f};
    wall.roughness = 1.0f;
    poligon::Material red;
    red.color = {0.0f, 0.0f, 0.0f, 1.0f};
    red.emissive = {0.9f, 0.05f, 0.05f, 1.0f};
    red.roughness = 1.0f;
    poligon::DirectionalLight sun;
    sun.direction = glm::normalize(glm::vec3(0.3f, -0.4f, -1.0f));  // from behind the camera, onto the wall
    sun.color = {0.6f, 0.6f, 0.6f, 1.0f};
    sun.ambient = {0.2f, 0.2f, 0.2f, 1.0f};
    const poligon::Environment environment;
    poligon::ViewModel view_model;
    view_model.vertical_fov_degrees = 65.0f;
    for (int frame = 0; frame < scene.frames; ++frame) {
        // The camera at 1.6 m, turning about y; the wall stays, 0.3 m in front of the first view.
        const float yaw = glm::radians(scene.turn_per_frame * static_cast<float>(frame - (scene.frames - 1)));
        const glm::vec3 forward(std::sin(yaw), 0.0f, -std::cos(yaw));
        poligon::Camera camera;
        camera.position = {0.0, 1.6, 0.0};
        camera.target = camera.position + glm::dvec3(forward);
        camera.vertical_fov_degrees = scene.camera_fov;
        camera.near_plane = 0.1f;
        renderer.BeginFrame(camera, sun, environment);
        renderer.DrawMesh(cube, glm::dvec3(0.0), glm::translate(kIdentity, {0.0f, 1.6f, -0.3f - 0.5f}) * glm::scale(kIdentity, {20.0f, 20.0f, 1.0f}),
                          wall);
        if (scene.bar) {
            // From 5 cm to 0.8 m ahead, 4 cm right and 3 cm down, in the camera's frame.
            const glm::mat4 camera_frame = glm::inverse(glm::lookAt(glm::vec3(0.0f, 1.6f, 0.0f), glm::vec3(0.0f, 1.6f, 0.0f) + forward,
                                                                    glm::vec3(0.0f, 1.0f, 0.0f)));
            const glm::mat4 local = camera_frame * glm::translate(kIdentity, {0.04f, -0.03f, -0.425f}) * glm::scale(kIdentity, {0.03f, 0.03f, 0.75f});
            if (scene.view_model) {
                renderer.BeginViewModel(view_model);
            }
            renderer.DrawMesh(cube, glm::dvec3(0.0), local, red);
            if (scene.view_model) {
                renderer.EndViewModel();
            }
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
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 2 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 2 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: view_model_test d3d12|vulkan\n");
        return 2;
    }
    // On the bar: its far part (0.7 m ahead), its middle (0.25 m), its near part (7 cm).
    const glm::ivec2 far_part = OnScreen({0.04f, -0.03f, -0.7f}, 65.0f);
    const glm::ivec2 middle = OnScreen({0.04f, -0.03f, -0.25f}, 65.0f);
    const glm::ivec2 near_part = OnScreen({0.04f, -0.03f, -0.07f}, 65.0f);
    Scene plain;
    plain.view_model = false;
    const poligon::Image normal = Render(backend, plain);
    Scene held;
    const poligon::Image as_view_model = Render(backend, held);
    std::printf("  drawn normally: far %d, middle %d, near %d; as a view model: far %d, middle %d, near %d (1 = red)\n",
                IsRed(PixelAt(normal, far_part.x, far_part.y)), IsRed(PixelAt(normal, middle.x, middle.y)),
                IsRed(PixelAt(normal, near_part.x, near_part.y)), IsRed(PixelAt(as_view_model, far_part.x, far_part.y)),
                IsRed(PixelAt(as_view_model, middle.x, middle.y)), IsRed(PixelAt(as_view_model, near_part.x, near_part.y)));
    Expect(!IsRed(PixelAt(normal, far_part.x, far_part.y)) && !IsRed(PixelAt(normal, near_part.x, near_part.y)),
           "drawn normally, the bar sinks into the wall and the near plane cuts it");
    Expect(IsRed(PixelAt(as_view_model, far_part.x, far_part.y)) && IsRed(PixelAt(as_view_model, middle.x, middle.y)) &&
               IsRed(PixelAt(as_view_model, near_part.x, near_part.y)),
           "as a view model all of the bar is seen, in front of the wall");

    Scene scope = held;
    scope.camera_fov = 20.0f;
    const int fov_difference = LargestDifference(as_view_model, Render(backend, scope));
    std::printf("  camera at 20 against 65 degrees: largest difference %d\n", fov_difference);
    Expect(fov_difference <= 2, "a narrower camera leaves the view model where it was");

    Scene empty = held;
    empty.bar = false;
    const poligon::Image no_bar = Render(backend, empty);
    // Wall pixels darker than without the bar: the view model's against the plain bar's, which
    // casts a shadow on the wall (the bar itself, red over green and blue, is not counted).
    const auto darkened = [&no_bar](const poligon::Image& image) {
        int count = 0;
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                const std::uint8_t* a = PixelAt(image, x, y);
                const std::uint8_t* b = PixelAt(no_bar, x, y);
                if (a[0] - a[1] <= 60 && b[0] - a[0] > 2) {
                    ++count;
                }
            }
        }
        return count;
    };
    const int shaded = darkened(as_view_model);
    const int shaded_plain = darkened(normal);
    std::printf("  wall pixels darkened: by the view model %d, by the plain bar %d\n", shaded, shaded_plain);
    Expect(shaded_plain > 200 && shaded * 5 < shaded_plain, "the view model casts no shadow on the wall (the plain bar does)");

    Scene still = held;
    still.taa = true;
    still.frames = 16;
    Scene turning = still;
    turning.turn_per_frame = 0.5f;
    turning.bar = true;
    const poligon::Image steady = Render(backend, still);
    const poligon::Image moving = Render(backend, turning);
    int bar_difference = 0;
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            if (IsRed(PixelAt(steady, x, y))) {
                bar_difference = std::max(bar_difference, std::abs(PixelAt(steady, x, y)[0] - PixelAt(moving, x, y)[0]));
            }
        }
    }
    std::printf("  under TAA, turning against still: largest difference on the bar %d\n", bar_difference);
    Expect(bar_difference <= 12, "under TAA the view model stays sharp while the camera turns");
    return test::ExitCode();
}
