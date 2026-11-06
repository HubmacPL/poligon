// Checks shadows focused ahead of the camera (Environment::shadow_focus_ahead): a 15 m tall
// pole 15 m behind the camera, with a low sun at the camera's back, so its shadow runs forward
// into the picture; and a shorter pole ahead of the camera.
// - at 0 the shadow of the pole behind lies in the picture;
// - at 0.6 it is gone: the picture is the one without that pole, to the last pixel;
// - the shadow of the pole ahead is there at both values;
// - the same for a pole drawn by DrawMesh and one drawn by DrawMeshInstances.
// Usage: shadow_focus_test d3d12|vulkan
#include <cmath>
#include <cstdio>
#include <cstring>

#include "poligon/render/renderer.h"
#include "test_support.h"

namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 180;

const glm::mat4 kIdentity(1.0f);

const std::uint8_t* PixelAt(const poligon::Image& image, glm::ivec2 pixel) {
    return &image.pixels[static_cast<size_t>(pixel.y * image.width + pixel.x) * 4];
}

int Brightness(const poligon::Image& image, glm::ivec2 pixel) {
    const std::uint8_t* value = PixelAt(image, pixel);
    return (value[0] + value[1] + value[2]) / 3;
}

int LargestDifference(const poligon::Image& a, const poligon::Image& b) {
    int largest = 0;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        largest = std::max(largest, std::abs(a.pixels[i] - b.pixels[i]));
    }
    return largest;
}

// The camera at eye height looking north (-z), a little down.
poligon::Camera MakeCamera() {
    poligon::Camera camera;
    camera.position = {0.0, 1.7, 0.0};
    camera.target = {0.0, 0.7, -10.0};
    return camera;
}

glm::ivec2 ToPixel(const poligon::Camera& camera, glm::vec3 position) {
    const glm::mat4 view = glm::lookAt(glm::vec3(camera.position), glm::vec3(camera.target), camera.up);
    const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), static_cast<float>(kWidth) / kHeight,
                                                  camera.near_plane, camera.far_plane);
    const glm::vec4 clip = projection * view * glm::vec4(position, 1.0f);
    return {static_cast<int>((clip.x / clip.w * 0.5f + 0.5f) * kWidth), static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * kHeight)};
}

enum class Pole { None, Mesh, Instances };

// The poles: 15 m tall, 15 m behind the camera and 5 m to the right; 4 m tall, 2 m thick, 25 m
// ahead and 6 m to the right.
const glm::mat4 kBehind = glm::translate(kIdentity, {5.0f, 7.5f, 15.0f}) * glm::scale(kIdentity, {0.5f, 15.0f, 0.5f});
const glm::mat4 kAhead = glm::translate(kIdentity, {6.0f, 2.0f, -25.0f}) * glm::scale(kIdentity, {2.0f, 4.0f, 2.0f});

poligon::Image Render(poligon::GraphicsBackend backend, float focus, Pole behind) {
    poligon::RendererConfig config;
    config.width = kWidth;
    config.height = kHeight;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();

    poligon::DirectionalLight sun;
    // From behind the camera and a little from the right, 30 degrees up: the tall pole's shadow
    // is 26 m long and crosses the picture's middle about 4 m in front of the camera.
    const glm::vec2 along = glm::normalize(glm::vec2(-0.3f, -0.95f));
    const float elevation = glm::radians(30.0f);
    sun.direction = glm::vec3(along.x * std::cos(elevation), -std::sin(elevation), along.y * std::cos(elevation));
    sun.color = {0.8f, 0.8f, 0.8f, 1.0f};
    sun.ambient = {0.15f, 0.15f, 0.15f, 1.0f};
    poligon::Environment environment;
    environment.shadow_focus_ahead = focus;
    poligon::Material ground;
    ground.roughness = 1.0f;

    renderer.BeginFrame(MakeCamera(), sun, environment);
    renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(kIdentity, {200.0f, 1.0f, 200.0f}), ground);
    renderer.DrawMesh(cube, glm::dvec3(0.0), kAhead, ground);
    if (behind == Pole::Mesh) {
        renderer.DrawMesh(cube, glm::dvec3(0.0), kBehind, ground);
    } else if (behind == Pole::Instances) {
        renderer.DrawMeshInstances(cube, ground, glm::dvec3(0.0), &kBehind, 1);
    }
    renderer.EndFrame();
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
        std::printf("usage: shadow_focus_test d3d12|vulkan\n");
        return 2;
    }

    const poligon::Camera camera = MakeCamera();
    // On the tall pole's shadow, 4 m in front of the camera; beside it; on the short pole's.
    const glm::ivec2 behind_shadow = ToPixel(camera, {-1.0f, 0.0f, -4.0f});
    const glm::ivec2 beside = ToPixel(camera, {2.5f, 0.0f, -6.0f});
    const glm::ivec2 ahead_shadow = ToPixel(camera, {4.5f, 0.0f, -30.0f});

    const poligon::Image without_pole = Render(backend, 0.0f, Pole::None);
    const poligon::Image without_pole_focused = Render(backend, 0.6f, Pole::None);
    Expect(LargestDifference(without_pole, without_pole_focused) == 0,
           "with nothing behind the camera, focusing ahead changes nothing");
    const int lit = Brightness(without_pole, beside);
    const int ahead_shadowed = Brightness(without_pole, ahead_shadow);
    std::printf("  lit ground %d, in the shadow of the pole ahead %d\n", lit, ahead_shadowed);
    Expect(ahead_shadowed < lit * 3 / 4, "the pole ahead casts a shadow at 0");
    Expect(Brightness(without_pole_focused, ahead_shadow) < lit * 3 / 4, "the pole ahead casts a shadow at 0.6");

    for (const Pole pole : {Pole::Mesh, Pole::Instances}) {
        const char* const path = pole == Pole::Mesh ? "DrawMesh" : "DrawMeshInstances";
        const poligon::Image everything = Render(backend, 0.0f, pole);
        const poligon::Image focused = Render(backend, 0.6f, pole);
        const int at_zero = Brightness(everything, behind_shadow);
        const int at_focus = Brightness(focused, behind_shadow);
        std::printf("  %s: on the shadow of the pole behind %d at 0, %d at 0.6 (lit %d)\n", path, at_zero, at_focus, lit);
        char description[160];
        std::snprintf(description, sizeof(description), "%s: at 0 the pole behind the camera shades the ground in front", path);
        Expect(at_zero < lit * 3 / 4, description);
        std::snprintf(description, sizeof(description), "%s: at 0.6 the pole behind leaves no trace in the picture", path);
        const int difference = LargestDifference(focused, without_pole_focused);
        Expect(difference == 0, description);
        if (difference != 0) {
            std::printf("    largest difference %d\n", difference);
        }
        std::snprintf(description, sizeof(description), "%s: the pole ahead still casts its shadow at 0.6", path);
        Expect(Brightness(focused, ahead_shadow) < lit * 3 / 4, description);
    }
    return test::ExitCode();
}
