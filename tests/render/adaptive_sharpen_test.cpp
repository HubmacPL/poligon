// Checks contrast adaptive sharpening after tone mapping (PostSettings::adaptive_sharpening, AMD's
// FidelityFX CAS) over a finely textured floor under TAA:
// - off, the picture is the one before the setting existed (the same as never touching it);
// - on, the fine detail TAA took (mean absolute Laplacian of brightness) comes back: more than
//   without sharpening, more with sharpness 1 than 0, and more than the plain `sharpen` at 0.4;
// - at a hard step between two grays the ring it leaves is at most 6/255 at the default sharpness;
// - a debug view leaves it out.
// Usage: adaptive_sharpen_test d3d12|vulkan
#include <cmath>
#include <cstdio>
#include <cstring>

#include "poligon/render/renderer.h"
#include "test_support.h"

namespace {

constexpr int kSize = 160;
const glm::mat4 kIdentity(1.0f);

double Brightness(const poligon::Image& image, int x, int y) {
    const std::uint8_t* pixel = &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
    return 0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2];
}

// Mean absolute Laplacian of the brightness over the picture's middle.
double Detail(const poligon::Image& image) {
    double sum = 0.0;
    int count = 0;
    for (int y = 20; y < kSize - 20; ++y) {
        for (int x = 20; x < kSize - 20; ++x) {
            sum += std::fabs(Brightness(image, x - 1, y) + Brightness(image, x + 1, y) + Brightness(image, x, y - 1) +
                             Brightness(image, x, y + 1) - 4.0 * Brightness(image, x, y));
            ++count;
        }
    }
    return sum / count;
}

int LargestDifference(const poligon::Image& a, const poligon::Image& b) {
    int largest = 0;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        largest = std::max(largest, std::abs(a.pixels[i] - b.pixels[i]));
    }
    return largest;
}

enum class Floor { Noise, Step };

poligon::Image Render(poligon::GraphicsBackend backend, const poligon::PostSettings& post, Floor floor) {
    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post = post;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    // A noise of grays, or two flat grays side by side.
    poligon::Image pattern = poligon::MakeSolidImage(256, 256, 0, 0, 0);
    std::uint32_t seed = 12345u;
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            seed = seed * 1664525u + 1013904223u;
            const std::uint8_t value = floor == Floor::Noise ? static_cast<std::uint8_t>(60 + (seed >> 24) / 2) : (x < 128 ? 70 : 150);
            std::uint8_t* pixel = &pattern.pixels[static_cast<size_t>(y * 256 + x) * 4];
            pixel[0] = pixel[1] = pixel[2] = value;
        }
    }
    poligon::TextureOptions options;
    options.generate_mipmaps = floor == Floor::Noise;
    poligon::Material material;
    material.texture = renderer.CreateTexture(pattern, options);
    material.roughness = 1.0f;
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    poligon::Camera camera;
    camera.position = {0.0, 6.0, 0.0};
    camera.target = {0.0, 0.0, 0.0};
    camera.up = {0.0f, 0.0f, -1.0f};
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {1.0f, 1.0f, 1.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    for (int frame = 0; frame < 16; ++frame) {
        renderer.BeginFrame(camera, light, environment);
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(kIdentity, {floor == Floor::Noise ? 4.0f : 8.0f, 1.0f, 8.0f}), material);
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
        std::printf("usage: adaptive_sharpen_test d3d12|vulkan\n");
        return 2;
    }
    poligon::PostSettings taa;
    taa.temporal_aa = true;
    const poligon::Image plain = Render(backend, taa, Floor::Noise);
    poligon::PostSettings off = taa;
    off.adaptive_sharpness = 1.0f;  // ignored while off
    Expect(LargestDifference(plain, Render(backend, off, Floor::Noise)) == 0, "off, the picture is unchanged");
    poligon::PostSettings soft = taa;
    soft.adaptive_sharpening = true;
    soft.adaptive_sharpness = 0.0f;
    poligon::PostSettings strong = soft;
    strong.adaptive_sharpness = 1.0f;
    poligon::PostSettings unsharp = taa;
    unsharp.sharpen = 0.4f;
    poligon::PostSettings no_taa;
    const double detail_plain = Detail(plain);
    const double detail_soft = Detail(Render(backend, soft, Floor::Noise));
    const double detail_strong = Detail(Render(backend, strong, Floor::Noise));
    const double detail_unsharp = Detail(Render(backend, unsharp, Floor::Noise));
    const double detail_no_taa = Detail(Render(backend, no_taa, Floor::Noise));
    std::printf("  detail: TAA %.2f, sharpen 0.4 %.2f, adaptive 0 %.2f, adaptive 1 %.2f, no TAA %.2f\n", detail_plain, detail_unsharp,
                detail_soft, detail_strong, detail_no_taa);
    Expect(detail_soft > detail_plain * 1.05, "adaptive sharpening gives back detail");
    Expect(detail_strong > detail_soft, "more with sharpness 1");
    Expect(detail_strong > detail_unsharp, "more than the plain sharpening at 0.4");

    // A hard step between two grays: how far a ring overshoots the bright side or undershoots the
    // dark one. CAS sharpens strong edges less but not nothing: some ring is left, more with
    // sharpness; the default 0.5 is held to 6/255.
    const poligon::Image step_plain = Render(backend, taa, Floor::Step);
    const auto overshoot = [&step_plain](const poligon::Image& step) {
        double lowest = 255.0, highest = 0.0, plain_lowest = 255.0, plain_highest = 0.0;
        for (int x = 10; x < kSize - 10; ++x) {
            lowest = std::min(lowest, Brightness(step, x, kSize / 2));
            highest = std::max(highest, Brightness(step, x, kSize / 2));
            plain_lowest = std::min(plain_lowest, Brightness(step_plain, x, kSize / 2));
            plain_highest = std::max(plain_highest, Brightness(step_plain, x, kSize / 2));
        }
        return std::max(plain_lowest - lowest, highest - plain_highest);
    };
    poligon::PostSettings middle = soft;
    middle.adaptive_sharpness = 0.5f;
    const double ring_soft = overshoot(Render(backend, soft, Floor::Step));
    const double ring_middle = overshoot(Render(backend, middle, Floor::Step));
    const double ring_strong = overshoot(Render(backend, strong, Floor::Step));
    std::printf("  ring at a step from 70 to 150: sharpness 0 %.1f, 0.5 %.1f, 1 %.1f\n", ring_soft, ring_middle, ring_strong);
    Expect(ring_middle <= 6.0, "at the default sharpness a hard step rings by at most 6/255");

    // A debug view shows the picture without it.
    poligon::PostSettings debug = strong;
    debug.debug_view = poligon::DebugView::Motion;
    poligon::PostSettings debug_plain = taa;
    debug_plain.debug_view = poligon::DebugView::Motion;
    Expect(LargestDifference(Render(backend, debug, Floor::Noise), Render(backend, debug_plain, Floor::Noise)) == 0,
           "a debug view leaves it out");
    return test::ExitCode();
}
