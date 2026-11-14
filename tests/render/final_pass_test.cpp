// Checks what a game's render pass gets for its own final grade of the picture
// (shaders/final_grade.pass.hlsl at RenderPassPoint::BeforeToneMapping):
// - "bloom" is the scene blurred over many sizes, made also with bloom_strength 0, which then
//   adds none of it to the picture: the pass showing scene_color gives the picture without it;
// - "exposure" is the multiplier tone mapping applies: PostSettings::exposure, and with
//   automatic exposure the adapted one;
// - the grade (blur towards the edges, local contrast, saturation by brightness, a tint) gives
//   what the same formula gives on the processor from the scene and bloom pictures, within 3/255.
// Usage: final_pass_test d3d12|vulkan PACKAGE.pshader
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "test_support.h"

namespace {

constexpr int kSize = 96;
const glm::mat4 kIdentity(1.0f);

double Linear(std::uint8_t value) {
    const double v = value / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

int Stored(double linear) {
    const double v = std::clamp(linear, 0.0, 1.0);
    const double srgb = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
    return static_cast<int>(std::lround(srgb * 255.0));
}

glm::dvec3 PixelColor(const poligon::Image& image, int x, int y) {
    const std::uint8_t* pixel = &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
    return {Linear(pixel[0]), Linear(pixel[1]), Linear(pixel[2])};
}

int LargestDifference(const poligon::Image& a, const poligon::Image& b) {
    int largest = 0;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        largest = std::max(largest, std::abs(a.pixels[i] - b.pixels[i]));
    }
    return largest;
}

struct Run {
    int mode = -1;  // -1: no pass
    poligon::PostSettings post;
    bool bright = false;  // a uniformly lit plane in place of the colored squares
    int frames = 2;
};

// Four glowing squares of different colors on black, seen from above, or one even glow.
poligon::Image Render(poligon::GraphicsBackend backend, const poligon::ShaderPackage& package, const Run& run) {
    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    config.post = run.post;
    poligon::Renderer renderer(config);
    std::string error;
    poligon::RenderPassDesc desc;
    desc.point = poligon::RenderPassPoint::BeforeToneMapping;
    desc.shader = &package;
    desc.outputs = {{"scene", poligon::RenderPassBlend::Replace}};
    const poligon::RenderPassHandle pass = renderer.CreateRenderPass(desc, error);
    if (pass.id == 0) {
        std::printf("  %s\n", error.c_str());
        return {};
    }
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    poligon::Camera camera;
    camera.position = {0.0, 10.0, 0.0};
    camera.target = {0.0, 0.0, 0.0};
    camera.up = {0.0f, 0.0f, -1.0f};
    poligon::DirectionalLight sun;
    sun.color = {0.0f, 0.0f, 0.0f, 1.0f};
    sun.ambient = {0.0f, 0.0f, 0.0f, 1.0f};
    const poligon::Environment environment;
    const glm::vec3 colors[4] = {{0.9f, 0.2f, 0.1f}, {0.1f, 0.7f, 0.2f}, {0.2f, 0.3f, 0.9f}, {0.8f, 0.8f, 0.7f}};
    for (int frame = 0; frame < run.frames; ++frame) {
        renderer.BeginFrame(camera, sun, environment);
        if (run.bright) {
            poligon::Material glow;
            glow.color = {0.0f, 0.0f, 0.0f, 1.0f};
            glow.emissive = {0.5f, 0.5f, 0.5f, 1.0f};
            renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(kIdentity, {100.0f, 1.0f, 100.0f}), glow);
        } else {
            for (int i = 0; i < 4; ++i) {
                poligon::Material glow;
                glow.color = {0.0f, 0.0f, 0.0f, 1.0f};
                glow.emissive = {colors[i].x, colors[i].y, colors[i].z, 1.0f};
                const glm::vec3 place((i % 2) * 5.0f - 2.5f, 0.0f, (i / 2) * 5.0f - 2.5f);
                renderer.DrawMesh(plane, glm::dvec3(0.0), glm::translate(kIdentity, place) * glm::scale(kIdentity, {3.0f, 1.0f, 3.0f}), glow);
            }
        }
        if (run.mode >= 0) {
            poligon::RenderPassCall call(pass);
            call.SetParameter("mode", run.mode);
            renderer.DrawRenderPass(call);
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
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: final_pass_test d3d12|vulkan PACKAGE.pshader\n");
        return 2;
    }
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }

