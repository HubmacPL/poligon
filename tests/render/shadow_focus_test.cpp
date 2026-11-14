// Checks shadows focused ahead of the camera (Environment::shadow_focus_ahead): a 15 m tall
// pole 15 m behind the camera, with a low sun at the camera's back, so its shadow runs forward
// into the picture; and a shorter pole ahead of the camera.
// - at 0 the shadow of the pole behind lies in the picture;
// - at 0.6 it is gone: the picture is the one without that pole, to the last pixel;
// - the shadow of the pole ahead is there at both values;
// - the same for a pole drawn by DrawMesh and one drawn by DrawMeshInstances;
// - turning the camera 1 degree at a time among tall posts, with the sun at its back: the share
//   of the picture that focusing leaves lit (against focus 0) changes by less than 1 % of the
//   pixels from one degree to the next with the default fade, and by less than 2 % with a hard
//   cut (casters are cut off pixel by pixel, not left out whole);
// - under a roof that reaches behind the camera, the shadow ends in a band of half-lit ground
//   with shadow_focus_fade 3 and in a sharp edge with 0.
// Usage: shadow_focus_test d3d12|vulkan
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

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

// Share of ground pixels darker than halfway between `shadow` and `lit`.
double ShadowShare(const poligon::Image& image, int shadow, int lit) {
    int dark = 0;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            dark += Brightness(image, {x, y}) * 2 < shadow + lit ? 1 : 0;
        }
    }
    return static_cast<double>(dark) / (image.width * image.height);
}

// Posts 12 m tall every 6 m around the camera, which stands among them looking along `yaw`
// degrees from north, a little down; the sun low at the camera's back (from the south).
struct Turning {
    poligon::Renderer* renderer = nullptr;
    poligon::MeshHandle plane;
    poligon::MeshHandle cube;
    std::vector<glm::mat4> posts;

    poligon::Image Render(float yaw, float focus, float fade) {
        poligon::Camera camera;
        camera.position = {0.0, 1.7, 0.0};
        const float turn = glm::radians(yaw);
        camera.target = {std::sin(turn) * 10.0, 0.7, -std::cos(turn) * 10.0};
        poligon::DirectionalLight sun;
        sun.direction = glm::normalize(glm::vec3(0.2f, -0.45f, -0.87f));
        sun.color = {0.8f, 0.8f, 0.8f, 1.0f};
        sun.ambient = {0.15f, 0.15f, 0.15f, 1.0f};
        poligon::Environment environment;
        environment.shadow_focus_ahead = focus;
        environment.shadow_focus_fade = fade;
        poligon::Material ground;
        ground.roughness = 1.0f;
        renderer->BeginFrame(camera, sun, environment);
        renderer->DrawMesh(plane, glm::dvec3(0.0), glm::scale(kIdentity, {200.0f, 1.0f, 200.0f}), ground);
        renderer->DrawMeshInstances(cube, ground, glm::dvec3(0.0), posts.data(), static_cast<int>(posts.size()));
        renderer->EndFrame();
        poligon::Image picture;
        renderer->CaptureFrame(picture);
        return picture;
    }
};