    // Bloom made but not added: no tone curve, exposure 1.
    poligon::PostSettings plain;
    plain.tone_mapping = poligon::ToneMapping::None;
    plain.bloom = true;
    plain.bloom_strength = 0.0f;
    Run run;
    run.post = plain;
    const poligon::Image without_pass = Render(backend, package, run);
    run.mode = 0;
    const poligon::Image scene = Render(backend, package, run);
    run.mode = 1;
    const poligon::Image bloom = Render(backend, package, run);
    run.mode = 3;
    const poligon::Image graded = Render(backend, package, run);
    if (scene.pixels.empty() || bloom.pixels.empty() || graded.pixels.empty()) {
        Expect(false, "the pass is made");
        return test::ExitCode();
    }
    Expect(LargestDifference(without_pass, scene) == 0, "with bloom_strength 0 no bloom is added; scene_color is the picture");
    // Between two squares the scene is black and the blur is not.
    const glm::dvec3 gap = PixelColor(bloom, kSize / 2, kSize / 4);
    const glm::dvec3 gap_scene = PixelColor(scene, kSize / 2, kSize / 4);
    std::printf("  between the squares: scene (%.3f %.3f %.3f), bloom (%.3f %.3f %.3f)\n", gap_scene.x, gap_scene.y, gap_scene.z, gap.x,
                gap.y, gap.z);
    Expect(gap_scene.x + gap_scene.y + gap_scene.z < 0.01 && gap.x + gap.y + gap.z > 0.02, "bloom is the scene blurred");

    // The grade on the processor, from the scene and bloom pictures (default parameters).
    const glm::dvec4 edge(0.5, 0.6, 0.8, 0.0);
    const glm::dvec2 contrast(0.6, 0.3);
    const glm::dvec4 saturation(0.8, 0.3, 0.6, 1.3);
    int largest = 0;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const glm::dvec2 ndc((x + 0.5) / kSize * 2.0 - 1.0, 1.0 - (y + 0.5) / kSize * 2.0);
            const glm::dvec3 s = PixelColor(scene, x, y);
            const glm::dvec3 b = PixelColor(bloom, x, y);
            const double towards_edge = std::clamp((glm::length(ndc) - edge.x) / edge.y, 0.0, 1.0) * edge.z;
            glm::dvec3 color = glm::mix(s, b, towards_edge);
            for (int c = 0; c < 3; ++c) {
                const double detail = color[c] - b[c];
                color[c] += detail * (detail > 0.0 ? contrast.x : contrast.y);
            }
            const double brightness = glm::dot(color, glm::dvec3(0.2126, 0.7152, 0.0722));
            const double share = std::clamp(brightness * saturation.x + saturation.y, saturation.z, saturation.w);
            color = glm::mix(glm::dvec3(brightness), color, share);
            const std::uint8_t* drawn = &graded.pixels[static_cast<size_t>(y * kSize + x) * 4];
            for (int c = 0; c < 3; ++c) {
                largest = std::max(largest, std::abs(drawn[c] - Stored(color[c])));
            }
        }
    }
    std::printf("  grade against the processor's: largest difference %d\n", largest);
    Expect(largest <= 3, "the pass's grade matches the formula worked out on the processor");

    // Exposure: by hand 0.5. The pass shows it as gray, which tone mapping multiplies by it again.
    run.mode = 2;
    run.post.exposure = 0.5f;
    const glm::dvec3 manual = PixelColor(Render(backend, package, run), kSize / 2, kSize / 2);
    std::printf("  exposure 0.5 shown and applied: %.4f (0.25)\n", manual.x);
    Expect(std::fabs(manual.x - 0.25) < 0.01, "\"exposure\" holds PostSettings::exposure");
    // Automatic: an even glow of 0.5 brought to 0.25 settles at a multiplier of 0.5.
    run.post.exposure = 1.0f;
    run.post.auto_exposure = true;
    run.post.auto_exposure_target = 0.25f;
    run.bright = true;
    run.frames = 3;  // the first frame takes the measured brightness at once
    const glm::dvec3 automatic = PixelColor(Render(backend, package, run), kSize / 2, kSize / 2);
    std::printf("  automatic exposure shown and applied: %.4f (0.25)\n", automatic.x);
    Expect(std::fabs(automatic.x - 0.25) < 0.02, "\"exposure\" holds the automatic exposure's multiplier");

    // Not before the point where they exist.
    poligon::RendererConfig config;
    config.width = 32;
    config.height = 32;
    config.headless = true;
    config.backend = backend;
    poligon::Renderer renderer(config);
    poligon::RenderPassDesc early;
    early.point = poligon::RenderPassPoint::AfterBlend;
    early.shader = &package;
    early.outputs = {{"scene", poligon::RenderPassBlend::Replace}};
    Expect(renderer.CreateRenderPass(early, error).id == 0 && error.find("bloom") != std::string::npos,
           "a pass before tone mapping's point that reads bloom is refused");
    return test::ExitCode();
}