// Counts, up the picture's middle column, the ground pixels between a quarter and three
// quarters of the way from the roof's shadow to full light.
int HalfLitRows(const poligon::Image& image, int shadow, int lit) {
    int count = 0;
    for (int y = image.height / 2; y < image.height; ++y) {
        const int value = Brightness(image, {image.width / 2, y});
        count += (value - shadow) * 4 > (lit - shadow) && (value - shadow) * 4 < (lit - shadow) * 3 ? 1 : 0;
    }
    return count;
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
    // Turning among posts, a degree at a time.
    {
        poligon::RendererConfig config;
        config.width = kWidth;
        config.height = kHeight;
        config.headless = true;
        config.enable_validation = true;
        config.backend = backend;
        config.post.tone_mapping = poligon::ToneMapping::None;
        poligon::Renderer renderer(config);
        Turning turning;
        turning.renderer = &renderer;
        turning.plane = renderer.CreatePlaneMesh();
        turning.cube = renderer.CreateCubeMesh();
        for (int x = -5; x <= 5; ++x) {
            for (int z = -5; z <= 5; ++z) {
                if (std::abs(x) + std::abs(z) > 1) {
                    turning.posts.push_back(glm::translate(kIdentity, {x * 6.0f, 6.0f, z * 6.0f}) *
                                            glm::scale(kIdentity, {1.0f, 12.0f, 1.0f}));
                }
            }
        }
        for (const float fade : {3.0f, 0.0f}) {
            double largest_step = 0.0;
            double largest_missing = 0.0;
            double previous = -1.0;
            for (int yaw = -30; yaw <= 30; ++yaw) {
                const double all = ShadowShare(turning.Render(static_cast<float>(yaw), 0.0f, fade), 108, 194);
                const double focused = ShadowShare(turning.Render(static_cast<float>(yaw), 0.8f, fade), 108, 194);
                const double missing = all - focused;
                largest_missing = std::max(largest_missing, missing);
                if (previous >= 0.0) {
                    largest_step = std::max(largest_step, std::fabs(missing - previous));
                }
                previous = missing;
            }
            std::printf("  turning, fade %.0f m: up to %.1f %% of the picture lit by focusing, largest change per degree %.2f %%\n",
                        fade, largest_missing * 100.0, largest_step * 100.0);
            char description[160];
            std::snprintf(description, sizeof(description), "fade %.0f m: focusing takes shadows away while turning", fade);
            Expect(largest_missing > 0.02, description);
            // The gap's measure: under 1 % per degree with the default fade; a hard cut moves as
            // smoothly but is a sharp line, which counts about twice as many pixels.
            const double limit = fade > 0.0f ? 0.01 : 0.02;
            std::snprintf(description, sizeof(description), "fade %.0f m: what focusing takes away changes by under %.0f %% per degree", fade,
                          limit * 100.0);
            Expect(largest_step < limit, description);
        }
    }

    // Under a roof 8 m up that reaches from 25 m behind the camera to 40 m ahead, the sun high
    // behind: the roof's part behind the focus plane is cut off, and the ground in front shows
    // where its shadow ends.
    {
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
        const auto render = [&](float focus, float fade) {
            poligon::Camera camera;
            camera.position = {0.0, 1.7, 0.0};
            camera.target = {0.0, 0.0, -6.0};
            poligon::DirectionalLight sun;
            sun.direction = glm::normalize(glm::vec3(0.0f, -1.0f, -0.5f));
            sun.color = {0.8f, 0.8f, 0.8f, 1.0f};
            sun.ambient = {0.15f, 0.15f, 0.15f, 1.0f};
            poligon::Environment environment;
            environment.shadow_focus_ahead = focus;
            environment.shadow_focus_fade = fade;
            poligon::Material ground;
            ground.roughness = 1.0f;
            renderer.BeginFrame(camera, sun, environment);
            renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(kIdentity, {200.0f, 1.0f, 200.0f}), ground);
            renderer.DrawMesh(cube, glm::dvec3(0.0), glm::translate(kIdentity, {0.0f, 8.0f, -7.5f}) * glm::scale(kIdentity, {40.0f, 0.2f, 65.0f}),
                              ground);
            renderer.EndFrame();
            poligon::Image picture;
            renderer.CaptureFrame(picture);
            return picture;
        };
        const poligon::Image covered = render(0.0f, 3.0f);
        const int roof_shadow = Brightness(covered, {kWidth / 2, kHeight - 2});
        const int soft = HalfLitRows(render(0.9f, 3.0f), roof_shadow, 194);
        const int sharp = HalfLitRows(render(0.9f, 0.0f), roof_shadow, 194);
        std::printf("  under the roof: shadow %d; half-lit rows in the middle column, fade 3 m %d, hard cut %d\n", roof_shadow, soft,
                    sharp);
        Expect(roof_shadow < 140, "the roof shades the ground at focus 0");
        Expect(soft >= 5 && soft >= sharp * 3, "with a fade the roof's shadow ends in a band of half light, not an edge");
    }
    return test::ExitCode();
}
